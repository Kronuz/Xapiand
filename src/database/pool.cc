/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 * Copyright (c) 2015-2019 Dubalu LLC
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

#include "database/pool.h"
#include "database/replica_list.h"           // for ReplicaList

#include <algorithm>              // for std::find, std::move
#include <cassert>                // for assert
#include <cerrno>                 // for errno, EXDEV, ENOTEMPTY
#include <charconv>               // for std::from_chars
#include <limits>                 // for std::numeric_limits
#include <chrono>                 // for std::chrono::milliseconds
#include <condition_variable>     // for std::condition_variable
#include <cstdlib>                // for std::getenv, std::strtoull
#include <coroutine>              // for std::suspend_never
#include <filesystem>             // for std::filesystem
#include <functional>             // for std::hash
#include <iterator>               // for std::make_move_iterator
#include <optional>               // for std::optional
#include <set>                    // for std::multiset
#include <system_error>           // for std::system_error
#include <thread>                 // for std::this_thread
#include <unordered_map>          // for std::unordered_map
#include <utility>                // for std::exchange, std::pair
#include <vector>                 // for std::vector

#include <sys/stat.h>             // for stat, dev_t, ino_t
#include <unistd.h>               // for rmdir

#include "at_end.h"               // for at_end::assert_none
#include "database/flags.h"       // for readable_flags
#include "database/index_delete.h" // for index_delete::intents, index_delete::finish
#include "database/shard.h"       // for Shard
#include "cluster/deadline.h"     // for cluster::WaitBound, cluster::unrequested
#include "cluster/groups.h"       // for cluster::Groups
#include "database/shard_group.h" // for GroupMarker, write_marker
#include "database/utils.h"       // for unsharded_path
#include "completion/posix.h"     // for kronuz::journal::PosixIO
#include "engine/strata/io_options.h"  // for engine::strata::posix_io_options
#include "engine/error.h"         // for engine::Error, engine::errc
#include "engine/host.h"          // for engine::Host, engine::BlockingScheduler
#include "engine/host_asio.h"     // for engine::AsioHost
#include "engine/strata/shard.h"  // for engine::strata::index_options, engine::strata::new_uuid
#include "engine/sync.h"          // for engine::check_may_block, engine::sync_wait
#include "index_path.h"           // for index_path::reserved
#include "log.h"                  // for L_CALL
#include "random.hh"               // for random_int
#include "reactor.h"              // for reactor::inside_run
#include "repr.hh"                 // for repr
#include "xapiand_strings.hh"      // for strings::format
#include "strata/core/counted_io.hh"          // for strata::counted_io
#include "strata/core/work_pool_executor.hh"  // for strata::work_pool_executor
#include "task.hh"                // for task::current
#include "work_pool.hh"           // for WorkPool, WorkGroup, WorkItem
#include "xapiand_exception.h"    // for THROW, Error, MSG_Error, Exception, DocNot...


// #undef L_DEBUG
// #define L_DEBUG L_GREY
// #undef L_CALL
// #define L_CALL L_STACKED_DIM_GREY
// #undef L_DATABASE
// #define L_DATABASE L_SLATE_BLUE


/*
 *  ___           _             ____ _
 * |_ _|_ __   __| | _____  __ / ___| |__   ___  _ __ ___  ___
 *  | || '_ \ / _` |/ _ \ \/ /| |   | '_ \ / _ \| '__/ _ \/ __|
 *  | || | | | (_| |  __/>  < | |___| | | | (_) | | |  __/\__ \.
 * |___|_| |_|\__,_|\___/_/\_\ \____|_| |_|\___/|_|  \___||___/
 */

namespace {

// Whether a `pending` entry is a found's: its marker (L2's bytes) is a founder's. A joiner's is installed, not woken.
bool
founded(const ReplicaList::Entry& entry)
{
	try {
		return !entry.marker.empty() && decode_marker(entry.marker).role == GroupMarker::Role::founder;
	} catch (const std::exception&) {
		return false;
	}
}


// One chore: an item of the index's group that runs `fn` on a worker and resumes the awaiting task
// through the scheduler it suspended on. It lives in the awaiting frame, which the resume keeps
// alive; nothing touches it after the resume. `awaited` counts the chores not yet handed back to their
// awaiter: a chore is over for its owner when the task resumes, which can be before the worker leaves it.
struct ChoreAwaiter final : WorkItem {
	WorkGroup& group;
	std::atomic<std::size_t>& awaited;
	std::function<void()> fn;
	std::exception_ptr error;
	std::coroutine_handle<> handle;
	task::scheduler_ref sched;

	ChoreAwaiter(WorkGroup& group_, std::atomic<std::size_t>& awaited_, engine::ChoreClass chore_class, std::function<void()> fn_) : group(group_), awaited(awaited_), fn(std::move(fn_)) {
		run = &ChoreAwaiter::invoke;
		switch (chore_class) {
			case engine::ChoreClass::query: cls = WorkClass::query; break;
			case engine::ChoreClass::flush: cls = WorkClass::flush; break;
			case engine::ChoreClass::merge: cls = WorkClass::merge; break;
		}
	}

	bool await_ready() const noexcept { return false; }

	void await_suspend(std::coroutine_handle<> h) {
		handle = h;
		sched = task::current();
		assert(sched && "a chore is awaited by a task that runs on a scheduler");
		awaited.fetch_add(1, std::memory_order_relaxed);
		group.post(*this);  // the chore may finish, and resume h, before this returns
	}

	void await_resume() {
		if (error) {
			std::rethrow_exception(error);
		}
	}

	static void invoke(WorkItem* item) noexcept {
		auto* self = static_cast<ChoreAwaiter*>(item);
		try {
			self->fn();
		} catch (...) {
			self->error = std::current_exception();
		}
		self->resume();
	}

	// A chore its group dropped unrun: the awaiter resumes with task::cancelled.
	void cancel() noexcept {
		error = std::make_exception_ptr(task::cancelled{});
		resume();
	}

	void resume() noexcept {
		const auto h = handle;
		const auto s = sched;
		awaited.fetch_sub(1, std::memory_order_acq_rel);   // the last touch of the owner's state
		if (s) {
			s.post(h);
		} else {
			h.resume();
		}
	}
};

}  // namespace


namespace {

// Whether this thread must not block on database work: it runs a reactor loop, or a task on a scheduler that
// engine::sync_wait does not drive (the stop's drain resumes the control's tasks on the join thread). The rule
// engine::check_may_block enforces, asked without reporting: every site that chooses where to wait reads it here.
bool must_not_block() noexcept
{
	if (reactor::inside_run()) {
		return true;
	}
	return task::current() && dynamic_cast<engine::BlockingScheduler*>(engine::Host::current()) == nullptr;
}


// Destroys a WorkGroup on a worker: ~WorkGroup joins the group, which a thread that must_not_block() must not do.
struct Reap final : WorkItem {
	std::unique_ptr<WorkGroup> group;

	explicit Reap(std::unique_ptr<WorkGroup> group_) : group(std::move(group_)) {
		run = &Reap::invoke;
		cls = WorkClass::flush;
	}

	static void invoke(WorkItem* item) noexcept {
		delete static_cast<Reap*>(item);
	}
};

}  // namespace


namespace {

// Every IndexChores alive, so that a teardown can cancel and drain their groups (IndexChores::cancel_all).
std::mutex chores_mtx;
IndexChores* chores_head = nullptr;

}  // namespace


IndexChores::IndexChores(WorkPool& pool) : pool_(pool), group_(std::make_unique<WorkGroup>(pool))
{
	std::lock_guard<std::mutex> lk(chores_mtx);
	next_ = chores_head;
	if (chores_head != nullptr) { chores_head->prev_ = this; }
	chores_head = this;
}


