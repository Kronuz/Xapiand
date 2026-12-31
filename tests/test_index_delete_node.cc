/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

// An index's DELETE on a node (index_delete::run, docs/mechanisms/index-delete.md), each case in a node of its own,
// in a child process:
//
// - A write during a delete waits for it, and then makes a new index with its settings and its own schema (F2).
// - A schema load, and a settings load, that read before a delete and insert after it cache nothing (F4).
// - A kill -9 at each step of a delete leaves it whole after the restart: the start alone erases its record, and no
//   documents, no settings, a recreate typed anew, no intent left (F3; one-delete A2).
// - The start's leaves (index_delete::reconcile) end at once with no tombstone to leave, and at the server's stop.
// - A second leave at the last holder waits at the gate the first acks under, acks nothing, and leaves a re-created
//   index alone (R6).
// - A DELETE after the cluster server's stop answers 503 and touches nothing (N13); a read answers 503 (N17).
// - A closed cluster of one's drain, after its quiesce, reads its own root: a write, a create and a DELETE complete
//   there, whole after a restart (N20).
// - A replica's call whose step fails answers `internal`, the process alive; a detached task that fails is logged
//   (N24, C3).
// - The first token opens a closed node's port in place under writes, creates and deletes: every answer is 2xx, 404
//   or 503 with Retry-After, and no acknowledged write is lost (one-delete D8).
// - A root write answered unknown (the delete's tombstone, the leave's ack, the schema save) is read back before its
//   caller answers, sent at most once more and never past its deadline (delete-unknown-reread).

#include "test_harness.h"
#include "utils_node.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <netinet/in.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <asio/post.hpp>

#include "cluster/bounds.h"
#include "cluster/control.h"
#include "cluster/fan_out.h"
#include "cluster/groups.h"
#include "cluster/replica_calls.h"
#include "cluster/rpc_methods.h"
#include "cluster/server.h"
#include "database/index_delete.h"
#include "database/pool.h"
#include "database/replica_list.h"
#include "database/schemas_lru.h"
#include "database/shard_group.h"
#include "endpoint.h"
#include "engine/sync.h"
#include "index_resolver_lru.h"
#include "manager.h"
#include "opts.h"
#include "task.hh"
#include "traceback.h"

using namespace std::chrono_literals;

namespace {

const test_utils::ReservedPort node_port;

// A free port for a cluster port, released: its acceptor binds without SO_REUSEPORT, beside no reservation.
int free_port() {
	const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	socklen_t len = sizeof(addr);
	if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
		std::fprintf(stderr, "FAIL: no free port\n");
		std::exit(1);
	}
	::close(fd);
	return ntohs(addr.sin_port);
}

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit = 10s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	return done();
}

// A node in this process, in the data directory `name` (kept when `keep`), with `shards` shards per new index; `open`:
// its cluster port opens at the start (the `open` marker a first `token create` writes), so its deletes leave tombstones.
class RunningNode {
public:
	explicit RunningNode(const std::string& name, bool keep = false, int shards = 1, bool open = false) {
		::signal(SIGPIPE, SIG_IGN);
		// What main() installs: a node takes SIGUSR2 to collect the threads' call stacks.
		struct sigaction sa;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART | SA_SIGINFO;
		sa.sa_sigaction = traceback::collect_callstack_sig_handler;
		::sigaction(SIGUSR2, &sa, nullptr);
		const auto root = std::filesystem::current_path() / name;
		if (!keep) {
			std::filesystem::remove_all(root);
		}
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		const auto port = std::to_string(node_port.port());
		const auto n_shards = std::to_string(shards);
		// A port of its own and no announcements, also for a closed node that a token create opens.
		std::vector<std::string> args = {"xapiand", "--port", port, "--name", "indexdelete", "-D", root.string(), "--shards", n_shards, "--processors", "1",
										 "--cluster-port", std::to_string(free_port()), "--no-multicast"};
		if (open) {
			std::filesystem::create_directories(root / ".xapiand" / "cluster");
			std::filesystem::permissions(root / ".xapiand" / "cluster", std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
			std::ofstream(root / ".xapiand" / "cluster" / "open");
		}
		std::vector<char*> argv;
		for (auto& arg : args) {
			argv.push_back(arg.data());
		}
		opts = parseOptions(static_cast<int>(argv.size()), argv.data());
		XapiandManager::make();
		thread_ = std::thread([] {
			try {
				XapiandManager::manager()->run();
			} catch (...) {
			}
		});
		ready_ = eventually([] { return XapiandManager::get_state() == XapiandManager::State::READY; }, 30s);
	}

	~RunningNode() {
		if (auto manager = XapiandManager::manager()) {
			const auto now = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
			manager->shutdown(now, now);
		}
		if (thread_.joinable()) {
			thread_.join();
		}
		XapiandManager::reset();
	}

	bool ready() const { return ready_; }

private:
	std::thread thread_;
	bool ready_ = false;
};

struct Response {
	int status = 0;
	std::string head, body;
};

// One request on a connection of its own.
Response call(const std::string& method, const std::string& path, const std::string& body = "") {
	Response out;
	const int fd = test_utils::connect_to(node_port.port());
	if (fd < 0) {
		return out;
	}
	timeval timeout{30, 0};
	::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	const auto request = method + " " + path + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
	::send(fd, request.data(), request.size(), 0);
	std::string response;
	char buf[4096];
	ssize_t n;
	while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
		response.append(buf, static_cast<std::size_t>(n));
	}
	::close(fd);
	if (response.size() > 12) {
		out.status = std::atoi(response.substr(9, 3).c_str());
	}
	const auto at = response.find("\r\n\r\n");
	out.head = response.substr(0, at);
	out.body = at == std::string::npos ? std::string() : response.substr(at + 4);
	return out;
}

bool ok(const Response& response) {
	return response.status >= 200 && response.status < 300;
}

void show(const char* what, const Response& response) {
	if (!ok(response)) {
		std::fprintf(stderr, "  %s: %d %s\n", what, response.status, response.body.substr(0, 300).c_str());
	}
}

// The index `index` after a delete, with `{"user": 7}` written to it: its schema types user anew (the deleted one's
// was text), and its settings read back.
void check_recreated(const std::string& index) {
	const auto put = call("PUT", "/" + index + "/1?commit", R"({"user": 7})");
	show("recreate", put);
	CHECK(ok(put));
	XapiandManager::invalidate_settings(index);   // its settings as stored, not as cached
	const auto got = call("GET", "/" + index + "/");
	show("settings", got);
	CHECK_EQ(got.status, 200);
	CHECK(got.body.find("\"text\"") == std::string::npos);
	CHECK(got.body.find("\"user\"") != std::string::npos);
	const auto doc = call("GET", "/" + index + "/1");
	show("document", doc);
	CHECK_EQ(doc.status, 200);
}

void write_old(const std::string& index) {
	for (int i = 1; i <= 3; ++i) {
		const auto put = call("PUT", "/" + index + "/" + std::to_string(i) + "?commit", R"({"user": "old", "message": "hello"})");
		show("write", put);
		CHECK(ok(put));
	}
}

// ---- F2 ----

// A write that arrives while a delete is between its drops and its settings delete waits for the delete's end, then
// makes a new index: settings stored, its own schema, its document.
void test_a_write_during_a_delete_waits_for_it() {
	write_old("race");
	task::event reached;
	task::event go;
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "dropped") {
			reached.set();
			co_await go;
		}
	};
	Response deleted;
	std::thread deleter([&] { deleted = call("DELETE", "/race/"); });
	CHECK(eventually([&] { return reached.is_set(); }));
	std::atomic<bool> written{false};
	Response put;
	std::thread writer([&] {
		put = call("PUT", "/race/1?commit", R"({"user": 7})");
		written = true;
	});
	std::this_thread::sleep_for(500ms);
	CHECK_FALSE(written.load());   // the write waits for the delete
	go.set();
	deleter.join();
	writer.join();
	index_delete::step = nullptr;
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);
	show("write", put);
	CHECK(ok(put));
	XapiandManager::invalidate_settings("race");
	const auto got = call("GET", "/race/");
	show("settings", got);
	CHECK_EQ(got.status, 200);
	CHECK(got.body.find("\"text\"") == std::string::npos);
	CHECK_EQ(call("GET", "/race/1").status, 200);
	CHECK_EQ(call("GET", "/race/2").status, 404);
}

// ---- F6 ----

// Whether the index at `index` is whole: shard files only with its settings document, and the other way round.
bool whole(const std::string& index) {
	bool files = false;
	std::error_code ec;
	if (std::filesystem::is_directory(index, ec)) {
		for (const auto& entry : std::filesystem::recursive_directory_iterator(index, ec)) {
			files = files || entry.path().filename() == "strata";
		}
	}
	XapiandManager::invalidate_settings(index);
	const auto settings = call("GET", "/.xapiand/indexes/" + index);
	if (files != (settings.status == 200)) {
		std::fprintf(stderr, "  %s: shard files %s, settings %d\n", index.c_str(), files ? "yes" : "no", settings.status);
	}
	return files == (settings.status == 200);
}

// A write whose schema lives in another user index (`_foreign`) saves it there, a write of that index: it holds that
// index's gate, so it waits for a delete of it, its leave's ack included, then makes it anew, settings and all, never
// shards without settings.
void test_a_foreign_schema_save_during_a_delete_waits_for_it() {
	const auto made = call("PUT", "/fa/", R"({"_schema": {"_type": "foreign/object", "_foreign": "fs/schema1"}})");
	show("foreign", made);
	CHECK(ok(made));
	const auto seed = call("PUT", "/fa/seed?commit", R"({"f0": "x"})");
	show("seed", seed);
	CHECK(ok(seed));
	CHECK_EQ(call("GET", "/fs/schema1").status, 200);
	task::event reached;
	task::event go;
	task::event acking;
	task::event ack;
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "dropped") {
			reached.set();
			co_await go;
		} else if (step == "acking") {
			acking.set();
			co_await ack;
		}
	};
	Response deleted;
	std::thread deleter([&] { deleted = call("DELETE", "/fs/"); });
	CHECK(eventually([&] { return reached.is_set(); }));
	std::atomic<bool> written{false};
	Response put;
	std::thread writer([&] {
		put = call("PUT", "/fa/w1?commit", R"({"f1": "x"})");   // a new field: the schema is saved into fs
		written = true;
	});
	std::this_thread::sleep_for(500ms);
	CHECK_FALSE(written.load());   // the save waits for the delete of fs
	go.set();
	CHECK(eventually([&] { return acking.is_set(); }));
	std::this_thread::sleep_for(500ms);
	CHECK_FALSE(written.load());   // and for its ack, which erases the tombstone the save would meet
	ack.set();
	deleter.join();
	writer.join();
	index_delete::step = nullptr;
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);
	show("write", put);
	CHECK(ok(put));
	CHECK(whole("fs"));
	CHECK_EQ(call("GET", "/fa/w1").status, 200);
}

