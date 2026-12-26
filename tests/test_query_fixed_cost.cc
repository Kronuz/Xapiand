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

// The request path's per-request fixed cost, cut by mechanism (docs/design/query-fixed-cost.md): what a request
// finds kept instead of building it again, through a node's HTTP port, and that every answer stays the same.

#include "test_harness.h"
#include "utils_node.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "database/data.h"
#include "database/flags.h"
#include "database/handler.h"
#include "database/index_delete.h"
#include "database/schema.h"
#include "endpoint.h"
#include "engine/sync.h"
#include "index_resolver_lru.h"
#include "manager.h"
#include "opts.h"
#include "server/search_views.h"
#include "task.hh"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;

namespace fs = std::filesystem;

namespace {

// The node of this process, in `name` under the working directory, its HTTP port reserved while it lives.
class RunningNode {
public:
	explicit RunningNode(const std::string& name) {
		::signal(SIGPIPE, SIG_IGN);
		struct sigaction sa;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART | SA_SIGINFO;
		sa.sa_sigaction = traceback::collect_callstack_sig_handler;
		::sigaction(SIGUSR2, &sa, nullptr);

		const auto root = fs::current_path() / name;
		fs::remove_all(root);
		fs::create_directories(root / ".xapiand");
		fs::current_path(root);
		Endpoint::cwd = root.string() + "/";

		std::vector<std::string> args = {"xapiand", "--port", std::to_string(port_.port()), "--name", "fixedcost", "-D", root.string(), "--shards", "1", "--processors", "1", "--no-multicast"};
		std::vector<char*> argv;
		for (auto& arg : args) {
			argv.push_back(arg.data());
		}
		opts = parseOptions(static_cast<int>(argv.size()), argv.data());
		XapiandManager::make();
		thread_ = std::thread([this] {
			try {
				XapiandManager::manager()->run();
			} catch (const SystemExit&) {
			}
			exited_ = true;
		});
		const auto end = std::chrono::steady_clock::now() + 30s;
		while (!exited_.load() && XapiandManager::get_state() != XapiandManager::State::READY && std::chrono::steady_clock::now() < end) {
			std::this_thread::sleep_for(5ms);
		}
		ready_ = !exited_.load() && XapiandManager::get_state() == XapiandManager::State::READY;
	}

	~RunningNode() {
		if (auto manager = XapiandManager::manager()) {
			const auto now = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
			manager->shutdown(now, now);
		}
		if (thread_.joinable()) {
			thread_.join();
		}
		fs::current_path(fs::current_path().parent_path());
		XapiandManager::reset();
	}

	bool ready() const { return ready_; }
	int port() const { return port_.port(); }

private:
	test_utils::ReservedPort port_;
	std::thread thread_;
	bool ready_ = false;
	std::atomic<bool> exited_{false};
};

struct Response {
	int status = 0;
	std::string head, body;

	// The value of header `name` (any case), empty when absent.
	std::string header(std::string_view name) const {
		std::string lower(head);
		std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		std::string key = "\r\n" + std::string(name) + ":";
		std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		const auto at = lower.find(key);
		if (at == std::string::npos) {
			return {};
		}
		auto from = at + key.size();
		while (from < head.size() && head[from] == ' ') {
			++from;
		}
		return head.substr(from, head.find("\r\n", from) - from);
	}
};

// One keep-alive connection: its requests are served by one reactor, in order.
class Connection {
public:
	explicit Connection(int port) : fd_(test_utils::connect_to(port)) {
		timeval timeout{30, 0};
		::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	}
	~Connection() {
		if (fd_ >= 0) {
			::close(fd_);
		}
	}
	Connection(const Connection&) = delete;
	Connection& operator=(const Connection&) = delete;