bool
IndexChores::cancel_all(std::chrono::steady_clock::time_point limit) noexcept
{
	{
		std::lock_guard<std::mutex> lk(chores_mtx);
		for (auto* chores = chores_head; chores != nullptr; chores = chores->next_) {
			if (!chores->group_) {
				continue;
			}
			for (WorkItem* item = chores->group_->cancel(); item != nullptr;) {
				WorkItem* const next = std::exchange(item->next, nullptr);
				assert(item->run == &ChoreAwaiter::invoke && "an index group holds only chores");
				if (item->run == &ChoreAwaiter::invoke) {
					static_cast<ChoreAwaiter*>(item)->cancel();
				}
				item = next;
			}
		}
	}
	// The running chores end on their own; a cancelled one's resume is queued. Polled: it runs once, at exit.
	for (;;) {
		bool idle = true;
		{
			std::lock_guard<std::mutex> lk(chores_mtx);
			for (auto* chores = chores_head; chores != nullptr && idle; chores = chores->next_) {
				idle = !chores->group_ || chores->idle();
			}
		}
		if (idle) {
			return true;
		}
		if (std::chrono::steady_clock::now() >= limit) {
			return false;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
}


bool
IndexChores::idle() noexcept
{
	struct Probe : WorkIdle {
		std::atomic<bool> fired{false};
	} probe;
	probe.fn = [](WorkIdle* node) noexcept { static_cast<Probe*>(node)->fired.store(true, std::memory_order_release); };
	group_->on_idle(probe);   // runs the probe now when the group is idle
	if (probe.fired.load(std::memory_order_acquire)) {
		return true;
	}
	if (group_->cancel_idle(probe)) {
		return false;
	}
	while (!probe.fired.load(std::memory_order_acquire)) {   // it fired between the two calls: the store is next
	}
	return true;
}


IndexChores::~IndexChores()
{
	{
		std::lock_guard<std::mutex> lk(chores_mtx);
		(prev_ != nullptr ? prev_->next_ : chores_head) = next_;
		if (next_ != nullptr) { next_->prev_ = prev_; }
	}

	at_end::assert_none("IndexChores", awaited_.load(std::memory_order_acquire) == 0 ? std::string() : "a chore is queued or running");

	// Every chore has resumed its awaiter, though a worker may still be leaving the last one: joining the
	// group waits for that. Where this thread may block it is done here, elsewhere a worker does it.
	if (group_ && must_not_block()) {
		auto* reap = new Reap(std::move(group_));
		pool_.post(*reap);
	}
}


task::task<void>
IndexChores::run(engine::ChoreClass cls, std::function<void()> fn)
{
	co_await ChoreAwaiter{*group_, awaited_, cls, std::move(fn)};
}


/*
 *  _____
 * |_   _|   _ _ __ _ __
 *   | || | | | '__| '_ \.
 *   | || |_| | |  | | | |
 *   |_| \__,_|_|  |_| |_|
 */

Turn::Turn(task::async_mutex::guard guard, int* held, prospect::index* index) noexcept
	: guard_(std::move(guard)), held_(held), index_(index)
{
}


Turn::Turn(Turn&& other) noexcept
	: guard_(std::move(other.guard_)), held_(std::exchange(other.held_, nullptr)), index_(std::exchange(other.index_, nullptr))
{
}


Turn&
Turn::operator=(Turn&& other) noexcept
{
	if (this != &other) {
		release();
		guard_ = std::move(other.guard_);
		held_ = std::exchange(other.held_, nullptr);
		index_ = std::exchange(other.index_, nullptr);
	}
	return *this;
}


Turn::~Turn()
{
	release();
}


void
Turn::release() noexcept
{
	// The holder checks the index in while it still holds the turn: a check-in is safe only while no thread makes
	// the owner's lease-less reads, which a writer makes under its turn (strata's checkout contract, x-pool D5).
	if (auto* index = std::exchange(index_, nullptr); index && guard_) {
		index->check_in();
		// Under defer_io every map is made under the lease: a turn's apply never maps (x-pool D12).
		assert(index->unleased_maps() == 0 && "an index mapped a record outside its lease");
	}
	if (held_) {
		assert(*held_ > 0);
		--*held_;
		held_ = nullptr;
	}
	guard_.unlock();
}


/*
 *  ____        _        _                    _____           _             _       _
 * |  _ \  __ _| |_ __ _| |__   __ _ ___  ___| ____|_ __   __| |_ __   ___ (_)_ __ | |_
 * | | | |/ _` | __/ _` | '_ \ / _` / __|/ _ \  _| | '_ \ / _` | '_ \ / _ \| | '_ \| __|
 * | |_| | (_| | || (_| | |_) | (_| \__ \  __/ |___| | | | (_| | |_) | (_) | | | | | |_
 * |____/ \__,_|\__\__,_|_.__/ \__,_|___/\___|_____|_| |_|\__,_| .__/ \___/|_|_| |_|\__|
 *                                                             |_|
 */

namespace {

// A test's switch (XAPIAND_TURN_HOLD names a file): a write's turn taken while that file exists removes it and waits
// XAPIAND_TURN_HOLD_MS (2000) inside the turn first, past the write's root lookup and before its proposal.
std::chrono::milliseconds
turn_hold()
{
	static const char* const path = std::getenv("XAPIAND_TURN_HOLD");
	static const auto hold = [] {
		const char* text = std::getenv("XAPIAND_TURN_HOLD_MS");
		return std::chrono::milliseconds(text != nullptr ? std::strtoull(text, nullptr, 10) : 2000);
	}();
	return path != nullptr && ::unlink(path) == 0 ? hold : std::chrono::milliseconds(0);
}

}  // namespace


std::chrono::steady_clock::time_point
ShardEndpoint::turn_deadline(const cluster::WaitBound& bound) const
{
	// `unrequested` work takes the timeout alone.
	auto at = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(database_pool.turn_timeout_.load(std::memory_order_relaxed)));
	if (bound.requested()) {
		at = std::min(at, bound.deadline());
	}
	return at;
}


task::task<Turn>
ShardEndpoint::take_turn(int flags, cluster::WaitBound bound, task::cancel_token cancel, TurnUse use)
{
	L_CALL("ShardEndpoint::take_turn(({}))", readable_flags(flags));

	engine::check_no_view_held("a turn");

	task::async_mutex::guard guard;
	int* held = nullptr;
	if (auto* host = engine::Host::current()) {
		task::deadline<engine::Host> expiry(*host, turn_deadline(bound), cancel);
		guard = co_await turn.lock(expiry.token());
		if (auto* counters = host->counters()) {
			held = &counters->turns;
		}
	} else {
		guard = co_await turn.lock(cancel);
	}
	if (!guard) {
		if (cancel.requested()) {
			throw task::cancelled{};
		}
		throw engine::Error(engine::errc::busy, "The index is busy: its turn did not come in time");
	}
	if (held) {
		assert(*held == 0 && "a task holds one index's turn at most");
		++*held;
	}
	Turn taken(std::move(guard), held, index_);
	turn_cancel_ = cancel;
	if (group_closed_) {
		throw engine::Error(engine::errc::not_available, "The index " + to_string() + " is closing: its group closed");
	}
	if (use == TurnUse::any && has_db_writable(flags)) {
		if (const auto hold = turn_hold(); hold.count() != 0) {
			co_await engine::sleep_for(hold);
		}
	}
	if (unapplied_ && use != TurnUse::shutdown) {
		// The autocommit's checkpoint at a replica that does not lead skips the barrier: there it would await the
		// leader, and the checkpoint, which cuts what applied, may be what the leader's next append needs room for.
		bool skips = false;
		if (use == TurnUse::chore && group_ && (co_await leadership(*group_)).term == 0) {
			L_INFO("The index {} takes its autocommit's turn with an ack=none write unapplied, at a replica that does not lead", repr(to_string()));
			skips = true;
		}
		if (!skips) {
			try {
				co_await caught_up(bound, cancel);   // what this holder prepares or reads includes the last ack=none write
			} catch (const std::exception& exc) {
				L_WARNING("The index {} could not apply an ack=none write before its turn: {}", repr(to_string()), exc.what());
				throw;
			}
			unapplied_ = false;
		}
	}
	co_return taken;
}


task::task<void>
ShardEndpoint::caught_up(cluster::WaitBound bound, task::cancel_token cancel)
{
	if (!group_) {
		co_return;
	}
	// The group's read is a quorum probe: it ends by the request's deadline, or `unrequested`'s own.
	std::optional<task::deadline<engine::Host>> expiry;
	if (auto* host = engine::Host::current()) {
		expiry.emplace(*host, bound.deadline(), cancel);
	}
	try {
		co_await ::caught_up(*group_, expiry ? expiry->token() : std::move(cancel));
	} catch (const task::cancelled&) {
		if (expiry && expiry->expired()) {
			throw engine::Error(engine::errc::not_available, "The index " + to_string() + " did not catch up with its group by the request's deadline");
		}
		throw;
	}
}


task::task<void>
ShardEndpoint::fresh(int flags, cluster::WaitBound bound, task::cancel_token cancel)
{
	if (!engine_->dirty()) {
		co_return;
	}
	auto mine = co_await take_turn(flags, bound, std::move(cancel));
	if (engine_->dirty()) {
		co_await engine_->refresh();
	}
}


engine::Shard&
ShardEndpoint::engine()
{
	return *engine_;
}


engine::rev
ShardEndpoint::get_revision() const
{
	return revision.load(std::memory_order_relaxed);
}


void
ShardEndpoint::set_revision(engine::rev revision_)
{
	revision.store(revision_, std::memory_order_relaxed);
}


std::string
ShardEndpoint::__repr__() const
{
	return strings::format(STEEL_BLUE + "<ShardEndpoint {}{}>",
		repr(to_string()),
		is_modified() ? " " + ORANGE + "(modified)" + STEEL_BLUE : "");
}


/*
 *  ____        _        _                    ____             _
 * |  _ \  __ _| |_ __ _| |__   __ _ ___  ___|  _ \ ___   ___ | |
 * | | | |/ _` | __/ _` | '_ \ / _` / __|/ _ \ |_) / _ \ / _ \| |
 * | |_| | (_| | || (_| | |_) | (_| \__ \  __/  __/ (_) | (_) | |
 * |____/ \__,_|\__\__,_|_.__/ \__,_|___/\___|_|   \___/ \___/|_|
 *
 */

// The catalog's timer (strata's host::timer) on the control loop: each callback is an Asio timer armed there with
// Host::start_timer, and only posts a chore. close() runs at once what is still armed; later ones run when armed.
struct DatabasePool::Timer : std::enable_shared_from_this<Timer> {
	engine::AsioHost& host;
	// The callbacks not yet run, which any thread arms and close() takes: O(1) sections, no I/O.
	std::mutex pending_mtx;
	bool closed = false;
	std::uint64_t last = 0;
	std::unordered_map<std::uint64_t, std::function<void()>> pending;
	// Their Asio timers: the loop's thread only.
	std::unordered_map<std::uint64_t, std::unique_ptr<engine::Host::Timer>> timers;

	explicit Timer(engine::AsioHost& host_) : host(host_) { }

	// A callback that throws (its post failed with no handler) is logged: it must not end the loop.
	static void run(std::function<void()>& fn) noexcept {
		try {
			fn();
		} catch (...) {
			L_EXC("The index catalog's timer callback failed");
		}
	}

	void after(std::uint64_t delay_ns, std::function<void()> fn) {
		const auto at = std::chrono::steady_clock::now() + std::chrono::nanoseconds(delay_ns);
		std::uint64_t id = 0;
		{
			std::lock_guard<std::mutex> lk(pending_mtx);
			if (!closed) {
				id = ++last;
				pending.emplace(id, std::move(fn));
			}
		}
		if (id == 0) {
			run(fn);
			return;
		}
		// Armed on the loop's thread: the raw executor still runs once the loop's task scheduler has closed.
		asio::post(host.scheduler().executor(), [self = shared_from_this(), id, at] {
			self->timers.emplace(id, self->host.start_timer(at, [weak = std::weak_ptr<Timer>(self), id] {
				if (auto self = weak.lock()) {
					self->fire(id);
				}
			}));
		});
	}

	// The loop's thread, at the deadline.
	void fire(std::uint64_t id) {
		auto timer = timers.extract(id);   // destroyed after its own callback returns
		std::function<void()> fn;
		{
			std::lock_guard<std::mutex> lk(pending_mtx);
			auto it = pending.find(id);
			if (it == pending.end()) {
				return;   // close() ran it
			}
			fn = std::move(it->second);
			pending.erase(it);
		}
		run(fn);
	}

	// Runs every callback still armed now; their Asio timers are destroyed on the loop's thread.
	void close() {
		std::unordered_map<std::uint64_t, std::function<void()>> left;
		{
			std::lock_guard<std::mutex> lk(pending_mtx);
			closed = true;
			left.swap(pending);
		}
		for (auto& [id, fn] : left) {
			run(fn);
		}
		asio::post(host.scheduler().executor(), [self = shared_from_this()] { self->timers.clear(); });
	}
};


// What join() and the destructor await: the catalog's shutdown, set by the task that awaits it.
// How long a closer waits for one index's turn before it tries the other keys' (pool-shutdown.md, "Who runs it").
constexpr auto CLOSE_TURN_TRY = std::chrono::milliseconds(100);

struct DatabasePool::Shutdown {
	std::mutex mtx;
	std::condition_variable cv;
	std::size_t pending = 0;  // the partitions whose shutdown has not ended
	bool done = false;
	bool reported = false;
	std::vector<std::string> failed;  // the keys whose commit failed: their journal replays them at the next open
	std::multiset<std::string, std::less<>> held;  // the keys a closer pins, which busy() does not count as holders
	// The closers whose thread has not ended. They run detached: a stop abandoned at its bound exits past them.
	std::size_t closing = 0;
};


namespace {

// A test's switch (XAPIAND_CLOSE_COMMIT_HOLD_MS): the catalog's close commit waits this long inside its chore scope
// first, so a test's shutdown holds the chore bit while a group could still apply.
void
close_commit_hold()
{
	static const auto hold = [] {
		const char* text = std::getenv("XAPIAND_CLOSE_COMMIT_HOLD_MS");
		return std::chrono::milliseconds(text != nullptr ? std::strtoull(text, nullptr, 10) : 0);
	}();
	if (hold.count() != 0) {
		std::this_thread::sleep_for(hold);
	}
}

// A coroutine nobody awaits: it runs until its first suspension when called, and its frame goes when it ends.
struct Detached {
	struct promise_type {
		Detached get_return_object() noexcept { return {}; }
		std::suspend_never initial_suspend() noexcept { return {}; }
		std::suspend_never final_suspend() noexcept { return {}; }
		void return_void() noexcept { }
		void unhandled_exception() noexcept { std::terminate(); }
	};
};

// Makes an index's directory and each missing ancestor, unsynced, and gives each made one's parent, the outermost
// first. A name the filesystem refuses as illegal bytes (APFS on an unassigned code point) is the request's own:
// errc::invalid.
std::vector<std::string>
make_index_directory(const std::string& dir, const std::string& path, const DatabasePool::DirectoryOps& ops)
{
	namespace fs = std::filesystem;
	std::vector<fs::path> missing;
	const auto exists = [&](const fs::path& p) { return ops.exists ? ops.exists(p.string()) : fs::exists(p); };
	for (fs::path p = fs::path(dir).lexically_normal(); !p.empty() && p != p.root_path() && p != "." && !exists(p); p = p.parent_path()) {
		missing.push_back(p);
	}
	std::vector<std::string> parents;
	try {
		for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
			if (ops.make) {
				ops.make(it->string());
			} else if (::mkdir(it->c_str(), 0777) != 0 && errno != EEXIST) {
				throw std::system_error(errno, std::generic_category(), "Creating " + repr(it->string()));
			}
			parents.push_back(it->has_parent_path() ? it->parent_path().string() : std::string("."));
		}
	} catch (const std::system_error& exc) {
		if (exc.code() != std::errc::illegal_byte_sequence) {
			throw;
		}
		throw engine::Error(engine::errc::invalid, "Invalid index name: " + path);
	}
	return parents;
}

// Syncs a directory through the seam, else a PosixIO in `options`' mode.
void
sync_parent(const std::string& parent, const DatabasePool::DirectoryOps& ops, const kronuz::journal::PosixIOOptions& options)
{
	if (ops.sync) {
		ops.sync(parent);
	} else {
		kronuz::journal::PosixIO(parent, options).sync_directory();
	}
}

// Creates an index's directory and each missing ancestor, syncing each one's parent in the node's flush mode, up to
// the data directory (shard-group-host D3, R6): a resumed found makes a chain a cut lost whole again.
void
create_index_directory(const std::string& dir, const std::string& path, const DatabasePool::DirectoryOps& ops)
{
	for (const auto& parent : make_index_directory(dir, path, ops)) {
		sync_parent(parent, ops, engine::strata::posix_io_options());
	}
}

// The node's IO options with plain-mode syncs: fsync alone on macOS, the same calls elsewhere.
kronuz::journal::PosixIOOptions
staged_io_options()
{
	auto options = engine::strata::posix_io_options();
	options.flush_mode = kronuz::journal::FlushMode::plain;
	return options;
}


// The shard number of a sharded index path (`<index>/.__N`), 0 for an unsharded one.
std::size_t
shard_of(std::string_view path)
{
	const auto at = path.find("/.__");
	std::size_t n = 0;
	if (at != std::string_view::npos) {
		const auto digits = path.substr(at + 4);
		std::from_chars(digits.data(), digits.data() + digits.size(), n);
	}
	return n;
}

}  // namespace


