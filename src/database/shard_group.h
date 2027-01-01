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

#pragma once

#include <array>                   // for std::array
#include <atomic>                  // for std::atomic
#include <chrono>                  // for std::chrono::steady_clock
#include <cstddef>                 // for std::size_t
#include <functional>              // for std::function
#include <cstdint>                 // for std::uint64_t
#include <exception>               // for std::exception_ptr, std::rethrow_exception
#include <map>                     // for std::map
#include <memory>                  // for std::unique_ptr
#include <mutex>                   // for std::mutex
#include <optional>                // for std::optional
#include <stdexcept>               // for std::logic_error
#include <string>                  // for std::string
#include <string_view>             // for std::string_view
#include <thread>                  // for std::thread
#include <utility>                 // for std::pair
#include <vector>                  // for std::vector

#include "completion/posix.h"      // for kronuz::journal::PosixIOOptions
#include "database/command.h"      // for Command
#include "engine/chores.h"         // for engine::Chores, engine::ChoreClass
#include "engine/document.h"       // for engine::Document
#include "engine/error.h"          // for engine::errc
#include "engine/shard.h"          // for engine::PreparedWrite
#include "prospect/index.hh"       // for prospect::index, prospect::transaction
#include "completion/seam.h"      // for kronuz::journal::InlineCompletion
#include "journal/host.h"          // for kronuz::journal::Host
#include "strata/group/answer.hh"  // for strata::group::answer, strata::group::ack
#include "strata/group/group.hh"   // for strata::group::group, strata::group::loop
#include "task.hh"                 // for task::blocking_scheduler, task::cancel_source


// A shard's replication group applies its commands through this application (docs/design/cluster-release.md
// D3, D12, D16; docs/mechanisms/journal-durability.md). Its files are the group's file set beside the index:
// blob volumes `vol-N` and chunked commands' staging `stage-ID`. Every function reads the entry's starting state
// only, so a replica, a replay and a retry agree: blobs are written at the offsets the state names, never
// appended, and volume numbers are allocated in log order.

// The bytes past which apply rotates a volume (32 GiB).
inline constexpr std::uint64_t VOLUME_BYTES = 32ull << 30;

// What the group keeps beside strata, in its checkpoint bundle (contract xapiand:volume-file-set).
struct ShardGroupState {
	// A chunked command whose final entry has not applied, by id (its id names its term): the volume its upload
	// stream writes (0 until its first upload chunk).
	struct Open {
		std::uint64_t upload = 0;
		bool operator==(const Open&) const = default;
	};

	std::uint64_t volume = 1;      // the volume blobs are written into
	std::uint64_t length = 0;      // its length
	std::uint64_t next = 2;        // the next volume number apply allocates
	std::map<std::uint64_t, Open> open;

	bool operator==(const ShardGroupState&) const = default;
};

// Where a command's blobs land: per write, per blob, (volume, offset); and the state after them.
struct BlobPlacement {
	std::vector<std::vector<std::pair<std::uint64_t, std::uint64_t>>> at;
	std::vector<std::uint64_t> sealed;   // volumes rotated out, in order
	ShardGroupState after;
};

// Places a command's blob records from `state`: in the current volume, rotating it when a record would take it
// past VOLUME_BYTES; a record staged in an upload stream stays in its upload's volume.
BlobPlacement place_blobs(const ShardGroupState& state, const Command& command, std::uint64_t id = 0);

// A prepared write as its command's (D3): the target, the leader's expectation and the document's log form with the
// write's changes (D3.3; null `doc` for an erase). ShardApplication::transaction reads it in place on every voter.
CommandWrite command_write(const engine::PreparedWrite& prepared, const engine::Document* doc);

std::string volume_name(std::uint64_t volume);
std::string staging_name(std::uint64_t id);

// A stored blob's locator in a document's data, by content type: its record's codec (Locator::Type::stored, or
// zstd_compressed_stored as prepare compressed it), volume, offset and size. Prepare leaves volume 0, which apply
// replaces with the record's place (contract xapiand:volume-file-set).
struct StoredPlace {
	std::string ct_type;
	std::uint8_t type = 0;   // a Locator::Type
	std::uint64_t volume = 0;
	std::uint64_t offset = 0;
	std::uint64_t size = 0;
};

// The document data `bytes` with each place's stored locator set; an empty `bytes` stays empty.
std::string place_stored(std::string bytes, const std::vector<StoredPlace>& places);

// The codec of `ct_type`'s locator in the document data `bytes` (Locator::Type::stored when it has none).
std::uint8_t stored_type(std::string_view bytes, std::string_view ct_type);

