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

// Joins on any member (docs/mechanisms/cluster-membership.md, "Joining with a token"): consensus's
// JoinService asks request() for each one on the cluster port; the root leader answers it with an
// Issuer over the cluster record's CA, whose assign is the root's admission command, and any other
// member relays it there by the `join` method, following one not_leader redirect.

#pragma once

#include <functional>  // for std::function
#include <memory>      // for std::unique_ptr
#include <optional>    // for std::optional
#include <string>      // for std::string
#include <vector>      // for std::vector

#include <asio/any_io_executor.hpp>
#include <consensus/transport/admission_join.h>  // for JoinHook, Issuer

#include "cluster/identity.h"         // for NodeId, Identity
#include "cluster/membership_root.h"  // for RootRecords
#include "cluster/rpc.h"              // for rpc::Client, rpc::Service

namespace cluster {

// A minted token: its id (for revoke) and its text (for the joiner).
struct IssuedToken {
	std::uint64_t id = 0;
	std::string text;
};

class Joins {
  public:
	// `leader` runs on the home loop: the root leader membership knows, 0 for none. `founding`, on
	// a founder, is the record the root starts from until it holds a CA.
	Joins(membership::RootRecords* root, NodeId self, Identity cluster, asio::any_io_executor home, task::scheduler_ref home_tasks,
		  rpc::Client& client, std::function<NodeId()> leader, std::optional<ClusterRecord> founding);
	~Joins();

	// HostTransportOptions::join's answer to one request; runs on the transport's loops.
	task::task<kronuz::consensus::transport::JoinAnswer> request(kronuz::consensus::transport::JoinRequest request);
	void serve(rpc::Service& service);

	// On the home loop, at the root leader: a join token, or nullopt (not the leader, or not
	// founded yet). `ttl` none never expires; `uses` 0 is unlimited. Its root reads end by `until`.
	void mint(std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses, std::chrono::steady_clock::time_point until,
			  std::function<void(std::optional<IssuedToken>)> done);
	// On the home loop, at the root leader: true once token `id` is revoked; false elsewhere or
	// for no such token.
	void revoke(std::uint64_t id, std::function<void(bool)> done);
	// On the home loop, at the root leader: the cluster's tokens (digests, never secrets); nullopt
	// elsewhere or unread by `until`.
	void list(std::chrono::steady_clock::time_point until, std::function<void(std::optional<std::vector<JoinTokenRecord>>)> done);
	// On the home loop: the CA's record written once the root leads (a founder's first start);
	// `on_founded` runs once the record holds the founding's CA.
	void found();
	std::function<void()> on_founded;

	// On the home loop: a join issued here at the root leader, else relayed to it; the leader's record read ends by
	// `until`, and one unread by then is refused as unavailable, never as a root with no CA.
	void answer(kronuz::consensus::transport::JoinRequest request, std::chrono::steady_clock::time_point until,
				std::function<void(kronuz::consensus::transport::JoinAnswer)> done);

  private:
	using JoinRequest = kronuz::consensus::transport::JoinRequest;
	using JoinAnswer = kronuz::consensus::transport::JoinAnswer;
	bool leads() const;
	void issue(JoinRequest request, std::chrono::steady_clock::time_point until, std::function<void(JoinAnswer)> done);
	void relay(JoinRequest request, NodeId to, bool redirected, std::function<void(JoinAnswer)> done);

	membership::RootRecords* root_;
	NodeId self_;
	Identity cluster_;
	asio::any_io_executor home_;
	task::scheduler_ref tasks_;
	rpc::Client& client_;
	std::function<NodeId()> leader_;
	std::optional<ClusterRecord> founding_;
	std::string ca_;  // the PEM the issuer holds
	std::shared_ptr<kronuz::consensus::transport::Issuer> issuer_;  // each issue holds it to its end
	std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace cluster