// Whether an index is the node's own: a segment starts with `.`. The root holds no record of it, and no pattern lists it.
bool
node_local(std::string_view index)
{
	for (std::size_t at = 0; at < index.size(); ) {
		if (index[at] == '.') {
			return true;
		}
		const auto slash = index.find('/', at);
		at = slash == std::string_view::npos ? index.size() : slash + 1;
	}
	return false;
}


namespace {

// The path lexically normal, absolute when `like` is, without a trailing separator.
std::filesystem::path
comparable_path(const std::string& path, bool absolute)
{
	namespace fs = std::filesystem;
	auto out = (absolute ? fs::absolute(path) : fs::path(path)).lexically_normal();
	if (out.has_parent_path() && out.filename().empty()) {
		out = out.parent_path();
	}
	return out;
}

// Whether `path` is `directory` or inside it, by their names.
bool
inside(const std::string& path, const std::string& directory)
{
	namespace fs = std::filesystem;
	const bool absolute = fs::path(path).is_absolute() || fs::path(directory).is_absolute();
	const auto p = comparable_path(path, absolute);
	const auto d = comparable_path(directory, absolute);
	return std::mismatch(d.begin(), d.end(), p.begin(), p.end()).first == d.end();
}

// Whether `path` names the directory `id` identifies, or a place under it, by any spelling (a case-folding volume, a
// symlink): its deepest existing ancestor, made physical, is that directory or under it, by device and inode.
bool
reaches(const std::string& path, const std::pair<dev_t, ino_t>& id)
{
	namespace fs = std::filesystem;
	std::error_code ec;
	fs::path at(path);
	while (!at.empty() && !fs::exists(at, ec)) {
		at = at.parent_path();
	}
	auto physical = fs::canonical(at.empty() ? fs::path(".") : at, ec);
	if (ec) {
		return false;
	}
	for (;; physical = physical.parent_path()) {
		struct stat st;
		if (::stat(physical.c_str(), &st) == 0 && st.st_dev == id.first && st.st_ino == id.second) {
			return true;
		}
		if (!physical.has_relative_path()) {
			return false;
		}
	}
}

// A pin's failure as the engine's error: an absent index is not_found, a closed catalog not_available, and
// strata's own failures are translated; anything else (the group's recovery) leaves as it is.
[[noreturn]] void
rethrow_pin_failure(const std::string& path)
{
	try {
		throw;
	} catch (const strata::index_not_created&) {
		throw engine::Error(engine::errc::not_found, "No such database: " + path);
	} catch (const strata::catalog_closed&) {
		throw engine::Error(engine::errc::not_available, "Shard is not available");
	} catch (const strata::too_many_open& exc) {
		throw engine::Error(engine::errc::busy, std::string("Too many indexes are open: ") + exc.what());
	} catch (const strata::wake_failed& exc) {
		try {
			std::rethrow_exception(exc.cause());
		} catch (const strata::too_many_open& cause) {
			throw engine::Error(engine::errc::busy, std::string("Too many indexes are open: ") + cause.what());
		} catch (...) {
			engine::strata::rethrow_translated();
		}
	} catch (const strata::index_fenced&) {
		engine::strata::rethrow_translated();
	} catch (const strata::corrupt_segment&) {
		engine::strata::rethrow_translated();
	} catch (const strata::corrupt_index&) {
		engine::strata::rethrow_translated();
	}
}

// The pool's executor. An index's background work and the replica list run on groups of one item at a time (an
// index's merges spread across indexes); the catalogs' groups, on lanes(), run up to one item per transition thread.
// A transition blocks its thread until the group's open or close ends, and those wait on segment builds that run on
// the work pool, so the transitions never take a worker (strata group-catalog.md, "The lanes").
class PoolExecutor final : public strata::executor {
public:
	PoolExecutor(WorkPool& pool, WorkPool& transitions) : background_(pool, 1), lanes_(transitions, transitions.threads()) {}
	std::unique_ptr<group> open() override { return background_.open(); }
	std::uint64_t now() override { return background_.now(); }
	bool sleep_until(std::uint64_t t, const task::cancel_token& stop) override { return background_.sleep_until(t, stop); }
	bool checkpoint(const task::cancel_token& stop) override { return background_.checkpoint(stop); }
	strata::executor& lanes() noexcept { return lanes_; }

private:
	strata::work_pool_executor background_;
	strata::work_pool_executor lanes_;
};

}  // namespace


IndexCatalog::host
DatabasePool::make_host(std::size_t soft_open, const IndexSweep& sweep)
{
	IndexCatalog::host h;
	h.exec = &static_cast<PoolExecutor&>(*executor_).lanes();
	h.budget = budget_.get();
	h.timer = [timer = timer_.get()](std::uint64_t delay_ns, std::function<void()> fn) { timer->after(delay_ns, std::move(fn)); };
	// The key is the index's path; strata's files are in its "strata" directory (x-pool D6).
	h.resolve = [this](const IndexCatalog::opening& op) -> std::unique_ptr<kronuz::journal::IO> {
		namespace fs = std::filesystem;
		const std::string path(op.key);
		// No index opens once the shutdown began (docs/mechanisms/pool-shutdown.md, "No open after the snapshot"): its
		// group would apply past the closers' snapshot. An open that passed this check is in that snapshot.
		if (shutdown_began()) {
			throw engine::Error(engine::errc::not_available, "The index " + repr(path) + " does not open: the pool is shutting down");
		}
		// The journal's directory holds the journal's files only: an index there would break its next scan.
		if (!journal_.empty() && inside(path, journal_)) {
			throw engine::Error(engine::errc::invalid, "Index path " + repr(path) + " is inside the journal's directory " + repr(journal_) + ", a reserved name");
		}
		if (!journal_.empty() && inside(path, dropped_directory())) {
			throw engine::Error(engine::errc::invalid, "Index path " + repr(path) + " is inside the deleted indexes' directory " + repr(dropped_directory()) + ", a reserved name");
		}
		if (!journal_.empty() && inside(path, replica_directory())) {
			throw engine::Error(engine::errc::invalid, "Index path " + repr(path) + " is inside the replica list's directory " + repr(replica_directory()) + ", a reserved name");
		}
		// An index a drop closed is deleted by its next open, before anything opens there (docs/mechanisms/index-delete.md).
		if (drops_pending_.load(std::memory_order_acquire) != 0) {
			if (const auto group = take_drop(path)) {
				drop_files(path, *group);
			}
		}
		if (index_io_) {
			return strata::counted_io::make(op.counts, [&] { return index_io_(path); });
		}
		const auto dir = (fs::path(path) / "strata").string();
		const auto open = [&] {
			return strata::counted_io::make(op.counts, [&] {
				return std::make_unique<kronuz::journal::PosixIO>(dir, engine::strata::posix_io_options());
			});
		};
		// The directory's open is its existence check: a reopen pays no separate stat (cheap-reopen D2).
		std::unique_ptr<kronuz::journal::IO> io;
		try {
			io = open();
		} catch (const std::system_error& exc) {
			if (exc.code() != std::errc::no_such_file_or_directory && exc.code() != std::errc::not_a_directory) {
				throw;
			}
			// Another spelling of the journal's directory (J1b): checked on a miss only, so a reopen pays nothing.
			if (journal_id_ && reaches(path, *journal_id_)) {
				throw engine::Error(engine::errc::invalid, "Index path " + repr(path) + " is the journal's directory " + repr(journal_) + " or inside it under another spelling, a reserved name");
			}
			if (!op.create) {
				throw strata::index_not_created("No such database: " + path);
			}
			if (index_path::reserved(path)) {
				throw engine::Error(engine::errc::invalid, "Index path " + repr(path) + " has a segment named 'strata' past its first, the engine's own directory of an index: a reserved name");
			}
			if (const auto index = unsharded_path(path).first; gates_.deleting(index)) {
				throw engine::Error(engine::errc::not_available, "Index " + repr(index) + " is being deleted: it is not created");
			}
			// The root records the index; its chain and marker, then its listed entry, then the engine's directory are
			// made, all before the group's row (D3, L3, C1).
			try {
				found(path, cluster::unrequested);   // the open is shared work: each pin bounds its own wait (D208)
			} catch (...) {
				std::error_code ec;
				std::filesystem::remove(dir, ec);
				throw;
			}
			io = open();
		}
		return io;
	};
	// The options are read at each open, so a test that resizes them affects the indexes opened from then on.
	h.open_index = [this](kronuz::journal::IO& io, const prospect::index::options&, const IndexCatalog::opening& op) {
		engine::OpenOptions host;
		host.host = true;
		host.background = executor_.get();
		host.buffered_docs_cap = buffered_docs_cap_.load(std::memory_order_relaxed);
		host.readers_per_index = readers_per_index_.load(std::memory_order_relaxed);
		const auto options = engine::strata::index_options(host);
		try {
			return prospect::index::open(io, options);
		} catch (const strata::index_not_created&) {
			// A founded replica (a found's live founder marker) is created by whatever opens it first: its group's
			// frame (a wake), a read, or a write. A joiner's waits for its leader's install.
			if (!op.create && !placed_here(std::string(op.key))) {
				throw;
			}
			return prospect::index::create(io, options, engine::strata::new_uuid());
		}
	};
	h.open_payload = [this](const IndexCatalog::opening& op, prospect::index& index, std::optional<ShardEndpoint>& entry) {
		entry.emplace(*this, op.key);
		entry->open_blocking(*op.io, index);
	};
	// The group's close, outside the chore's lease and before the index's (D169): its checkpoint covers what it applied.
	h.close_payload = [](ShardEndpoint& entry, prospect::index&) {
		entry.close_group();
	};
	h.commit = [](ShardEndpoint& entry, prospect::index&) {
		close_commit_hold();
		entry.commit_blocking();
	};
	h.soft_open = soft_open;
	const auto set = [](std::uint64_t& field, std::chrono::nanoseconds value) {
		if (value.count() > 0) {
			field = static_cast<std::uint64_t>(value.count());
		}
	};
	set(h.sweep_period_ns, sweep.period);
	set(h.demote_idle_ns, sweep.demote_idle);
	set(h.close_idle_ns, sweep.close_idle);
	set(h.negative_ttl_ns, sweep.negative_ttl);
	return h;
}