// A foreign schema's save skips the view's gate and resolves with creates. Into a tombstoned index whose leave failed
// (its replica whole, its gate free) the placement answers deleted: the save answers 503 and the old incarnation's
// replica keeps its group. Once the leave ends the save answers 2xx into a new incarnation (one-delete D10, F1).
void test_a_foreign_save_into_a_tombstoned_index_is_refused() {
	auto* manager = XapiandManager::manager().get();
	auto& pool = *manager->database_pool;
	auto& server = *manager->cluster_server;
	const auto made = call("PUT", "/fb/", R"({"_schema": {"_type": "foreign/object", "_foreign": "ts/schema1"}})");
	show("foreign", made);
	CHECK(ok(made));
	CHECK(ok(call("PUT", "/fb/seed?commit", R"({"f0": "x"})")));
	const auto old_group = pool.live_group("ts");
	CHECK(old_group != 0);
	index_delete::step = [](std::string_view step) -> task::task<void> {
		if (step == "intent") {
			throw engine::Error(engine::errc::database, "the leave fails before its first drop");
		}
		co_return;
	};
	const auto deleted = call("DELETE", "/ts/");
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);   // the tombstone's commit decided it; the leave failed after
	const auto refused = call("PUT", "/fb/w1?commit", R"({"f1": "x"})");   // a new field: the schema is saved into ts
	std::fprintf(stderr, "  the save into the tombstoned index: %d %s\n", refused.status, refused.body.substr(0, 200).c_str());
	CHECK_EQ(refused.status, 503);
	// The placement refuses it, before the save opens the old replica; schemas_lru's record read is a later fence.
	CHECK(refused.body.find("Index ts is being deleted") != std::string::npos);
	CHECK_EQ(pool.live_group("ts"), old_group);   // the old incarnation's replica, still there, kept its group
	index_delete::step = nullptr;
	index_delete::met(pool, "ts", {server.node()});
	CHECK(eventually([&] { return pool.detached() == 0; }, 20s));
	CHECK(eventually([&] {
		return engine::sync_wait(server.read("ts", cluster::unrequested)).outcome == cluster::membership::RootRead::Outcome::absent;
	}, 10s));
	const auto saved = call("PUT", "/fb/w2?commit", R"({"f2": "x"})");
	show("save after the leave", saved);
	CHECK(ok(saved));
	const auto new_group = pool.live_group("ts");
	std::fprintf(stderr, "  ts's group: %llx before, %llx after; GET /ts/schema1 %d\n", static_cast<unsigned long long>(old_group),
		static_cast<unsigned long long>(new_group), call("GET", "/ts/schema1").status);
	CHECK(new_group != 0 && new_group != old_group);   // a new incarnation
	CHECK_EQ(call("GET", "/fb/w2").status, 200);
}

// A create the tombstone refuses writes nothing here. Each leave pauses at its ack: its replicas and settings are gone,
// its gate is free and the tombstone still stands. A foreign save into the index and a write of the index itself
// then answer 503 and leave no settings document (the write waits for the leaves, then is refused or makes a new
// index): a create places at the root before it writes anything here, so the index ends deleted or new, whole, its old
// documents not found, never settings with no record.
void test_a_create_the_tombstone_refuses_writes_nothing() {
	const auto made = call("PUT", "/fc/", R"({"_schema": {"_type": "foreign/object", "_foreign": "fz/schema1"}})");
	show("foreign", made);
	CHECK(ok(made));
	CHECK(ok(call("PUT", "/fc/seed?commit", R"({"f0": "x"})")));
	CHECK(ok(call("PUT", "/fz/99?commit", R"({"m": "old"})")));
	task::event reached;
	task::event go;
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "acking") {
			reached.set();
			co_await go;
		}
	};
	Response deleted;
	std::thread deleter([&] { deleted = call("DELETE", "/fz/"); });
	CHECK(eventually([&] { return reached.is_set(); }));
	const auto saved = call("PUT", "/fc/w1?commit", R"({"f1": "x"})");   // a new field: the schema is saved into fz
	std::fprintf(stderr, "  the foreign save at the ack: %d %s\n", saved.status, saved.body.substr(0, 160).c_str());
	CHECK_EQ(saved.status, 503);
	CHECK_EQ(call("GET", "/.xapiand/indexes/fz").status, 404);   // the refused save stored no settings
	Response own;
	std::thread writer([&] { own = call("PUT", "/fz/2?commit", R"({"user": 7})"); });   // waits for the holders' leaves
	std::this_thread::sleep_for(500ms);
	CHECK_EQ(call("GET", "/.xapiand/indexes/fz").status, 404);   // nor did the write of the index, waiting
	go.set();
	deleter.join();
	writer.join();
	auto& pool = *XapiandManager::manager()->database_pool;
	CHECK(eventually([&] { return pool.detached() == 0; }, 20s));
	index_delete::step = nullptr;
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);
	std::fprintf(stderr, "  the write of the index after the leave: %d %s\n", own.status, own.body.substr(0, 160).c_str());
	CHECK(own.status == 503 || ok(own));   // refused while the tombstone stood, or a new index after its erase
	CHECK(whole("fz"));
	CHECK_EQ(call("GET", "/.xapiand/indexes/fz").status, ok(own) ? 200 : 404);
	const auto marker = call("GET", "/fz/99");
	std::fprintf(stderr, "  the deleted index's document: %d %s\n", marker.status, marker.body.substr(0, 160).c_str());
	CHECK_EQ(marker.status, 404);   // the deleted index's documents are gone either way
	CHECK_EQ(call("GET", "/fc/seed").status, 200);   // the writer's own index keeps its acknowledged write
}

// A create its settings refuse is neither recorded at the root nor saved here: each refusal of the writable resolve runs
// before the place (docs/mechanisms/index-delete.md, "Refusals before the place"), so the refused index's DELETE
// answers 404 and it has no settings document. A refused change of an index keeps its settings, and a corrected create
// after a refusal takes its own shard count.
void test_a_refused_create_is_neither_recorded_nor_saved() {
	const std::string typed = R"("a": {"_type": "integer", "_value": 1})";
	struct Refusal { const char* index; int status; std::string body; };
	const Refusal refusals[] = {
		{"rs1", 412, R"({"_strict": true, "_settings": {"number_of_replicas": 0}, )" + typed + "}"},   // no number_of_shards
		{"rs2", 412, R"({"_strict": true, "_settings": {"number_of_shards": 2}, )" + typed + "}"},     // no number_of_replicas
		{"rs3", 412, R"({"_strict": true, )" + typed + "}"},                                            // no _settings
		{"rs4", 400, R"({"_strict": "yes", "a": 1})"},                                                 // _strict not boolean
		{"rs5", 400, R"({"_settings": {"number_of_shards": 0}, "a": 1})"},                             // invalid count
		{"rs6", 400, R"({"_settings": {"number_of_shards": "two"}, "a": 1})"},                         // count not integer
		{"rs7", 400, R"({"_settings": {"number_of_replicas": "one"}, "a": 1})"},                       // replicas not numeric
	};
	for (const auto& refusal : refusals) {
		const auto put = call("PUT", std::string("/") + refusal.index + "/1", refusal.body);
		const auto settings = call("GET", std::string("/.xapiand/indexes/") + refusal.index);
		const auto deleted = call("DELETE", std::string("/") + refusal.index + "/");
		std::fprintf(stderr, "  %s: PUT %d %s | settings %d | DELETE %d\n", refusal.index, put.status, put.body.substr(0, 100).c_str(), settings.status, deleted.status);
		CHECK_EQ(put.status, refusal.status);
		CHECK_EQ(settings.status, 404);   // nothing saved here
		CHECK_EQ(deleted.status, 404);    // nothing recorded at the root
	}

	// An index of 2 shards refuses 3 and keeps its 2.
	CHECK(ok(call("PUT", "/rs8/1", R"({"_settings": {"number_of_shards": 2, "number_of_replicas": 0}, "a": 1})")));
	CHECK_EQ(call("PUT", "/rs8/2", R"({"_settings": {"number_of_shards": 3}, "a": 1})").status, 400);
	const auto kept = call("GET", "/.xapiand/indexes/rs8");
	CHECK(kept.body.find(R"("number_of_shards":2)") != std::string::npos);

	// The corrected create of a refused index takes its own count, not the refused request's defaults.
	CHECK(ok(call("PUT", "/rs1/1", R"({"_strict": true, "_settings": {"number_of_shards": 3, "number_of_replicas": 0}, )" + typed + "}")));
	const auto corrected = call("GET", "/.xapiand/indexes/rs1");
	std::fprintf(stderr, "  rs1 corrected: settings %d %s\n", corrected.status, corrected.body.substr(0, 100).c_str());
	CHECK(corrected.body.find(R"("number_of_shards":3)") != std::string::npos);
}

// A read creates no index: a HEAD or a CHECK of a missing one leaves nothing on disk.
void test_a_read_creates_no_index() {
	CHECK_EQ(call("HEAD", "/nothere/1").status, 404);
	call("CHECK", "/nothere2/");
	CHECK_FALSE(std::filesystem::exists("nothere"));
	CHECK_FALSE(std::filesystem::exists("nothere2"));
}

// ---- F4 ----

// A schema load that read the deleted index's schema before the delete and inserts it after the delete forgot it
// caches nothing: a new index at the path types a reused field anew.
void test_a_schema_load_across_a_delete_caches_nothing() {
	write_old("stale");
	auto& schemas = *XapiandManager::manager()->schemas;
	schemas.forget("stale");   // the next read loads the schema
	std::atomic<int> arrivals{0};
	task::event reached;
	task::event go;
	schemas.before_foreign_insert = [&]() -> task::task<void> {
		if (arrivals++ == 0) {
			reached.set();
			co_await go;
		}
	};
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "forgotten") {
			go.set();   // the load inserts after the forget
		}
		co_return;
	};
	Response read;
	std::thread reader([&] { read = call("GET", "/stale/"); });
	CHECK(eventually([&] { return reached.is_set(); }));
	const auto deleted = call("DELETE", "/stale/");
	reader.join();
	schemas.before_foreign_insert = nullptr;
	index_delete::step = nullptr;
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);
	check_recreated("stale");
}

// The same for the index's settings: a settings read that read before the delete and inserts after it caches
// nothing, so the write that recreates the index stores its settings.
void test_a_settings_load_across_a_delete_caches_nothing() {
	write_old("stset");
	auto& resolver = *XapiandManager::manager()->index_settings_resolver;
	std::atomic<int> arrivals{0};
	task::event reached;
	task::event go;
	resolver.before_settings_store = [&]() -> task::task<void> {
		if (arrivals++ == 0) {
			reached.set();
			co_await go;
		}
	};
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "forgotten") {
			go.set();
		}
		co_return;
	};
	// A reload (a resolve's retry after a version conflict) reads the settings as they are, while they are cached.
	std::thread reader([&] { engine::sync_wait(resolver.resolve_index_settings("stset", cluster::unrequested, false, nullptr, true, false, false)); });
	CHECK(eventually([&] { return reached.is_set(); }));
	const auto deleted = call("DELETE", "/stset/");
	reader.join();
	resolver.before_settings_store = nullptr;
	index_delete::step = nullptr;
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);
	check_recreated("stset");
}