	Response call(const std::string& method, const std::string& path, const std::string& body = "", const std::string& headers = "") {
		const auto request = method + " " + path + " HTTP/1.1\r\nHost: x\r\n" + headers + (body.empty() ? std::string() : "Content-Type: application/json\r\n") + "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
		::send(fd_, request.data(), request.size(), 0);
		Response out;
		std::size_t end;
		while ((end = buffer_.find("\r\n\r\n")) == std::string::npos && fill()) { }
		if (end == std::string::npos) {
			return out;
		}
		out.head = buffer_.substr(0, end);
		buffer_.erase(0, end + 4);
		out.status = out.head.size() > 12 ? std::atoi(out.head.substr(9, 3).c_str()) : 0;
		const auto length = static_cast<std::size_t>(std::atoll(out.header("Content-Length").c_str()));
		while (method != "HEAD" && buffer_.size() < length && fill()) { }
		if (method != "HEAD") {
			out.body = buffer_.substr(0, length);
			buffer_.erase(0, std::min(length, buffer_.size()));
		}
		return out;
	}

private:
	bool fill() {
		char buf[8192];
		const auto n = ::recv(fd_, buf, sizeof(buf), 0);
		if (n <= 0) {
			return false;
		}
		buffer_.append(buf, static_cast<std::size_t>(n));
		return true;
	}

	int fd_;
	std::string buffer_;
};

bool ok(const Response& response) {
	return response.status >= 200 && response.status < 300;
}

void show(const char* what, const Response& response) {
	if (!ok(response)) {
		std::fprintf(stderr, "  %s: %d %s\n", what, response.status, response.body.substr(0, 300).c_str());
	}
}

// ---- change 1: the built Accept set ----

// A reactor builds the Accept set of a header value once: the requests that send it again share the set and are
// answered alike, each by the type it names; a request with no Accept takes the default set, built never.
void test_an_accept_value_is_built_once_per_reactor() {
	RunningNode node("query_fixed_cost_accept");
	REQUIRE(node.ready());
	Connection conn(node.port());
	const auto put = conn.call("PUT", "/accept/1?commit", R"({"user": "one", "n": 1})");
	show("put", put);
	REQUIRE(ok(put));

	const auto before = request_caches::accept_sets_built();
	const auto indented = conn.call("GET", "/accept/1", "", "Accept: application/json;indent=3\r\n");
	CHECK_EQ(indented.status, 200);
	CHECK_EQ(indented.header("Content-Type"), "application/json; charset=utf-8");
	CHECK_EQ(indented.body, R"({"user":"one","n":1,"_id":1,"_version":1})");   // an indent applies only to a fallback type
	const auto msgpack = conn.call("GET", "/accept/1", "", "Accept: application/x-msgpack\r\n");
	CHECK_EQ(msgpack.status, 200);
	CHECK(msgpack.header("Content-Type").find("msgpack") != std::string::npos);   // one of MessagePack's types
	const auto rejected = conn.call("GET", "/accept/1", "", "Accept: image/png\r\n");
	CHECK_EQ(rejected.status, 406);
	CHECK_EQ(request_caches::accept_sets_built(), before + 3);

	for (int i = 0; i < 5; ++i) {
		const auto again = conn.call("GET", "/accept/1", "", "Accept: application/json;indent=3\r\n");
		CHECK_EQ(again.status, 200);
		CHECK_EQ(again.header("Content-Type"), indented.header("Content-Type"));
		CHECK_EQ(again.body, indented.body);
		const auto packed = conn.call("GET", "/accept/1", "", "Accept: application/x-msgpack\r\n");
		CHECK_EQ(packed.body, msgpack.body);
		CHECK_EQ(conn.call("GET", "/accept/1", "", "Accept: image/png\r\n").body, rejected.body);
	}
	const auto plain = conn.call("GET", "/accept/1");
	CHECK_EQ(plain.status, 200);
	CHECK_EQ(plain.header("Content-Type"), "application/json; charset=utf-8");
	const auto bodied = conn.call("SEARCH", "/accept/", R"({"_query": {"user": "one"}})");
	CHECK_EQ(bodied.status, 200);
	CHECK_EQ(bodied.header("Content-Type"), "application/json; charset=utf-8");   // the body's type, from the default set
	CHECK_EQ(request_caches::accept_sets_built(), before + 3);
}

// ---- change 2: the gates' read fast path ----

// One request on a connection of its own (a request that waits must not hold up the others).
Response call(int port, const std::string& method, const std::string& path, const std::string& body = "") {
	Connection conn(port);
	return conn.call(method, path, body);
}

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit = 10s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	return done();
}