DatabasePool::DatabasePool(engine::AsioHost& timers, size_t database_pool_size, unsigned work_threads, size_t readers_per_index, IndexSweep sweep) :
	finished_(false),
	control_(nullptr),
	turn_timeout_(DB_TIMEOUT),
	buffered_docs_cap_(0),
	readers_per_index_(readers_per_index),
	detached_(0),
	log_bytes_(LOG_BYTES),
	gates_(timers)
{
	WorkPool::Options options;
	options.threads = work_threads;
	options.block_guard = &engine::check_may_block;
	work_pool_ = std::make_unique<WorkPool>(options);
	// As wide as the work pool, as the transitions were on it; nothing else runs there, so no worker is reserved.
	WorkPool::Options transitions = options;
	transitions.threads = work_pool_->threads();
	transitions.reserve = 0;
	transitions.name_format = "T{:02}";
	transition_pool_ = std::make_unique<WorkPool>(transitions);
	executor_ = std::make_unique<PoolExecutor>(*work_pool_, *transition_pool_);
	timer_ = std::make_shared<Timer>(timers);
	budget_ = std::make_unique<strata::resource_budget>();
	// A warm index holds one descriptor, so the pool keeps no more open than the descriptors' soft cap (D11).
	soft_open_ = std::min<std::size_t>(database_pool_size, budget_->soft(strata::resource::descriptors));
	// One lane per partition (cheap-reopen D1); each keeps its share of soft_open, the first ones the remainder.
	const std::size_t partitions = std::max<std::size_t>(1, std::min<std::size_t>({work_pool_->threads(), 8, soft_open_ / 16}));
	catalogs_.reserve(partitions);
	for (std::size_t i = 0; i < partitions; ++i) {
		catalogs_.push_back(std::make_unique<IndexCatalog>(make_host(soft_open_ / partitions + (i < soft_open_ % partitions ? 1 : 0), sweep)));
	}
	for (auto& catalog : catalogs_) {
		catalog->start();
	}
}


void
DatabasePool::set_groups(cluster::Groups& groups)
{
	groups_ = &groups;
	const auto directory = groups.directory().string();
	std::filesystem::create_directories(directory);
	journal_ = comparable_path(directory, false).string();
	struct stat st;
	if (::stat(directory.c_str(), &st) != 0) {
		throw std::system_error(errno, std::generic_category(), "The journal's directory " + repr(directory));
	}
	journal_id_.emplace(st.st_dev, st.st_ino);
	replica_work_ = executor_->open();
	const auto replicas = replica_directory();
	replicas_ = std::make_unique<ReplicaList>(open_replica_io(replicas), repr(replicas), [this](std::function<void()> fn) {
		replica_work_->post([fn = std::move(fn)](const task::cancel_token&) { fn(); });
	});
	if (::stat(replicas.c_str(), &st) == 0) {
		list_device_ = st.st_dev;
	}
	start_replicas();
	{
		std::lock_guard<std::mutex> lk(waker_->mtx);
		waker_->pool = this;
	}
	groups.on_wake([waker = waker_](std::uint64_t group) {
		std::lock_guard<std::mutex> lk(waker->mtx);
		if (waker->pool != nullptr) {
			waker->pool->wake(group);
		}
	});
	finish_index_deletes();
}


std::string
DatabasePool::replica_directory() const
{
	return journal_ + ".replicas";
}


std::shared_ptr<kronuz::journal::IO>
DatabasePool::open_replica_io(const std::string& directory)
{
	namespace fs = std::filesystem;
	if (replica_io_) {
		return replica_io_(directory);
	}
	if (!fs::exists(directory)) {
		if (fs::exists(directory + ".old")) {
			throw ReplicaList::Damaged("The replica list " + repr(directory) + " was being rebuilt when the rebuild stopped (" + repr(directory + ".old") + " is left): run `xapiand replicas rebuild` again");
		}
		const auto made = directory + ".tmp";
		fs::remove_all(made);
		fs::create_directories(made);
		ReplicaList(std::make_shared<kronuz::journal::PosixIO>(made, engine::strata::posix_io_options()), repr(made));
		if (::rename(made.c_str(), directory.c_str()) != 0) {
			throw std::system_error(errno, std::generic_category(), "Moving " + repr(made) + " to " + repr(directory));
		}
		kronuz::journal::PosixIO(fs::path(directory).parent_path().empty() ? fs::path(".") : fs::path(directory).parent_path(), engine::strata::posix_io_options()).sync_directory();
	}
	return std::make_shared<kronuz::journal::PosixIO>(directory, engine::strata::posix_io_options());
}


void
DatabasePool::finish_index_deletes()
{
	for (auto& intent : index_delete::intents(dropped_directory())) {
		auto gate = gates_.claim(intent.path);
		auto t = index_delete::finish(*this, std::move(gate), std::move(intent));
		if (!post_detached(t)) {
			L_WARNING("A delete is pending, but there is no control loop to finish it: a later start finishes it");
		}
	}
}


namespace {

// Syncs the directory `dir` (the current one when empty), as the journal's files sync.
void
sync_directory(const std::filesystem::path& dir)
{
	kronuz::journal::PosixIO(dir.empty() ? std::filesystem::path(".") : dir, engine::strata::posix_io_options()).sync_directory();
}

// Removes the directory `dir` when it is empty, and syncs its parent then.
void
remove_if_empty(const std::filesystem::path& dir)
{
	if (::rmdir(dir.c_str()) == 0) {
		sync_directory(dir.parent_path());
	} else if (errno != ENOTEMPTY && errno != EEXIST && errno != ENOENT) {
		throw std::system_error(errno, std::generic_category(), "Removing " + repr(dir.string()));
	}
}

}  // namespace


void
DatabasePool::measure_open(std::string_view key, LogMeasure& measure)
{
	std::lock_guard<std::mutex> lk(measures_mtx_);
	if (const auto it = measures_.find(key); it != measures_.end()) {
		it->second = &measure;
	} else {
		measures_.emplace(std::string(key), &measure);
	}
}


void
DatabasePool::measure_closed(std::string_view key, const LogMeasure& measure) noexcept
{
	std::lock_guard<std::mutex> lk(measures_mtx_);
	if (const auto it = measures_.find(key); it != measures_.end() && it->second == &measure) {
		measures_.erase(it);
	}
}


bool
DatabasePool::settled_unpinned(std::string_view key)
{
	std::lock_guard<std::mutex> lk(measures_mtx_);
	const auto it = measures_.find(key);
	return it != measures_.end() && it->second->settle();   // decided here, scheduled by the caller once unlocked
}


std::optional<std::string>
DatabasePool::take_closed(std::uint64_t group)
{
	std::lock_guard<std::mutex> lk(closed_mtx_);
	const auto it = closed_.find(group);
	if (it == closed_.end()) {
		return std::nullopt;
	}
	auto record = std::move(it->second);
	closed_.erase(it);
	return record;
}


void
DatabasePool::keep_closed(std::uint64_t group, std::optional<std::string> record)
{
	std::lock_guard<std::mutex> lk(closed_mtx_);
	if (record) {
		closed_[group] = std::move(*record);
	} else {
		closed_.erase(group);
	}
}


std::unique_ptr<kronuz::journal::IO>
DatabasePool::marker_io(const std::string& path)
{
	if (marker_io_) {
		return marker_io_(path);
	}
	try {
		return std::make_unique<kronuz::journal::PosixIO>(path, engine::strata::posix_io_options());
	} catch (const std::system_error& exc) {
		if (exc.code() == std::errc::no_such_file_or_directory || exc.code() == std::errc::not_a_directory) {
			return nullptr;
		}
		throw;
	}
}


bool
DatabasePool::placed_here(const std::string& path)
{
	auto io = marker_io(path);
	if (!io) {
		return false;
	}
	const auto marker = read_marker(*io);   // a torn one throws: the open fails closed
	return marker && marker->state == GroupMarker::State::live && marker->role == GroupMarker::Role::founder;
}


std::uint64_t
DatabasePool::live_group(const std::string& path)
{
	auto io = marker_io(path);
	if (!io) {
		return 0;
	}
	const auto marker = read_marker(*io);
	return marker && marker->state == GroupMarker::State::live ? marker->group : 0;
}


struct DatabasePool::Held {
	std::unique_ptr<kronuz::journal::IO> io;   // the index's directory; null when it does not exist
	std::optional<GroupMarker> marker;
	bool torn = false;
	bool listed = true;
};


