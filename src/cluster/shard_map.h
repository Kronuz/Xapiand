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

/*
 * The shard map over the root's placement records (docs/mechanisms/shard-groups.md): an index's
 * shards as strata::placement placed them, and what each node opens of a shard's group.
 */

#pragma once

#include <array>       // for std::array
#include <atomic>      // for std::atomic
#include <chrono>      // for std::chrono::seconds
#include <cstddef>     // for std::size_t
#include <cstdint>     // for std::uint32_t, std::uint64_t
#include <functional>  // for std::function
#include <memory>      // for std::shared_ptr
#include <mutex>       // for std::mutex, std::unique_lock
#include <optional>    // for std::optional
#include <string>      // for std::string
#include <unordered_map>  // for std::unordered_map
#include <unordered_set>  // for std::unordered_set
#include <utility>     // for std::pair
#include <vector>      // for std::vector

#include <asio/any_io_executor.hpp>

#include "cluster/deadline.h"           // for WaitBound
#include "cluster/membership_root.h"     // for RootRecords
#include "cluster/rpc_methods.h"         // for rpc::PlacementRequest, rpc::PlacementAnswer
#include "cluster/shard_map_view.h"      // for ShardMapView, ShardReplicas
#include "consensus/types.h"             // for FixedConfiguration, Identity
#include "strata/placement/records.hh"   // for strata::placement::namespace_record, shard

namespace cluster {

class ReplicaCalls;

// A namespace record's shards as search and routing read them: the data members, witnesses left
// out, the preferred leader first.
std::vector<ShardReplicas> replicas_of(const strata::placement::namespace_record& record);

// What node `self` opens of a shard's group. A recorded voter founds it with the record's voters;
// a learner or a witness opens it as a joiner, which repair adds by a membership change (strata's
// placement-repair); any other node holds none of it.
struct GroupInstall {
	enum class Role { none, founder, joiner };
	Role role = Role::none;
	GroupId group = 0;
	std::uint64_t incarnation = 0;
	kronuz::consensus::FixedConfiguration configuration;  // founder: its voters; local is `self`
	bool operator==(const GroupInstall&) const = default;
};
GroupInstall install_of(kronuz::consensus::Identity cluster, const strata::placement::shard& shard, NodeId self);

// The groups `self` opens of an index's record, in shard order; none for a node holding no member.
std::vector<GroupInstall> installs_of(kronuz::consensus::Identity cluster, const strata::placement::namespace_record& record,
									  NodeId self);

// How a node that does not lead the root reaches the one that does.
struct RootLeaderPeer {
	rpc::Client* client = nullptr;
	std::function<NodeId()> leader;  // on the home loop: the root leader membership knows, 0 for none
};

// The shard map on any node (docs/mechanisms/shard-groups.md, "The shard map from any node"). At
// the root leader it reads the root's records; elsewhere it asks the root leader by the placement
// RPC. Every role keeps what it read in the records view (docs/design/records-view.md), which a hit
// reads on the caller's thread: emptied by path as this node's replica applies a change, as the
// root's keepalive answers name one, as a write answers, and on a redirect, an unknown group or an
// incarnation mismatch; whole on a role change, an install, a close or past its bound. Reads
// resume on the awaiting task's scheduler; the calls below marked so are the home loop's.
class ShardMap final : public ShardMapView, public IndexRecords {
public:
	using Remote = RootLeaderPeer;
	// About 100 bytes a record at rf 3: 65,536 records hold under 8 MiB; a miss costs one RPC (none at the leader).
	static constexpr std::size_t default_capacity = 65536;

	// `root` is this node's root records, null on a node holding none; `home` runs their answers.
	ShardMap(membership::RootRecords* root, NodeId self, std::function<bool(NodeId)> up, asio::any_io_executor home,
			 Remote remote = {}, std::size_t capacity = default_capacity);