// A stored blob read back from its record in volume `volume` of the group's file set: the record as apply wrote it,
// decompressed per the locator's codec. The file is read through `directory`, off the group's chore: a document names
// only records its entry wrote before the document was visible. A volume name that kept moving or left under the open
// (completion's ENOENT) throws engine::Error(not_available): a retry reads a fresh view.
std::string read_stored(kronuz::journal::IO& directory, std::uint8_t type, std::uint64_t volume, std::uint64_t offset, std::uint64_t size);

class ShardApplication {
public:
	using layout = prospect::search_layout;
	using state = ShardGroupState;

	// `index` is the catalog slot's (D169): the transactions are built against its field table at apply.
	explicit ShardApplication(const prospect::index& index) : index_(&index) { }

	// The writes whose apply XAPIAND_GROUP_APPLY_DELAY_US slowed, every group's, counted before each waits (tests only).
	static inline std::atomic<std::uint64_t> delayed_writes{0};

	void effects(const state& s, const strata::group::entry& e, strata::group::file_set& files);
	// Fills `t` (empty, its capacity kept) with the entry's strata write, false when it has none. Its views borrow the
	// resolved command and `t.storage` until the apply returns (D4; strata docs/mechanisms/document-views.md).
	bool transaction(const state& s, const strata::group::entry& e, prospect::transaction& t) const;
	void advance(state& s, const strata::group::entry& e);
	std::string encode(const state& s) const;
	state decode(std::string_view bytes) const;

	// Called on the group's chore once a command applied, before its answer: the shard's reads owe a refresh
	// (engine::strata::Shard::applied_by_group), whatever level the command was proposed at.
	std::function<void()> applied;

	// Called on the group's chore once an entry retired a file no write names (an abort, an open command of an
	// earlier term): its space is freed only by the next checkpoint, which the shard then owes.
	std::function<void()> freed;

	// Called on the group's chore once each entry applied, any kind, with its payload's size (ShardGroup's measure).
	std::function<void(std::size_t)> advanced;

private:
	// The command an entry applies, its staged bytes read by its effects (they read the file set; the
	// transaction, which follows them at the same entry, cannot).
	struct Resolved {
		std::uint64_t index = 0;
		std::optional<Command> command;   // none: not a command, or a final whose chunks were retired
		std::uint64_t id = 0;             // a final's
		bool freed = false;               // it retired a file no write names
	};

	const Resolved& resolved(const state& s, const strata::group::entry& e) const;

	const prospect::index* index_;
	mutable Resolved resolved_;
};


// A shard's retained log between checkpoints (consensus's `log_bytes` and `log_entries`): what replay re-applies
// after a crash and what the group holds in memory. A placement past half of either schedules a checkpoint, which
// cuts the log, so no write meets the bound (docs/mechanisms/journal-durability.md, "The log's bound").
inline constexpr std::size_t LOG_BYTES = 16 * COMMAND_ENTRY_BYTES;
inline constexpr std::size_t LOG_ENTRIES = 65536;

namespace cluster {
class Groups;
}

// A replica's marker (docs/design/shard-group-host.md, D3): `<shard directory>/group`, 51 bytes, beside `strata/`.
// It names the group, the shard's incarnation and this replica's member incarnation, so a node opens its own groups
// without the root, and a reused path never adopts another group's rows.
struct GroupMarker {
	enum class State : std::uint8_t { live = 1, dropped = 2 };
	enum class Role : std::uint8_t { founder = 1, joiner = 2 };
	State state = State::live;
	Role role = Role::founder;
	std::array<char, 16> cluster{};
	std::uint64_t group = 0;
	std::uint64_t incarnation = 0;   // the shard's
	std::uint64_t member = 0;        // this replica's member incarnation
	// A founder's: the voters the group was founded with, `member` among them, in the record's order. They are the
	// group's fixed configuration (consensus's RFTHARD2): every open passes them, whatever the membership is now.
	// A joiner's: none.
	std::vector<std::uint64_t> voters;
	bool operator==(const GroupMarker&) const = default;
};

inline constexpr std::string_view GROUP_MARKER = "group";
// The marker's size: 52 bytes and 8 per voter, at most MARKER_VOTERS voters.
inline constexpr std::size_t GROUP_MARKER_BYTES = 52;
inline constexpr std::size_t MARKER_VOTERS = 64;

// A group no record names (a node-local index, or a pool with no root) is this node's alone: this cluster id, an id
// with the top bit set (placement's counter never reaches it) and member incarnation 1.
inline constexpr std::array<char, 16> LOCAL_CLUSTER{'X', 'L', 'O', 'C', 'A', 'L'};
inline constexpr std::uint64_t LOCAL_GROUP_BIT = 1ull << 63;