// A8 W2 (R2): a first write whose detached settings save is held answers 503 by its deadline; the save holds the
// index's gate for its own life, so a delete then waits for it, runs after it, and leaves no settings behind.
void test_a_delete_waits_for_a_settings_save_in_flight() {
	auto& resolver = *XapiandManager::manager()->index_settings_resolver;
	std::atomic<bool> reached{false};
	task::event release;
	resolver.before_settings_save = [&]() -> task::task<void> {
		reached = true;
		co_await release;
	};
	const auto put = call("PUT", "/w2race/1", R"({"user": "old"})");   // answers by its deadline, the save held
	show("write", put);
	CHECK_TRUE(reached.load());
	CHECK_EQ(put.status, 503);
	std::atomic<bool> ended{false};
	Response deleted;
	std::thread deleter([&] {
		deleted = call("DELETE", "/w2race/");
		ended = true;
	});
	std::this_thread::sleep_for(500ms);
	CHECK_FALSE(ended.load());   // the delete waits for the save in flight
	resolver.before_settings_save = nullptr;
	release.set();
	deleter.join();
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);
	XapiandManager::invalidate_settings("w2race");   // the settings as stored, not as cached
	CHECK_EQ(call("GET", "/.xapiand/indexes/w2race").status, 404);
	CHECK_EQ(call("GET", "/w2race/").status, 404);
}

// ---- F3 ----

const char* const crash_dir = "index_delete_crash_data";

// A two-shard index, deleted with a kill -9 at `step` (none: the delete ends).
[[noreturn]] void crash_child(const std::string& step) {
	RunningNode node(crash_dir, false, 2);
	if (!node.ready()) {
		std::_Exit(2);
	}
	write_old("crash");
	if (testh::failures != 0) {
		std::_Exit(3);
	}
	std::atomic<int> shards{0};
	index_delete::step = [step, &shards](std::string_view at) -> task::task<void> {
		if (at == step && (at != "shard" || shards++ == 0)) {
			::kill(::getpid(), SIGKILL);
		}
		co_return;
	};
	const auto deleted = call("DELETE", "/crash/");
	std::_Exit(deleted.status == 204 ? 0 : 4);
}

int intents_left();

// The restart: the delete is whole. The start alone finishes it (its reconcile): before any request the record reads
// absent at the node's own root, and no intent is left.
[[noreturn]] void restart_child() {
	RunningNode node(crash_dir, true, 2);
	if (!node.ready()) {
		std::fprintf(stderr, "  the restarted node never became ready\n");
		std::_Exit(2);
	}
	auto& records = XapiandManager::manager()->cluster_server->records();
	const auto erased = eventually([&] { return records.read_index("crash", cluster::unrequested).outcome == cluster::RecordRead::Outcome::absent; }, 10s);
	if (!erased) {
		std::fprintf(stderr, "  the start left the record\n");
	}
	CHECK(erased);
	CHECK_EQ(intents_left(), 0);
	CHECK_EQ(call("GET", "/crash/1").status, 404);
	CHECK_EQ(call("GET", "/crash/2").status, 404);
	const auto again = call("DELETE", "/crash/");
	show("second delete", again);
	CHECK_EQ(again.status, 404);
	check_recreated("crash");
	const auto dropped = std::string(".xapiand/groups") + ".deleted";
	std::error_code ec;
	if (std::filesystem::is_directory(dropped, ec)) {
		for (const auto& entry : std::filesystem::directory_iterator(dropped)) {
			const auto name = entry.path().filename().string();
			CHECK_FALSE(index_delete::intent_file(name));
		}
	}
	std::_Exit(testh::failures == 0 ? 0 : 1);
}

// ---- The start's leaves ----

// A reconcile run on the control loop, as the start runs it: the seconds until no detached task is left.
double reconcile_seconds() {
	auto& pool = *XapiandManager::manager()->database_pool;
	const auto began = std::chrono::steady_clock::now();
	pool.run_detached(index_delete::reconcile(pool));
	CHECK(eventually([&] { return pool.detached() == 0; }, 40s));
	return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
}

// A cluster of one with no tombstone pending: its leaves end at once, never retried for 30 s.
void test_a_cluster_of_one_has_no_leaves() {
	const auto seconds = reconcile_seconds();
	std::fprintf(stderr, "  the reconcile took %.1f s\n", seconds);
	CHECK(seconds < 3.0);
}

// The cluster server's stop ends the leaves' retries at once: a node's stop never waits 30 s on a root that is gone.
// Closed is the server's identity throughout; its own root is read through the quiesce (N18: the drain's schema
// reads; one-delete D2) and reads unknown once unbind closed it (N20: root() is the one answer).
void test_the_leaves_end_at_the_server_stop() {
	auto& server = *XapiandManager::manager()->cluster_server;
	using Outcome = cluster::membership::RootRead::Outcome;
	server.quiesce();
	CHECK(server.closed());
	CHECK(!cluster::open(server));
	CHECK(engine::sync_wait(server.record("x", cluster::rpc::Clock::now() + std::chrono::seconds(6))).outcome == Outcome::absent);
	CHECK(engine::sync_wait(server.read("x", cluster::unrequested)).outcome == Outcome::absent);
	CHECK(engine::sync_wait(server.shards("x", cluster::rpc::Clock::now() + cluster::request_budget)).outcome == cluster::IndexShards::Outcome::closed);
	const auto quiesced = engine::sync_wait(server.tombstones(cluster::unrequested));
	CHECK(quiesced.has_value() && quiesced->empty());
	CHECK(server.records().index_paths("", 0, cluster::rpc::Clock::now() + std::chrono::seconds(6)).has_value());
	server.unbind();
	CHECK(server.closed());
	CHECK(engine::sync_wait(server.record("x", cluster::rpc::Clock::now() + std::chrono::seconds(6))).outcome == Outcome::unknown);
	CHECK(engine::sync_wait(server.read("x", cluster::unrequested)).outcome == Outcome::unknown);
	CHECK(engine::sync_wait(server.shards("x", cluster::rpc::Clock::now() + cluster::request_budget)).outcome == cluster::IndexShards::Outcome::unknown);
	CHECK(!engine::sync_wait(server.tombstones(cluster::unrequested)).has_value());
	CHECK(!server.records().index_paths("", 0, cluster::rpc::Clock::now() + std::chrono::seconds(6)).has_value());
	const auto seconds = reconcile_seconds();
	std::fprintf(stderr, "  the reconcile took %.1f s\n", seconds);
	CHECK(seconds < 3.0);
}

// ---- N22 ----

// A leave whose root stops answering at its ack (the ack reads the root unknown): the DELETE, whose tombstone
// committed, answers 204, its own leave logged as unfinished; a detached leave (met) on a root that does not answer
// ends logged too, never aborting the process. unanswered() raises engine::Error, which is no std::exception.
void test_a_leave_the_root_does_not_answer_ends_logged() {
	auto* manager = XapiandManager::manager().get();
	CHECK(manager->cluster_server->port() != 0);   // an open cluster: a delete is a tombstone its holders leave
	auto& server = *manager->cluster_server;
	write_old("unasked");
	std::atomic<int> ackings{0};
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "acking" && ackings++ == 0) {
			std::thread([&] { server.quiesce(); }).join();   // the open node's root reads unknown from here
		}
		co_return;
	};
	const auto deleted = call("DELETE", "/unasked/");
	show("delete", deleted);
	CHECK_EQ(ackings.load(), 1);
	CHECK_EQ(deleted.status, 204);
	index_delete::step = nullptr;
	auto& pool = *manager->database_pool;
	index_delete::met(pool, "unasked", {server.node()});
	CHECK(eventually([&] { return pool.detached() == 0; }, 20s));
}

// ---- N24, C3: every detached failure answered ----

// A replica's found, join and leave whose step raises engine::Error (no std::exception) answer `internal`, logged, and
// the process lives: the leave's replica does not open (drop_local fails other than not_found). A detached task that
// raises it on the pool's control loop ends logged, and the pool's detached tasks end.
void test_a_replica_call_that_fails_answers_internal() {
	auto* manager = XapiandManager::manager().get();
	auto& pool = *manager->database_pool;
	auto& calls = *manager->replica_calls;
	write_old("unopened");
	std::optional<ReplicaList::Entry> listed;
	pool.replicas()->for_each([&](const ReplicaList::Entry& e) {
		if (e.path.find("unopened") != std::string::npos) {
			listed = e;
		}
	});
	CHECK(listed.has_value());
	if (!listed) {
		return;
	}
	struct Answer {
		std::atomic<bool> done{false};
		std::optional<cluster::rpc::ReplicaAnswer::Outcome> outcome;
		cluster::rpc::Status failure{};
	};
	const auto answered_internal = [](const char* what, const std::function<void(cluster::ReplicaCalls::Done)>& send) {
		auto answer = std::make_shared<Answer>();
		send([answer](cluster::ReplicaResult r) {
			answer->outcome = r.outcome;
			answer->failure = r.failure;
			answer->done = true;
		});
		CHECK(eventually([&] { return answer->done.load(); }, 20s));
		std::fprintf(stderr, "  the %s answered %s\n", what, !answer->done ? "nothing" : answer->outcome ? "an outcome" : answer->failure == cluster::rpc::Status::internal ? "internal" : "another failure");
		CHECK(!answer->outcome);
		CHECK(answer->failure == cluster::rpc::Status::internal);
	};
	pool.drop_step = [](std::string_view step) {
		if (step == "begin") {
			throw engine::Error(engine::errc::busy, "the replica does not open");
		}
	};
	answered_internal("leave", [&](cluster::ReplicaCalls::Done done) { calls.leave({listed->group, listed->member, 0}, std::move(done)); });
	pool.drop_step = nullptr;
	DatabasePool::replica_step = +[](std::string_view, std::string) -> task::task<void> {
		throw engine::Error(engine::errc::corrupt, "the replica's data failed its checks");
		co_return;
	};
	answered_internal("found", [&](cluster::ReplicaCalls::Done done) { calls.found({listed->path, listed->group, 1, 0}, cluster::unrequested, std::move(done)); });
	answered_internal("join", [&](cluster::ReplicaCalls::Done done) { calls.join({listed->path, listed->group, 1, 2, {}}, std::move(done)); });
	DatabasePool::replica_step = nullptr;
	pool.run_detached([]() -> task::task<void> {
		throw engine::Error(engine::errc::database, "a detached task failed");
		co_return;
	}());
	CHECK(eventually([&] { return pool.detached() == 0; }, 20s));
	write_old("alive");   // the process serves on
}

// ---- D8: the first token opens the port in place ----

cluster::ControlAnswer token_create() {
	return cluster::control_call(".xapiand/cluster/control.sock", "POST", "/:cluster/tokens");
}

// What a request under the first token may answer: 2xx, 404, or 503 with Retry-After (the schema move's hold).
bool answered_in_place(const Response& r) {
	return ok(r) || r.status == 404 || (r.status == 503 && r.head.find("Retry-After:") != std::string::npos);
}

