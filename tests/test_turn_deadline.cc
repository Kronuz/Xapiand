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

// A write's answer under its deadline (docs/mechanisms/request-deadline.md): once a request's writes are logged, a
// later wait that does not end in time (its commit's turn or flight, its refresh's turn, its ack=none apply) does not
// become their answer; they stand for what follows (Shard::finish_write, Shard::commit_writes). Without that, the
// request answers a retry-safe 503 for writes that apply. One test per step: a RESTORE's commit, a write's commit
// under flags that turn the autocommit off, refresh=true's turn, and ack=none plus refresh's apply.

#include "test_harness.h"
#include "utils_node.h"

#include <signal.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "cluster/bounds.h"        // for cluster::testing::Bounds
#include "database/flags.h"
#include "database/handler.h"
#include "database/pool.h"
#include "database/shard.h"
#include "database/shard_group.h"
#include "database/utils.h"        // for query_field_t
#include "endpoint.h"
#include "engine/document.h"
#include "engine/error.h"
#include "engine/host_asio.h"
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "opts.h"
#include "pool_support.h"
#include "task.hh"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;

namespace {

const test_utils::ReservedPort node_port;

class RunningNode {
public:
	RunningNode() {
		::signal(SIGPIPE, SIG_IGN);
		struct sigaction sa;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART | SA_SIGINFO;
		sa.sa_sigaction = traceback::collect_callstack_sig_handler;
		::sigaction(SIGUSR2, &sa, nullptr);
		const auto root = std::filesystem::current_path() / "turn_deadline_data";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		std::vector<std::string> args = {"xapiand", "--port", std::to_string(node_port.port()), "--name", "turndeadline", "-D", root.string(), "--shards", "1", "--processors", "2"};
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
			} catch (const std::exception& e) {
				std::fprintf(stderr, "FAIL: the node's run threw %s\n", e.what());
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
		XapiandManager::reset();
	}

	bool ready() const { return ready_; }

private:
	std::thread thread_;
	bool ready_ = false;
	std::atomic<bool> exited_{false};
};

RunningNode& node() {
	static RunningNode n;
	return n;
}

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit = 5s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	return done();
}

// Holds an index's turn from a thread of its own until released; queued (`wait` false): returns once it asked.
class HoldTurn {
public:
	HoldTurn(ShardEndpoint& entry, int flags, bool wait = true) {
		thread_ = std::thread([this, &entry, flags] { engine::sync_wait(hold(entry, flags)); });
		if (wait) {
			eventually([this] { return held_.load(); });
		}
	}
	~HoldTurn() { release(); }
	bool held() const { return held_.load(); }
	void release() {
		release_.set();
		if (thread_.joinable()) {
			thread_.join();
		}
	}

private:
	task::task<void> hold(ShardEndpoint& entry, int flags) {
		auto turn = co_await entry.take_turn(flags, cluster::unrequested, {});
		held_ = true;
		co_await release_;
	}

	std::atomic<bool> held_{false};
	task::event release_;
	std::thread thread_;
};

// Runs `make()`'s task on a loop bound like a reactor's (a Host: a turn's wait has its deadline there); returns what
// it threw, or null.
std::exception_ptr on_loop(const std::function<task::task<void>()>& make) {
	std::exception_ptr error;
	asio::io_context io;
	auto work = asio::make_work_guard(io);
	{
		task::asio_scheduler scheduler(io.get_executor());
		engine::AsioHost host(scheduler);
		engine::HostBinding binding(&host);
		asio::post(io, [&] {
			task::spawn(task::scheduler_ref::of(scheduler), make(), [&](std::exception_ptr e) {
				error = e;
				work.reset();
			});
		});
		io.run();
	}
	return error;
}

std::string what(const std::exception_ptr& e) {
	try {
		std::rethrow_exception(e);
	} catch (const std::exception& exc) {
		return exc.what();
	} catch (...) {
		return "an unknown exception";
	}
}

