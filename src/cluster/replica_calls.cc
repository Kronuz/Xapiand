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

#include "cluster/replica_calls.h"

#include <memory>  // for std::shared_ptr
#include <utility>  // for std::move

namespace cluster {

namespace {

// One served method: its envelope decoded as R, handed to `act` on the calls, the outcome answered.
template <class R, class Act>
void serve_one(rpc::Service& service, rpc::Method method, std::function<ReplicaCalls*()> calls, Act act) {
	service.serve(method, [calls = std::move(calls), act](std::shared_ptr<rpc::ServerCall> call) {
		auto request = rpc::request<R>(*call);
		if (!request) {
			return;
		}
		auto* target = calls ? calls() : nullptr;
		if (target == nullptr) {
			call->fail(rpc::Status::unavailable, "no replicas served yet");
			return;
		}
		act(*target, std::move(*request), *call, [call](ReplicaResult result) {
			call->post([call, result] {
				if (!result.outcome) {
					call->fail(result.failure, result.failure == rpc::Status::unavailable ? "the replica's step was cancelled" : "the replica's step failed");
					return;
				}
				call->reply(rpc::ReplicaAnswer{*result.outcome}.encode());
			});
		});
	});
}

}  // namespace

void serve_replicas(rpc::Service& service, std::function<ReplicaCalls*()> calls) {
	serve_one<rpc::FoundRequest>(service, rpc::Method::found, calls,
								 [](ReplicaCalls& c, rpc::FoundRequest r, const rpc::ServerCall& call, ReplicaCalls::Done done) { c.found(std::move(r), WaitBound::rpc_entry(call), std::move(done)); });
	serve_one<rpc::ReplicaJoinRequest>(service, rpc::Method::replica_join, calls,
									   [](ReplicaCalls& c, rpc::ReplicaJoinRequest r, const rpc::ServerCall&, ReplicaCalls::Done done) { c.join(std::move(r), std::move(done)); });
	serve_one<rpc::LeaveRequest>(service, rpc::Method::leave, std::move(calls),
								 [](ReplicaCalls& c, rpc::LeaveRequest r, const rpc::ServerCall&, ReplicaCalls::Done done) { c.leave(std::move(r), std::move(done)); });
}

}  // namespace cluster
