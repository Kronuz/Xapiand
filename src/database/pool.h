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

#pragma once

// The index registry (docs/design/x-pool.md). DatabasePool is one strata catalog over the indexes of this
// process, keyed by path; its payload, ShardEndpoint, is the entry of one index: its engine shard over the
// catalog's index, the turn that serializes every write on it, and the WorkGroup its device work runs in. The
// catalog opens, wakes, replaces and closes; a request names an index only through an IndexPin. Nothing in it
// makes a thread wait for another: a pin is awaited as a task, and a turn is an async mutex with a deadline.

#include "cluster/deadline.h"   // for cluster::WaitBound
#include "config.h"

#include <atomic>               // for std::atomic
#include <array>                // for std::array
#include <chrono>               // for std::chrono, std::chrono::steady_clock
#include <cstddef>              // for size_t
#include <cstdint>              // for std::uint64_t
#include <exception>            // for std::exception_ptr
#include <functional>           // for std::function, std::less
#include <map>                  // for std::map
#include <memory>               // for std::shared_ptr
#include <optional>             // for std::optional
#include <mutex>                // for std::mutex
#include <string>               // for std::string
#include <utility>              // for std::pair
#include <vector>               // for std::vector

#include <sys/types.h>          // for dev_t, ino_t

#include "cluster/shard_map_view.h"  // for cluster::IndexRecords
#include "database/index_delete.h"
#include "endpoint.h"           // for Endpoints, Endpoint
#include <string_view>         // for std::string_view

#include "engine/chores.h"      // for Chores
#include "engine/document.h"    // for engine::Document
#include "engine/error.h"       // for engine::Error
#include "engine/host.h"        // for Host
#include "engine/open.h"        // for engine::default_readers_per_index
#include "engine/shard.h"       // for engine::Shard
#include "engine/sync.h"        // for engine::BlockingAllowed
#include "engine/types.h"       // for engine::rev, docid
#include "prospect/index.hh"    // for prospect::index
#include "strata/core/catalog.hh"          // for strata::catalog
#include "strata/core/resource_budget.hh"  // for strata::resource_budget
#include "strata/group/answer.hh"   // for strata::group::answer, strata::group::ack
#include "task.hh"              // for task::task, task::async_mutex, task::event

// <sys/sysctl.h> (strata's resource budget, outside Linux) defines MIN and MAX, which Xapiand's enums name.
#undef MIN
#undef MAX


using namespace std::chrono_literals;


// How long a request waits for an index's turn before it gives up with a 503 (engine::errc::busy).
constexpr double DB_TIMEOUT = 30.0;

class Shard;
class Locator;
class DatabasePool;
class IndexPin;
namespace cluster { class Groups; }
struct GroupMarker;
struct GroupMembership;
struct ShardGroup;
struct LogMeasure;
class GroupChores;
struct ShardGroupState;
class ReplicaList;

// Whether an index is the node's own: a segment starts with `.`. The root holds no record of it, and no pattern lists it.
bool node_local(std::string_view index);

class ChunkedUpload;
struct Command;
struct CommandWrite;
struct DeferredWrite;

// Where the handler placed a new numeric id (D3.3, an argument, never a document's slot): the shard among `shards`
// whose bucket it takes, above `floor`, the other shards' counters.
struct IdPlacement {
	std::size_t shard = 0;
	std::size_t shards = 1;
	std::uint64_t floor = 0;
};

class WorkPool;
class WorkGroup;
namespace engine {
class AsioHost;
}
namespace strata {
class executor;
}


// The device work of one index: each chore is an item of the index's own WorkGroup, so indexes take
// fair turns on the host's pool and a query-class chore runs ahead of a flush.
class IndexChores final : public engine::Chores {
public:
	explicit IndexChores(WorkPool& pool);
	~IndexChores() override;   // debug builds abort when a chore is still queued or running (D14)

	// Whether the group has nothing queued and nothing running. It never waits.
	bool idle() noexcept;

	// Teardown, once the loops have stopped (task's cancellation D8, phase 1): drops every index's queued chores,
	// whose awaiters resume with task::cancelled, then waits until no chore runs, at most until `limit`; false
	// when one still runs then. A task left suspended on a stopped loop is destroyed afterwards, by its scheduler.
	static bool cancel_all(std::chrono::steady_clock::time_point limit) noexcept;

	IndexChores(const IndexChores&) = delete;
	IndexChores& operator=(const IndexChores&) = delete;

	task::task<void> run(engine::ChoreClass cls, std::function<void()> fn) override;

	WorkGroup& group() noexcept {
		return *group_;
	}

private:
	WorkPool& pool_;
	std::unique_ptr<WorkGroup> group_;
	IndexChores* prev_ = nullptr;   // the list of every IndexChores alive, under its lock
	IndexChores* next_ = nullptr;
	std::atomic<std::size_t> awaited_{0};   // chores whose awaiter has not resumed yet
};


// Holds an index's turn. The turn covers an operation's proposal (or apply) and its revision update as one unit,
// so writes reach the index's log in the order they were prepared. A task holds one turn at most
// (checked in debug builds when its host counts them). Its release checks the index in first
// (strata's checkout contract): finished merges are published and released views freed (x-pool D5).
class Turn {
public:
	Turn() noexcept = default;
	Turn(task::async_mutex::guard guard, int* held, prospect::index* index = nullptr) noexcept;
	Turn(Turn&& other) noexcept;
	Turn& operator=(Turn&& other) noexcept;
	Turn(const Turn&) = delete;
	Turn& operator=(const Turn&) = delete;
	~Turn();

	explicit operator bool() const noexcept {
		return static_cast<bool>(guard_);
	}
	void release() noexcept;

private:
	task::async_mutex::guard guard_;
	int* held_ = nullptr;
	prospect::index* index_ = nullptr;
};