GroupMarker
DatabasePool::found(const std::string& path, const cluster::WaitBound& bound)
{
	GroupMarker marker;
	marker.cluster = LOCAL_CLUSTER;
	marker.incarnation = 1;
	marker.member = 1;
	marker.voters = {1};
	const auto index = std::string(unsharded_path(path).first);
	if (auto* records = this->records(); records != nullptr && !node_local(index)) {
		// A shard path names a record its index's create made, which an open only reads; a plain path may record a
		// one-shard index, the shape it names.
		const bool sharded = unsharded_path(path).second;
		std::optional<std::vector<cluster::Founding>> foundings;
		if (sharded) {
			auto read = records->read_index(index, bound);
			if (read.outcome == cluster::RecordRead::Outcome::absent || read.outcome == cluster::RecordRead::Outcome::deleted) {
				throw engine::Error(engine::errc::not_available, "The root holds no record of index " + repr(index) + ", which its shard " + repr(path) + " needs: it is not created");
			}
			if (read.outcome == cluster::RecordRead::Outcome::present) {
				foundings = std::move(read.shards);
			}
		} else {
			foundings = records->record_index(index, bound);
		}
		if (!foundings) {
			throw engine::Error(engine::errc::not_available, "The root did not record index " + repr(index) + ": it is not created");
		}
		if (create_step) {
			create_step("recorded", path);
		}
		// `.__N` is the record's shard N-1; a plain index its shard 0. A placed record of another shape has no replica
		// at this path.
		const auto shard = shard_of(path);
		const auto at = shard == 0 ? 0 : shard - 1;
		const bool placed = std::any_of(foundings->begin(), foundings->end(), [](const auto& f) { return !f.voters.empty(); });
		if (placed && (sharded ? foundings->size() < 2 || shard == 0 || at >= foundings->size() : foundings->size() != 1)) {
			throw engine::Error(engine::errc::not_available, strings::format("The root records index {} with {} shard(s), and {} is none of them: it is not created", repr(index), foundings->size(), repr(path)));
		}
		if (at < foundings->size() && (*foundings)[at].group != 0) {
			const auto& f = (*foundings)[at];
			marker.cluster = f.cluster;
			marker.group = f.group;
			marker.incarnation = f.incarnation;
			marker.member = f.member;
			marker.voters = f.voters;
		} else if (at < foundings->size() && !(*foundings)[at].voters.empty()) {
			// Placed on other nodes: a LOCAL group here would be data no other node knows (R-P1).
			throw engine::Error(engine::errc::not_available, "The root placed " + repr(path) + " on other nodes, and writes are not routed to them yet: it is not created here");
		}
	}
	// A group no record names is this node's alone: an id placement never gives, drawn again while the host holds it
	// (D5). A listed live marker here is a found the crash table resumes, whatever its group.
	const bool local = marker.group == 0;
	for (;;) {
		if (local) {
			marker.group = LOCAL_GROUP_BIT | (random_int(1, std::numeric_limits<std::uint64_t>::max()) & ~LOCAL_GROUP_BIT);
		}
		switch (place_replica(path, marker, true)) {
			case Placed::written:
			case Placed::again:
				return marker;
			case Placed::path:
				// A tombstone whose drop still holds rows: the drop is not finished.
				throw engine::Error(engine::errc::not_available, "Index " + repr(path) + " is being deleted: it is not created");
			case Placed::held:
				if (local) {
					continue;
				}
				break;
		}
		throw engine::Error(engine::errc::corrupt, strings::format("The index {} would found group {:016x}, which the journal already holds with no marker here: it is not created", repr(path), marker.group));
	}
}


DatabasePool::Held
DatabasePool::held_marker(const std::string& path)
{
	Held held;
	// A found's directory is usually new: its absence is a stat, not a failed open's throw.
	if (!(directory_ops.exists ? directory_ops.exists(path) : std::filesystem::exists(path)) || !(held.io = marker_io(path))) {
		return held;
	}
	try {
		held.marker = read_marker(*held.io);
	} catch (const engine::Error& exc) {
		if (exc.kind != engine::errc::corrupt) {
			throw;
		}
		held.torn = true;
	}
	if (!replicas_ || (!held.marker && !held.torn)) {
		return held;   // no list: every marker counts as listed
	}
	const auto here = comparable_path(path, false);
	const auto names = [&](const ReplicaList::Entry& e) { return e.path == path || comparable_path(e.path, false) == here; };
	if (held.marker) {
		const auto entry = replicas_->lookup(held.marker->group);
		held.listed = entry && names(*entry);
	} else {
		// No group to look up: one pass over the list, on this path alone (a cut's leftover, or damage).
		held.listed = false;
		replicas_->for_each([&](const ReplicaList::Entry& e) { held.listed = held.listed || names(e); });
	}
	return held;
}


std::unique_ptr<kronuz::journal::IO>
DatabasePool::staging_io(const std::string& path)
{
	if (marker_io_) {
		return marker_io_(path);
	}
	return std::make_unique<kronuz::journal::PosixIO>(path, staged_io_options());
}


DatabasePool::Placed
DatabasePool::place_replica(const std::string& path, GroupMarker& marker, bool adopt)
{
	const auto at = std::hash<std::string>{}(comparable_path(path, false).string()) % placing_mtx_.size();
	assert(!must_not_block());   // the founder lock is held across I/O: never on a loop or a task's thread
	std::lock_guard<std::mutex> placing(placing_mtx_[at]);
	auto held = held_marker(path);
	if (held.torn && held.listed) {
		read_marker(*held.io);   // throws its damage: a listed replica's marker fails closed
	}
	bool leftover = false;
	if (held.marker && held.listed) {
		const auto& m = *held.marker;
		if (m.state == GroupMarker::State::live && (adopt || (m.group == marker.group && m.member == marker.member))) {
			// A retry, or a found the crash table resumes: its entry and marker are written; the chain made whole.
			create_index_directory((std::filesystem::path(path) / "strata").string(), path, directory_ops);
			marker = m;
			return Placed::again;
		}
		if (m.state == GroupMarker::State::live || (groups_ != nullptr && groups_->holds(m.group))) {
			return Placed::path;   // another replica's live marker, or a drop not finished
		}
		// A tombstone whose drop deleted the rows: the path is free.
		held.io->remove(GROUP_MARKER);
		held.io->sync_directory();
		if (replicas_) {
			replicas_->erase(m.group);   // after its marker, as a drop's last step
		}
	} else if (held.marker || held.torn) {
		// Unlisted. A found that never answered left it (C1): it made no engine directory, which comes past the put.
		const auto engine_dir = (std::filesystem::path(path) / "strata").string();
		const bool has_engine = directory_ops.exists ? directory_ops.exists(engine_dir) : std::filesystem::exists(engine_dir);
		if (has_engine || (held.marker && groups_ != nullptr && groups_->holds(held.marker->group))) {
			if (held.torn) {
				read_marker(*held.io);   // throws its damage
			}
			return Placed::path;   // a replica the list does not name (made before it, or damaged): not a leftover
		}
		leftover = true;   // the marker written below replaces it
	}
	if (groups_ != nullptr && groups_->holds(marker.group)) {
		return Placed::held;   // a row for G with no marker here
	}
	if (!replicas_) {
		// No list: the marker is the replica's only record, durable with its chain before the engine's directory.
		create_index_directory(path, path, directory_ops);
		auto io = marker_io(path);
		if (!io) {
			throw std::system_error(std::make_error_code(std::errc::no_such_file_or_directory), "The index's directory " + repr(path));
		}
		write_marker(*io, marker);
		create_index_directory((std::filesystem::path(path) / "strata").string(), path, directory_ops);
		return Placed::written;
	}
	// C1: the chain and the marker are written unsynced, and the `pending` entry carrying the marker's bytes is the
	// found's one durability point: a start writes a lost or torn marker again from it, its chain too (L4). The engine's
	// directory comes past it, then one sync per made directory's parent and the index's own (the marker's name and
	// `strata`), which precede any commit of the engine's. The marker's file is synced before its entry turns `live`.
	auto parents = make_index_directory(path, path, directory_ops);
	auto io = staging_io(path);
	if (!io) {
		throw std::system_error(std::make_error_code(std::errc::no_such_file_or_directory), "The index's directory " + repr(path));
	}
	if (leftover) {
		io->remove(GROUP_MARKER);
	}
	auto bytes = encode_marker(marker);
	{
		auto file = io->create_exclusive(GROUP_MARKER);
		for (std::size_t at = 0; at < bytes.size();) {
			at += file->write_at(at, std::string_view(bytes).substr(at));
		}
	}
	if (create_step) {
		create_step("marker", path);
	}
	replicas_->put({marker.group, marker.member, ReplicaList::State::pending, path, std::move(bytes)}, true);
	// The engine's directory last: one existing means its entry is listed, so an open that finds it never founds.
	if (create_step) {
		create_step("pending", path);
	}
	make_index_directory((std::filesystem::path(path) / "strata").string(), path, directory_ops);
	const auto options = staged_io_options();
	for (const auto& parent : parents) {
		sync_parent(parent, directory_ops, options);
	}
	if (directory_ops.sync) {
		directory_ops.sync(path);
	} else {
		io->sync_directory();
	}
	if (create_step) {
		create_step("strata", path);
	}
	return Placed::written;
}


task::task<DatabasePool::FoundAnswer>
DatabasePool::found_replica(std::string path, std::uint64_t group, std::uint64_t incarnation, std::uint64_t root_index, cluster::WaitBound bound)
{
	auto* records = this->records();
	if (!groups_ || !replicas_ || index_io_ || records == nullptr) {
		throw engine::Error(engine::errc::invalid, "A found needs the journal, the replica list, the index's own directory and the root's records");
	}
	if (auto* step = replica_step.load()) {
		co_await step("found", path);
	}
	IndexChores chores(*work_pool_);
	auto answer = FoundAnswer::ok;
	co_await chores.run(engine::ChoreClass::query, [&] {
		// A retry: G's live marker is here, and nothing is read.
		if (auto held = held_marker(path).marker; held && held->state == GroupMarker::State::live && held->group == group &&
			held->incarnation == incarnation && held->role == GroupMarker::Role::founder) {
			place_replica(path, *held);
			groups_->keep({{group, held->member}});
			return;
		}
		// R1: only a record read at or past the caller's root index, naming G at its incarnation and this node a voter
		// of the shard, founds; absent or another placement refuses `record`, and no answer (or a lagging one) `unknown`.
		const auto read = records->read_index(std::string(unsharded_path(path).first), bound);
		if (read.outcome == cluster::RecordRead::Outcome::unknown || read.index < root_index) {
			answer = FoundAnswer::unknown;
			return;
		}
		const auto shard = shard_of(path);
		const auto at = shard == 0 ? 0 : shard - 1;   // `.__N` is the record's shard N-1
		if (read.outcome == cluster::RecordRead::Outcome::absent || at >= read.shards.size() || read.shards[at].group != group ||
			read.shards[at].incarnation != incarnation) {
			answer = FoundAnswer::record;
			return;
		}
		if (create_step) {
			create_step("recorded", path);   // the coordinator's record precedes every step, as the open's found's does
		}
		const auto& f = read.shards[at];
		GroupMarker marker;
		marker.cluster = f.cluster;
		marker.group = f.group;
		marker.incarnation = f.incarnation;
		marker.member = f.member;
		marker.voters = f.voters;
		switch (place_replica(path, marker)) {
			case Placed::written:
			case Placed::again:
				groups_->keep({{group, marker.member}});   // stored closed: a voter's first frame wakes it, with these voters
				break;
			case Placed::path:
				answer = FoundAnswer::path;
				break;
			case Placed::held:
				answer = FoundAnswer::held;
				break;
		}
	});
	co_return answer;
}


task::task<DatabasePool::JoinAnswer>
DatabasePool::join_replica(std::string path, GroupMarker joining, std::uint64_t node, GroupMembership membership)
{
	if (!groups_ || !replicas_ || index_io_) {
		throw engine::Error(engine::errc::invalid, "A join needs the journal, the replica list and the index's own directory");
	}
	if (auto* step = replica_step.load()) {
		co_await step("join", path);
	}
	const auto group = joining.group;
	joining.role = GroupMarker::Role::joiner;
	joining.state = GroupMarker::State::live;
	IndexChores chores(*work_pool_);
	std::optional<ReplicaList::Entry> listed;
	co_await chores.run(engine::ChoreClass::query, [&] { listed = replicas_->lookup(group); });
	if (listed && listed->member != joining.member) {
		// Another member of G is here: only positive evidence lets it go before the new one joins (D5's rejoin).
		if (!member_gone(membership, listed->member, node)) {
			co_return JoinAnswer::member;
		}
		co_await leave_replica(group, listed->member);
	}
	auto answer = JoinAnswer::ok;
	co_await chores.run(engine::ChoreClass::query, [&] {
		switch (place_replica(path, joining)) {
			case Placed::written:
			case Placed::again:
				groups_->keep({{group, joining.member}});   // stored closed: the leader's first frame wakes it (L5)
				break;
			case Placed::path:
				answer = JoinAnswer::path;
				break;
			case Placed::held:
				answer = JoinAnswer::held;
				break;
		}
	});
	co_return answer;
}