constexpr int RESTORE_COMMIT = DB_CREATE_OR_OPEN | DB_WRITABLE | DB_RESTORE | DB_DISABLE_AUTOCOMMIT;   // RESTORE ?commit's
constexpr int WRITE = DB_CREATE_OR_OPEN | DB_WRITABLE | DB_DISABLE_AUTOCOMMIT;   // no autocommit: the test sees each commit

// The endpoints of a new index `name`, recorded at the root as a request's are.
Endpoints index_endpoints(const char* name) {
	return engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(name), cluster::unrequested, true, nullptr, false));
}

engine::Document make(const std::string& key) {
	engine::Document doc;
	doc.set_key(key);
	doc.add_term(doc.field("f"), "body", 2);
	doc.set_data("data of " + key);
	return doc;
}

// A write in turn behind a holder of `entry`'s turn, and a second holder queued behind it: when the first lets go,
// the write applies and the second takes the turn, so what follows the write in turn (its refresh, its commit) waits
// the turn timeout and does not come. Returns what the write threw, or null.
std::exception_ptr write_behind_a_holder(ShardEndpoint& entry, int flags, bool commit_, const std::string& key) {
	auto& pool = *XapiandManager::manager()->database_pool;
	pool.set_turn_timeout(2.0);   // the write waits out the first holder; what follows it waits out the second
	std::exception_ptr error;
	{
		HoldTurn first(entry, DB_WRITABLE);
		std::thread writer([&] {
			auto pin = pin_index(pool, entry.path, flags);
			error = on_loop([&]() -> task::task<void> {
				Shard shard(std::move(pin), flags, {}, cluster::unrequested);
				(void)co_await shard.add_document(make(key), commit_);
			});
		});
		std::this_thread::sleep_for(200ms);   // the write asks for the turn first (the turn is FIFO)
		HoldTurn second(entry, DB_WRITABLE, false);
		std::this_thread::sleep_for(200ms);
		first.release();
		writer.join();
		CHECK_TRUE(second.held());
	}
	pool.set_turn_timeout(DB_TIMEOUT);
	return error;
}

// How many documents the index at `path` holds, read as a request reads (a dirty shard refreshes first).
engine::doccount count_of(const std::string& path) {
	auto& pool = *XapiandManager::manager()->database_pool;
	engine::doccount count = 0;
	auto pin = pin_index(pool, path, DB_WRITABLE);
	(void)on_loop([&]() -> task::task<void> {
		Shard shard(std::move(pin), DB_WRITABLE, {}, cluster::unrequested);
		auto* eng = co_await shard.engine_for_read();
		count = eng->doc_count();
	});
	return count;
}

}  // namespace


// A RESTORE ?commit whose writes applied and whose commit's turn does not come by its bound keeps its writes, answers
// them written, and leaves them to the autocommit, which commits them once the turn is let go.
void test_a_restore_whose_commit_is_busy_keeps_its_writes() {
	CHECK_TRUE(node().ready());
	auto& pool = *XapiandManager::manager()->database_pool;
	const auto endpoints = index_endpoints("turn_deadline_restore");
	IndexChores chores(pool.work_pool());
	query_field_t query_field;
	std::optional<DocIndexer> indexer;
	indexer.emplace(endpoints, cluster::unrequested, RESTORE_COMMIT, false, false, query_field, chores);
	std::vector<MsgPack> docs;
	for (int k = 0; k < 20; ++k) {
		auto obj = MsgPack::MAP();
		obj["_id"] = "doc" + std::to_string(k);
		obj["n"] = static_cast<std::uint64_t>(k);
		docs.push_back(std::move(obj));
	}
	DocIndexer::seams.pending_bytes = 1;   // every object reaches the pending bound: index() applies them all
	auto applied = on_loop([&]() -> task::task<void> { co_await indexer->index(docs); });
	DocIndexer::seams.pending_bytes = 0;
	CHECK_TRUE(applied == nullptr);
	if (applied) {
		std::fprintf(stderr, "  the index step threw %s\n", what(applied).c_str());
	}
	auto entry = pin_index(pool, endpoints[0].path, DB_WRITABLE | DB_CREATE_OR_OPEN);
	pool.set_turn_timeout(0.1);
	std::exception_ptr committed;
	{
		HoldTurn hold(entry.entry(), DB_WRITABLE);
		// What index() left pending applies before the hold; the commit's turn is what times out.
		CHECK_EQ(indexer->pending(), std::size_t{0});
		CHECK_EQ(indexer->indexed(), std::size_t{20});
		committed = on_loop([&]() -> task::task<void> { co_await indexer->commit(); });
		std::fprintf(stderr, "%s the commit of a restore whose turn is busy %s\n", committed ? "FAIL" : "ok  ", committed ? ("threw: " + what(committed)).c_str() : "keeps its writes");
		CHECK_TRUE(committed == nullptr);
		CHECK_EQ(indexer->unwritten_status(), 0u);
		CHECK_TRUE(entry->is_modified());   // applied, not committed while the turn is held
	}
	// The autocommit was left the writes: it commits them with no other write to schedule it.
	const bool left = eventually([&] { return !entry->is_modified(); }, 5s);
	std::fprintf(stderr, "%s the autocommit commits the busy restore's writes\n", left ? "ok  " : "FAIL");
	CHECK_TRUE(left);
	pool.set_turn_timeout(DB_TIMEOUT);
	indexer.reset();
}


