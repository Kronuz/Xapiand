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

// The server's one seam to the cluster side (docs/mechanisms/cluster-membership.md, "The server"):
// std types alone, so no consensus, asio or msgpack header reaches the server's sources.

#pragma once

#include <array>       // for std::array
#include <atomic>      // for std::atomic
#include <chrono>      // for std::chrono::milliseconds
#include <cstdint>     // for std::uint16_t, std::uint64_t
#include <exception>   // for std::exception_ptr
#include <functional>  // for std::function
#include <memory>      // for std::unique_ptr
#include <optional>    // for std::optional
#include <stdexcept>   // for std::runtime_error
#include <string>      // for std::string
#include <vector>      // for std::vector

#include "cluster/membership_root.h" // for membership::RootRead, membership::AttributesAnswer
#include "cluster/rpc_methods.h"     // for rpc::RootChange
#include "cluster/search_parts.h"    // for SearchParts, Asked
#include "cluster/shard_map_view.h"  // for IndexRecords
#include "cluster/write_route.h"     // for LocalWrites, Routed, rpc::Relayed
#include "task.hh"                   // for task::cancel_token

namespace cluster {

class ReplicaCalls;  // cluster/replica_calls.h

class Groups;

// A cluster of one keeps its indexes' schemas in their shards' metadata; its first token moves them into the root's
// index records before the port opens (docs/design/shard-group-host/schema-record.md, "Growing from one"). The move
// is one task run(); its steps await, none blocks.
class SchemaMoves {
public:
	virtual ~SchemaMoves() = default;
	// Runs `move` where the schemas are read (a task the shutdown drains before the indexes close); `done` once it
	// ends, with its error.
	virtual void run(task::task<void> move, std::function<void(std::exception_ptr)> done) = 0;
	// Holds schema writes off the metadata (answered 503 with Retry-After) and ends once none is in flight: false
	// when one still is past its bound.
	virtual task::task<bool> hold() = 0;
	// Ends the hold: `opened`, every index reads its record from now on; else the metadata as before.
	virtual void release(bool opened) = 0;
	// `index`'s schema as its shards' metadata holds it, as a record's attributes (empty: the initial schema);
	// nullopt when it could not be read.
	virtual task::task<std::optional<std::string>> attributes(std::string index) = 0;
};

inline constexpr std::uint16_t default_cluster_port = 9880;

// One node of the directory as this node applied it (`GET /`'s `nodes`).
struct ServerMember {
	std::uint64_t node = 0;
	std::string name;     // its keepalive's name, as its record holds it
	std::string peer;     // its cluster port, host:port; empty for a cluster of one with its port closed
	bool leader = false;  // it leads the root group, as this node knows
	std::string root;     // its role in the root as the applied directory records it: voter, learner, witness or empty
};

struct ServerOptions {
	// The state directory: node.key, node.pem and ca.pem (ca.key on a founder), the `open` marker
	// once a token was made, and the local socket `control.sock`; made 0700.
	std::string state;
	// --token or XAPIAND_TOKEN: an empty state directory joins its cluster with it; none founds one.
	std::string token;
	std::chrono::milliseconds join_limit = std::chrono::hours(24 * 365);  // a token join's wait
	std::function<bool()> stopping;           // a token join's wait ends once it answers true
	std::string bind;                         // the cluster port's address, as others dial it
	std::uint16_t port = default_cluster_port;
	std::vector<std::string> seeds;           // --seed HOST[:PORT], the port defaulting to 9880
	bool multicast = true;                    // announcements, and the announced ports as seeds, a token join's too
	std::string name, http;                   // as this node's keepalive reports them
	// A generated name another node of the cluster holds draws another here (the name returned, which the
	// caller keeps); none for a name the user gave, which a join refuses with NameTaken.
	std::function<std::string()> rename;
	std::string cluster;                      // the cluster's name, as a founding records it
	std::string root;                         // the root group's directory, held by node 1
	Groups* groups = nullptr;                 // the journal host every group runs on (D1): the manager's, outliving the server
	std::uint64_t boot = 0;                   // this process start's random id
	// M7: a boot refused after it ran (`duplicate`: another boot of this node was admitted while it
	// was cut off), on a cluster loop: the server must stop and exit nonzero naming `line`.
	std::function<void(const std::string& line)> on_refused;
	// M6: this node left its cluster (its marker saved, the `node leave` caller answered), on a
	// cluster loop: the server must stop, erase_retired(), and exit 0.
	std::function<void()> on_retired;
	enum class Level { notice, warning };
	std::function<void(Level, const std::string&)> log;  // liveness, refusals, joins; never a secret
	// The directory and its root leader each time either moves, on a cluster loop; a cluster of one
	// with its port closed is this node alone, leading, given once from the constructor.
	std::function<void(std::vector<ServerMember>)> on_members;
};


// M7: this boot was refused (`stale` or `duplicate`) before it served; nothing was opened, so
// the process may exit at once. The message is the refusal's line.
struct AdmissionRefused : std::runtime_error {
	using std::runtime_error::runtime_error;
};

class Server {
  public:
	// Resolves the identity (founding, or joining with the token, waiting for a member) and binds
	// the local socket, and the cluster port once open; throws std::runtime_error naming what failed.
	explicit Server(ServerOptions options);
	~Server();
	Server(const Server&) = delete;
	Server& operator=(const Server&) = delete;

