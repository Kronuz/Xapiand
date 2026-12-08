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
 * Write routing (cluster-release D8; docs/mechanisms/shard-groups.md): the node that receives a write
 * sends it to its group's leader. It reads the leader hint it learned last, and the node it asks
 * either serves the write (it leads) or answers not_leader with its own hint, which the receiving
 * node follows once: a write takes one forward with a fresh hint and at most two with a stale one.
 * A second miss is an election in progress and answers 503 with Retry-After, as a group with no
 * quorum does. A call the server may have run is never sent again: its answer is an unknown outcome.
 */

#pragma once

#include <chrono>         // for std::chrono::seconds, std::chrono::milliseconds
#include <cstddef>        // for std::size_t
#include <cstdint>        // for std::uint64_t
#include <map>            // for std::map
#include <mutex>          // for std::mutex
#include <optional>       // for std::optional
#include <set>            // for std::set
#include <string>         // for std::string
#include <utility>        // for std::pair

#include "cluster/rpc_methods.h"     // for rpc::Relayed, rpc::Answer, rpc::Failure, rpc::Client
#include "cluster/shard_map_view.h"  // for ShardMapView, ShardReplicas, NodeId, GroupId
#include "task.hh"                   // for task::task, task::scheduler_ref

namespace cluster {

// The attempts a write takes: the hinted node, then the one its redirect names (D8).
inline constexpr unsigned max_attempts = 2;
// What a 503 asks the client to wait: the minimum election timeout, by which a new leader is known.
inline constexpr std::chrono::seconds retry_after{1};
// The leader hints a node keeps: D5's shard-map cache bound (RESOLVER_CACHE_SIZE's 10^4).
inline constexpr std::size_t leader_hints_capacity = 10'000;

// A write's end at one node: its answer and body, or the failure.
struct Served {
	std::optional<rpc::Failure> failure;
	rpc::Answer answer;
	std::string body;
};

// How a receiving node reaches the others: forward_write over the shard RPC.
class WritePeers {
public:
	virtual ~WritePeers() = default;
	virtual task::task<Served> forward(NodeId node, rpc::Relayed request, std::string body) = 0;
};

// The writes this node serves: proposed on its group when it leads, a not_leader failure carrying
// its hint (0 when it knows none) when it does not. It never forwards: the receiving node does.
class LocalWrites {
public:
	virtual ~LocalWrites() = default;
	virtual task::task<Served> serve(rpc::Relayed request, std::string body) = 0;
};

// The leader each group had when this node last heard, by group and incarnation. Never written to
// the root (D5): learned from answers and redirects. Thread-safe. A full table drops its lowest
// group, whose next write costs one redirect. It also keeps the nodes the transport reported gone
// (routed-write.md, "Reachability"): never a first or untried target until one answers again.
class LeaderHints {
public:
	explicit LeaderHints(std::size_t capacity = leader_hints_capacity) : capacity_(capacity) { }

	NodeId leader(GroupId group, std::uint64_t incarnation) const;
	void learn(GroupId group, std::uint64_t incarnation, NodeId leader);
	void forget(GroupId group, std::uint64_t incarnation);
	std::size_t size() const;

	// The transport's node-pair detector reported `node` gone; an answer or a refusal from it is `heard`.
	void gone(NodeId node);
	void heard(NodeId node);
	bool reachable(NodeId node) const;

private:
	std::size_t capacity_;
	mutable std::mutex mutex_;
	std::map<std::pair<GroupId, std::uint64_t>, NodeId> hints_;
	std::set<NodeId> gone_;   // at most the directory's nodes
};

// A routed write's end at the receiving node.
struct Routed {
	int status = 503;                    // the HTTP status to answer
	Served served;                       // the serving node's answer, or the last failure
	unsigned forwards = 0;               // calls to other nodes
	std::optional<std::chrono::seconds> retry_after;  // set on every 503
	bool unknown_outcome = false;        // the write may have applied: its retry is idempotent by version
};

// Routes `request` (its group and incarnation set) to the shard's leader.
task::task<Routed> route_write(const ShardMapView& map, LeaderHints& hints, LocalWrites& local, WritePeers& peers,
	const ShardReplicas& shard, rpc::Relayed request, std::string body);

// Serves forward_write on a node: the relayed write to `local`, its body buffered to `body_bytes`. A
// request relayed more than max_attempts times is refused bad_request. Runs `local` on `scheduler`.
void serve_forward_write(task::scheduler_ref scheduler, LocalWrites& local, std::shared_ptr<rpc::ServerCall> call,
	std::uint64_t body_bytes = rpc::envelope_bytes);

// WritePeers over the shard RPC; each forward's deadline is `attempt` from when it is sent.
class RpcWritePeers final : public WritePeers {
public:
	explicit RpcWritePeers(rpc::Client& client, std::chrono::milliseconds attempt = std::chrono::milliseconds{30'000})
		: client_(client), attempt_(attempt) { }
	task::task<Served> forward(NodeId node, rpc::Relayed request, std::string body) override;

private:
	rpc::Client& client_;
	std::chrono::milliseconds attempt_;
};

}  // namespace cluster
