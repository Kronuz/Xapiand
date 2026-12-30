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

#include "cluster/joins.h"

#include <utility>  // for std::move

#include <asio/post.hpp>
#include <openssl/pem.h>

#include "cluster/ca_replace.h"  // for pem_certificate
#include "cluster/deadline.h"    // for WaitBound, unrequested
#include "cluster/identity.h"  // for node_prefix, certificate_lifetime, issuer_retry
#include "task_asio.hh"        // for task::await_asio

namespace cluster {

namespace ct = kronuz::consensus::transport;
namespace jd = kronuz::consensus::transport::join_detail;
using Admission = membership::RootRecords::Admission;

namespace {

// A refusal the joiner answers by asking again (identity.h's join_unavailable).
ct::JoinAnswer unavailable(std::string_view why) {
	return ct::join_refusal(ct::JoinFault::refused, std::string(join_unavailable) + std::string(why));
}

} // namespace

Joins::Joins(membership::RootRecords* root, NodeId self, Identity cluster, asio::any_io_executor home, task::scheduler_ref home_tasks,
			 rpc::Client& client, std::function<NodeId()> leader, std::optional<ClusterRecord> founding)
	: root_(root), self_(self), cluster_(cluster), home_(std::move(home)), tasks_(home_tasks), client_(client),
	  leader_(std::move(leader)), founding_(std::move(founding)) {}

Joins::~Joins() {
	*alive_ = false;
}

bool Joins::leads() const {
	return root_ && root_->leader() == self_;
}

task::task<ct::JoinAnswer> Joins::request(JoinRequest request) {
	const auto until = unrequested.deadline();  // a joiner's ask at its transport carries no deadline
	co_return co_await task::await_asio<void(JoinAnswer)>([&](auto done) {
		asio::post(home_, [this, request = std::move(request), until, done = std::move(done)]() mutable {
			answer(std::move(request), until, std::move(done));
		});
	});
}

void Joins::answer(JoinRequest request, std::chrono::steady_clock::time_point until, std::function<void(JoinAnswer)> done) {
	if (leads()) {
		issue(std::move(request), until, std::move(done));
		return;
	}
	const NodeId to = leader_ ? leader_() : 0;
	if (!to || to == self_) {
		done(unavailable("no root leader to ask"));
		return;
	}
	relay(std::move(request), to, false, std::move(done));
}

void Joins::found() {
	if (!founding_ || !leads())
		return;
	root_->found(*founding_, [this, alive = alive_](bool ok) {
		if (!*alive || !ok || !founding_)
			return;
		founding_.reset();
		if (on_founded)
			on_founded();
	});
}

void Joins::issue(JoinRequest request, std::chrono::steady_clock::time_point until, std::function<void(JoinAnswer)> done) {
	root_->cluster_record(until, [this, alive = alive_, request = std::move(request), done = std::move(done)](std::optional<ClusterRecord> r) mutable {
		if (!*alive)
			return;
		if (!r) {
			done(unavailable("the root leader did not read its cluster record in time"));  // unread: no CA decided
			return;
		}
		const CaEntry* signer = r->signer();
		if (!signer) {
			found();
			done(unavailable("the root holds no CA yet"));
			return;
		}
		if (!issuer_ || signer->certificate != ca_) {
			try {
				const auto ca = pem_certificate(signer->certificate);
				auto key = jd::key_of(signer->key);
				const auto lifetime = certificate_lifetime();
				issuer_ = std::make_shared<ct::Issuer>(ca.get(), key.get(), node_prefix(cluster_), [this](const JoinRequest& j) -> task::task<ct::Issuer::Assignment> {
					membership::RootRecords::Join join{j.secret, j.detail, j.key};
					const auto a = co_await task::await_asio<void(Admission)>([&](auto decided) {
						asio::post(home_, [this, join = std::move(join), decided = std::move(decided)]() mutable {
							if (!leads()) {
								decided(Admission{0, "unavailable"});
								return;
							}
							root_->admit(std::move(join), std::move(decided));
						});
					});
					if (a.node)
						co_return ct::Issuer::Assignment{a.node};
					if (a.refusal == "unavailable")  // the root leader moved or failed to commit: ask again
						co_return ct::Issuer::Assignment{0, ct::JoinFault::refused, std::string(join_unavailable) + "the root did not commit the admission"};
					co_return ct::Issuer::Assignment{0, a.refusal == "token" ? ct::JoinFault::token : ct::JoinFault::refused, a.refusal};
				}, lifetime, issuer_retry(lifetime));  // joins and renewals (M8) alike
				ca_ = signer->certificate;
			} catch (const std::exception& e) {
				issuer_.reset();
				done(ct::join_refusal(ct::JoinFault::refused, std::string("the root's CA: ") + e.what()));
				return;
			}
		}
		task::spawn(tasks_, issuer_->issue(std::move(request)), [alive, held = issuer_, done = std::move(done)](std::exception_ptr e, std::optional<JoinAnswer> a) mutable {
			if (*alive)
				done(e || !a ? unavailable("the root leader failed to issue") : std::move(*a));
		});
	});
}

void Joins::relay(JoinRequest request, NodeId to, bool redirected, std::function<void(JoinAnswer)> done) {
	std::string bytes;
	try {
		bytes = ct::encode_join_request(request);
	} catch (const std::exception&) {
		done(ct::join_refusal(ct::JoinFault::malformed));
		return;
	}
	client_.unary(to, rpc::Method::join, std::move(bytes), {}, rpc::Clock::now() + std::chrono::seconds(10),
				  [this, alive = alive_, request = std::move(request), to, redirected, done = std::move(done)](std::optional<rpc::Failure> failure, rpc::Reply reply) mutable {
					  std::optional<JoinAnswer> a;
					  if (!failure) {
						  try {
							  a = ct::decode_join_answer(reply.envelope);
						  } catch (const std::exception&) {
						  }
					  }
					  asio::post(home_, [this, alive, request = std::move(request), to, redirected, failure = std::move(failure), a = std::move(a), done = std::move(done)]() mutable {
						  if (!*alive)
							  return;
						  if (failure && failure->fault == rpc::Fault::status && failure->status == rpc::Status::not_leader && !redirected &&
							  failure->leader && failure->leader != to && failure->leader != self_) {
							  relay(std::move(request), failure->leader, true, std::move(done));
							  return;
						  }
						  done(a ? std::move(*a) : unavailable("the root leader did not answer"));
					  });
				  });
}

void Joins::serve(rpc::Service& service) {
	service.serve(rpc::Method::join, [this](std::shared_ptr<rpc::ServerCall> call) {
		JoinRequest request;
		try {
			request = ct::decode_join_request(call->envelope());
		} catch (const std::exception&) {
			call->fail(rpc::Status::bad_request, "join: malformed request");
			return;
		}
		asio::post(home_, [this, alive = alive_, call, request = std::move(request), until = WaitBound::rpc_entry(*call).deadline()]() mutable {
			if (!*alive)
				return;
			if (!leads()) {
				const NodeId hint = leader_ ? leader_() : 0;
				call->post([call, hint] { call->fail(rpc::Status::not_leader, hint ? std::to_string(hint) : std::string()); });
				return;
			}
			issue(std::move(request), until, [call](JoinAnswer a) {
				call->post([call, bytes = ct::encode_join_answer(a)]() mutable { call->reply(std::move(bytes)); });
			});
		});
	});
}

void Joins::mint(std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses, std::chrono::steady_clock::time_point until,
				 std::function<void(std::optional<IssuedToken>)> done) {
	if (!leads()) {
		done(std::nullopt);
		return;
	}
	root_->cluster_record(until, [this, alive = alive_, ttl, uses, done = std::move(done)](std::optional<ClusterRecord> r) mutable {
		if (!*alive)
			return;
		if (!r || r->cas.empty()) {
			if (r)
				found();  // read, and no CA yet: unread decides nothing
			done(std::nullopt);
			return;
		}
		const auto ca = pem_certificate(r->cas.front().certificate);
		if (!ca) {
			done(std::nullopt);
			return;
		}
		const auto pin = ct::key_pin(ca.get());
		root_->mint(ttl, uses, [cluster = cluster_, pin, done = std::move(done)](std::optional<MintedToken> m) {
			if (!m) {
				done(std::nullopt);
				return;
			}
			done(IssuedToken{m->id, ct::encode_join_token(ct::JoinToken{cluster, pin, m->secret})});
		});
	});
}

void Joins::revoke(std::uint64_t id, std::function<void(bool)> done) {
	if (!leads()) {
		done(false);
		return;
	}
	root_->revoke(id, std::move(done));
}

void Joins::list(std::chrono::steady_clock::time_point until, std::function<void(std::optional<std::vector<JoinTokenRecord>>)> done) {
	if (!leads()) {
		done(std::nullopt);
		return;
	}
	root_->cluster_record(until, [alive = alive_, done = std::move(done)](std::optional<ClusterRecord> r) {
		if (*alive)
			done(r ? std::optional(std::move(r->tokens)) : std::nullopt);
	});
}

} // namespace cluster