// Writers, creates and deletes run across the first token on a closed node: the port opens in place, every answer
// is 2xx, 404 or 503 with Retry-After, and each acknowledged write reads back once the port is open.
void test_the_first_token_under_load_loses_no_write() {
	auto& server = *XapiandManager::manager()->cluster_server;
	CHECK(server.closed());
	std::atomic<bool> stop{false};
	std::mutex mutex;
	std::vector<std::string> acked, wrong;
	const auto record = [&](const std::string& what, const Response& r, bool keep) {
		std::lock_guard hold(mutex);
		if (!answered_in_place(r)) {
			wrong.push_back(what + ": " + std::to_string(r.status) + " " + r.body.substr(0, 120));
		} else if (keep && ok(r)) {
			acked.push_back(what);
		}
	};
	std::vector<std::thread> load;
	for (int w = 0; w != 2; ++w) {
		load.emplace_back([&, w] {
			for (int n = 0; !stop.load(); ++n) {
				const auto path = "/kept" + std::to_string(w) + "/" + std::to_string(n);
				record(path, call("PUT", path + "?commit", R"({"user": "kept"})"), true);
			}
		});
	}
	load.emplace_back([&] {
		for (int n = 0; !stop.load(); ++n) {
			const auto path = "/fresh" + std::to_string(n) + "/1";
			record(path, call("PUT", path + "?commit", R"({"user": "fresh"})"), true);
		}
	});
	load.emplace_back([&] {
		for (int n = 0; !stop.load(); ++n) {
			const auto index = "/gone" + std::to_string(n % 3) + "/";
			record(index + "1", call("PUT", index + "1?commit", R"({"user": "gone"})"), false);
			record("DELETE " + index, call("DELETE", index), false);
		}
	});
	std::this_thread::sleep_for(100ms);
	const auto token = token_create();
	std::this_thread::sleep_for(200ms);
	stop = true;
	for (auto& t : load) {
		t.join();
	}
	if (token.status != 200) {
		std::fprintf(stderr, "  the token create: %d %s\n", token.status, token.body.substr(0, 200).c_str());
	}
	CHECK_EQ(token.status, 200);
	CHECK(!server.closed());
	CHECK(server.port() != 0);   // bound and listening
	CHECK_EQ(token_create().status, 200);   // the open node mints at its root
	for (const auto& line : wrong) {
		std::fprintf(stderr, "  answered out of place: %s\n", line.c_str());
	}
	CHECK(wrong.empty());
	std::size_t lost = 0;
	for (const auto& path : acked) {
		const auto got = call("GET", path);
		if (got.status != 200) {
			std::fprintf(stderr, "  lost %s: %d %s\n", path.c_str(), got.status, got.body.substr(0, 120).c_str());
			++lost;
		}
	}
	CHECK(!acked.empty());
	CHECK_EQ(lost, 0u);
	CHECK(ok(call("PUT", "/after/1?commit", R"({"user": "after"})")));
}

void in_node(void (*fn)(), const char* dir, bool open = false);

// The load test over `rounds` closed nodes (INDEX_DELETE_TOKEN_ROUNDS, default 50), each its own child.
void test_the_first_token_under_load_rounds() {
	const char* env = std::getenv("INDEX_DELETE_TOKEN_ROUNDS");
	const int rounds = env != nullptr ? std::atoi(env) : 50;
	for (int round = 0; round != rounds; ++round) {
		const int before = testh::failures;
		in_node(test_the_first_token_under_load_loses_no_write, "index_delete_token_load_data", false);
		if (testh::failures != before) {
			std::fprintf(stderr, "  round %d of %d failed\n", round + 1, rounds);
			return;
		}
	}
}

// ---- Two founders of one replica ----

std::atomic<bool> founds_held{false}, founds_go{false};

task::task<void> hold_founds(std::string_view call, std::string) {
	if (call != "found") {
		co_return;
	}
	founds_held = true;
	while (!founds_go.load()) {
		co_await task::sleep_for(5ms);
	}
}

// A create's placement founds each shard (found_replica, held), and a second create, told the index is placed, opens
// a shard and founds it too (the open's found). The open's check of the path finds nothing, releases the placement's
// founds and waits, 2 s at most, for the placement's found to write the path's marker: then both create it
// exclusively. Each founder checks and writes under the path's lock, so the placement's found waits for the open's
// and finds its marker: both writes answer.
void test_two_founders_of_a_replica_both_answer() {
	auto& pool = *XapiandManager::manager()->database_pool;
	CHECK(XapiandManager::manager()->cluster_server->closed());
	std::mutex mtx;
	std::condition_variable cv;
	std::string held;   // the path the open's found checks first
	bool marked = false, waited_out = false;
	DatabasePool::create_step = [&](std::string_view step, std::string_view path) {
		std::lock_guard<std::mutex> lk(mtx);
		if (step == "marker" && !held.empty() && path == held) {
			marked = true;
			cv.notify_all();
		}
	};
	pool.directory_ops.exists = [&](const std::string& path) {
		std::unique_lock<std::mutex> lk(mtx);
		if (held.empty() && path.find("twofounders") != std::string::npos && !founds_go.load()) {
			held = path;
			const bool there = std::filesystem::exists(path);
			founds_go = true;
			waited_out = !cv.wait_for(lk, 2s, [&] { return marked; });
			return there;
		}
		return std::filesystem::exists(path);
	};
	DatabasePool::replica_step = &hold_founds;
	Response first, second;
	std::thread placer([&] { first = call("PUT", "/twofounders/1?commit", R"({"user": "one"})"); });
	CHECK(eventually([] { return founds_held.load(); }, 20s));
	second = call("PUT", "/twofounders/2?commit", R"({"user": "two"})");
	founds_go = true;
	placer.join();
	DatabasePool::replica_step = nullptr;
	pool.directory_ops.exists = nullptr;
	DatabasePool::create_step = nullptr;
	std::fprintf(stderr, "  the open's found checked %s, then %s\n", held.c_str(), waited_out ? "waited 2 s: the placement's found waited for it" : "the placement's found wrote its marker");
	std::fprintf(stderr, "  the placing PUT: %d %s\n", first.status, first.body.substr(0, 200).c_str());
	std::fprintf(stderr, "  the opening PUT: %d %s\n", second.status, second.body.substr(0, 200).c_str());
	CHECK(!held.empty());
	CHECK(first.status >= 200 && first.status < 300);
	CHECK(second.status >= 200 && second.status < 300);
	CHECK_EQ(call("GET", "/twofounders/1").status, 200);
	CHECK_EQ(call("GET", "/twofounders/2").status, 200);
}

// ---- R6 ----

// Two leaves at the last holder: the DELETE's own, paused at its ack under its remove gate (its replicas dropped), and
// a second, which waits at that gate. The first's ack erases the record and frees the gate; the second then reads the
// erased or re-created record and acks nothing, and a write re-creates the index: the new record and its replica stay.
// A second leave that reads the tombstone while the first's ack is pending acks it again: two acks, or a stale erase.
void test_a_stale_leave_keeps_a_recreated_index() {
	auto* manager = XapiandManager::manager().get();
	CHECK(manager->cluster_server->port() != 0);   // an open cluster: a delete is a tombstone its holders leave
	write_old("again");
	std::atomic<int> ackings{0};
	task::event first_at, first_go, second_waits;
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "acking" && ackings++ == 0) {
			first_at.set();
			co_await first_go;
		}
	};
	index_delete::counted = [&](std::string_view) -> task::task<void> {
		if (first_at.is_set()) {
			second_waits.set();   // the second leave counted at the gate the first holds
		}
		co_return;
	};
	Response deleted;
	std::thread deleter([&] { deleted = call("DELETE", "/again/"); });
	CHECK(eventually([&] { return first_at.is_set(); }));
	auto& pool = *manager->database_pool;
	CHECK(pool.gates().deleting("again"));   // the first acks under its gate
	std::atomic<bool> second_ended{false};
	std::atomic<bool> second_left{true};
	pool.run_detached([](DatabasePool& pool, std::atomic<bool>& ended, std::atomic<bool>& left) -> task::task<void> {
		try {
			left = co_await index_delete::run(pool, "again", cluster::unrequested, {}, false);
		} catch (const std::exception& exc) {
			std::fprintf(stderr, "  the second leave: %s\n", exc.what());
		}
		ended = true;
	}(pool, second_ended, second_left));
	CHECK(eventually([&] { return second_waits.is_set(); }));
	CHECK(!second_ended.load());   // it waits: the first holds the gate
	first_go.set();
	deleter.join();
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);
	check_recreated("again");
	CHECK(eventually([&] { return second_ended.load(); }, 20s));
	index_delete::step = nullptr;
	index_delete::counted = nullptr;
	CHECK(!second_left.load());   // it left nothing: the tombstone no longer named this node
	CHECK_EQ(ackings.load(), 1);  // and acked nothing
	XapiandManager::invalidate_settings("again");
	const auto doc = call("GET", "/again/1");
	show("the re-created document", doc);
	CHECK_EQ(doc.status, 200);
	const auto got = call("GET", "/again/");
	show("the re-created settings", got);
	CHECK_EQ(got.status, 200);
	CHECK(got.body.find("\"user\"") != std::string::npos);
}

// ---- N9 ----

// A cluster DELETE whose root read finds no record answers 404 and touches nothing (no record, no stamp, no step).
// Paused after that read, a create makes the index: the DELETE then answers 404, and the new record, its replica and
// its document stay. A DELETE that falls back to resolving the path drops the create's replica.
void test_an_absent_delete_keeps_a_create_made_meanwhile() {
	auto* manager = XapiandManager::manager().get();
	CHECK(manager->cluster_server->port() != 0);   // an open cluster: the root's record decides
	task::event absent_at, absent_go;
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "absent") {
			absent_at.set();
			co_await absent_go;
		}
	};
	Response deleted;
	std::thread deleter([&] { deleted = call("DELETE", "/meanwhile/"); });
	const bool paused = eventually([&] { return absent_at.is_set(); });
	CHECK(paused);
	if (paused) {
		check_recreated("meanwhile");
	}
	absent_go.set();
	deleter.join();
	index_delete::step = nullptr;
	show("delete", deleted);
	CHECK_EQ(deleted.status, 404);
	XapiandManager::invalidate_settings("meanwhile");
	const auto doc = call("GET", "/meanwhile/1");
	show("the created document", doc);
	CHECK_EQ(doc.status, 200);
	const auto got = call("GET", "/meanwhile/");
	show("the created settings", got);
	CHECK_EQ(got.status, 200);
	CHECK(got.body.find("\"user\"") != std::string::npos);
}

// ---- A root write answered unknown is read back (delete-unknown-reread) ----

// The fault seam on the root write `write` of index `index`: its first `faulted` sends answered unknown by `mode`. It
// keeps each send's number and whether any was made at or past its deadline.
class Faults {
public:
	Faults(std::string write, std::string index, index_delete::Fault mode, int faulted = 1) {
		index_delete::fault = [this, write = std::move(write), index = std::move(index), mode, faulted](std::string_view w, std::string_view path, int send, std::chrono::steady_clock::time_point deadline) {
			if (w != write || path != index) {
				return index_delete::Fault::none;
			}
			std::lock_guard<std::mutex> lk(mtx_);
			sends_.push_back(send);
			late_ = late_ || std::chrono::steady_clock::now() >= deadline;
			return static_cast<int>(sends_.size()) <= faulted ? mode : index_delete::Fault::none;
		};
	}
	~Faults() { index_delete::fault = nullptr; }

