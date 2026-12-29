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

// D5's calls on the node they reach (docs/design/shard-group-host/join-leave.md, "The calls"): found, replica_join
// and leave act on this node's replicas through the ReplicaCalls the process sets once its pool runs.

#pragma once

#include <functional>  // for std::function
#include <optional>    // for std::optional

#include "cluster/deadline.h"   // for WaitBound
#include "cluster/rpc_methods.h"  // for rpc::FoundRequest, rpc::ReplicaJoinRequest, rpc::LeaveRequest, rpc::ReplicaAnswer

namespace cluster {

// A call's answer: its outcome, or none and the status the call fails with: `internal` (the step failed) or
// `unavailable` (the step was cancelled: the node stops).
struct ReplicaResult {
	std::optional<rpc::ReplicaAnswer::Outcome> outcome;
	rpc::Status failure = rpc::Status::internal;
	ReplicaResult(rpc::ReplicaAnswer::Outcome o) : outcome(o) { }  // NOLINT(google-explicit-constructor)
	ReplicaResult(std::optional<rpc::ReplicaAnswer::Outcome> o) : outcome(o) { }  // NOLINT(google-explicit-constructor)
	ReplicaResult(std::nullopt_t, rpc::Status f) : failure(f) { }
};

// This node's replicas as the calls reach them. Each call runs off the caller's thread and answers `done` once, from
// any thread.
class ReplicaCalls {
public:
	using Done = std::function<void(ReplicaResult)>;
	virtual ~ReplicaCalls() = default;
	// Its waits end by `bound`: rpc_entry at an RPC, the placing caller's own bound in its process.
	virtual void found(rpc::FoundRequest request, const WaitBound& bound, Done done) = 0;
	virtual void join(rpc::ReplicaJoinRequest request, Done done) = 0;
	virtual void leave(rpc::LeaveRequest request, Done done) = 0;
};

// Serves found, replica_join and leave on `service` through `calls`, read at each call: none (no pool yet, or a
// stopped one) answers `unavailable`. Before the transport serves.
void serve_replicas(rpc::Service& service, std::function<ReplicaCalls*()> calls);

}  // namespace cluster