	// From any thread, never inside one of the map's handlers: a handler running `this` ends first, and none runs it
	// after (docs/mechanisms/stop.md, "The shard map's life").
	~ShardMap() override;

	NodeId self() const override { return self_; }
	// From any thread: the map's handlers end here, as at its destruction; a lookup in flight is not answered.
	void stop() { end(); }
	// On the home loop, at an open node's quiesce, before its root closes: every lookup in flight answers unknown
	// now, whatever it waits on (an ask, a backoff, its own root's op), and a new one answers unknown at once
	// (docs/mechanisms/stop.md, "Root lookups at the stop").
	void quiesce();
	// The view's record, else the root's answer, kept: present, absent (a tombstone too) or unknown.
	// The root is asked until `deadline`, its caller's bound's.
	task::task<IndexShards> shards(std::string_view index, rpc::Clock::time_point deadline) const override;
	task::task<std::vector<std::string>> indexes(std::string_view prefix, WaitBound bound) const override;
	// The root's index paths under `prefix`, at most `limit` (0: all); nullopt when the root did not answer.
	task::task<std::optional<std::vector<std::string>>> paths(std::string prefix, std::size_t limit, WaitBound bound) const;
	bool up(NodeId node) const override { return !up_ || up_(node); }

	// An index's record, placed on the active nodes when it is first created: what a first write
	// creates. nullopt when the root did not commit it (no leader, no active node).
	task::task<std::optional<strata::placement::namespace_record>> create(std::string index, std::size_t shards, std::uint32_t rf, WaitBound bound) const;
	task::task<std::optional<strata::placement::namespace_record>> record(std::string index, WaitBound bound) const;
	// A record with its version, the stamp an attributes replace is conditioned on (R-P2b): present, absent or
	// unknown, as read(). The view answers present at root index 0 when it holds the record.
	task::task<membership::RootRead> stamped(std::string index, rpc::Clock::time_point deadline) const;
	// Replaces `index`'s attributes at `read` (strata::placement::replace_attributes), the root asked until `deadline`:
	// the answer names the record as read after it. Its answer empties the view's path, whatever the outcome.
	task::task<membership::AttributesAnswer> replace_attributes(std::string index, strata::placement::namespace_stamp read,
																std::string attributes, rpc::Clock::time_point deadline) const;
	// The record read at the root leader, never the view: present or absent at a root index, or
	// unknown (no leader, no answer, a corrupt record) (shard-group-host R1, D8's scan). The view takes
	// what it answers.
	task::task<membership::RootRead> read(std::string index, WaitBound bound) const;
	// The paths whose tombstone names `node` among its holders (src/cluster/tombstone.h); nullopt when the root did not
	// answer.
	task::task<std::optional<std::vector<std::string>>> tombstones(NodeId node, WaitBound bound) const;

	// How long a blocked caller waits past its read's end for a home loop that is late to answer.
	static constexpr std::chrono::seconds late_answer{4};
	// IndexRecords: the root asked until the caller's bound (index_paths: its deadline) passes. An index the pool
	// creates is recorded with one shard at rf 1 until the write path places its shards (B4).
	std::optional<std::vector<Founding>> record_index(const std::string& index, const WaitBound& bound) override;
	RecordRead read_index(const std::string& index, const WaitBound& bound) override;
	std::optional<std::vector<std::string>> index_paths(const std::string& prefix, std::size_t limit, std::chrono::steady_clock::time_point deadline) override;