// A read passes its gates at once while no delete is pending anywhere; while one is held, a read of its index waits
// for its end and answers by what it left (not found, then the recreated index), and a read of any other index (one
// nested in it or holding it) passes and answers as before.
void test_a_read_waits_out_a_pending_delete_and_passes_at_once_otherwise() {
	RunningNode node("query_fixed_cost_gates");
	REQUIRE(node.ready());
	const int port = node.port();
	for (const auto* path : {"/gates/1?commit", "/gates/user/1?commit", "/other/1?commit"}) {
		const auto put = call(port, "PUT", path, R"({"user": "one"})");
		show("put", put);
		REQUIRE(ok(put));
	}
	const auto quiet = request_caches::quiet_passes();
	CHECK_EQ(call(port, "GET", "/gates/1").status, 200);
	CHECK_EQ(call(port, "COUNT", "/gates/").status, 200);
	CHECK_EQ(request_caches::quiet_passes(), quiet + 2);   // no delete pending: both passed at once

	// `victim` is deleted while `nested` (inside it) and `holder` (holding it) are read; then the reverse.
	const auto during = [&](const std::string& victim, const std::string& nested) {
		task::event reached;
		task::event go;
		index_delete::step = [&](std::string_view step) -> task::task<void> {
			if (step == "dropped") {
				reached.set();
				co_await go;
			}
		};
		Response deleted;
		std::thread deleter([&] { deleted = call(port, "DELETE", "/" + victim + "/"); });
		CHECK(eventually([&] { return reached.is_set(); }));
		const auto passes = request_caches::quiet_passes();
		std::atomic<bool> read{false};
		Response got;
		std::thread reader([&] {
			got = call(port, "GET", "/" + victim + "/1");
			read = true;
		});
		CHECK_EQ(call(port, "GET", "/" + nested + "/1").status, 200);   // another index's gate is open
		CHECK_EQ(call(port, "GET", "/other/1").status, 200);
		std::this_thread::sleep_for(300ms);
		CHECK_FALSE(read.load());   // the delete's own index waits for it
		CHECK_EQ(request_caches::quiet_passes(), passes);   // a delete is pending: no read took the fast path
		go.set();
		deleter.join();
		reader.join();
		index_delete::step = nullptr;
		show("delete", deleted);
		CHECK_EQ(deleted.status, 204);
		CHECK_EQ(got.status, 404);   // the read met the delete's end
		CHECK_EQ(call(port, "GET", "/" + nested + "/1").status, 200);
		const auto again = call(port, "PUT", "/" + victim + "/1?commit", R"({"user": 7})");   // recreated
		show("recreate", again);
		CHECK(ok(again));
		const auto passes_after = request_caches::quiet_passes();
		const auto recreated = call(port, "GET", "/" + victim + "/1");
		CHECK_EQ(recreated.status, 200);
		CHECK(recreated.body.find("\"user\": 7") != std::string::npos || recreated.body.find("\"user\":7") != std::string::npos);
		CHECK_EQ(request_caches::quiet_passes(), passes_after + 1);   // quiet again
	};
	during("gates", "gates/user");   // `gates` deleted, `gates/user` live
	during("gates/user", "gates");   // and the reverse
}

// ---- change 3: the latency summary child ----

// The count /:metrics reports for GET requests answered 200, -1 when it names none.
long long summary_count(Connection& conn) {
	const auto metrics = conn.call("GET", "/:metrics");
	if (metrics.status != 200) {
		return -1;
	}
	std::size_t at = 0;
	while ((at = metrics.body.find("xapiand_http_requests_summary_count{", at)) != std::string::npos) {
		const auto end = metrics.body.find('\n', at);
		const auto line = metrics.body.substr(at, end - at);
		at = end;
		if (line.find("method=\"GET\"") != std::string::npos && line.find("status=\"200\"") != std::string::npos) {
			return std::atoll(line.substr(line.rfind(' ') + 1).c_str());
		}
	}
	return -1;
}

// A reactor finds a (method, status) pair's summary in its family once: the requests after observe into the child it
// kept, and /:metrics counts every one of them.
void test_a_latency_summary_child_is_found_once_per_reactor() {
	RunningNode node("query_fixed_cost_summary");
	REQUIRE(node.ready());
	Connection conn(node.port());
	REQUIRE(ok(conn.call("PUT", "/summary/1?commit", R"({"user": "one"})")));
	const auto first = summary_count(conn);   // this connection's first GET 200 is its own count's
	CHECK_GE(first, 0);
	const auto found = request_caches::summaries_found();
	for (int i = 0; i < 5; ++i) {
		CHECK_EQ(conn.call("GET", "/summary/1").status, 200);
		CHECK_EQ(conn.call("GET", "/summary/2").status, 404);
	}
	CHECK_EQ(summary_count(conn), first + 1 + 5);   // the first /:metrics, then five GETs (its own comes after)
	CHECK_LE(request_caches::summaries_found(), found + 1);   // the 404's child, once
}

