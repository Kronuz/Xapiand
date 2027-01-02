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

// What a node serves for a stale map (src/cluster/search_host.cc, PoolShards; src/server/search_views.cc,
// relayed_shard): a search part's ask names a group and incarnation, and a node whose replica at that path is gone
// (deleted), of another incarnation, or of another group (deleted and created again) answers that it does not hold it,
// never another copy; a relayed request naming a group its record lacks is refused, and creates or writes nothing.

#include "test_harness.h"
#include "utils_node.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include "bounds.h"   // for cluster::testing::Bounds
#include "cluster/deadline.h"   // for cluster::request_budget
#include "cluster/search_host.h"
#include "cluster/search_parts.h"
#include "database/flags.h"
#include "database/index_delete.h"
#include "database/pool.h"
#include "database/shard_group.h"
#include "endpoint.h"
#include "engine/error.h"
#include "engine/query.h"
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "opts.h"
#include "server/http_relay.h"
#include "thread.hh"    // for set_thread_name
#include "traceback.h"

using namespace std::chrono_literals;

namespace {

const test_utils::ReservedPort node_port;

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit = 10s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	return done();
}

// What main() installs: a node's start and a logged error collect the threads' call stacks with SIGUSR2.
void collect_callstacks_on_sigusr2() {
	struct sigaction sa;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART | SA_SIGINFO;
	sa.sa_sigaction = traceback::collect_callstack_sig_handler;
	::sigaction(SIGUSR2, &sa, nullptr);
}

// A node in this process, in the data directory `name` (kept when `keep`, for a restart).
class RunningNode {
public:
	explicit RunningNode(const std::string& name, bool keep = false) : parent_(std::filesystem::current_path()) {
		::signal(SIGPIPE, SIG_IGN);
		collect_callstacks_on_sigusr2();
		const auto root = parent_ / name;
		if (!keep) {
			std::filesystem::remove_all(root);
		}
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		const auto port = std::to_string(node_port.port());
		std::vector<std::string> args = {"xapiand", "--port", port, "--name", "parityparts", "-D", root.string(), "--shards", "1", "--processors", "1"};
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
		std::filesystem::current_path(parent_);
	}

	bool ready() const { return ready_; }

private:
	std::filesystem::path parent_;
	std::thread thread_;
	bool ready_ = false;
};

