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

// The index registry (docs/design/phase7c.md D5, D6, D7): single-flight opens that never block a
// thread, the turn every operation on an index takes (timers included), a deadline that answers
// `busy`, the close protocol and a request racing it, one turn per task, a commit that joins the one in
// flight, the groups over the journal, and the engine in host mode behind all of it. Each test opens
// real indexes in the working directory.

#include "test_harness.h"

#include <algorithm>
#include <cctype>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <coroutine>
#include <deque>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <mutex>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_set>
#include <vector>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include "database/data.h"
#include "database/flags.h"
#include "database/handler.h"
#include "database/lock.h"
#include "database/pool.h"
#include "database/replica_list.h"
#include "pool_support.h"
#include "database/shard.h"
#include "cluster/groups.h"                 // for cluster::Groups
#include "cluster/bounds.h"                 // for cluster::testing::Bounds
#include "database/index_delete.h"         // for index_delete::intents
#include "engine/strata/io_options.h"      // for engine::strata::posix_io_options
#include "database/shard_group.h"
#include "engine/strata/freshness.h"   // for engine::strata::Freshness
#include "engine/callbacks.h"
#include "engine/chores.h"
#include "engine/document.h"
#include "engine/error.h"
#include "engine/host_asio.h"
#include "engine/query.h"
#include "engine/search.h"
#include "engine/sync.h"
#include "engine/strata/owed.h"
#include "completion/posix.h"
#include "journal/host.h"
#include "length.h"
#include "node.h"
#include "reactor.h"
#include "faultlab/faultfs.h"
#include "strata/core/owner.hh"   // for strata::lease_scope, strata::detail::off_owner_changes
#include "task.hh"
#include "utype.hh"
#include "work_pool.hh"

using namespace std::chrono_literals;

struct PoolTestAccess {
	// Swaps an open entry's chores: the engine runs its own on the new ones from here on.
	static void set_chores(ShardEndpoint& entry, std::unique_ptr<engine::Chores> chores) {
		entry.chores = std::move(chores);
		entry.engine_->use_chores(entry.chores.get());
	}
	static std::unique_ptr<engine::Chores> take_chores(ShardEndpoint& entry) { return std::move(entry.chores); }
	// The catalog's commit chore, as the catalog runs it (no pin held by the caller's turn).
	static void commit_blocking(ShardEndpoint& entry) { entry.commit_blocking(); }
	static std::function<bool(const Endpoint&)>& schedule_group_commit() { return ShardEndpoint::schedule_group_commit; }
	static prospect::index& index(ShardEndpoint& entry) { return *entry.index_; }
	static ShardGroup* group(ShardEndpoint& entry) { return entry.group_.get(); }
	static IndexCatalog::handle where(const IndexPin& pin) { return pin.pin_.where(); }
	static void patience(DatabasePool& pool, std::chrono::milliseconds wait) { pool.patience_ = wait; }
	static bool dropping(DatabasePool& pool, const std::string& key) { return pool.dropping(key); }
	// Whether nobody holds the index's turn right now.
	static bool turn_is_free(ShardEndpoint& entry) {
		if (!entry.turn.try_lock()) { return false; }
		entry.turn.unlock();
		return true;
	}
	static std::uint64_t applied(ShardEndpoint& entry) { return entry.applied_.load(); }
	static engine::Chores& chores(ShardEndpoint& entry) { return *entry.chores; }
	// As if a task posted to the control loop had not ended.
	static void count_detached(DatabasePool& pool, int by) {
		if (by > 0) { pool.detached_.fetch_add(static_cast<std::size_t>(by)); } else { pool.detached_.fetch_sub(static_cast<std::size_t>(-by)); }
	}
	// As if a write landed after a commit began: one more write applied, and not yet committed.
	static void write_lands(ShardEndpoint& entry) {
		entry.applied_.fetch_add(1);
		entry.modified.store(true);
	}
	// Wraps the pool's executor, which the indexes opened from here on run their merges on; call it before any pin.
	// The catalog keeps the inner one, which the wrapper owns, so it lives as long as before.
	template <typename Wrapper>
	static Wrapper& wrap_executor(DatabasePool& pool) {
		auto wrapper = std::make_unique<Wrapper>(std::move(pool.executor_));
		auto* raw = wrapper.get();
		pool.executor_ = std::move(wrapper);
		return *raw;
	}
};

namespace {

using A = PoolTestAccess;

// The catalog of a pool of one partition: every pool here keeps under 32 indexes open (docs/design/cheap-reopen.md D1).
IndexCatalog& one_catalog(DatabasePool& pool) {
	CHECK_EQ(pool.partitions(), 1u);
	return pool.partition(0);
}

std::string fresh_name(const char* name) {
	return std::string("pool_test_") + name + ".db";
}

std::string fresh(const char* name) {
	std::string path = std::string("pool_test_") + name + ".db";
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");   // a journal's replica list
	return path;
}

engine::Document make(const std::string& key, const std::string& data) {
	engine::Document doc;
	doc.set_key(key);
	doc.add_term(doc.field("f"), "body", 2);
	doc.set_data(data);
	return doc;
}

template <typename F>
engine::errc error_kind(F&& f) {
	try {
		f();
	} catch (const engine::Error& error) {
		return error.kind;
	}
	return engine::errc::internal;
}

// Writes without an autocommit (it needs a manager); without a journal, the registry's own behaviour.
constexpr int WRITE = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;

// A request's pin on the index at `path` (it opens it, and creates it with WRITE's flags).
IndexPin pin(DatabasePool& pool, const std::string& path, int flags = WRITE) {
	return engine::sync_wait(pool.pin(Endpoint(path), flags, cluster::unrequested));
}

// A use of the index `entry` pins: a pin of its own, as lock_shard makes one.
Shard use(const IndexPin& entry, int flags) {
	return Shard(engine::sync_wait(entry.pool()->pin(Endpoint(entry->path), flags, cluster::unrequested)), flags, {}, cluster::unrequested);
}

// The slot of the index a pin holds, and its state in the catalog's snapshot (free when it has none).
std::uint32_t slot_of(const IndexPin& pin) {
	return A::where(pin).slot;
}

strata::slot_state state_of(DatabasePool& pool, const std::string& path) {
	for (const auto& slot : one_catalog(pool).snapshot()) {
		if (slot.key == path) {
			return slot.state;
		}
	}
	return strata::slot_state::free;
}

// Waits for `flag`, up to a few seconds.
bool eventually(const std::atomic<bool>& flag, std::chrono::milliseconds limit = 5s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!flag && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	return flag.load();
}

// Holds an index's turn from a thread of its own until released: the tests then run an operation and see whether it waits.
class HoldTurn {
public:
	HoldTurn(ShardEndpoint& entry, int flags) {
		thread_ = std::thread([this, &entry, flags] {
			engine::sync_wait(hold(entry, flags));
		});
		wait_until_held();
	}
	~HoldTurn() { release(); }

	void release() {
		release_.set();
		if (thread_.joinable()) {
			thread_.join();
		}
	}

private:
	void wait_until_held() { eventually(held_); }

	task::task<void> hold(ShardEndpoint& entry, int flags) {
		auto turn = co_await entry.take_turn(flags, cluster::unrequested, {});
		held_ = true;
		co_await release_;
	}

	std::atomic<bool> held_{false};
	task::event release_;
	std::thread thread_;
};

// Runs `op` on a thread of its own, and reports whether it ended: an operation that takes the turn does not end while it is held.
class Running {
public:
	explicit Running(std::function<void()> op) {
		thread_ = std::thread([this, op = std::move(op)] {
			try {
				op();
			} catch (const engine::Error&) {
				error_ = std::current_exception();   // read by kind() after the join, where TSan sees the order
				threw_ = true;
			}
			done_ = true;
		});
	}
	~Running() { join(); }
	bool done() const { return done_; }
	bool threw() const { return threw_; }
	// What the operation threw, read here and not in the thread: waiters that share one exception object release it
	// through a refcount in libstdc++, which TSan does not see, so a read in the thread looks like a race with the free.
	engine::errc kind() const {
		if (!error_) {
			return engine::errc::internal;
		}
		try {
			std::rethrow_exception(error_);
		} catch (const engine::Error& error) {
			return error.kind;
		}
	}
	void join() {
		if (thread_.joinable()) {
			thread_.join();
		}
	}

private:
	std::atomic<bool> done_{false};
	bool threw_ = false;
	std::exception_ptr error_;
	std::thread thread_;
};

// A runner of chores that can hold or fail the next flush-class one: how the tests make a commit slow or broken.
class GateChores final : public engine::Chores {
public:
	explicit GateChores(std::unique_ptr<engine::Chores> inner) : inner_(std::move(inner)) { }

	// The next flush chore waits for release(), then fails when `fail`.
	void arm(bool fail = false) {
		std::lock_guard<std::mutex> lk(m_);
		armed_ = true;
		fail_ = fail;
		gate_ = std::make_shared<task::event>();
		entered_ = false;
	}
	const std::atomic<bool>& entered_flag() const { return entered_; }
	void release() {
		std::shared_ptr<task::event> gate;
		{
			std::lock_guard<std::mutex> lk(m_);
			gate = gate_;
		}
		if (gate) {
			gate->set();
		}
	}

	task::task<void> run(engine::ChoreClass cls, std::function<void()> fn) override {
		if (cls == engine::ChoreClass::flush) {
			std::shared_ptr<task::event> gate;
			bool fail = false;
			{
				std::lock_guard<std::mutex> lk(m_);
				if (armed_) {
					armed_ = false;
					gate = gate_;
					fail = fail_;
				}
			}
			if (gate) {
				entered_ = true;
				co_await *gate;
				if (fail) {
					throw engine::Error(engine::errc::database, "injected failure of a commit");
				}
			}
		}
		co_await inner_->run(cls, std::move(fn));
	}

private:
	std::unique_ptr<engine::Chores> inner_;
	std::mutex m_;
	bool armed_ = false;
	bool fail_ = false;
	std::shared_ptr<task::event> gate_;
	std::atomic<bool> entered_{false};
};

// Counts the chores of each class that an index runs.
class CountingChores final : public engine::Chores {
public:
	explicit CountingChores(std::unique_ptr<engine::Chores> inner) : inner_(std::move(inner)) { }
	task::task<void> run(engine::ChoreClass cls, std::function<void()> fn) override {
		++counts_[static_cast<int>(cls)];
		co_await inner_->run(cls, std::move(fn));
	}
	std::size_t count(engine::ChoreClass cls) const { return counts_[static_cast<int>(cls)].load(); }

private:
	std::unique_ptr<engine::Chores> inner_;
	std::atomic<std::size_t> counts_[3] = {};
};

CountingChores& count_chores(ShardEndpoint& entry) {
	auto counting = std::make_unique<CountingChores>(A::take_chores(entry));
	auto* raw = counting.get();
	A::set_chores(entry, std::move(counting));
	return *raw;
}

GateChores& gate_chores(ShardEndpoint& entry) {
	auto gate = std::make_unique<GateChores>(A::take_chores(entry));
	auto* raw = gate.get();
	A::set_chores(entry, std::move(gate));
	return *raw;
}


// An executor whose work stops at its next checkpoint while held: a merge then stays pending until let go.
class GatedExecutor final : public strata::executor {
public:
	explicit GatedExecutor(std::unique_ptr<strata::executor> inner) : inner_(std::move(inner)) { }
	~GatedExecutor() override { let_go(); }

	void hold() {
		std::lock_guard<std::mutex> lk(m_);
		held_ = true;
	}
	void let_go() {
		{
			std::lock_guard<std::mutex> lk(m_);
			held_ = false;
		}
		cv_.notify_all();
	}

	std::unique_ptr<group> open() override { return inner_->open(); }
	std::uint64_t now() override { return inner_->now(); }
	bool sleep_until(std::uint64_t t, const task::cancel_token& stop) override { return inner_->sleep_until(t, stop); }
	bool checkpoint(const task::cancel_token& stop) override {
		std::unique_lock<std::mutex> lk(m_);
		while (held_ && !stop.requested()) {
			cv_.wait_for(lk, 1ms);
		}
		lk.unlock();
		return inner_->checkpoint(stop);
	}

private:
	std::unique_ptr<strata::executor> inner_;
	std::mutex m_;
	std::condition_variable cv_;
	bool held_ = false;
};

// Waits for `pred`, up to a few seconds.
template <typename Pred>
bool until(Pred&& pred, std::chrono::milliseconds limit = 5s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!pred() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(1ms);
	}
	return pred();
}

// A sweep at 1 kHz that demotes and closes an index idle for a millisecond.
IndexSweep fast_sweep() {
	return {1ms, 1ms, 1ms};
}

// Writes one-document segments until the index has a merge pending (the policy merges them).
// New documents keyed `prefix`N until a merge is pending.
void make_a_merge(Shard& shard, prospect::index& index, const std::string& prefix = "K") {
	for (int i = 0; i < 200 && index.merges_pending() == 0; ++i) {
		engine::sync_wait(shard.add_document(make(prefix + std::to_string(i), "d")));
		engine::sync_wait(shard.engine_for_read());
	}
}


// A spy that stops inside its first see() until released: the search that runs it holds its views of the index.
class BlockingSpy final : public engine::MatchSpy {
public:
	std::atomic<bool> inside{false};
	std::shared_future<void> gate;

	void see(const engine::DocView&, double) override {
		if (!inside.exchange(true)) {
			gate.wait();
		}
	}
	std::unique_ptr<engine::MatchSpy> clone() const override { return std::make_unique<BlockingSpy>(); }
	std::string name() const override { return "BlockingSpy"; }
	std::string serialize() const override { return ""; }
	std::unique_ptr<engine::MatchSpy> unserialize(std::string_view) const override { return std::make_unique<BlockingSpy>(); }
	std::string serialize_results() const override { return ""; }
	void merge_results(std::string_view) override { }
	std::string description() const override { return "BlockingSpy"; }
};

// A search held open on a thread of its own, between the first match it sees and release(). It ended at once when
// it threw (kind() says why).
class HeldSearch {
public:
	explicit HeldSearch(Shard& shard) {
		spy_.gate = release_.get_future().share();
		thread_ = std::thread([this, &shard] {
			try {
				auto* eng = engine::sync_wait(shard.engine_for_read());
				auto prepared = engine::prepare(engine::Query::term("f", "body"));
				engine::SearchRequest request;
				request.query = prepared.get();
				request.maxitems = 10;
				request.spy = &spy_;
				hits_ = engine::sync_wait(engine::search(std::vector<engine::Shard*>{eng}, request)).hits.size();
			} catch (const engine::Error& error) {
				kind_ = error.kind;
				threw_ = true;
			}
			done_ = true;
		});
		const auto end = std::chrono::steady_clock::now() + 5s;
		while (!spy_.inside && !done_ && std::chrono::steady_clock::now() < end) {
			std::this_thread::sleep_for(1ms);
		}
	}
	~HeldSearch() { release(); }

	bool holding() const { return spy_.inside && !done_; }
	bool threw() const { return threw_; }
	engine::errc kind() const { return kind_; }
	std::size_t hits() const { return hits_; }

	void release() {
		if (!released_) {
			released_ = true;
			release_.set_value();
		}
		if (thread_.joinable()) {
			thread_.join();
		}
	}

private:
	BlockingSpy spy_;
	std::promise<void> release_;
	std::thread thread_;
	std::atomic<bool> done_{false};
	std::atomic<bool> released_{false};
	bool threw_ = false;
	engine::errc kind_ = engine::errc::internal;
	std::size_t hits_ = 0;
};

std::size_t count_files(const std::string& path) {
	std::size_t files = 0;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(path)) {
		files += entry.is_regular_file() ? 1 : 0;
	}
	return files;
}


// Kills the process when a test hangs: a task that blocks a thread it needed shows as a hang.
class Watchdog {
public:
	explicit Watchdog(const char* name, std::chrono::seconds limit = 60s) : name_(name) {
		thread_ = std::thread([this, limit] {
			const auto end = std::chrono::steady_clock::now() + limit;
			while (!done_ && std::chrono::steady_clock::now() < end) {
				std::this_thread::sleep_for(20ms);
			}
			if (!done_) {
				std::fprintf(stderr, "  FAIL %s: hung\n", name_);
				std::_Exit(1);
			}
		});
	}
	~Watchdog() {
		done_ = true;
		thread_.join();
	}

private:
	const char* name_;
	std::atomic<bool> done_{false};
	std::thread thread_;
};

// The committed revision of the index a Shard uses.
engine::rev revision_of(Shard& shard) {
	engine::sync_wait(shard.ready());
	return shard.engine().revision();
}