	// Home loop: the root epoch moved from `known` to `epoch` (docs/design/shard-group-host/schema-record.md, "Path
	// invalidation"): the paths `change` names are forgotten, cached and placed, or every record when it is a whole
	// drop, when `known` is not the epoch this cache is at, or when the epoch went back.
	void changed(std::uint64_t known, std::uint64_t epoch, const rpc::RootChange& change);
	// From any thread: the whole drops so far, by RootChange::Whole (`no` unused; /:metrics'
	// `xapiand_cluster_cache_drops_total`), the view's clears at its bound, and the placement RPCs this node asked
	// (`xapiand_cluster_root_asks_total`).
	// Home loop: the `found` calls this node made (a test's count).
	std::array<std::uint64_t, rpc::RootChange::reasons> drops() const noexcept {
		std::array<std::uint64_t, rpc::RootChange::reasons> out{};
		for (std::size_t i = 0; i != out.size(); ++i) {
			out[i] = drops_[i].load(std::memory_order_relaxed);
		}
		return out;
	}
	std::uint64_t bounded() const noexcept { return bounded_.load(std::memory_order_relaxed); }
	std::uint64_t asked() const noexcept { return asked_.load(std::memory_order_relaxed); }
	// The asks `serve` answered unplaced (refused before proposed), from any thread: a test's count.
	std::uint64_t served_unplaced() const noexcept { return served_unplaced_.load(std::memory_order_relaxed); }
	std::uint64_t founds() const noexcept { return founds_; }
	// The create's coordinator (docs/design/shard-group-host/join-leave.md, "Where the coordinator runs"), from any
	// thread: an index placed here before answers at once; else the root's record is read. A record present is
	// placed (placed_ caches it), unless this node's own create of it left a voter unfounded; an absent one is created
	// with `shards` at `rf` (refused when `rf` exceeds `nodes`). Each create calls `found` at each voter of each shard
	// (`local` for this node), retried until `deadline`. `done` runs on the home loop.
	void place(std::string index, std::size_t shards, std::uint32_t rf, std::size_t nodes, ReplicaCalls* local,
			   WaitBound bound, std::function<void(Placement)> done) const;

	// Home loop: a redirect, an unknown group or an incarnation mismatch named `index` stale.
	void forget(const std::string& index) const;
	// From any thread: the records the view holds.
	std::size_t cached() const noexcept { return view_->size(); }

