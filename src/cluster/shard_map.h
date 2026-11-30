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
#include <cstddef>     // for std::size_t
#include <cstdint>     // for std::uint32_t, std::uint64_t
#include <functional>  // for std::function
#include <optional>    // for std::optional
#include <string>      // for std::string
#include <vector>      // for std::vector

#include "cluster/membership_root.h"     // for RootRecords
#include "cluster/shard_map_view.h"      // for ShardMapView, ShardReplicas
#include "consensus/types.h"             // for FixedConfiguration, Identity
#include "strata/placement/records.hh"   // for strata::placement::namespace_record, shard

namespace cluster {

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

// ShardMapView over the root's records on the node holding the root: each read goes to the root
// group's loop and resumes on the awaiting task's scheduler. `up` answers liveness (membership's).
class RootShardMap final : public ShardMapView {
public:
	RootShardMap(membership::RootRecords& root, NodeId self, std::function<bool(NodeId)> up);

	NodeId self() const override { return self_; }
	task::task<std::vector<ShardReplicas>> shards(std::string_view index) const override;
	task::task<std::vector<std::string>> indexes(std::string_view prefix) const override;
	bool up(NodeId node) const override { return !up_ || up_(node); }

	// An index's record, placed on the active nodes when it is first created: what a first write
	// creates. nullopt when the root did not commit it (no leader, no active node).
	task::task<std::optional<strata::placement::namespace_record>> create(std::string index, std::size_t shards, std::uint32_t rf) const;
	task::task<std::optional<strata::placement::namespace_record>> record(std::string index) const;

private:
	membership::RootRecords& root_;
	NodeId self_;
	std::function<bool(NodeId)> up_;
};

}  // namespace cluster