/*
 *  ____        _        _                    _____           _             _       _
 * |  _ \  __ _| |_ __ _| |__   __ _ ___  ___| ____|_ __   __| |_ __   ___ (_)_ __ | |_
 * | | | |/ _` | __/ _` | '_ \ / _` / __|/ _ \  _| | '_ \ / _` | '_ \ / _ \| | '_ \| __|
 * | |_| | (_| | || (_| | |_) | (_| \__ \  __/ |___| | | | (_| | |_) | (_) | | | | | |_
 * |____/ \__,_|\__\__,_|_.__/ \__,_|___/\___|_____|_| |_|\__,_| .__/ \___/|_|_| |_|\__|
 *                                                             |_|
 */

// The largest blob a streamed upload stores; past it the request is answered 413.
inline constexpr std::uint64_t STORED_UPLOAD_LIMIT = 0xFFFFFFFFull - 1024;


// One index's entry (docs/design/x-pool.md D1): the catalog's payload, built in place by the open (open_payload,
// which recovers the index's group) and destroyed by the close, before the index. It holds what the catalog does not: the
// turn, the device chores, the engine shard over the borrowed index, the revision, the commit's flight and the
// group. It is valid only under a pin.
class ShardEndpoint : public Endpoint
{
	friend Shard;
	friend DatabasePool;
	friend struct PoolTestAccess;  // tests/test_pool.cc

	DatabasePool& database_pool;

	std::atomic<engine::rev> revision;

	mutable std::mutex mtx;  // commit_flight_, uuid_ (O(1) sections, no I/O)

	// Every write on the index takes this turn: a write's proposal and revision update, a refresh,
	// a commit. A turn is held only under a pin, so with no pin it is free (the catalog's commit chore).
	task::async_mutex turn;
	std::unique_ptr<engine::Chores> chores;  // an IndexChores: the device chores while no group is open
	// While the group is open, the engine's chores run on the group's chore (journal-durability.md "Who writes the
	// index"): a replica's apply runs there in no turn.
	std::unique_ptr<GroupChores> group_chores_;
	engine::Chores& index_chores() noexcept;
	// The open group's chores take the engine's (after its open), and hand them back (after its close).
	void group_chores_on();
	void group_chores_off() noexcept;

	// The engine shard over the catalog's index and its views' handle, made by the open and never replaced: a
	// fenced index is replaced by the catalog with a new entry (x-pool D2).
	prospect::index::reader_handle readers_;
	std::unique_ptr<engine::Shard> engine_;
	prospect::index* index_ = nullptr;  // the catalog's, for the turn's check-in

	// Written only under the turn (or by the catalog's commit chore, which no pin can overlap), except that the
	// group's chore marks both for an apply that freed a file (ShardApplication::freed).
	std::atomic_bool modified;              // applied since the last commit
	std::atomic<std::uint64_t> applied_;    // the writes applied so far (a position of the commits)
	std::uint64_t committed_ = 0;           // the writes the last commit covered
	// The files the group's chore freed (ShardApplication::freed) and how many the last commit_group's checkpoint
	// covered (under the turn): only a group checkpoint unlinks them, so the engine's commit keeps their mark.
	std::atomic<std::uint64_t> freed_{0};
	std::uint64_t freed_covered_ = 0;
	// The id counter (docs/design/one-id.md): the largest numeric id the shard holds or issued, and whether it moved
	// since the last commit, which persists it.
	std::uint64_t id_high_ = 0;
	bool id_high_moved_ = false;
	// With a group, the counter as the log holds it: a write that moves it past this carries it in its command.
	std::uint64_t id_high_logged_ = 0;
	void raise_id_high(std::uint64_t id) noexcept;
	// The ready point per term (journal-durability.md): the leadership term this replica's ready point ran in (the
	// log's id counter, open commands aborted), 0 when it never ran (opened at a replica that did not lead). Under
	// the turn. A write in another term runs it again first; a write at a replica that does not lead is refused
	// not_leader naming the leader it knows.
	std::uint64_t ready_term_ = 0;
	// Set by a RESTORE slice once its turn ran ensure_ready(): the slice's writes skip it, and the slice compares the
	// group's term with ready_term_ once before it proposes.
	bool ready_in_turn_ = false;
	// The ready point's state, read at the leader's barrier: the counter the log holds and the commands left open.
	void ready_at(const ShardGroupState& state, prospect::index& applied, std::vector<std::uint64_t>& left_open, std::string& high);
	void raise_to_log(const std::string& high);
	task::task<void> ensure_ready();

	// The commit in flight, if any: a write at or below `covers` joins it.
	struct CommitFlight;
	std::shared_ptr<CommitFlight> commit_flight_;  // under mtx

	// A write failed as only a fresh open fixes (fenced, corrupt): every use that ends hands its pin back, so the
	// catalog replaces the index once its holders let go (x-pool D2).
	std::atomic_bool stale_{false};
	void note_failure(const engine::Error& error) noexcept;

	// The index's replication group, a lone voter (cluster-release D2) over the slot's directory and index (D169);
	// none while the pool has no journal. The open opens it last; close_group closes it.
	std::unique_ptr<ShardGroup> group_;
	// Set by the group's close, which runs once: early, by the pool's shutdown under the turn (close_for_shutdown),
	// or by the catalog's close_payload with no pin held. Read under the turn, which it refuses from then on.
	bool group_closed_ = false;
	void close_group();
	// The pool's shutdown, before the catalog's close chore (docs/mechanisms/pool-shutdown.md): under the index's turn,
	// the group's close catches its applies up and stops them, so no apply reads off the lease the chore holds. False
	// when the turn did not come before `cancel` (the closer asks again later); true once the group is closed.
	task::task<bool> close_for_shutdown(task::cancel_token cancel);

	// A request's commit with a group: the group's checkpoint (D16), awaited from the request, under the turn.
	task::task<bool> commit_group();
	// The group's checkpoint in a turn of its own, for a proposer that holds the pin and no turn (ShardGroup's
	// checkpoint_in_turn, T1): its turn waits until the turn timeout or the proposer's token.
	task::task<void> checkpoint_in_turn(task::cancel_token cancel);