// A RESTORE ?commit whose request deadline passed while its writes applied still answers them written.
void test_a_restore_past_its_deadline_keeps_its_writes() {
	CHECK_TRUE(node().ready());
	auto& pool = *XapiandManager::manager()->database_pool;
	const auto endpoints = index_endpoints("turn_deadline_late");
	IndexChores chores(pool.work_pool());
	query_field_t query_field;
	const auto deadline = std::chrono::steady_clock::now() + 3s;
	std::optional<DocIndexer> indexer;
	indexer.emplace(endpoints, cluster::testing::Bounds::until(deadline), RESTORE_COMMIT, false, false, query_field, chores);
	std::vector<MsgPack> docs;
	for (int k = 0; k < 20; ++k) {
		auto obj = MsgPack::MAP();
		obj["_id"] = "late" + std::to_string(k);
		obj["n"] = static_cast<std::uint64_t>(k);
		docs.push_back(std::move(obj));
	}
	DocIndexer::seams.pending_bytes = 1;
	auto applied = on_loop([&]() -> task::task<void> { co_await indexer->index(docs); });
	DocIndexer::seams.pending_bytes = 0;
	CHECK_TRUE(applied == nullptr);
	CHECK_EQ(indexer->indexed(), std::size_t{20});
	std::this_thread::sleep_until(deadline + 100ms);
	auto committed = on_loop([&]() -> task::task<void> { co_await indexer->commit(); });
	std::fprintf(stderr, "%s the commit of a restore past its deadline %s\n", committed ? "FAIL" : "ok  ", committed ? ("threw: " + what(committed)).c_str() : "keeps its writes");
	CHECK_TRUE(committed == nullptr);
	CHECK_EQ(indexer->unwritten_status(), 0u);
	indexer.reset();
	const auto count = count_of(endpoints[0].path);
	std::fprintf(stderr, "%s the late restore's 20 documents read back (%u)\n", count == engine::doccount{20} ? "ok  " : "FAIL", static_cast<unsigned>(count));
	CHECK_EQ(count, engine::doccount{20});
}


// A write that asked for its commit, under flags that turn the autocommit off, whose commit's turn does not come:
// it answers written, and the autocommit commits it anyway, standing in for the commit it asked for.
void test_a_write_whose_commit_is_busy_is_committed_by_the_autocommit() {
	CHECK_TRUE(node().ready());
	auto& pool = *XapiandManager::manager()->database_pool;
	const auto endpoints = index_endpoints("turn_deadline_commit");
	auto entry = pin_index(pool, endpoints[0].path, WRITE);
	const auto error = write_behind_a_holder(entry.entry(), WRITE, true, "committed");
	std::fprintf(stderr, "%s a write whose commit is busy %s\n", error ? "FAIL" : "ok  ", error ? ("threw: " + what(error)).c_str() : "answers written");
	CHECK_TRUE(error == nullptr);
	const bool left = eventually([&] { return !entry->is_modified(); }, 5s);
	std::fprintf(stderr, "%s the autocommit commits a busy commit's write whose flags turn it off\n", left ? "ok  " : "FAIL");
	CHECK_TRUE(left);
	CHECK_EQ(count_of(endpoints[0].path), engine::doccount{1});
}


