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

// The root group's node records as membership's Root (docs/mechanisms/cluster-membership.md):
// strata::placement's node records (M1, M5) in the root group, which the node's Groups hosts: its
// journal is the Groups' one, and the records' index is under records/ of the root's directory.
// A node holds a root replica while the root's configuration names it (A10, "Root replicas"):
// the founder's at founding, a learner's once the directory names it, none once it no longer does.

#pragma once

#include <atomic>      // for std::atomic
#include <chrono>      // for std::chrono::milliseconds
#include <cstddef>     // for std::size_t
#include <cstdint>     // for std::uint64_t, std::uint32_t
#include <deque>       // for std::deque
#include <filesystem>  // for std::filesystem::path
#include <functional>  // for std::function
#include <map>         // for std::map
#include <memory>      // for std::unique_ptr, std::shared_ptr
#include <mutex>       // for std::mutex
#include <optional>    // for std::optional
#include <set>         // for std::set
#include <string>      // for std::string
#include <string_view> // for std::string_view
#include <utility>     // for std::pair
#include <vector>      // for std::vector

#include <asio/steady_timer.hpp>

#include "generation_cache.hh"        // for generation_cache::Cache
#include "cluster/groups.h"           // for Groups
#include "cluster/membership_node.h"  // for Root
#include "cluster/tokens.h"           // for ClusterRecord, MintedToken
#include "strata/placement/records.hh" // for strata::placement::namespace_record
#include "strata/placement/repair.hh"  // for strata::placement::liveness
#include "strata/placement/root.hh"    // for strata::placement::namespace_stamp

namespace cluster {
class Groups;
}

namespace cluster::membership {

// Now, in Unix milliseconds: tokens' expiries.
std::int64_t unix_ms();

// A records view's key: an index path, hashed by XXH64 under a per-process seed (paths are client-chosen).
struct ViewKey {
	std::string path;
	bool operator==(const ViewKey&) const = default;
};

}  // namespace cluster::membership

template <>
struct std::hash<cluster::membership::ViewKey> {
	std::size_t operator()(const cluster::membership::ViewKey& key) const noexcept;
};