	// A document write, under the turn: prepared on the engine, then applied by the group on every voter in log
	// order (cluster-release D3) and acknowledged at quorum, or applied on the engine when the index has no group.
	// Through the group, the document's stored blobs travel in its command (D3), and `upload`, if any, is the
	// chunked upload whose final entry the write is (D12). With `deferred`, the prepared write and its blobs are left
	// there for a RESTORE's batch command (D17), the document unencoded, and nothing is proposed; the result is
	// prepare's prediction. `at_placement`
	// (ack=none, D4) answers once the command is placed in the log, before it applies: the result is the key alone,
	// with no docid or version, and the next holder of the turn waits for the apply (take_turn).
	task::task<engine::WriteResult> write_document(engine::Shard& eng, engine::WriteOp op, engine::docid did, std::string key, engine::Document* doc, engine::WriteArgs args, ChunkedUpload* upload = nullptr, DeferredWrite* deferred = nullptr, bool at_placement = false);

	// A write answered at its placement (ack=none) has not applied yet: whoever takes the turn next waits until the
	// group applied it, so a prepare or a written read sees it. Under the turn.
	bool unapplied_ = false;
	// The turn holder's token (its request's) and bound, set by take_turn: its proposals end by both. Under the turn.
	task::cancel_token turn_cancel_;
	cluster::WaitBound turn_bound_ = cluster::unrequested;
	// A command proposed in the turn (an upload's final entry when `upload`), or an entry encoded already (a RESTORE
	// batch's), under its holder's token, its quorum wait also by its bound's deadline (pool-shutdown.md, "A deposed
	// turn holder"). A proposal either ended may still land, an unknown outcome, so the turn's next holder waits for
	// the group's apply, as after an ack=none write.
	task::task<strata::group::answer> propose_in_turn(const Command& command, strata::group::ack level, ChunkedUpload* upload = nullptr);
	task::task<strata::group::answer> propose_in_turn(std::string entry, strata::group::ack level);
	template <class Propose>
	task::task<strata::group::answer> placed_in_turn(Propose propose);
	// When a turn, or the commit flight a caller joins instead, stops waiting: the pool's turn timeout from now, or
	// `bound`'s deadline when requested and earlier.
	std::chrono::steady_clock::time_point turn_deadline(const cluster::WaitBound& bound) const;

public:
	// leadership() reads by ensure_ready(), and a seam that moves the term a slice reads before it proposes (tests only).
	static inline std::atomic<std::uint64_t> leadership_reads{0};
	static inline std::atomic<bool> seam_term_moves{false};
	// The checkpoints commit_group ran, every index's, and the commits a request ran (Shard::commit: not the
	// autocommit's) that checkpointed or joined a checkpoint (tests only).
	static inline std::atomic<std::uint64_t> group_checkpoints{0};
	static inline std::atomic<std::uint64_t> requested_checkpoints{0};
	// The chores a RESTORE slice encodes its deferred writes in, at most (indexing-throughput T3), and its seams
	// (tests only): finalise in prepare, as a write that is not deferred does; a deferred write whose encode throws
	// (its index in the slice, -1 none); an encode chore that fails as a cancelled one does (its index, -1 none);
	// and every write the slices batch, encoded
	// alone with its docid cleared, into `seam_tapped` while `seam_tap` is set. `seam_finalise_tree` edits every
	// record's version through the MsgPack tree, the reference the packed patch is checked against.
	static inline std::atomic<unsigned> encode_chores{4};
	static inline std::atomic<bool> seam_finalise_in_prepare{false};
	static inline std::atomic<bool> seam_finalise_tree{false};
	static inline std::atomic<int> seam_encode_throws_at{-1};
	static inline std::atomic<int> seam_encode_chore_fails{-1};
	static inline std::atomic<bool> seam_tap{false};
	static inline std::mutex seam_tap_mtx;
	static inline std::vector<std::string> seam_tapped;
	ShardEndpoint(DatabasePool& database_pool, std::string_view path);
	ShardEndpoint(const ShardEndpoint&) = delete;
	ShardEndpoint& operator=(const ShardEndpoint&) = delete;

	~ShardEndpoint();   // debug builds abort when `outstanding()` is not empty (D14)

	// The index's replication group, or null when the pool has no journal. Valid under a pin.
	ShardGroup* group() const noexcept {
		return group_.get();
	}

	// What still uses the entry, or empty: the turn (held or awaited).
	std::string outstanding();

	// What a turn is taken for: `chore`, the autocommit's checkpoint (its commit, its merges' settle), serves no read,
	// prepares nothing and answers no request; `shutdown`, the pool's shutdown closing the group, whose close catches
	// up with no peer; `any` is every other holder's, a request's COMMIT and FLUSH included.
	enum class TurnUse { any, chore, shutdown };

	// The index's turn, under the caller's pin: awaits the turn until the pool's turn timeout (DB_TIMEOUT) or the
	// request's deadline (`bound`'s, when requested), the earlier, and answers engine::errc::busy when it does not come,
	// or task::cancelled when `cancel` (the request's token) is requested first.
	// A write left unapplied by the last holder (ack=none) applies before the turn is answered, except for the
	// autocommit's checkpoint at a replica that does not lead, which awaits no peer (docs/mechanisms/shard-checkpoint.md),
	// and the shutdown's. Once the group closed, the turn answers engine::errc::not_available.
	task::task<Turn> take_turn(int flags, cluster::WaitBound bound, task::cancel_token cancel, TurnUse use = TurnUse::any);

	// Awaits until the index's group applied everything committed before the call (cluster-release D4: a
	// linearizable read's barrier, an ack=none write's apply); nothing without a group. The group's read ends by
	// `bound` (engine::errc::not_available past it) or `cancel` (task::cancelled).
	task::task<void> caught_up(cluster::WaitBound bound, task::cancel_token cancel);

	// Awaits a refresh when something was applied since the last one, so a read sees it (a turn and a
	// query chore); nothing otherwise.
	task::task<void> fresh(int flags, cluster::WaitBound bound, task::cancel_token cancel);

	// The engine, for a caller that holds a pin.
	engine::Shard& engine();