	// Serves the placement method from this node's root records; before the transport serves.
	void serve(rpc::Service& service);

private:
	using Record = std::optional<strata::placement::namespace_record>;
	using Answer = std::optional<rpc::PlacementAnswer>;
	using Generation = membership::RecordsView::Generation;
	// The map's life as its handlers see it: each handler that runs `this` holds `m` from its first line, and returns
	// at once when `alive` is false; end() clears `alive` under `m`. No hold runs inside another: the root, the
	// replies and the timers post their answers, so an end inside a handler hangs there.
	struct Life {
		std::mutex m;
		bool alive = true;
	};
	using Held = std::unique_lock<std::mutex>;
	// A handler's hold of `life`: owned while the map lives, released (false) once it ended.
	static Held hold(Life& life);
	void end() const;
	bool leads() const;
	// From any thread: the operation at the root leader, asked again while none is known or an ask failed in a way
	// `again_after` allows, until `bound`'s deadline; `done` runs on the home loop, nullopt when none answered. A
	// write's answer (create, attributes) first empties its path in the view, whatever it answered.
	void lookup(rpc::PlacementRequest request, const WaitBound& bound, std::function<void(Answer)> done) const;
	void lookup_until(rpc::PlacementRequest request, rpc::Clock::time_point until, std::chrono::milliseconds backoff,
					  std::function<void(Answer)> done) const;
	// Home loop: one try of a lookup that `inflight_` holds; asked again through `again`.
	void lookup_from(rpc::PlacementRequest request, rpc::Clock::time_point until, std::chrono::milliseconds backoff,
					 std::function<void(Answer)> done) const;
	void ask(rpc::PlacementRequest request, NodeId to, bool redirected, rpc::Clock::time_point until,
			 std::chrono::milliseconds backoff, std::function<void(Answer)> done) const;
	// Home loop: `request` asked again after `backoff`, or nullopt when that passes `until`.
	void again(rpc::PlacementRequest request, rpc::Clock::time_point until, std::chrono::milliseconds backoff,
			   std::function<void(Answer)> done) const;
	// Home loop: a fill's answer read at `at`: a present record kept unless an erase or clear since refused it, an
	// absent one erased; unknown keeps nothing.
	void fill(const membership::ViewKey& key, const membership::RootRead& r, Generation at) const;
	// Home loop, at the root leader: its answer to `request`, and whether a write was unplaced (refused before it was
	// proposed: nothing of it can commit, so it is asked again), which answers nullopt.
	void answer(rpc::PlacementRequest request, rpc::Clock::time_point until, std::function<void(Answer, bool)> done) const;
	// From a thread that is no loop: the root's answer to `request`, asked until `until`; nullopt when none answered,
	// or when the home loop has not answered by `late_answer` past `until`.
	Answer blocking(rpc::PlacementRequest request, rpc::Clock::time_point until) const;
	// Home loop, the coordinator's steps 2-3: `found` at every voter of `record`'s shards, read at `root_index`; `done`
	// once every shard has a quorum of `ok` (a gone voter never holds the write for the deadline), else at the deadline.
	void found_all(std::string index, const strata::placement::namespace_record& record, std::uint64_t root_index,
				   ReplicaCalls* local, const WaitBound& bound, rpc::Clock::time_point deadline, std::function<void(Placement)> done) const;
	// Home loop: this node's founds of `calls` from `i` on, one after another in shard order, so a crash leaves the
	// shards before it whole; `answered(shard, ok)` for each.
	void found_here(std::shared_ptr<std::vector<std::pair<std::size_t, rpc::FoundRequest>>> calls, std::size_t i,
					ReplicaCalls* local, const WaitBound& bound, rpc::Clock::time_point deadline, std::shared_ptr<const bool> settled,
					std::function<void(std::size_t, bool)> answered) const;
	// Home loop: one voter's `found` (a local one takes `bound`), retried with backoff until `deadline` or until `settled` (the write answered: the
	// next one calls it again); `answered(ok)` on the home loop.
	void found_at(NodeId node, rpc::FoundRequest request, ReplicaCalls* local, const WaitBound& bound, rpc::Clock::time_point deadline,
				  std::shared_ptr<const bool> settled, std::chrono::milliseconds backoff, std::function<void(bool)> answered) const;

	membership::RootRecords* root_;
	NodeId self_;
	std::function<bool(NodeId)> up_;
	asio::any_io_executor home_;
	std::shared_ptr<Life> life_ = std::make_shared<Life>();  // every handler's copy; ended by end(), from any thread
	bool quiesced_ = false;  // the home loop's: true once quiesce() ran
	// The home loop's: each lookup's caller, from its start to its one answer; quiesce() answers those left.
	mutable std::unordered_map<std::uint64_t, std::function<void(Answer)>> inflight_;
	mutable std::uint64_t lookups_ = 0;
	Remote remote_;
	std::size_t capacity_;
	std::shared_ptr<membership::RecordsView> view_;  // the root records', or this map's own on a node holding none
	mutable std::unordered_set<std::string> placed_;  // the home loop's: a cache of the root's records read placed
	// The home loop's: indexes this node created whose founds missed a voter, founded again at their next write until
	// every voter answers; one per such create, so bounded by the creates made here.
	mutable std::unordered_set<std::string> owed_;
	std::uint64_t epoch_ = 0;  // the home loop's: the root epoch the cache and placed_ are at
	std::array<std::atomic<std::uint64_t>, rpc::RootChange::reasons> drops_{};
	mutable std::atomic<std::uint64_t> bounded_{0};  // the view's clears at its bound; the home loop counts
	mutable std::atomic<std::uint64_t> asked_{0};  // any thread reads it (/:metrics); the home loop counts
	mutable std::atomic<std::uint64_t> served_unplaced_{0};  // any thread reads it; the home loop counts
	mutable std::uint64_t founds_ = 0;
};

}  // namespace cluster