// A refresh=true write whose refresh's turn does not come answers written; the next read refreshes and sees it.
void test_a_write_whose_refresh_is_busy_keeps_it() {
	CHECK_TRUE(node().ready());
	auto& pool = *XapiandManager::manager()->database_pool;
	const auto endpoints = index_endpoints("turn_deadline_refresh");
	auto entry = pin_index(pool, endpoints[0].path, WRITE);
	const auto error = write_behind_a_holder(entry.entry(), WRITE | DB_REFRESH, false, "refreshed");
	std::fprintf(stderr, "%s a refresh=true write whose refresh is busy %s\n", error ? "FAIL" : "ok  ", error ? ("threw: " + what(error)).c_str() : "answers written");
	CHECK_TRUE(error == nullptr);
	const auto count = count_of(endpoints[0].path);
	std::fprintf(stderr, "%s the busy refresh's write reads back (%u)\n", count == engine::doccount{1} ? "ok  " : "FAIL", static_cast<unsigned>(count));
	CHECK_EQ(count, engine::doccount{1});
}


// An ack=none plus refresh write whose apply does not come by its deadline answers written (it is logged); it applies
// once the group's apply goes on, and a read sees it.
void test_an_ack_none_write_whose_apply_is_late_keeps_it() {
	CHECK_TRUE(node().ready());
	auto& pool = *XapiandManager::manager()->database_pool;
	const auto endpoints = index_endpoints("turn_deadline_ack_none");
	const int flags = WRITE | DB_ACK_NONE | DB_REFRESH;
	Shard probe(pin_index(pool, endpoints[0].path, WRITE), WRITE, {}, cluster::unrequested);
	auto* group = probe.group();
	CHECK_TRUE(group != nullptr);
	if (group == nullptr) {
		return;
	}
	// The next command's apply holds the group's chore past the write's deadline: its applied position waits.
	std::atomic<bool> slow{true};
	const auto hook_ = group->app.applied;
	group->app.applied = [&slow, hook = hook_] {
		if (slow.exchange(false)) {
			std::this_thread::sleep_for(1500ms);
		}
		if (hook) {
			hook();
		}
	};
	const auto bound = cluster::testing::Bounds::until(std::chrono::steady_clock::now() + 500ms);
	auto pin = pin_index(pool, endpoints[0].path, flags);
	auto error = on_loop([&]() -> task::task<void> {
		Shard shard(std::move(pin), flags, {}, bound);
		(void)co_await shard.add_document(make("unapplied"));
	});
	std::fprintf(stderr, "%s an ack=none plus refresh write whose apply is late %s\n", error ? "FAIL" : "ok  ", error ? ("threw: " + what(error)).c_str() : "answers written");
	CHECK_TRUE(error == nullptr);
	CHECK_TRUE(!slow.load());   // the apply ran: the hook held it
	const bool applied = eventually([&] { return count_of(endpoints[0].path) == 1; }, 5s);
	std::fprintf(stderr, "%s the late apply's write reads back\n", applied ? "ok  " : "FAIL");
	CHECK_TRUE(applied);
	group->app.applied = hook_;
}


int main() {
	test_a_restore_whose_commit_is_busy_keeps_its_writes();
	test_a_restore_past_its_deadline_keeps_its_writes();
	test_a_write_whose_commit_is_busy_is_committed_by_the_autocommit();
	test_a_write_whose_refresh_is_busy_keeps_it();
	test_an_ack_none_write_whose_apply_is_late_keeps_it();
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