// One request on a connection of its own: its status.
int call(const std::string& method, const std::string& path, const std::string& body = "") {
	const int fd = test_utils::connect_to(node_port.port());
	if (fd < 0) {
		return 0;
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
	return response.size() > 12 ? std::atoi(response.substr(9, 3).c_str()) : 0;
}

// The group marker of the one-shard index `index`, as its directory holds it.
std::optional<GroupMarker> marker_of(const std::string& index) {
	auto io = XapiandManager::manager()->database_pool->marker_io(index);
	return io ? read_marker(*io) : std::nullopt;
}

// A stale map's stats ask for `index`'s only shard at `group` and `incarnation`, served as a peer's: the documents the
// part counted, or the refusal's text.
struct Asked {
	std::optional<std::uint64_t> documents;
	std::string refusal;
};

Asked ask(const std::string& index, std::uint64_t group, std::uint64_t incarnation,
	std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + cluster::request_budget) {
	MsgPack shard = MsgPack::ARRAY();
	for (const std::uint64_t v : {group, incarnation, std::uint64_t{0}, std::uint64_t{0}, std::uint64_t{0}, std::uint64_t{1}}) {
		shard.push_back(MsgPack(v));
	}
	MsgPack shards = MsgPack::ARRAY();
	shards.push_back(std::move(shard));
	MsgPack names = MsgPack::ARRAY();
	names.push_back(MsgPack(index));
	MsgPack envelope = MsgPack::ARRAY();
	envelope.push_back(std::move(shards));
	envelope.push_back(std::move(names));
	envelope.push_back(MsgPack::unserialize(cluster::encode_query(engine::Query::match_all())));
	envelope.push_back(MsgPack(std::int64_t(DB_OPEN)));
	Asked out;
	try {
		const auto answer = MsgPack::unserialize(engine::sync_wait(XapiandManager::manager()->search_parts->serve(cluster::rpc::Method::stats, envelope.serialize(), cluster::testing::Bounds::until(deadline))));
		out.documents = answer.at(0).at(0).as_u64();
	} catch (const engine::Error& error) {
		out.refusal = error.reason();
	} catch (const std::exception& error) {
		out.refusal = error.what();
	}
	return out;
}

bool does_not_hold(const Asked& asked) {
	if (asked.refusal.find("does not hold") == std::string::npos) {
		std::fprintf(stderr, "  expected \"does not hold\", got %s\n", asked.documents ? ("documents " + std::to_string(*asked.documents)).c_str() : asked.refusal.c_str());
		return false;
	}
	return true;
}

void stale_asks_answer_does_not_hold() {
	for (int i = 1; i <= 3; ++i) {
		REQUIRE(call("PUT", "/pp/" + std::to_string(i) + "?commit", R"({"x": 1})") / 100 == 2);
	}
	const auto first = marker_of("pp");
	REQUIRE(first.has_value());
	const auto now = ask("pp", first->group, first->incarnation);
	CHECK_TRUE(now.documents == std::optional<std::uint64_t>(3));   // the asked shard answers

	CHECK_TRUE(does_not_hold(ask("pp", first->group, first->incarnation + 1)));   // its incarnation changed
	CHECK_TRUE(does_not_hold(ask("pp", first->group + 1, first->incarnation)));   // another group at the path

	REQUIRE(call("DELETE", "/pp/") / 100 == 2);
	CHECK_TRUE(does_not_hold(ask("pp", first->group, first->incarnation)));   // deleted
	CHECK_FALSE(std::filesystem::exists("pp"));   // and the ask created nothing

	REQUIRE(call("PUT", "/pp/9?commit", R"({"x": 2})") / 100 == 2);   // created again: another group
	const auto second = marker_of("pp");
	REQUIRE(second.has_value());
	CHECK_NE(second->group, first->group);
	CHECK_TRUE(does_not_hold(ask("pp", first->group, first->incarnation)));
	const auto again = ask("pp", second->group, second->incarnation);
	CHECK_TRUE(again.documents == std::optional<std::uint64_t>(1));
}

// A relay names the group its sender placed: a node whose record names no such group (a stale map's relay; here an
// index no record holds) answers 503 and creates nothing, never placing or creating the index itself, nor saving its
// settings: a relay whose record reads absent (deleted, or left, before its resolve) writes nothing.
void stale_relays_create_nothing() {
	cluster::rpc::Relayed relay;
	relay.verb = "PUT";
	relay.content_type = "application/json";
	relay.group = 4242;
	relay.incarnation = 1;
	for (const auto* path : {"/pr/", "/pr/doc"}) {
		relay.path = path;
		const auto served = engine::sync_wait(XapiandManager::manager()->http_relay->serve(relay, R"({"_settings": {"number_of_shards": 3}, "x": 1})",
			cluster::rpc::Clock::now() + cluster::request_budget));
		CHECK_FALSE(served.failure.has_value());
		CHECK_EQ(served.answer.status, 503);
		CHECK_FALSE(std::filesystem::exists("pr"));
		CHECK_EQ(call("GET", "/.xapiand/indexes/pr"), 404);   // no settings saved
	}
}

// A relay naming a group the serving node's record lacks, at an index this node holds (deleted and created again, the
// relay naming the deleted group): refused 503, nothing written, deleted or set. The document views take shard 0 of a
// one-shard index, and the metadata views the index shard, without asking the relay's group, so this refusal is the one
// before anything opens (resolve_index_endpoints). A closed cluster of one's views read no record (Server::shards
// answers none), so the group misses the record here as a stale map's does at an open node.
void stale_relays_write_nothing() {
	REQUIRE(call("PUT", "/ps/1?commit", R"({"x": 1})") / 100 == 2);
	const auto deleted = marker_of("ps");
	REQUIRE(deleted.has_value());
	REQUIRE(call("DELETE", "/ps/") / 100 == 2);
	REQUIRE(call("PUT", "/ps/2?commit", R"({"x": 2})") / 100 == 2);
	const auto current = marker_of("ps");
	REQUIRE(current.has_value());
	CHECK_NE(current->group, deleted->group);

	cluster::rpc::Relayed relay;
	relay.content_type = "application/json";
	relay.group = deleted->group;
	relay.incarnation = deleted->incarnation;
	const struct {
		const char* verb;
		const char* path;
		const char* body;
	} writes[] = {
		{"PUT", "/ps/3", R"({"x": 3})"},   // a document's write
		{"DELETE", "/ps/2", ""},           // a document's delete
		{"PUT", "/ps/:stale", R"("v")"},   // a metadata write
	};
	for (const auto& w : writes) {
		relay.verb = w.verb;
		relay.path = w.path;
		relay.query = "commit";
		const auto served = engine::sync_wait(XapiandManager::manager()->http_relay->serve(relay, w.body, cluster::rpc::Clock::now() + cluster::request_budget));
		CHECK_FALSE(served.failure.has_value());
		if (served.answer.status != 503) {
			std::fprintf(stderr, "  %s %s relayed to a deleted group answered %d\n", w.verb, w.path, served.answer.status);
		}
		CHECK_EQ(served.answer.status, 503);
	}
	CHECK_EQ(call("GET", "/ps/3"), 404);         // not written
	CHECK_EQ(call("GET", "/ps/2"), 200);         // not deleted
	CHECK_EQ(call("GET", "/ps/:stale"), 404);    // not set
}

void test_a_stale_ask_or_relay_is_refused() {
	RunningNode node("parity_parts_data");
	REQUIRE(node.ready());
	stale_asks_answer_does_not_hold();
	stale_relays_create_nothing();
	stale_relays_write_nothing();
}

// A DELETE's drop of `held_index` stops in its own open (the catalog's, at drop_files' "closed") while `holding`, up to
// 20 s.
constexpr std::string_view held_index = "pheld";
struct Hold {
	std::mutex mutex;
	std::condition_variable changed;
	bool holding = false;
	bool reached = false;
} hold;

void hold_the_drop(std::string_view step) {
	if (step != "closed") {
		return;
	}
	std::unique_lock lock(hold.mutex);
	hold.reached = true;
	hold.changed.notify_all();
	hold.changed.wait_for(lock, 20s, [] { return !hold.holding; });
}

// A part's shard pin waits on an open another request started (shared work, D208): the ask answers not_available by
// its own deadline, not when the open ends.
void test_a_held_pin_answers_by_its_deadline() {
	RunningNode node("parity_parts_held_data");
	REQUIRE(node.ready());
	const auto index = std::string(held_index);
	REQUIRE(call("PUT", "/" + index + "/1?commit", R"({"x": 1})") / 100 == 2);
	auto& pool = *XapiandManager::manager()->database_pool;
	{
		std::lock_guard lock(hold.mutex);
		hold.holding = true;
	}
	pool.drop_step = hold_the_drop;
	std::thread deleting([&] { call("DELETE", "/" + index + "/"); });
	{
		std::unique_lock lock(hold.mutex);
		hold.changed.wait_for(lock, 10s, [] { return hold.reached; });
	}
	CHECK_TRUE(hold.reached);
	const auto t0 = std::chrono::steady_clock::now();
	const auto asked = ask(index, 1, 1, t0 + 1s);
	const auto took = std::chrono::steady_clock::now() - t0;
	std::printf("held part pin: %s after %lld ms\n", asked.documents ? "documents" : asked.refusal.c_str(),
				static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
	CHECK_TRUE(asked.refusal.find("by the request's deadline") != std::string::npos);
	CHECK_LT(took, 3s);
	{
		std::lock_guard lock(hold.mutex);
		hold.holding = false;
	}
	hold.changed.notify_all();
	deleting.join();
	pool.drop_step = nullptr;
}

// D3 (one-delete): a DELETE's answer is its tombstone's commit, and this node's leave runs inline. With the leave's
// drop held past the request's deadline the DELETE waits for it (the drop, once begun, runs unrequested), then
// answers 204, never 504; the index answers 404 and no intent is left.
void test_a_delete_whose_drop_is_held_answers_its_commit() {
	RunningNode node("parity_parts_detached_data");
	REQUIRE(node.ready());
	const std::string index = "pdetached";
	REQUIRE(call("PUT", "/" + index + "/1?commit", R"({"x": 1})") / 100 == 2);
	auto& pool = *XapiandManager::manager()->database_pool;
	{
		std::lock_guard lock(hold.mutex);
		hold.holding = true;
		hold.reached = false;
	}
	pool.drop_step = hold_the_drop;
	std::atomic<int> status{0};
	std::thread deleting([&] { status = call("DELETE", "/" + index + "/"); });
	{
		std::unique_lock lock(hold.mutex);
		hold.changed.wait_for(lock, 10s, [] { return hold.reached; });
	}
	CHECK_TRUE(hold.reached);
	std::this_thread::sleep_for(cluster::request_budget + 1s);
	const int held = status.load();   // past the deadline, the inline leave still waits for its drop
	{
		std::lock_guard lock(hold.mutex);
		hold.holding = false;
	}
	hold.changed.notify_all();
	deleting.join();
	std::printf("delete with its drop held: %d while held, %d after\n", held, status.load());
	CHECK_EQ(held, 0);
	CHECK_EQ(status.load(), 204);
	// The drop reads drop_step on a worker: it stays installed, a no-op now, until teardown. An ack past the deadline
	// is left to the next request that meets the tombstone.
	CHECK_TRUE(eventually([&] { return call("GET", "/" + index + "/") == 404; }, 20s));
	CHECK_EQ(call("GET", "/" + index + "/1"), 404);
	CHECK_TRUE(eventually([&] { return index_delete::intents(pool.dropped_directory()).empty(); }, 10s));
}

// D2 (r96 probe b) on a closed cluster of one (one-delete A2): its leave fails at `settings`, keeps its intent and
// releases its gate, and the DELETE answers 204 (the tombstone's commit decided it). The tombstone fences the path: a
// PUT while the leave still fails answers 503. Once it is cleared a PUT meets the tombstone, finishes the leave (gone)
// and creates the index again: its document answers 200, and still does after a restart (finish and reconcile); the
// deleted one's answers 404.
void test_a_kept_intent_never_deletes_a_later_write() {
	const std::string index = "pkept";
	{
		RunningNode node("parity_parts_kept_intent_data");
		REQUIRE(node.ready());
		auto& pool = *XapiandManager::manager()->database_pool;
		REQUIRE(call("PUT", "/" + index + "/1?commit", R"({"x": 1})") / 100 == 2);
		index_delete::step = [](std::string_view step) -> task::task<void> {
			if (step == "settings") {
				throw engine::Error(engine::errc::internal, "the test: the leave fails past its drop");
			}
			co_return;
		};
		const int deleted = call("DELETE", "/" + index + "/");
		const auto kept = index_delete::intents(pool.dropped_directory()).size();
		const int fenced = call("PUT", "/" + index + "/3?commit", R"({"z": 3})");
		CHECK_TRUE(eventually([&] { return pool.detached() == 0; }, 20s));   // the leaves the PUT met ended
		index_delete::step = nullptr;
		const int put = call("PUT", "/" + index + "/3?commit", R"({"z": 3})");
		std::printf("failed leave: DELETE %d, intents kept %zu, PUT while failing %d, PUT after %d\n", deleted, kept, fenced, put);
		CHECK_EQ(deleted, 204);
		CHECK_EQ(kept, 1u);
		CHECK_EQ(fenced, 503);
		CHECK_EQ(put / 100, 2);
		CHECK_EQ(call("GET", "/" + index + "/3"), 200);
		CHECK_EQ(call("GET", "/" + index + "/1"), 404);   // the deleted index's
		CHECK_TRUE(index_delete::intents(pool.dropped_directory()).empty());
	}
	RunningNode again("parity_parts_kept_intent_data", true);
	REQUIRE(again.ready());
	auto& pool = *XapiandManager::manager()->database_pool;
	CHECK_TRUE(eventually([&] { return pool.detached() == 0; }, 20s));
	XapiandManager::invalidate_settings(index);   // its settings as stored
	const int after = call("GET", "/" + index + "/3");
	const int settings = call("GET", "/" + index + "/");
	std::printf("after the restart: GET doc3 %d, GET index %d\n", after, settings);
	CHECK_EQ(after, 200);
	CHECK_EQ(settings, 200);
	CHECK_EQ(call("GET", "/" + index + "/1"), 404);
}

// A thread that names itself is registered with traceback's dumper (set_thread_name, as the node's JC, JL, JB, CW and
// CS threads are) and leaves no slot when it exits: the next node's start snapshot, or a dump, would signal a thread
// that is gone, and glibc's pthread_kill reads the gone thread's descriptor, freed with its stack.
void test_an_exited_thread_is_not_signaled() {
	collect_callstacks_on_sigusr2();
	std::thread([] { set_thread_name("ppexited"); }).join();
	const auto dump = traceback::dump_callstacks();
	CHECK_TRUE(dump.find("ppexited") == std::string::npos);
}

}  // namespace

int main(int argc, char** argv) {
	struct Case { const char* name; void (*fn)(); };
	const Case cases[] = {
		{"test_a_stale_ask_or_relay_is_refused", test_a_stale_ask_or_relay_is_refused},
		{"test_a_held_pin_answers_by_its_deadline", test_a_held_pin_answers_by_its_deadline},
		{"test_a_delete_whose_drop_is_held_answers_its_commit", test_a_delete_whose_drop_is_held_answers_its_commit},
		{"test_a_kept_intent_never_deletes_a_later_write", test_a_kept_intent_never_deletes_a_later_write},
		{"test_an_exited_thread_is_not_signaled", test_an_exited_thread_is_not_signaled},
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