task::task<void>
DatabasePool::leave_replica(std::uint64_t group, std::uint64_t member)
{
	if (!replicas_) {
		co_return;
	}
	std::optional<ReplicaList::Entry> listed;
	IndexChores chores(*work_pool_);
	co_await chores.run(engine::ChoreClass::query, [&] { listed = replicas_->lookup(group); });
	if (!listed || listed->member != member || listed->state == ReplicaList::State::dropping) {
		co_return;   // no replica, a stale member, or a leave already decided: done
	}
	// The leave row's ack (strata-leave-rows) joins drop_files' steps once its pin lands.
	bool installed = true;
	try {
		co_await drop_local(Endpoint(listed->path), cluster::unrequested);   // a group's leave: no request waits on it
	} catch (const engine::Error& error) {
		if (error.kind != engine::errc::not_found) {
			throw;
		}
		installed = false;
	}
	if (!installed) {
		// Joined, never installed: no index to open, only its entry, marker, chain and the stored group.
		co_await chores.run(engine::ChoreClass::query, [&] {
			drop_files(listed->path, group);
			groups_->unkeep(group);
		});
	}
}


task::task<bool>
DatabasePool::check_member(std::uint64_t group, std::uint64_t node, GroupMembership membership)
{
	if (!replicas_) {
		co_return false;
	}
	std::optional<ReplicaList::Entry> listed;
	IndexChores chores(*work_pool_);
	co_await chores.run(engine::ChoreClass::query, [&] { listed = replicas_->lookup(group); });
	if (!listed || !member_gone(membership, listed->member, node)) {
		co_return false;
	}
	co_await leave_replica(group, listed->member);
	co_return true;
}


void
DatabasePool::listed_live(std::uint64_t group)
{
	auto owed = replicas_ ? replicas_->owed(group) : std::nullopt;
	if (!owed) {
		return;   // a reopen, or a replica a start settled
	}
	// L3: the marker's file is durable before its entry turns `live`, since a start keeps a `live` entry unread. macOS
	// full: the list's next F_FULLFSYNC flushes it on the list's device; on another, the index's own flush does.
	replica_work_->post([this, group, member = owed->member, path = std::move(owed->path)](const task::cancel_token&) {
		try {
			auto io = staging_io(path);
			if (!io) {
				return;
			}
			io->open_existing(GROUP_MARKER)->sync();
#ifdef __APPLE__
			if (engine::strata::posix_io_options().flush_mode == kronuz::journal::FlushMode::full) {
				struct stat st;
				if (!list_device_ || ::stat(path.c_str(), &st) != 0 || st.st_dev != *list_device_) {
					io->flush_device();
				}
			}
#endif
			replicas_->promote(group, member);
		} catch (const std::system_error& exc) {
			if (exc.code() != std::errc::no_such_file_or_directory) {
				L_WARNING("The marker of the index {} did not sync ({}): its entry stays `pending` for the next start to check", repr(path), exc.what());
			}   // else a drop took the index: the entry is no longer owed
		} catch (const std::exception& exc) {
			L_WARNING("The marker of the index {} did not sync ({}): its entry stays `pending` for the next start to check", repr(path), exc.what());
		}
	});
}


std::string
DatabasePool::dropped_directory() const
{
	return journal_ + ".deleted";
}


std::optional<std::uint64_t>
DatabasePool::take_drop(std::string_view key)
{
	std::lock_guard<std::mutex> lk(drops_mtx_);
	const auto it = drops_.find(key);
	if (it == drops_.end()) {
		return std::nullopt;
	}
	const auto group = it->second;
	drops_.erase(it);
	drops_pending_.store(drops_.size(), std::memory_order_release);
	return group;
}


bool
DatabasePool::dropping(std::string_view key)
{
	std::lock_guard<std::mutex> lk(drops_mtx_);
	return drops_.find(key) != drops_.end();
}


// In the open of `path`, the catalog's open chore, after the index's close: nothing else holds its files. Its
// `dropping` entry goes first (L3, L8), then its tombstone: from the tombstone on, the drop is decided, and the next
// start finishes it from the entry (finish_tombstoned). Moving its "strata" directory out of the path is the
// deletion's one atomic step on the files.
void
DatabasePool::drop_files(const std::string& path, std::uint64_t group)
{
	namespace fs = std::filesystem;
	if (drop_step) {
		drop_step("closed");
	}
	const fs::path dropped(dropped_directory());
	const auto at = dropped / strings::format("{:016x}", group);
	if (!fs::is_directory(dropped)) {
		fs::create_directories(dropped);
		sync_directory(dropped.parent_path());
	}
	if (fs::exists(at)) {
		finish_dropped(at.string(), group);   // a drop of the group a crash left half done
	}
	// The files move by rename: a path on another volume is refused before anything is written.
	struct stat from, to;
	if (::stat((fs::path(path) / "strata").c_str(), &from) == 0 && ::stat(dropped.c_str(), &to) == 0 && from.st_dev != to.st_dev) {
		throw engine::Error(engine::errc::invalid, "The index " + repr(path) + " is on another volume than " + repr(dropped.string()) + ", where a deleted index's files move: it cannot be deleted");
	}
	auto marker_dir = marker_io(path);
	auto marker = marker_dir ? read_marker(*marker_dir) : std::nullopt;
	if (replicas_) {
		std::uint64_t member = 0;
		if (marker && marker->group == group) {
			member = marker->member;
		} else if (const auto listed = replicas_->lookup(group)) {
			member = listed->member;
		}
		replicas_->put({group, member, ReplicaList::State::dropping, path}, true);
	}
	// The marker turns into a tombstone (D3): a replica that marks its group dropped never opens again.
	if (marker_dir) {
		if (marker && marker->group == group && marker->state == GroupMarker::State::live) {
			marker->state = GroupMarker::State::dropped;
			write_marker(*marker_dir, *marker);
		}
	}
	if (drop_step) {
		drop_step("tombstoned");
	}
	move_files(path, group);
	try {
		finish_moved(path, group);
	} catch (const std::exception& exc) {
		L_ERR("The index {} is deleted, but not all of it is removed yet ({}): the next start removes the rest", repr(path), exc.what());
		return;
	}
	if (drop_step) {
		drop_step("removed");
	}
}


void
DatabasePool::move_files(const std::string& path, std::uint64_t group)
{
	namespace fs = std::filesystem;
	const fs::path dropped(dropped_directory());
	const auto at = dropped / strings::format("{:016x}", group);
	const auto dir = fs::path(path) / "strata";
	if (directory_ops.move) {
		directory_ops.move(dir.string(), at.string());
	} else if (::rename(dir.c_str(), at.c_str()) != 0) {
		throw std::system_error(errno, std::generic_category(), "Moving " + repr(dir.string()) + " to " + repr(at.string()));
	}
	sync_directory(dropped);
	sync_directory(path);
	if (drop_step) {
		drop_step("moved");
	}
}


// The rest of a drop past its move: the group and its files, the tombstone, the empty directories, then the note. A
// group the journal still holds open keeps its files and the note, for a later start.
void
DatabasePool::finish_moved(const std::string& path, std::uint64_t group)
{
	namespace fs = std::filesystem;
	const fs::path dropped(dropped_directory());
	if (!finish_dropped((dropped / strings::format("{:016x}", group)).string(), group)) {
		return;
	}
	if (drop_step) {
		drop_step("files removed");
	}
	if (auto marker_dir = marker_io(path)) {
		const auto marker = read_marker(*marker_dir);
		if (marker && marker->group == group && marker->state == GroupMarker::State::dropped) {
			marker_dir->remove(GROUP_MARKER);
			marker_dir->sync_directory();
		}
	}
	// The path's directory, and a shard's index directory above it, when nothing is left in them: a nested index's
	// directory keeps them.
	remove_if_empty(path);
	if (fs::path(path).filename().string().starts_with(".__")) {
		remove_if_empty(fs::path(path).parent_path());
	}
	if (replicas_) {
		replicas_->erase(group);   // unwaited: a crash that loses it leaves `dropping` with no marker (L4)
	}
}


// The rest of a deletion past its move: the group leaves the journal, then the files go. A group the journal still
// holds open (its close failed) keeps its files, for a later start to finish once the journal holds it closed.
bool
DatabasePool::finish_dropped(const std::string& at, std::uint64_t group)
{
	namespace fs = std::filesystem;
	if (!groups_->delete_group(group) && groups_->holds(group)) {
		L_WARNING("The deleted index's group {:016x} is still open in the journal: its files in {} stay until a later start", group, repr(at));
		return false;
	}
	if (drop_step) {
		drop_step("group deleted");
	}
	fs::remove_all(at);
	sync_directory(fs::path(at).parent_path());
	return true;
}


// A drop a crash stopped past its tombstone (D8's tombstone row, at start): the steps still owed run, the move when
// the files are still at the path.
void
DatabasePool::finish_tombstoned(const std::string& path, std::uint64_t group)
{
	namespace fs = std::filesystem;
	const auto at = fs::path(dropped_directory()) / strings::format("{:016x}", group);
	if (!fs::exists(at) && fs::is_directory(fs::path(path) / "strata")) {
		L_INFO("Resuming the deletion of the index {}: group {:016x}, its files still at its path", repr(path), group);
		if (!fs::is_directory(at.parent_path())) {
			fs::create_directories(at.parent_path());
			sync_directory(at.parent_path().parent_path());
		}
		move_files(path, group);
	} else {
		L_INFO("Resuming the deletion of the index {}: group {:016x}", repr(path), group);
	}
	finish_moved(path, group);
}


// L4, at set_groups before any open, on the start thread: a `live` entry is stored unread; an entry in flight is
// checked against its marker. A start after a clean stop reads no marker.
void
DatabasePool::start_replicas()
{
	std::vector<std::pair<std::uint64_t, std::uint64_t>> stored;
	std::vector<ReplicaList::Entry> flight;
	replicas_->for_each([&](const ReplicaList::Entry& e) {
		if (e.state == ReplicaList::State::live) {
			stored.emplace_back(e.group, e.member);
		} else {
			flight.push_back(e);
		}
	});
	for (const auto& e : flight) {
		std::optional<GroupMarker> marker;
		auto marker_dir = marker_io(e.path);
		try {
			if (marker_dir) {
				marker = read_marker(*marker_dir);
			}
		} catch (const engine::Error& exc) {
			if (exc.kind != engine::errc::corrupt || e.state != ReplicaList::State::pending) {
				throw;   // a damaged tombstone fails closed
			}
		}
		if (!marker && e.state == ReplicaList::State::pending) {
			// A cut lost the found's marker or tore it (C1): the entry carries its bytes, written again with the chain.
			marker = decode_marker(e.marker);
			if (marker->group != e.group || marker->member != e.member || marker->state != GroupMarker::State::live) {
				throw engine::Error(engine::errc::corrupt, strings::format("The replica list's entry for group {:016x} at {} carries another marker", e.group, repr(e.path)));
			}
			create_index_directory(e.path, e.path, directory_ops);
			marker_dir = marker_io(e.path);
			if (!marker_dir) {
				throw std::system_error(std::make_error_code(std::errc::no_such_file_or_directory), "The index's directory " + repr(e.path));
			}
			write_file(*marker_dir, GROUP_MARKER, e.marker);
		}
		const bool mine = marker && marker->group == e.group;
		if (mine && marker->state == GroupMarker::State::live) {
			// Its found finished, or its drop stopped before the tombstone: the index is whole.
			replicas_->put({e.group, marker->member, ReplicaList::State::live, e.path}, false);
			stored.emplace_back(e.group, marker->member);
		} else if (mine) {
			finish_tombstoned(e.path, e.group);
		} else {
			// No marker, or another group's: G's replica never was here, or finished before the path was reused.
			replicas_->erase(e.group);
		}
	}
	replicas_->flush();
	groups_->keep(stored);
}


