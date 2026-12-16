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
 * What a search reads of the shard map (docs/mechanisms/distributed-search.md): an index's shards, the
 * nodes holding each one's data, and which of them to ask. The root's namespace records
 * (strata::placement::namespace_record) are its source; the shard-map task implements this view over
 * them, and StaticShardMap stands in until then.
 */

#pragma once

#include <array>        // for std::array
#include <chrono>       // for std::chrono::steady_clock
#include <cstddef>      // for std::size_t
#include <cstdint>      // for std::uint64_t
#include <functional>   // for std::function
#include <map>          // for std::map
#include <optional>     // for std::optional
#include <set>          // for std::set
#include <string>       // for std::string
#include <string_view>  // for std::string_view
#include <vector>       // for std::vector

#include "cluster/deadline.h"   // for WaitBound
#include "task.hh"      // for task::task

namespace cluster {

using NodeId = std::uint64_t;   // consensus's NodeId, placement's node_id; 0 is no node
using GroupId = std::uint64_t;  // placement's group_id; 0 is no group

// One shard of an index as search reads it: its group, and the nodes that hold its data (a namespace
// record's members less its witnesses), the preferred leader first.
struct ShardReplicas {
	GroupId group = 0;
	std::uint64_t incarnation = 0;
	std::vector<NodeId> replicas;
	bool operator==(const ShardReplicas&) const = default;
};

// An index's shards as the root answers them (docs/mechanisms/index-delete.md, "The root read's states"): present, in
// shard order; absent (no record, or a tombstone); unknown (the root did not answer, or no node runs); closed (a cluster
// of one with its port closed: its own root, whose indexes resolve from their own metadata).
struct IndexShards {
	enum class Outcome : std::uint8_t { unknown = 0, present, absent, closed };
	Outcome outcome = Outcome::unknown;
	std::vector<ShardReplicas> shards;   // present's
	bool operator==(const IndexShards&) const = default;
};

class ShardMapView {
public:
	virtual ~ShardMapView() = default;

	// This node.
	virtual NodeId self() const = 0;

	// The index's shards: present, absent, or unknown when the root did not answer by `deadline`.
	virtual task::task<IndexShards> shards(std::string_view index, std::chrono::steady_clock::time_point deadline) const = 0;

	// The index paths that start with `prefix` (every one for an empty prefix), sorted: an index
	// pattern's candidates, from the root's records by prefix scan, nested paths included.
	virtual task::task<std::vector<std::string>> indexes(std::string_view prefix, WaitBound bound) const = 0;

	// False for a node the directory holds `down` (cluster-membership); a search asks it last.
	virtual bool up(NodeId node) const = 0;
};

// The root's index records as the pool and index patterns use them (docs/mechanisms/distributed-search.md,
// "Patterns from the root"): every node creates and deletes indexes through them, a cluster of one
// included. Blocking, from a thread that is no loop; false or nullopt when the root did not answer.
// What this node founds of one shard of a recorded index (docs/design/shard-group-host.md, D3, D5):
// the record's group and incarnation, this node's member incarnation (its node id), the cluster and
// the record's voters. Group 0: the record names this node no voter of the shard.
struct Founding {
	GroupId group = 0;
	std::uint64_t incarnation = 0;
	NodeId member = 0;
	std::array<char, 16> cluster{};
	std::vector<NodeId> voters;
	bool operator==(const Founding&) const = default;
};

// A pure read of an index's record at the root leader (shard-group-host R1): present, with per shard
// what this node founds of it, or absent, each at the root index read; unknown (no leader, no answer,
// a corrupt record) changes nothing.
struct RecordRead {
	enum class Outcome : std::uint8_t { unknown = 0, present, absent, deleted };   // deleted: a tombstone (absent's answers)
	Outcome outcome = Outcome::unknown;
	std::uint64_t index = 0;      // present, absent: the root index read at
	std::vector<Founding> shards;  // present's, in shard order
	bool operator==(const RecordRead&) const = default;
};

// The create's coordinator's answer (docs/design/shard-group-host/join-leave.md, "Where the coordinator runs"): every
// shard has a quorum of founders; the root did not answer (nothing recorded); or a shard's founders did not answer by
// the deadline (the record stays). `clamped` names the asked and placed copies when the create asked more than nodes.
struct Placement {
	// deleted: the record is a tombstone, its holders leaving; nothing writes it until the last ack erases it.
	enum class Outcome : std::uint8_t { placed = 0, unknown, unfounded, deleted };
	Outcome outcome = Outcome::unknown;
	std::string reason;
	std::string clamped;
};

class IndexRecords {
public:
	virtual ~IndexRecords() = default;
	// The create's coordinator: records `index` with `shards` at `rf` unless it is recorded (a record answers itself),
	// then calls `found` at each voter of each shard until `bound`'s deadline (a local found takes `bound`); `done` runs on another thread. Without a cluster,
	// nothing is placed.
	virtual void place_index(std::string /*index*/, std::size_t /*shards*/, std::uint32_t /*rf*/, const WaitBound& /*bound*/,
							 std::function<void(Placement)> done) {
		done({Placement::Outcome::placed, {}});
	}
	// Records `index`, placed on the active nodes, or finds it recorded: per shard, what this node
	// founds of it. Each of the three asks the root until `bound`'s deadline.
	virtual std::optional<std::vector<Founding>> record_index(const std::string& index, const WaitBound& bound) = 0;
	// Reads `index`'s record, never creating it.
	virtual RecordRead read_index(const std::string& index, const WaitBound& bound) = 0;
	// Deletes `index`'s record: true once none is left.
	virtual bool drop_index(const std::string& index, const WaitBound& bound) = 0;
	// The recorded index paths that start with `prefix`, sorted, the first `limit` of them (0: all); nullopt when the
	// root did not answer by `deadline`.
	virtual std::optional<std::vector<std::string>> index_paths(const std::string& prefix, std::size_t limit, std::chrono::steady_clock::time_point deadline) = 0;
};

// The order a search asks a shard's replicas in: this node first when it holds one, then the others
// that are up in the record's order, then the ones that are down.
std::vector<NodeId> replica_order(const ShardMapView& map, const ShardReplicas& shard);

// A shard map held in memory, set whole: one node's indexes, or a placement a test lays out. It
// stands in for the root's records until the shard-map task replaces it.
class StaticShardMap final : public ShardMapView {
public:
	explicit StaticShardMap(NodeId self) : self_(self) { }

	void set(std::string index, std::vector<ShardReplicas> shards);
	void set_down(NodeId node, bool down);

	NodeId self() const override { return self_; }
	// Present when set, absent otherwise; an index set unknown answers unknown.
	task::task<IndexShards> shards(std::string_view index, std::chrono::steady_clock::time_point deadline) const override;
	task::task<std::vector<std::string>> indexes(std::string_view prefix, WaitBound bound) const override;
	bool up(NodeId node) const override { return !down_.contains(node); }
	void set_unknown(std::string index);

private:
	NodeId self_;
	std::map<std::string, std::vector<ShardReplicas>, std::less<>> indexes_;
	std::set<std::string, std::less<>> unknown_;
	std::set<NodeId> down_;
};

}  // namespace cluster