// With a journal, each index is a lone-voter group over its slot's index (cluster-release D2, D169): the open opens
// it, the pool's shutdown closes it through close_payload, which leaves it closed in the journal's table, and a new
// process recovers it under the same id.
void test_an_index_is_a_lone_voter_group() {
	const auto journal = fresh("journal");
	const auto path = fresh("group");
	kronuz::consensus::GroupId id = 0;
	for (int process = 0; process < 2; ++process) {
		{
			cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
			DatabasePool pool(control_loop(), 8);
			pool.set_groups(journal_host);
			auto entry = pin(pool, path);
			auto* group = A::group(entry.entry());
			REQUIRE(group != nullptr);
			CHECK_FALSE(group->group.fenced());
			CHECK(group->group.readable());
			const auto mine = group->marker.group;   // no root: the node's own id (D3)
			CHECK_EQ(group->group.id(), mine);
			CHECK_NE(mine & LOCAL_GROUP_BIT, 0u);
			if (process == 0) {
				id = mine;
			}
			CHECK_EQ(mine, id);   // the same index, the same group
			Shard shard = use(entry, WRITE);
			engine::sync_wait(shard.add_document(make("K" + std::to_string(process), "v")));
			CHECK_TRUE(engine::sync_wait(shard.commit()));
		}
		kronuz::journal::Host host(std::make_shared<kronuz::journal::PosixIO>(journal, kronuz::journal::PosixIOOptions{kronuz::journal::FlushMode::plain}), kronuz::journal::Identity{'X', 'J'}, kronuz::journal::HostOptions{1, kronuz::journal::TurnLogOptions{}});
		CHECK(host.status(id) == kronuz::journal::GroupStatus::closed);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A write the group acknowledged is durable at its answer (D2): a process killed before any commit or close loses
// none, and the next process's open replays it from the journal before it serves a read.
void test_an_acknowledged_write_survives_a_kill() {
	const auto journal = fresh("journal_kill");
	const auto path = fresh("group_kill");
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		::alarm(30);
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		engine::sync_wait(shard.add_document(make("Kk", "acknowledged")));
		std::fflush(nullptr);
		::raise(SIGKILL);   // no commit and no close: only the journal has the write
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		auto view = engine::sync_wait(shard.get_view(1));
		CHECK_EQ(view->data(), "acknowledged");
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// Read-your-writes on a lone voter (Q-F27 (a)): a get-by-id and a search right after an acknowledged write see it,
// with no commit between: the group's apply leaves the shard dirty, so a read refreshes it rather than serving the
// last periodic refresh.
void test_a_lone_voter_reads_its_writes() {
	const auto journal = fresh("journal_ryw");
	const auto path = fresh("group_ryw");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		auto prepared = engine::prepare(engine::Query::term("f", "body"));
		for (std::size_t i = 1; i <= 3; ++i) {
			const auto data = "v" + std::to_string(i);
			auto written = engine::sync_wait(shard.add_document(make("K" + std::to_string(i), data)));
			auto view = engine::sync_wait(shard.get_view(written.did));
			REQUIRE(view != nullptr);
			CHECK_EQ(view->data(), data);
			auto* eng = engine::sync_wait(shard.engine_for_read());
			engine::SearchRequest request;
			request.query = prepared.get();
			request.maxitems = 10;
			CHECK_EQ(engine::sync_wait(engine::search(std::vector<engine::Shard*>{eng}, request)).hits.size(), i);
		}
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// Holds the group's chore until released: with the index's write lease, as a replica's apply does in no turn, or
// with none (`index` null), as a sync or a checkpoint's capture keeps the lane busy.
class HoldChore {
public:
	HoldChore(ShardGroup& group, prospect::index* index) {
		task::spawn(group.chore(), hold(index, holding_, release_.get_future()));
		holding_.get_future().wait();
	}
	~HoldChore() { release(); }
	void release() {
		if (!released_) {
			released_ = true;
			release_.set_value();
		}
	}

private:
	static task::task<void> hold(prospect::index* index, std::promise<void>& holding, std::future<void> released) {
		std::optional<strata::lease_scope> lease;
		if (index != nullptr) {
			lease.emplace(index->lease());
		}
		holding.set_value();
		released.wait();
		co_return;
	}
	std::promise<void> holding_, release_;
	bool released_ = false;
};

// Each engine chore of a group's index (journal-durability.md "Who writes the index"): a replica's apply holds the
// index's write lease on the group's chore in no turn, so each runs behind it on that chore, never beside it on
// another thread ("a writer call while another thread holds the index's write lease", strata's owner.hh). The ops
// run while a stand-in apply holds the chore: none may end before its release, none may break the lease, and each
// answers as the index holds.
void test_a_group_index_is_used_on_its_chore() {
	Watchdog watchdog("the group's index is used on its chore");
	const auto journal = fresh("journal_chore");
	const auto path = fresh("group_chore");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		auto* group = A::group(entry.entry());
		REQUIRE(group != nullptr);
		Shard shard = use(entry, WRITE);
		auto& breaks = strata::detail::off_owner_changes();
		strata::detail::abort_on_owner_break().store(false);
		int written = 0;
		engine::docid last = 0;
		const auto behind = [&](const char* what, const std::function<void()>& op) {
			last = engine::sync_wait(shard.add_document(make("K" + std::to_string(++written), "v"))).did;   // leaves it dirty
			const auto before = breaks.load();
			HoldChore hold(*group, &A::index(entry.entry()));
			Running running(op);
			std::this_thread::sleep_for(150ms);
			const bool beside = running.done();
			hold.release();
			running.join();
			std::fprintf(stderr, "  %s: %s, %llu lease breaks\n", what, beside ? "ran beside the apply" : "waited behind it",
						 static_cast<unsigned long long>(breaks.load() - before));
			CHECK_FALSE(beside);
			CHECK_EQ(breaks.load(), before);
			CHECK_FALSE(running.threw());
		};
		std::string data;
		behind("a read's refresh", [&] { data = engine::sync_wait(shard.get_view(last))->data(); });
		CHECK_EQ(data, "v");
		behind("settle_merges", [&] { (void)engine::sync_wait(entry.entry().settle_merges(WRITE)); });
		engine::CheckResult checked;
		behind("the integrity check", [&] { checked = engine::sync_wait(shard.check()); });
		CHECK_EQ(checked.errors, 0u);
		strata::detail::abort_on_owner_break().store(true);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A write's reads at the leader (journal-durability.md "Who writes the index"): past its ready point, its turn is the
// index's one writer once caught up, so its holder reads, as prepare does, and never waits behind the chore's
// applies and syncs: an ack=none write answers at its placement while the chore is busy. Each written read answers
// by value while a lease-free hold keeps the chore busy, and breaks no lease.
void test_a_leaders_written_reads_run_in_its_turn() {
	Watchdog watchdog("a leader's written reads run in its turn");
	const auto journal = fresh("journal_written");
	const auto path = fresh("group_written");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		auto* group = A::group(entry.entry());
		REQUIRE(group != nullptr);
		Shard shard = use(entry, WRITE);
		const auto first = engine::sync_wait(shard.add_document(make("K1", "v"))).did;   // its ready point runs
		const auto second = engine::sync_wait(shard.add_document(make("K2", "v"))).did;
		auto& breaks = strata::detail::off_owner_changes();
		strata::detail::abort_on_owner_break().store(false);
		const auto before = breaks.load();
		const auto in_turn = [&](const char* what, const std::function<void()>& op) {
			HoldChore hold(*group, nullptr);
			Running running(op);
			const auto end = std::chrono::steady_clock::now() + 10s;
			while (!running.done() && std::chrono::steady_clock::now() < end) {
				std::this_thread::sleep_for(2ms);
			}
			const bool answered = running.done();
			hold.release();
			running.join();
			std::fprintf(stderr, "  %s: %s\n", what, answered ? "answered while the chore was busy" : "waited behind the chore");
			CHECK_TRUE(answered);
			CHECK_FALSE(running.threw());
		};
		engine::docid did = 0;
		in_turn("written_key", [&] { did = engine::sync_wait(shard.written_key("K2")); });
		CHECK_EQ(did, second);
		std::pair<engine::doccount, std::uint64_t> load{};
		in_turn("written_load", [&] { load = engine::sync_wait(shard.written_load()); });
		CHECK_EQ(load.first, 2u);
		std::vector<engine::docid> dids;
		in_turn("written_keys", [&] { dids = engine::sync_wait(shard.written_keys({"K1", "K2", "K3"})); });
		CHECK_EQ(dids, (std::vector<engine::docid>{first, second, 0}));
		CHECK_EQ(breaks.load(), before);
		strata::detail::abort_on_owner_break().store(true);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A group's chore is a device lane: an install's abandon_merges joins the merges in flight there (WorkGroup::wait,
// whose block guard is engine::check_may_block), as strata applies and syncs there; no violation is counted.
void test_a_group_chore_may_wait_for_work() {
	Watchdog watchdog("a group's chore may wait");
	const auto journal = fresh("journal_lane");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		const auto before = engine::blocking_violations();
		std::promise<void> waited;
		task::spawn(journal_host.chore(1), [](WorkPool& work, std::promise<void>& done) -> task::task<void> {
			{
				WorkGroup merges(work);  // ends (its destructor waits on the pool) before the test frees the pool
				merges.wait();
			}
			done.set_value();
			co_return;
		}(pool.work_pool(), waited));
		waited.get_future().wait();
		CHECK_EQ(engine::blocking_violations(), before);
	}
	std::filesystem::remove_all(journal);
}

// A refresh in flight leaves the shard dirty until its view is published, so a read that finds it clean (with no
// turn, ShardEndpoint::fresh) reads a view holding its own write; an apply after the refresh began stays owed, and a
// late overlapping refresh lowers nothing (stall_load's light pairs: a GET right after its PUT).
void test_a_refresh_in_flight_leaves_the_shard_dirty() {
	engine::strata::Freshness fresh;
	CHECK_FALSE(fresh.dirty());
	fresh.applied();
	CHECK_TRUE(fresh.dirty());
	const auto first = fresh.target();
	CHECK_TRUE(fresh.owes(first));
	CHECK_TRUE(fresh.dirty());             // the refresh's view is not published yet
	fresh.applied();                       // lands while it runs
	fresh.published(first);
	CHECK_TRUE(fresh.dirty());             // the later apply is still owed
	const auto second = fresh.target();
	fresh.published(second);
	CHECK_FALSE(fresh.dirty());
	fresh.published(first);                // an overlapping refresh that began earlier ends last
	CHECK_FALSE(fresh.dirty());
	CHECK_FALSE(fresh.owes(second));
}

// A request body in pieces of `piece` bytes.
class Pieces final : public DatabaseHandler::BodyChunks {
	std::string bytes_;
	std::size_t piece_;
	std::size_t at_ = 0;

public:
	Pieces(std::string bytes, std::size_t piece) : bytes_(std::move(bytes)), piece_(piece) { }
	task::task<bool> next(std::string& chunk) override {
		if (at_ == bytes_.size()) {
			co_return false;
		}
		chunk = bytes_.substr(at_, piece_);
		at_ += chunk.size();
		co_return true;
	}
};

// The stored blob of `ct` in the document `did` names, read back through the shard as a request reads it.
std::pair<Locator::Type, std::string> stored_blob(Shard& shard, engine::docid did, const std::string& ct) {
	auto view = engine::sync_wait(shard.get_view(did));
	const Data data(view->data());
	for (const auto& locator : data) {
		if (locator.ct_type.to_string() == ct) {
			CHECK_GE(locator.volume, 1);   // placed by apply, never the prepare's placeholder
			const auto stored = engine::sync_wait(shard.storage_get_stored(locator));
			return {locator.type, std::string(unserialize_string_at(STORED_BLOB, stored))};
		}
	}
	CHECK(false);   // no stored blob of `ct`
	return {};
}

// A stored blob travels in its write's command (D3) and an uploaded one in its chunk entries (D12): both read back
// byte-equal after `kill -9` with no commit and no close, from the journal's replay alone.
void test_stored_blobs_survive_a_kill() {
	const auto journal = fresh("journal_blobs");
	const auto path = fresh("group_blobs");
	std::string compressible;
	for (int i = 0; i < 2048; ++i) {
		compressible += "blob" + std::to_string(i % 7);
	}
	std::string small = "a small blob";
	std::string uploaded;
	for (int i = 0; i < 300000; ++i) {
		uploaded.push_back(static_cast<char>((i * 131 + i / 7) & 0xff));
	}
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		::alarm(60);
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		Data data;
		data.update(ct_type_t("text/plain"), -1, 0, 0, compressible);
		data.update(ct_type_t("application/x-small"), -1, 0, 0, small);
		data.flush();
		auto doc = make("Kstored", "");
		doc.set_data(data.serialize());
		engine::sync_wait(shard.replace_document_term("Kstored", std::move(doc)));
		// An upload: its chunks first, then the document as its final entry.
		auto* group = shard.group();
		ChunkedUpload upload(engine::sync_wait(next_chunked_id(*group)), uploaded.size(), 64 * 1024);
		Pieces body(uploaded, 10000);
		engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), upload, body));
		Data placeholder;
		placeholder.update(ct_type_t("video/mp4"), 0, 0, uploaded.size());
		placeholder.flush();
		auto up = make("Kup", "");
		up.set_data(placeholder.serialize());
		engine::sync_wait(shard.replace_document_term("Kup", std::move(up), false, true, &upload));
		std::fflush(nullptr);
		::raise(SIGKILL);   // no commit and no close: only the journal has the writes
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		const auto [text_type, text] = stored_blob(shard, 1, "text/plain");
		CHECK(text_type == Locator::Type::zstd_compressed_stored);   // compressed at prepare
		CHECK(text == compressible);
		const auto [small_type, small_read] = stored_blob(shard, 1, "application/x-small");
		CHECK(small_type == Locator::Type::stored);
		CHECK(small_read == small);
		const auto [up_type, up_read] = stored_blob(shard, 2, "video/mp4");
		CHECK(up_type == Locator::Type::stored);
		CHECK(up_read == uploaded);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A RESTORE's slice through the group (D17): its writes go as batch commands, far fewer log entries than writes, and
// each write's docid and version come from its batch's verdict.
void test_a_restore_slice_is_batch_commands() {
	const auto journal = fresh("journal_restore");
	const auto path = fresh("group_restore");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		engine::sync_wait(shard.ready());
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		constexpr std::size_t N = 200;
		std::vector<SliceWrite> writes(N);
		for (std::size_t i = 0; i < N; ++i) {
			writes[i].idx = i;
			writes[i].term = "Kr" + std::to_string(i);
			writes[i].doc = make(writes[i].term, "restored " + std::to_string(i));
		}
		const auto before = group->group.applied();
		std::size_t at = 0;
		std::unordered_set<std::string> missed;
		while (at < writes.size()) {
			engine::sync_wait(shard.apply_slice(engine::inline_chores(), writes, at, std::chrono::seconds(10), missed));
		}
		CHECK_LT(group->group.applied() - before, N / 10);   // N writes in a handful of commands
		std::set<engine::docid> dids;
		for (std::size_t i = 0; i < N; ++i) {
			CHECK_FALSE(writes[i].error);
			CHECK_FALSE(writes[i].missed);
			CHECK_EQ(writes[i].info.version, 1u);
			CHECK_EQ(writes[i].info.term, writes[i].term);
			dids.insert(writes[i].info.did);
		}
		CHECK_EQ(dids.size(), N);
		auto view = engine::sync_wait(shard.get_view(writes[N - 1].info.did));
		CHECK_EQ(view->data(), "restored " + std::to_string(N - 1));
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A write, a read, and a commit through a Shard.
void test_smoke() {
	DatabasePool pool(control_loop(), 8);
	Endpoint endpoint(fresh("smoke"));
	auto entry = pin(pool, endpoint.path);
	Shard shard = use(entry, WRITE);
	auto written = engine::sync_wait(shard.add_document(make("Ka", "a")));
	CHECK_EQ(written.did, 1u);
	auto view = engine::sync_wait(shard.get_view(1));  // the read refreshes first: the write is seen
	CHECK_EQ(view->data(), "a");
	CHECK_TRUE(engine::sync_wait(shard.commit()));
	CHECK_EQ(one_catalog(pool).stats().opens, 1u);
}

// Opening never waits on a thread: two uses of one index on one thread open it once and finish, though
// the second must wait for the first's open. A thread that blocked on the open could not run the chore's
// completion that the first is waiting for.
void test_opening_never_waits_on_a_thread() {
	Watchdog watchdog("opening never waits on a thread");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("nowait"));
	Shard a = use(entry, WRITE);
	Shard b = use(entry, WRITE);
	std::vector<task::task<void>> both;
	both.push_back(a.ready());
	both.push_back(b.ready());
	engine::sync_wait(task::when_all(std::move(both)));
	CHECK_EQ(one_catalog(pool).stats().opens, 1u);
}

// Many users of a new index at once: one open (the single flight), and every user gets the engine.
void test_concurrent_opens_are_one_flight() {
	Watchdog watchdog("concurrent opens are one flight");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("flight"));
	std::vector<std::thread> threads;
	std::atomic<int> opened{0};
	for (int t = 0; t < 8; ++t) {
		threads.emplace_back([&] {
			Shard shard = use(entry, WRITE);
			engine::sync_wait(shard.ready());
			if (!shard.engine().uuid().empty()) {
				++opened;
			}
		});
	}
	for (auto& thread : threads) {
		thread.join();
	}
	CHECK_EQ(opened.load(), 8);
	CHECK_EQ(one_catalog(pool).stats().opens, 1u);
}

// Every operation on an index takes its turn: it does not end while another task holds the turn, and it
// ends once the turn is released.
template <typename Op>
void waits_for_the_turn(const char* name, Op op) {
	Watchdog watchdog(name);
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh(name));
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.add_document(make("Kseed", "seed")));  // something to replace, delete and commit
	{
		HoldTurn hold(entry.entry(), WRITE);
		Running running([&] { op(shard); });
		std::this_thread::sleep_for(150ms);
		CHECK_FALSE(running.done());
		hold.release();
		running.join();
		CHECK_TRUE(running.done());
		CHECK_FALSE(running.threw());
	}
}

void test_every_operation_takes_the_turn() {
	waits_for_the_turn("turn_add", [](Shard& s) { engine::sync_wait(s.add_document(make("Kb", "b"))); });
	waits_for_the_turn("turn_replace", [](Shard& s) { engine::sync_wait(s.replace_document(1, make("Kseed", "again"))); });
	waits_for_the_turn("turn_replace_term", [](Shard& s) { engine::sync_wait(s.replace_document_term("Kseed", make("Kseed", "term"))); });
	waits_for_the_turn("turn_delete", [](Shard& s) { engine::sync_wait(s.delete_document(1)); });
	waits_for_the_turn("turn_delete_term", [](Shard& s) { engine::sync_wait(s.delete_document_term("Kseed")); });
	waits_for_the_turn("turn_metadata", [](Shard& s) { engine::sync_wait(s.set_metadata("name", "value")); });
	waits_for_the_turn("turn_commit", [](Shard& s) { engine::sync_wait(s.commit()); });
	// A read that finds something applied since the last refresh refreshes: a lease operation.
	waits_for_the_turn("turn_refresh_for_read", [](Shard& s) { engine::sync_wait(s.get_view(1)); });
}

// A read that has nothing to refresh takes no turn: it does not wait behind a writer.
void test_a_read_with_nothing_to_refresh_takes_no_turn() {
	Watchdog watchdog("a read takes no turn");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("readsnoturn"));
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	engine::sync_wait(shard.engine_for_read());  // refreshes: nothing is owed now
	HoldTurn hold(entry.entry(), WRITE);
	std::string data;
	Running running([&] { data = engine::sync_wait(shard.get_view(1))->data(); });
	std::this_thread::sleep_for(150ms);
	CHECK_TRUE(running.done());
	hold.release();
	running.join();
	CHECK_EQ(data, "a");
}

// The debounced autocommit is a task that takes the turn like any request, and commits what is pending.
void test_the_autocommit_task_takes_the_turn() {
	Watchdog watchdog("the autocommit task");
	DatabasePool pool(control_loop(), 8);
	Endpoint endpoint(fresh("autocommit"));
	auto entry = pin(pool, endpoint.path);
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	const auto revision = revision_of(shard);
	CHECK_TRUE(entry->is_modified());
	{
		HoldTurn hold(entry.entry(), WRITE);
		Running running([&] { engine::sync_wait(autocommit(pool, endpoint)); });
		std::this_thread::sleep_for(150ms);
		CHECK_FALSE(running.done());
		hold.release();
		running.join();
		CHECK_FALSE(running.threw());
	}
	CHECK_FALSE(entry->is_modified());
	CHECK_EQ(revision_of(shard), revision + 1);
}

// A turn that does not come in time answers `busy` (a 503), and the queue it left is whole.
void test_a_turn_wait_times_out_with_busy() {
	Watchdog watchdog("a turn wait times out");
	DatabasePool pool(control_loop(), 8);
	pool.set_turn_timeout(0.3);
	auto entry = pin(pool, fresh("busy"));
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.ready());
	{
		HoldTurn hold(entry.entry(), WRITE);
		const auto start = std::chrono::steady_clock::now();
		Running running([&] { engine::sync_wait(shard.add_document(make("Ka", "a"))); });
		running.join();
		const auto waited = std::chrono::steady_clock::now() - start;
		CHECK_TRUE(running.threw());
		CHECK_TRUE(running.kind() == engine::errc::busy);
		CHECK_GE(waited, 250ms);
		CHECK_LT(waited, 5s);
	}
	// The timed-out waiter left nothing behind: the next one is served.
	CHECK_EQ(engine::sync_wait(shard.add_document(make("Kb", "b"))).did, 1u);
}

// A8 W4: a request's turn wait ends by its deadline when that comes before the pool's turn timeout: busy (a 503) at
// the deadline, not at the timeout, and the queue it left is whole.
void test_a_turn_wait_ends_by_the_request_deadline() {
	Watchdog watchdog("a turn wait ends by the request's deadline");
	DatabasePool pool(control_loop(), 8);
	pool.set_turn_timeout(10);
	auto entry = pin(pool, fresh("busy_bound"));
	Shard plain = use(entry, WRITE);
	engine::sync_wait(plain.ready());
	{
		HoldTurn hold(entry.entry(), WRITE);
		const auto start = std::chrono::steady_clock::now();
		Shard shard(pin(pool, entry->path), WRITE, {}, cluster::testing::Bounds::until(start + 300ms));
		Running running([&] { engine::sync_wait(shard.add_document(make("Ka", "a"))); });
		running.join();
		const auto waited = std::chrono::steady_clock::now() - start;
		CHECK_TRUE(running.threw());
		CHECK_TRUE(running.kind() == engine::errc::busy);
		CHECK_GE(waited, 250ms);
		CHECK_LT(waited, 5s);   // the turn timeout is 10 s
	}
	CHECK_EQ(engine::sync_wait(plain.add_document(make("Kb", "b"))).did, 1u);
}

// A8 W1: a catch-up with the group (a linearizable read's, the turn's after an ack=none write) runs the group's
// quorum probe under the request's token: a request already gone answers cancelled, not a read.
void test_a_group_catch_up_ends_at_the_request_token() {
	Watchdog watchdog("a group catch-up ends at the request's token");
	const auto journal = fresh("journal_caught_up");
	const auto path = fresh("caught_up");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		REQUIRE(shard.group() != nullptr);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(entry->caught_up(cluster::unrequested, {}));   // a request still there is answered
		task::cancel_source gone;
		gone.request();
		bool cancelled = false;
		try {
			engine::sync_wait(entry->caught_up(cluster::unrequested, gone.token()));
		} catch (const task::cancelled&) {
			cancelled = true;
		}
		CHECK_TRUE(cancelled);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A task that takes a second index's turn while it holds the first would deadlock; debug builds abort.
task::task<void> two_turns(ShardEndpoint& first, ShardEndpoint& second) {
	auto one = co_await first.take_turn(WRITE, cluster::unrequested, {});
	auto two = co_await second.take_turn(WRITE, cluster::unrequested, {});
}

void test_a_task_holds_one_turn_at_most() {
#ifndef NDEBUG
	Watchdog watchdog("one turn per task");
	DatabasePool pool(control_loop(), 8);
	auto first = pin(pool, fresh("one_a"));
	auto second = pin(pool, fresh("one_b"));
	Shard a = use(first, WRITE);
	Shard b = use(second, WRITE);
	engine::sync_wait(a.ready());
	engine::sync_wait(b.ready());
	std::fflush(nullptr);
	pid_t pid = ::fork();
	if (pid == 0) {
		engine::sync_wait(two_turns(first.entry(), second.entry()));
		::_exit(0);  // not reached when the assertion is on
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	CHECK_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
#endif
}

// Commits coalesce by position (C7). A commit in flight is joined by a commit whose writes it covers, which
// then waits for no commit of its own; a write that arrives while it runs waits for the turn and for the next
// commit.
void test_a_commit_joins_the_one_in_flight() {
	Watchdog watchdog("a commit joins the one in flight");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("coalesce"));
	auto& gate = gate_chores(entry.entry());
	Shard s1 = use(entry, WRITE), s2 = use(entry, WRITE), s3 = use(entry, WRITE);
	engine::sync_wait(s1.add_document(make("Ka", "a")));
	const auto revision = revision_of(s1);
	gate.arm();
	std::atomic<int> changed{0};
	Running first([&] { changed += engine::sync_wait(s1.commit()) ? 1 : 0; });
	CHECK_TRUE(eventually(gate.entered_flag()));
	Running joined([&] { changed += engine::sync_wait(s2.commit()) ? 1 : 0; });  // its write is covered: no turn of its own
	Running later([&] { engine::sync_wait(s3.add_document(make("Kb", "b"))); });  // needs the turn: waits
	std::this_thread::sleep_for(150ms);
	CHECK_FALSE(first.done());
	CHECK_FALSE(joined.done());
	CHECK_FALSE(later.done());
	gate.release();
	first.join();
	joined.join();
	later.join();
	CHECK_EQ(changed.load(), 2);                  // both saw the one commit
	CHECK_EQ(revision_of(s1), revision + 1);  // and there was one
	// The write that waited is not covered: its own commit is the next one.
	CHECK_TRUE(engine::sync_wait(s3.commit()));
	CHECK_EQ(revision_of(s1), revision + 2);
}

// A8 (R1, D208's class): a request's commit that joins another holder's commit in flight waits for it by its own bound,
// as a turn would: busy (a 503) at its deadline, the commit in flight going on to its end.
void test_a_joined_commit_ends_by_the_request_deadline() {
	Watchdog watchdog("a joined commit ends by the request's deadline");
	DatabasePool pool(control_loop(), 8);
	pool.set_turn_timeout(10);
	auto entry = pin(pool, fresh("joined_bound"));
	auto& gate = gate_chores(entry.entry());
	Shard s1 = use(entry, WRITE);
	engine::sync_wait(s1.add_document(make("Ka", "a")));
	const auto revision = revision_of(s1);
	gate.arm();
	Running first([&] { engine::sync_wait(s1.commit()); });
	CHECK_TRUE(eventually(gate.entered_flag()));
	const auto start = std::chrono::steady_clock::now();
	Shard s2(pin(pool, entry->path), WRITE, {}, cluster::testing::Bounds::until(start + 300ms));
	Running joined([&] { engine::sync_wait(s2.commit()); });   // its write is covered: it joins
	while (!joined.done() && std::chrono::steady_clock::now() < start + 3s) {
		std::this_thread::sleep_for(2ms);
	}
	const auto waited = std::chrono::steady_clock::now() - start;
	gate.release();
	first.join();
	joined.join();
	CHECK_TRUE(joined.threw());
	CHECK_TRUE(joined.kind() == engine::errc::busy);
	CHECK_GE(waited, 250ms);
	CHECK_LT(waited, 2s);              // by its deadline, not at the commit's end
	CHECK_FALSE(first.threw());        // the commit in flight went on
	CHECK_EQ(revision_of(s1), revision + 1);
}

// The rule behind the join is a position: a commit joins the one in flight only if that commit covers its writes. A write
// that lands after the commit began is not covered, so it does not share the commit's outcome, failure included.
void test_a_commit_not_covered_does_not_share_the_outcome() {
	Watchdog watchdog("a commit not covered");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("covered"));
	auto& gate = gate_chores(entry.entry());
	Shard s1 = use(entry, WRITE), s2 = use(entry, WRITE);
	engine::sync_wait(s1.add_document(make("Ka", "a")));
	gate.arm(true);  // the commit in flight will fail
	Running first([&] { engine::sync_wait(s1.commit()); });
	CHECK_TRUE(eventually(gate.entered_flag()));
	A::write_lands(entry.entry());
	Running second([&] { engine::sync_wait(s2.commit()); });  // its position is past the commit's: it waits for its own turn
	std::this_thread::sleep_for(150ms);
	CHECK_FALSE(second.done());
	gate.release();
	first.join();
	second.join();
	CHECK_TRUE(first.threw());
	CHECK_FALSE(second.threw());  // it ran its own commit
}

// A failed commit reaches the commit that ran it and the waiters that joined it, and no one else: the write
// that waited for the turn is served on the replacement engine.
void test_a_failed_commit_reaches_only_the_joined_waiters() {
	Watchdog watchdog("a failed commit");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("failed"));
	auto& gate = gate_chores(entry.entry());
	Shard s1 = use(entry, WRITE), s2 = use(entry, WRITE), s3 = use(entry, WRITE);
	engine::sync_wait(s1.add_document(make("Ka", "a")));
	gate.arm(true);
	Running first([&] { engine::sync_wait(s1.commit()); });
	CHECK_TRUE(eventually(gate.entered_flag()));
	Running joined([&] { engine::sync_wait(s2.commit()); });
	Running later([&] { engine::sync_wait(s3.add_document(make("Kb", "b"))); });
	std::this_thread::sleep_for(150ms);
	gate.release();
	first.join();
	joined.join();
	later.join();
	CHECK_TRUE(first.threw());
	CHECK_TRUE(first.kind() == engine::errc::database);
	CHECK_TRUE(joined.threw());
	CHECK_TRUE(joined.kind() == engine::errc::database);
	CHECK_FALSE(later.threw());
	CHECK_EQ(engine::sync_wait(s3.get_view(2))->data(), "b");
}