namespace cluster::membership {

// One record as a records view holds it: immutable, freed by its last reader.
struct Kept {
	strata::placement::namespace_record record;
	std::uint64_t version = 0;
};

// The root's index records as this node last read them (docs/design/records-view.md): any thread reads it; a fill
// inserts at the generations its lookup read, and every change this node applies or hears of erases or clears.
using RecordsView = generation_cache::Cache<ViewKey, std::shared_ptr<const Kept>>;

// Root's answers, a copy of the records the home loop reads.
struct RootSnapshot {
	NodeId leader = 0;
	std::uint64_t version = 0;  // the directory record's version: every node record write bumps it
	std::uint64_t epoch = 0;    // the root group's applied index the records were read at
	std::vector<rpc::DirectoryAnswer::Member> members;  // active and leaving nodes, by id
	std::vector<NodeId> retired;                        // retired nodes, by id: every member refuses them (M5)
	std::map<NodeId, AdmissionRecord> admissions;       // M7's fields, of nodes that have any
	std::map<NodeId, std::uint64_t> leaving;            // M6: leaving nodes, by the groups each still holds
	std::vector<rpc::RootMember> root;                  // the root's members as its records hold them
	rpc::DirectoryCa ca;                                // the cluster record's CAs, certificates only (ca-replace.md D3)
	std::vector<NodeId> peers;  // the other nodes the replica's configuration names
	std::vector<NodeId> installing;  // at the leader: the nodes its checkpoint is being installed at
	bool local = false;         // no leader: `admissions` is this replica's own applied copy
};

// A root read that tells absent from unknown (shard-group-host R1, D8): the record present or absent
// at root index `index`, or unknown (no leader, past its deadline, a corrupt record, no running node), which changes
// nothing.
struct RootRead {
	enum class Outcome : std::uint8_t { unknown = 0, present, absent };
	Outcome outcome = Outcome::unknown;
	std::uint64_t index = 0;                                // present, absent: the root index read at; 0 from a cache
	std::optional<strata::placement::namespace_record> record;  // present's
	std::uint64_t version = 0;                              // present's: the record's version
	// present's: the stamp an attributes replace is conditioned on (R-P2b), the first shard's group and the version.
	strata::placement::namespace_stamp stamp() const { return {record->shards.empty() ? 0 : record->shards.front().group, version}; }
	bool operator==(const RootRead&) const = default;
};

// An attributes replace at the caller's stamp (R-P2b): applied, or a conflict (the stamp is not the record's), each
// naming the record as read after it; unknown when nothing was decided (no leader, no answer); unplaced when it was
// refused before it was proposed (this replica does not lead), so nothing of it can commit and it may be asked again.
struct AttributesAnswer {
	enum class Outcome : std::uint8_t { unknown = 0, applied, conflict, unplaced };
	Outcome outcome = Outcome::unknown;
	RootRead current;
	bool operator==(const AttributesAnswer&) const = default;
};

// A create's answer: the record (a create of an existing path answers the one it has), or none when it did not
// commit; `unplaced` when it was refused before it was proposed, as AttributesAnswer's.
struct CreateAnswer {
	std::optional<strata::placement::namespace_record> record;
	bool unplaced = false;
};

// Where a root write that passed its prepare ended (strata's writer, group/submit.hh): applied when its reply applied
// accepted; unplaced only when it placed nothing and nothing replied, so nothing of it can commit and it may be asked
// again; else unknown, a placed write that a second ask could apply twice.
enum class Placed : std::uint8_t { applied, unknown, unplaced };
Placed placed(unsigned placements, bool replied, bool accepted) noexcept;

// The root's voters for `usable` nodes (D5): 1 below 3, 3 below 5, else 5.
std::size_t root_voters(std::size_t usable) noexcept;

// The namespace paths the root's commands changed, by the applied index that changed them (docs/design/shard-group-host/
// schema-record.md, "Path invalidation"). Every root replica keeps the last CHANGES as it applies, so whichever leads
// answers a keepalive's root_known with the paths changed since, or a whole drop. Fed on the group's chore, read on the
// home loop.
class RootChanges {
  public:
	// The root log's entry bound (RootRecords' log_entries, 4,096): a namespace command changes one path, so the ring
	// reaches back as far as the log does; a node further behind than the log is behind a checkpoint.
	static constexpr std::size_t CHANGES = 4096;
	// One keepalive answer's paths: each costs the node a forget now and a placement RPC at its next use of the path,
	// so past 256 a whole drop costs no more, and the answer every node gets each interval stays a small frame.
	static constexpr std::size_t PATHS = 256;

	// The entry at `index` applied here: a command's namespace keys are appended. An index that does not follow the
	// last one (the first applied here, or past an installed checkpoint) starts the ring over: its floor is the one
	// before it.
	void applied(std::uint64_t index, bool command, std::string_view bytes);
	// Set before the group opens: the view each applied path is erased from, before the entry is published.
	RecordsView* view = nullptr;
	// The paths changed in (known, epoch]; `floor` when `known` is behind what the ring holds (or none applied here
	// yet), `paths` past PATHS of them.
	rpc::RootChange since(std::uint64_t known, std::uint64_t epoch) const;

  private:
	mutable std::mutex mtx_;
	std::deque<std::pair<std::uint64_t, std::string>> ring_;  // oldest first, by applied index
	std::uint64_t floor_ = 0, last_ = 0;                      // last_ 0: none applied here yet
};

// Test seam: awaited by each read at the root's leader (RootRecords' records, the refresh's scan) with the read's
// token, before its probe, so a test holds the read until the token ends it. Unset, none.
class HeldRead {
  public:
	using Fn = std::function<task::task<void>(task::cancel_token)>;
	HeldRead& operator=(Fn fn) {
		auto held = fn ? std::make_shared<Fn>(std::move(fn)) : nullptr;
		std::lock_guard lk(mtx_);
		fn_ = std::move(held);
		return *this;
	}
	// The callable, alive while its coroutine runs; null unset.
	std::shared_ptr<Fn> get() const {
		std::lock_guard lk(mtx_);
		return fn_;
	}

