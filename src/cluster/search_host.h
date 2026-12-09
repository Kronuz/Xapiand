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

// The server's side of the search fan-out (cluster-release D10, B38 step 6; docs/mechanisms/distributed-search.md,
// "The RPC binding"): the coordinator's Nodes over the shard RPC, the parts a node serves from its pool, and the wire
// between them. The coordinator ships the query it prepared, never the DSL, so every node searches the one query.

#pragma once

#include <atomic>       // for std::atomic
#include <string>       // for std::string
#include <string_view>  // for std::string_view
#include <vector>       // for std::vector

#include "cluster/search.h"        // for FanoutResult
#include "cluster/search_parts.h"  // for SearchParts
#include "engine/search.h"         // for engine::SearchRequest
#include "task.hh"                 // for task::task, task::asio_scheduler

namespace cluster {

class Server;

// A hit's document as the part that found it read it, from the snapshot it searched: its data and the values of the
// slots the coordinator named, in their order.
struct HitDocument {
	std::string data;
	std::vector<std::string> values;
	static HitDocument decode(std::string_view bytes);
};

// Whether `server` runs an open cluster, whose indexes the root records: a closed cluster of one searches its own.
bool open(Server& server) noexcept;

// Searches `indexes` (in the order one node numbers their shards) through the cluster: `request` as a node's own
// search would run it; each part opens its shards with `flags`, and reads each hit's document with `slots`' values
// when `slots` is not empty. Raises what cluster::search raises.
task::task<FanoutResult> fan_out(Server& server, std::vector<std::string> indexes, const engine::SearchRequest& request,
	int flags, std::vector<engine::valueno> slots);

// The parts peers ask of this node, each run on one of the HTTP reactors (where the pool's reads run).
class PoolParts final : public SearchParts {
public:
	explicit PoolParts(std::vector<task::asio_scheduler*> reactors) : reactors_(std::move(reactors)) { }
	task::task<std::string> serve(rpc::Method method, std::string envelope) override;

private:
	std::vector<task::asio_scheduler*> reactors_;
	std::atomic<std::size_t> next_{0};
};

// The wire, exposed for its round-trip tests: a query, a part's request, statistics.
std::string encode_query(const engine::Query& query);
engine::Query decode_query(std::string_view bytes);

}  // namespace cluster