// ---- change 4: the resolver's read hit ----

std::uint64_t read_hits() {
	return XapiandManager::manager()->index_settings_resolver->read_hits();
}

// The total a count of `index` answers, -1 when it answers no 200.
long long counted(int port, const std::string& index, const std::string& query = "") {
	const auto got = call(port, "COUNT", "/" + index + "/" + (query.empty() ? std::string() : "?q=" + query));
	if (got.status != 200) {
		return -1;
	}
	const auto at = got.body.find("\"total\"");
	return at == std::string::npos ? -2 : std::atoll(got.body.substr(got.body.find(':', at) + 1).c_str());
}

// A read of a cached index takes its endpoints from the resolver's entry, with no copy and no frame, and answers as a
// read that loads them: after a settings change on the live index, a delete and a recreate with another shard count,
// and with `res` and `res/user` nested, each deleted while the other lives.
void test_a_read_resolves_from_the_cached_entry_across_its_lifecycle() {
	RunningNode node("query_fixed_cost_resolver");
	REQUIRE(node.ready());
	const int port = node.port();
	REQUIRE(ok(call(port, "PUT", "/res/", R"({"_settings": {"number_of_shards": 1}})")));
	for (int i = 1; i <= 3; ++i) {
		REQUIRE(ok(call(port, "PUT", "/res/" + std::to_string(i) + "?commit", R"({"user": "one"})")));
	}
	REQUIRE(ok(call(port, "PUT", "/res/user/1?commit", R"({"name": "kimchy"})")));

	auto hits = read_hits();
	CHECK_EQ(counted(port, "res"), 3);
	CHECK_EQ(counted(port, "res"), 3);
	CHECK_EQ(counted(port, "res/user"), 1);
	CHECK_GE(read_hits(), hits + 3);   // every read hit the entry its index's write stored

	// A settings change on the live index (its replicas: no effect on one node) replaces the entry.
	const auto changed = call(port, "PUT", "/res/", R"({"_settings": {"number_of_replicas": 2}})");
	show("settings", changed);
	CHECK(ok(changed));
	hits = read_hits();
	CHECK_EQ(counted(port, "res"), 3);
	CHECK_EQ(call(port, "GET", "/res/1").status, 200);
	CHECK_GE(read_hits(), hits + 1);

	// `res` deleted while `res/user` lives: its entries go, `res/user`'s stays.
	CHECK_EQ(call(port, "DELETE", "/res/").status, 204);
	CHECK_EQ(call(port, "GET", "/res/1").status, 404);
	hits = read_hits();
	CHECK_EQ(counted(port, "res/user"), 1);
	CHECK_GE(read_hits(), hits + 1);

	// Recreated with two shards and another type: the reads find the new entry, both shards.
	REQUIRE(ok(call(port, "PUT", "/res/", R"({"_settings": {"number_of_shards": 2}})")));
	for (int i = 1; i <= 4; ++i) {
		REQUIRE(ok(call(port, "PUT", "/res/" + std::to_string(i) + "?commit", R"({"user": )" + std::to_string(i) + "}")));
	}
	hits = read_hits();
	CHECK_EQ(counted(port, "res"), 4);
	CHECK_EQ(counted(port, "res", "user:3"), 1);
	for (int i = 1; i <= 4; ++i) {
		CHECK_EQ(call(port, "GET", "/res/" + std::to_string(i)).status, 200);   // each document, on whichever shard
	}
	CHECK_GE(read_hits(), hits + 6);

	// `res/user` deleted while `res` lives.
	CHECK_EQ(call(port, "DELETE", "/res/user/").status, 204);
	CHECK_EQ(call(port, "GET", "/res/user/1").status, 404);
	CHECK_EQ(counted(port, "res"), 4);
}


// ---- change 5: the read Schema ----

// The body of `path`'s index information (its schema among it), empty when it answers no 200.
std::string info(Connection& conn, const std::string& path) {
	const auto got = conn.call("GET", path);
	return got.status == 200 ? got.body : std::string();
}

