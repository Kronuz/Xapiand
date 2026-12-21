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

// Leaving and removal (M6; docs/mechanisms/cluster-membership.md, "Leaving and removal"): the
// `departure` method at the root leader, this node's leave driven to its retirement, and the
// leader retiring leaving nodes that are drained and down.

#pragma once

#include <chrono>      // for std::chrono::milliseconds
#include <functional>  // for std::function
#include <memory>      // for std::shared_ptr
#include <set>         // for std::set

#include <asio/any_io_executor.hpp>
#include <asio/steady_timer.hpp>

#include "cluster/membership_node.h"  // for Membership
#include "cluster/membership_root.h"  // for RootRecords
#include "cluster/rpc_methods.h"      // for DepartureRequest, DepartureAnswer

namespace cluster {

using membership::NodeId;

class Departures {
  public:
	using Request = rpc::DepartureRequest;
	using Answer = rpc::DepartureAnswer;

	// `root` is null on a node holding no root replica; every call runs on `home`, the membership's loop.
	Departures(membership::RootRecords* root, membership::Membership& membership, NodeId self, asio::any_io_executor home,
			   rpc::Client& client, std::chrono::milliseconds interval);
	~Departures();

	// Before the transport serves.
	void serve(rpc::Service& service);
	// On the home loop: the leader's sweep starts; stop() ends every step.
	void start();
	void stop();

	// On the home loop: `r` answered by the root leader, here or by the method (one redirect).
	void ask(Request r, std::function<void(Answer)> done);
	// On the home loop: this node's leave; `done` gets the check's answer, and a node marked
	// leaving is driven to its retirement: on `drained` it saves its marker, asks `retire` once,
	// and then calls on_retired.
	void leave(std::function<void(Answer)> done);
	// On the home loop, once admitted: a leave the root records (a restart while leaving) goes on.
	void resume();

	// Set before start(): saves the retired marker off the loop, `saved` from any thread.
	std::function<void(std::function<void(bool)> saved)> save_marker;
	std::function<void()> on_retired;  // on the home loop, once the marker is saved

  private:
	bool leading() const;
	void decide(NodeId from, Request r, std::function<void(Answer)> done);  // at the leader
	void relay(Request r, NodeId to, bool redirected, std::function<void(Answer)> done);
	std::set<NodeId> down() const;
	bool up(NodeId node) const;
	void drive();
	void drained();
	void sweep();
	void after(std::chrono::milliseconds delay, void (Departures::*step)());

	membership::RootRecords* root_;
	membership::Membership& membership_;
	NodeId self_;
	asio::any_io_executor home_;
	rpc::Client& client_;
	std::chrono::milliseconds interval_;
	asio::steady_timer driver_, sweeper_;
	bool running_ = false, driving_ = false, retiring_ = false;
	std::set<NodeId> sweeping_;  // at the leader: retirements in flight
	std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace cluster