// Writers on many threads with a buffer of a few documents: the engine owes a flush all the time, each
// flush runs as a chore while the writer holds the turn, and the same write is applied after it before any
// later write: ids are contiguous, none repeats, and each thread's ids rise.
void test_owed_flushes_do_not_reorder_writers() {
	Watchdog watchdog("owed flushes", 120s);
	DatabasePool pool(control_loop(), 8);
	pool.set_buffered_docs_cap(5);
	auto entry = pin(pool, fresh("owed"));
	constexpr int threads_n = 4;
	constexpr int per_thread = 60;
	std::vector<std::vector<engine::docid>> got(threads_n);
	std::vector<std::thread> threads;
	for (int t = 0; t < threads_n; ++t) {
		threads.emplace_back([&, t] {
			Shard shard = use(entry, WRITE);
			for (int i = 0; i < per_thread; ++i) {
				got[t].push_back(engine::sync_wait(shard.add_document(make("K" + std::to_string(t) + "-" + std::to_string(i), "d"))).did);
			}
		});
	}
	for (auto& thread : threads) {
		thread.join();
	}
	std::set<engine::docid> all;
	for (int t = 0; t < threads_n; ++t) {
		CHECK_TRUE(std::is_sorted(got[t].begin(), got[t].end()));
		all.insert(got[t].begin(), got[t].end());
	}
	CHECK_EQ(all.size(), static_cast<std::size_t>(threads_n * per_thread));
	CHECK_EQ(*all.begin(), 1u);
	CHECK_EQ(*all.rbegin(), static_cast<engine::docid>(threads_n * per_thread));
	Shard reader = use(entry, WRITE);
	CHECK_EQ(engine::sync_wait(reader.engine_for_read())->doc_count(), static_cast<engine::doccount>(threads_n * per_thread));
}

// A blob travels in its write's command and apply writes it in the group's file set (D3, D16); its read is device
// work, so it runs as a query chore.
void test_blob_io_runs_in_chores() {
	Watchdog watchdog("blob I/O");
	const auto journal = fresh("journal_blobs");
	const auto path = fresh("blobs");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		auto& counting = count_chores(entry.entry());
		Shard shard = use(entry, WRITE);
		engine::sync_wait(shard.ready());
		Data data;
		data.update(ct_type_t("application/octet-stream"), -1, 0, 0, std::string("blobbytes"));
		data.flush();
		auto doc = make("Kblob", "");
		doc.set_data(data.serialize());
		const auto written = engine::sync_wait(shard.add_document(std::move(doc)));
		auto view = engine::sync_wait(shard.get_view(written.did));
		Data stored(view->data());
		const Locator* locator = nullptr;
		for (const auto& candidate : stored) {
			if (candidate.volume != -1) {
				locator = &candidate;
			}
		}
		REQUIRE(locator != nullptr);
		const auto queries = counting.count(engine::ChoreClass::query);
		const auto blob = engine::sync_wait(shard.storage_get_stored(*locator));
		CHECK_GT(counting.count(engine::ChoreClass::query), queries);  // the read was a chore
		CHECK_TRUE(blob.find("blobbytes") != std::string::npos);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// Without a group an index holds no stored blob: the write is refused before anything is applied.
void test_a_stored_blob_needs_the_group() {
	Watchdog watchdog("a stored blob needs the group");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("blobs_no_group"));
	Shard shard = use(entry, WRITE);
	Data data;
	data.update(ct_type_t("application/octet-stream"), -1, 0, 0, std::string("blobbytes"));
	data.flush();
	auto doc = make("Kblob", "");
	doc.set_data(data.serialize());
	CHECK(error_kind([&] { engine::sync_wait(shard.add_document(std::move(doc))); }) == engine::errc::invalid);
	CHECK_EQ(engine::sync_wait(shard.engine_for_read())->doc_count(), 0u);
}


// A search held for a second delays neither a write, a refresh nor a commit of the index it reads: it holds a view
// of the index, not a lock (D6). The reads that tasks on the control loop make (the work owed, the revision) do
// not wait for it either.
void test_a_held_search_delays_no_refresh_or_commit() {
	Watchdog watchdog("a held search");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("held"));
	Shard shard = use(entry, WRITE);
	for (int i = 1; i <= 3; ++i) {
		engine::sync_wait(shard.add_document(make("K" + std::to_string(i), "d")));
	}
	engine::sync_wait(shard.commit());
	HeldSearch held(shard);
	CHECK_TRUE(held.holding());
	const auto begin = std::chrono::steady_clock::now();

	Running writer([&] {
		engine::sync_wait(shard.add_document(make("Kw", "w")));
		auto* eng = engine::sync_wait(shard.engine_for_read());  // a refresh
		CHECK_EQ(eng->doc_count(), 4u);
		CHECK_TRUE(engine::sync_wait(shard.commit()));
	});
	Running loop([&] {
		(void)shard.engine().revision();
		(void)shard.engine().merges_pending();
	});
	const auto end = std::chrono::steady_clock::now() + 3s;
	while ((!writer.done() || !loop.done()) && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	const bool delayed = !writer.done() || !loop.done();
	CHECK_FALSE(delayed);
	CHECK_FALSE(writer.threw());
	// The search is held for a second in all.
	const auto elapsed = std::chrono::steady_clock::now() - begin;
	if (elapsed < 1s) {
		std::this_thread::sleep_for(1s - elapsed);
	}
	CHECK_TRUE(held.holding());
	held.release();
	writer.join();
	loop.join();
	CHECK_EQ(held.hits(), 3u);  // the search read the view it held: the write came after
	CHECK_EQ(engine::sync_wait(shard.engine_for_read())->doc_count(), 4u);
}

// Every reader record is claimed by a search that is running: the next one is refused with busy (a 503), the
// writes go on, and a record freed serves the next search (C9, T8).
void test_readers_cap() {
	Watchdog watchdog("the readers cap");
	DatabasePool pool(control_loop(), 8);
	pool.set_readers_per_index(16);
	auto entry = pin(pool, fresh("readers"));
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	engine::sync_wait(shard.commit());
	std::vector<std::unique_ptr<HeldSearch>> held;
	for (int i = 0; i < 16; ++i) {
		held.push_back(std::make_unique<HeldSearch>(shard));
		CHECK_TRUE(held.back()->holding());
	}
	HeldSearch refused(shard);
	CHECK_FALSE(refused.holding());
	CHECK_TRUE(refused.threw());
	CHECK_TRUE(refused.kind() == engine::errc::busy);
	// A write and a commit need no record.
	engine::sync_wait(shard.add_document(make("Kb", "b")));
	CHECK_TRUE(engine::sync_wait(shard.commit()));
	held.pop_back();  // frees a record
	HeldSearch served(shard);
	CHECK_TRUE(served.holding());
	served.release();
	CHECK_EQ(served.hits(), 2u);
}

// The records belong to the index: one index with all of its records held refuses its next reader, and a
// neighbour is not affected (C9).
void test_readers_cap_is_per_index() {
	Watchdog watchdog("the readers cap per index");
	DatabasePool pool(control_loop(), 8);
	pool.set_readers_per_index(4);
	auto first = pin(pool, fresh("readers_first"));
	auto second = pin(pool, fresh("readers_second"));
	Shard a = use(first, WRITE);
	Shard b = use(second, WRITE);
	for (auto* shard : {&a, &b}) {
		engine::sync_wait(shard->add_document(make("Ka", "a")));
		engine::sync_wait(shard->commit());
	}
	std::vector<std::unique_ptr<HeldSearch>> held;
	for (int i = 0; i < 4; ++i) {
		held.push_back(std::make_unique<HeldSearch>(a));
		CHECK_TRUE(held.back()->holding());
	}
	HeldSearch refused(a);
	CHECK_TRUE(refused.threw());
	CHECK_TRUE(refused.kind() == engine::errc::busy);
	HeldSearch neighbour(b);
	CHECK_TRUE(neighbour.holding());
	neighbour.release();
	CHECK_EQ(neighbour.hits(), 1u);
}

// A search over more indexes than one index has records is served: it takes one record in each (X2b-B1).
void test_a_search_over_more_indexes_than_records_is_served() {
	Watchdog watchdog("a wide search");
	constexpr std::size_t indexes = 40;
	DatabasePool pool(control_loop(), indexes + 8);
	pool.set_readers_per_index(2);
	std::vector<std::unique_ptr<Shard>> shards;
	for (std::size_t i = 0; i < indexes; ++i) {
		shards.push_back(std::make_unique<Shard>(pin(pool, fresh(("wide" + std::to_string(i)).c_str())), WRITE, task::cancel_token{}, cluster::unrequested));
		engine::sync_wait(shards.back()->add_document(make("Ka", "a")));
		engine::sync_wait(shards.back()->commit());
	}
	std::vector<engine::Shard*> engines;
	for (auto& shard : shards) {
		engines.push_back(engine::sync_wait(shard->engine_for_read()));
	}
	auto prepared = engine::prepare(engine::Query::term("f", "body"));
	engine::SearchRequest request;
	request.query = prepared.get();
	request.maxitems = 100;
	CHECK_EQ(engine::sync_wait(engine::search(engines, request)).hits.size(), indexes);
}

// A search names at most max_search_indexes shards (the runaway cap): the limit is served, one more is the client's
// error (a 400). A search under the cap reads any number of indexes, in batches (test_wide_search).
void test_search_fanout_limit() {
	CHECK_TRUE(error_kind([] { check_search_fanout(100000, 100000); }) == engine::errc::internal);  // no error
	CHECK_TRUE(error_kind([] { check_search_fanout(1, 100000); }) == engine::errc::internal);
	CHECK_TRUE(error_kind([] { check_search_fanout(100001, 100000); }) == engine::errc::invalid);
	CHECK_TRUE(error_kind([] { check_search_fanout(1010, 1000); }) == engine::errc::invalid);
	CHECK_TRUE(error_kind([] { check_search_fanout(1, 0); }) == engine::errc::invalid);  // 0 is not unlimited (the option refuses it)
	try {
		check_search_fanout(1001, 1000);
	} catch (const engine::Error& error) {
		const std::string message = error.description();
		CHECK_TRUE(message.find("1000") != std::string::npos);
		CHECK_TRUE(message.find("--max-search-indexes") != std::string::npos);
	}
}

// A commit whose turn times out after the write was applied does not fail the write: a client that retried it would
// create a second document. The write stands, and a later commit makes it durable (N2).
void test_a_commit_that_times_out_leaves_the_write_standing() {
	Watchdog watchdog("a late commit");
	DatabasePool pool(control_loop(), 8);
	pool.set_turn_timeout(0.3);
	auto entry = pin(pool, fresh("late_commit"));
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	{
		HoldTurn hold(entry.entry(), WRITE);
		engine::sync_wait(shard.finish_write(true));  // the commit's turn does not come: no error
	}
	CHECK_TRUE(entry->is_modified());
	CHECK_TRUE(engine::sync_wait(shard.commit()));
	CHECK_FALSE(entry->is_modified());
	CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
}

// A node that is finishing serves the indexes it has open (an autocommit, a request in flight) and opens no more (N3).
void test_a_finishing_pool_serves_an_open_index() {
	Watchdog watchdog("a finishing pool");
	DatabasePool pool(control_loop(), 8);
	const auto open_path = fresh("finishing_open"), closed_path = fresh("finishing_closed");
	auto open = pin(pool, open_path);
	Shard shard = use(open, WRITE);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	{
		auto closed = pin(pool, closed_path);
		const auto slot = slot_of(closed);
		closed.release();
		CHECK_TRUE(one_catalog(pool).begin_demote(slot));
		one_catalog(pool).wait_chores();
		CHECK_TRUE(one_catalog(pool).begin_close(slot));
		one_catalog(pool).wait_chores();
		CHECK_TRUE(state_of(pool, closed_path) == strata::slot_state::free);
	}
	pool.finish();
	engine::sync_wait(shard.add_document(make("Kb", "b")));
	CHECK_TRUE(engine::sync_wait(shard.commit()));
	CHECK_EQ(engine::sync_wait(shard.get_view(2))->data(), "b");
	Shard again(pin(pool, open_path), WRITE, {}, cluster::unrequested);   // a new use of an open index is served
	CHECK_EQ(engine::sync_wait(again.get_view(1))->data(), "a");
	CHECK_TRUE(error_kind([&] { (void)pin(pool, closed_path); }) == engine::errc::not_available);
	CHECK_EQ(one_catalog(pool).stats().opens, 2u);
}

// The engine's integrity check changes nothing but runs against the engine the node has open, so it takes the turn
// like any other operation on the index.
void test_the_integrity_check_takes_the_turn() {
	Watchdog watchdog("the check takes the turn");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("check"));
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	engine::sync_wait(shard.commit());
	{
		HoldTurn hold(entry.entry(), WRITE);
		Running running([&] { (void)engine::sync_wait(shard.check()); });
		std::this_thread::sleep_for(150ms);
		CHECK_FALSE(running.done());
		hold.release();
		running.join();
		CHECK_TRUE(running.done());
		CHECK_FALSE(running.threw());
	}
	const auto result = engine::sync_wait(shard.check());
	CHECK_EQ(result.errors, 0u);
	CHECK_EQ(result.failure, "");
}


// A chore is awaited by a task that runs on a scheduler, which the chore resumes it on; one that runs on none (task.hh's
// own sync_wait) would continue on a pool worker, so debug builds abort (X2-N8).
void test_a_chore_needs_a_scheduler() {
#ifndef NDEBUG
	Watchdog watchdog("a chore needs a scheduler");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("scheduler"));
	Shard shard = use(entry, WRITE);
	std::fflush(nullptr);
	pid_t pid = ::fork();
	if (pid == 0) {
		task::sync_wait(A::chores(entry.entry()).run(engine::ChoreClass::query, [] { }));
		::_exit(0);  // not reached when the assertion is on
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	CHECK_TRUE(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
#endif
}

// A scheduler that records how it was handed work: a chore finishes on a pool worker, and only post() is thread-safe
// on a loop's scheduler, so the resume must come through it and never through post_demoted (review C10).
class SpyScheduler {
public:
	void post(std::coroutine_handle<> h) {
		std::lock_guard<std::mutex> lk(m_);
		ready_.push_back(h);
		++posts_;
		cv_.notify_one();
	}
	void post_demoted(std::coroutine_handle<> h) {
		std::lock_guard<std::mutex> lk(m_);
		ready_.push_back(h);
		++demoted_;
		cv_.notify_one();
	}
	std::uint64_t now() const noexcept { return 0; }
	int posts() { std::lock_guard<std::mutex> lk(m_); return posts_; }
	int demoted() { std::lock_guard<std::mutex> lk(m_); return demoted_; }

	// Runs the queued handles on this thread until `done`.
	void drive(const std::atomic<bool>& done) {
		task::running_on scope(task::scheduler_ref::of(*this));
		while (!done) {
			std::coroutine_handle<> h;
			{
				std::unique_lock<std::mutex> lk(m_);
				cv_.wait_for(lk, 5ms, [this] { return !ready_.empty(); });
				if (ready_.empty()) {
					continue;
				}
				h = ready_.front();
				ready_.pop_front();
			}
			h.resume();
		}
	}

private:
	std::mutex m_;
	std::condition_variable cv_;
	std::deque<std::coroutine_handle<>> ready_;
	int posts_ = 0;
	int demoted_ = 0;
};

// A chore resumes the task that awaits it through the scheduler's post(), from the worker that ran it, even when
// the task had used up its slice.
void test_a_chore_resumes_its_awaiter_with_post() {
	Watchdog watchdog("a chore resumes with post");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("chorepost"));
	auto chores = A::take_chores(entry.entry());
	SpyScheduler spy;
	std::atomic<bool> done{false};
	std::atomic<int> ran{0};
	std::thread::id worker;
	auto body = [&]() -> task::task<void> {
		for (int i = 0; i < 5; ++i) {
			co_await chores->run(engine::ChoreClass::query, [&] { worker = std::this_thread::get_id(); ++ran; });
		}
		done = true;
	};
	auto t = body();
	auto handle = t.release();
	spy.post(handle);
	spy.drive(done);
	CHECK_EQ(ran.load(), 5);
	CHECK_NE(worker, std::this_thread::get_id());   // the chore ran on a worker
	CHECK_EQ(spy.demoted(), 0);                     // and resumed its awaiter with post, five times
	CHECK_GE(spy.posts(), 6);                       // the first post starts the task
	handle.destroy();
}

#ifndef NDEBUG
// The registry, the lease and the chores end with nothing outstanding (D14): a debug build aborts and says what is left.
// Each scenario runs in a child, once with the outstanding work (it aborts with the message) and once without (it ends clean).
struct ChildEnd {
	bool aborted = false;
	bool clean = false;
	std::string log;
};

template <typename F>
ChildEnd in_child(const char* name, F&& body) {
	const std::string log_path = std::string("at_end_") + name + ".log";
	std::fflush(nullptr);
	pid_t pid = ::fork();
	if (pid == 0) {
		std::freopen(log_path.c_str(), "w", stderr);
		std::setvbuf(stderr, nullptr, _IONBF, 0);   // freopen to a file leaves stderr buffered, and abort() does not flush it
		::alarm(30);   // a child that waits for what it should have refused to destroy ends here
		body();
		std::fflush(nullptr);
		::_exit(0);
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	ChildEnd end;
	end.aborted = WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
	end.clean = WIFEXITED(status) && WEXITSTATUS(status) == 0;
	if (FILE* f = std::fopen(log_path.c_str(), "r")) {
		char buf[512];
		std::size_t n;
		while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
			end.log.append(buf, n);
		}
		std::fclose(f);
	}
	return end;
}

task::task<void> take_and_drop(ShardEndpoint& entry) {
	auto turn = co_await entry.take_turn(WRITE, cluster::unrequested, {});
}

// The lease: the index's turn is held, and a task waits for it, under a pin that outlives the pool.
void at_end_turn(bool outstanding) {
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	A::patience(*pool, 1s);
	auto entry = pin(*pool, fresh("at_end_turn"));
	ShardEndpoint* raw = &entry.entry();
	auto hold = std::make_unique<HoldTurn>(*raw, WRITE);
	auto waiter = std::make_unique<Running>([raw] { engine::sync_wait(take_and_drop(*raw)); });
	std::this_thread::sleep_for(100ms);
	if (!outstanding) {
		hold->release();
		waiter->join();
		entry.release();
	}
	pool.reset();
}

// The registry: a view a reader holds when the index ends.
void at_end_views(bool outstanding) {
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	A::patience(*pool, 1s);
	std::unique_ptr<HeldSearch> held;
	{
		auto entry = pin(*pool, fresh("at_end_views"));
		Shard shard = use(entry, WRITE);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(shard.commit());
		held = std::make_unique<HeldSearch>(shard);
		if (!held->holding()) {
			std::_Exit(3);
		}
	}
	if (!outstanding) {
		held->release();
	}
	pool.reset();
}

// The chores: a chore of the index is still running.
void at_end_chores(bool outstanding) {
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	A::patience(*pool, 1s);
	std::atomic<bool> go{false};
	std::atomic<bool> started{false};
	ShardEndpoint* raw = nullptr;
	std::thread runner;   // awaits the chore; with work outstanding the process aborts before it ends
	{
		auto entry = pin(*pool, fresh("at_end_chores"));
		raw = &entry.entry();
		runner = std::thread([&go, &started, raw] {
			engine::sync_wait(A::chores(*raw).run(engine::ChoreClass::flush, [&go, &started] {
				started = true;
				while (!go) {
					std::this_thread::sleep_for(1ms);
				}
			}));
		});
		if (!eventually(started)) {
			std::_Exit(3);
		}
	}
	if (!outstanding) {
		go = true;
		runner.join();
	}
	pool.reset();
}

// The registry: a task posted to the control loop has not ended.
void at_end_detached(bool outstanding) {
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	A::count_detached(*pool, 1);
	if (!outstanding) {
		A::count_detached(*pool, -1);
	}
	pool.reset();
}

// The registry: a reference to an entry outlives the pool.
void at_end_references(bool outstanding) {
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	A::patience(*pool, 1s);
	std::optional<IndexPin> entry;
	entry.emplace(pin(*pool, fresh("at_end_refs")));
	if (!outstanding) {
		entry.reset();
	}
	pool.reset();
}

template <typename F>
void check_at_end(const char* name, F&& scenario, const char* message) {
	Watchdog watchdog(name);
	const auto with = in_child(name, [&] { scenario(true); });
	CHECK_TRUE(with.aborted);
	CHECK_TRUE(with.log.find(message) != std::string::npos);
	if (!with.aborted || with.log.find(message) == std::string::npos) {
		std::fprintf(stderr, "  %s with work outstanding: %s\n", name, with.log.c_str());
	}
	const auto without = in_child(name, [&] { scenario(false); });
	CHECK_TRUE(without.clean);
	if (!without.clean) {
		std::fprintf(stderr, "  %s without: %s\n", name, without.log.c_str());
	}
}
#endif

void test_a_registry_that_ends_with_work_outstanding_aborts() {
#ifndef NDEBUG
	check_at_end("turn", at_end_turn, "pinned");
	check_at_end("views", at_end_views, "owner_break");   // the catalog's close finds a view held past its pin
	check_at_end("chores", at_end_chores, "a chore is queued or running");
	check_at_end("detached", at_end_detached, "detached tasks have not ended");
	check_at_end("references", at_end_references, "pinned");
#endif
}

#ifndef NDEBUG
// A host that resumes each task on a thread of its own and lingers in post(): the worker that posts a chore's
// resume is still inside the chore when the task, and its owner, have gone on.
class LingeringHost final : public engine::Host {
public:
	void post(std::coroutine_handle<> h) override {
		std::thread([this, h] {
			task::running_on scope(task::scheduler_ref::of(*this));
			h.resume();
		}).detach();
		std::this_thread::sleep_for(150ms);
	}

	void post_call(void (*fn)(void*), void* arg) override {
		std::thread([fn, arg] { fn(arg); }).detach();
		std::this_thread::sleep_for(150ms);
	}

protected:
	std::unique_ptr<Timer> arm(std::chrono::steady_clock::time_point, std::unique_ptr<TimerNode>) override { std::abort(); }
};

// A host that resumes each task on the thread that posts it: a task scheduler's thread that is not a waiting one.
class InlineHost final : public engine::Host {
public:
	void post(std::coroutine_handle<> h) override {
		task::running_on scope(task::scheduler_ref::of(*this));
		h.resume();
	}

	void post_call(void (*fn)(void*), void* arg) override { fn(arg); }

protected:
	std::unique_ptr<Timer> arm(std::chrono::steady_clock::time_point, std::unique_ptr<TimerNode>) override { std::abort(); }
};

task::task<void> nothing() { co_return; }