	// From a thread that is none of the cluster's loops (the server's main thread).
	void start();
	void stop();  // quiesce(), then unbind(); idempotent
	// The process stop's halves (docs/mechanisms/shard-groups.md, "The process stop"): quiesce() stops membership and
	// closes an open node's root (its root reads answer unknown after); the transport still carries the shard groups
	// the pool hosts, so their closes end, until unbind() closes a closed node's own root (open for the drain until
	// then) and drains and unbinds the transport (quiescing first when no quiesce ran). Each idempotent. Each answers
	// false when its wait passed its `deadline` (Node::quiesce, Node::unbind), never throwing: the server must
	// outlive the process.
	bool quiesce(std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max());
	bool unbind(std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max());
	// The last slice of a process stop's one bound (D16), kept for unbind(): an idle closed root's close and the
	// transport's drain, about 0.5 s and 0.74 s at worst measured, twice that (docs/mechanisms/node-teardown.md).
	static constexpr std::chrono::milliseconds unbind_reserve{1500};
	// When a stop bounded by `deadline` ends its steps before unbind(deadline) that go on past their own end, so
	// unbind has the reserve; a step whose end abandons the stop abandons at `deadline`, since no unbind follows it.
	static constexpr std::chrono::steady_clock::time_point before_unbind(std::chrono::steady_clock::time_point deadline) noexcept {
		return deadline - unbind_reserve;
	}
	// Requested once stop() starts: a caller's retries of this server (index_delete::reconcile) wait on it and end.
	task::cancel_token stopping() const noexcept;

