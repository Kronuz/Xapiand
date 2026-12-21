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

#include "cluster/departure.h"

#include <utility>  // for std::move

#include <asio/post.hpp>

namespace cluster {

using State = rpc::DepartureAnswer::State;
using Op = rpc::DepartureRequest::Op;

namespace {

rpc::DepartureAnswer unavailable(std::string why) {
	return {State::refused, 0, "unavailable: " + std::move(why)};
}

} // namespace

Departures::Departures(membership::RootRecords* root, membership::Membership& membership, NodeId self, asio::any_io_executor home,
					   rpc::Client& client, std::chrono::milliseconds interval)
	: root_(root), membership_(membership), self_(self), home_(home), client_(client), interval_(interval), driver_(home),
	  sweeper_(home) {}

Departures::~Departures() {
	*alive_ = false;
}

bool Departures::leading() const {
	return root_ && root_->leader() == self_;
}

void Departures::start() {
	running_ = true;
	sweep();
}

void Departures::stop() {
	running_ = false;
	*alive_ = false;
	driver_.cancel();
	sweeper_.cancel();
}

void Departures::after(std::chrono::milliseconds delay, void (Departures::*step)()) {
	auto& timer = step == &Departures::sweep ? sweeper_ : driver_;
	timer.expires_after(delay);
	timer.async_wait([this, alive = alive_, step](asio::error_code e) {
		if (!e && *alive && running_) {
			(this->*step)();
		}
	});
}

std::set<NodeId> Departures::down() const {
	std::set<NodeId> out;
	if (const auto* table = membership_.liveness()) {
		for (const auto& m : root_->members()) {
			if (m.node != self_ && table->state(m.node) == membership::Liveness::down) {
				out.insert(m.node);
			}
		}
	}
	return out;
}

bool Departures::up(NodeId node) const {
	const auto* table = membership_.liveness();
	return !table || table->state(node) != membership::Liveness::down;
}

void Departures::decide(NodeId from, Request r, std::function<void(Answer)> done) {
	switch (r.op) {
		case Op::state:
			done(root_->departure(from));
			return;
		case Op::leave:
			root_->leave(from, down(), std::move(done));
			return;
		case Op::retire:
			root_->retire(from, std::move(done));
			return;
		case Op::remove:
			root_->remove(r.node, up(r.node), r.force, std::move(done));
			return;
	}
	done(unavailable("no such operation"));
}

void Departures::serve(rpc::Service& service) {
	service.serve(rpc::Method::departure, [this](std::shared_ptr<rpc::ServerCall> call) {
		auto r = rpc::request<Request>(*call);
		if (!r) {
			return;
		}
		asio::post(home_, [this, alive = alive_, call, r = std::move(*r)]() mutable {
			if (!*alive || !running_) {
				call->post([call] { call->fail(rpc::Status::unavailable, "departure: membership stopped"); });
				return;
			}
			if (!leading()) {
				const NodeId hint = membership_.leader();
				call->post([call, hint] { call->fail(rpc::Status::not_leader, hint ? std::to_string(hint) : std::string()); });
				return;
			}
			// The node is the one its certificate authenticated, never the body's.
			decide(call->node(), r, [call](Answer a) { call->post([call, bytes = a.encode()]() mutable { call->reply(std::move(bytes)); }); });
		});
	});
}

void Departures::ask(Request r, std::function<void(Answer)> done) {
	if (leading()) {
		decide(self_, std::move(r), std::move(done));
		return;
	}
	const NodeId to = membership_.leader();
	if (!to || to == self_) {
		done(unavailable("no root leader answers"));
		return;
	}
	relay(std::move(r), to, false, std::move(done));
}

void Departures::relay(Request r, NodeId to, bool redirected, std::function<void(Answer)> done) {
	client_.unary(to, rpc::Method::departure, r.encode(), {}, rpc::Clock::now() + interval_ * 4,
				  [this, alive = alive_, r, to, redirected, done = std::move(done)](std::optional<rpc::Failure> failure, rpc::Reply reply) mutable {
					  std::optional<Answer> a;
					  if (!failure) {
						  try {
							  a = Answer::decode(reply.envelope);
						  } catch (const rpc::Malformed&) {
						  }
					  }
					  asio::post(home_, [this, alive, r, to, redirected, failure = std::move(failure), a = std::move(a), done = std::move(done)]() mutable {
						  if (!*alive) {
							  return;
						  }
						  if (failure && failure->fault == rpc::Fault::status && failure->status == rpc::Status::not_leader && !redirected &&
							  failure->leader && failure->leader != to && failure->leader != self_) {
							  relay(std::move(r), failure->leader, true, std::move(done));
							  return;
						  }
						  done(a ? std::move(*a) : unavailable("the root leader did not answer"));
					  });
				  });
}

void Departures::leave(std::function<void(Answer)> done) {
	ask({Op::leave, 0, false}, [this, done = std::move(done)](Answer a) {
		if (a.state == State::leaving || a.state == State::drained) {
			resume();
		}
		done(std::move(a));
	});
}

void Departures::resume() {
	if (driving_ || !running_) {
		return;
	}
	driving_ = true;
	drive();
}

// This node's leave: its state each interval until the root says it holds no group.
void Departures::drive() {
	ask({Op::state, 0, false}, [this](Answer a) {
		if (!running_ || retiring_) {
			return;
		}
		if (a.state == State::drained || a.state == State::retired) {
			drained();
		} else if (a.state == State::active) {
			driving_ = false;  // not leaving: nothing to drive
		} else {
			after(interval_, &Departures::drive);
		}
	});
}

// The marker first: from then on a restart exits `retired`, and the root retires this node once
// it asks or once it is down.
void Departures::drained() {
	retiring_ = true;
	save_marker([this, alive = alive_](bool saved) {
		asio::post(home_, [this, alive, saved] {
			if (!*alive || !running_) {
				return;
			}
			if (!saved) {
				retiring_ = false;
				after(interval_, &Departures::drive);
				return;
			}
			ask({Op::retire, 0, false}, [this](Answer) {
				if (running_ && on_retired) {
					on_retired();
				}
			});
		});
	});
}

// At the leader: a leaving node that holds no group and is down is retired.
void Departures::sweep() {
	if (leading()) {
		for (const auto& m : root_->members()) {
			const auto d = root_->departure(m.node);
			if (d.state != State::drained || m.node == self_ || up(m.node) || !sweeping_.insert(m.node).second) {
				continue;
			}
			root_->retire(m.node, [this, alive = alive_, node = m.node](Answer) {
				if (*alive) {
					sweeping_.erase(node);
				}
			});
		}
	}
	after(interval_, &Departures::sweep);
}

} // namespace cluster