void
DatabasePool::stop_wakes() noexcept
{
	std::lock_guard<std::mutex> lk(waker_->mtx);
	waker_->pool = nullptr;
}


// L5: on the group's loop, under the waker's lock, which must not block: the lookup reads the list off it, and the
// open is a pin's.
void
DatabasePool::wake(std::uint64_t group)
{
	replica_work_->post([this, waker = waker_, group](const task::cancel_token& stop) {
		{
			std::lock_guard<std::mutex> lk(waker->mtx);
			if (stop.requested() || waker->pool == nullptr) {
				return;
			}
		}
		std::optional<ReplicaList::Entry> entry;
		try {
			entry = replicas_->lookup(group);
		} catch (const std::exception& exc) {
			L_WARNING("A frame for the closed group {:016x} did not find its index: {}", group, exc.what());
			return;
		}
		// A found's entry stays `pending` until its replica's first open, which this frame asks for; a pending joiner
		// opens by its leader's install, and a dropping replica never wakes.
		if (entry && (entry->state == ReplicaList::State::live || (entry->state == ReplicaList::State::pending && founded(*entry)))) {
			run_detached(wake_index(std::move(entry->path)));
		}
	});
}


task::task<void>
DatabasePool::wake_index(std::string path)
{
	try {
		auto pinned = co_await catalog(path).pin_request(path, false, strata::open_intent::open);
	} catch (const std::exception& exc) {
		L_WARNING("The index {} did not wake for its group's frame: {}", repr(path), exc.what());
	} catch (const engine::Error& error) {   // no std::exception: a detached task lets nothing escape
		L_WARNING("The index {} did not wake for its group's frame: {}", repr(path), error.description());
	}
}


task::task<void>
DatabasePool::drop_local(const Endpoint& endpoint, cluster::WaitBound bound, task::cancel_token cancel, std::uint64_t only_group)
{
	co_await begin_drop(endpoint, bound, std::move(cancel), only_group);
	co_await end_drop(endpoint.path);
}


task::task<void>
DatabasePool::begin_drop(const Endpoint& endpoint, cluster::WaitBound bound, task::cancel_token cancel, std::uint64_t only_group)
{
	const std::string key = endpoint.path;
	if (!groups_ || index_io_) {
		throw engine::Error(engine::errc::invalid, "Deleting an index needs the journal and the index's own directory");
	}
	auto pinned = co_await pin(endpoint, DB_OPEN, bound, std::move(cancel));
	const auto* shard_group = pinned.entry().group();
	if (shard_group == nullptr) {
		throw engine::Error(engine::errc::invalid, "Deleting an index needs its group");
	}
	const auto group = shard_group->marker.group;
	if (only_group != 0 && group != only_group) {
		// Another incarnation's replica at the key: the delete's groups are gone from here already.
		throw engine::Error(engine::errc::not_found, "The index " + repr(key) + " holds another group than the deleted one");
	}
	{
		std::lock_guard<std::mutex> lk(drops_mtx_);
		drops_.emplace(key, group);
		drops_pending_.store(drops_.size(), std::memory_order_release);
	}
	// The pin goes back as a fenced holder's does: the index closes once its other holders let go, and the next open
	// of the key deletes it. The drop's own pin is that open, or waits for it; it finds no index there. A pin that finds
	// the index open met no close (the catalog was in another transition), so the drop hands it back again.
	if (drop_step) {
		drop_step("begin");
	}
	pinned.reopen();
}


task::task<void>
DatabasePool::end_drop(const std::string& key)
{
	for (;;) {
		IndexCatalog::pin again;
		try {
			again = co_await catalog(key).pin_request(key, false, strata::open_intent::open);
		} catch (const strata::index_not_created&) {
			break;
		} catch (...) {
			rethrow_pin_failure(key);
		}
		if (!dropping(key)) {
			break;   // deleted, and created again by a request that wanted it
		}
		catalog(key).reopen(std::move(again));
	}
}


IndexCatalog&
DatabasePool::catalog(std::string_view key) noexcept
{
	if (catalogs_.size() == 1) {
		return *catalogs_.front();
	}
	// The high bits of a multiplied hash: the catalog shards its slots by the key's own hash, which this must not
	// correlate with.
	const auto h = static_cast<std::uint64_t>(std::hash<std::string_view>{}(key)) * 0x9E3779B97F4A7C15ULL;
	return *catalogs_[static_cast<std::size_t>((h >> 32) % catalogs_.size())];
}


DatabasePool::~DatabasePool()
{
	// No wake starts from here on, and the list's posted work ends before the catalogs and the list go.
	stop_wakes();
	if (replica_work_) {
		replica_work_->wait();
	}
	at_end::assert_none("DatabasePool", detached_.load() == 0 ? std::string() : strings::format("{} detached tasks have not ended", detached_.load()));
	// The catalog is destroyed only after its shutdown ended: no pin is held and none can be taken (C24). Something
	// that holds an index past the pool (a root that holds a pin, a view kept past its pin) is reported, and debug
	// builds abort; release builds wait, since destroying the catalog under a pin would free what the pin names.
	auto& state = begin_shutdown();
	std::unique_lock<std::mutex> lk(state.mtx);
	if (!state.cv.wait_for(lk, patience_, [&] { return state.done; })) {
		lk.unlock();
		std::string left;
		for (const auto& line : busy()) {
			left += (left.empty() ? "" : "; ") + line;
		}
		at_end::assert_none("DatabasePool", left.empty() ? std::string("the index catalog's shutdown did not end") : left);
		lk.lock();
		state.cv.wait(lk, [&] { return state.done; });
	}
	state.cv.wait(lk, [&] { return state.closing == 0; });   // a closer touches the catalog until it ends
	lk.unlock();
	timer_->close();
	catalogs_.clear();
	if (replica_work_) {
		replica_work_->wait();
		replica_work_.reset();
	}
	replicas_.reset();
}


DatabasePool::Shutdown&
DatabasePool::begin_shutdown()
{
	std::lock_guard<std::mutex> lk(shutdown_mtx_);
	if (!shutdown_) {
		shutdown_ = std::make_shared<Shutdown>();
		shutdown_->pending = catalogs_.size();
		shutdown_->closing = catalogs_.size();
		for (auto& catalog : catalogs_) {
			std::thread([this, &catalog = *catalog, state = shutdown_] {
				close_groups(catalog, state);
				std::lock_guard<std::mutex> lk(state->mtx);
				--state->closing;
				state->cv.notify_all();
			}).detach();
		}
	}
	return *shutdown_;
}


bool
DatabasePool::shutdown_began()
{
	std::lock_guard<std::mutex> lk(shutdown_mtx_);
	return shutdown_ != nullptr;
}


// One partition's shutdown, on a thread of its own (docs/mechanisms/pool-shutdown.md, "Who runs it"): the closer pins
// each key of its snapshot, starts the catalog's shutdown, which closes a key once the closer lets go of it, and
// closes each pinned key's group under its turn. A turn held past a try is asked for again after the other keys'.
void
DatabasePool::close_groups(IndexCatalog& catalog, std::shared_ptr<Shutdown> state)
{
	const auto slots = catalog.snapshot();
	if (close_step) {
		close_step();
	}
	std::vector<std::pair<std::string, IndexPin>> pending;
	for (const auto& slot : slots) {
		try {
			auto pin = engine::sync_wait(pin_chore(Endpoint(slot.key)));
			if (pin) {
				std::lock_guard<std::mutex> lk(state->mtx);
				state->held.insert(slot.key);
				pending.emplace_back(slot.key, std::move(pin));
			}
		} catch (...) {   // pin_chore answers an empty pin for an open that failed: nothing is expected here
			L_WARNING("The shutdown did not pin {}: its group closes with the index", repr(slot.key));
		}
	}
	// Resumed inline by whoever releases the partition's last pin or ends its last chore.
	[](IndexCatalog& catalog, std::shared_ptr<Shutdown> state) -> Detached {
		auto result = co_await catalog.shutdown();
		std::lock_guard<std::mutex> lk(state->mtx);
		state->failed.insert(state->failed.end(), result.uncommitted.begin(), result.uncommitted.end());
		state->done = --state->pending == 0;
		state->cv.notify_all();
	}(catalog, state);
	for (bool first = true; !pending.empty(); first = false) {
		std::vector<std::pair<std::string, IndexPin>> held;
		for (auto& [key, pin] : pending) {
			std::optional<std::string> failure;
			try {
				const bool closed = engine::sync_wait([](ShardEndpoint& entry) -> task::task<bool> {
					task::deadline<engine::Host> expiry(*engine::Host::current(), std::chrono::steady_clock::now() + CLOSE_TURN_TRY, {});
					co_return co_await entry.close_for_shutdown(expiry.token());
				}(pin.entry()));
				if (!closed) {
					if (first) {
						L_WARNING("The shutdown waits for the turn of {} to close its group", repr(key));
					}
					held.emplace_back(std::move(key), std::move(pin));
					continue;
				}
			} catch (const engine::Error& exc) {
				failure = exc.description();
			} catch (const std::exception& exc) {
				failure = exc.what();
			} catch (...) {   // nothing leaves a closer's thread
				failure = "an unknown exception";
			}
			if (failure) {
				L_WARNING("The shutdown's close of the group of {} failed: {}", repr(key), *failure);
			}
			{
				std::lock_guard<std::mutex> lk(state->mtx);
				if (failure) {
					state->failed.push_back(key);
				}
				state->held.erase(state->held.find(key));
			}
			pin = IndexPin();   // the catalog's shutdown closes the key once its other holders let go
		}
		pending = std::move(held);
	}
}


namespace {

// Uncounts a detached task when its frame goes: it ends, or teardown destroys it suspended, or a closed
// control loop destroys it unrun. A parameter, so it lives in the frame from the call on.
struct Uncount {
	std::atomic<std::size_t>* n;
	explicit Uncount(std::atomic<std::size_t>& n_) noexcept : n(&n_) { }
	Uncount(Uncount&& other) noexcept : n(std::exchange(other.n, nullptr)) { }
	Uncount(const Uncount&) = delete;
	Uncount& operator=(const Uncount&) = delete;
	Uncount& operator=(Uncount&&) = delete;
	~Uncount() {
		if (n != nullptr) { n->fetch_sub(1); }
	}
};

// Counts a task posted to the control loop until its frame goes, however it goes. Every failure ends here, logged
// (docs/mechanisms/shard-rpc.md, "Detached answers"): an index that does not open is operational, never fatal.
task::task<void>
counted(task::task<void> t, Uncount done)
{
	(void)done;
	try {
		co_await std::move(t);
	} catch (const task::cancelled&) {
		L_DEBUG("A detached task was cancelled");
	} catch (...) {
		L_EXC("A detached task failed");
	}
}

}  // namespace