	std::vector<int> sends() const {
		std::lock_guard<std::mutex> lk(mtx_);
		return sends_;
	}
	bool late() const {
		std::lock_guard<std::mutex> lk(mtx_);
		return late_;
	}

private:
	mutable std::mutex mtx_;
	std::vector<int> sends_;
	bool late_ = false;
};

std::string numbers(const std::vector<int>& sends) {
	std::string out;
	for (const auto send : sends) {
		out += (out.empty() ? "" : ",") + std::to_string(send);
	}
	return "[" + out + "]";
}

using RootOutcome = cluster::membership::RootRead::Outcome;

RootOutcome root_read(const std::string& index) {
	return engine::sync_wait(XapiandManager::manager()->cluster_server->read(index, cluster::unrequested)).outcome;
}

// index_delete::run of `index` on the pool's control loop, waited for: its answer, or the error it raised.
struct Ran {
	std::optional<bool> answer;
	std::string raised;
};
Ran run_delete(const std::string& index, cluster::WaitBound bound, bool coordinator) {
	auto& pool = *XapiandManager::manager()->database_pool;
	auto out = std::make_shared<Ran>();
	auto ended = std::make_shared<std::atomic<bool>>(false);
	pool.run_detached([](DatabasePool& pool, std::string index, cluster::WaitBound bound, bool coordinator, std::shared_ptr<Ran> out, std::shared_ptr<std::atomic<bool>> ended) -> task::task<void> {
		try {
			out->answer = co_await index_delete::run(pool, index, bound, {}, coordinator);
		} catch (const engine::Error& error) {
			out->raised = error.description();
		} catch (const std::exception& exc) {
			out->raised = exc.what();
		}
		ended->store(true);
	}(pool, index, bound, coordinator, out, ended));
	CHECK(eventually([&] { return ended->load(); }, 20s));
	return *out;
}

// A DELETE whose tombstone answers unknown reads the record again: after `committed` it finds the tombstone and answers
// 204, after `lost` it finds the record at the stamp and sends once more, at that stamp. Either way the index is gone,
// its record erased by the leave, the tombstone sent at most twice and inside the request's deadline.
void test_an_unknown_tombstone_is_read_back() {
	CHECK(XapiandManager::manager()->cluster_server->port() != 0);   // an open cluster: a delete is a tombstone
	for (const auto mode : {index_delete::Fault::committed, index_delete::Fault::lost}) {
		const std::string index = mode == index_delete::Fault::committed ? "tombcommitted" : "tomblost";
		write_old(index);
		Faults faults("tombstone", index, mode);
		const auto deleted = call("DELETE", "/" + index + "/");
		const auto sends = faults.sends();
		std::fprintf(stderr, "  %s: DELETE %d, tombstone sends %s\n", index.c_str(), deleted.status, numbers(sends).c_str());
		show("delete", deleted);
		CHECK_EQ(deleted.status, 204);
		CHECK(sends == (mode == index_delete::Fault::committed ? std::vector<int>{0} : std::vector<int>{0, 1}));
		CHECK_FALSE(faults.late());
		CHECK(root_read(index) == RootOutcome::absent);   // the leave, inline, erased it
		CHECK_EQ(call("GET", "/" + index + "/1").status, 404);
		CHECK_EQ(call("DELETE", "/" + index + "/").status, 404);
	}
}

// A tombstone whose every send answers unknown is sent twice, never more, and the DELETE answers 503 naming the outcome
// unknown; nothing was sent, so the index serves whole.
void test_an_unknown_tombstone_is_sent_once_more() {
	write_old("tombtwice");
	Faults faults("tombstone", "tombtwice", index_delete::Fault::lost, 100);
	const auto deleted = call("DELETE", "/tombtwice/");
	const auto sends = faults.sends();
	std::fprintf(stderr, "  DELETE %d (%s), tombstone sends %s\n", deleted.status, deleted.body.substr(0, 200).c_str(), numbers(sends).c_str());
	CHECK_EQ(deleted.status, 503);
	CHECK(deleted.body.find("outcome is unknown") != std::string::npos);
	CHECK(sends == (std::vector<int>{0, 1}));
	CHECK_FALSE(faults.late());
	CHECK(root_read("tombtwice") == RootOutcome::present);
	CHECK_EQ(call("GET", "/tombtwice/1").status, 200);
}

// A tombstone answered unknown is not sent again past the request's deadline: the read after its first send finds the
// record at the stamp, the step before the second send outlasts the 2 s bound, and the delete raises not_available
// with nothing sent again.
void test_an_unknown_tombstone_is_not_sent_past_the_deadline() {
	write_old("tomblate");
	Faults faults("tombstone", "tomblate", index_delete::Fault::lost, 100);
	const auto deadline = std::chrono::steady_clock::now() + 2s;
	std::atomic<int> tombstonings{0};
	index_delete::step = [&](std::string_view step) -> task::task<void> {
		if (step == "tombstoning" && tombstonings++ == 1) {
			std::this_thread::sleep_until(deadline + 100ms);   // the reactor held past the bound, after the read
		}
		co_return;
	};
	const auto ran = run_delete("tomblate", cluster::testing::Bounds::until(deadline), true);
	index_delete::step = nullptr;
	const auto sends = faults.sends();
	CHECK_EQ(tombstonings.load(), 2);   // the second send's step: its read answered inside the bound
	std::fprintf(stderr, "  the delete: %s, tombstone sends %s\n", ran.answer ? (*ran.answer ? "true" : "false") : ran.raised.c_str(), numbers(sends).c_str());
	CHECK_FALSE(ran.answer.has_value());
	CHECK(ran.raised.find("did not answer") != std::string::npos);
	CHECK(sends == (std::vector<int>{0}));
	CHECK(root_read("tomblate") == RootOutcome::present);
	CHECK_EQ(call("GET", "/tomblate/1").status, 200);
}

// A leave whose ack answers unknown reads the record again. The DELETE's own leave, its ack `lost`, finds this node
// still named and acks once more: the record is erased when the DELETE answers. A holder's leave (a relayed DELETE),
// its ack `committed` on a tombstone a failed leave left, finds the record erased and answers that it left.
void test_an_unknown_ack_is_read_back() {
	CHECK(XapiandManager::manager()->cluster_server->port() != 0);   // an open cluster: a delete is a tombstone its holders leave
	{
		write_old("acklost");
		Faults faults("ack", "acklost", index_delete::Fault::lost);
		const auto deleted = call("DELETE", "/acklost/");
		const auto sends = faults.sends();
		std::fprintf(stderr, "  acklost: DELETE %d, ack sends %s\n", deleted.status, numbers(sends).c_str());
		CHECK_EQ(deleted.status, 204);
		CHECK(sends == (std::vector<int>{0, 1}));
		CHECK_FALSE(faults.late());
		CHECK(root_read("acklost") == RootOutcome::absent);
	}
	write_old("ackcommitted");
	index_delete::step = [](std::string_view step) -> task::task<void> {
		if (step == "acking") {
			throw engine::Error(engine::errc::internal, "the test: the leave fails before its ack");
		}
		co_return;
	};
	const auto deleted = call("DELETE", "/ackcommitted/");
	index_delete::step = nullptr;
	CHECK_EQ(deleted.status, 204);
	CHECK(root_read("ackcommitted") == RootOutcome::present);   // the tombstone, naming this node
	Faults faults("ack", "ackcommitted", index_delete::Fault::committed);
	const auto ran = run_delete("ackcommitted", cluster::unrequested, false);
	const auto sends = faults.sends();
	std::fprintf(stderr, "  ackcommitted: the leave %s, ack sends %s\n", ran.answer ? (*ran.answer ? "true" : "false") : ran.raised.c_str(), numbers(sends).c_str());
	CHECK(ran.answer == std::optional<bool>(true));
	CHECK(sends == (std::vector<int>{0}));
	CHECK_FALSE(faults.late());
	CHECK(root_read("ackcommitted") == RootOutcome::absent);
	CHECK_EQ(call("GET", "/ackcommitted/1").status, 404);
}

// A schema save answered unknown reads the record again: after `committed` the record holds the schema sent at a newer
// version, the save made; after `lost` it is at the stamp sent and is sent once more. The write answers, its field in
// the schema and its document read back.
void test_an_unknown_schema_save_is_read_back() {
	CHECK(XapiandManager::manager()->cluster_server->port() != 0);   // an open cluster: the schema is the root's record
	for (const auto mode : {index_delete::Fault::committed, index_delete::Fault::lost}) {
		const std::string index = mode == index_delete::Fault::committed ? "schemacommitted" : "schemalost";
		write_old(index);
		Faults faults("schema", index, mode);
		const auto put = call("PUT", "/" + index + "/4?commit", R"({"added": 7})");
		const auto sends = faults.sends();
		std::fprintf(stderr, "  %s: PUT %d, schema sends %s\n", index.c_str(), put.status, numbers(sends).c_str());
		show("write", put);
		CHECK(ok(put));
		CHECK(sends == (mode == index_delete::Fault::committed ? std::vector<int>{0} : std::vector<int>{0, 1}));
		CHECK_FALSE(faults.late());
		const auto got = call("GET", "/" + index + "/");
		CHECK_EQ(got.status, 200);
		CHECK(got.body.find("\"added\"") != std::string::npos);
		CHECK(got.body.find("\"message\"") != std::string::npos);
		CHECK_EQ(call("GET", "/" + index + "/4").status, 200);
	}
}

// An ack whose every send answers unknown is sent twice, never more: the leave raises naming the ack, and the
// tombstone stays. The DELETE's own leave logs it (the tombstone committed: 204); a holder's leave raises it.
void test_an_unknown_ack_is_sent_once_more() {
	write_old("acktwice");
	Faults faults("ack", "acktwice", index_delete::Fault::lost, 100);
	const auto deleted = call("DELETE", "/acktwice/");
	std::fprintf(stderr, "  DELETE %d, ack sends %s\n", deleted.status, numbers(faults.sends()).c_str());
	CHECK_EQ(deleted.status, 204);
	CHECK(faults.sends() == (std::vector<int>{0, 1}));
	CHECK(root_read("acktwice") == RootOutcome::present);   // the tombstone, still naming this node
	const auto ran = run_delete("acktwice", cluster::unrequested, false);
	const auto sends = faults.sends();
	std::fprintf(stderr, "  the leave: %s, ack sends %s\n", ran.answer ? (*ran.answer ? "true" : "false") : ran.raised.c_str(), numbers(sends).c_str());
	CHECK_FALSE(ran.answer.has_value());
	CHECK(ran.raised.find("did not answer the leave's ack") != std::string::npos);
	CHECK(sends == (std::vector<int>{0, 1, 0, 1}));
	CHECK_FALSE(faults.late());
	CHECK(root_read("acktwice") == RootOutcome::present);
}

