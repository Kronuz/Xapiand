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

#include <algorithm>  // for std::find, std::min
#include <memory>     // for std::make_shared, std::shared_ptr
#include <stdexcept>  // for std::runtime_error
#include <utility>    // for std::move, std::exchange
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


bool
StreamedBody::offer(std::string_view bytes, bool end)
{
	std::shared_ptr<task::event> ready;
	bool room = false;
	{
		std::lock_guard queued(mutex_);
		if (!bytes.empty()) {
			chunks_.emplace_back(bytes);
			queued_ += bytes.size();
		}
		ended_ = ended_ || end;
		room = queued_ < high_;
		paused_ = !room;
		ready = std::exchange(ready_, nullptr);
	}
	if (ready) {
		ready->set();
	}
	return room;
}


void
StreamedBody::fail()
{
	std::shared_ptr<task::event> ready;
	{
		std::lock_guard queued(mutex_);
		failed_ = !ended_;
		ready = std::exchange(ready_, nullptr);
	}
	if (ready) {
		ready->set();
	}
}


void
StreamedBody::resume(std::function<void()> wake)
{
	std::function<void()> old;
	{
		std::lock_guard queued(mutex_);
		old = std::exchange(resume_, std::move(wake));
	}
}   // the old one is destroyed outside the mutex


task::task<bool>
StreamedBody::read(std::string& chunk)
{
	for (;;) {
		std::shared_ptr<task::event> ready;
		std::function<void()> wake;
		{
			std::lock_guard queued(mutex_);
			if (!chunks_.empty()) {
				chunk = std::move(chunks_.front());
				chunks_.pop_front();
				queued_ -= chunk.size();
				if (paused_ && queued_ <= high_ / 2) {
					paused_ = false;
					wake = resume_;
				}
			} else if (ended_) {
				co_return false;
			} else if (failed_) {
				throw std::runtime_error("the streamed write's call ended before its body");
			} else {
				ready = ready_ = std::make_shared<task::event>();
			}
		}
		if (!ready) {
			if (wake) {
				wake();
			}
			co_return true;
		}
		co_await *ready;
	}
}