	std::uint64_t node() const noexcept;
	std::array<char, 16> cluster() const noexcept;  // the cluster's id, as its markers name it
	// The root's index records, from any thread that is no loop: unanswered (false, nullopt) while the root cannot
	// be read (before start(), after an open node's quiesce(), after a closed node's unbind()).
	IndexRecords& records() noexcept;
	// D5's calls to this node's replicas (found, replica_join, leave) go to `calls` from now on; null refuses them.
	void set_replicas(ReplicaCalls* calls) noexcept;
	// D8's writes this node serves (forward_write) go to `writes` from now on; null refuses them.
	void set_writes(LocalWrites* writes) noexcept;
	// D10's parts this node serves (stats, search_partial) go to `parts` from now on; null refuses them.
	void set_searches(SearchParts* parts) noexcept;
	// From any thread once started: `envelope` asked of `node` as `method` within `deadline`, the caller resuming
	// wherever the answer arrives; a failure not_connected while no node runs.
	task::task<Asked> ask(NodeId node, rpc::Method method, std::string envelope, rpc::Clock::time_point deadline);
	// From any thread: false for a node the directory holds `down` (ShardMapView::up); true while no node runs.
	bool up(NodeId node) noexcept;
	// A cluster of one's schemas move into the root's records through `moves` at its first token; null moves none,
	// set once a move in flight ended.
	void set_schema_moves(SchemaMoves* moves) noexcept;
	// From any thread once started (D8): `request` routed to the leader of `shard` (the record's), the
	// caller resuming wherever the answer arrives; nullopt when it is served here (Node::route), or on a node with
	// no cluster port (a cluster of one holds every shard). Answered by the request's `deadline` (request_budget from its arrival).
	task::task<std::optional<Routed>> route(ShardReplicas shard, bool read, rpc::Relayed request, std::string body,
		rpc::Clock::time_point deadline);
	// A write whose body streams past the buffered bound (Node::route_stream); nullopt when it is served here.
	task::task<std::optional<Routed>> route_stream(ShardReplicas shard, rpc::Relayed request, BodyReader& body,
		rpc::Clock::time_point deadline);
	// The root reads below answer present, absent or unknown (docs/mechanisms/index-delete.md, "The root read's
	// states"): unknown when the root did not answer, or none can be read (starting, an open node quiesced, a closed
	// node unbound). A closed cluster of one reads its own root, readable until unbind.
	// From any thread once started: `index`'s shards as the root records them (Node::shards); closed: a cluster of one
	// resolves its indexes from its own metadata. The root is asked until `deadline`.
	task::task<IndexShards> shards(std::string index, rpc::Clock::time_point deadline);
	// From any thread once started (R-P2b, docs/design/shard-group-host/schema-record.md): `index`'s record with its
	// version, from the shard map's cache or the root. The root is asked until `deadline`.
	task::task<membership::RootRead> record(std::string index, rpc::Clock::time_point deadline);
	// From any thread once started: `index`'s attributes replaced at `read` (strata::placement::replace_attributes),
	// routed to the root's leader (a closed cluster of one's own root), asked until `deadline`.
	task::task<membership::AttributesAnswer> replace_attributes(std::string index,
		strata::placement::namespace_stamp read, std::string attributes, rpc::Clock::time_point deadline);
	// From any thread once started: `index`'s record read at the root's leader, never a cache.
	task::task<membership::RootRead> read(std::string index, WaitBound bound);
	// From any thread once started: the paths whose tombstone names this node among its holders (the cluster delete,
	// src/cluster/tombstone.h); nullopt when the root did not answer or no node runs.
	task::task<std::optional<std::vector<std::string>>> tombstones(WaitBound bound);
	// This node is its own root, a cluster of one with its port closed (node 1 with no `open` marker): the server's
	// identity, the same before, during and after its stop; false from its first token on. Whether that root can be
	// read is the reads' answer, never this.
	bool closed() const noexcept;
	std::uint16_t port() const noexcept;  // 0 while a cluster of one keeps its port closed, and while no node runs
	// From any thread: the placement RPCs this node's shard map asked the root's leader (/:metrics'
	// `xapiand_cluster_root_asks_total`), 0 while no node runs.
	std::uint64_t root_asks() const noexcept;
	// From any thread: the shard map reads shards() made (/:metrics' `xapiand_cluster_shard_reads_total`): a routed
	// request makes one.
	std::uint64_t shard_reads() const noexcept;
	// From any thread: the shard map's whole drops by reason (rpc::RootChange::Whole), all 0 while no node runs.
	std::array<std::uint64_t, rpc::RootChange::reasons> cache_drops() const noexcept;

  private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

// One `xapiand token ...` or `xapiand node ...` call (`POST /:cluster/tokens?ttl=D&uses=N`, `GET
// /:cluster/tokens`, `DELETE /:cluster/tokens/ID`, `POST /:cluster/leave`, `DELETE
// /:cluster/nodes/N?force`) to the node whose state directory is `state`: prints the answer,
// stdout when it succeeded, and returns the exit code (0, or 1 when refused or unanswered).
int control_command(const std::string& state, const std::string& method, const std::string& target);

// M6: a retired node's data, everything under `data` but the marker in `state`, deleted once the
// server stopped.
void erase_retired(const std::string& data, const std::string& state);

} // namespace cluster