task::task<void> detach_from_a_task(DatabasePool& pool) {
	pool.run_detached(nothing());
	co_return;
}

// The shutdown clears the control and drains the loop on its own thread; a debounced commit that fires there starts
// its task with no control left, from a scheduler's thread.
void detached_after_the_control_is_gone() {
	DatabasePool pool(control_loop(), 8);
	InlineHost host;
	host.spawn(detach_from_a_task(pool));
}

task::task<void> run_chore_and_drop(std::unique_ptr<IndexChores>& chores, std::atomic<bool>& done) {
	co_await chores->run(engine::ChoreClass::query, [] { });
	engine::BlockingAllowed blocking("the test drops the chores where the join waits");
	chores.reset();   // the chore has resumed its task: nothing is outstanding
	done = true;
}

void chore_dropped_by_its_resume() {
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	auto chores = std::make_unique<IndexChores>(pool->work_pool());
	LingeringHost host;
	std::atomic<bool> done{false};
	host.spawn(run_chore_and_drop(chores, done));
	if (!eventually(done, 10s)) {
		std::_Exit(3);
	}
	std::this_thread::sleep_for(300ms);   // the lingering post ends before the host goes
	pool.reset();
}
#endif

// A chore is over for its owner when its task resumes: the owner may drop the chores then, while the worker is still leaving.
// Registration records the indexes the replica list holds live and the root lacks (L7), but for one whose delete a
// start resumed (its gate held): recording it beside the delete would outlive the index. An entry in flight registers
// nothing.
void test_registration_skips_an_index_being_deleted() {
	struct Records final : cluster::IndexRecords {
		std::set<std::string> paths;
		std::optional<std::vector<cluster::Founding>> record_index(const std::string& index, const cluster::WaitBound&) override { paths.insert(index); return std::vector<cluster::Founding>(1); }
		cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override { return {}; }
		std::optional<std::vector<std::string>> index_paths(const std::string& prefix, std::size_t limit, std::chrono::steady_clock::time_point) override {
			std::vector<std::string> out;
			for (const auto& p : paths) {
				if (p.starts_with(prefix) && (limit == 0 || out.size() < limit)) {
					out.push_back(p);
				}
			}
			return out;
		}
	};
	const auto journal = fresh("register_journal");
	Records records;
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto& list = *pool.replicas();
		list.put({1, 1, ReplicaList::State::live, "kept"}, true);
		list.put({2, 1, ReplicaList::State::live, "gone"}, true);
		list.put({3, 1, ReplicaList::State::live, "kept/inner/.__0"}, true);
		list.put({4, 1, ReplicaList::State::live, "kept/inner/.__1"}, true);
		list.put({5, 1, ReplicaList::State::pending, "flight", "its marker"}, true);
		list.put({6, 1, ReplicaList::State::live, ".local"}, true);
		pool.set_records(&records);
		{
			auto gate = pool.gates().claim("gone");
			CHECK_TRUE(pool.register_indexes());
			CHECK((records.paths == std::set<std::string>{"kept", "kept/inner"}));
		}
		CHECK_TRUE(pool.register_indexes());
		CHECK((records.paths == std::set<std::string>{"gone", "kept", "kept/inner"}));
		pool.set_records(nullptr);
	}
	fresh("register_journal");
}

// An open founds only the replica the root's record names at its path: a plain path of a placed five-shard index
// founds nothing; a shard path whose index no record holds reads the root and never records a one-shard index in its
// place; a shard past the record's founds nothing; a shard it names founds its group.
void test_an_open_founds_only_what_the_record_names() {
	struct Records final : cluster::IndexRecords {
		int recorded = 0;
		cluster::RecordRead read;
		std::vector<cluster::Founding> five;
		std::optional<std::vector<cluster::Founding>> record_index(const std::string&, const cluster::WaitBound&) override { ++recorded; return five; }
		cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override { return read; }
		std::optional<std::vector<std::string>> index_paths(const std::string&, std::size_t, std::chrono::steady_clock::time_point) override { return std::vector<std::string>{}; }
	};
	Watchdog watchdog("an open founds what the record names");
	const auto journal = fresh("journal_shape");
	const auto path = fresh("shape");
	Records records;
	for (std::uint64_t k = 0; k < 5; ++k) {
		cluster::Founding f;
		f.group = 700 + k;
		f.incarnation = 1;
		f.member = 1;
		f.cluster = LOCAL_CLUSTER;
		f.voters = {1};
		records.five.push_back(f);
	}
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		pool.set_records(&records);
		CHECK(error_kind([&] { pin(pool, path); }) == engine::errc::not_available);   // its replicas are .__1 to .__5
		CHECK_EQ(records.recorded, 1);
		CHECK(error_kind([&] { pin(pool, path + "/.__2"); }) == engine::errc::not_available);   // no record
		CHECK_EQ(records.recorded, 1);   // and none made
		records.read = {cluster::RecordRead::Outcome::present, 1, records.five};
		CHECK(error_kind([&] { pin(pool, path + "/.__6"); }) == engine::errc::not_available);
		CHECK_FALSE(std::filesystem::exists(path + "/.__6"));
		std::this_thread::sleep_for(50ms);   // a refused open's creates back off for 10 ms
		{
			auto entry = pin(pool, path + "/.__2");
			auto* group = A::group(entry.entry());
			REQUIRE(group != nullptr);
			CHECK_EQ(group->marker.group, 701u);
		}
		pool.set_records(nullptr);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(journal + ".deleted");
	std::filesystem::remove_all(journal + ".replicas");
	std::filesystem::remove_all(path);
}

// D208: a create's open is shared work, unrequested; each pin's wait ends by its own request's deadline. The root's
// record is held (no leader answers): a create pin with a 1 s deadline answers not_available by it while the open
// waits on, and once the root answers, the same open serves the next pin.
void test_a_create_pin_ends_by_its_deadline_while_the_open_is_held() {
	struct Records final : cluster::IndexRecords {
		std::mutex mutex;
		std::condition_variable answered;
		bool leader = false;
		std::atomic<int> asked{0};
		std::optional<std::vector<cluster::Founding>> record_index(const std::string&, const cluster::WaitBound&) override {
			++asked;
			std::unique_lock lock(mutex);
			answered.wait_for(lock, 20s, [&] { return leader; });
			return std::vector<cluster::Founding>(1);
		}
		cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override { return {}; }
		std::optional<std::vector<std::string>> index_paths(const std::string&, std::size_t, std::chrono::steady_clock::time_point) override { return std::vector<std::string>{}; }
		void elect() {
			{
				std::lock_guard lock(mutex);
				leader = true;
			}
			answered.notify_all();
		}
	};
	Watchdog watchdog("a create pin ends by its deadline");
	const auto journal = fresh("journal_held_open");
	const auto path = fresh("held_open");
	Records records;
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		pool.set_records(&records);
		const auto t0 = std::chrono::steady_clock::now();
		const auto kind = error_kind([&] { engine::sync_wait(pool.pin(Endpoint(path), WRITE, cluster::testing::Bounds::until(t0 + 1s))); });
		const auto took = std::chrono::steady_clock::now() - t0;
		std::printf("create pin: %s after %lld ms with the open held\n", kind == engine::errc::not_available ? "not_available" : "another answer",
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
		CHECK(kind == engine::errc::not_available);
		CHECK_LT(took, 3s);
		CHECK_EQ(records.asked.load(), 1);
		records.elect();
		auto entry = pin(pool, path);   // the open the first pin started serves this one
		CHECK(A::group(entry.entry()) != nullptr);
		CHECK_EQ(records.asked.load(), 1);
		pool.set_records(nullptr);
	}
	records.elect();
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(journal + ".deleted");
	std::filesystem::remove_all(journal + ".replicas");
	std::filesystem::remove_all(path);
}

// D1, T1: a delete's first pin (begin_drop, under the node-local delete and the leave alike) waits by the request's
// bound. The index's open is held (a create's, whose root record waits): begin_drop with a 1 s bound answers
// not_available by it and drops nothing; once the root answers, the index opens whole.
void test_a_delete_first_pin_ends_by_its_deadline_and_drops_nothing() {
	struct Records final : cluster::IndexRecords {
		std::mutex mutex;
		std::condition_variable answered;
		bool leader = false;
		std::atomic<int> asked{0};
		std::optional<std::vector<cluster::Founding>> record_index(const std::string&, const cluster::WaitBound&) override {
			++asked;
			std::unique_lock lock(mutex);
			answered.wait_for(lock, 20s, [&] { return leader; });
			return std::vector<cluster::Founding>(1);
		}
		cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override { return {}; }
		std::optional<std::vector<std::string>> index_paths(const std::string&, std::size_t, std::chrono::steady_clock::time_point) override { return std::vector<std::string>{}; }
		void elect() {
			{
				std::lock_guard lock(mutex);
				leader = true;
			}
			answered.notify_all();
		}
	};
	Watchdog watchdog("a delete's first pin ends by its deadline");
	const auto journal = fresh("journal_held_delete");
	const auto path = fresh("held_delete");
	Records records;
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		pool.set_records(&records);
		// A create pin starts the open and leaves it held at the root's record.
		const auto kind = error_kind([&] { engine::sync_wait(pool.pin(Endpoint(path), WRITE, cluster::testing::Bounds::until(std::chrono::steady_clock::now() + 200ms))); });
		CHECK(kind == engine::errc::not_available);
		CHECK_EQ(records.asked.load(), 1);
		const auto t0 = std::chrono::steady_clock::now();
		const auto deleted = error_kind([&] { engine::sync_wait(pool.begin_drop(Endpoint(path), cluster::testing::Bounds::until(t0 + 1s))); });
		const auto took = std::chrono::steady_clock::now() - t0;
		std::printf("delete's first pin: %s after %lld ms with the open held\n", deleted == engine::errc::not_available ? "not_available" : "another answer",
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
		CHECK(deleted == engine::errc::not_available);
		CHECK_LT(took, 3s);
		CHECK_TRUE(index_delete::intents(pool.dropped_directory()).empty());
		CHECK_EQ(pool.gates().size(), 0u);
		CHECK_FALSE(A::dropping(pool, path));   // no drop decided
		records.elect();
		// Nothing dropped: an open that creates nothing finds the index the held create made, and the root was asked once.
		auto entry = pin(pool, path, DB_OPEN);
		CHECK(A::group(entry.entry()) != nullptr);
		CHECK_EQ(records.asked.load(), 1);
		pool.set_records(nullptr);
	}
	records.elect();
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(journal + ".deleted");
	std::filesystem::remove_all(journal + ".replicas");
	std::filesystem::remove_all(path);
}

void test_a_detached_task_may_block_once_the_control_is_gone() {
#ifndef NDEBUG
	Watchdog watchdog("detached without control");
	const auto end = in_child("detached_no_control", [] { detached_after_the_control_is_gone(); });
	CHECK_TRUE(end.clean);
	if (!end.clean) {
		std::fprintf(stderr, "  a detached task without a control: %s\n", end.log.c_str());
	}
#endif
}

void test_a_chore_is_over_when_its_task_resumes() {
#ifndef NDEBUG
	Watchdog watchdog("chore resume");
	const auto end = in_child("chore_resume", [] { chore_dropped_by_its_resume(); });
	CHECK_TRUE(end.clean);
	if (!end.clean) {
		std::fprintf(stderr, "  a chore dropped by its resume: %s\n", end.log.c_str());
	}
#endif
}