  private:
	mutable std::mutex mtx_;
	std::shared_ptr<Fn> fn_;
};
inline HeldRead held_read;

// strata::placement's view as Root's answer: retired nodes are no members.
class RootRecords final : public Root {
  public:
	// `home` is the membership's loop: Root's calls and `done` run there; `work` is a thread off
	// the loops, where a replica is opened as a joiner or dropped. `cluster` names the group, which
	// `groups` hosts as `group` (the root's id; a test opens a stand-in at another); `directory`
	// holds this node's replica: its incarnation and records' index.
	RootRecords(Groups& groups, std::filesystem::path directory, NodeId self, kronuz::consensus::Identity cluster,
				asio::any_io_executor home, asio::any_io_executor work,
				std::chrono::milliseconds refresh = std::chrono::milliseconds(250), Groups::GroupId group = Groups::root_group);
	~RootRecords() override;
	RootRecords(const RootRecords&) = delete;
	RootRecords& operator=(const RootRecords&) = delete;

	// Blocking, from a thread that is not a loop, once the loops and `groups` run, before start()
	// and before the membership starts: reopens the replica `directory` holds, recovering what its
	// journal holds, or with `found` and none held founds the root as its lone voter (incarnation
	// 1); a lone voter's records are read once, so Root answers from them at once. Throws
	// LayoutRefused when the host holds the root at group 1 (the layout before D2).
	void open(bool found);
	// On the home loop: the root's members as the applied directory names them. Named with no
	// replica here, this node opens one as a joiner; holding one it is not named by, it drops it.
	void named(std::vector<rpc::RootMember> root);
	// On the home loop: whether this node holds a replica.
	bool member() const noexcept { return group_ != nullptr; }
	// From a thread that is no loop: this node's replica as its Driver knows it, none without one.
	struct Replica {
		std::uint64_t incarnation = 0, applied = 0;
		bool voter = false, leader = false;
		// For a test's trace: the Driver's committed and last indexes, the installs this replica
		// activated, its members (incarnation:node:role), and at the leader its last repair step.
		// The node-record scans it ran: each refresh's collect and each repair pass's nodes_of.
		std::uint64_t committed = 0, last = 0, installs = 0, dropped = 0, scans = 0;
		std::string members, repair;
	};
	std::optional<Replica> replica();
	// Set before start(), on the home loop: the keepalive table repair reads at the leader; unset,
	// no repair runs.
	std::function<strata::placement::liveness()> liveness;
	// Set before start(), on the home loop: at the leader, the nodes its checkpoint is being installed
	// at, each time that set changes (empty once the last install ends or the lead is lost).
	std::function<void(const std::vector<NodeId>&)> on_installs;
	// From any thread: refreshes the copy every `refresh` on the home loop until close().
	void start();
	// Blocking, from a thread that is not a loop, while the loops run and once the membership
	// stopped: closes the group at a checkpoint covering everything committed. False when `deadline`
	// came first (a checkpoint behind a learner's install flight): the group is left on its loop,
	// unclosed and never destroyed, its journal holding what it committed: the loops, Groups and this
	// object must outlive the process. Its own checkpoint's I/O needs time too: no caller passes a
	// deadline already spent. A call still in the group gets its fallback answer here, before the group
	// closes (docs/mechanisms/node-teardown.md); left at the deadline before that step, none is answered.
	bool close(std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max());
	// The records view its replica's applies, installs and role changes empty; the shard map reads and fills it.
	const std::shared_ptr<RecordsView>& view() const noexcept { return view_; }

	NodeId leader() const override { return snapshot_.leader; }
	std::uint64_t version() const override { return snapshot_.version; }
	std::uint64_t epoch() const override { return snapshot_.epoch; }
	rpc::RootChange changes(std::uint64_t known, std::uint64_t epoch) const override;
	std::vector<rpc::DirectoryAnswer::Member> members() const override { return snapshot_.members; }
	std::vector<NodeId> retired() const override { return snapshot_.retired; }
	std::vector<rpc::RootMember> root_members() const override { return snapshot_.root; }
	rpc::DirectoryCa ca() const override { return snapshot_.ca; }
	void record(NodeId node, Record r, std::function<void(std::optional<std::uint64_t>)> done) override;
	AdmissionRecord admission(NodeId node) const override;
	ColdAnswer cold(NodeId node, std::uint64_t number) override;
	std::vector<NodeId> peers() const override { return peers_; }
	void pass(NodeId node, bool open) override;
	// Once the transport is bound, with M7 on: the root's frames pass only from nodes pass() opens.
	void gate();
	void admit(NodeId node, std::uint64_t boot, std::uint64_t number, std::function<void(std::optional<AdmitAnswer>)> done) override;