bool has(const std::string& text, std::string_view what) {
	return text.find(what) != std::string::npos;
}

// A reactor builds an index's read Schema once per schema version: the reads after share it. Each read answers as a
// fresh build would after a new field, after a delete and a recreate with another type, and with `sch` and `sch/user`
// nested, each deleted while the other lives.
void test_a_read_schema_is_built_once_per_version() {
	RunningNode node("query_fixed_cost_schema");
	REQUIRE(node.ready());
	Connection conn(node.port());
	REQUIRE(ok(conn.call("PUT", "/sch/1?commit", R"({"color": "red"})")));
	REQUIRE(ok(conn.call("PUT", "/sch/user/1?commit", R"({"name": "kimchy"})")));
	const auto count = [&](const std::string& index, const std::string& query) {
		const auto got = conn.call("COUNT", "/" + index + "/?q=" + query);
		const auto at = got.body.find("\"total\"");
		return got.status != 200 || at == std::string::npos ? -1LL : std::atoll(got.body.substr(got.body.find(':', at) + 1).c_str());
	};
	CHECK_EQ(count("sch", "color:red"), 1);
	CHECK_EQ(count("sch/user", "name:kimchy"), 1);

	auto built = DatabaseHandler::read_schemas_built();
	for (int i = 0; i < 5; ++i) {
		CHECK_EQ(count("sch", "color:red"), 1);
		CHECK_EQ(count("sch/user", "name:kimchy"), 1);
		CHECK_EQ(conn.call("GET", "/sch/1").status, 200);
	}
	CHECK_EQ(DatabaseHandler::read_schemas_built(), built);   // every read shared its index's Schema

	// A new field: the next read builds the new version once, and finds it; the reads after share it.
	REQUIRE(ok(conn.call("PUT", "/sch/2?commit", R"({"color": "blue", "size": 3})")));
	built = DatabaseHandler::read_schemas_built();
	CHECK_EQ(count("sch", "size:3"), 1);
	CHECK_EQ(DatabaseHandler::read_schemas_built(), built + 1);
	CHECK(has(info(conn, "/sch/"), "\"size\""));
	CHECK_EQ(count("sch", "size:3"), 1);
	CHECK_EQ(count("sch", "color:blue"), 1);
	CHECK_EQ(DatabaseHandler::read_schemas_built(), built + 1);

	// `sch` deleted while `sch/user` lives, then recreated with `color` an integer.
	CHECK_EQ(conn.call("DELETE", "/sch/").status, 204);
	CHECK_EQ(count("sch/user", "name:kimchy"), 1);
	CHECK_FALSE(has(info(conn, "/sch/user/"), "\"color\""));
	REQUIRE(ok(conn.call("PUT", "/sch/1?commit", R"({"color": 7})")));
	CHECK_EQ(count("sch", "color:7"), 1);
	CHECK_EQ(count("sch", "color:5..9"), 1);   // a range: only an integer field answers it
	const auto recreated = info(conn, "/sch/");
	CHECK(has(recreated, "integer"));
	CHECK_FALSE(has(recreated, "\"size\""));

	// `sch/user` deleted while `sch` lives, then recreated with a field of its own.
	CHECK_EQ(conn.call("DELETE", "/sch/user/").status, 204);
	CHECK_EQ(count("sch", "color:7"), 1);
	REQUIRE(ok(conn.call("PUT", "/sch/user/1?commit", R"({"rank": 2})")));
	CHECK_EQ(count("sch/user", "rank:2"), 1);
	const auto user = info(conn, "/sch/user/");
	CHECK(has(user, "\"rank\""));
	CHECK_FALSE(has(user, "\"name\""));
	CHECK_FALSE(has(user, "\"color\""));
}