// A DELETE whose tombstone committed and answered unknown, paused there while a holder's leave erases the record, and
// for `anew` a write makes the index again: the read after it finds no record (204) or a record of another group (204,
// nothing sent: the new index and its document stay). A re-send there deletes the new index.
void test_an_unknown_tombstone_reads_the_delete_made() {
	CHECK(XapiandManager::manager()->cluster_server->port() != 0);   // an open cluster: a delete is a tombstone
	for (const bool anew : {false, true}) {
		const std::string index = anew ? "tombanew" : "tombgone";
		write_old(index);
		Faults faults("tombstone", index, index_delete::Fault::committed);
		task::event reached;
		task::event go;
		index_delete::step = [&](std::string_view step) -> task::task<void> {
			if (step == "unknown") {
				reached.set();
				co_await go;
			}
		};
		Response deleted;
		std::thread deleter([&] { deleted = call("DELETE", "/" + index + "/"); });
		const bool paused = eventually([&] { return reached.is_set(); });
		CHECK(paused);
		if (paused) {
			const auto left = run_delete(index, cluster::unrequested, false);   // the holder's leave: its ack erases the record
			CHECK(left.answer == std::optional<bool>(true));
			CHECK(root_read(index) == RootOutcome::absent);
			if (anew) {
				check_recreated(index);
			}
		}
		go.set();
		deleter.join();
		index_delete::step = nullptr;
		const auto sends = faults.sends();
		std::fprintf(stderr, "  %s: DELETE %d, tombstone sends %s\n", index.c_str(), deleted.status, numbers(sends).c_str());
		show("delete", deleted);
		CHECK_EQ(deleted.status, 204);
		CHECK(sends == (std::vector<int>{0}));
		CHECK(root_read(index) == (anew ? RootOutcome::present : RootOutcome::absent));
		const auto doc = call("GET", "/" + index + "/1");
		show("the document", doc);
		CHECK_EQ(doc.status, anew ? 200 : 404);
	}
}

// A DELETE paused before its tombstone's send while a racing DELETE tombstones the index: its send, at the stamp it
// read, conflicts, and the read after it finds the racing delete's tombstone (its leave failed), no record, or (`anew`)
// a record a write made since. Each answers 204, nothing sent again; the new index and its document stay.
void test_a_tombstone_that_conflicted_reads_the_delete_made() {
	CHECK(XapiandManager::manager()->cluster_server->port() != 0);   // an open cluster: a delete is a tombstone
	for (const std::string meanwhile : {"tombstone", "absent", "anew"}) {
		const std::string index = "raced" + meanwhile;
		write_old(index);
		Faults faults("tombstone", index, index_delete::Fault::none);   // counts the sends
		std::atomic<int> tombstonings{0};
		std::atomic<int> ackings{0};
		std::atomic<int> unknowns{0};
		task::event reached;
		task::event go;
		index_delete::step = [&](std::string_view step) -> task::task<void> {
			if (step == "tombstoning" && tombstonings++ == 0) {
				reached.set();
				co_await go;
			} else if (step == "acking" && meanwhile == "tombstone" && ackings++ == 0) {
				throw engine::Error(engine::errc::internal, "the test: the racing delete's leave fails before its ack");
			} else if (step == "unknown") {
				++unknowns;
			}
		};
		Response deleted;
		std::thread deleter([&] { deleted = call("DELETE", "/" + index + "/"); });
		const bool paused = eventually([&] { return reached.is_set(); });
		CHECK(paused);
		if (paused) {
			const auto raced = call("DELETE", "/" + index + "/");
			show("the racing delete", raced);
			CHECK_EQ(raced.status, 204);
			CHECK(root_read(index) == (meanwhile == "tombstone" ? RootOutcome::present : RootOutcome::absent));
			if (meanwhile == "anew") {
				check_recreated(index);
			}
		}
		go.set();
		deleter.join();
		index_delete::step = nullptr;
		const auto sends = faults.sends();
		std::fprintf(stderr, "  %s: DELETE %d, tombstone sends %s\n", index.c_str(), deleted.status, numbers(sends).c_str());
		show("delete", deleted);
		CHECK_EQ(deleted.status, 204);
		CHECK(sends == (std::vector<int>{0, 0}));   // the racing delete's, then this one's, which conflicted
		CHECK_EQ(unknowns.load(), 0);   // a conflict, not an unknown answer
		CHECK(root_read(index) == (meanwhile == "anew" ? RootOutcome::present : RootOutcome::absent));
		const auto doc = call("GET", "/" + index + "/1");
		show("the document", doc);
		CHECK_EQ(doc.status, meanwhile == "anew" ? 200 : 404);
	}
}

template <typename F>
int run_child(F&& body, std::chrono::seconds limit = 120s) {
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		testh::failures = 0;   // the child's own
		body();
		std::_Exit(99);
	}
	int status = 0;
	const auto began = std::chrono::steady_clock::now();
	pid_t done = 0;
	while ((done = ::waitpid(pid, &status, WNOHANG)) == 0 && std::chrono::steady_clock::now() - began < limit) {
		std::this_thread::sleep_for(20ms);
	}
	if (done == 0) {
		::kill(pid, SIGKILL);
		::waitpid(pid, &status, 0);
		return -2;
	}
	if (WIFSIGNALED(status)) {
		return -WTERMSIG(status);
	}
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// ---- N13 ----

// Whether `index` keeps its shard files (an engine directory under it).
bool has_files(const std::string& index) {
	std::error_code ec;
	if (std::filesystem::is_directory(index, ec)) {
		for (const auto& entry : std::filesystem::recursive_directory_iterator(index, ec)) {
			if (entry.path().filename() == "strata") {
				return true;
			}
		}
	}
	return false;
}

// The delete intents left in the pool's dropped directory.
int intents_left() {
	const auto dropped = XapiandManager::manager()->database_pool->dropped_directory();
	std::error_code ec;
	int n = 0;
	if (std::filesystem::is_directory(dropped, ec)) {
		for (const auto& entry : std::filesystem::directory_iterator(dropped, ec)) {
			if (index_delete::intent_file(entry.path().filename().string())) {
				std::fprintf(stderr, "  an intent left: %s\n", entry.path().filename().c_str());
				++n;
			}
		}
	}
	return n;
}

// An open cluster's DELETE after the cluster server's stop (as join() stops it before the HTTP drain) reads the root
// as unknown, never as its own root: it answers 503 and touches nothing. The shard files stay with no intent, and
// after a restart the record and the documents read. A delete that takes no answer for "own root" drops the files and
// leaves an intent whose replay erases the record.
void test_a_delete_after_the_cluster_stop_touches_nothing() {
	const char* dir = "index_delete_stopped_data";
	const int first = run_child([&] {
		RunningNode node(dir, false, 1, true);
		if (!node.ready()) {
			std::_Exit(2);
		}
		CHECK(XapiandManager::manager()->cluster_server->port() != 0);
		write_old("late");
		CHECK(has_files("late"));
		XapiandManager::manager()->cluster_server->stop();
		const auto deleted = call("DELETE", "/late/");
		std::fprintf(stderr, "  the DELETE after the stop: %d %s\n", deleted.status, deleted.body.substr(0, 200).c_str());
		CHECK_EQ(deleted.status, 503);
		CHECK(has_files("late"));
		CHECK_EQ(intents_left(), 0);
		// N17: the stop leaves the server of an open cluster, never a closed one: a read resolves no local shards for
		// a recorded index (on several nodes, local-only or a 404) but answers 503.
		auto& server = *XapiandManager::manager()->cluster_server;
		CHECK(!server.closed());
		CHECK(cluster::open(server));
		// N21: a create's placement after the stop names the stop, not a start or a swap.
		cluster::Placement placed;
		server.records().place_index("fresh", 1, 1, cluster::unrequested, [&](cluster::Placement p) { placed = std::move(p); });
		std::fprintf(stderr, "  a placement after the stop: %s\n", placed.reason.c_str());
		CHECK(placed.outcome == cluster::Placement::Outcome::unknown);
		CHECK_EQ(placed.reason, std::string("the cluster's node is stopping"));
		for (const auto& [method, path] : {std::pair{"GET", "/late/1"}, std::pair{"GET", "/late/:count"}, std::pair{"GET", "/late/:search"}}) {
			const auto read = call(method, path);
			std::fprintf(stderr, "  %s %s after the stop: %d %s\n", method, path, read.status, read.body.substr(0, 200).c_str());
			CHECK_EQ(read.status, 503);
		}
		std::fflush(nullptr);
		std::_Exit(testh::failures == 0 ? 0 : 1);   // no teardown: the data stays as the DELETE left it
	});
	if (first != 0) {
		std::fprintf(stderr, "  the first child ended with %d\n", first);
	}
	CHECK_EQ(first, 0);
	const int second = run_child([&] {
		RunningNode node(dir, true, 1, true);
		if (!node.ready()) {
			std::_Exit(2);
		}
		Response doc;
		CHECK(eventually([&] { doc = call("GET", "/late/1"); return doc.status == 200; }, 20s));
		show("the document after the restart", doc);
		const auto count = call("GET", "/late/:count");
		show("the count after the restart", count);
		CHECK_EQ(count.status, 200);
		CHECK(count.body.find("\"total\":3") != std::string::npos || count.body.find("\"total\": 3") != std::string::npos);
		CHECK_EQ(intents_left(), 0);
		std::fflush(nullptr);
		std::_Exit(testh::failures == 0 ? 0 : 1);
	});
	if (second != 0) {
		std::fprintf(stderr, "  the restart's child ended with %d\n", second);
	}
	CHECK_EQ(second, 0);
	std::filesystem::remove_all(dir);
}

