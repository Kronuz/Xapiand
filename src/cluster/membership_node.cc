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

#include "cluster/membership_node.h"

#include <algorithm>  // for std::all_of
#include <charconv>   // for std::from_chars
#include <tuple>      // for std::tie
#include <utility>    // for std::move

#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>
#include <consensus/transport/connection.h>  // for Connection, late_deadline

namespace cluster::membership {

namespace transport = kronuz::consensus::transport;

std::optional<PeerAddress> parse_peer(const std::string& peer) {
	const auto colon = peer.rfind(':');
	if (colon == std::string::npos || colon == 0 || colon + 1 == peer.size()) {
		return std::nullopt;
	}
	std::string host = peer.substr(0, colon);
	if (host.front() == '[') {
		if (host.size() < 3 || host.back() != ']') {
			return std::nullopt;
		}
		host = host.substr(1, host.size() - 2);
	}
	unsigned port = 0;
	const char* end = peer.data() + peer.size();
	const auto [at, error] = std::from_chars(peer.data() + colon + 1, end, port);
	if (error != std::errc{} || at != end || port == 0 || port > 65535) {
		return std::nullopt;
	}
	return PeerAddress{std::move(host), std::uint16_t(port)};
}

task::task<NodeId> dial_seed(task::scheduler_ref loop, asio::any_io_executor executor,
							 std::shared_ptr<asio::ssl::context> tls, NodePins pins, PeerAddress seed,
							 std::chrono::milliseconds limit) {
	const auto where = seed.host + ":" + std::to_string(seed.port);
	transport::late_deadline deadline(loop, limit);
	asio::ip::tcp::resolver resolver(executor);
	auto [resolve_error, found] = co_await task::await_asio<void(asio::error_code, asio::ip::tcp::resolver::results_type)>(
		[&](auto h) { resolver.async_resolve(seed.host, std::to_string(seed.port), std::move(h)); }, deadline.token());
	if (deadline.token().requested()) {
		throw Refused("timeout", "seed " + where + ": no answer within the dial deadline");
	}
	if (resolve_error || found.empty()) {
		throw Refused("unresolved", "seed " + where + ": " + resolve_error.message());
	}
	asio::ip::tcp::socket socket(executor);
	const auto connect_error = co_await task::await_asio<void(asio::error_code)>(
		[&](auto h) { socket.async_connect(*found.begin(), std::move(h)); }, deadline.token());
	if (deadline.token().requested()) {
		throw Refused("timeout", "seed " + where + ": no answer within the dial deadline");
	}
	if (connect_error) {
		throw Refused("unreachable", "seed " + where + ": " + connect_error.message());
	}
	auto connection = std::make_shared<transport::Connection>(loop, std::move(socket), tls, true);
	try {
		co_return co_await connection->handshake(pins, 0, deadline.token());
	} catch (const transport::PinRefused& e) {
		throw Refused(transport::pin_fault_name(e.fault), "seed " + where + ": " + e.what());
	} catch (const std::exception& e) {
		throw Refused(deadline.token().requested() ? "timeout" : "tls", "seed " + where + ": " + e.what());
	}
}

Membership::Membership(transport::HostTransport& transport, rpc::Client& client, rpc::Service& service,
					   task::scheduler_ref home, rpc::Executors loops, NodePins pins,
					   std::shared_ptr<asio::ssl::context> tls, Root* root, Options options)
	: transport_(transport), client_(client), service_(service), home_(home), loops_(std::move(loops)),
	  pins_(std::move(pins)), tls_(std::move(tls)), root_(root), options_(std::move(options)), self_(pins_.local()),
	  ticker_(loops_.at(0)), sweeper_(loops_.at(0)), recheck_(loops_.at(0)) {
	if (!parse_peer(options_.peer)) {
		throw std::invalid_argument("membership: this node's cluster port is not host:port");
	}
}

void Membership::post(std::function<void()> f) {
	asio::post(loops_[0], [alive = alive_, f = std::move(f)] {
		if (*alive) {
			f();
		}
	});
}

bool Membership::leading() const {
	return root_ && root_->leader() == self_;
}

void Membership::serve() {
	service_.serve(rpc::Method::keepalive, [this](std::shared_ptr<rpc::ServerCall> call) {
		auto k = rpc::request<rpc::Keepalive>(*call);
		if (!k) {
			return;
		}
		if (!parse_peer(k->peer)) {
			call->fail(rpc::Status::bad_request, "keepalive: the cluster port is not host:port");
			return;
		}
		// The node is the one its certificate authenticated, never the body's.
		post([this, call, from = call->node(), k = std::move(*k)] {
			if (!running_) {
				call->post([call] { call->fail(rpc::Status::unavailable, "membership stopped"); });
				return;
			}
			// A leader on its own evidence only: this node leading, its root replica's (fresher), else the leader
			// that answered this node as the leader. One learned by redirect is asked, never echoed before it answers.
			const NodeId known = leading() ? self_ : root_ && root_->leader() ? root_->leader() : leader_heard_ ? leader_ : 0;
			rpc::KeepaliveAnswer answer{known, version_, leading() ? root_->epoch() : root_epoch_};
			if (leading()) {
				answer.change = root_->changes(k.root_known, answer.root_epoch);
			}
			auto reply = [call](rpc::KeepaliveAnswer a) { call->post([call, a] { call->reply(a.encode()); }); };
			if (!leading()) {
				reply(answer);
				return;
			}
			admit_here(from, k, answer, std::move(reply));
		});
	});
	// M7 while the root has no leader: a root voter's number against this replica's own copy.
	service_.serve(rpc::Method::cold, [this](std::shared_ptr<rpc::ServerCall> call) {
		auto c = rpc::request<rpc::ColdRequest>(*call);
		if (!c) {
			return;
		}
		post([this, call, from = call->node(), c = *c] {
			auto a = ColdAnswer::wait;
			if (!running_ || !root_) {
			} else if (leading()) {
				// The leader's records, unless the admitted boot is another one heard in the window.
				if (!liveness_) {
					lead();
				}
				const auto rec = root_->admission(from);
				if (!rec.boot || rec.boot == c.boot || !liveness_->duplicate(from, rec.boot, c.boot, Clock::now())) {
					a = cold_check(rec, c.number);
				}
			} else if (standing_ != Liveness::up) {
				a = root_->cold(from, c.number);  // no root leader answers here: this replica's copy
			}
			if (a == ColdAnswer::accepted && c.boot) {
				pass(from, gate_.cold(from, c.boot, admitted_boot(from)));
			}
			const rpc::ColdReply reply{a == ColdAnswer::accepted ? rpc::ColdReply::Answer::accepted
									   : a == ColdAnswer::stale  ? rpc::ColdReply::Answer::stale
																 : rpc::ColdReply::Answer::wait};
			call->post([call, bytes = reply.encode()]() mutable { call->reply(std::move(bytes)); });
		});
	});
	service_.serve(rpc::Method::directory, [this](std::shared_ptr<rpc::ServerCall> call) {
		if (!rpc::request<rpc::DirectoryRequest>(*call)) {
			return;
		}
		post([this, call] {
			rpc::DirectoryAnswer answer{version_, {}, root_members_, {retired_.begin(), retired_.end()}, ca_};
			for (const auto& [node, member] : directory_) {
				answer.members.push_back(member);
			}
			call->post([call, bytes = answer.encode()]() mutable { call->reply(std::move(bytes)); });
		});
	});
}

// At the leader, M7: a keepalive is heard only from the node's admitted boot (or any, for a node
// with none recorded); another boot's answer is `duplicate` while the admitted one was heard
// within the window, else its presented number takes one admission step, committed at the root.
void Membership::admit_here(NodeId node, const rpc::Keepalive& k, rpc::KeepaliveAnswer answer, std::function<void(rpc::KeepaliveAnswer)> reply) {
	if (!liveness_) {
		lead();
	}
	const auto rec = root_->admission(node);
	const bool mine = rec.boot != 0 && rec.boot == k.boot;
	if (rec.boot == 0 || mine) {
		heard(node, k);
	}
	if (!k.admitting) {
		if (rec.boot != 0 && !mine) {
			answer.admission = AdmissionOutcome::duplicate;  // replaced while cut off (C1)
		}
		reply(answer);
		return;
	}
	if (!mine && rec.boot != 0 && liveness_->duplicate(node, rec.boot, k.boot, Clock::now())) {
		answer.admission = AdmissionOutcome::duplicate;
		answer.number = election();  // the window it answers from: another election's starts the boot's clock again
		reply(answer);
		return;
	}
	if (!admitting_.insert(node).second) {
		reply(answer);  // a step in flight: the next keepalive asks again
		return;
	}
	root_->admit(node, k.boot, k.number, [this, alive = alive_, node, k, answer, reply = std::move(reply)](std::optional<AdmitAnswer> a) mutable {
		if (!*alive) {
			return;
		}
		admitting_.erase(node);
		if (a) {
			answer.admission = a->outcome == Admission::offer ? AdmissionOutcome::offer
							 : a->outcome == Admission::admitted ? AdmissionOutcome::admitted
																: AdmissionOutcome::stale;
			answer.number = a->number;
			if (a->outcome == Admission::admitted && node != self_) {
				heard(node, k);
			}
		}
		reply(answer);
	});
}

bool Membership::presenting() const {
	return options_.admit && !refused_ && (!admitted_ || refreshing_);
}

// This boot's side of M7, on the home loop: an offer is saved, then presented by the next
// keepalive; `duplicate` once admitted means another boot replaced this one (C1).
void Membership::admission_step(AdmissionOutcome a, std::uint64_t number, NodeId from) {
	if (!options_.admit || refused_) {
		return;
	}
	const auto now = Clock::now();
	const auto end = [&](AdmissionOutcome why) {
		refused_ = true;
		if (on_admission) {
			on_admission(why, number_);
		}
	};
	switch (a) {
		case AdmissionOutcome::none:
			return;
		case AdmissionOutcome::offer:
			duplicate_.reset();
			if (saving_) {
				return;
			}
			if (!on_offer) {
				number_ = number;
				return;
			}
			saving_ = true;
			on_offer(number, [this, alive = alive_, number](bool saved) {
				asio::post(loops_[0], [this, alive, number, saved] {
					if (!*alive) {
						return;
					}
					saving_ = false;
					if (saved) {
						number_ = number;
					}
				});
			});
			return;
		case AdmissionOutcome::admitted:
			number_ = number;
			admitted_at_ = now;
			refreshing_ = false;
			if (!admitted_) {
				admitted_ = true;
				if (on_admission) {
					on_admission(a, number);
				}
			}
			return;
		case AdmissionOutcome::stale:
			end(a);
			return;
		case AdmissionOutcome::duplicate:
			if (admitted_) {
				end(a);
				return;
			}
			if (duplicate_.ends(from, number, now, options_.duplicate_retry)) {
				end(a);
				return;
			}
			if (duplicate_.since == now) {
				// A window's clock started: its retry ends on an answer, one asked exactly then, not at the next tick.
				recheck_.expires_after(options_.duplicate_retry);
				recheck_.async_wait([this, alive = alive_](asio::error_code e) {
					if (e || !*alive || !running_ || refused_ || !duplicate_.since || saving_) {
						return;
					}
					// A refused keepalive may have dropped the contact: the seeds again, whose answer asks.
					if (const NodeId to = leader_ ? leader_ : contact_) {
						keepalive(to);
					} else {
						dial_next();
					}
				});
			}
			return;
	}
}

kronuz::consensus::Identity boot_identity(std::uint64_t boot) noexcept {
	kronuz::consensus::Identity id{};
	for (int i = 0; i < 8; ++i) {
		id[std::size_t(i)] = char(boot >> (8 * i));
	}
	return id;
}

std::uint64_t boot_of(const kronuz::consensus::Identity& id) noexcept {
	std::uint64_t boot = 0;
	for (int i = 0; i < 8; ++i) {
		boot |= std::uint64_t(static_cast<unsigned char>(id[std::size_t(i)])) << (8 * i);
	}
	return boot;
}

std::uint32_t Membership::check_boot(NodeId peer, Hello hello) {
	if (options_.admit && root_) {
		pass(peer, gate_.hello(peer, hello.boot, admitted_boot(peer)));
	}
	if (leading()) {
		if (!liveness_) {
			lead();
		}
		const auto admitted = root_->admission(peer).boot;
		const bool heard = admitted && liveness_->duplicate(peer, admitted, hello.boot, Clock::now());
		return std::uint32_t(check_hello(hello, admitted, true, heard, version_));
	}
	if (hello.directory > version_) {
		const NodeId from = leader_ ? leader_ : contact_;
		if (from && !fetching_) {
			fetch(from, version_);
		}
	}
	const auto it = directory_.find(peer);
	return std::uint32_t(check_hello(hello, it == directory_.end() ? 0 : it->second.boot, false, false, version_));
}

void Membership::boot_refused(NodeId peer, std::uint32_t reason) {
	if (running_ && reason == std::uint32_t(BootCheck::duplicate)) {
		admission_step(AdmissionOutcome::duplicate, 0, peer);
	}
}

std::uint64_t Membership::admitted_boot(NodeId peer) const {
	const auto member = directory_.find(peer);
	return member == directory_.end() ? 0 : member->second.boot;
}

void Membership::pass(NodeId peer, RootGate::Moved moved) {
	if (moved) {
		root_->pass(peer, *moved);
	}
}

// Before admission, or while no root leader answers: this boot's saved number to each root peer
// that has not accepted it, one call per peer at a time; a `stale` answer ends the boot.
void Membership::cold() {
	if (!options_.admit || !root_ || refused_ || leading() || (admitted_ && standing_ == Liveness::up)) {
		return;
	}
	for (const NodeId peer : root_->peers()) {
		if (accepted_by_.count(peer) || !asking_.insert(peer).second) {
			continue;
		}
		client_.unary(peer, rpc::Method::cold, rpc::ColdRequest{options_.boot, number_}.encode(), {},
					  rpc::Clock::now() + options_.timing.interval, [this, peer](std::optional<rpc::Failure> failure, rpc::Reply reply) {
						  std::optional<rpc::ColdReply> answer;
						  if (!failure) {
							  try {
								  answer = rpc::ColdReply::decode(reply.envelope);
							  } catch (const rpc::Malformed&) {
							  }
						  }
						  post([this, peer, answer] {
							  asking_.erase(peer);
							  if (!answer || !running_) {
								  return;
							  }
							  if (answer->answer == rpc::ColdReply::Answer::accepted) {
								  accepted_by_.insert(peer);
							  } else if (answer->answer == rpc::ColdReply::Answer::stale) {
								  admission_step(AdmissionOutcome::stale, 0, peer);
							  }
						  });
					  });
	}
}

void Membership::start() {
	post([this] {
		running_ = true;
		answered_at_ = Clock::now();
		number_ = options_.admission;
		tick();
		sweep();
	});
}

void Membership::stop() {
	running_ = false;
	*alive_ = false;
	ticker_.cancel();
	sweeper_.cancel();
	recheck_.cancel();
}

void Membership::tick() {
	if (!running_ || refused_) {
		return;
	}
	if (admitted_ && !refreshing_ && Clock::now() - admitted_at_ >= options_.refresh) {
		refreshing_ = true;
	}
	if (leading()) {
		if (!liveness_) {
			lead();
		}
		set_leader(self_);
		if (presenting() && !admitting_self_ && !saving_) {
			// The leader admits itself by the same step, with no keepalive.
			admitting_self_ = true;
			root_->admit(self_, options_.boot, number_, [this, alive = alive_](std::optional<AdmitAnswer> a) {
				if (!*alive) {
					return;
				}
				admitting_self_ = false;
				if (a) {
					admission_step(a->outcome == Admission::offer ? AdmissionOutcome::offer
								   : a->outcome == Admission::admitted ? AdmissionOutcome::admitted
																	  : AdmissionOutcome::stale,
								   a->number, self_);
				}
			});
		}
		if (root_->version() > version_) {
			apply(root_->version(), root_->members(), root_->root_members(), root_->retired(), root_->ca());
		}
		if (const auto epoch = root_->epoch(); epoch != root_epoch_) {
			root_moved(epoch, root_->changes(root_epoch_, epoch));
		}
		// The leader records itself as it records every node it hears.
		const auto mine = directory_.find(self_);
		if (mine == directory_.end() || mine->second.peer != options_.peer) {
			if (const auto pin = pins_.pin(self_)) {
				record(self_, {options_.name, options_.http, options_.peer, *pin});
			}
		}
	} else {
		if (liveness_) {
			// The lead lost: the placement cache was kept by this replica's own ring, which now answers nothing.
			liveness_.reset();
			const auto known = root_epoch_;
			root_epoch_ = 0;
			if (on_root) {
				on_root(known, 0, rpc::RootChange{rpc::RootChange::Whole::lead, {}});
			}
		}
		if (leader_ == self_) {
			set_leader(0);
		}
		// A root replica's new leader is adopted once; when it does not answer, members and seeds are asked.
		if (const NodeId r = root_ ? root_->leader() : 0; r != root_seen_) {
			root_seen_ = r;
			if (r && r != self_) {
				set_leader(r);
			}
		}
		hurry_ = 2;
		if (!leader_ && !contact_) {
			nobody();
		}
		if (const NodeId to = leader_ ? leader_ : contact_; to && !inflight_ && !saving_) {
			keepalive(to);
		}
	}
	cold();
	judge();
	ticker_.expires_after(options_.timing.interval);
	ticker_.async_wait([this, alive = alive_](asio::error_code e) {
		if (!e && *alive) {
			tick();
		}
	});
}

void Membership::judge() {
	auto next = Liveness::up;
	if (!leading()) {
		const auto silent = Clock::now() - answered_at_;
		const auto interval = options_.timing.interval;
		if (silent >= interval * options_.timing.down_after) {
			next = Liveness::down;
		} else if (silent >= interval * options_.timing.suspect_after) {
			next = Liveness::suspect;
		}
	}
	// From up to down it passes suspect, as the leader's table does, whatever a late tick skipped.
	while (next != standing_) {
		const auto to = standing_ == Liveness::up && next == Liveness::down ? Liveness::suspect : next;
		const Transition t{self_, standing_, to};
		standing_ = to;
		if (on_standing) {
			on_standing(t);
		}
	}
}

// No leader and no contact ("Whom a node asks"): members and seeds by turns, members first, so a
// node whose replica stopped leading with no seed still asks, and two joiners still reach the seeds.
void Membership::nobody() {
	auto member = next_member(asked_);
	if (!member) {
		member = next_member(0);  // the one other member, asked again
	}
	if (member && (!seed_turn_ || options_.seeds.empty())) {
		asked_ = contact_ = *member;
		seed_turn_ = true;
	} else {
		seed_turn_ = false;
		dial_next();
	}
}

void Membership::dial_next() {
	if (seeding_ || options_.seeds.empty()) {
		return;
	}
	seeding_ = true;
	const auto seed = options_.seeds[next_seed_++ % options_.seeds.size()];
	dial(seed, [this](NodeId) { seeding_ = false; });
}

void Membership::dial(PeerAddress seed, std::function<void(NodeId)> done) {
	task::spawn(home_, dial_seed(home_, loops_[0], tls_, pins_, seed, options_.dial),
				[this, alive = alive_, seed, done = std::move(done)](std::exception_ptr e, std::optional<NodeId> node) {
					if (!*alive) {
						return;
					}
					NodeId found = 0;
					if (e) {
						try {
							std::rethrow_exception(e);
						} catch (const Refused& r) {
							if (on_refused) {
								on_refused(Refusal{seed, r.reason, r.what()});
							}
						} catch (const std::exception& x) {
							if (on_refused) {
								on_refused(Refusal{seed, "tls", x.what()});
							}
						} catch (...) {
							if (on_refused) {
								on_refused(Refusal{seed, "tls", "an unknown failure"});
							}
						}
					} else if (node) {
						found = *node;
						reached_.insert(found);
						// The handshake recorded its pin (D149); from now on its dials go to the seed.
						const bool first = !leader_ && !contact_;
						if (first) {
							contact_ = found;
						}
						asio::post(loops_[transport_.loop_of_node(found)], [this, found, seed, first] {
							transport_.admit_node(found, seed);
							if (first) {
								// Routed now: the first keepalive goes at once, not at the next tick.
								post([this, found] {
									if (contact_ == found && !leader_) {
										hurry();
									}
								});
							}
						});
					}
					if (done) {
						done(found);
					}
				});
}

void Membership::keepalive(NodeId to) {
	inflight_ = true;
	++keepalives_;
	rpc::Keepalive k{options_.name, options_.http, options_.peer, options_.boot, 0};
	k.admitting = presenting();
	k.number = number_;
	k.root_known = root_epoch_;
	if (ca_report)
		std::tie(k.trusts, k.signed_by) = ca_report();
	client_.unary(to, rpc::Method::keepalive, k.encode(), {}, rpc::Clock::now() + options_.timing.interval,
				  [this, to, known = k.root_known](std::optional<rpc::Failure> failure, rpc::Reply reply) {
					  std::optional<rpc::KeepaliveAnswer> answer;
					  if (!failure) {
						  try {
							  answer = rpc::KeepaliveAnswer::decode(reply.envelope);
						  } catch (const rpc::Malformed&) {
						  }
					  }
					  post([this, to, answer, known] {
						  inflight_ = false;
						  if (answer) {
							  answered(to, *answer, known);
						  } else {
							  missed(to);
						  }
					  });
				  });
}

void Membership::answered(NodeId from, const rpc::KeepaliveAnswer& answer, std::uint64_t known) {
	if (answer.leader == from) {
		answered_at_ = Clock::now();
		if (on_leader_asked) {
			on_leader_asked(from, true);
		}
		// Only the root leader's own epoch (another member's may be older); its paths answer the epoch asked at. A
		// node that leads the root now follows its own ring.
		if (!leading()) {
			root_moved(answer.root_epoch, known == root_epoch_ ? answer.change : rpc::RootChange{});
		}
		admission_step(answer.admission, answer.number, from);
		if (refused_) {
			return;
		}
	}
	if (answer.epoch > version_ && !fetching_) {
		fetch(from, version_);
	}
	if (answer.leader && answer.leader != self_) {
		set_leader(answer.leader);
		if (answer.leader == from) {
			leader_heard_ = true;
		} else {
			hurry();  // a redirect: the leader is asked at once
		}
	} else if (from == leader_) {
		// The leader no longer leads (stepped down, removed): the next member is asked at once.
		set_leader(0);
		contact_ = next_member(from).value_or(0);
		hurry();
	} else if (!leader_) {
		// A member that knows no leader is no way to one: the next member is asked, else the seeds
		// again, so two nodes that found each other first never keep asking each other alone.
		contact_ = next_member(from).value_or(0);
	}
}

void Membership::root_moved(std::uint64_t epoch, rpc::RootChange change) {
	if (epoch != root_epoch_) {
		const auto known = root_epoch_;
		root_epoch_ = epoch;
		if (on_root) {
			on_root(known, epoch, change);
		}
	}
}

std::optional<NodeId> Membership::next_member(NodeId after) const {
	auto next = [&](const auto& nodes, auto id) -> std::optional<NodeId> {
		auto it = nodes.upper_bound(after);
		for (std::size_t n = 0; n != nodes.size(); ++n, ++it) {
			if (it == nodes.end()) {
				it = nodes.begin();
			}
			if (id(*it) != self_ && id(*it) != after) {
				return id(*it);
			}
		}
		return std::nullopt;
	};
	// The directory's members; before a directory names another, the nodes the seeds reached.
	if (auto m = next(directory_, [](const auto& e) { return e.first; })) {
		return m;
	}
	return next(reached_, [](NodeId n) { return n; });
}

void Membership::set_leader(NodeId leader) {
	if (leader == leader_) {
		return;
	}
	leader_ = leader;
	leader_heard_ = false;
	if (on_leader) {
		on_leader(leader_);
	}
}

void Membership::missed(NodeId to) {
	// Another member names the leader it knows, asked at once; with none left, the seeds again. Every miss reports
	// its node, the leader or not: a miss after the leader was forgot keeps a stopped one marked.
	if (to == leader_) {
		set_leader(0);
	}
	if (on_leader_asked) {
		on_leader_asked(to, false);
	}
	contact_ = next_member(to).value_or(0);
	if (contact_) {
		hurry();
	} else {
		dial_next();
	}
}

// A keepalive at once, not at the next tick, at most twice a tick: after an election, a node
// finds the new leader within a keepalive deadline or two, inside the leader's 2 s window (M7).
void Membership::hurry() {
	if (!hurry_ || !running_ || refused_ || inflight_ || saving_ || leading()) {
		return;
	}
	--hurry_;
	post([this] {
		if (running_ && !refused_ && !inflight_ && !saving_ && !leading()) {
			if (const NodeId to = leader_ ? leader_ : contact_) {
				keepalive(to);
			}
		}
	});
}

void Membership::fetch(NodeId from, std::uint64_t known) {
	fetching_ = true;
	client_.unary(from, rpc::Method::directory, rpc::DirectoryRequest{known}.encode(), {},
				  rpc::Clock::now() + options_.dial, [this](std::optional<rpc::Failure> failure, rpc::Reply reply) {
					  std::optional<rpc::DirectoryAnswer> answer;
					  if (!failure) {
						  try {
							  answer = rpc::DirectoryAnswer::decode(reply.envelope);
						  } catch (const rpc::Malformed&) {
						  }
					  }
					  post([this, answer = std::move(answer)] {
						  fetching_ = false;
						  if (answer && answer->version > version_) {
							  apply(answer->version, answer->members, answer->root, answer->retired, answer->ca);
						  }
					  });
				  });
}

void Membership::route(const rpc::DirectoryAnswer::Member& m) {
	const auto address = parse_peer(m.peer);
	if (!address || m.pin.size() != std::tuple_size_v<Fingerprint>) {
		return;
	}
	Fingerprint pin{};
	std::copy(m.pin.begin(), m.pin.end(), pin.begin());
	asio::post(loops_[transport_.loop_of_node(m.node)], [this, node = m.node, address = *address, pin] {
		try {
			try {
				transport_.admit_node(node, address, pin);
			} catch (const transport::PinRefused&) {
				// Pinned here to another certificate: the directory's pin wins (M5).
				transport_.remove_node(node);
				transport_.admit_node(node, address, pin);
			}
		} catch (const std::exception&) {
			// The pin is another node's here; the next directory version routes it again.
		}
	});
}

void Membership::apply(std::uint64_t version, const std::vector<rpc::DirectoryAnswer::Member>& members, std::vector<rpc::RootMember> root,
					   const std::vector<NodeId>& retired, rpc::DirectoryCa ca) {
	std::map<NodeId, rpc::DirectoryAnswer::Member> next;
	for (const auto& m : members) {
		next.emplace(m.node, m);
	}
	for (const auto& [node, m] : next) {
		if (node == self_) {
			continue;
		}
		const auto it = directory_.find(node);
		if (it == directory_.end() || it->second != m) {
			route(m);
		}
	}
	for (const auto& [node, m] : directory_) {
		if (node != self_ && !next.count(node)) {
			asio::post(loops_[transport_.loop_of_node(node)], [this, node = node] { transport_.remove_node(node); });
			if (liveness_) {
				liveness_->forget(node);
			}
		}
	}
	// Every retired node, known here or not: the cluster CA admits any node no pin names, so one retired while this
	// process was down is refused from here on, not only the ones the last directory held (M5).
	for (const NodeId node : retired) {
		if (node != self_ && retired_.insert(node).second) {
			asio::post(loops_[transport_.loop_of_node(node)], [this, node] { transport_.remove_node(node); });
			if (liveness_) {
				liveness_->forget(node);
			}
		}
	}
	directory_ = std::move(next);
	root_members_ = std::move(root);
	ca_ = std::move(ca);
	for (const NodeId peer : gate_.peers()) {
		pass(peer, gate_.admitted(peer, admitted_boot(peer)));
	}
	const bool newer = version != version_;
	version_ = version;
	if (admitted_ && !refused_ && !hello_version_) {
		// Hellos claim the admission once a directory holds it, so a member at that version checks them.
		if (const auto mine = directory_.find(self_); mine != directory_.end() && mine->second.boot == options_.boot) {
			hello_version_ = version;
			transport_.boot(boot_identity(options_.boot), version);
		}
	}
	if (newer && on_directory) {
		on_directory(version_, directory_.size());
	}
}

std::uint64_t Membership::election() const noexcept {
	return std::uint64_t(liveness_->elected().time_since_epoch().count()) | 1;
}

void Membership::lead() {
	const auto now = Clock::now();
	liveness_.emplace(now, options_.timing);
	ca_heard_.clear();
	for (const auto& m : root_->members()) {
		if (m.node != self_) {
			liveness_->expect(m.node, 0, now);
		}
	}
}

void Membership::heard(NodeId node, const rpc::Keepalive& k) {
	if (!liveness_) {
		lead();
	}
	if (const auto t = liveness_->heard(node, k.boot, Clock::now()); t && on_transition) {
		on_transition(*t);
	}
	ca_heard_[node] = {k.trusts, k.signed_by};
	const auto it = directory_.find(node);
	if ((it != directory_.end() && it->second.peer == k.peer) || recording_.count(node)) {
		return;
	}
	const auto pin = pins_.pin(node);
	if (!pin) {
		return;  // removed since the call authenticated it
	}
	record(node, {k.name, k.http, k.peer, *pin});
}

void Membership::record(NodeId node, Root::Record r) {
	if (recording_.count(node)) {
		return;
	}
	recording_[node] = r.peer;
	root_->record(node, std::move(r), [this, alive = alive_, node](std::optional<std::uint64_t> version) {
		if (!*alive) {
			return;
		}
		recording_.erase(node);
		if (version && running_ && leading() && root_->version() > version_) {
			apply(root_->version(), root_->members(), root_->root_members(), root_->retired(), root_->ca());
		}
	});
}

void Membership::sweep() {
	if (!running_) {
		return;
	}
	if (liveness_ && leading()) {
		for (const auto& t : liveness_->sweep(Clock::now())) {
			if (on_transition) {
				on_transition(t);
			}
		}
	}
	judge();
	sweeper_.expires_after(options_.sweep);
	sweeper_.async_wait([this, alive = alive_](asio::error_code e) {
		if (!e && *alive) {
			sweep();
		}
	});
}

} // namespace cluster::membership