// A group's committed membership as its leader answers D5's `members` (join-leave.md): its index, each member as
// (incarnation, node), and the next incarnation it gives.
struct GroupMembership {
	std::uint64_t index = 0;
	std::vector<std::pair<std::uint64_t, std::uint64_t>> members;
	std::uint64_t next_incarnation = 0;
	bool operator==(const GroupMembership&) const = default;
};

// Positive evidence that the replica (G, `member`) at `node` is gone from G (join-leave.md, B43 (1)): `membership`
// gave incarnations past it and names no (`member`, `node`). A membership with next_incarnation <= member says nothing.
bool member_gone(const GroupMembership& membership, std::uint64_t member, std::uint64_t node) noexcept;

std::string encode_marker(const GroupMarker& marker);
// The marker in `bytes`; throws engine::Error (corrupt) for bytes that are not one.
GroupMarker decode_marker(std::string_view bytes);
// The marker in `directory`, nullopt when it has none; throws engine::Error (corrupt) for a damaged one.
std::optional<GroupMarker> read_marker(kronuz::journal::IO& directory);
// Writes the marker durably in `directory` (write_file).
void write_marker(kronuz::journal::IO& directory, const GroupMarker& marker);

// At most `limit` bytes of the file `name` in `directory`, nullopt when there is none.
std::optional<std::string> read_file(kronuz::journal::IO& directory, std::string_view name, std::size_t limit);
// Writes `bytes` durably as `name` in `directory`: `<name>.tmp`, synced, renamed over the name, the directory synced.
void write_file(kronuz::journal::IO& directory, std::string_view name, std::string_view bytes);

// The options every shard group opens with (D4): the marker's voters (a founder's founding voters, a joiner's none),
// snapshots on as the root's, the log's bound `log_bytes` and LOG_ENTRIES, consensus's default timing and quiescence.
kronuz::consensus::GroupOptions shard_group_options(const GroupMarker& marker, std::size_t log_bytes);

// The log a replica applied past its last cut, and the owed checkpoint it schedules, at every role
// (docs/mechanisms/shard-checkpoint.md). `owed`: the owed checkpoint's autocommit is scheduled or running. It is set
// once the log is past half, and cleared only at that autocommit's end, which schedules it again while owes() holds.
struct LogMeasure {
	explicit LogMeasure(std::size_t bound) noexcept : bound_bytes(bound) {}

	const std::size_t bound_bytes;   // the log's bound in bytes it opened with
	// What applied and the part a published checkpoint cut, counted at each apply on the chore. All four only grow: a
	// checkpoint raises `cut_*` to what applied before it began, so checkpoints that overlap never subtract twice.
	std::atomic<std::size_t> applied_bytes{0}, applied_entries{0}, cut_bytes{0}, cut_entries{0};
	std::atomic<std::size_t> peak_bytes{0};   // the most `log_bytes()` reached since the open
	std::atomic<bool> owed{false};
	// Marks and schedules the owed checkpoint (the shard's autocommit): `now` posted at once, else on the autocommit's
	// debounce; nothing once the stop began (the debounce stopped, or the control loop cleared), since the close
	// checkpoints what applied. It never runs the autocommit on its caller's thread.
	std::function<void(bool now)> owe;

	std::size_t log_bytes() const noexcept { const auto cut = cut_bytes.load(); return applied_bytes.load() - cut; }
	std::size_t log_entries() const noexcept { const auto cut = cut_entries.load(); return applied_entries.load() - cut; }
	// What applied since the last cut is at or past half the bound in bytes or entries: a checkpoint is owed.
	bool owes() const noexcept { return log_bytes() >= bound_bytes / 2 || log_entries() >= LOG_ENTRIES / 2; }

	// On the chore, after each apply: counts it; past half the bound with nothing owed, owes a checkpoint at once.
	void counted(std::size_t bytes);
	// A published checkpoint cut what applied before its capture (`bytes`, `entries`, read then).
	void cut(std::size_t bytes, std::size_t entries) noexcept;
	// At the end of an autocommit, and of the open: clears `owed`; while owes() holds, owes again, on the debounce
	// after a failure (`failed`), else at once (what applied meanwhile, or the replay, is past half already).
	void settled(bool failed);
	// settled()'s decision alone, atomics only, for a caller under a lock: clears `owed`, and true when it owes again
	// (`owed` set again), which the caller schedules once it unlocks.
	bool settle() noexcept;
};