// A missing index is a negative entry (x-pool D3, strata F1): pins that may not create fail not_found at once, every
// one, and a create pin passes the entry and makes the index; the reads after it see it.
void test_a_create_pin_passes_a_missing_index() {
	Watchdog watchdog("a create pin passes a missing index");
	DatabasePool pool(control_loop(), 8);
	const auto path = fresh("missing");
	std::atomic<int> not_found{0};
	std::vector<std::thread> threads;
	for (int t = 0; t < 4; ++t) {
		threads.emplace_back([&] {
			try {
				(void)pin(pool, path, DB_OPEN);
			} catch (const engine::Error& error) {
				if (error.kind == engine::errc::not_found) {
					++not_found;
				}
			}
		});
	}
	for (auto& thread : threads) {
		thread.join();
	}
	CHECK_EQ(not_found.load(), 4);
	CHECK_TRUE(state_of(pool, path) == strata::slot_state::failed);
	CHECK_FALSE(std::filesystem::exists(path));
	{
		Shard create(pin(pool, path, WRITE), WRITE, {}, cluster::unrequested);   // inside the backoff: a create pin passes it
		engine::sync_wait(create.add_document(make("Ka", "a")));
		engine::sync_wait(create.commit());
	}
	Shard read(pin(pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(engine::sync_wait(read.get_view(1))->data(), "a");
	CHECK_EQ(one_catalog(pool).stats().opens, 1u);
}

// A pin keeps its index open (XP3): with a pin held the sweep's demotion and close are refused; once it goes, the
// demotion and the close take, and the next pin opens it again with the writes in it.
void test_a_pin_keeps_its_index_open() {
	Watchdog watchdog("a pin keeps its index open");
	DatabasePool pool(control_loop(), 8);
	const auto path = fresh("pinned");
	auto held = pin(pool, path);
	const auto slot = slot_of(held);
	{
		Shard shard = use(held, WRITE);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(shard.commit());   // an idle close takes a committed index only (the autocommit's job)
	}
	CHECK_FALSE(one_catalog(pool).begin_demote(slot));
	CHECK_FALSE(one_catalog(pool).begin_close(slot));
	CHECK_TRUE(state_of(pool, path) == strata::slot_state::open);
	held.release();
	CHECK_TRUE(one_catalog(pool).begin_demote(slot));
	one_catalog(pool).wait_chores();
	CHECK_TRUE(one_catalog(pool).begin_close(slot));
	one_catalog(pool).wait_chores();
	CHECK_TRUE(state_of(pool, path) == strata::slot_state::free);
	Shard again(pin(pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(engine::sync_wait(again.get_view(1))->data(), "a");
	CHECK_EQ(one_catalog(pool).stats().opens, 2u);
}

// A chore's pin is resident (D3): it never opens. A key the catalog does not have gives an empty pin and makes no
// slot; an open index gives its entry; a closed one gives an empty pin and is not reopened.
void test_a_chore_pin_is_resident() {
	Watchdog watchdog("a chore pin is resident");
	DatabasePool pool(control_loop(), 8);
	const auto path = fresh("chorepin");
	CHECK_FALSE(static_cast<bool>(engine::sync_wait(pool.pin_chore(Endpoint(path)))));
	CHECK_EQ(one_catalog(pool).table_size(), 0u);
	std::uint32_t slot;
	{
		auto held = pin(pool, path);
		slot = slot_of(held);
		Shard shard = use(held, WRITE);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(shard.commit());
		auto chore = engine::sync_wait(pool.pin_chore(Endpoint(path)));
		CHECK_TRUE(static_cast<bool>(chore));
		CHECK_TRUE(&chore.entry() == &held.entry());
	}
	CHECK_TRUE(one_catalog(pool).begin_demote(slot));
	one_catalog(pool).wait_chores();
	CHECK_TRUE(one_catalog(pool).begin_close(slot));
	one_catalog(pool).wait_chores();
	const auto opens = one_catalog(pool).stats().opens;
	CHECK_FALSE(static_cast<bool>(engine::sync_wait(pool.pin_chore(Endpoint(path)))));
	CHECK_EQ(one_catalog(pool).stats().opens, opens);
	CHECK_EQ(pool.count().second, 0u);
}

// FLUSH commits every index the catalog has (D8): each is pinned resident and committed, and stays open.
void test_flush_commits_every_index() {
	Watchdog watchdog("flush commits every index");
	DatabasePool pool(control_loop(), 8);
	const auto a_path = fresh("flush_a"), b_path = fresh("flush_b");
	engine::rev a_before, b_before;
	{
		Shard a(pin(pool, a_path), WRITE, {}, cluster::unrequested), b(pin(pool, b_path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(a.add_document(make("Ka", "a")));
		engine::sync_wait(b.add_document(make("Kb", "b")));
		a_before = a.engine().revision();
		b_before = b.engine().revision();
		CHECK_TRUE(a.endpoint().is_modified());
	}
	engine::sync_wait(pool.flush());
	Shard a(pin(pool, a_path), WRITE, {}, cluster::unrequested), b(pin(pool, b_path), WRITE, {}, cluster::unrequested);
	CHECK_EQ(a.engine().revision(), a_before + 1);
	CHECK_EQ(b.engine().revision(), b_before + 1);
	CHECK_FALSE(a.endpoint().is_modified());
	CHECK_EQ(pool.count().second, 2u);
	CHECK_EQ(one_catalog(pool).stats().opens, 2u);
}

// The shutdown commits what is applied with the entry's commit chore (D7, D10), and a pool made later opens the
// index with the writes in it.
void test_the_shutdown_commits_through_the_entry() {
	Watchdog watchdog("the shutdown commits");
	const auto path = fresh("shutdown_commit");
	engine::rev before;
	{
		DatabasePool pool(control_loop(), 8);
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		before = shard.engine().revision();
	}
	DatabasePool pool(control_loop(), 8);
	Shard shard(pin(pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(shard.engine().revision(), before + 1);
	CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
}

// The catalog's commit chore with nothing applied makes no revision (C25), and a resident pin's commit on an `owed`
// index applies nothing, so the index still closes when idle (the item 5b review's map_asked_ note).
void test_a_resident_commit_on_an_owed_index_lets_it_close() {
	Watchdog watchdog("a resident commit on an owed index");
	DatabasePool pool(control_loop(), 8);
	const auto path = fresh("owed");
	std::uint32_t slot;
	engine::rev revision;
	{
		auto held = pin(pool, path);
		slot = slot_of(held);
		Shard shard = use(held, WRITE);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(shard.commit());
		revision = shard.engine().revision();
		A::commit_blocking(held.entry());   // nothing applied since: no revision of its own
		CHECK_EQ(shard.engine().revision(), revision);
	}
	CHECK_TRUE(one_catalog(pool).begin_demote(slot));
	one_catalog(pool).wait_chores();
	CHECK_TRUE(state_of(pool, path) == strata::slot_state::owed);
	engine::sync_wait(autocommit(pool, Endpoint(path)));   // a resident pin on `owed`, granted without a wake
	CHECK_TRUE(state_of(pool, path) == strata::slot_state::owed);
	CHECK_TRUE(one_catalog(pool).begin_close(slot));
	one_catalog(pool).wait_chores();
	CHECK_TRUE(state_of(pool, path) == strata::slot_state::free);
	Shard shard(pin(pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(shard.engine().revision(), revision);
}

// The shutdown waits for every pin (C24): join() does not end while a pin is held, and ends once it goes. A root
// that holds a pin is therefore destroyed before join() is awaited, and the pool after it ended.
void test_join_waits_for_every_pin() {
	Watchdog watchdog("join waits for every pin");
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	const auto path = fresh("join_pin");
	auto held = pin(*pool, path);
	{
		Shard shard = use(held, WRITE);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
	}
	pool->finish();
	CHECK_FALSE(pool->join(100ms));
	const auto busy = pool->busy();
	REQUIRE_EQ(busy.size(), 1u);
	CHECK_TRUE(busy[0].find("pinned") != std::string::npos);
	CHECK_TRUE(error_kind([&] { (void)pin(*pool, fresh("join_late")); }) == engine::errc::not_available);
	held.release();
	CHECK_TRUE(pool->join(5s));
	pool.reset();
	DatabasePool after(control_loop(), 8);
	Shard shard(pin(after, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
}

// A use whose index failed hands its pin back (D2, F4): the catalog replaces the index once no other holder is left,
// and the use pins again by key and reads what was committed.
void test_a_failed_use_hands_its_pin_back() {
	Watchdog watchdog("a failed use hands its pin back");
	DatabasePool pool(control_loop(), 8);
	const auto path = fresh("reopen");
	Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	engine::sync_wait(shard.commit());
	const auto* before = &shard.endpoint();
	try {
		throw engine::Error(engine::errc::database, "an injected failure of the index");
	} catch (const engine::Error& error) {
		try {
			shard.retry_read(error, 1);
		} catch (const engine::Error&) { }
	}
	CHECK_TRUE(engine::sync_wait(shard.reopen()));
	CHECK_EQ(one_catalog(pool).stats().replaces, 1u);
	CHECK_EQ(one_catalog(pool).stats().opens, 2u);
	CHECK_TRUE(&shard.endpoint() == before);   // reopened in place: the same slot, a new entry in it
	CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
	CHECK_FALSE(engine::sync_wait(shard.reopen()));   // nothing marked it again: no replacement
	CHECK_EQ(one_catalog(pool).stats().replaces, 1u);
}

// A pin handed back by a reopen is taken again within the request, and the re-pin is not a use for the closing
// policy (CT-R31): the slot's frequency counts the request once.
void test_a_repin_after_a_reopen_is_not_a_use() {
	Watchdog watchdog("a re-pin is not a use");
	DatabasePool pool(control_loop(), 8);
	const auto path = fresh("repin_use");
	Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	engine::sync_wait(shard.commit());
	const auto freq = [&] { return IndexCatalog::freq_of(one_catalog(pool).word_of(0)); };
	const unsigned used = freq();
	try {
		throw engine::Error(engine::errc::database, "an injected failure of the index");
	} catch (const engine::Error& error) {
		try {
			shard.retry_read(error, 1);
		} catch (const engine::Error&) { }
	}
	CHECK_TRUE(engine::sync_wait(shard.reopen()));
	CHECK_EQ(freq(), used);   // the re-pin adds no use
	Shard next(pin(pool, path), WRITE, {}, cluster::unrequested);
	CHECK_EQ(freq(), used + 1);   // a request's own pin does
}

// Indexes whose files are on `fs` (faultlab's faultfs), their groups' journal on the disk at `journal`: a test can
// then fail the index's syncs, and see what the journal replays.
struct FaultyIndexes {
	kronuz::faultlab::filesystem& fs;
	cluster::Groups journal_host;
	DatabasePool pool{control_loop(), 8};

	FaultyIndexes(kronuz::faultlab::filesystem& fs_, const std::string& journal) : fs(fs_), journal_host(journal, 1, engine::strata::posix_io_options()) {
		pool.set_groups(journal_host);
		pool.set_index_io([this](const std::string& path) -> std::unique_ptr<kronuz::journal::IO> {
			std::filesystem::create_directories(path);
			return std::make_unique<kronuz::faultlab::io>(fs);
		});
	}
	~FaultyIndexes() {
		pool.finish();
		(void)pool.join();
	}
};

constexpr int LOGGED = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;

// A cold key's request pin opens the index and replays its journal before the pin is handed (XP2, D6): a shutdown
// whose checkpoint failed leaves a write in the journal only, and the next process's first pin reads it.
void test_a_cold_pin_reads_what_the_log_replays() {
	Watchdog watchdog("a cold pin replays the log", 60s);
	kronuz::faultlab::filesystem fs;
	const auto path = fresh("cold_replay");
	const auto journal = fresh("cold_replay_journal");
	{
		FaultyIndexes indexes(fs, journal);
		Shard shard(pin(indexes.pool, path, LOGGED), LOGGED, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		engine::sync_wait(shard.add_document(make("Kb", "b")));   // logged, not committed
		fs.add_fault({kronuz::faultlab::op::sync});                 // the shutdown's checkpoint fails
	}
	fs.clear_faults();
	FaultyIndexes indexes(fs, journal);
	Shard shard(pin(indexes.pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
	CHECK_EQ(engine::sync_wait(shard.get_view(2))->data(), "b");
	CHECK_EQ(one_catalog(indexes.pool).stats().opens, 1u);
}

// A fenced index is replaced by the catalog (XP2, D2, C23): the use whose commit met the fence hands its pin back,
// the catalog closes the index once no other holder is left, and the next pin opens it again and reads the write
// the failed checkpoint left in the journal.
void test_a_fenced_index_is_replaced_and_replays_its_log() {
	Watchdog watchdog("a fenced index is replaced", 60s);
	kronuz::faultlab::filesystem fs;
	const auto path = fresh("fenced");
	FaultyIndexes indexes(fs, fresh("fenced_journal"));
	{
		Shard shard(pin(indexes.pool, path, LOGGED), LOGGED, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		engine::sync_wait(shard.add_document(make("Kb", "b")));
		fs.add_fault({kronuz::faultlab::op::sync});
		CHECK_TRUE(error_kind([&] { engine::sync_wait(shard.commit()); }) == engine::errc::database);
		fs.clear_faults();
		shard.release();   // the use ends: it hands its pin back
	}
	Shard shard(pin(indexes.pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(engine::sync_wait(shard.get_view(2))->data(), "b");
	CHECK_EQ(one_catalog(indexes.pool).stats().replaces, 1u);
	CHECK_EQ(one_catalog(indexes.pool).stats().opens, 2u);
}

// A document with an `_id` and an `n` in its stored data, as a request's prepare leaves it: `id` 0 for a new numeric
// id the shard issues.
engine::Document numbered(std::uint64_t id, const std::string& n) {
	engine::Document doc;
	doc.add_term(doc.field("f"), n, 1);
	Data data;
	data.set_obj(MsgPack({{"_id", id}, {"n", n}}));
	data.flush();
	doc.set_data(data.serialize());
	return doc;
}

// Writes a new numeric id's document: the id the shard issued.
std::uint64_t issue(Shard& shard, const std::string& n) {
	try {
		const auto info = engine::sync_wait(shard.replace_document_term(std::string(NEW_NUMERIC_KEY), numbered(0, n)));
		std::fprintf(stderr, "  issued %llu for %s\n", static_cast<unsigned long long>(numeric_id(info.term)), n.c_str());
		return numeric_id(info.term);
	} catch (const engine::Error& error) {
		std::fprintf(stderr, "  issuing %s threw %s\n", n.c_str(), error.reason().c_str());
		throw;
	}
}

// The id counter (docs/design/one-id.md): a new numeric id is issued above every numeric id the shard holds or
// issued. An explicit id advances it, a commit persists it, and the journal replayed by the next open raises it past
// the writes the last commit missed; each document keeps the id it was written with.
void test_the_id_counter_persists_replays_and_advances() {
	Watchdog watchdog("the id counter persists, replays and advances", 60s);
	kronuz::faultlab::filesystem fs;
	const auto path = fresh("id_counter");
	const auto journal = fresh("id_counter_journal");
	std::map<std::uint64_t, std::string> written;   // id -> n
	{
		FaultyIndexes indexes(fs, journal);
		Shard shard(pin(indexes.pool, path, LOGGED), LOGGED, {}, cluster::unrequested);
		written[issue(shard, "a")] = "a";
		written[issue(shard, "b")] = "b";
		engine::sync_wait(shard.replace_document_term(numeric_key(10), numbered(10, "ten")));
		written[10] = "ten";
		written[issue(shard, "c")] = "c";
		CHECK_TRUE(engine::sync_wait(shard.commit()));
	}
	{
		FaultyIndexes indexes(fs, journal);   // a clean reopen: the counter comes from the commit
		Shard shard(pin(indexes.pool, path, LOGGED), LOGGED, {}, cluster::unrequested);
		written[issue(shard, "d")] = "d";
		written[issue(shard, "e")] = "e";   // logged, not committed
		fs.add_fault({kronuz::faultlab::op::sync});   // the shutdown's checkpoint fails
	}
	fs.clear_faults();
	{
		FaultyIndexes indexes(fs, journal);   // the journal replays d and e, past the committed counter
		Shard shard(pin(indexes.pool, path, LOGGED), LOGGED, {}, cluster::unrequested);
		written[issue(shard, "f")] = "f";
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		const std::map<std::uint64_t, std::string> expected{{1, "a"}, {2, "b"}, {10, "ten"}, {11, "c"}, {12, "d"}, {13, "e"}, {14, "f"}};
		CHECK_TRUE(written == expected);
		for (const auto& [id, n] : expected) {
			const auto did = engine::sync_wait(shard.written_key(numeric_key(id)));
			CHECK_TRUE(did != 0);
			if (did != 0) {
				const auto view = engine::sync_wait(shard.get_view(did));
				auto obj = Data(view->data()).get_obj();
				CHECK_EQ(obj["n"].str(), n);
				CHECK_EQ(obj["_id"].u64(), id);   // the issued id is the stored one
				CHECK_EQ(view->version(), 1u);   // written once: no write landed on another's id
			}
		}
		CHECK_EQ(static_cast<std::size_t>(engine::sync_wait(shard.engine_for_read())->doc_count()), expected.size());
	}
}

// The turn's end checks the index in (D5, F6): a background merge that finished is published when the next turn is
// let go, with no write and no commit after it.
void test_the_turns_end_publishes_a_finished_merge() {
	Watchdog watchdog("the turn's end publishes a merge", 60s);
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("checkin"));
	Shard shard = use(entry, WRITE);
	auto& index = A::index(entry.entry());
	for (int i = 0; i < 200 && index.merges_pending() == 0; ++i) {   // one-document segments, which the policy merges
		engine::sync_wait(shard.add_document(make("K" + std::to_string(i), "d")));
		engine::sync_wait(shard.engine_for_read());
	}
	REQUIRE(index.merges_pending() > 0);
	const auto end = std::chrono::steady_clock::now() + 10s;
	while (index.merges_pending() != 0 && std::chrono::steady_clock::now() < end) {
		{ auto turn = engine::sync_wait(entry->take_turn(WRITE, cluster::unrequested, {})); }
		std::this_thread::sleep_for(5ms);
	}
	CHECK_EQ(index.merges_pending(), 0u);
}

// The catalog's commit chore with nothing applied commits nothing of its own (C25): no revision for the chore's
// commits, the shutdown's included.
void test_the_commit_chore_commits_nothing_when_nothing_was_applied() {
	Watchdog watchdog("the commit chore commits nothing", 60s);
	DatabasePool pool(control_loop(), 8);
	const auto path = fresh("chore_commit");
	constexpr int flags = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;
	engine::rev revision;
	{
		auto held = pin(pool, path, flags);
		Shard shard = use(held, flags);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		revision = shard.engine().revision();
		A::commit_blocking(held.entry());
		A::commit_blocking(held.entry());
		CHECK_EQ(shard.engine().revision(), revision);
	}
	pool.finish();
	CHECK_TRUE(pool.join());
	DatabasePool next(control_loop(), 8);
	Shard shard(pin(next, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(shard.engine().revision(), revision);   // the shutdown's commit made none either
}

// The catalog is destroyed only once its shutdown ended (C24): a pin released while the pool's destructor waits is
// released into a live catalog (ASan sees no use after free), and the destructor ends after it.
void test_the_pool_waits_for_a_pin_released_during_its_end() {
	Watchdog watchdog("the pool waits for a late pin");
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	std::optional<IndexPin> held;
	held.emplace(pin(*pool, fresh("late_pin")));
	std::atomic<bool> released{false};
	std::thread late([&] {
		std::this_thread::sleep_for(200ms);
		released = true;
		held.reset();
	});
	pool.reset();
	CHECK_TRUE(released.load());
	late.join();
}


// A reactor loop with a host bound to it, torn down the way the manager stops its loops.
struct Loop {
	reactor::Reactor reactor;
	engine::AsioHost host{reactor.scheduler()};
	Loop() { asio::post(reactor.io(), [this] { host.bind_loop_thread(); }); }
	~Loop() { engine::Host::bind_thread(nullptr); }
	// The manager's stop: the loop stops, the chores end, the roots still suspended are destroyed.
	void tear_down() {
		reactor.io().stop();
		IndexChores::cancel_all(std::chrono::steady_clock::now() + 5s);
		reactor.scheduler().close();
		reactor.scheduler().destroy_roots();
	}
};

// A root destroyed while it waits for a pin leaves no waiter behind (the X-POOL step 2 review's CR1): the open's
// delivery finds the waiter abandoned and releases its pin, so the pool's shutdown ends. Each round destroys the roots
// at a later point of a cold open: a create pin dropped at once, one held across a wait, a chore pin and its commit.
void test_a_root_destroyed_while_it_waits_for_a_pin_releases_it() {
	Watchdog watchdog("a destroyed waiter releases its pin", 240s);
	const auto base = fresh("destroyed_waiter");
	std::filesystem::create_directories(base);
	DatabasePool pool(control_loop(), 4);
	for (int k = 0; k < 160; ++k) {
		Loop loop;
		auto work = asio::make_work_guard(loop.reactor.io());
		const std::string path = base + "/c" + std::to_string(k);
		task::event never;
		loop.host.spawn([](DatabasePool& pool, std::string path) -> task::task<void> {
			auto pinned = co_await pool.pin(Endpoint(path), WRITE, cluster::unrequested);
		}(pool, path));
		loop.host.spawn([](DatabasePool& pool, std::string path, task::event& never) -> task::task<void> {
			auto pinned = co_await pool.pin(Endpoint(path), WRITE, cluster::unrequested);
			co_await never;
		}(pool, path, never));
		loop.host.spawn([](DatabasePool& pool, std::string path) -> task::task<void> {
			auto pinned = co_await pool.pin_chore(Endpoint(path));
			if (pinned) {
				co_await pinned->commit(DB_OPEN | DB_WRITABLE, cluster::unrequested, {});
			}
		}(pool, path));
		loop.reactor.io().run_for(std::chrono::microseconds(k * 40));
		loop.tear_down();
	}
	pool.finish();
	// A stranded pin never lets the shutdown end; the closes of 160 indexes take seconds, more on a loaded disk.
	const bool joined = pool.join(120s);
	CHECK_TRUE(joined);
	if (!joined) {
		for (const auto& line : pool.busy()) {
			std::fprintf(stderr, "    busy: %s\n", line.c_str());
		}
	}
}

// A scheduler the test drives on its own thread. A post from another thread first runs `foreign`, which can hold the
// poster there; `posted_dead` records a post that reached a destroyed scheduler.
struct GateScheduler {
	static inline std::thread::id owner;
	static inline std::function<void()> foreign;
	static inline std::atomic<bool> alive{false};
	static inline std::atomic<bool> posted_dead{false};
	task::root_list roots_;
	std::mutex mutex_;
	std::deque<std::coroutine_handle<>> queue_;

	GateScheduler() { alive = true; }
	~GateScheduler() { alive = false; }
	void post(std::coroutine_handle<> h) {
		if (std::this_thread::get_id() != owner && foreign) {
			foreign();
		}
		if (!alive.load()) {
			posted_dead = true;
		}
		if (roots_.closed()) {  // reads *this: freed when posted_dead
			return;
		}
		std::lock_guard<std::mutex> lk(mutex_);
		queue_.push_back(h);
	}
	std::uint64_t now() const noexcept {
		return std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
	}
	task::root_list* roots() noexcept { return &roots_; }
	void drain() {
		for (;;) {
			std::coroutine_handle<> h;
			{
				std::lock_guard<std::mutex> lk(mutex_);
				if (queue_.empty()) {
					return;
				}
				h = queue_.front();
				queue_.pop_front();
			}
			task::running_on scope(task::scheduler_ref::of(*this));
			h.resume();
		}
	}
};

// A delivery never posts to a scheduler its owner tore down after the waiter's frame was destroyed: the catalog's
// open hands the suspended waiter its pin and is held inside the waiter's post while the owner closes the scheduler,
// destroys its roots (the waiter is abandoned) and destroys the scheduler (task_asio.hh's teardown phases 2-4).
void test_a_delivery_never_posts_to_a_torn_down_scheduler() {
	Watchdog watchdog("a delivery posts to no torn-down scheduler");
	kronuz::faultlab::filesystem fs;
	std::promise<void> gate;
	std::shared_future<void> opens = gate.get_future().share();
	DatabasePool pool(control_loop(), 4);
	pool.set_index_io([&](const std::string& at) -> std::unique_ptr<kronuz::journal::IO> {
		opens.wait();
		std::filesystem::create_directories(at);
		return std::make_unique<kronuz::faultlab::io>(fs);
	});
	std::mutex m;
	std::condition_variable cv;
	bool posting = false, torn_down = false;
	GateScheduler::owner = std::this_thread::get_id();
	GateScheduler::posted_dead = false;
	GateScheduler::foreign = [&] {
		std::unique_lock<std::mutex> lk(m);
		posting = true;
		cv.notify_all();
		cv.wait_for(lk, 5s, [&] { return torn_down; });  // the bound only frees a catalog that waits for the post
	};
	auto sched = std::make_unique<GateScheduler>();
	task::spawn(task::scheduler_ref::of(*sched), [](DatabasePool& pool, std::string path) -> task::task<void> {
		auto pinned = co_await pool.pin(Endpoint(path), WRITE, cluster::unrequested);
	}(pool, fresh("torn_down_scheduler")));
	sched->drain();  // the task suspends on the cold open, which waits for the gate
	gate.set_value();
	{
		std::unique_lock<std::mutex> lk(m);
		cv.wait(lk, [&] { return posting; });  // the open has delivered and is inside the waiter's post
	}
	sched->roots_.close();
	sched->roots_.destroy_all();
	sched.reset();
	{
		std::lock_guard<std::mutex> lk(m);
		torn_down = true;
	}
	cv.notify_all();
	pool.finish();
	CHECK_TRUE(pool.join(60s));
	CHECK_FALSE(GateScheduler::posted_dead.load());
	GateScheduler::foreign = nullptr;
}

// A destroyed root that held a pin lets the pool join (CR3, the property C24's order exists for): the manager destroys
// its control roots before it awaits the catalog's shutdown, and a destroyed root's pin is released with its frame.
void test_a_destroyed_root_that_held_a_pin_lets_the_pool_join() {
	Watchdog watchdog("a destroyed root's pin is released");
	DatabasePool pool(control_loop(), 4);
	const auto path = fresh("destroyed_holder");
	std::atomic<bool> holding{false};
	{
		Loop loop;
		auto work = asio::make_work_guard(loop.reactor.io());
		task::event never;
		loop.host.spawn([](DatabasePool& pool, std::string path, task::event& never, std::atomic<bool>& holding) -> task::task<void> {
			auto pinned = co_await pool.pin(Endpoint(path), WRITE, cluster::unrequested);
			holding = true;
			co_await never;
		}(pool, path, never, holding));
		const auto end = std::chrono::steady_clock::now() + 5s;
		while (!holding && std::chrono::steady_clock::now() < end) {
			loop.reactor.io().run_for(1ms);
		}
		REQUIRE(holding.load());
		CHECK_EQ(pool.busy().size(), 1u);
		loop.tear_down();
	}
	pool.finish();
	CHECK_TRUE(pool.join(5s));
	CHECK_TRUE(pool.busy().empty());
}

// A request's token ends its wait for a pin (x-pool, strata's pin review): a cancelled pin, chore pin or Shard's pin
// throws task::cancelled, and FLUSH ends with it. Here the index's open is held inside its IO's making. A free pin is
// taken whatever the token, and a requested token still starts the open it asked for.
void test_a_cancelled_pin_stops_waiting() {
	Watchdog watchdog("a cancelled pin stops waiting");
	std::mutex fs_mutex;
	std::map<std::string, std::unique_ptr<kronuz::faultlab::filesystem>> fs;   // one per index: each locks its own
	DatabasePool pool(control_loop(), 8);
	std::promise<void> gate;
	std::shared_future<void> opens = gate.get_future().share();
	std::atomic<bool> opening{false};
	pool.set_index_io([&](const std::string& at) -> std::unique_ptr<kronuz::journal::IO> {
		opening = true;
		opens.wait();
		std::filesystem::create_directories(at);
		std::lock_guard<std::mutex> lk(fs_mutex);
		auto& one = fs[at];
		if (!one) {
			one = std::make_unique<kronuz::faultlab::filesystem>();
		}
		return std::make_unique<kronuz::faultlab::io>(*one);
	});
	const auto path = fresh("cancelled_pin");
	std::thread opener([&] { (void)pin(pool, path); });
	REQUIRE(until([&] { return opening.load(); }));
	const auto waits = [&](auto call) {
		task::cancel_source cancel;
		std::atomic<bool> ended{false}, cancelled{false};
		std::thread waiter([&] {
			try {
				call(cancel.token());
			} catch (const task::cancelled&) {
				cancelled = true;
			}
			ended = true;
		});
		std::this_thread::sleep_for(100ms);
		const bool waited = !ended.load();
		cancel.request();
		waiter.join();
		return waited && cancelled.load();
	};
	CHECK_TRUE(waits([&](task::cancel_token token) { engine::sync_wait(pool.pin(Endpoint(path), WRITE, cluster::unrequested, token)); }));
	CHECK_TRUE(waits([&](task::cancel_token token) { engine::sync_wait(pool.pin_chore(Endpoint(path), token)); }));
	CHECK_TRUE(waits([&](task::cancel_token token) { engine::sync_wait(pool.flush(token)); }));
	CHECK_TRUE(waits([&](task::cancel_token token) {
		Shard unpinned(pool, path, WRITE, token, cluster::unrequested);   // as lock_shard makes one; its use pins with the token
		engine::sync_wait(unpinned.ready());
	}));
	gate.set_value();
	opener.join();
	task::cancel_source requested;
	requested.request();
	CHECK_TRUE(static_cast<bool>(engine::sync_wait(pool.pin(Endpoint(path), WRITE, cluster::unrequested, requested.token()))));
	const auto cold = fresh("cancelled_cold");
	bool cancelled = false;
	try {
		engine::sync_wait(pool.pin(Endpoint(cold), WRITE, cluster::unrequested, requested.token()));
	} catch (const task::cancelled&) {
		cancelled = true;
	}
	CHECK_TRUE(cancelled);
	CHECK_TRUE(until([&] { return state_of(pool, cold) == strata::slot_state::open; }));
	CHECK_TRUE(static_cast<bool>(pin(pool, cold, DB_OPEN)));
}

// A cancelled FLUSH ends while an index's turn is held (review C2): its commit's wait for the turn takes the
// request's token, so the FLUSH throws task::cancelled at once rather than after the turn's timeout.
void test_a_cancelled_flush_stops_waiting_for_a_held_turn() {
	Watchdog watchdog("a cancelled flush stops waiting for a held turn");
	DatabasePool pool(control_loop(), 8);
	auto entry = pin(pool, fresh("flush_cancel"));
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.add_document(make("Ka", "a")));   // uncommitted: the FLUSH must commit it
	HoldTurn hold(entry.entry(), WRITE);
	task::cancel_source cancel;
	std::atomic<bool> ended{false}, cancelled{false};
	std::thread flusher([&] {
		try {
			engine::sync_wait(pool.flush(cancel.token()));
		} catch (const task::cancelled&) {
			cancelled = true;
		}
		ended = true;
	});
	std::this_thread::sleep_for(150ms);
	CHECK_FALSE(ended.load());   // it waits for the held turn
	cancel.request();
	CHECK_TRUE(until([&] { return ended.load(); }, 5s));   // well before the turn's 30 s timeout
	hold.release();
	flusher.join();
	CHECK_TRUE(cancelled.load());
	CHECK_TRUE(entry->is_modified());   // the cancelled FLUSH committed nothing
}

// The autocommit settles what its commit leaves (D8): while a merge is pending it asks to come back, and once the
// merges finish it publishes them and syncs their output with no revision of its own.
void test_the_autocommit_comes_back_while_a_merge_is_pending() {
	Watchdog watchdog("the autocommit comes back", 60s);
	DatabasePool pool(control_loop(), 8);
	auto& gate = A::wrap_executor<GatedExecutor>(pool);
	gate.hold();
	Endpoint endpoint(fresh("rearm"));
	auto entry = pin(pool, endpoint.path);
	Shard shard = use(entry, WRITE);
	auto& index = A::index(entry.entry());
	make_a_merge(shard, index);
	REQUIRE(index.merges_pending() > 0);
	CHECK_TRUE(engine::sync_wait(autocommit(pool, endpoint)));   // the merge is held: come back for it
	CHECK_FALSE(entry->is_modified());
	const auto committed = revision_of(shard);
	gate.let_go();
	bool pending = true;
	for (int i = 0; i < 1000 && pending; ++i) {
		pending = engine::sync_wait(autocommit(pool, endpoint));
		if (pending) {
			std::this_thread::sleep_for(5ms);
		}
	}
	CHECK_FALSE(pending);
	{
		auto turn = engine::sync_wait(entry->take_turn(WRITE, cluster::unrequested, {}));
		CHECK_EQ(index.merges_pending(), 0u);
		CHECK_FALSE(index.merge_output_unsynced());
	}
	CHECK_EQ(revision_of(shard), committed);   // the merges' sync made no revision
	CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "d");
}

// An autocommit whose turn does not come asks to come back (D8), so a busy index's write is not left uncommitted.
void test_a_busy_autocommit_comes_back() {
	Watchdog watchdog("a busy autocommit comes back");
	DatabasePool pool(control_loop(), 8);
	pool.set_turn_timeout(0.1);
	Endpoint endpoint(fresh("busy_autocommit"));
	auto entry = pin(pool, endpoint.path);
	Shard shard = use(entry, WRITE);
	engine::sync_wait(shard.add_document(make("Ka", "a")));
	{
		HoldTurn hold(entry.entry(), WRITE);
		CHECK_TRUE(engine::sync_wait(autocommit(pool, endpoint)));
		CHECK_TRUE(entry->is_modified());
	}
	const auto revision = revision_of(shard);
	CHECK_FALSE(engine::sync_wait(autocommit(pool, endpoint)));
	CHECK_FALSE(entry->is_modified());
	CHECK_EQ(revision_of(shard), revision + 1);
}

// The sweep is the only idle close (XP3): at 1 kHz it closes an unpinned idle index, and never one a use pins; with
// strata's default times nothing closes an index idle for a second.
void test_the_sweep_closes_only_an_unpinned_index() {
	Watchdog watchdog("the sweep closes only an unpinned index");
	const auto held_path = fresh("sweep_held"), idle_path = fresh("sweep_idle");
	{
		DatabasePool pool(control_loop(), 8);
		{
			Shard shard(pin(pool, idle_path), WRITE, {}, cluster::unrequested);
			engine::sync_wait(shard.add_document(make("Kb", "b")));
			engine::sync_wait(shard.commit());
		}
		std::this_thread::sleep_for(1500ms);   // a pass of the default sweep, or more
		CHECK_TRUE(state_of(pool, idle_path) == strata::slot_state::open);
	}
	DatabasePool pool(control_loop(), 8, 0, engine::default_readers_per_index, fast_sweep());
	{
		Shard shard(pin(pool, held_path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(shard.commit());
	}
	std::optional<Shard> held;
	held.emplace(pin(pool, held_path, DB_OPEN), DB_OPEN, task::cancel_token{}, cluster::unrequested);   // a use that holds its pin
	{
		Shard shard(pin(pool, idle_path), WRITE, {}, cluster::unrequested);
		CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "b");
	}
	CHECK_TRUE(until([&] { return state_of(pool, idle_path) == strata::slot_state::free; }));
	const auto stats = one_catalog(pool).stats();
	CHECK_GE(stats.pass_closes, 1u);
	std::this_thread::sleep_for(300ms);
	CHECK_GE(one_catalog(pool).stats().passes, stats.passes + 10);   // the sweep went on passing over it
	CHECK_TRUE(state_of(pool, held_path) == strata::slot_state::open);
	held.reset();   // the use ends: its pin goes
	CHECK_TRUE(until([&] { return state_of(pool, held_path) == strata::slot_state::free; }));
}

// The shutdown commits a write left uncommitted with the entry's commit chore (XP4): a revision more, and the write
// read back by the next pool.
void test_the_shutdown_commits_an_uncommitted_write() {
	Watchdog watchdog("the shutdown commits", 60s);
	const auto path = fresh("shutdown_commit");
	constexpr int flags = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;
	engine::rev before;
	{
		DatabasePool pool(control_loop(), 8);
		{
			Shard shard(pin(pool, path, flags), flags, {}, cluster::unrequested);
			engine::sync_wait(shard.add_document(make("Ka", "a")));
			before = shard.engine().revision();
			CHECK_TRUE(shard.endpoint().is_modified());
		}
		pool.finish();
		CHECK_TRUE(pool.join());
		CHECK_EQ(one_catalog(pool).stats().shutdown_commits, 1u);
	}
	DatabasePool pool(control_loop(), 8);
	Shard shard(pin(pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(shard.engine().revision(), before + 1);
	CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
}

// The sweep's close syncs a finished merge's output through the entry's commit chore (XP4, S14): the index demotes
// and closes with no revision of its own, and opens again with every document.
void test_the_sweeps_close_syncs_a_merges_output() {
	Watchdog watchdog("the sweep's close syncs a merge", 60s);
	DatabasePool pool(control_loop(), 8, 0, engine::default_readers_per_index, fast_sweep());
	auto& gate = A::wrap_executor<GatedExecutor>(pool);
	gate.hold();   // the merge cannot finish before the commit, so its output is published after it
	const auto path = fresh("sweep_merge");
	engine::rev revision;
	std::size_t written = 0;
	{
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		auto& index = A::index(entry.entry());
		make_a_merge(shard, index);
		REQUIRE(index.merges_pending() > 0);
		written = static_cast<std::size_t>(engine::sync_wait(shard.engine_for_read())->doc_count());
		engine::sync_wait(shard.commit());
		revision = shard.engine().revision();
		gate.let_go();
		{
			// wait_merges() is the index's own merge completion: it waits for the background merges and publishes them.
			auto turn = engine::sync_wait(entry->take_turn(WRITE, cluster::unrequested, {}));
			index.wait_merges();
			REQUIRE(index.merges_pending() == 0);
			REQUIRE(index.merge_output_unsynced());
		}
	}
	CHECK_TRUE(until([&] { return state_of(pool, path) == strata::slot_state::free; }, 10s));
	CHECK_GE(one_catalog(pool).stats().merge_commits, 1u);
	Shard shard(pin(pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(shard.engine().revision(), revision);
	CHECK_EQ(static_cast<std::size_t>(engine::sync_wait(shard.engine_for_read())->doc_count()), written);
}

// Under an open group a finished merge's output syncs at the head the group's last checkpoint published (S14's rule in
// the production shape): the catalog's commit chore schedules the group's commit for it alone. With nothing applied
// past that checkpoint, settle_merges commits the output there; with an entry applied past it, settle_merges commits
// nothing and the group's checkpoint publishes the entry and syncs the output with it.
void test_a_groups_merge_output_syncs_through_its_checkpoint() {
	Watchdog watchdog("a group's merge output", 60s);
	const auto journal = fresh("journal_group_merge");
	const auto path = fresh("group_merge");
	std::vector<std::string> scheduled;
	A::schedule_group_commit() = [&](const Endpoint& endpoint) {
		scheduled.push_back(endpoint.path);
		return true;
	};
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		auto& gate = A::wrap_executor<GatedExecutor>(pool);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		auto& index = A::index(entry.entry());
		auto* group = A::group(entry.entry());
		REQUIRE(group != nullptr);
		std::atomic<int> checkpoints{0};
		auto checkpointed = group->on_checkpoint;
		group->on_checkpoint = [&, checkpointed] {
			checkpoints.fetch_add(1);
			if (checkpointed) { checkpointed(); }
		};
		// A merge that finishes past the group's commit: its output is published unsynced.
		const auto merged_past_the_commit = [&](const std::string& prefix) {
			gate.hold();
			make_a_merge(shard, index, prefix);
			REQUIRE(index.merges_pending() > 0);
			CHECK_TRUE(engine::sync_wait(shard.commit()));
			gate.let_go();
			auto turn = engine::sync_wait(entry->take_turn(WRITE, cluster::unrequested, {}));
			index.wait_merges();
			REQUIRE(index.merges_pending() == 0);
			REQUIRE(index.merge_output_unsynced());
		};

		merged_past_the_commit("K");
		REQUIRE(!shard.endpoint().is_modified());
		A::commit_blocking(shard.endpoint());
		CHECK_EQ(scheduled.size(), 1u);   // the merge's output alone schedules the group's commit
		const auto revision = shard.engine().revision();
		checkpoints = 0;
		CHECK_FALSE(engine::sync_wait(entry->settle_merges(WRITE)));
		CHECK_FALSE(index.merge_output_unsynced());   // committed at the published head
		CHECK_EQ(checkpoints.load(), 0);
		CHECK_EQ(shard.engine().revision(), revision);

		merged_past_the_commit("M");
		engine::sync_wait(shard.add_document(make("late", "d")));   // applied past the checkpoint, not committed
		REQUIRE(group->group.applied() > group->checkpointed.load());
		checkpoints = 0;
		const auto before = shard.engine().revision();
		CHECK_FALSE(engine::sync_wait(entry->settle_merges(WRITE)));   // the entry's checkpoint owes the output
		CHECK_EQ(checkpoints.load(), 0);
		CHECK_EQ(shard.engine().revision(), before);   // no bare commit carried the entry
		CHECK_TRUE(shard.endpoint().is_modified());
		CHECK_TRUE(engine::sync_wait(shard.commit()));   // the group's checkpoint publishes the entry, the output with it
		CHECK_EQ(checkpoints.load(), 1);
		CHECK_FALSE(index.merge_output_unsynced());
		CHECK_EQ(group->checkpointed.load(), group->group.applied());
		group->on_checkpoint = checkpointed;
	}
	A::schedule_group_commit() = nullptr;
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A write to a demoted defer_io index applies after one promote() (XP5, D9): a resident pin is granted on `owed`
// without a wake, so the write's apply answers map_owed; the turn's chore maps the bodies under the lease and the
// same transaction is applied again. No map is made outside the lease (D12).
void test_a_write_to_a_demoted_index_applies_after_one_promote() {
	Watchdog watchdog("a write to a demoted index");
	DatabasePool pool(control_loop(), 8);
	const auto path = fresh("map_owed");
	std::uint32_t slot;
	{
		auto held = pin(pool, path);
		slot = slot_of(held);
		Shard shard = use(held, WRITE);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(shard.commit());
	}
	CHECK_TRUE(one_catalog(pool).begin_demote(slot));
	one_catalog(pool).wait_chores();
	CHECK_TRUE(state_of(pool, path) == strata::slot_state::owed);
	const auto wakes = one_catalog(pool).stats().wakes_posted;
	{
		auto resident = engine::sync_wait(pool.pin_chore(Endpoint(path)));
		CHECK_TRUE(static_cast<bool>(resident));
		auto& index = A::index(resident.entry());
		CHECK_TRUE(index.promote_owed());
		Shard shard(std::move(resident), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Kb", "b")));
		CHECK_FALSE(index.promote_owed());   // promoted once, by the write's chore
		CHECK_EQ(index.unleased_maps(), 0u);
		engine::sync_wait(shard.commit());
		CHECK_EQ(engine::sync_wait(shard.get_view(2))->data(), "b");
	}
	CHECK_EQ(one_catalog(pool).stats().wakes_posted, wakes);   // the write's own promote, not a wake
	Shard shard(pin(pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(static_cast<std::size_t>(engine::sync_wait(shard.engine_for_read())->doc_count()), 2u);
}

// The owed answers' loop gives a transaction two owed answers and raises errc::internal at a third (XP5, D9), against
// a stub that answers owed forever; one that is owed twice is applied after two settles.
void test_a_third_owed_answer_is_internal() {
	int applies = 0, settles = 0;
	const auto settle = [&](strata::verdict::outcome) -> task::task<void> {
		++settles;
		co_return;
	};
	const auto forever = [&] {
		++applies;
		strata::verdict verdict;
		verdict.result = strata::verdict::map_owed;
		return verdict;
	};
	CHECK_TRUE(error_kind([&] { (void)engine::sync_wait(engine::strata::apply_settling(forever, settle)); }) == engine::errc::internal);
	CHECK_EQ(applies, 3);
	CHECK_EQ(settles, 2);
	applies = settles = 0;
	const auto twice = [&] {
		strata::verdict verdict;
		verdict.result = ++applies == 1 ? strata::verdict::map_owed : applies == 2 ? strata::verdict::drain_owed : strata::verdict::accepted;
		return verdict;
	};
	CHECK_TRUE(engine::sync_wait(engine::strata::apply_settling(twice, settle)).result == strata::verdict::accepted);
	CHECK_EQ(settles, 2);
}

// A request for a missing index leaves a negative entry under its name, and the sweep erases it once it is older than
// its TTL (D13's fourth change): a scan of missing names holds one slot per name for the TTL and the passes after it.
void test_the_sweep_erases_a_missing_index_negative_entries() {
	Watchdog watchdog("negative entries");
	IndexSweep sweep;
	sweep.period = 1ms;
	sweep.negative_ttl = 3s;
	DatabasePool pool(control_loop(), 8, 0, engine::default_readers_per_index, sweep);
	constexpr int names = 100;
	const auto failed = [&] {
		int n = 0;
		for (const auto& slot : one_catalog(pool).snapshot()) {
			n += slot.state == strata::slot_state::failed;
		}
		return n;
	};
	for (int i = 0; i < names; ++i) {
		const auto path = fresh(("missing_" + std::to_string(i)).c_str());
		CHECK_TRUE(error_kind([&] { (void)pin(pool, path, DB_OPEN); }) == engine::errc::not_found);
	}
	const int before = failed();
	CHECK_GE(before, 1);
	std::this_thread::sleep_for(1500ms);   // half the TTL: an erase that ignores it has already run
	CHECK_EQ(failed(), before);
	CHECK_TRUE(until([&] { return failed() == 0; }, 7s));   // under strata's 10 s default, which a TTL not applied would give
	CHECK_GE(one_catalog(pool).stats().erased, static_cast<std::uint64_t>(names));
}

// The hostless path (engine::open_local, the adapter's owned Core) is not the catalog's (D2 as built, CR6): an index is
// held by one of them at a time, since the index's directory lock refuses the second holder either way.
void test_the_hostless_path_and_the_catalog_never_share_an_index() {
	Watchdog watchdog("hostless and catalog");
	const auto path = fresh("hostless");
	const auto refused = [](auto&& f) {
		try {
			f();
		} catch (...) {
			return true;
		}
		return false;
	};
	{
		DatabasePool pool(control_loop(), 8);
		auto held = pin(pool, path);
		Shard shard = use(held, WRITE);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(shard.commit());
		CHECK_TRUE(refused([&] { (void)engine::sync_wait(engine::open_local(path, true, false)); }));
	}
	{
		auto opened = engine::sync_wait(engine::open_local(path, true, false));
		CHECK_EQ(static_cast<std::size_t>(opened.shard->doc_count()), 1u);
		DatabasePool pool(control_loop(), 8);
		CHECK_TRUE(refused([&] { (void)pin(pool, path, DB_OPEN); }));
	}
	DatabasePool pool(control_loop(), 8);
	Shard shard(pin(pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
	CHECK_EQ(static_cast<std::size_t>(engine::sync_wait(shard.engine_for_read())->doc_count()), 1u);
}

// The pool keeps open at most what the descriptors' soft cap holds, whatever size it is given (D11).
void test_soft_open_is_at_most_the_descriptor_cap() {
	DatabasePool small(control_loop(), 8);
	CHECK_EQ(small.soft_open(), 8u);
	DatabasePool huge(control_loop(), std::size_t(1) << 40);
	CHECK_GE(huge.soft_open(), 64u);   // strata's floor: room for 64 indexes
	CHECK_TRUE(huge.soft_open() < (std::size_t(1) << 40));
}

}  // namespace

// A request's commit with a group is the group's checkpoint (D16): its bundle covers what the writes before it applied.
void test_a_commit_is_the_groups_checkpoint() {
	const auto journal = fresh("journal_commit");
	const auto path = fresh("group_commit");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		for (int i = 0; i < 3; ++i) {
			engine::sync_wait(shard.add_document(make("Kc" + std::to_string(i), "c")));
		}
		const auto applied = group->group.applied();
		CHECK_EQ(group->checkpointed.load(), 0u);
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		CHECK_GE(group->checkpointed.load(), applied);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// The id counter moves in its write's command (docs/design/one-id.md): issued ids are durable with their documents,
// and after `kill -9` with no commit the next process issues above them.
void test_the_id_counter_is_in_the_log() {
	const auto journal = fresh("journal_ids");
	const auto path = fresh("group_ids");
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		::alarm(30);
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		engine::sync_wait(shard.replace_document_term(std::string(NEW_NUMERIC_KEY), numbered(0, "one")));
		engine::sync_wait(shard.replace_document_term(std::string(NEW_NUMERIC_KEY), numbered(0, "two")));
		std::fflush(nullptr);
		::raise(SIGKILL);   // no commit: the counter is durable only if the log carries it
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		const auto [count, high] = engine::sync_wait(shard.written_load());
		CHECK_EQ(count, 2u);
		CHECK_GE(high, 2u);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// The ready point aborts what an earlier proposer of the term left open (A9): an upload whose index closed and
// reopened in the same process resumes its term, and its final then applies nothing.
void test_a_reopen_aborts_an_upload_left_open() {
	Watchdog watchdog("a reopen aborts an upload", 60s);
	const auto journal = fresh("journal_abort");
	const auto path = fresh("group_abort");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8, 0, engine::default_readers_per_index, fast_sweep());
		pool.set_groups(journal_host);
		std::optional<ChunkedUpload> upload;
		std::uint64_t term = 0;
		{
			Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
			engine::sync_wait(shard.add_document(make("Ka", "a")));
			auto* group = shard.group();
			REQUIRE(group != nullptr);
			upload.emplace(engine::sync_wait(next_chunked_id(*group)), 5000, 4096);
			Pieces body(std::string(5000, 'u'), 1000);
			engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), *upload, body));
			term = chunked_term(upload->id());
			CHECK_TRUE(engine::sync_wait(shard.commit()));   // the sweep closes only a committed index
		}
		CHECK_TRUE(until([&] { return state_of(pool, path) == strata::slot_state::free; }));   // closed, its record kept
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		CHECK_EQ(engine::sync_wait(next_chunked_id(*group)) >> 32, term);   // the reopen resumed the term
		Data placeholder;
		placeholder.update(ct_type_t("video/mp4"), 0, 0, 5000);
		placeholder.flush();
		auto doc = make("Kup", "");
		doc.set_data(placeholder.serialize());
		CHECK(error_kind([&] { engine::sync_wait(shard.replace_document_term("Kup", std::move(doc), false, true, &*upload)); }) == engine::errc::not_available);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A body that fails after `pieces` pieces of `piece` bytes, as a client that leaves mid-upload.
class Leaver final : public DatabaseHandler::BodyChunks {
	std::size_t piece_;
	std::size_t left_;

public:
	Leaver(std::size_t piece, std::size_t pieces) : piece_(piece), left_(pieces) { }
	task::task<bool> next(std::string& chunk) override {
		if (left_ == 0) {
			throw std::runtime_error("the client left");
		}
		--left_;
		chunk.assign(piece_, 'l');
		co_return true;
	}
};

// The files in `dir` whose name holds `prefix` (a volume is `app.vol-N`).
std::size_t files_named(const std::string& dir, const std::string& prefix) {
	std::size_t n = 0;
	for (const auto& f : std::filesystem::recursive_directory_iterator(dir)) {
		n += f.path().filename().string().find(prefix) != std::string::npos ? 1 : 0;
	}
	return n;
}

// An upload whose client left is aborted: the abort's apply marks the shard as owing a checkpoint, even on a shard
// clean before it. strata unlinks the retired volume at the next checkpoint past a journal flush, the next write's.
void test_an_aborted_upload_frees_its_volume_at_the_next_writes_checkpoint() {
	Watchdog watchdog("an aborted upload frees its volume", 60s);
	const auto journal = fresh("journal_leaver");
	const auto path = fresh("group_leaver");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		CHECK_FALSE(shard.endpoint().is_modified());
		const auto before = files_named(path, "vol-");
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		ChunkedUpload upload(engine::sync_wait(next_chunked_id(*group)), 8 << 20);
		Leaver body(1 << 20, 3);
		bool left = false;
		try {
			engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), upload, body));
		} catch (const std::runtime_error&) {
			left = true;   // the chunks proposed so far, then the abort
		}
		CHECK_TRUE(left);
		CHECK_TRUE(until([&] { return shard.endpoint().is_modified(); }));   // the abort applied and owes a checkpoint
		CHECK_EQ(files_named(path, "vol-"), before + 1);                       // retired, not yet unlinked
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		CHECK_FALSE(shard.endpoint().is_modified());
		CHECK_EQ(files_named(path, "vol-"), before + 1);   // the checkpoint covering the retire keeps it
		engine::sync_wait(shard.add_document(make("Kb", "b")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		CHECK_TRUE(until([&] { return files_named(path, "vol-") == before; }));
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// An idle shard keeps an aborted upload's retired volume past its covering checkpoint; the group's reopen by another
// pool on the same host removes it (strata's recovery unlinks what the bundle omits), and the shard reads back.
void test_an_idle_shards_retired_volume_goes_at_its_reopen() {
	Watchdog watchdog("an idle shard's retired volume goes at its reopen", 90s);
	const auto journal = fresh("journal_idle_reopen");
	const auto path = fresh("group_idle_reopen");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		std::size_t before = 0;
		{
			DatabasePool pool(control_loop(), 8);
			pool.set_groups(journal_host);
			{
				Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
				engine::sync_wait(shard.add_document(make("Ka", "a")));
				CHECK_TRUE(engine::sync_wait(shard.commit()));
				before = files_named(path, "vol-");
				auto* group = shard.group();
				REQUIRE(group != nullptr);
				ChunkedUpload upload(engine::sync_wait(next_chunked_id(*group)), 8 << 20);
				Leaver body(1 << 20, 3);
				try {
					engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), upload, body));
				} catch (const std::runtime_error&) {
				}
				CHECK_TRUE(until([&] { return shard.endpoint().is_modified(); }));
				CHECK_TRUE(engine::sync_wait(shard.commit()));
				CHECK_FALSE(shard.endpoint().is_modified());
				CHECK_EQ(files_named(path, "vol-"), before + 1);   // the covering checkpoint keeps it
			}
			pool.finish();
			CHECK_TRUE(pool.join());
			CHECK_EQ(files_named(path, "vol-"), before + 1);   // the close keeps it too
		}
		{
			DatabasePool pool(control_loop(), 8);
			pool.set_groups(journal_host);
			Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
			CHECK_TRUE(until([&] { return files_named(path, "vol-") == before; }));
			CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
		}
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// The catalog's commit chore of an open group commits nothing, so a freed volume keeps its mark: the next request
// commit runs the group's checkpoint, and the one after the next write unlinks it.
void test_the_catalogs_commit_keeps_a_freed_volume_owed() {
	using A = PoolTestAccess;
	Watchdog watchdog("the catalog's commit keeps a freed volume owed", 60s);
	const auto journal = fresh("journal_leaver_demoted");
	const auto path = fresh("group_leaver_demoted");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		const auto before = files_named(path, "vol-");
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		ChunkedUpload upload(engine::sync_wait(next_chunked_id(*group)), 8 << 20);
		Leaver body(1 << 20, 3);
		try {
			engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), upload, body));
		} catch (const std::runtime_error&) {
		}
		CHECK_TRUE(until([&] { return shard.endpoint().is_modified(); }));
		A::commit_blocking(shard.endpoint());
		CHECK_TRUE(shard.endpoint().is_modified());                 // the chore unlinked nothing
		CHECK_EQ(files_named(path, "vol-"), before + 1);
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		CHECK_EQ(files_named(path, "vol-"), before + 1);   // the checkpoint covering the retire keeps it
		engine::sync_wait(shard.add_document(make("Kb", "b")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		CHECK_TRUE(until([&] { return files_named(path, "vol-") == before; }));
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// The catalog's commit chore makes no bare engine commit of an open group: the group's checkpoint takes the lease the
// chore holds, so the chore schedules commit_group, which then commits through the checkpoint.
void test_a_groups_catalog_commit_schedules_commit_group() {
	using A = PoolTestAccess;
	Watchdog watchdog("a group's catalog commit schedules commit_group", 60s);
	const auto journal = fresh("journal_catalog_commit");
	const auto path = fresh("group_catalog_commit");
	std::vector<std::string> scheduled;
	A::schedule_group_commit() = [&](const Endpoint& endpoint) {
		scheduled.push_back(endpoint.path);
		return true;
	};
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		engine::sync_wait(shard.add_document(make("Kb", "b")));
		REQUIRE(shard.endpoint().is_modified());
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		const auto revision = shard.endpoint().get_revision();
		const auto checkpointed = group->checkpointed.load();
		A::commit_blocking(shard.endpoint());
		CHECK_EQ(shard.endpoint().get_revision(), revision);   // no bare engine commit
		CHECK_TRUE(shard.endpoint().is_modified());
		CHECK_EQ(group->checkpointed.load(), checkpointed);
		CHECK_EQ(scheduled.size(), 1u);
		CHECK_TRUE(!scheduled.empty() && scheduled.front() == shard.endpoint().path);
		CHECK_TRUE(engine::sync_wait(shard.commit()));        // the scheduled commit: the autocommit's, commit_group
		CHECK_GT(shard.endpoint().get_revision(), revision);
		CHECK_GT(group->checkpointed.load(), checkpointed);
		CHECK_FALSE(shard.endpoint().is_modified());
	}
	A::schedule_group_commit() = nullptr;
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// Bytes zstd does not shrink, `n` of them from `seed`.
std::string noise(std::size_t n, std::uint32_t seed) {
	std::string out(n, '\0');
	for (auto& c : out) {
		seed = seed * 1664525u + 1013904223u;
		c = static_cast<char>(seed >> 24);
	}
	return out;
}

// A writer waiting on the checkpoint a full log needs wakes when its group closes meanwhile and answers 503
// (not_available), never waits on: the close refuses its next proposal (the 2 MiB bound is the least the open takes).
void test_a_full_log_waiter_fails_when_its_group_closes() {
	Watchdog watchdog("a full-log waiter and a close", 120s);
	const auto journal = fresh("journal_full_close");
	const auto path = fresh("group_full_close");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		constexpr std::size_t bound = 2 * COMMAND_ENTRY_BYTES;
		pool.log_bytes(bound);
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		REQUIRE_EQ(group->bound_bytes, bound);
		std::atomic<int> checkpoints{0};
		std::thread closer;
		group->on_checkpoint = [&, hook = group->on_checkpoint] {
			if (checkpoints.fetch_add(1) == 0) {
				// The waiter's checkpoint published: the group closes before it proposes again.
				closer = std::thread([group] { group->group.close_blocking(); });
				std::this_thread::sleep_for(300ms);
			}
			hook();
		};
		auto kind = engine::errc::internal;
		{
			ChunkedUpload upload(engine::sync_wait(next_chunked_id(*group)), 4 * bound);
			Pieces body(noise(4 * bound, 21), 256 << 10);
			kind = error_kind([&] { engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), upload, body)); });
		}
		closer.join();
		CHECK_GE(checkpoints.load(), 1);   // the upload met the full log and waited on a checkpoint
		CHECK_TRUE(kind == engine::errc::not_available);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A pool's end closes more groups than its workers, each with a write to seal: a close blocks its transition's
// thread until the seal's segment builds end, which the workers run, so no transition takes a worker (PoolExecutor).
// Two workers keep one free of merge and flush turns: on them, one close would hold the only one the builds take.
void test_closes_past_the_workers_end() {
	const auto journal = fresh("journal_closes");
	std::vector<std::string> paths;
	for (const char* name : {"group_closes_a", "group_closes_b", "group_closes_c"}) {
		paths.push_back(fresh(name));
	}
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		::alarm(60);
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		{
			DatabasePool pool(control_loop(), 8, 2);
			A::patience(pool, 20s);
			pool.set_groups(journal_host);
			for (const auto& path : paths) {
				Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
				engine::sync_wait(shard.add_document(make("Kc", "sealed by the close")));
			}
		}
		std::fflush(nullptr);
		std::_Exit(0);
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	if (!WIFEXITED(status)) {
		std::fprintf(stderr, "  the pool's end did not finish: signal %d\n", WIFSIGNALED(status) ? WTERMSIG(status) : 0);
	}
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8, 2);
		pool.set_groups(journal_host);
		for (const auto& path : paths) {
			Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
			CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "sealed by the close");
		}
	}
	std::filesystem::remove_all(journal);
	for (const auto& path : paths) {
		std::filesystem::remove_all(path);
	}
}

// Uploads at once into one shard, each five times the log's bound (shrunk to 4 MiB), all stream through: a chunk
// refused for a full log the others keep refilling waits for a checkpoint that frees it (t2_stored_asan's par3).
void test_concurrent_uploads_into_one_shard_all_stream() {
	Watchdog watchdog("concurrent uploads into one shard", 180s);
	const auto journal = fresh("journal_par");
	const auto path = fresh("group_par");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		constexpr std::size_t bound = 4 * COMMAND_ENTRY_BYTES;
		pool.log_bytes(bound);
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		REQUIRE_EQ(group->bound_bytes, bound);
		constexpr std::size_t uploads = 3;
		constexpr std::size_t size = 5 * bound;
		std::atomic<std::size_t> refused{0};
		std::vector<std::thread> threads;
		for (std::size_t u = 0; u < uploads; ++u) {
			threads.emplace_back([&, u] {
				Shard mine(pin(pool, path), WRITE, {}, cluster::unrequested);
				ChunkedUpload upload(engine::sync_wait(next_chunked_id(*group)), size);
				Pieces body(noise(size, static_cast<std::uint32_t>(100 + u)), 256 << 10);
				try {
					engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), upload, body));
				} catch (const engine::Error& error) {
					std::fprintf(stderr, "  upload %zu was refused: %s\n", u, error.description().c_str());
					++refused;
				}
			});
		}
		for (auto& t : threads) {
			t.join();
		}
		CHECK_EQ(refused.load(), 0u);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}


// The engine error a call raises: its kind and description (internal and empty when it raises none).
template <typename F>
std::pair<engine::errc, std::string> error_of(F&& f) {
	try {
		f();
	} catch (const engine::Error& error) {
		return {error.kind, error.description()};
	}
	return {engine::errc::internal, ""};
}

// A shard's log holds LOG_BYTES between checkpoints (L1). With no commit, writes past it at both levels and a RESTORE
// slice past it are acknowledged (a placement in the turn past half the bound checkpoints), and so is an upload 2.5
// times it, whose chunks hold no turn and fill the log (a chunk that meets the bound takes the turn, checkpoints
// slowly and proposes again). Every write reads back.
void test_a_log_past_its_bound_checkpoints_instead_of_refusing() {
	Watchdog watchdog("a log past its bound", 300s);
	const auto journal = fresh("journal_full");
	const auto path = fresh("group_full");
	// Once set, the next checkpoint's hook holds it for a second: the upload's, at its full log. Outlives the pool.
	std::atomic<bool> slow{false};
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard quorum = use(entry, WRITE);
		Shard none = use(entry, WRITE | DB_ACK_NONE);
		auto* group = quorum.group();
		REQUIRE(group != nullptr);
		group->on_checkpoint = [&slow, hook = group->on_checkpoint] {
			if (slow.exchange(false)) {
				std::this_thread::sleep_for(1s);
			}
			hook();
		};
		constexpr std::size_t DOC = 128 * 1024;
		constexpr std::size_t N = 3 * LOG_BYTES / 2 / DOC;   // 1.5 times the bound per phase
		std::map<std::string, std::uint32_t> written;        // each acknowledged write's key and its seed
		std::size_t refused = 0;
		const auto write = [&](Shard& shard, const std::string& key, std::uint32_t seed) {
			try {
				engine::sync_wait(shard.add_document(make(key, noise(DOC, seed))));
				written[key] = seed;
			} catch (const engine::Error&) {
				++refused;
			}
		};
		auto through = group->checkpointed.load();
		const auto checkpointed = [&] {   // a checkpoint published since the last call
			const auto now = group->checkpointed.load();
			return std::exchange(through, now) < now;
		};

		for (std::size_t i = 0; i < N; ++i) {
			write(quorum, "Kq" + std::to_string(i), static_cast<std::uint32_t>(i));
		}
		CHECK_EQ(refused, 0u);
		CHECK_TRUE(checkpointed());
		for (std::size_t i = 0; i < N; ++i) {
			write(none, "Kn" + std::to_string(i), static_cast<std::uint32_t>(N + i));
		}
		CHECK_EQ(refused, 0u);
		CHECK_TRUE(checkpointed());

		std::vector<SliceWrite> writes(N);
		for (std::size_t i = 0; i < N; ++i) {
			writes[i].idx = i;
			writes[i].term = "Kr" + std::to_string(i);
			writes[i].doc = make(writes[i].term, noise(DOC, static_cast<std::uint32_t>(2 * N + i)));
		}
		std::size_t at = 0;
		std::unordered_set<std::string> missed;
		while (at < writes.size()) {
			engine::sync_wait(quorum.apply_slice(engine::inline_chores(), writes, at, std::chrono::seconds(60), missed));
		}
		std::size_t failed = 0;
		for (const auto& slice_write : writes) {
			failed += slice_write.error || slice_write.missed ? 1 : 0;
		}
		CHECK_EQ(failed, 0u);
		CHECK_TRUE(checkpointed());

		const auto uploaded = noise(5 * LOG_BYTES / 2, 7);
		slow = true;
		engine::docid up_did = 0;
		const auto up_refused = error_of([&] {
			ChunkedUpload upload(engine::sync_wait(next_chunked_id(*group)), uploaded.size());
			Pieces body(uploaded, 256 * 1024);
			engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), upload, body));
			Data placeholder;
			placeholder.update(ct_type_t("video/mp4"), 0, 0, uploaded.size());
			placeholder.flush();
			auto up = make("Kup", "");
			up.set_data(placeholder.serialize());
			up_did = engine::sync_wait(quorum.replace_document_term("Kup", std::move(up), false, true, &upload)).did;
		}).second;
		CHECK_EQ(up_refused, std::string());
		CHECK_FALSE(slow.load());   // the upload met the full log and checkpointed
		CHECK_TRUE(checkpointed());
		CHECK_LT(group->log_bytes(), LOG_BYTES);

		CHECK_EQ(written.size(), 2 * N);
		std::size_t differ = 0;
		for (const auto& [key, seed] : written) {
			const auto did = engine::sync_wait(quorum.written_key(key));
			differ += did != 0 && engine::sync_wait(quorum.get_view(did))->data() == noise(DOC, seed) ? 0 : 1;
		}
		for (const auto& slice_write : writes) {
			const auto seed = static_cast<std::uint32_t>(2 * N + slice_write.idx);
			const auto did = slice_write.info.did;
			differ += did != 0 && engine::sync_wait(quorum.get_view(did))->data() == noise(DOC, seed) ? 0 : 1;
		}
		CHECK_EQ(differ, 0u);
		CHECK_NE(up_did, 0u);
		if (up_did != 0) {
			CHECK(stored_blob(quorum, up_did, "video/mp4").second == uploaded);
		}
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// Every checkpoint writes the index on the group's chore, so it runs in the shard's turn (T1): a written read (the
// lease-less lookup a write's placement makes) that asks while a checkpoint's hook runs waits for the checkpoint to
// end. Both checkpoints a client starts without a COMMIT: the pressure one of a write in its turn, and the one an
// upload's chunk, which holds no turn, runs at a full log.
void test_a_checkpoint_holds_the_turn() {
	Watchdog watchdog("a checkpoint holds the turn", 300s);
	const auto journal = fresh("journal_turn");
	const auto path = fresh("group_turn");
	std::atomic<bool> slow{false};      // the next checkpoint's hook sleeps
	std::atomic<bool> sleeping{false};  // the hook sleeps now
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard writer = use(entry, WRITE);
		Shard reader = use(entry, WRITE);
		auto* group = writer.group();
		REQUIRE(group != nullptr);
		group->on_checkpoint = [&slow, &sleeping, hook = group->on_checkpoint] {
			if (slow.exchange(false)) {
				sleeping = true;
				std::this_thread::sleep_for(500ms);
				sleeping = false;
			}
			hook();
		};
		engine::sync_wait(writer.add_document(make("Kt", "t")));
		// Waits for the hook to sleep, then reads: true when the read waited for the checkpoint's end.
		const auto read_waits = [&] {
			while (!sleeping.load()) {
				std::this_thread::sleep_for(1ms);
			}
			const auto did = engine::sync_wait(reader.written_key("Kt"));
			return did != 0 && !sleeping.load();
		};

		constexpr std::size_t DOC = 128 * 1024;
		slow = true;
		auto pressure = std::async(std::launch::async, read_waits);
		auto through = group->checkpointed.load();
		// Writes until one leaves the log pressed, and no more: no write of the writer's is in flight on the chore then.
		for (std::size_t i = 0; i < LOG_BYTES / DOC; ++i) {
			const bool last = group->log_bytes() + DOC >= LOG_BYTES / 2;
			engine::sync_wait(writer.add_document(make("Kp" + std::to_string(i), noise(DOC, static_cast<std::uint32_t>(i)))));
			if (last) {
				break;
			}
		}
		CHECK_FALSE(slow.load());   // a write's pressure checkpoint ran
		CHECK_TRUE(pressure.get());
		CHECK_GT(group->checkpointed.load(), through);

		const auto uploaded = noise(3 * LOG_BYTES / 2, 11);
		slow = true;
		auto full = std::async(std::launch::async, read_waits);
		through = group->checkpointed.load();
		const auto up_refused = error_of([&] {
			ChunkedUpload upload(engine::sync_wait(next_chunked_id(*group)), uploaded.size());
			Pieces body(uploaded, 256 * 1024);
			engine::sync_wait(propose_upload(group_proposer(*group, Proposer::pinned, {}), upload, body));
			engine::sync_wait(propose_abort(group_proposer(*group, Proposer::pinned, {}), upload.id()));
		}).second;
		CHECK_EQ(up_refused, std::string());
		CHECK_FALSE(slow.load());   // the upload's checkpoint at the full log ran
		CHECK_TRUE(full.get());
		CHECK_GT(group->checkpointed.load(), through);
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// The journal's directory holds its own files only (J1): an index path at or inside it is refused before anything
// is created.
void test_an_index_inside_the_journal_is_refused() {
	namespace fs = std::filesystem;
	const auto journal = fresh("journal_inside");
	fs::remove_all(journal + ".strays");
	const auto listing = [&] {
		std::set<std::string> names;
		for (const auto& entry : fs::directory_iterator(journal)) {
			names.insert(entry.path().filename().string());
		}
		return names;
	};
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		const auto before = listing();
		for (const auto& inside : {journal, journal + "/groups-abc-000000001/x", journal + "/layout/x", journal + "/x/../y"}) {
			CHECK(error_kind([&] { pin(pool, inside); }) == engine::errc::invalid);
		}
		CHECK(listing() == before);
		const auto sibling = fresh("journal_insidex");   // a name that starts like the journal's is an index
		Shard shard(pin(pool, sibling), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".strays");
}

// An index with a stored blob, committed and closed: the path of its blob volume and the blob.
std::pair<std::string, std::string> blob_index(const std::string& journal, const std::string& path) {
	const auto blob = noise(300 * 1024, 4);
	cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
	DatabasePool pool(control_loop(), 8);
	pool.set_groups(journal_host);
	Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
	Data data;
	data.update(ct_type_t("application/octet-stream"), -1, 0, 0, blob);
	data.flush();
	auto doc = make("Kb", "");
	doc.set_data(data.serialize());
	engine::sync_wait(shard.replace_document_term("Kb", std::move(doc)));
	engine::sync_wait(shard.add_document(make("Kj", "j")));
	CHECK_TRUE(engine::sync_wait(shard.commit()));
	return {path + "/strata/app.vol-1", blob};
}

std::string file_bytes(const std::string& name) {
	std::ifstream in(name, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), {});
}

// An index whose group the journal lost (J2): its open refuses, naming the missing journal group, and deletes and
// writes nothing; with the journal back, the index opens and its blob reads back.
void test_an_index_without_its_journal_refuses_and_keeps_its_volumes() {
	Watchdog watchdog("an index without its journal", 120s);
	namespace fs = std::filesystem;
	const auto journal = fresh("journal_lost");
	const auto path = fresh("group_lost");
	fs::remove_all(journal + ".aside");
	const auto [volume, blob] = blob_index(journal, path);
	const auto bytes = file_bytes(volume);
	CHECK_GT(bytes.size(), 0u);
	fs::rename(journal, journal + ".aside");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		for (int attempt = 0; attempt < 2; ++attempt) {
			const auto [kind, why] = error_of([&] { pin(pool, path); });
			CHECK(kind == engine::errc::corrupt);
			CHECK_NE(why.find("holds no group"), std::string::npos);
		}
		CHECK(file_bytes(volume) == bytes);
	}
	fs::remove_all(journal);
	fs::rename(journal + ".aside", journal);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		const auto [type, read] = stored_blob(shard, 1, "application/octet-stream");
		CHECK(read == blob);
	}
	fs::remove_all(journal);
	fs::remove_all(path);
}

// A blob volume shorter than its bundle names (D1): the open closes the damaged group on its loop and refuses, each
// time, naming the damage; nothing aborts, and the pool ends.
void test_a_damaged_volume_refuses_its_index() {
	Watchdog watchdog("a damaged volume", 120s);
	namespace fs = std::filesystem;
	const auto journal = fresh("journal_damaged");
	const auto path = fresh("group_damaged");
	const auto [volume, blob] = blob_index(journal, path);
	fs::resize_file(volume, fs::file_size(volume) / 2);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		for (int attempt = 0; attempt < 2; ++attempt) {
			const auto [kind, why] = error_of([&] { pin(pool, path); });
			CHECK(kind == engine::errc::corrupt);
			CHECK_NE(why.find("a file shorter than the bundle names: vol-1"), std::string::npos);
		}
	}
	fs::remove_all(journal);
	fs::remove_all(path);
}

// Checkpoints that overlap (a COMMIT's, a writer's, the pressure one) cut the log's count once (N9): rounds of writes
// each followed by two checkpoints at once leave the count at most what was placed since, never wrapped.
void test_overlapping_checkpoints_cut_the_log_count_once() {
	Watchdog watchdog("overlapping checkpoints", 120s);
	const auto journal = fresh("journal_overlap");
	const auto path = fresh("group_overlap");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin(pool, path);
		Shard shard = use(entry, WRITE);
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		for (int round = 0; round < 8; ++round) {
			for (int i = 0; i < 4; ++i) {
				engine::sync_wait(shard.add_document(make("Ko" + std::to_string(round) + "_" + std::to_string(i), std::string(4096, 'o'))));
			}
			CHECK_GT(group->log_bytes(), 0u);
			std::thread other([&] { engine::sync_wait(checkpoint(*group)); });
			engine::sync_wait(checkpoint(*group));
			other.join();
			CHECK_EQ(group->log_bytes(), 0u);
			CHECK_EQ(group->log_entries(), 0u);
		}
	}
	std::filesystem::remove_all(journal);
	std::filesystem::remove_all(path);
}

// A refusal that passes with time is a 503 (errc::busy); any other consensus refusal (an entry too large, a duplicate
// request) is a proposer's bug, a 500 (N11).
void test_only_a_passing_refusal_is_busy() {
	using R = kronuz::consensus::RejectReason;
	for (const auto reason : {R::LogFull, R::Busy, R::NotLeader, R::NotReady}) {
		CHECK(refusal_kind(reason) == engine::errc::busy);
	}
	for (const auto reason : {R::TooLarge, R::DuplicateRequest, R::InvalidCheckpoint, R::InvalidRepair, R::LeaderMustTransfer, R::InvalidMembership, R::InvalidTarget, R::Current}) {
		CHECK(refusal_kind(reason) == engine::errc::internal);
	}
}

// Every file under `root` and its bytes, by path.
std::map<std::string, std::string> tree_of(const std::string& root) {
	std::map<std::string, std::string> out;
	for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
		out[entry.path().string()] = entry.is_regular_file() ? file_bytes(entry.path().string()) : std::string("<dir>");
	}
	return out;
}

// Another spelling of the journal's directory (J1b): a symlink to it, and on a case-folding volume (APFS) its name in
// another case, is refused with a create and without, before anything is made inside it; a name outside opens.
void test_another_spelling_of_the_journal_is_refused() {
	namespace fs = std::filesystem;
	const auto journal = fresh("journal_spelling");
	const auto alias = fresh("journal_alias");
	fs::remove(alias);
	std::vector<std::string> spellings{alias, alias + "/x", alias + "/sub/x", alias + "/layout/x"};
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		fs::create_directory_symlink(fs::absolute(journal), alias);
		std::string upper = journal;
		std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
		const bool folds = fs::exists(upper);
		if (folds) {
			for (const auto& spelling : {upper, upper + "/x", upper + "/SUB/x", "./" + upper + "/x"}) {
				spellings.push_back(spelling);
			}
		}
		std::fprintf(stderr, "  the volume %s case\n", folds ? "folds" : "keeps");
		const auto before = tree_of(journal);
		for (const auto& spelling : spellings) {
			const auto [created, why] = error_of([&] { pin(pool, spelling); });
			CHECK(created == engine::errc::invalid);
			CHECK_NE(why.find("another spelling"), std::string::npos);
			CHECK(error_kind([&] { pin(pool, spelling, DB_OPEN); }) == engine::errc::invalid);
		}
		CHECK(tree_of(journal) == before);
		const auto outside = fresh("journal_spelling_outside");
		{
			Shard shard(pin(pool, outside), WRITE, {}, cluster::unrequested);
			engine::sync_wait(shard.add_document(make("Ka", "a")));
			CHECK_TRUE(engine::sync_wait(shard.commit()));
		}
		CHECK(error_kind([&] { pin(pool, fresh("journal_spelling_absent"), DB_OPEN); }) == engine::errc::not_found);
		fs::remove_all(outside);
	}
	fs::remove(alias);
	fs::remove_all(journal);
}

// An index older than its journal (P_H below the log's base P_b: its directory put back from a copy taken before a
// later commit): consensus's recover gate refuses the open with strata's head, naming it, each time; every file of
// the index stays as it was.
void test_an_index_older_than_its_journal_refuses() {
	Watchdog watchdog("an index older than its journal", 120s);
	namespace fs = std::filesystem;
	const auto journal = fresh("journal_older_index");
	const auto path = fresh("group_older_index");
	fs::remove_all(path + ".old");
	(void)blob_index(journal, path);
	fs::copy(path, path + ".old", fs::copy_options::recursive);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		Shard shard(pin(pool, path), WRITE, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Kj2", "j2")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
	}
	fs::remove_all(path);
	fs::rename(path + ".old", path);
	const auto before = tree_of(path);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		for (int attempt = 0; attempt < 2; ++attempt) {
			const auto [kind, why] = error_of([&] { pin(pool, path); });
			CHECK(kind == engine::errc::corrupt);
			CHECK_NE(why.find("is below the recovered log's base"), std::string::npos);
			CHECK_NE(why.find("the index is older than the journal"), std::string::npos);
		}
	}
	CHECK(tree_of(path) == before);
	fs::remove_all(journal);
	fs::remove_all(path);
}


// clean-close (docs/mechanisms/clean-close.md): a node whose indexes are on faultfs and whose journal host stops only
// when asked, so a test reads what the shutdown's closes (Stop 3) write apart from what the host's stop commits.
struct ClosingNode {
	kronuz::faultlab::filesystem& fs;
	std::string journal;
	cluster::Groups host;
	std::optional<DatabasePool> pool;

	ClosingNode(kronuz::faultlab::filesystem& fs_, const std::string& journal_) : fs(fs_), journal(journal_), host(journal_, 1, engine::strata::posix_io_options()) {
		pool.emplace(control_loop(), 64);   // above every test's index count: no close before the shutdown's
		pool->set_groups(host);
		pool->set_index_io([this](const std::string& path) -> std::unique_ptr<kronuz::journal::IO> {
			std::filesystem::create_directories(path);
			// One faultfs directory per index: each index holds its own owner lock there.
			const auto name = std::filesystem::path(path).lexically_normal().filename().string();
			try {
				fs.make_directory(name);
			} catch (const std::system_error&) {   // EEXIST: an earlier open made it
			}
			return std::make_unique<kronuz::faultlab::io>(fs, name);
		});
	}
	~ClosingNode() {
		if (pool) {
			pool->finish();
			(void)pool->join();
		}
	}

	// What the shutdown's closes wrote: the indexes' syncs and mutations, and whether a journal file changed.
	struct Written {
		std::uint64_t syncs = 0, mutations = 0;
		bool journal = false;
	};
	Written close_all() {
		const auto syncs = fs.syncs(), mutations = fs.mutations();
		const auto before = tree_of(journal);
		pool->finish();
		CHECK_TRUE(pool->join());
		Written w{fs.syncs() - syncs, fs.mutations() - mutations, tree_of(journal) != before};
		pool.reset();
		return w;
	}
};

// A1: a clean shard's close writes nothing, neither to its index nor to the journal; its table record is staged, and
// the host's stop commits every staged one. Clean: written and committed in this host, reopened in a new host and
// only read, and created and never written.
void test_a_clean_close_writes_nothing() {
	Watchdog watchdog("a clean close writes nothing", 120s);
	kronuz::faultlab::filesystem fs;
	const auto journal = fresh("clean_journal");
	const auto written = fresh("clean_written");
	const auto empty = fresh("clean_empty");
	const auto nothing = [](const ClosingNode::Written& w) {
		CHECK_EQ(w.syncs, 0u);
		CHECK_EQ(w.mutations, 0u);
		CHECK_FALSE(w.journal);
	};
	{
		ClosingNode node(fs, journal);
		{
			Shard shard(pin(*node.pool, written, LOGGED), LOGGED, {}, cluster::unrequested);
			engine::sync_wait(shard.add_document(make("Ka", "a")));
			CHECK_TRUE(engine::sync_wait(shard.commit()));
		}
		{
			Shard shard(pin(*node.pool, empty, LOGGED), LOGGED, {}, cluster::unrequested);
		}
		nothing(node.close_all());
		CHECK_EQ(node.host.stop(), 2u);
	}
	for (int round = 0; round < 2; ++round) {   // a new host each round: each open elects, lazily
		ClosingNode node(fs, journal);
		{
			Shard shard(pin(*node.pool, written, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
			CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
		}
		{
			Shard shard(pin(*node.pool, empty, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
		}
		nothing(node.close_all());
		CHECK_EQ(node.host.stop(), 2u);
	}
}

// A1 at Stop 3's scale: 32 shards reopened in a new host and read close with no write, and one stop commits them all.
void test_many_clean_closes_write_nothing() {
	Watchdog watchdog("many clean closes write nothing", 300s);
	constexpr int N = 32;
	kronuz::faultlab::filesystem fs;
	const auto journal = fresh("clean_many_journal");
	std::vector<std::string> paths;
	for (int i = 0; i < N; ++i) {
		paths.push_back(fresh(("clean_many_" + std::to_string(i)).c_str()));
	}
	{
		ClosingNode node(fs, journal);
		for (int i = 0; i < N; i += 2) {   // half written, half never
			Shard shard(pin(*node.pool, paths[i], LOGGED), LOGGED, {}, cluster::unrequested);
			engine::sync_wait(shard.add_document(make("Ka", "a")));
			CHECK_TRUE(engine::sync_wait(shard.commit()));
		}
		for (int i = 1; i < N; i += 2) {
			Shard shard(pin(*node.pool, paths[i], LOGGED), LOGGED, {}, cluster::unrequested);
		}
		const auto w = node.close_all();
		CHECK_EQ(w.syncs, 0u);
		CHECK_FALSE(w.journal);
		CHECK_EQ(node.host.stop(), std::size_t(N));
	}
	ClosingNode node(fs, journal);
	for (int i = 0; i < N; ++i) {
		Shard shard(pin(*node.pool, paths[i], DB_OPEN), DB_OPEN, {}, cluster::unrequested);
		if (i % 2 == 0) {
			CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
		}
	}
	const auto w = node.close_all();
	CHECK_EQ(w.syncs, 0u);
	CHECK_EQ(w.mutations, 0u);
	CHECK_FALSE(w.journal);
	CHECK_EQ(node.host.stop(), std::size_t(N));
}

// A2: each kind of state a close must not lose, written and not committed when the shutdown closes the shard.
enum class Pending { add, replace, erase, metadata, ack_none };

const char* pending_name(Pending kind) {
	switch (kind) {
		case Pending::add: return "add";
		case Pending::replace: return "replace";
		case Pending::erase: return "erase";
		case Pending::metadata: return "metadata";   // a schema or a setting is a metadata write
		case Pending::ack_none: return "ack_none";
	}
	return "?";
}

// In a child: dirty_close, then killed. Writes "<published> <failures>" to `result`: whether the close published a
// bundle into the journal, and the child's failed checks.
// Seeds two committed documents, writes `kind` without a commit, closes (Stop 3), then, with `stop_host`, stops the
// host (its staged records committed). Returns whether the close published a bundle into the journal.
bool dirty_close(cluster::Groups& host, const std::string& journal, const std::string& path, Pending kind, bool stop_host) {
	auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
	pool->set_groups(host);
	{
		Shard shard(pin(*pool, path, LOGGED), LOGGED, {}, cluster::unrequested);
		engine::sync_wait(shard.add_document(make("Ka", "a")));
		engine::sync_wait(shard.add_document(make("Kb", "b")));
		CHECK_TRUE(engine::sync_wait(shard.commit()));
	}
	{
		auto entry = pin(*pool, path, LOGGED);
		Shard shard = use(entry, kind == Pending::ack_none ? (LOGGED | DB_ACK_NONE) : LOGGED);
		switch (kind) {
			case Pending::add:
			case Pending::ack_none:
				engine::sync_wait(shard.add_document(make("Kc", "c")));
				break;
			case Pending::replace:
				engine::sync_wait(shard.replace_document(1, make("Ka", "a2")));
				break;
			case Pending::erase:
				engine::sync_wait(shard.delete_document(2));
				break;
			case Pending::metadata:
				engine::sync_wait(shard.set_metadata("clean-close", "kept"));
				break;
		}
	}
	const auto before = tree_of(journal);
	pool->finish();
	CHECK_TRUE(pool->join());
	const bool published = tree_of(journal) != before;
	if (stop_host) {
		pool.reset();
		host.stop();
	}
	return published;
}

[[noreturn]] void dirty_close_then_kill(const std::string& journal, const std::string& path, Pending kind, bool stop_host, const std::string& result) {
	::alarm(60);
	const int inherited = testh::failures;   // the parent's, at the fork
	cluster::Groups host(journal, 1, engine::strata::posix_io_options());
	const bool published = dirty_close(host, journal, path, kind, stop_host);
	{
		std::ofstream out(result);
		out << int(published) << ' ' << testh::failures - inherited << '\n';
	}
	std::fflush(nullptr);
	::raise(SIGKILL);   // right after the close (and the stop) returned: nothing else runs
	std::abort();
}

// A2: every kind of uncommitted state makes the close commit (it publishes a bundle), and a kill -9 right after the
// close returns, before or after the host's stop commits the staged table record, reopens with that state.
// No Watchdog, and one dirty_close in the parent first: a child that initializes an objc class its multi-threaded
// parent never did trips macOS's fork check. The child's alarm bounds it.
void test_a_dirty_close_keeps_its_state_through_a_kill() {
	{
		const auto journal = fresh("dirty_warm_journal");
		const auto path = fresh("dirty_warm_index");
		{
			cluster::Groups host(journal, 1, engine::strata::posix_io_options());
			CHECK_TRUE(dirty_close(host, journal, path, Pending::add, true));
		}
		std::filesystem::remove_all(journal);
		std::filesystem::remove_all(path);
	}
	for (const auto kind : {Pending::add, Pending::replace, Pending::erase, Pending::metadata, Pending::ack_none}) {
		for (const bool stop_host : {false, true}) {
			const auto journal = fresh("dirty_journal");
			const auto path = fresh("dirty_index");
			const auto result = fresh("dirty_result");
			std::fflush(nullptr);
			const pid_t pid = ::fork();
			if (pid == 0) {
				dirty_close_then_kill(journal, path, kind, stop_host, result);
			}
			int status = 0;
			::waitpid(pid, &status, 0);
			std::fprintf(stderr, "  %s, %s\n", pending_name(kind), stop_host ? "host stopped" : "staged");
			CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
			int published = -1, failures = -1;
			{
				std::ifstream in(result);
				in >> published >> failures;
			}
			CHECK_EQ(published, 1);
			CHECK_EQ(failures, 0);
			{
				cluster::Groups host(journal, 1, engine::strata::posix_io_options());
				DatabasePool pool(control_loop(), 8);
				pool.set_groups(host);
				auto entry = pin(pool, path, LOGGED);
				Shard shard = use(entry, LOGGED);
				switch (kind) {
					case Pending::add:
					case Pending::ack_none:
						CHECK_EQ(engine::sync_wait(shard.get_view(3))->data(), "c");
						CHECK_EQ(engine::sync_wait(shard.written_load()).first, 3u);
						break;
					case Pending::replace:
						CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a2");
						break;
					case Pending::erase:
						CHECK(error_kind([&] { (void)engine::sync_wait(shard.get_view(2)); }) == engine::errc::doc_not_found);
						CHECK_EQ(engine::sync_wait(shard.written_load()).first, 1u);
						break;
					case Pending::metadata:
						CHECK_EQ(engine::sync_wait(shard.get_metadata("clean-close")), "kept");
						break;
				}
			}
			std::filesystem::remove_all(journal);
			std::filesystem::remove_all(path);
			std::filesystem::remove(result);
		}
	}
}

// A2, the staged window (review F3): a shard closed by a finishing pool and reopened on the same host by another pool
// before the host stopped withdraws its staged record; a write acknowledged after the reopen survives a kill -9,
// with no close after it, and with that pool's close and the host's stop.
void test_a_reopen_after_a_staged_close_keeps_its_write() {   // no Watchdog, as above
	for (const bool closed_again : {false, true}) {
		const auto journal = fresh("staged_journal");
		const auto path = fresh("staged_index");
		std::fflush(nullptr);
		const pid_t pid = ::fork();
		if (pid == 0) {
			::alarm(60);
			const int inherited = testh::failures;   // the parent's, at the fork
			cluster::Groups host(journal, 1, engine::strata::posix_io_options());
			{
				DatabasePool pool(control_loop(), 8);
				pool.set_groups(host);
				{
					Shard shard(pin(pool, path, LOGGED), LOGGED, {}, cluster::unrequested);
					engine::sync_wait(shard.add_document(make("Ka", "a")));
					CHECK_TRUE(engine::sync_wait(shard.commit()));
				}
				pool.finish();
				CHECK_TRUE(pool.join());   // its record staged
			}
			auto pool = std::make_unique<DatabasePool>(control_loop(), 8);
			pool->set_groups(host);
			{
				Shard shard(pin(*pool, path, LOGGED), LOGGED, {}, cluster::unrequested);
				engine::sync_wait(shard.add_document(make("Kc", "c")));   // acknowledged, not committed
			}
			if (closed_again) {
				pool->finish();
				CHECK_TRUE(pool->join());
				pool.reset();
				host.stop();
			}
			std::fflush(nullptr);
			if (testh::failures != inherited) {
				std::_Exit(1);
			}
			::raise(SIGKILL);
			std::abort();
		}
		int status = 0;
		::waitpid(pid, &status, 0);
		std::fprintf(stderr, "  %s\n", closed_again ? "closed again, host stopped" : "killed with the reopened shard open");
		CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
		{
			cluster::Groups host(journal, 1, engine::strata::posix_io_options());
			DatabasePool pool(control_loop(), 8);
			pool.set_groups(host);
			auto entry = pin(pool, path, LOGGED);
			Shard shard = use(entry, LOGGED);
			CHECK_EQ(engine::sync_wait(shard.get_view(1))->data(), "a");
			CHECK_EQ(engine::sync_wait(shard.get_view(2))->data(), "c");
		}
		std::filesystem::remove_all(journal);
		std::filesystem::remove_all(path);
	}
}

int main(int argc, char** argv) {
	struct Case { const char* name; void (*fn)(); };
	const Case cases[] = {
		{"test_smoke", test_smoke},
		{"test_opening_never_waits_on_a_thread", test_opening_never_waits_on_a_thread},
		{"test_concurrent_opens_are_one_flight", test_concurrent_opens_are_one_flight},
		{"test_every_operation_takes_the_turn", test_every_operation_takes_the_turn},
		{"test_a_read_with_nothing_to_refresh_takes_no_turn", test_a_read_with_nothing_to_refresh_takes_no_turn},
		{"test_the_autocommit_task_takes_the_turn", test_the_autocommit_task_takes_the_turn},
		{"test_a_turn_wait_times_out_with_busy", test_a_turn_wait_times_out_with_busy},
		{"test_a_turn_wait_ends_by_the_request_deadline", test_a_turn_wait_ends_by_the_request_deadline},
		{"test_a_group_catch_up_ends_at_the_request_token", test_a_group_catch_up_ends_at_the_request_token},
		{"test_a_task_holds_one_turn_at_most", test_a_task_holds_one_turn_at_most},
		{"test_a_commit_joins_the_one_in_flight", test_a_commit_joins_the_one_in_flight},
		{"test_a_joined_commit_ends_by_the_request_deadline", test_a_joined_commit_ends_by_the_request_deadline},
		{"test_a_commit_not_covered_does_not_share_the_outcome", test_a_commit_not_covered_does_not_share_the_outcome},
		{"test_a_failed_commit_reaches_only_the_joined_waiters", test_a_failed_commit_reaches_only_the_joined_waiters},
		{"test_owed_flushes_do_not_reorder_writers", test_owed_flushes_do_not_reorder_writers},
		{"test_blob_io_runs_in_chores", test_blob_io_runs_in_chores},
		{"test_a_stored_blob_needs_the_group", test_a_stored_blob_needs_the_group},
				{"test_a_held_search_delays_no_refresh_or_commit", test_a_held_search_delays_no_refresh_or_commit},
		{"test_readers_cap", test_readers_cap},
		{"test_readers_cap_is_per_index", test_readers_cap_is_per_index},
		{"test_a_search_over_more_indexes_than_records_is_served", test_a_search_over_more_indexes_than_records_is_served},
		{"test_search_fanout_limit", test_search_fanout_limit},
		{"test_a_commit_that_times_out_leaves_the_write_standing", test_a_commit_that_times_out_leaves_the_write_standing},
		{"test_a_finishing_pool_serves_an_open_index", test_a_finishing_pool_serves_an_open_index},
		{"test_the_integrity_check_takes_the_turn", test_the_integrity_check_takes_the_turn},
		{"test_a_chore_needs_a_scheduler", test_a_chore_needs_a_scheduler},
		{"test_a_chore_resumes_its_awaiter_with_post", test_a_chore_resumes_its_awaiter_with_post},
		{"test_a_registry_that_ends_with_work_outstanding_aborts", test_a_registry_that_ends_with_work_outstanding_aborts},
		{"test_a_chore_is_over_when_its_task_resumes", test_a_chore_is_over_when_its_task_resumes},
		{"test_a_create_pin_passes_a_missing_index", test_a_create_pin_passes_a_missing_index},
		{"test_a_pin_keeps_its_index_open", test_a_pin_keeps_its_index_open},
		{"test_a_chore_pin_is_resident", test_a_chore_pin_is_resident},
		{"test_flush_commits_every_index", test_flush_commits_every_index},
		{"test_the_shutdown_commits_through_the_entry", test_the_shutdown_commits_through_the_entry},
		{"test_a_resident_commit_on_an_owed_index_lets_it_close", test_a_resident_commit_on_an_owed_index_lets_it_close},
		{"test_join_waits_for_every_pin", test_join_waits_for_every_pin},
		{"test_a_failed_use_hands_its_pin_back", test_a_failed_use_hands_its_pin_back},
		{"test_a_repin_after_a_reopen_is_not_a_use", test_a_repin_after_a_reopen_is_not_a_use},
		{"test_a_cold_pin_reads_what_the_log_replays", test_a_cold_pin_reads_what_the_log_replays},
		{"test_a_fenced_index_is_replaced_and_replays_its_log", test_a_fenced_index_is_replaced_and_replays_its_log},
		{"test_the_id_counter_persists_replays_and_advances", test_the_id_counter_persists_replays_and_advances},
		{"test_the_turns_end_publishes_a_finished_merge", test_the_turns_end_publishes_a_finished_merge},
		{"test_the_commit_chore_commits_nothing_when_nothing_was_applied", test_the_commit_chore_commits_nothing_when_nothing_was_applied},
		{"test_the_pool_waits_for_a_pin_released_during_its_end", test_the_pool_waits_for_a_pin_released_during_its_end},
		{"test_a_root_destroyed_while_it_waits_for_a_pin_releases_it", test_a_root_destroyed_while_it_waits_for_a_pin_releases_it},
		{"test_a_delivery_never_posts_to_a_torn_down_scheduler", test_a_delivery_never_posts_to_a_torn_down_scheduler},
		{"test_a_destroyed_root_that_held_a_pin_lets_the_pool_join", test_a_destroyed_root_that_held_a_pin_lets_the_pool_join},
		{"test_a_cancelled_pin_stops_waiting", test_a_cancelled_pin_stops_waiting},
		{"test_a_cancelled_flush_stops_waiting_for_a_held_turn", test_a_cancelled_flush_stops_waiting_for_a_held_turn},
		{"test_a_detached_task_may_block_once_the_control_is_gone", test_a_detached_task_may_block_once_the_control_is_gone},
		{"test_registration_skips_an_index_being_deleted", test_registration_skips_an_index_being_deleted},
		{"test_an_open_founds_only_what_the_record_names", test_an_open_founds_only_what_the_record_names},
		{"test_a_create_pin_ends_by_its_deadline_while_the_open_is_held", test_a_create_pin_ends_by_its_deadline_while_the_open_is_held},
		{"test_a_delete_first_pin_ends_by_its_deadline_and_drops_nothing", test_a_delete_first_pin_ends_by_its_deadline_and_drops_nothing},
		{"test_the_autocommit_comes_back_while_a_merge_is_pending", test_the_autocommit_comes_back_while_a_merge_is_pending},
		{"test_a_busy_autocommit_comes_back", test_a_busy_autocommit_comes_back},
		{"test_the_sweep_closes_only_an_unpinned_index", test_the_sweep_closes_only_an_unpinned_index},
		{"test_the_shutdown_commits_an_uncommitted_write", test_the_shutdown_commits_an_uncommitted_write},
		{"test_the_sweeps_close_syncs_a_merges_output", test_the_sweeps_close_syncs_a_merges_output},
		{"test_a_groups_merge_output_syncs_through_its_checkpoint", test_a_groups_merge_output_syncs_through_its_checkpoint},
		{"test_a_write_to_a_demoted_index_applies_after_one_promote", test_a_write_to_a_demoted_index_applies_after_one_promote},
		{"test_a_third_owed_answer_is_internal", test_a_third_owed_answer_is_internal},
		{"test_soft_open_is_at_most_the_descriptor_cap", test_soft_open_is_at_most_the_descriptor_cap},
		{"test_the_hostless_path_and_the_catalog_never_share_an_index", test_the_hostless_path_and_the_catalog_never_share_an_index},
		{"test_the_sweep_erases_a_missing_index_negative_entries", test_the_sweep_erases_a_missing_index_negative_entries},
		{"test_an_index_is_a_lone_voter_group", test_an_index_is_a_lone_voter_group},
		{"test_an_acknowledged_write_survives_a_kill", test_an_acknowledged_write_survives_a_kill},
		{"test_a_lone_voter_reads_its_writes", test_a_lone_voter_reads_its_writes},
		{"test_a_refresh_in_flight_leaves_the_shard_dirty", test_a_refresh_in_flight_leaves_the_shard_dirty},
		{"test_stored_blobs_survive_a_kill", test_stored_blobs_survive_a_kill},
		{"test_a_restore_slice_is_batch_commands", test_a_restore_slice_is_batch_commands},
		{"test_a_commit_is_the_groups_checkpoint", test_a_commit_is_the_groups_checkpoint},
		{"test_the_id_counter_is_in_the_log", test_the_id_counter_is_in_the_log},
		{"test_a_reopen_aborts_an_upload_left_open", test_a_reopen_aborts_an_upload_left_open},
		{"test_an_aborted_upload_frees_its_volume_at_the_next_writes_checkpoint", test_an_aborted_upload_frees_its_volume_at_the_next_writes_checkpoint},
		{"test_the_catalogs_commit_keeps_a_freed_volume_owed", test_the_catalogs_commit_keeps_a_freed_volume_owed},
		{"test_an_idle_shards_retired_volume_goes_at_its_reopen", test_an_idle_shards_retired_volume_goes_at_its_reopen},
		{"test_a_groups_catalog_commit_schedules_commit_group", test_a_groups_catalog_commit_schedules_commit_group},
		{"test_concurrent_uploads_into_one_shard_all_stream", test_concurrent_uploads_into_one_shard_all_stream},
		{"test_a_full_log_waiter_fails_when_its_group_closes", test_a_full_log_waiter_fails_when_its_group_closes},
		{"test_closes_past_the_workers_end", test_closes_past_the_workers_end},
		{"test_a_log_past_its_bound_checkpoints_instead_of_refusing", test_a_log_past_its_bound_checkpoints_instead_of_refusing},
		{"test_a_checkpoint_holds_the_turn", test_a_checkpoint_holds_the_turn},
		{"test_an_index_inside_the_journal_is_refused", test_an_index_inside_the_journal_is_refused},
		{"test_an_index_without_its_journal_refuses_and_keeps_its_volumes", test_an_index_without_its_journal_refuses_and_keeps_its_volumes},
		{"test_a_damaged_volume_refuses_its_index", test_a_damaged_volume_refuses_its_index},
		{"test_another_spelling_of_the_journal_is_refused", test_another_spelling_of_the_journal_is_refused},
		{"test_a_group_index_is_used_on_its_chore", test_a_group_index_is_used_on_its_chore},
		{"test_a_group_chore_may_wait_for_work", test_a_group_chore_may_wait_for_work},
		{"test_a_leaders_written_reads_run_in_its_turn", test_a_leaders_written_reads_run_in_its_turn},
		{"test_overlapping_checkpoints_cut_the_log_count_once", test_overlapping_checkpoints_cut_the_log_count_once},
		{"test_only_a_passing_refusal_is_busy", test_only_a_passing_refusal_is_busy},
		{"test_an_index_older_than_its_journal_refuses", test_an_index_older_than_its_journal_refuses},
		{"test_a_clean_close_writes_nothing", test_a_clean_close_writes_nothing},
		{"test_many_clean_closes_write_nothing", test_many_clean_closes_write_nothing},
		{"test_a_dirty_close_keeps_its_state_through_a_kill", test_a_dirty_close_keeps_its_state_through_a_kill},
		{"test_a_reopen_after_a_staged_close_keeps_its_write", test_a_reopen_after_a_staged_close_keeps_its_write},
	};
	for (const auto& c : cases) {
		if (argc > 1 && std::string(c.name).find(argv[1]) == std::string::npos) {
			continue;  // a name filter, for running one test
		}
		const int before = testh::failures;
		try {
			c.fn();
		} catch (const engine::Error& error) {
			std::fprintf(stderr, "  FAIL %s: threw engine::Error %s: %s\n", c.name, engine::to_string(error.kind), error.description().c_str());
			++testh::failures;
		} catch (const std::exception& exc) {
			std::fprintf(stderr, "  FAIL %s: threw %s\n", c.name, exc.what());
			++testh::failures;
		}
		std::fprintf(stderr, "%s %s\n", testh::failures == before ? "ok  " : "FAIL", c.name);
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