	// The index placement records (strata::placement's namespaces), at this leader; each `done`
	// runs on the home loop. An index's record, placed on the active nodes when first created: a
	// create of an existing path answers the record it has; none when it did not commit.
	void create_index(std::string path, std::size_t shards, std::uint32_t rf, std::function<void(CreateAnswer)> done);
	// The reads below end at `until`, their asker's deadline (a lookup's, an RPC's rpc_entry), or at the loop's stop.
	// The record at `path`, read at this leader: unknown when this node does not lead or cannot read by `until`.
	void index_at(std::string path, Clock::time_point until, std::function<void(RootRead)> done);
	// The index paths starting with `prefix` (nested ones included), sorted as strings, the first
	// `limit` of them (0: all); a tombstoned one (its delete dropping its replicas) is none. nullopt when this node does
	// not lead or cannot read by `until`: never an empty list.
	void paths(std::string prefix, std::size_t limit, Clock::time_point until,
			   std::function<void(std::optional<std::vector<std::string>>)> done);
	// The paths whose tombstone (a delete dropping its replicas, src/cluster/tombstone.h) names `node` among the
	// holders that have not acked; nullopt when this node does not lead or cannot read.
	void tombstones(NodeId node, Clock::time_point until, std::function<void(std::optional<std::vector<std::string>>)> done);
	// Replaces the record at `path` (strata::placement's repair: members, roles, incarnations);
	// false when it did not commit.
	void replace_index(std::string path, strata::placement::namespace_record next, std::function<void(bool)> done);
	// Replaces the application's attributes of the record at `path` (the index's schema, R-P2b) only at the stamp
	// `read` (version and first shard's group), so a delete and re-create at the same version is refused; a failed
	// one's record is read by `until`.
	void replace_attributes(std::string path, strata::placement::namespace_stamp read, std::string attributes, Clock::time_point until,
							std::function<void(AttributesAnswer)> done);
	// Marks `node` leaving (strata::placement's drain), so placement skips it; false when it did not commit.
	void set_leaving(NodeId node, std::function<void(bool)> done);

	// M6 (docs/mechanisms/cluster-membership.md, "Leaving and removal"), at this leader, each one
	// command. `leave` checks and marks `node` leaving, counting only active nodes outside `down`:
	// refused naming the root when `node` holds its only replica, or naming each index whose rf the
	// rest cannot hold; a leaving node answers its state. `retire` retires a leaving node that holds
	// no group. `remove` retires `node` with what it holds: refused for the root's node, and for one
	// `up` unless `force`. A retired record stays, so its id and pin are never reused.
	using Departure = rpc::DepartureAnswer;
	void leave(NodeId node, std::set<NodeId> down, std::function<void(Departure)> done);
	void retire(NodeId node, std::function<void(Departure)> done);
	void remove(NodeId node, bool up, bool force, std::function<void(Departure)> done);
	// `node`'s state as the copy last read it: active, leaving, drained, or retired when not a member.
	Departure departure(NodeId node) const;