bool
DatabasePool::post_detached(task::task<void>& t)
{
	// Counted before the control is read: a shutdown that clears the control and then sees no task counted
	// is sure that this call read the empty control.
	detached_.fetch_add(1);
	if (auto* control = control_.load()) {
		control->spawn(counted(std::move(t), Uncount(detached_)));
		return true;
	}
	detached_.fetch_sub(1);
	return false;
}


bool
DatabasePool::register_indexes()
{
	auto* records = this->records();
	if (records == nullptr || !replicas_) {
		return true;
	}
	std::vector<std::string> disk;
	replicas_->for_each([&](const ReplicaList::Entry& e) {
		const auto index = std::string(unsharded_path(e.path).first);
		if (e.state == ReplicaList::State::live && !node_local(index)) {
			disk.push_back(index);
		}
	});
	std::sort(disk.begin(), disk.end());
	disk.erase(std::unique(disk.begin(), disk.end()), disk.end());
	const auto recorded = records->index_paths("", 0, cluster::unrequested.deadline());   // the start's registration: no request waits on it
	if (!recorded) {
		return false;
	}
	bool all = true;
	for (const auto& index : disk) {
		if (std::binary_search(recorded->begin(), recorded->end(), index)) {
			continue;
		}
		if (gates_.deleting(index)) {
			continue;   // a start's pending delete drops its files; recording it again would outlive them
		}
		if (!records->record_index(index, cluster::unrequested)) {
			// A tombstoned record (its delete drops this replica) is the root's answer: the start's leave drops it.
			all = all && records->read_index(index, cluster::unrequested).outcome == cluster::RecordRead::Outcome::deleted;
			continue;
		}
		L_INFO("Index {} registered with the root", repr(index));
		if (register_step) {
			register_step(index);
		}
	}
	return all;
}


void
DatabasePool::run_detached(task::task<void> t)
{
	if (post_detached(t)) {
		return;
	}
	// No control left: the task runs here, to its end, on the thread that starts it, which may be the shutdown
	// thread draining the control loop (a debounced commit fires there).
	engine::BlockingAllowed blocking("a detached task runs on the thread that starts it once the control is gone");
	try {
		engine::sync_wait(std::move(t));
	} catch (const task::cancelled&) {
		L_DEBUG("A detached task was cancelled");
	} catch (...) {
		L_EXC("A detached task failed");
	}
}


task::task<IndexPin>
DatabasePool::pin(const Endpoint& endpoint, int flags, const cluster::WaitBound& bound, task::cancel_token cancel, bool use)
{
	L_CALL("DatabasePool::pin({}, ({}))", repr(endpoint.to_string()), readable_flags(flags));

	engine::check_no_view_held("a pin");
	const std::string key = endpoint.path;
	const auto intent = has_db_create_or_open(flags) ? strata::open_intent::create : strata::open_intent::open;
	// A request's wait ends by its deadline; the open it waits on is the key's, unrequested (D208).
	std::optional<task::deadline<engine::Host>> expiry;
	if (auto* host = engine::Host::current(); host != nullptr && bound.requested()) {
		expiry.emplace(*host, bound.deadline(), cancel);
		cancel = expiry->token();
	}
	try {
		co_return co_await pinned(key, use, intent, std::move(cancel));
	} catch (const task::cancelled&) {
		if (expiry && expiry->expired()) {
			throw engine::Error(engine::errc::not_available, "The index " + repr(key) + " did not open by the request's deadline");
		}
		throw;
	}
}


task::task<IndexPin>
DatabasePool::pinned(const std::string& key, bool use, strata::open_intent intent, task::cancel_token cancel)
{
	IndexCatalog::pin resident;
	if (finished_.load()) {
		// A finishing node serves the indexes it has open and opens no more: a resident pin finds the index open (or
		// owed) and keeps it so while the request pin is taken; it applies nothing, so it never meets a debt.
		try {
			resident = co_await catalog(key).pin_chore(key, false, strata::open_intent::resident, cancel);
		} catch (...) {
			rethrow_pin_failure(key);
		}
		if (!resident) {
			throw engine::Error(engine::errc::not_available, "Shard is not available");
		}
	}
	try {
		co_return IndexPin(co_await catalog(key).pin_request(key, use, intent, std::move(cancel)), *this);
	} catch (...) {
		rethrow_pin_failure(key);
	}
}


task::task<IndexPin>
DatabasePool::pin_chore(const Endpoint& endpoint, task::cancel_token cancel)
{
	L_CALL("DatabasePool::pin_chore({})", repr(endpoint.to_string()));

	const std::string key = endpoint.path;
	try {
		auto pinned = co_await catalog(key).pin_chore(key, false, strata::open_intent::resident, std::move(cancel));
		if (!pinned) {
			co_return IndexPin();
		}
		co_return IndexPin(std::move(pinned), *this);
	} catch (const task::cancelled&) {
		throw;   // the caller was cancelled (a FLUSH's request): it ends, not the next key
	} catch (...) {
		// A resident pin that waited on an open that failed gets its error: there is nothing open to commit (C25).
		co_return IndexPin();
	}
}


void
IndexPin::reopen() noexcept
{
	if (pin_) {
		auto& catalog = pool_->catalog(pin_.payload().path);
		catalog.reopen(std::move(pin_));
	}
}


namespace {

const char*
state_name(strata::slot_state state) noexcept
{
	switch (state) {
		case strata::slot_state::free: return "free";
		case strata::slot_state::opening: return "opening";
		case strata::slot_state::open: return "open";
		case strata::slot_state::owed: return "owed";
		case strata::slot_state::waking: return "waking";
		case strata::slot_state::demoting: return "demoting";
		case strata::slot_state::closing: return "closing";
		case strata::slot_state::failed: return "failed";
	}
	return "?";
}

const char*
hold_name(strata::shutdown_hold why) noexcept
{
	switch (why) {
		case strata::shutdown_hold::pinned: return "pinned";
		case strata::shutdown_hold::transition: return "in a transition";
		case strata::shutdown_hold::lease_busy: return "its lease is busy";
		case strata::shutdown_hold::close_throws: return "its close throws";
		case strata::shutdown_hold::view_held: return "a view is held";
		case strata::shutdown_hold::waiting: return "waiting";
	}
	return "?";
}

}  // namespace


std::vector<std::string>
DatabasePool::busy()
{
	// The shutdown's closers pin keys of their own: the report names the other holders.
	std::multiset<std::string, std::less<>> held;
	{
		std::shared_ptr<Shutdown> state;
		{
			std::lock_guard<std::mutex> lk(shutdown_mtx_);
			state = shutdown_;
		}
		if (state) {
			std::lock_guard<std::mutex> lk(state->mtx);
			held = state->held;
		}
	}
	const auto others = [&held](const std::string& key, std::uint64_t pins) -> std::uint64_t {
		const auto mine = static_cast<std::uint64_t>(held.count(key));
		return pins > mine ? pins - mine : 0;
	};
	std::vector<std::string> lines;
	for (auto& catalog : catalogs_) {
		if (catalog->shutting_down()) {
			for (const auto& holder : catalog->shutdown_report()) {
				const auto pins = others(holder.key, holder.pins);
				const char* why = holder.why == strata::shutdown_hold::pinned && pins == 0 ? "its group is closing" : hold_name(holder.why);
				lines.push_back(strings::format("{} ({}, {} pin{}, {})", repr(holder.key), state_name(static_cast<strata::slot_state>(holder.state)), pins, pins == 1 ? "" : "s", why));
			}
			continue;
		}
		for (const auto& slot : catalog->snapshot()) {
			const auto pins = others(slot.key, slot.pins);
			if (pins != 0 || (slot.state != strata::slot_state::open && slot.state != strata::slot_state::owed && slot.state != strata::slot_state::failed)) {
				lines.push_back(strings::format("{} ({}, {} pin{})", repr(slot.key), state_name(slot.state), pins, pins == 1 ? "" : "s"));
			}
		}
	}
	return lines;
}


task::task<void>
DatabasePool::flush(task::cancel_token cancel)
{
	L_CALL("DatabasePool::flush()");

	// Every key the catalogs have, pinned resident and committed, one at a time: a task holds one turn at most.
	std::vector<IndexCatalog::slot_view> slots;
	for (auto& catalog : catalogs_) {
		auto part = catalog->snapshot();
		slots.insert(slots.end(), std::make_move_iterator(part.begin()), std::make_move_iterator(part.end()));
	}
	for (auto& slot : slots) {
		if (cancel.requested()) {
			throw task::cancelled{};   // the request left: the keys after it are not pinned
		}
		auto pinned = co_await pin_chore(Endpoint(slot.key), cancel);
		if (!pinned) {
			continue;   // closed since the snapshot: its close committed it
		}
		try {
			co_await pinned->commit(DB_OPEN | DB_WRITABLE, cluster::unrequested, cancel);   // FLUSH: its token, each turn its timeout
		} catch (const engine::Error& error) {
			L_WARNING("Flushing {} failed: {}", repr(slot.key), error.description());
		}
	}
}


void
DatabasePool::finish()
{
	L_CALL("DatabasePool::finish()");

	finished_.store(true);
	stop_wakes();
}


bool
DatabasePool::join(std::chrono::steady_clock::time_point wakeup)
{
	L_CALL("DatabasePool::join(<timeout>)");

	engine::check_may_block("DatabasePool::join");

	auto& state = begin_shutdown();
	std::unique_lock<std::mutex> lk(state.mtx);
	if (!state.cv.wait_until(lk, wakeup, [&] { return state.done; })) {
		return false;
	}
	if (!std::exchange(state.reported, true)) {
		// A key whose early close threw can be uncommitted at the catalog's close too: reported once.
		std::sort(state.failed.begin(), state.failed.end());
		state.failed.erase(std::unique(state.failed.begin(), state.failed.end()), state.failed.end());
		for (const auto& key : state.failed) {
			L_WARNING("The last commit of {} failed: its journal replays it at the next open", repr(key));
		}
	}
	return true;
}


std::pair<size_t, size_t>
DatabasePool::count()
{
	L_CALL("DatabasePool::count()");

	size_t endpoints_count = 0;
	size_t databases_count = 0;
	for (auto& catalog : catalogs_) {
		for (const auto& slot : catalog->snapshot()) {
			++endpoints_count;
			if (slot.state == strata::slot_state::open || slot.state == strata::slot_state::owed) {
				++databases_count;
			}
		}
	}
	return std::make_pair(endpoints_count, databases_count);
}


std::string
DatabasePool::__repr__() const
{
	return strings::format(STEEL_BLUE + "<DatabasePool {{finished:{}}}>", finished_.load());
}


std::string
DatabasePool::dump_databases(int level) const
{
	std::string indent;
	for (int l = 0; l < level; ++l) {
		indent += "    ";
	}

	std::string ret;
	ret += indent;
	ret += __repr__();
	ret.push_back('\n');

	for (const auto& catalog : catalogs_) {
		for (const auto& slot : catalog->snapshot()) {
			ret += indent + indent;
			ret += strings::format(STEEL_BLUE + "<Index {} ({}, {} pin{})>", repr(slot.key), state_name(slot.state), slot.pins, slot.pins == 1 ? "" : "s");
			ret.push_back('\n');
		}
	}
	return ret;
}