// A shard's group and its application, over the catalog slot's directory and index, on the node's one journal host.
struct ShardGroup : LogMeasure {
	using group_type = strata::group::group<ShardApplication>;

	ShardApplication app;
	// The group's chore, read once at the open: Groups::chore takes the host's open lock, which a thread holds while it
	// waits on the loop (Groups::holds, delete_group), so the loop never reads it there (chore()).
	const task::scheduler_ref chore_scheduler;
	group_type group;
	cluster::Groups* groups;
	GroupMarker marker;
	kronuz::journal::IO* directory;   // the slot's, where the file set lives; blobs are read through it
	std::optional<ChunkedIds> ids;   // this leader's chunked-command ids, on the loop
	std::atomic<std::uint64_t> checkpointed{0};   // the log index the last checkpoint() published through
	// Run on the chore after every checkpoint() publishes, with the index as it committed it: the engine's view
	// follows the commit (engine::strata::Shard::checkpointed).
	std::function<void()> on_checkpoint;
	// Takes the shard's turn and runs checkpoint() in it (ShardEndpoint::checkpoint_in_turn): a pinned proposer's,
	// which holds no turn (Proposer::pinned); the turn's wait ends at the proposer's token.
	std::function<task::task<void>(task::cancel_token)> checkpoint_in_turn;

	// `closed` is the record its last close in this process kept, so the reopen resumes its term with no election.
	ShardGroup(cluster::Groups& groups, const GroupMarker& marker, std::optional<std::string> closed, kronuz::journal::IO& directory,
			   prospect::index& index, std::size_t log_bytes);
	~ShardGroup();

	// Blocks the calling thread: once open, the transport stores it and serves its installs (D6); after its close, it
	// stays stored closed, and a frame for it wakes it. The close runs before closing(): the transport carries its frames.
	void stored();
	void closing();

	// Blocks the calling thread (never the loop or the chore) until the group applied everything committed when
	// it was called: a linearizable read's barrier (D4). `at`, if any, then reads the state and the index on the chore.
	// Answers the term this replica led in through it; a replica that does not lead raises NotLeader.
	std::uint64_t catch_up(const std::function<void(const ShardGroupState&, prospect::index&)>& at = {});

	// Blocks the calling thread until the abort of each chunked command `ids` names is placed (D12, A9): the leader's
	// ready point ends what its term's earlier proposers left open, so their files are freed.
	void abort_open(const std::vector<std::uint64_t>& ids);

	// The group's chore: the one thread that applies, installs and checkpoints the index. From any thread, the loop's
	// included: it takes no lock.
	task::scheduler_ref chore() const noexcept { return chore_scheduler; }
};

// The chores of an index whose group is open (journal-durability.md "Who writes the index"): each runs on the
// group's chore, so the host's writer calls (a refresh, a reclaim, a commit, a check) and its reads outside a view
// never overlap an apply there, which at a replica that does not lead no turn holds off.
class GroupChores final : public engine::Chores {
public:
	explicit GroupChores(task::scheduler_ref chore) noexcept : chore_(chore) { }

	task::task<void> run(engine::ChoreClass cls, std::function<void()> fn) override;

	// Awaits `t` on the group's chore; resumes on the caller's scheduler, with its result or its throw.
	template <typename T>
	task::task<T> within(task::task<T> t) {
		const auto home = task::current();
		if (!home) {
			throw std::logic_error("a group's chore resumes its awaiter on a scheduler: await it from one");
		}
		std::optional<T> out;
		std::exception_ptr failed;
		co_await task::schedule_on{chore_};
		try {
			out.emplace(co_await std::move(t));
		} catch (...) {
			failed = std::current_exception();
		}
		co_await task::schedule_on{home};
		if (failed) {
			std::rethrow_exception(failed);
		}
		co_return std::move(*out);
	}

private:
	task::scheduler_ref chore_;
};

// What a proposer holds (T1, docs/mechanisms/journal-durability.md "Who writes the index"): the shard's turn (a
// document write, a RESTORE's batch, an upload's final entry) or only a pin (an upload's chunks, an abort). A checkpoint
// writes the index, so it runs in the turn: a pinned proposer takes it for one.
enum class Proposer { in_turn, pinned };

// A proposal refused at a replica that does not lead (D8): errc::busy (a 503) as any passing refusal, carrying the
// leader this replica's driver knows (0: none), so a relayed write names it in its not_leader answer.
struct NotLeader : engine::Error {
	NotLeader(std::uint64_t leader_, std::string reason) : engine::Error(engine::errc::busy, std::move(reason)), leader(leader_) { }
	std::uint64_t leader;
};