// A closed cluster of one's drain after its quiesce (join() quiesces before the HTTP drain): the node is its own root
// until unbind, so every request reads it so, the reads, a pattern, a write, a create and the DELETE alike. Each
// mutation completes, or answers non-2xx touching nothing; after a restart the files, the record and the intents
// agree with the answer. A record drop that reads the root as gone after the delete dropped the files answers 503
// with the files gone and an intent left, and the index is gone at the next start.
void test_a_closed_cluster_drain_completes_at_its_own_root() {
	const char* dir = "index_delete_closed_quiesced_data";
	struct Outcomes {
		bool put = false, fresh = false, deleted = false;
	};
	auto* outcomes = static_cast<Outcomes*>(::mmap(nullptr, sizeof(Outcomes), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0));
	CHECK(outcomes != MAP_FAILED);
	*outcomes = {};
	const int first = run_child([&] {
		RunningNode node(dir, false, 1, false);
		if (!node.ready()) {
			std::_Exit(2);
		}
		auto& server = *XapiandManager::manager()->cluster_server;
		CHECK(server.closed());
		write_old("late");
		write_old("keep");
		server.quiesce();
		for (const auto& [method, path] : {std::pair{"GET", "/late/1"}, std::pair{"GET", "/late/:count"}, std::pair{"GET", "/late/:search?q=user:old"}, std::pair{"GET", "/k*/:count"}}) {
			const auto read = call(method, path);
			std::fprintf(stderr, "  %s %s after the quiesce: %d %s\n", method, path, read.status, read.body.substr(0, 200).c_str());
			CHECK_EQ(read.status, 200);
		}
		const auto put = call("PUT", "/keep/9?commit", R"({"user": "new"})");
		std::fprintf(stderr, "  PUT /keep/9 after the quiesce: %d %s\n", put.status, put.body.substr(0, 200).c_str());
		outcomes->put = ok(put);
		const auto fresh = call("PUT", "/fresh/1?commit", R"({"user": "new"})");
		std::fprintf(stderr, "  PUT /fresh/1 after the quiesce: %d %s\n", fresh.status, fresh.body.substr(0, 200).c_str());
		outcomes->fresh = ok(fresh);
		CHECK_EQ(has_files("fresh"), ok(fresh));
		const auto deleted = call("DELETE", "/late/");
		std::fprintf(stderr, "  DELETE /late/ after the quiesce: %d %s\n", deleted.status, deleted.body.substr(0, 200).c_str());
		outcomes->deleted = ok(deleted);
		CHECK_EQ(has_files("late"), !ok(deleted));   // deleted whole, or touched nothing
		CHECK_EQ(intents_left(), 0);
		std::fflush(nullptr);
		std::_Exit(testh::failures == 0 ? 0 : 1);   // no teardown: the data stays as the requests left it
	});
	if (first != 0) {
		std::fprintf(stderr, "  the first child ended with %d\n", first);
	}
	CHECK_EQ(first, 0);
	const Outcomes seen = *outcomes;
	::munmap(outcomes, sizeof(Outcomes));
	std::fprintf(stderr, "  after the quiesce: write %s, create %s, delete %s\n", seen.put ? "done" : "refused", seen.fresh ? "done" : "refused", seen.deleted ? "done" : "refused");
	CHECK(seen.put && seen.fresh && seen.deleted);   // the closed node's own root stays open until unbind
	const int second = run_child([&] {
		RunningNode node(dir, true, 1, false);
		if (!node.ready()) {
			std::_Exit(2);
		}
		CHECK_EQ(intents_left(), 0);
		using Read = cluster::RecordRead::Outcome;
		const auto record = XapiandManager::manager()->cluster_server->records().read_index("late", cluster::unrequested);
		CHECK(record.outcome == (seen.deleted ? Read::absent : Read::present));
		Response doc;
		CHECK(eventually([&] { doc = call("GET", "/late/1"); return doc.status == (seen.deleted ? 404 : 200); }, 20s));
		show("the deleted index's document after the restart", doc);
		const auto count = call("GET", "/late/:count");
		std::fprintf(stderr, "  GET /late/:count after the restart: %d %s\n", count.status, count.body.substr(0, 200).c_str());
		if (!seen.deleted) {
			CHECK(count.body.find("\"total\":3") != std::string::npos || count.body.find("\"total\": 3") != std::string::npos);
		}
		CHECK_EQ(call("GET", "/keep/9").status, seen.put ? 200 : 404);
		CHECK_EQ(call("GET", "/keep/1").status, 200);
		CHECK_EQ(call("GET", "/fresh/1").status, seen.fresh ? 200 : 404);
		std::fflush(nullptr);
		std::_Exit(testh::failures == 0 ? 0 : 1);
	});
	if (second != 0) {
		std::fprintf(stderr, "  the restart's child ended with %d\n", second);
	}
	CHECK_EQ(second, 0);
	std::filesystem::remove_all(dir);
}

void test_a_delete_killed_at_each_step_is_whole_after_a_restart() {
	for (const char* step : {"committed", "intent", "shard", "dropped", "settings", "forgotten", "removed", "acking", "(none)"}) {
		const int killed = run_child([&] { crash_child(step); });
		if (killed != (std::string(step) == "(none)" ? 0 : -SIGKILL)) {
			std::fprintf(stderr, "  the killed child ended with %d\n", killed);
		}
		CHECK(std::string(step) == "(none)" ? killed == 0 : killed == -SIGKILL);
		const int restarted = run_child([] { restart_child(); });
		if (restarted == 0) {
			std::fprintf(stderr, "  killed at %s: whole\n", step);
		} else {
			// The restart's exit code, or minus the signal that ended it.
			std::fprintf(stderr, "  killed at %s: NOT WHOLE, the restart ended with %d\n", step, restarted);
		}
		CHECK_EQ(restarted, 0);
	}
	std::filesystem::remove_all(crash_dir);
}

// D2 (D212): a finish fails past its drop (at "dropped": the record gone, the settings not yet), answers 500, keeps its
// intent and releases the gate; a PUT creates the index again. The process dies with no stop, and the start resumes
// the intent: it drops only the group it names, so the later index's document, settings and record survive.
void test_a_resumed_intent_keeps_a_later_group() {
	const char* dir = "index_delete_later_group_data";
	const int first = run_child([&] {
		RunningNode node(dir, false, 1, false);
		if (!node.ready()) {
			std::_Exit(2);
		}
		write_old("later");
		index_delete::step = [](std::string_view step) -> task::task<void> {
			if (step == "dropped") {
				throw engine::Error(engine::errc::internal, "the test: the finish fails past its drop");
			}
			co_return;
		};
		const auto deleted = call("DELETE", "/later/");
		CHECK(eventually([] { return XapiandManager::manager()->database_pool->detached() == 0; }, 20s));
		index_delete::step = nullptr;
		std::fprintf(stderr, "  DELETE with its leave failing past the drop: %d, intents %d\n", deleted.status, intents_left());
		CHECK_EQ(deleted.status, 204);   // the tombstone's commit decided it
		CHECK_EQ(intents_left(), 1);
		const auto put = call("PUT", "/later/7?commit", R"({"user": "new"})");   // the settings documents stay: the same schema
		show("the PUT after the failed finish", put);
		CHECK(ok(put));
		CHECK_EQ(call("GET", "/later/7").status, 200);
		std::fflush(nullptr);
		std::_Exit(testh::failures == 0 ? 0 : 1);   // a crash: no stop, the intent kept
	});
	if (first != 0) {
		std::fprintf(stderr, "  the first child ended with %d\n", first);
	}
	CHECK_EQ(first, 0);
	const int second = run_child([&] {
		RunningNode node(dir, true, 1, false);
		if (!node.ready()) {
			std::_Exit(2);
		}
		CHECK_TRUE(eventually([] { return intents_left() == 0; }, 20s));
		Response doc;
		CHECK(eventually([&] { doc = call("GET", "/later/7"); return doc.status == 200; }, 20s));
		std::fprintf(stderr, "  after the restart: GET /later/7 %d, intents %d\n", doc.status, intents_left());
		const auto got = call("GET", "/later/");
		show("the later index's settings", got);
		CHECK_EQ(got.status, 200);
		CHECK_EQ(call("GET", "/later/2").status, 404);   // the deleted index's
		std::fflush(nullptr);
		std::_Exit(testh::failures == 0 ? 0 : 1);
	});
	if (second != 0) {
		std::fprintf(stderr, "  the restart's child ended with %d\n", second);
	}
	CHECK_EQ(second, 0);
	std::filesystem::remove_all(dir);
}

// X3 (one-delete A2): a two-shard index on a closed node whose leave fails after its first shard's drop, the second
// shard's replica left. While the leave fails, a write to either shard answers 503 (the tombstone fences the path);
// once it is cleared each write is acknowledged into a new incarnation, and after a restart every one reads 200, the
// old groups are gone and no intent is left.
void test_a_write_after_a_failed_leave_is_never_dropped() {
	const char* dir = "index_delete_x3_data";
	const int ids = 10;   // enough documents to reach both shards
	const int first = run_child([&] {
		RunningNode node(dir, false, 2, false);
		if (!node.ready()) {
			std::_Exit(2);
		}
		auto& pool = *XapiandManager::manager()->database_pool;
		for (int i = 0; i != ids; ++i) {
			CHECK(ok(call("PUT", "/x3/old" + std::to_string(i) + "?commit", R"({"user": "old"})")));
		}
		const auto g1 = pool.live_group("x3/.__1"), g2 = pool.live_group("x3/.__2");
		CHECK(g1 != 0 && g2 != 0);
		static std::atomic<int> shards{0};
		index_delete::step = [](std::string_view step) -> task::task<void> {
			if (step == "shard" && shards.fetch_add(1) == 0) {
				throw engine::Error(engine::errc::internal, "the test: the leave fails after its first shard");
			}
			co_return;
		};
		const auto deleted = call("DELETE", "/x3/");
		CHECK_EQ(deleted.status, 204);
		CHECK_EQ(pool.live_group("x3/.__1"), 0u);   // the first shard dropped
		CHECK_EQ(pool.live_group("x3/.__2"), g2);   // the second left
		index_delete::step = [](std::string_view step) -> task::task<void> {
			if (step == "shard") {
				throw engine::Error(engine::errc::internal, "the test: the leave still fails");
			}
			co_return;
		};
		int fenced = 0;
		for (int i = 0; i != ids; ++i) {
			const auto put = call("PUT", "/x3/new" + std::to_string(i) + "?commit", R"({"user": "new"})");
			fenced += put.status == 503;
			if (put.status != 503) {
				std::fprintf(stderr, "  a write while the leave fails: %d %s\n", put.status, put.body.substr(0, 200).c_str());
			}
		}
		CHECK_EQ(fenced, ids);
		CHECK(eventually([&] { return pool.detached() == 0; }, 20s));
		index_delete::step = nullptr;
		for (int i = 0; i != ids; ++i) {
			const auto put = call("PUT", "/x3/new" + std::to_string(i) + "?commit", R"({"user": "new"})");
			show("a write after the leave", put);
			CHECK(ok(put));
		}
		const auto n1 = pool.live_group("x3/.__1"), n2 = pool.live_group("x3/.__2");
		std::fprintf(stderr, "  groups: %llx %llx before, %llx %llx after\n", static_cast<unsigned long long>(g1), static_cast<unsigned long long>(g2),
			static_cast<unsigned long long>(n1), static_cast<unsigned long long>(n2));
		CHECK(n1 != 0 && n1 != g1 && n1 != g2);
		CHECK(n2 != 0 && n2 != g1 && n2 != g2);
		std::fflush(nullptr);
		std::_Exit(testh::failures == 0 ? 0 : 1);   // a crash: no stop
	});
	CHECK_EQ(first, 0);
	const int second = run_child([&] {
		RunningNode node(dir, true, 2, false);
		if (!node.ready()) {
			std::_Exit(2);
		}
		CHECK_TRUE(eventually([] { return intents_left() == 0; }, 20s));
		CHECK(eventually([] { return XapiandManager::manager()->database_pool->detached() == 0; }, 20s));
		int read = 0;
		for (int i = 0; i != ids; ++i) {
			read += call("GET", "/x3/new" + std::to_string(i)).status == 200;
			CHECK_EQ(call("GET", "/x3/old" + std::to_string(i)).status, 404);
		}
		std::fprintf(stderr, "  after the restart: %d of %d acknowledged writes read\n", read, ids);
		CHECK_EQ(read, ids);
		std::fflush(nullptr);
		std::_Exit(testh::failures == 0 ? 0 : 1);
	});
	CHECK_EQ(second, 0);
	std::filesystem::remove_all(dir);
}

