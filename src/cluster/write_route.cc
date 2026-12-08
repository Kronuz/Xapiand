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

#include "cluster/write_route.h"

#include <algorithm>  // for std::find
#include <memory>     // for std::make_shared, std::shared_ptr
#include <utility>    // for std::move
#include <vector>     // for std::vector

namespace cluster {

NodeId
LeaderHints::leader(GroupId group, std::uint64_t incarnation) const
{
	std::lock_guard hold(mutex_);
	const auto it = hints_.find({group, incarnation});
	return it == hints_.end() ? 0 : it->second;
}


void
LeaderHints::learn(GroupId group, std::uint64_t incarnation, NodeId leader)
{
	if (!leader) {
		forget(group, incarnation);
		return;
	}
	std::lock_guard hold(mutex_);
	hints_[{group, incarnation}] = leader;
	while (hints_.size() > capacity_) {
		hints_.erase(hints_.begin());
	}
}


void
LeaderHints::forget(GroupId group, std::uint64_t incarnation)
{
	std::lock_guard hold(mutex_);
	hints_.erase({group, incarnation});
}


std::size_t
LeaderHints::size() const
{
	std::lock_guard hold(mutex_);
	return hints_.size();
}


void
LeaderHints::gone(NodeId node)
{
	std::lock_guard gone_insert(mutex_);
	gone_.insert(node);
}


void
LeaderHints::heard(NodeId node)
{
	std::lock_guard gone_erase(mutex_);
	gone_.erase(node);
}


bool
LeaderHints::reachable(NodeId node) const
{
	std::lock_guard gone_lookup(mutex_);
	return !gone_.contains(node);
}


namespace {

// The peer never started the call: sending it to another replica cannot apply it twice.
bool
never_ran(const rpc::Failure& f) noexcept
{
	using rpc::Fault;
	return f.fault == Fault::expired || f.fault == Fault::not_connected || f.fault == Fault::not_processed ||
		f.fault == Fault::overloaded;
}


bool
is(const rpc::Failure& f, rpc::Status status) noexcept
{
	return f.fault == rpc::Fault::status && f.status == status;
}


// A node a write may pick by itself: up in the map and not reported gone (a redirect is followed regardless).
bool
pickable(const ShardMapView& map, const LeaderHints& hints, NodeId node)
{
	return map.up(node) && hints.reachable(node);
}


// Where a write goes first: the hinted leader if reachable, else the record's preferred leader if up,
// else the first replica up, else the preferred leader.
NodeId
first_target(const ShardMapView& map, const LeaderHints& hints, const ShardReplicas& shard)
{
	if (const auto hinted = hints.leader(shard.group, shard.incarnation); hinted && pickable(map, hints, hinted)) {
		return hinted;
	}
	for (const auto node : shard.replicas) {
		if (pickable(map, hints, node)) {
			return node;
		}
	}
	return shard.replicas.empty() ? 0 : shard.replicas.front();
}


// The next replica up and reachable that the write has not tried, in the record's order.
NodeId
untried(const ShardMapView& map, const LeaderHints& hints, const ShardReplicas& shard, const std::vector<NodeId>& tried)
{
	for (const auto node : shard.replicas) {
		if (pickable(map, hints, node) && std::find(tried.begin(), tried.end(), node) == tried.end()) {
			return node;
		}
	}
	return 0;
}


Routed
unavailable(Routed routed)
{
	routed.status = 503;
	routed.retry_after = retry_after;
	return routed;
}

}  // namespace


task::task<Routed>
route_write(const ShardMapView& map, LeaderHints& hints, LocalWrites& local, WritePeers& peers,
	const ShardReplicas& shard, rpc::Relayed request, std::string body)
{
	Routed routed;
	request.group = shard.group;
	request.incarnation = shard.incarnation;
	std::vector<NodeId> tried;
	NodeId target = first_target(map, hints, shard);
	while (target) {
		Served served;
		if (target == map.self()) {
			served = co_await local.serve(request, body);
		} else {
			request.hops = std::uint8_t(++routed.forwards);
			served = co_await peers.forward(target, request, body);
		}
		tried.push_back(target);
		if (!served.failure || !never_ran(*served.failure)) {
			hints.heard(target);   // it answered
		}
		if (!served.failure) {
			hints.learn(shard.group, shard.incarnation, target);
			routed.status = served.answer.status;
			routed.served = std::move(served);
			co_return routed;
		}
		const rpc::Failure failure = *served.failure;
		routed.served = std::move(served);
		NodeId next = 0;
		if (is(failure, rpc::Status::not_leader)) {
			// A leader named is followed; none named (an election, or a replica that has not heard) tries another.
			next = failure.leader ? failure.leader : untried(map, hints, shard, tried);
			hints.learn(shard.group, shard.incarnation, failure.leader);
		} else if (never_ran(failure)) {
			hints.forget(shard.group, shard.incarnation);
			next = untried(map, hints, shard, tried);
		} else if (is(failure, rpc::Status::unknown_group) || is(failure, rpc::Status::unavailable)) {
			hints.forget(shard.group, shard.incarnation);
			co_return unavailable(std::move(routed));
		} else {
			// A definite answer, or one the server may have run: never sent again.
			routed.status = failure.http_status();
			routed.unknown_outcome = !failure.retry_safe();
			co_return routed;
		}
		if (tried.size() == max_attempts || std::find(tried.begin(), tried.end(), next) != tried.end()) {
			break;
		}
		target = next;
	}
	co_return unavailable(std::move(routed));
}


void
serve_forward_write(task::scheduler_ref scheduler, LocalWrites& local, std::shared_ptr<rpc::ServerCall> call,
	std::uint64_t body_bytes)
{
	auto request = rpc::request<rpc::Relayed>(*call);
	if (!request) {
		return;
	}
	if (request->hops > max_attempts) {
		call->fail(rpc::Status::bad_request, "relayed past D8's bound");
		return;
	}
	if (call->payload_total() != rpc::lane::unknown_total && call->payload_total() > body_bytes) {
		call->fail(rpc::Status::too_large, "write body past the buffered bound");
		return;
	}
	auto body = std::make_shared<std::string>();
	call->payload([scheduler, &local, call, body, body_bytes, request = std::move(*request)](std::string_view bytes, bool end) mutable {
		if (call->ended()) {
			return;
		}
		if (body->size() + bytes.size() > body_bytes) {
			call->fail(rpc::Status::too_large, "write body past the buffered bound");
			return;
		}
		body->append(bytes);
		if (!end) {
			return;
		}
		task::spawn(scheduler, local.serve(std::move(request), std::move(*body)),
			[call](std::exception_ptr error, std::optional<Served> served) {
				call->post([call, error, served = std::move(served)]() mutable {
					if (call->ended()) {
						return;
					}
					if (error || !served) {
						call->fail(rpc::Status::internal, "write failed");
					} else if (served->failure) {
						const auto& f = *served->failure;
						const auto status = f.fault == rpc::Fault::status ? f.status : rpc::Status::internal;
						call->fail(status, status == rpc::Status::not_leader ? (f.leader ? std::to_string(f.leader) : std::string{}) : f.text);
					} else {
						auto envelope = served->answer.encode();
						const auto size = served->body.size();
						call->reply(std::move(envelope), size, std::move(served->body));
					}
				});
			});
	});
}


task::task<Served>
RpcWritePeers::forward(NodeId node, rpc::Relayed request, std::string body)
{
	struct Pending {
		task::event done;
		Served served;
	};
	auto pending = std::make_shared<Pending>();
	client_.unary(node, rpc::Method::forward_write, request.encode(), std::move(body), rpc::Clock::now() + attempt_,
		[pending](std::optional<rpc::Failure> failure, rpc::Reply reply) {
			if (failure) {
				pending->served.failure = std::move(failure);
			} else {
				try {
					pending->served.answer = rpc::Answer::decode(reply.envelope);
					pending->served.body = std::move(reply.payload);
				} catch (const rpc::Malformed& e) {
					rpc::Failure f;
					f.fault = rpc::Fault::protocol;
					f.text = e.what();
					pending->served.failure = std::move(f);
				}
			}
			pending->done.set();
		});
	co_await pending->done;
	co_return std::move(pending->served);
}

}  // namespace cluster