	// Commits what is applied in one turn: the group's checkpoint, or the engine's commit without a group. A write
	// that a commit already in flight covers joins it, unless that one's turn skipped the ack=none barrier this one
	// takes. True when a commit made a new revision. `cancel` ends the wait for the turn (a FLUSH's request); `use` is
	// the turn's (the autocommit's is `chore`).
	task::task<bool> commit(int flags, cluster::WaitBound bound, task::cancel_token cancel, TurnUse use = TurnUse::any);

	// In a turn of its own: publishes the merges that finished and syncs their output when nothing else is
	// uncommitted (no revision). True while a merge is still pending or its output unsynced (x-pool D8).
	task::task<bool> settle_merges(int flags);

	engine::rev get_revision() const;
	void set_revision(engine::rev revision);

	// Applied since the last commit.
	bool is_modified() const {
		return modified.load(std::memory_order_relaxed);
	}

	// The engines whose chores run inline right now, across entries: each a worker's writes (InlineEngine).
	static int engines_inline() noexcept {
		return engines_inline_.load(std::memory_order_relaxed);
	}

	// The engine's uuid; the group's id is its first 8 bytes.
	std::string uuid() const {
		std::lock_guard<std::mutex> lk(mtx);
		return uuid_;
	}

	std::string __repr__() const;

private:
	std::string uuid_;  // set by the open, under mtx

	// The open's work on the catalog's index (open_payload, x-pool D6): the engine shard over it, the blob
	// storage with chores inline, then the group over `directory` and the index, recovered from its journal. The slot is
	// `opening`, so no pin sees any of it first.
	void open_blocking(kronuz::journal::IO& directory, prospect::index& index);
	// The open's refusals, each logged once with its cause: an index that holds state whose group the journal lacks
	// (nothing touched), and a failure after the group opened (the group closed first, on its loop).
	void refuse_without_journal(cluster::Groups& groups, const GroupMarker& marker, kronuz::journal::IO& directory, prospect::index& index);
	[[noreturn]] void refuse_opened_group(std::exception_ptr failed);

	// The catalog's commit chore (x-pool D7, C24): runs with no pin held, under the chore's lease, at the bound
	// close, at shutdown, in a replace close and in a demotion that only syncs a merge's output. With nothing
	// applied since the last commit it makes no revision (C25). An open group's index commits nothing here: its
	// checkpoint takes the lease this chore holds (D169), so the chore schedules commit_group, and the group's close
	// commits at shutdown and in a replace (docs/mechanisms/journal-durability.md, "Commit").
	void commit_blocking();
	// How commit_blocking schedules an open group's commit: the autocommit when empty (tests replace it).
	static inline std::function<bool(const Endpoint&)> schedule_group_commit;

	// A worker's writes on the engine, under the turn or with no pin (commit_blocking, a RESTORE's apply slice):
	// the engine's chores run inline and blocking is allowed while it lives; it restores the entry's chores on every
	// exit, a throw included.
	class InlineEngine {
	public:
		InlineEngine(ShardEndpoint& entry, const char* why);
		~InlineEngine();
		InlineEngine(const InlineEngine&) = delete;
		InlineEngine& operator=(const InlineEngine&) = delete;

	private:
		ShardEndpoint& entry_;
		engine::BlockingAllowed blocking_;
	};
	static inline std::atomic<int> engines_inline_{0};

	// The operations of a write, which run under the index's turn on the engine. A write is proposed through the
	// group (or applied without one) and counted here.
	// `at_placement` is write_document's (ack=none).
	task::task<engine::WriteResult> do_add(engine::Shard& eng, engine::Document&& doc, bool version_, bool at_placement = false);
	task::task<engine::WriteResult> do_replace(engine::Shard& eng, engine::docid shard_did, engine::Document&& doc, bool version_, bool must_exist = false, ChunkedUpload* upload = nullptr, bool at_placement = false);
	task::task<engine::WriteResult> do_replace_term(engine::Shard& eng, const std::string& term, engine::Document&& doc, bool version_, ChunkedUpload* upload = nullptr, DeferredWrite* deferred = nullptr, bool at_placement = false, IdPlacement placement = {});
	task::task<void> do_delete(engine::Shard& eng, engine::docid shard_did, std::optional<engine::rev> expected_ = std::nullopt, bool at_placement = false);
	task::task<void> do_delete_term(engine::Shard& eng, const std::string& term, std::optional<engine::rev> expected_ = std::nullopt, bool at_placement = false);
	task::task<void> do_set_metadata(engine::Shard& eng, const std::string& key, const std::string& value);
	task::task<void> do_add_spelling(engine::Shard& eng, const std::string& word, engine::termcount freqinc);
	task::task<engine::termcount> do_remove_spelling(engine::Shard& eng, const std::string& word, engine::termcount freqdec);
	task::task<bool> do_commit(engine::Shard& eng);

	// A stored blob's record in the group's file set (D16), read where apply wrote it. Raises invalid without a group.
	std::string storage_read_blocking(const Locator& locator);
};


// The catalog of this process's indexes (strata's, docs/mechanisms/catalog.md), keyed by path.
using IndexCatalog = strata::catalog<prospect::index, ShardEndpoint>;


// A pin on an index (docs/design/x-pool.md D3): while held, the index stays open and its entry valid. Taken with
// `co_await pool.pin(...)`, before any view the request takes (D4). Outside the registry, it is the only way
// Xapiand names an index.
class IndexPin {
	IndexCatalog::pin pin_;
	DatabasePool* pool_ = nullptr;

	friend DatabasePool;
	friend struct PoolTestAccess;  // tests/test_pool.cc
	IndexPin(IndexCatalog::pin pin, DatabasePool& pool) noexcept : pin_(std::move(pin)), pool_(&pool) { }

public:
	IndexPin() noexcept = default;
	IndexPin(IndexPin&&) noexcept = default;
	IndexPin& operator=(IndexPin&&) noexcept = default;

	explicit operator bool() const noexcept {
		return static_cast<bool>(pin_);
	}