// D212: a failure before the drop begins (here at the step after the intent's write) drops nothing and leaves no
// intent. A recorded index's DELETE commits its tombstone first: it answers 204, its leave logged as unfinished, and
// the next request that meets the tombstone leaves it. A node-local index's DELETE answers the failure and serves
// whole. Neither holds a gate after.
void test_a_failure_before_the_drop_leaves_no_intent() {
	auto& pool = *XapiandManager::manager()->database_pool;
	write_old("predrop");
	write_old(".predrop");
	index_delete::step = [](std::string_view step) -> task::task<void> {
		if (step == "intent") {
			throw engine::Error(engine::errc::internal, "the test: the delete fails before its drop");
		}
		co_return;
	};
	const auto deleted = call("DELETE", "/predrop/");
	const auto local = call("DELETE", "/.predrop/");
	index_delete::step = nullptr;
	std::fprintf(stderr, "  DELETE failing before its drop: %d, node-local %d, intents %d\n", deleted.status, local.status, intents_left());
	CHECK_EQ(deleted.status, 204);
	CHECK_EQ(local.status, 500);
	CHECK_EQ(intents_left(), 0);
	CHECK(eventually([&] { return pool.detached() == 0; }));
	CHECK_EQ(pool.gates().size(), 0u);
	CHECK_EQ(call("GET", "/.predrop/1").status, 200);
	CHECK(eventually([&] { return call("GET", "/predrop/1").status == 404; }));   // the tombstone met: left
	CHECK(eventually([&] { return pool.detached() == 0; }));
	CHECK_EQ(intents_left(), 0);
}

// ---- A8 N1, A5 S13: a nudge ends by the request's bound ----

// A8 N1: a nudge asks each peer holder to leave by the request's deadline when it comes before the ask's own 5 s.
void test_a_nudge_asks_its_peers_by_the_request_deadline() {
	auto& pool = *XapiandManager::manager()->database_pool;
	auto& server = *XapiandManager::manager()->cluster_server;
	std::mutex mtx;
	std::vector<std::chrono::steady_clock::time_point> asked;
	index_delete::asking = [&](std::uint64_t, std::chrono::steady_clock::time_point deadline) {
		std::lock_guard lk(mtx);
		asked.push_back(deadline);
	};
	const auto start = std::chrono::steady_clock::now();
	const auto deadline = start + 1s;
	engine::sync_wait(index_delete::gone(pool, "nudged", {server.node() + 1}, cluster::testing::Bounds::until(deadline)));
	const auto took = std::chrono::steady_clock::now() - start;
	index_delete::asking = nullptr;
	std::lock_guard lk(mtx);
	CHECK_EQ(asked.size(), 1u);
	CHECK(!asked.empty() && asked[0] <= deadline);   // the request's, not the ask's own 5 s
	CHECK(took < 3s);
}

// A5 S13: a write that meets a tombstone while this node's leave of it runs (the delete's own, held at its ack) joins
// that leave by its deadline: one leave per path, not one per request, and the write runs once the leave ends.
void test_a_write_meeting_a_tombstone_runs_no_second_leave() {
	auto* manager = XapiandManager::manager().get();
	CHECK(manager->cluster_server->port() != 0);   // an open cluster: a delete is a tombstone its holders leave
	auto& pool = *manager->database_pool;
	write_old("deduped");
	std::atomic<int> ackings{0};
	auto held = std::make_shared<task::event>();
	index_delete::step = [&ackings, held](std::string_view step) -> task::task<void> {
		if (step == "acking") {
			++ackings;
			co_await *held;
		}
	};
	Response deleted;
	std::thread deleter([&] { deleted = call("DELETE", "/deduped/"); });
	CHECK(eventually([&] { return ackings.load() == 1; }, 10s));   // the delete's leave holds the tombstone
	std::thread releaser([held] {   // the delete's leave acks 1 s into the write's wait
		std::this_thread::sleep_for(1s);
		held->set();
	});
	const auto start = std::chrono::steady_clock::now();
	const auto put = call("PUT", "/deduped/9", R"({"user": "new"})");
	const auto took = std::chrono::steady_clock::now() - start;
	show("write", put);
	CHECK_EQ(ackings.load(), 1);   // no second leave
	CHECK(ok(put));                // it waited for the leave it joined, then wrote
	CHECK(took >= 900ms && took < 5s);
	releaser.join();
	deleter.join();
	show("delete", deleted);
	CHECK_EQ(deleted.status, 204);
	index_delete::step = nullptr;
	CHECK(eventually([&] { return pool.detached() == 0; }, 20s));
}

// A node in a child, for a case that runs in it; `open`: its cluster port open.
void in_node(void (*fn)(), const char* dir, bool open) {
	const int code = run_child([&] {
		RunningNode node(dir, false, 1, open);
		if (!node.ready()) {
			std::_Exit(2);
		}
		fn();
		std::_Exit(testh::failures == 0 ? 0 : 1);
	});
	if (code != 0) {
		std::fprintf(stderr, "  the node's child ended with %d\n", code);
	}
	CHECK_EQ(code, 0);
	std::filesystem::remove_all(dir);
}

}  // namespace

int main(int argc, char** argv) {
	struct Case { const char* name; void (*fn)(); };
	const Case cases[] = {
		{"test_a_write_during_a_delete_waits_for_it", [] { in_node(test_a_write_during_a_delete_waits_for_it, "index_delete_race_data"); }},
		{"test_a_schema_load_across_a_delete_caches_nothing", [] { in_node(test_a_schema_load_across_a_delete_caches_nothing, "index_delete_schema_data"); }},
		{"test_a_settings_load_across_a_delete_caches_nothing", [] { in_node(test_a_settings_load_across_a_delete_caches_nothing, "index_delete_settings_data"); }},
		{"test_a_delete_waits_for_a_settings_save_in_flight", [] { in_node(test_a_delete_waits_for_a_settings_save_in_flight, "index_delete_settings_save_data"); }},
		{"test_a_foreign_schema_save_during_a_delete_waits_for_it", [] { in_node(test_a_foreign_schema_save_during_a_delete_waits_for_it, "index_delete_foreign_data"); }},
		{"test_a_foreign_save_into_a_tombstoned_index_is_refused (closed)", [] { in_node(test_a_foreign_save_into_a_tombstoned_index_is_refused, "index_delete_tombstoned_save_data"); }},
		{"test_a_foreign_save_into_a_tombstoned_index_is_refused (open)", [] { in_node(test_a_foreign_save_into_a_tombstoned_index_is_refused, "index_delete_tombstoned_save_data", true); }},
		{"test_a_create_the_tombstone_refuses_writes_nothing (closed)", [] { in_node(test_a_create_the_tombstone_refuses_writes_nothing, "index_delete_refused_create_data"); }},
		{"test_a_create_the_tombstone_refuses_writes_nothing (open)", [] { in_node(test_a_create_the_tombstone_refuses_writes_nothing, "index_delete_refused_create_data", true); }},
		{"test_a_refused_create_is_neither_recorded_nor_saved (closed)", [] { in_node(test_a_refused_create_is_neither_recorded_nor_saved, "index_delete_refused_settings_data"); }},
		{"test_a_refused_create_is_neither_recorded_nor_saved (open)", [] { in_node(test_a_refused_create_is_neither_recorded_nor_saved, "index_delete_refused_settings_data", true); }},
		{"test_a_read_creates_no_index", [] { in_node(test_a_read_creates_no_index, "index_delete_read_data"); }},
		{"test_a_cluster_of_one_has_no_leaves", [] { in_node(test_a_cluster_of_one_has_no_leaves, "index_delete_one_data"); }},
		{"test_the_leaves_end_at_the_server_stop", [] { in_node(test_the_leaves_end_at_the_server_stop, "index_delete_stop_data"); }},
		{"test_a_leave_the_root_does_not_answer_ends_logged", [] { in_node(test_a_leave_the_root_does_not_answer_ends_logged, "index_delete_unasked_data", true); }},
		{"test_a_nudge_asks_its_peers_by_the_request_deadline", [] { in_node(test_a_nudge_asks_its_peers_by_the_request_deadline, "index_delete_nudged_data", true); }},
		{"test_a_write_meeting_a_tombstone_runs_no_second_leave", [] { in_node(test_a_write_meeting_a_tombstone_runs_no_second_leave, "index_delete_deduped_data", true); }},
		{"test_a_replica_call_that_fails_answers_internal", [] { in_node(test_a_replica_call_that_fails_answers_internal, "index_delete_failing_data", true); }},
		{"test_the_first_token_under_load_loses_no_write", test_the_first_token_under_load_rounds},
		{"test_two_founders_of_a_replica_both_answer", [] { in_node(test_two_founders_of_a_replica_both_answer, "index_delete_two_founders_data"); }},
		{"test_a_stale_leave_keeps_a_recreated_index", [] { in_node(test_a_stale_leave_keeps_a_recreated_index, "index_delete_stale_leave_data", true); }},
		{"test_an_absent_delete_keeps_a_create_made_meanwhile", [] { in_node(test_an_absent_delete_keeps_a_create_made_meanwhile, "index_delete_absent_data", true); }},
		{"test_a_delete_after_the_cluster_stop_touches_nothing", test_a_delete_after_the_cluster_stop_touches_nothing},
		{"test_a_closed_cluster_drain_completes_at_its_own_root", test_a_closed_cluster_drain_completes_at_its_own_root},
		{"test_a_delete_killed_at_each_step_is_whole_after_a_restart", test_a_delete_killed_at_each_step_is_whole_after_a_restart},
		{"test_a_resumed_intent_keeps_a_later_group", test_a_resumed_intent_keeps_a_later_group},
		{"test_a_write_after_a_failed_leave_is_never_dropped", test_a_write_after_a_failed_leave_is_never_dropped},
		{"test_a_failure_before_the_drop_leaves_no_intent", [] { in_node(test_a_failure_before_the_drop_leaves_no_intent, "index_delete_predrop_data"); }},
		{"test_an_unknown_tombstone_is_read_back", [] { in_node(test_an_unknown_tombstone_is_read_back, "index_delete_unknown_tombstone_data", true); }},
		{"test_an_unknown_tombstone_is_sent_once_more", [] { in_node(test_an_unknown_tombstone_is_sent_once_more, "index_delete_unknown_twice_data", true); }},
		{"test_an_unknown_tombstone_is_not_sent_past_the_deadline", [] { in_node(test_an_unknown_tombstone_is_not_sent_past_the_deadline, "index_delete_unknown_late_data", true); }},
		{"test_an_unknown_ack_is_read_back", [] { in_node(test_an_unknown_ack_is_read_back, "index_delete_unknown_ack_data", true); }},
		{"test_an_unknown_ack_is_sent_once_more", [] { in_node(test_an_unknown_ack_is_sent_once_more, "index_delete_unknown_ack_twice_data", true); }},
		{"test_an_unknown_tombstone_reads_the_delete_made", [] { in_node(test_an_unknown_tombstone_reads_the_delete_made, "index_delete_unknown_made_data", true); }},
		{"test_a_tombstone_that_conflicted_reads_the_delete_made", [] { in_node(test_a_tombstone_that_conflicted_reads_the_delete_made, "index_delete_conflicted_data", true); }},
		{"test_an_unknown_schema_save_is_read_back", [] { in_node(test_an_unknown_schema_save_is_read_back, "index_delete_unknown_schema_data", true); }},
	};
	for (const auto& c : cases) {
		if (argc > 1 && std::string(c.name).find(argv[1]) == std::string::npos) {
			continue;
		}
		const int before = testh::failures;
		c.fn();
		std::fprintf(stderr, "%s %s\n", testh::failures == before ? "ok  " : "FAIL", c.name);
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
