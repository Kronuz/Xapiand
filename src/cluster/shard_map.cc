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

#include "cluster/shard_map.h"

#include <utility>  // for std::move

#include "task_asio.hh"  // for task::await_asio

namespace cluster {

namespace sp = strata::placement;
namespace cs = kronuz::consensus;

std::vector<ShardReplicas>
replicas_of(const sp::namespace_record& record)
{
	std::vector<ShardReplicas> out;
	out.reserve(record.shards.size());
	for (const auto& s : record.shards) {
		ShardReplicas r{s.group, s.incarnation, {}};
		for (const auto& m : s.members) {
			if (m.role != sp::role::witness) {
				r.replicas.push_back(m.node);
			}
		}
		out.push_back(std::move(r));
	}
	return out;
}


GroupInstall
install_of(cs::Identity cluster, const sp::shard& shard, NodeId self)
{
	GroupInstall g;
	g.group = shard.group;
	g.incarnation = shard.incarnation;
	for (const auto& m : shard.members) {
		if (m.node == self) {
			g.role = m.role == sp::role::voter ? GroupInstall::Role::founder : GroupInstall::Role::joiner;
		}
	}
	if (g.role == GroupInstall::Role::none) {
		return g;
	}
	g.configuration.cluster = cluster;
	g.configuration.local = self;
	// One configuration id per group incarnation, the same at every founder: 'G', the group id
	// and the incarnation's low 56 bits, big-endian.
	g.configuration.configuration[0] = 'G';
	for (int i = 0; i != 8; ++i) {
		g.configuration.configuration[std::size_t(1 + i)] = static_cast<char>((shard.group >> (8 * (7 - i))) & 0xff);
	}
	for (int i = 0; i != 7; ++i) {
		g.configuration.configuration[std::size_t(9 + i)] = static_cast<char>((shard.incarnation >> (8 * (6 - i))) & 0xff);
	}
	if (g.role == GroupInstall::Role::founder) {
		for (const auto& m : shard.members) {
			if (m.role == sp::role::voter) {
				g.configuration.voters.push_back(m.node);
			}
		}
	}
	return g;
}


std::vector<GroupInstall>
installs_of(cs::Identity cluster, const sp::namespace_record& record, NodeId self)
{
	std::vector<GroupInstall> out;
	for (const auto& s : record.shards) {
		auto g = install_of(cluster, s, self);
		if (g.role != GroupInstall::Role::none) {
			out.push_back(std::move(g));
		}
	}
	return out;
}


RootShardMap::RootShardMap(membership::RootRecords& root, NodeId self, std::function<bool(NodeId)> up)
	: root_(root), self_(self), up_(std::move(up))
{
}


task::task<std::optional<sp::namespace_record>>
RootShardMap::record(std::string index) const
{
	co_return co_await task::await_asio<void(std::optional<sp::namespace_record>)>(
		[&](auto done) { root_.index_at(std::move(index), std::move(done)); });
}


task::task<std::optional<sp::namespace_record>>
RootShardMap::create(std::string index, std::size_t shards, std::uint32_t rf) const
{
	co_return co_await task::await_asio<void(std::optional<sp::namespace_record>)>(
		[&](auto done) { root_.create_index(std::move(index), shards, rf, std::move(done)); });
}


task::task<std::vector<ShardReplicas>>
RootShardMap::shards(std::string_view index) const
{
	const auto r = co_await record(std::string(index));
	co_return r ? replicas_of(*r) : std::vector<ShardReplicas>{};
}


task::task<std::vector<std::string>>
RootShardMap::indexes(std::string_view prefix) const
{
	co_return co_await task::await_asio<void(std::vector<std::string>)>(
		[prefix = std::string(prefix), this](auto done) mutable { root_.paths(std::move(prefix), std::move(done)); });
}

}  // namespace cluster
