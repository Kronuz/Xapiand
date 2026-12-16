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

// The search fan-out as the server's search reaches it (cluster-release D10; docs/mechanisms/distributed-search.md,
// "The RPC binding"): engine and std types alone, so no transport or OpenSSL header reaches the handler.

#pragma once

#include <string>       // for std::string
#include <string_view>  // for std::string_view
#include <vector>       // for std::vector

#include "cluster/deadline.h"  // for WaitBound
#include "cluster/search.h"    // for FanoutResult, StatisticsResult
#include "engine/search.h"   // for engine::SearchRequest
#include "task.hh"           // for task::task

namespace cluster {

class Server;

// A hit's document as the part that found it read it, from the snapshot it searched: its data and the values of the
// slots the coordinator named, in their order.
struct HitDocument {
	std::string data;
	std::vector<std::string> values;
	static HitDocument decode(std::string_view bytes);
};

// Whether `server` is of an open cluster, whose indexes the root records (its identity, running or stopped): a closed
// cluster of one searches its own.
bool open(Server& server) noexcept;

// Searches `indexes` (in the order one node numbers their shards) through the cluster: `request` as a node's own
// search would run it; each part opens its shards with `flags`, and reads each hit's document with `slots`' values
// when `slots` is not empty, by the request's `bound` (its own parts' pins too). Raises what cluster::search raises.
task::task<FanoutResult> fan_out(Server& server, std::vector<std::string> indexes, const engine::SearchRequest& request,
	int flags, std::vector<engine::valueno> slots, WaitBound bound);

// The statistics `query` weighs over each of `indexes`, summed over every shard through the cluster (the search's first
// round alone), each part opening its shards with `flags`, by the request's `bound`.
task::task<StatisticsResult> fan_out_statistics(Server& server, std::vector<std::string> indexes, const engine::PreparedQuery& query, int flags,
	WaitBound bound);

}  // namespace cluster