	// The index's entry, valid for the pin's life only.
	ShardEndpoint& entry() const noexcept {
		return pin_.payload();
	}
	ShardEndpoint* operator->() const noexcept {
		return &pin_.payload();
	}

	// The registry the pin is of; null for an empty pin.
	DatabasePool* pool() const noexcept {
		return pin_ ? pool_ : nullptr;
	}

	// The holder of an index that cannot go on (fenced, or failing as only a fresh open fixes) hands its pin back:
	// the catalog replaces the index once its other holders let go, and the holder pins again by key (x-pool D2).
	void reopen() noexcept;

	void release() noexcept {
		pin_.release();
	}
};


/*
 *  ____        _        _                    ____             _
 * |  _ \  __ _| |_ __ _| |__   __ _ ___  ___|  _ \ ___   ___ | |
 * | | | |/ _` | __/ _` | '_ \ / _` / __|/ _ \ |_) / _ \ / _ \| |
 * | |_| | (_| | || (_| | |_) | (_| \__ \  __/  __/ (_) | (_) | |
 * |____/ \__,_|\__\__,_|_.__/ \__,_|___/\___|_|   \___/ \___/|_|
 *
 */

// The catalog's sweep (x-pool D8, D13): how often it runs, how long an unpinned index idles before it is demoted, then
// closed, and how long a missing index's negative entry stays. Zero keeps strata's default (1 s, 30 s, 10 min, 10 s).
struct IndexSweep {
	std::chrono::nanoseconds period{0};
	std::chrono::nanoseconds demote_idle{0};
	std::chrono::nanoseconds close_idle{0};
	std::chrono::nanoseconds negative_ttl{0};
};


class DatabasePool {
	friend ShardEndpoint;
	friend IndexPin;
	friend struct PoolTestAccess;  // tests/test_pool.cc

	std::atomic_bool finished_;

	// pin()'s wait on the catalog, ended by `cancel`.
	task::task<IndexPin> pinned(const std::string& key, bool use, strata::open_intent intent, task::cancel_token cancel);

	// The host's workers: one pool for every index, each index a group on it; the catalog's chores and the
	// indexes' background work run on the executor over it. The catalogs' transitions run on threads of their own,
	// since one blocks its thread until the group's open or close ends, which waits on that work.
	std::unique_ptr<WorkPool> work_pool_;
	std::unique_ptr<WorkPool> transition_pool_;
	std::unique_ptr<strata::executor> executor_;

	// Where tasks started by a timer run (the control loop); null runs them to their end on the calling thread.
	std::atomic<engine::Host*> control_;

	std::atomic<double> turn_timeout_;                  // seconds a turn may be awaited before the request is told `busy`
	std::atomic<std::uint64_t> buffered_docs_cap_;      // documents an index buffers before a write owes a flush; 0: the index's own bound
	std::atomic<std::size_t> readers_per_index_;        // the views of one index held at once (strata R4.1's reader_records)
	std::atomic<std::size_t> detached_;                 // tasks posted to the control loop that have not ended
	std::size_t soft_open_ = 0;                         // the catalogs' soft_open together (D11)
	std::chrono::milliseconds patience_{30s};           // how long the destructor waits for the shutdown before debug builds abort
	// The IO of an index's files, by the index's path; empty: a PosixIO on <path>/strata. Set before the first pin.
	std::function<std::unique_ptr<kronuz::journal::IO>(const std::string& path)> index_io_;
	// The IO of an index's own directory, where its group marker lives, by the index's path; empty: a PosixIO on it.
	std::function<std::unique_ptr<kronuz::journal::IO>(const std::string& path)> marker_io_;
	// The node's journal host the indexes' groups run on (shard-group-host D1), once set; it outlives the catalogs.
	cluster::Groups* groups_ = nullptr;
	std::string journal_;   // its directory, lexically normal, without a trailing separator
	std::optional<std::pair<dev_t, ino_t>> journal_id_;   // its directory's device and inode, read once at set_groups
	std::atomic<std::size_t> log_bytes_;                  // the log's bound in bytes a group opens with
	std::mutex closed_mtx_;
	std::map<std::uint64_t, std::string> closed_;          // a group's last close's record in this process, under closed_mtx_
	// The open groups' measures by key, from the open's end to the close's start (measure_open).
	std::mutex measures_mtx_;
	std::map<std::string, LogMeasure*, std::less<>> measures_;   // under measures_mtx_

	// The catalogs' timer (on the control loop), their budget, their shutdown, and the catalogs, in the order they
	// are made: the catalogs go first, once the timer has run what is still armed (their destructors wait for them).
	struct Timer;
	std::shared_ptr<Timer> timer_;
	std::unique_ptr<strata::resource_budget> budget_;
	struct Shutdown;
	std::mutex shutdown_mtx_;
	std::shared_ptr<Shutdown> shutdown_;  // under shutdown_mtx_
	std::atomic<cluster::IndexRecords*> records_{nullptr};
	// One catalog per pool partition (cheap-reopen D1, strata cold-tier D4): each runs its transitions in a lane of
	// its own, so opens and closes of different partitions run at once. A key's partition is a hash of the key.
	std::vector<std::unique_ptr<IndexCatalog>> catalogs_;

	IndexCatalog::host make_host(std::size_t soft_open, const IndexSweep& sweep);

	// Starts the shutdown once (docs/mechanisms/pool-shutdown.md): a closer thread per partition closes its open groups,
	// then starts the catalog's shutdown, which ends on the thread that releases the last pin or chore.
	Shutdown& begin_shutdown();
	// Whether begin_shutdown ran: no index opens from then on (h.resolve), so every open the closers' snapshot
	// misses is refused. Read under shutdown_mtx_, which orders it with the closers' start.
	bool shutdown_began();
	void close_groups(IndexCatalog& catalog, std::shared_ptr<Shutdown> state);

	// The indexes a drop closed and whose next open deletes them, by key, with their groups (docs/mechanisms/index-delete.md).
	std::mutex drops_mtx_;
	std::map<std::string, std::uint64_t, std::less<>> drops_;   // under drops_mtx_
	std::atomic<std::size_t> drops_pending_{0};                 // drops_.size(), read by every open without the lock