task::task<Served>
LocalWrites::serve_stream(rpc::Relayed, std::shared_ptr<StreamedBody>, rpc::Clock::time_point)
{
	Served served;
	served.failure.emplace();
	served.failure->fault = rpc::Fault::status;
	served.failure->status = rpc::Status::unavailable;
	served.failure->text = "streamed writes are not served here";
	co_return served;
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


std::vector<NodeId>
LeaderHints::marked() const
{
	std::lock_guard gone_list(mutex_);
	return {gone_.begin(), gone_.end()};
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


// The forwards a write can still make, `target`'s included: the replicas untried() can name after it, at most the
// attempts left. A last one gets everything left of the deadline.
std::size_t
possible(const ShardMapView& map, const LeaderHints& hints, const ShardReplicas& shard, const std::vector<NodeId>& tried, NodeId target)
{
	std::size_t n = 1;
	for (const auto node : shard.replicas) {
		if (node != target && pickable(map, hints, node) && std::find(tried.begin(), tried.end(), node) == tried.end()) {
			++n;
		}
	}
	return std::min<std::size_t>(n, max_attempts - tried.size());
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
	const ShardReplicas& shard, rpc::Relayed request, std::string body, rpc::Clock::time_point deadline)
{
	Routed routed;
	request.group = shard.group;
	request.incarnation = shard.incarnation;
	std::vector<NodeId> tried;
	NodeId target = first_target(map, hints, shard);
	while (target) {
		const auto now = rpc::Clock::now();
		if (now >= deadline) {
			if (!routed.served.failure) {
				rpc::Failure f;
				f.fault = rpc::Fault::expired;
				f.text = "the request's deadline passed before its forward";
				routed.served.failure = std::move(f);
			}
			break;
		}
		Served served;
		if (target == map.self()) {
			served = co_await local.serve(request, body, deadline);
		} else {
			request.hops = std::uint8_t(++routed.forwards);
			served = co_await peers.forward(target, request, body, share(deadline, possible(map, hints, shard, tried, target)));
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


namespace {

// The write's answer on its call, from any thread.
void
answer(const std::shared_ptr<rpc::ServerCall>& call, std::exception_ptr error, std::optional<Served> served)
{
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
}

// When a forward's write must end at its serving node: its call's deadline less the reply's allowance; none (refused
// busy, unrun) once less than that is left.
std::optional<rpc::Clock::time_point>
served_by(const rpc::ServerCall& call)
{
	const auto by = call.deadline() - reply_allowance;
	if (rpc::Clock::now() >= by) {
		return std::nullopt;
	}
	return by;
}


void
refuse_late(rpc::ServerCall& call)
{
	call.fail(rpc::Status::unavailable, "busy: the forward's deadline leaves no time to serve it");
}

}  // namespace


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
	const auto by = served_by(*call);
	if (!by) {
		refuse_late(*call);
		return;
	}
	if (request->streamed != 0) {
		// Streamed, as its sender declared: the sink pauses (the call holds the sender's credit) while the view is
		// behind, and the view bounds the body by its length.
		if (call->payload_total() != request->streamed) {
			call->fail(rpc::Status::bad_request, "streamed length differs from the call's");
			return;
		}
		auto body = std::make_shared<StreamedBody>(request->streamed);
		auto sink = std::make_shared<std::function<void(std::string_view, bool)>>();
		*sink = [call, weak = std::weak_ptr<StreamedBody>(body)](std::string_view bytes, bool end) {
			const auto body = weak.lock();
			if (body && !body->offer(bytes, end)) {
				call->payload({});
			}
		};
		body->resume([call, sink] {
			call->post([call, sink] { call->payload(*sink); });
		});
		call->done = [weak = std::weak_ptr<StreamedBody>(body)](const std::optional<rpc::Failure>&) {
			if (const auto body = weak.lock()) {
				body->fail();
			}
		};
		call->payload(*sink);
		task::spawn(scheduler, local.serve_stream(std::move(*request), body, *by),
			[call, body](std::exception_ptr error, std::optional<Served> served) {
				body->resume({});   // its sink holds the body's call: the cycle ends with the write
				answer(call, error, std::move(served));
			});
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
		const auto by = served_by(*call);   // the body's arrival took its time
		if (!by) {
			refuse_late(*call);
			return;
		}
		task::spawn(scheduler, local.serve(std::move(request), std::move(*body), *by),
			[call](std::exception_ptr error, std::optional<Served> served) {
				answer(call, error, std::move(served));
			});
	});
}


task::task<std::optional<Routed>>
route_stream(const ShardMapView& map, LeaderHints& hints, WritePeers& peers, const ShardReplicas& shard,
	rpc::Relayed request, BodyReader& body, rpc::Clock::time_point deadline)
{
	const NodeId target = first_target(map, hints, shard);
	if (target == 0 || target == map.self()) {
		co_return std::nullopt;
	}
	Routed routed;
	request.group = shard.group;
	request.incarnation = shard.incarnation;
	request.hops = std::uint8_t(++routed.forwards);
	auto served = co_await peers.forward_stream(target, request, body, deadline);
	if (!served.failure || !never_ran(*served.failure)) {
		hints.heard(target);
	}
	if (!served.failure) {
		hints.learn(shard.group, shard.incarnation, target);
		routed.status = served.answer.status;
		routed.served = std::move(served);
		co_return routed;
	}
	const rpc::Failure failure = *served.failure;
	routed.served = std::move(served);
	if (is(failure, rpc::Status::not_leader)) {
		hints.learn(shard.group, shard.incarnation, failure.leader);
		co_return unavailable(std::move(routed));
	}
	if (never_ran(failure) || is(failure, rpc::Status::unknown_group) || is(failure, rpc::Status::unavailable)) {
		hints.forget(shard.group, shard.incarnation);
		co_return unavailable(std::move(routed));
	}
	routed.status = failure.http_status();
	routed.unknown_outcome = !failure.retry_safe();
	co_return routed;
}


task::task<Served>
RpcWritePeers::forward(NodeId node, rpc::Relayed request, std::string body, rpc::Clock::time_point deadline)
{
	struct Pending {
		task::event done;
		Served served;
	};
	auto pending = std::make_shared<Pending>();
	client_.unary(node, rpc::Method::forward_write, request.encode(), std::move(body), deadline,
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


task::task<Served>
RpcWritePeers::forward_stream(NodeId node, rpc::Relayed request, BodyReader& body, rpc::Clock::time_point deadline)
{
	// Handlers and pushes run on the loop of calls to `node`; the body is read here, between the pushes.
	struct State {
		task::event done;
		Served served;
		std::shared_ptr<rpc::Call> call;
		std::shared_ptr<task::event> room;   // the loop's: set on credit, or when the call ends
	};
	constexpr std::uint64_t queued_bound = std::uint64_t{1} << 20;
	auto state = std::make_shared<State>();
	const auto wake = [state] {
		if (auto room = std::exchange(state->room, nullptr)) {
			room->set();
		}
	};
	rpc::Call::Handlers handlers;
	handlers.reply = [state](std::string& envelope) {
		try {
			state->served.answer = rpc::Answer::decode(envelope);
		} catch (const rpc::Malformed& e) {
			rpc::Failure f;
			f.fault = rpc::Fault::protocol;
			f.text = e.what();
			state->served.failure = std::move(f);
		}
	};
	handlers.payload = [state](std::string_view bytes, bool) { state->served.body.append(bytes); };
	handlers.writable = wake;
	handlers.done = [state, wake](const std::optional<rpc::Failure>& failure) {
		if (failure) {
			state->served.failure = failure;
		}
		wake();
		state->done.set();
	};
	const auto length = body.length();
	request.streamed = length;
	deadline += std::chrono::seconds(length >> 20);
	auto started = std::make_shared<task::event>();
	client_.post(node, [this, state, node, started, length, deadline, handlers = std::move(handlers), envelope = request.encode()]() mutable {
		state->call = client_.call(node, rpc::Method::forward_write, std::move(envelope), length, deadline, std::move(handlers));
		started->set();
	});
	co_await *started;
	// Every byte of the body is read, sent or not: the client's request ends whole, never cut mid-body.
	bool sending = true;
	bool mismatched = false;
	std::uint64_t read = 0;
	std::exception_ptr failed;
	for (bool more = true; more;) {
		std::string chunk;
		try {
			more = co_await body.read(chunk);
		} catch (...) {
			failed = std::current_exception();
			break;
		}
		read += chunk.size();
		if (sending && (read > length || (!more && read != length))) {
			// A body that yields other than its length cancels the call: never pushed past it nor ended short (S11).
			mismatched = true;
			sending = false;
			client_.post(node, [state] { state->call->cancel(); });
		}
		if (!sending) {
			continue;
		}
		auto step = std::make_shared<task::event>();
		client_.post(node, [state, step, chunk = std::move(chunk), end = !more]() mutable {
			if (state->call->ended()) {
				step->set();
				return;
			}
			state->call->push(std::move(chunk), end);
			if (state->call->queued() <= queued_bound) {
				step->set();
			} else {
				state->room = step;
			}
		});
		co_await *step;
		sending = !state->done.is_set();
	}
	if (failed) {
		client_.post(node, [state] { state->call->cancel(); });
		co_await state->done;
		std::rethrow_exception(failed);
	}
	co_await state->done;
	if (mismatched) {
		rpc::Failure f;
		f.fault = rpc::Fault::cancelled;
		f.text = "the streamed body's bytes differ from its length";
		state->served.failure = std::move(f);
	}
	co_return std::move(state->served);
}

}  // namespace cluster