// A thread's reads of one schema version share one Schema, by identity, and a new version's read gets a new one with
// the new field. The thread reads, indexes, reads the new version and exits: its kept read Schemas outlive its walks.
void test_a_read_schema_is_shared_by_identity_on_a_thread_that_exits() {
	RunningNode node("query_fixed_cost_schema_thread");
	REQUIRE(node.ready());
	Connection conn(node.port());
	REQUIRE(ok(conn.call("PUT", "/thr/1?commit", R"({"color": "red-red-red-red-red-red"})")));
	bool shared = false, renewed = false, renewed_shared = false, had_size = true, has_size = false, failed = true;
	std::thread reader([&] {
		try {
			const auto endpoints = engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint("thr")));
			DatabaseHandler read(endpoints, cluster::unrequested, DB_OPEN);
			const auto first = engine::sync_wait(read.get_schema());
			shared = engine::sync_wait(read.get_schema()) == first;
			had_size = has(first->get_full().to_string(), "\"size\"");
			{
				const auto writable = engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint("thr"), true));
				DatabaseHandler write(writable, cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
				const auto body = MsgPack({{"color", "blue-blue-blue-blue-blue-blue"}, {"size", 3}, {"tag", "a-keyword-long-enough-to-grow"}});
				engine::sync_wait(write.index(MsgPack("2"), UNKNOWN_REVISION, true, body, true, json_type));
			}
			const auto second = engine::sync_wait(read.get_schema());
			renewed = second != first;
			renewed_shared = engine::sync_wait(read.get_schema()) == second;
			has_size = has(second->get_full().to_string(), "\"size\"");
			failed = false;
		} catch (...) {
		}
	});
	reader.join();
	CHECK_FALSE(failed);
	CHECK(shared);           // the second read of a version gets the first's Schema
	CHECK_FALSE(had_size);
	CHECK(renewed);          // a new version: a new Schema
	CHECK(renewed_shared);
	CHECK(has_size);
	CHECK_EQ(conn.call("GET", "/thr/2").status, 200);
}


// ---- change 6: not found by value ----

// A GET or HEAD of an id no document has answers 404 by value, in the bytes the not-found throw answers with (a
// docid no document has still raises it, from the shard's read); a write of a new id and the reads of the documents
// that exist answer as before.
void test_a_missing_document_answers_by_value() {
	RunningNode node("query_fixed_cost_missing");
	REQUIRE(node.ready());
	Connection conn(node.port());
	REQUIRE(ok(conn.call("PUT", "/miss/1?commit", R"({"user": "one"})")));

	const auto missing = request_caches::missing_by_value();
	const auto thrown = conn.call("GET", "/miss/&999");   // a docid: the shard's read raises doc_not_found
	CHECK_EQ(thrown.status, 404);
	CHECK_EQ(request_caches::missing_by_value(), missing);
	const auto absent = conn.call("GET", "/miss/2");
	CHECK_EQ(absent.status, 404);
	CHECK_EQ(absent.header("Content-Type"), thrown.header("Content-Type"));
	CHECK_EQ(absent.body, thrown.body);
	CHECK(has(absent.body, "Not Found: Document not found"));
	CHECK_EQ(request_caches::missing_by_value(), missing + 1);

	const auto head_thrown = conn.call("HEAD", "/miss/&999");
	const auto head_absent = conn.call("HEAD", "/miss/2");
	CHECK_EQ(head_thrown.status, 404);
	CHECK_EQ(head_absent.status, 404);
	CHECK_EQ(head_absent.header("Content-Length"), head_thrown.header("Content-Length"));
	CHECK_EQ(head_absent.header("Content-Type"), head_thrown.header("Content-Type"));
	CHECK_EQ(request_caches::missing_by_value(), missing + 2);

	CHECK_EQ(conn.call("GET", "/miss/1").status, 200);
	CHECK_EQ(conn.call("HEAD", "/miss/1").status, 200);
	REQUIRE(ok(conn.call("PUT", "/miss/2?commit", R"({"user": "two"})")));   // its lookup found none, by value
	const auto written = conn.call("GET", "/miss/2");
	CHECK_EQ(written.status, 200);
	CHECK(has(written.body, "two"));
	CHECK_EQ(conn.call("HEAD", "/miss/2").status, 200);
	CHECK_EQ(request_caches::missing_by_value(), missing + 2);
	CHECK_EQ(conn.call("GET", "/miss/").status, 200);   // the index's settings: its record is found
}

}  // namespace

TEST_MAIN(
	test_an_accept_value_is_built_once_per_reactor,
	test_a_read_waits_out_a_pending_delete_and_passes_at_once_otherwise,
	test_a_latency_summary_child_is_found_once_per_reactor,
	test_a_read_resolves_from_the_cached_entry_across_its_lifecycle,
	test_a_read_schema_is_built_once_per_version,
	test_a_read_schema_is_shared_by_identity_on_a_thread_that_exits,
	test_a_missing_document_answers_by_value
)