	// The node's replica list (docs/design/shard-group-host/start-store.md), opened at set_groups, and the work its
	// checkpoints and the wake's lookups run as (L5, L6).
	std::function<std::shared_ptr<kronuz::journal::IO>(const std::string& directory)> replica_io_;
	std::unique_ptr<strata::executor::group> replica_work_;
	// The wake hook's way to the pool: the host's loops outlive the pool, so finish() and the destructor cut it.
	struct Waker {
		std::mutex mtx;
		DatabasePool* pool = nullptr;   // under mtx
	};
	std::shared_ptr<Waker> waker_ = std::make_shared<Waker>();
	void stop_wakes() noexcept;
	std::unique_ptr<ReplicaList> replicas_;
	// The list's IO: a new list is made beside its directory and renamed into place, so a crash leaves none or a whole one.
	std::shared_ptr<kronuz::journal::IO> open_replica_io(const std::string& directory);
	// L4: at set_groups, each entry in flight checked against its marker, and every live replica stored.
	void start_replicas();
	// L5: a frame for the closed `group` opens its index, found in the list off the loop.
	void wake(std::uint64_t group);
	task::task<void> wake_index(std::string path);

	// The drop `key` owes, taken by the open that pays it; none when it owes none.
	std::optional<std::uint64_t> take_drop(std::string_view key);
	bool dropping(std::string_view key);
	// A drop's deletion, in the open of `path` after its close: its `dropping` entry, its tombstone, then the files move
	// to the dropped directory, and the group, the files, the tombstone and the entry go (docs/mechanisms/index-delete.md).
	void drop_files(const std::string& path, std::uint64_t group);
	// D5's found and join on this node (join-leave.md): the replica `marker` at `path`. A marker the list does not name
	// there, with no engine directory, is a leftover of a found that never answered, and is replaced. Of a listed one:
	// the same replica's live marker is a retry (the chain made whole), and with `adopt` (a found's) any listed live
	// marker is, given back in `marker`; another live marker, or a drop of one not finished, refuses `path`. A row for
	// the group with no marker refuses `held`. Else the chain and the marker are written, the `pending` entry carrying
	// the marker's bytes is the found's one durability point, then the engine's directory and the syncs (L3, C1).
	enum class Placed { written, again, path, held };
	Placed place_replica(const std::string& path, GroupMarker& marker, bool adopt = false);
	// A path's founders one at a time (an open's found and a placement's): its check and its write are one step.
	std::array<std::mutex, 64> placing_mtx_;
	// The marker at `path`, and whether the list names it there; an undecodable one is `torn`. A missing directory
	// holds none, with no IO built (pool.cc).
	struct Held;
	Held held_marker(const std::string& path);
	// The IO a found writes its marker and syncs its directories through: plain-mode syncs (C1).
	std::unique_ptr<kronuz::journal::IO> staging_io(const std::string& path);
	std::optional<dev_t> list_device_;   // the replica list directory's device, read once at set_groups
	// The steps past the tombstone: the move, then finish_moved.
	void move_files(const std::string& path, std::uint64_t group);
	void finish_moved(const std::string& path, std::uint64_t group);
	// The group's rows, then its moved files; false when the journal still holds the group open, files kept.
	bool finish_dropped(const std::string& at, std::uint64_t group);
	// At start, a `dropping` entry whose tombstone a crash left (D8's tombstone row): the steps still owed run.
	void finish_tombstoned(const std::string& path, std::uint64_t group);
	// At set_groups: claims the gate of each delete a crash left pending, before anything is served, and posts its
	// finish to the control loop (index_delete::finish).
	void finish_index_deletes();

	IndexGates gates_;

public:
	// `database_pool_size` is the open indexes the catalog's sweep keeps (soft_open). `readers_per_index` is the
	// views of one index the host's threads hold at once (a search holds one per index it reads); a read past it
	// answers busy (503). The catalog's timers run on `timers`, the control loop, which outlives the pool.
	DatabasePool(engine::AsioHost& timers, size_t database_pool_size, unsigned work_threads = 0, size_t readers_per_index = engine::default_readers_per_index, IndexSweep sweep = {});
	~DatabasePool();

	DatabasePool(const DatabasePool&) = delete;
	DatabasePool(DatabasePool&&) = delete;
	DatabasePool& operator=(const DatabasePool&) = delete;
	DatabasePool& operator=(DatabasePool&&) = delete;

	WorkPool& work_pool() noexcept {
		return *work_pool_;
	}
	strata::executor& executor() noexcept {
		return *executor_;
	}
	// The catalog of the partition `key` falls in.
	IndexCatalog& catalog(std::string_view key) noexcept;
	// The partitions, each a catalog: the work pool's threads, at most 8, and at most one per 16 indexes of
	// soft_open, so a small pool is one partition.
	std::size_t partitions() const noexcept {
		return catalogs_.size();
	}
	IndexCatalog& partition(std::size_t i) noexcept {
		return *catalogs_[i];
	}

	// The root's index records (docs/mechanisms/distributed-search.md, "Patterns from the root"): an index's create
	// and delete go through them. Null (a TLS-off build, a pool a test makes) records nothing. The cluster side sets
	// it before the node serves and outlives every call.
	void set_records(cluster::IndexRecords* records) noexcept {
		records_.store(records, std::memory_order_release);
	}
	cluster::IndexRecords* records() const noexcept {
		return records_.load(std::memory_order_acquire);
	}

	// Blocking, once at a start before the node serves: records each index the replica list holds live and the root
	// holds no record of, but for one a pending delete holds (L7: no directory is walked). Idempotent; false when the
	// root did not record them all.
	bool register_indexes();
	// Test seam: called after each index registers, with its path (a crash test kills the process there). Set before
	// the node starts.
	static inline std::function<void(std::string_view path)> register_step;
	// Test seam: called at each durable step of a create, with the step's name and the replica's path (`recorded`,
	// `marker`, `pending`, `strata`, `row`); a crash test kills the process there. Set before the node starts.
	static inline std::function<void(std::string_view step, std::string_view path)> create_step;
	// Test seam: awaited as a found or a join begins (`found`, `join`), with the replica's path; a test holds the call
	// there, or throws to fail it.
	static inline std::atomic<task::task<void> (*)(std::string_view call, std::string path)> replica_step{nullptr};

