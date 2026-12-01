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
	  ticker_(loops_.at(0)), sweeper_(loops_.at(0)) {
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
			if (leading()) {
				heard(from, k);
			}
			const rpc::KeepaliveAnswer answer{leading() ? self_ : leader_, version_, leading() ? root_->epoch() : root_epoch_};
			call->post([call, answer] { call->reply(answer.encode()); });
		});
	});
	service_.serve(rpc::Method::directory, [this](std::shared_ptr<rpc::ServerCall> call) {
		if (!rpc::request<rpc::DirectoryRequest>(*call)) {
			return;
		}
		post([this, call] {
			rpc::DirectoryAnswer answer{version_, {}};
			for (const auto& [node, member] : directory_) {
				answer.members.push_back(member);
			}
			call->post([call, bytes = answer.encode()]() mutable { call->reply(std::move(bytes)); });
		});
	});
}

void Membership::start() {
	post([this] {
		running_ = true;
		answered_at_ = Clock::now();
		tick();
		sweep();
	});
}

void Membership::stop() {
	running_ = false;
	*alive_ = false;
	ticker_.cancel();
	sweeper_.cancel();
}

void Membership::tick() {
	if (!running_) {
		return;
	}
	if (leading()) {
		if (!liveness_) {
			lead();
		}
		leader_ = self_;
		if (root_->version() > version_) {
			apply(root_->version(), root_->members());
		}
		root_moved(root_->epoch());
		// The leader records itself as it records every node it hears.
		const auto mine = directory_.find(self_);
		if (mine == directory_.end() || mine->second.peer != options_.peer) {
			if (const auto pin = pins_.pin(self_)) {
				record(self_, {options_.name, options_.http, options_.peer, *pin});
			}
		}
	} else {
		liveness_.reset();
		if (leader_ == self_) {
			leader_ = 0;
		}
		if (!leader_ && root_ && root_->leader()) {
			leader_ = root_->leader();
		}
		const NodeId to = leader_ ? leader_ : contact_;
		if (!to) {
			dial_next();
		} else if (!inflight_) {
			keepalive(to);
		}
	}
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
						}
					} else if (node) {
						found = *node;
						// The handshake recorded its pin (D149); from now on its dials go to the seed.
						asio::post(loops_[transport_.loop_of_node(found)],
								   [this, found, seed] { transport_.admit_node(found, seed); });
						if (!leader_ && !contact_) {
							contact_ = found;
						}
					}
					if (done) {
						done(found);
					}
				});
}

void Membership::keepalive(NodeId to) {
	inflight_ = true;
	const rpc::Keepalive k{options_.name, options_.http, options_.peer, options_.boot, 0};
	client_.unary(to, rpc::Method::keepalive, k.encode(), {}, rpc::Clock::now() + options_.timing.interval,
				  [this, to](std::optional<rpc::Failure> failure, rpc::Reply reply) {
					  std::optional<rpc::KeepaliveAnswer> answer;
					  if (!failure) {
						  try {
							  answer = rpc::KeepaliveAnswer::decode(reply.envelope);
						  } catch (const rpc::Malformed&) {
						  }
					  }
					  post([this, to, answer] {
						  inflight_ = false;
						  if (answer) {
							  answered(to, *answer);
						  } else {
							  missed(to);
						  }
					  });
				  });
}

void Membership::answered(NodeId from, const rpc::KeepaliveAnswer& answer) {
	misses_ = 0;
	if (answer.leader == from) {
		answered_at_ = Clock::now();
		root_moved(answer.root_epoch);  // only the root leader's own epoch: another member's may be older
	}
	if (answer.epoch > version_ && !fetching_) {
		fetch(from, version_);
	}
	if (answer.leader && answer.leader != self_) {
		leader_ = answer.leader;
	} else if (!leader_) {
		// A member that knows no leader is no way to one: the next member is asked, if there is one.
		contact_ = next_member(from).value_or(from);
	}
}

void Membership::root_moved(std::uint64_t epoch) {
	if (epoch != root_epoch_) {
		root_epoch_ = epoch;
		if (on_root) {
			on_root(epoch);
		}
	}
}

std::optional<NodeId> Membership::next_member(NodeId after) const {
	auto it = directory_.upper_bound(after);
	for (std::size_t n = 0; n != directory_.size(); ++n, ++it) {
		if (it == directory_.end()) {
			it = directory_.begin();
		}
		if (it->first != self_ && it->first != after) {
			return it->first;
		}
	}
	return std::nullopt;
}

void Membership::missed(NodeId to) {
	// Another member names the leader it knows; with none left, the seeds again.
	if (to == leader_ && ++misses_ < options_.timing.suspect_after) {
		return;
	}
	misses_ = 0;
	leader_ = 0;
	contact_ = next_member(to).value_or(0);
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
							  apply(answer->version, answer->members);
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

void Membership::apply(std::uint64_t version, const std::vector<rpc::DirectoryAnswer::Member>& members) {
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
	directory_ = std::move(next);
	const bool newer = version != version_;
	version_ = version;
	if (newer && on_directory) {
		on_directory(version_, directory_.size());
	}
}

void Membership::lead() {
	const auto now = Clock::now();
	liveness_.emplace(now, options_.timing);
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
			apply(root_->version(), root_->members());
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