	// The cluster record (M1, M4) in the root directory's attributes, read by `until`: nullopt off the leader or
	// unread by then.
	void cluster_record(Clock::time_point until, std::function<void(std::optional<ClusterRecord>)> done);
	// Founding: writes `r` when the root holds no CA yet; true once it holds `r`'s CA.
	void found(ClusterRecord r, std::function<void(bool)> done);
	// A join token (M4): `ttl` none never expires, `uses` 0 unlimited; nullopt before founding.
	void mint(std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses, std::function<void(std::optional<MintedToken>)> done);
	void revoke(std::uint64_t id, std::function<void(bool)> done);
	// docs/design/ca-replace.md D1, at the leader: `ca_begin` commits trusting with `next` (refused,
	// `refusal` naming why: not founded, in progress, unavailable); `ca_advance` the step after
	// `from` at `generation`, nullopt when the record moved or nothing committed.
	struct CaCommand {
		std::optional<ClusterRecord> record;
		std::string refusal;
	};
	void ca_begin(CaEntry next, std::function<void(CaCommand)> done);
	void ca_advance(std::uint64_t generation, CaStep from, std::function<void(std::optional<ClusterRecord>)> done);
	// A joiner's admission, by one command: a node already holding the key's pin answers itself
	// and spends no use (a retry); else the token is checked and spent, and the key gets the
	// directory's next id with its pin recorded. `refusal` names why not: a TokenVerdict's name,
	// or "unavailable" off the leader.
	struct Join {
		std::string secret, name;
		Fingerprint key{};
	};
	struct Admission {
		NodeId node = 0;
		std::string refusal;
	};
	void admit(Join join, std::function<void(Admission)> done);
	// M8's issue from the copy: at a voter replica that leads, or knows no leader ("A cold cluster"),
	// and has applied all it knows committed, admit's predicate over its own copy, committing nothing,
	// and the copy's cluster record; nullopt anywhere else. `done` runs on the home loop.
	struct CopyIssue {
		Admission admission;
		ClusterRecord record;
	};
	void issue_from_copy(Join join, std::function<void(std::optional<CopyIssue>)> done);

  private:
	template <class T, class Work, class Done> void run(T fallback, Work work, Done done);
	struct Group;
	void refresh();
	void arm();
	void take(RootSnapshot s, bool damaged);
	void repair();
	void join(std::uint64_t incarnation);
	void drop();
	void changed();

	Groups& groups_;
	Groups::GroupId group_id_;
	std::filesystem::path directory_;
	kronuz::consensus::Identity cluster_;
	std::unique_ptr<Group> group_;  // the home loop's once started
	NodeId self_;
	asio::any_io_executor home_, work_;
	std::chrono::milliseconds every_;
	std::unique_ptr<asio::steady_timer> timer_;  // the home loop's; reset there at close()
	RootSnapshot snapshot_;  // the home loop's
	std::vector<NodeId> installing_;  // the home loop's: the last set on_installs heard
	std::vector<NodeId> peers_;  // the home loop's, from the last read
	std::optional<std::map<NodeId, AdmissionRecord>> copy_;  // the home loop's: the local copy, while asked for
	Clock::time_point cold_asked_{};  // the home loop's: the last cold() asked
	std::vector<rpc::RootMember> named_;  // the home loop's: the last list named() heard
	bool refreshing_ = false, repairing_ = false, opened_ = false;
	bool damaged_ = false;  // the home loop's: the last refresh found the replica damaged
	const std::shared_ptr<RecordsView> view_ = std::make_shared<RecordsView>();
	std::atomic<bool> changing_{false}, closed_{false}, left_{false};  // a join or drop under way; close() ran; it left the group
	std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
	// The home loop's: each call in the group by number, answering its fallback; close() runs what is left.
	std::map<std::uint64_t, std::function<void()>> pending_;
	std::uint64_t calls_ = 0;
};

// The root's node-record commands over `v`, each keeping the pin and name index (docs/mechanisms/root-pin-index.md):
// RootRecords::record's; admit's (M4; a renewal's admission is its lookup alone, a known pin prepares nothing); M6's
// leave, retire and remove. Declared for tests/cluster/test_root_pin_index.cc and test_root_admit_rate.cc.
strata::group::prepared prepare_record(const strata::placement::view& v, NodeId node, const Root::Record& r);
strata::group::prepared prepare_admit(const strata::placement::view& v, const RootRecords::Join& join, std::int64_t now,
									  RootRecords::Admission& decided);
strata::group::prepared prepare_leave(const strata::placement::view& v, NodeId node, const std::set<NodeId>& down,
									  rpc::DepartureAnswer& decided);
strata::group::prepared prepare_retire(const strata::placement::view& v, NodeId node, rpc::DepartureAnswer& decided);
strata::group::prepared prepare_remove(const strata::placement::view& v, NodeId node, bool up, bool force, rpc::DepartureAnswer& decided);
// The copy a refresh reads over `v`: one scan of every node record. Declared for test_root_admit_rate.cc.
RootSnapshot collect(const strata::placement::view& v);

} // namespace cluster::membership