	// The open indexes the sweep keeps (soft_open): the pool size, at most what the descriptors' soft cap holds (D11).
	std::size_t soft_open() const noexcept {
		return soft_open_;
	}

	// Its owner clears the control when the loop's scheduler closes, not before: a detached task run on the thread
	// that drains the loop could wait for a task of that loop.
	void set_control(engine::Host* control) noexcept {
		control_.store(control, std::memory_order_release);
	}

	void set_turn_timeout(double seconds) noexcept {
		turn_timeout_.store(seconds, std::memory_order_relaxed);
	}

	// Resizes the records of the indexes opened from now on (a test sizing them small).
	void set_readers_per_index(size_t records) noexcept {
		readers_per_index_.store(records, std::memory_order_relaxed);
	}

	void set_buffered_docs_cap(std::uint64_t cap) noexcept {
		buffered_docs_cap_.store(cap, std::memory_order_relaxed);
	}

	// The node's journal host: every index opened from here on is a shard group on it, named by its marker (D3).
	// Set before the first pin. An index path at or inside its directory is refused (errc::invalid) before anything
	// is created: by name first, and on a path that does not open, by the identity of its deepest existing ancestor.
	void set_groups(cluster::Groups& groups);

	cluster::Groups* groups() const noexcept {
		return groups_;
	}

	// The replica list, set_groups' (null before): `<journal>.replicas`.
	ReplicaList* replicas() const noexcept {
		return replicas_.get();
	}
	std::string replica_directory() const;
	// Gives the replica list another IO (a test's faultfs), by its directory; set before set_groups.
	void set_replica_io(std::function<std::shared_ptr<kronuz::journal::IO>(const std::string& directory)> io) {
		replica_io_ = std::move(io);
	}
	// At a shard's open, once its group is stored: a replica this process founded turns `live` (L3), off the open on
	// the list's worker, once its marker's file is durable.
	void listed_live(std::uint64_t group);

	// The log's bound in bytes the groups open with (LOG_BYTES); a test shrinks it before a group opens.
	std::size_t log_bytes() const noexcept { return log_bytes_.load(std::memory_order_relaxed); }
	void log_bytes(std::size_t bytes) noexcept { log_bytes_.store(bytes, std::memory_order_relaxed); }

	// The open groups' measures (docs/mechanisms/shard-checkpoint.md), for an autocommit that holds no pin: a resident
	// pin answers empty for a slot `closing`, whose close may be refused and keep the group. measure_open lists the
	// key's measure at the open's end, measure_closed unlists it (when it is still the one listed) before the group
	// closes, and settled_unpinned settles a failed attempt on the measure listed, under the lock that unlisting takes:
	// true when it owes again, which the caller schedules. No call leaves the listing while its lock is held.
	void measure_open(std::string_view key, LogMeasure& measure);
	void measure_closed(std::string_view key, const LogMeasure& measure) noexcept;
	bool settled_unpinned(std::string_view key);

	// A group's record its close kept, taken by its next open in this process; nullopt erases it.
	std::optional<std::string> take_closed(std::uint64_t group);
	void keep_closed(std::uint64_t group, std::optional<std::string> record);

	// Founds the group of the index at `path` (D3, D5, founders at rf 1): the root's record names its group, else the
	// node picks one; its `pending` entry is durable before the directory chain, and the marker before any row of it.
	// A marker already there is the answer. The root is asked until `bound`'s deadline.
	GroupMarker found(const std::string& path, const cluster::WaitBound& bound);

	// D5's join on the joiner (docs/design/shard-group-host/join-leave.md, the joiner's table): the replica (G, m) of
	// `joining` at `path`, its `pending` entry durable before the directory chain and the marker, then stored closed
	// so the leader's frames wake it. A retry answers as the first did. This node holding G as another member m0 joins
	// only when `membership` attests m0 gone (member_gone), leaving m0 first; else it refuses `member`.
	enum class JoinAnswer { ok, path, held, member };
	// D5's found on a founder (join-leave.md, the founder's table): the replica of `group` at shard incarnation
	// `incarnation` at `path`, once the root's record, read at or past `root_index`, names that group and this node a
	// voter of the shard; else `record`, or `unknown` with no root answer, and nothing is written. A retry answers ok.
	enum class FoundAnswer { ok, path, held, record, unknown };
	task::task<FoundAnswer> found_replica(std::string path, std::uint64_t group, std::uint64_t incarnation, std::uint64_t root_index, cluster::WaitBound bound);
	task::task<JoinAnswer> join_replica(std::string path, GroupMarker joining, std::uint64_t node, GroupMembership membership);
	// D5's leave (the removed member's table): this node's replica of `group` leaves when it is `member`, as a drop of
	// its index without the root's record; a stale member or no replica answers done with nothing changed.
	task::task<void> leave_replica(std::uint64_t group, std::uint64_t member);
	// Positive evidence from a scan or a `members` answer: this node's replica of `group` leaves when `membership`
	// attests its member gone; it keeps otherwise (B43). True when it left.
	task::task<bool> check_member(std::uint64_t group, std::uint64_t node, GroupMembership membership);

	// The IO of the index's own directory at `path`, where its marker lives (D3); null when it does not exist.
	std::unique_ptr<kronuz::journal::IO> marker_io(const std::string& path);
	// Whether `path` holds a live founder's marker: a replica a found placed, whose index its first open creates. A
	// joiner's marker is not: its index comes from its leader's install (join-leave.md).
	bool placed_here(const std::string& path);
	// The group of the live marker at `path`, the replica an index delete's intent names; 0 when none is there (no
	// directory, no marker, or a tombstone). A torn marker throws. File I/O: off the loop.
	std::uint64_t live_group(const std::string& path);
	// Gives the markers another IO (a test's faultfs); set before the first pin.
	void set_marker_io(std::function<std::unique_ptr<kronuz::journal::IO>(const std::string& path)> io) {
		marker_io_ = std::move(io);
	}