// The engine's error for consensus's refusal of a proposal: errc::busy (a 503) for one that passes with time (a full
// log, busy, not the leader, not ready); errc::internal (a 500) for the rest, a proposer's bug (N11). reject_reason
// names the refusal in the error's text.
engine::errc refusal_kind(kronuz::consensus::RejectReason reason) noexcept;
const char* reject_reason(kronuz::consensus::RejectReason reason) noexcept;

// The error a read barrier refused with `reason` raises (caught_up, the ready point's read), naming the reason: a
// replica that does not lead, or not yet, raises NotLeader naming `leader`, the one its driver knows; a leader that
// must transfer, errc::busy; the rest, refusal_kind's kind: a 503 for what a retry clears.
std::exception_ptr read_refusal(kronuz::consensus::RejectReason reason, std::uint64_t leader);

// Proposes `entry` on the group's loop from any scheduler and answers on the caller's: handler.h's ProposeEntry. A
// closing group raises errc::not_available. A full log (LogFull) checkpoints, in the turn, and proposes again; a log
// still full, or a refusal that passes with time (busy, not the leader, not ready), raises errc::busy naming
// consensus's reason (a 503); any other refusal (too large, a duplicate request) is a proposer's bug, errc::internal.
// A proposer in the turn that leaves a checkpoint owed pays it before it answers (L1). A pinned proposer's turn for the
// checkpoint waits until the pool's turn timeout or `cancel`, its request's token (a stream's chunks: the client's time).
// The placement waits by `cancel` too (task::cancelled: the entry may still land); the quorum wait after it is consensus's.
task::task<strata::group::answer> propose_entry(ShardGroup& shard_group, std::string entry, strata::group::ack level, Proposer proposer, task::cancel_token cancel);

// Proposes to `shard_group` from any scheduler (propose_entry) as `proposer`, in the shard's turn or holding only its
// pin, with its request's token (empty for work no request waits on): handler.h's ProposeEntry. Valid while its
// index is pinned.
std::function<task::task<strata::group::answer>(std::string entry, strata::group::ack level)> group_proposer(ShardGroup& shard_group, Proposer proposer, task::cancel_token cancel);

// Awaits, from any scheduler and on the caller's, until the group applied everything committed when it was called: a
// linearizable read's barrier (D4), and what a write prepared after an `ack=none` write waits for (D3). The group's
// quorum probe ends at `cancel` (task::cancelled): the caller's bound made a token.
task::task<void> caught_up(ShardGroup& shard_group, task::cancel_token cancel);

// Awaits, on the caller's scheduler, until the replica is readable (strata::group::readable): its replay reached
// strata's durable head, so every stored blob the index names is in its volume (replication-group.md, "Recovery"
// step 4). A damaged replica raises its damage (errc::corrupt); one not readable by `deadline`, errc::not_available;
// `cancel`, task::cancelled.
task::task<void> readable(ShardGroup& shard_group, std::chrono::steady_clock::time_point deadline, task::cancel_token cancel);

// A test's handshake (XAPIAND_GROUP_APPLY_HOLD, shard_group.cc): a stored blob's read arriving at `shard_group` while
// it is not readable releases the group's held apply. Inert when the switch is unset.
void blob_read_arrives(ShardGroup* shard_group) noexcept;

// The term this replica leads its group in (0 when it does not) and the leader its driver knows, read on the loop.
struct Leadership {
	std::uint64_t term = 0;
	std::uint64_t leader = 0;
};
task::task<Leadership> leadership(ShardGroup& shard_group);

// The ready point of a leadership term (journal-durability.md, "The ready point per term"), from any scheduler and
// answered on the caller's: the leader's read barrier with `at` on the chore, then the abort of each chunked command
// `left_open` names once `at` ran. Answers the term it holds for; raises NotLeader when this replica does not lead or
// its lead moved during it. Its caller holds the shard's turn.
task::task<std::uint64_t> ready_point(ShardGroup& shard_group, std::function<void(const ShardGroupState&, prospect::index&)> at,
	std::function<std::vector<std::uint64_t>()> left_open);

// This leader's next chunked-command id (D12), drawn on the loop from the term it sees now.
task::task<std::uint64_t> next_chunked_id(ShardGroup& shard_group);

// A checkpoint of the group (D16), started on its loop from any scheduler and answered on the caller's: the shard's
// commit, the pressure trigger's and a full log's. It writes the index on the chore, so its caller holds the shard's
// turn (T1). Never from a commit hook (D169): the checkpoint's chore takes the index's write lease. The group's
// `on_checkpoint`, if any, then runs on the chore, still in the turn; it awaits no peer.
task::task<void> checkpoint(ShardGroup& shard_group);