	// Test seam: how a new index's directory chain is made (D3, R6): `make` creates one directory, `sync` syncs one;
	// and how a drop's `move` renames an index's files out of its path. Empty: mkdir, PosixIO's sync_directory, rename.
	struct DirectoryOps {
		std::function<bool(const std::string&)> exists;
		std::function<void(const std::string&)> make;
		std::function<void(const std::string&)> sync;
		std::function<void(const std::string& from, const std::string& to)> move;
	};
	DirectoryOps directory_ops;

	// Gives the indexes' files another IO (a test's faultlab faultfs); set before the first pin. An IO with no index
	// in it is a missing index, created by a create pin.
	void set_index_io(std::function<std::unique_ptr<kronuz::journal::IO>(const std::string& path)> io) {
		index_io_ = std::move(io);
	}

	// Runs a task that no request awaits (a timer's commit): on the control loop when there is one, else to its
	// end on this thread.
	void run_detached(task::task<void> t);
	// Posts `t` to the control loop, counted as detached; false, leaving `t`, when there is none.
	bool post_detached(task::task<void>& t);

	// The tasks run_detached posted to the control loop that have not ended. A shutdown runs the loop until this is
	// zero or its bound passes, then clears the control with set_control(nullptr) as the loop's scheduler closes.
	std::size_t detached() const noexcept {
		return detached_.load();
	}

	// A request's pin on the index of this path (D3, D4): it opens the index, or wakes it, and a missing one is
	// created when `flags` ask for DB_CREATE_OR_OPEN (the create intent, F1); otherwise it raises not_found. A task
	// that holds a view and pins fails the view rule (debug builds): a pin may open or wake its index, which a held
	// view could be keeping from happening. A requested `cancel` ends the wait with task::cancelled (the open it
	// started goes on); `use` is false for a re-pin within the request, which the closing policy does not count (CT-R31); a pin of a key the task already pins waits for itself while that index is replaced.
	// A requested `bound` ends the wait at its deadline with not_available: the open is shared work, unrequested,
	// and goes on for the pins still waiting (D208; docs/mechanisms/shard-groups.md, "Where a wait's bound comes from").
	task::task<IndexPin> pin(const Endpoint& endpoint, int flags, const cluster::WaitBound& bound, task::cancel_token cancel = {}, bool use = true);

	// A chore's resident pin (the autocommit, FLUSH): it opens nothing, and an index that is not open gives an
	// empty pin (one that closed was committed by its close), as does one whose open failed (C25). A requested
	// `cancel` ends the wait with task::cancelled.
	task::task<IndexPin> pin_chore(const Endpoint& endpoint, task::cancel_token cancel = {});

	// Deletes the index at the endpoint's path (DELETE, docs/mechanisms/index-delete.md): once its holders let go it
	// closes, and its next open, the drop's own, moves its files out of the path, deletes its group from the journal,
	// removes the files, and finds no index there. Nested indexes, directories of its path, stay. Raises not_found
	// when there is no index there, and invalid without a journal or with another IO (set_index_io). `cancel` and
	// `bound` end only the wait for the first pin: once the close begins, the deletion runs to its end. The root's
	// record is the delete's (index_delete::run), never touched here. `only_group` keys it: a replica of another group
	// at the key answers not found.
	task::task<void> drop_local(const Endpoint& endpoint, cluster::WaitBound bound, task::cancel_token cancel = {}, std::uint64_t only_group = 0);
	// drop_local's halves. begin_drop: the pin's wait (by `bound` or `cancel`), then the index is handed back marked
	// dropping, so its next open deletes it: nothing is dropped before it returns, and the drop is decided once it has.
	// end_drop: waits, unrequested, for that open (the deletion's own) to end.
	task::task<void> begin_drop(const Endpoint& endpoint, cluster::WaitBound bound, task::cancel_token cancel = {}, std::uint64_t only_group = 0);
	task::task<void> end_drop(const std::string& key);

	// Test seam: called at each step of a drop's deletion, with its name (a crash test kills the process there).
	std::function<void(std::string_view step)> drop_step;

	// Test seam: called by each shutdown closer once it took its partition's snapshot, before it closes a group.
	std::function<void()> close_step;

	// The dropped indexes' files, moved out of their paths before anything of them is deleted, and the intents of the
	// deletes in progress: `<journal>.deleted`.
	std::string dropped_directory() const;

	// The gates that order each index's writes and its delete (docs/mechanisms/index-delete.md).
	IndexGates& gates() noexcept { return gates_; }

	// The indexes something still holds (a pin, a transition), one line each. For the shutdown's report of what
	// it abandoned.
	std::vector<std::string> busy();

	// Commits every open index (FLUSH, x-pool D8): each key of the catalog's snapshot is pinned resident and
	// committed; one closed in between was committed by its close. A requested `cancel` ends it at its next pin.
	task::task<void> flush(task::cancel_token cancel = {});

	// Shutdown: no new use. join() is called until it returns true; it runs on a thread that may wait (the main
	// thread), never on a loop. Every root that holds a pin is destroyed before (C24).
	void finish();

	// Whether finish() ran: the pool opens nothing again, so its closes stage their table records (clean-close (c)).
	bool finishing() const noexcept {
		return finished_.load();
	}

	// Awaits the catalog's shutdown until `wakeup`: every index committed and closed. True once it ended.
	bool join(std::chrono::steady_clock::time_point wakeup);

	bool join(std::chrono::milliseconds timeout = 60s) {
		return join(std::chrono::steady_clock::now() + timeout);
	}

	// The indexes the catalog has (any state but free), and of them the ones open (open or owed).
	std::pair<size_t, size_t> count();

	std::string __repr__() const;
	std::string dump_databases(int level = 1) const;
};
