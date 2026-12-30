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

#include "cluster/node.h"

#include "cluster/server.h"  // for default_cluster_port

#include "cluster/identity.h"  // for load_admission, save_admission, save_retired, load_peers, save_peers, load_removed, save_removed

#include <algorithm>  // for std::none_of, std::sort
#include <future>     // for std::packaged_task, std::future_status
#include <limits>     // for std::numeric_limits
#include <memory>     // for std::make_shared
#include <optional>   // for std::optional
#include <stdexcept>  // for std::runtime_error
#include <utility>    // for std::move

#include "thread.hh"  // for set_thread_name

namespace cluster {

namespace transport = kronuz::consensus::transport;

Node::Node(Groups& groups, NodeOptions options)
	: groups_(groups), options_(std::move(options)), acceptor_(groups_.io(0)), closed_(options_.closed) {
	if (!options_.node || !options_.tls) {
		throw std::invalid_argument("cluster node: no node id or no TLS context");
	}
	if (!options_.state.empty()) {
		const auto removed = load_removed(options_.state);
		removed_.insert(removed.begin(), removed.end());
		saved_peers_ = load_peers(options_.state);
		admission_ = load_admission(options_.state);
	}
	if (!options_.closed) {
		bind(options_.port);
	}
}

void Node::bind(std::uint16_t port) {
	try {
		const asio::ip::tcp::endpoint at(asio::ip::make_address(options_.bind), port);
		acceptor_.open(at.protocol());
		acceptor_.set_option(asio::ip::tcp::acceptor::reuse_address(true));
		acceptor_.bind(at);
		acceptor_.listen();
		port_ = acceptor_.local_endpoint().port();
	} catch (const std::exception& e) {
		asio::error_code ignored;
		acceptor_.close(ignored);
		throw std::runtime_error("cluster: the cluster port " + options_.bind + ":" + std::to_string(port) + ": " + e.what());
	}
}

void renew_from_copy(membership::RootRecords& root, NodeId node, const Identity& cluster, const std::string& name,
					 RenewalRequest request, std::function<void(Renewal::Issued)> done) {
	membership::RootRecords::Join join{{}, name, transport::key_pin(transport::join_detail::key_of(request.key).get())};
	root.issue_from_copy(std::move(join), [node, cluster, key = std::move(request.key), done = std::move(done)](std::optional<membership::RootRecords::CopyIssue> c) {
		Renewal::Issued out;
		if (!c) {
			out.why = "this replica is no voter leading or hearing no leader, or it is behind";
		} else if (c->admission.refusal == "retired") {
			out.retired = true;
			out.why = "retired";
		} else if (c->admission.node != node) {
			out.why = c->admission.node ? "the copy names its key node " + std::to_string(c->admission.node) : c->admission.refusal;
		} else {
			try {
				out.joined = sign_renewal(c->record, cluster, node, key);
			} catch (const std::exception& e) {
				out.why = e.what();
			}
		}
		done(std::move(out));
	});
}

void Node::listen(const std::function<void()>& opened) {
	if (!running_ || !closed_.load()) {
		throw std::logic_error("cluster node: listen() once, on a closed node that runs");
	}
	// The port the closed node's record names (start(), m.peer): joiners dial it.
	bind(options_.port ? options_.port : default_cluster_port);
	try {
		opened();
	} catch (...) {
		asio::error_code ignored;
		acceptor_.close(ignored);
		port_ = 0;
		throw;
	}
	closed_ = false;
	at_home([this] {
		transport_->serve(acceptor_);
		if (options_.multicast) {
			multicast();
		}
		if (on_members) {
			on_members();   // its peer is shown from now on
		}
		renew();
	});
}

Node::~Node() {
	stop();
}

rpc::Executors Node::executors() const {
	rpc::Executors r;  // by the transport's loop index: the group loops, then the bulk loop
	for (std::uint32_t k = 0; k != groups_.loops() + groups_.bulk_loops(); ++k)
		r.push_back(groups_.io(k).get_executor());
	return r;
}

void Node::start() {
	if (started_) {
		throw std::logic_error("cluster node: started once");
	}
	started_ = true;
	const auto home = groups_.io(0).get_executor();
	if (!options_.root.empty()) {
		if (!groups_.hosting())
			throw std::invalid_argument("cluster node: a root directory and no journal to host it in");
		root_ = std::make_unique<membership::RootRecords>(groups_, options_.root, options_.node, options_.cluster, home,
														  writer_.io.get_executor());
	}
	// Only the node's own pin: the cluster CA admits the rest, and the directory pins them (M5).
	transport::NodePins pins(options_.node, {{options_.node, transport::key_pin(SSL_CTX_get0_certificate(options_.tls->native_handle()))}},
							 options_.tls->native_handle());
	// The retired nodes the last directory named are refused before the transport serves (M5).
	for (const NodeId node : removed_) {
		if (node != options_.node)
			pins.remove(node);
	}
	pins_.emplace(pins);
	transport::HostTransportOptions t;
	groups_.options(t);
	t.join = [this](transport::JoinRequest r) { return joins_->request(std::move(r)); };  // set before serve()
	t.joins = options_.joins;
	t.links.boot = membership::boot_identity(options_.boot);
	t.links.check_boot = [this](const transport::NodeHello& peer, task::scheduler_ref) { return check_boot(this, peer); };
	t.links.boot_refused = [this](NodeId peer, std::uint32_t reason) {
		asio::post(groups_.io(0), [this, peer, reason] {
			if (on_boot_refused)
				on_boot_refused(peer, options_.boot, reason, false);
			membership_->boot_refused(peer, reason);
		});
	};
	std::vector<transport::HostLoop> at, bulk;
	for (std::uint32_t k = 0; k != groups_.loops() + groups_.bulk_loops(); ++k)
		(k < groups_.loops() ? at : bulk).push_back({groups_.io(k).get_executor(), task::scheduler_ref::of(groups_.scheduler(k))});
	transport_ = std::make_unique<transport::HostTransport>(at, bulk, options_.tls, pins, options_.cluster,
															std::map<NodeId, PeerAddress>{}, t);
	groups_.on_gone([this](NodeId node) { hints_.gone(node); });
	groups_.bind(*transport_, options_.cluster);
	client_ = std::make_unique<rpc::Client>(*transport_, executors());
	service_ = std::make_unique<rpc::Service>(*transport_, executors());
	membership::Options m;
	m.name = options_.name;
	m.http = options_.http;
	// A closed node records the port listen() binds (the root's node record needs an address); nobody dials it before.
	m.peer = (options_.bind.find(':') == std::string::npos ? options_.bind : "[" + options_.bind + "]") + ":" +
			 std::to_string(options_.closed ? (options_.port ? options_.port : default_cluster_port) : port_.load());
	m.seeds = options_.seeds;
	if (!options_.state.empty()) {
		// The members the last applied directory named (A10): found again with any seed gone.
		for (const auto& line : saved_peers_) {
			const auto a = membership::parse_peer(line);
			if (a && line != m.peer &&
				std::none_of(m.seeds.begin(), m.seeds.end(), [&](const PeerAddress& s) { return s.host == a->host && s.port == a->port; }))
				m.seeds.push_back(*a);
		}
	}
	contacts_ = m.seeds;
	m.timing = options_.timing;
	m.dial = options_.dial;
	m.boot = options_.boot;
	m.admit = !options_.state.empty();
	m.admission = admission_;
	if (root_ && m.admit) {
		root_->gate();  // M7: a root peer's frames pass once its boot is accepted cold or admitted
	}
	m.refresh = options_.refresh;
	membership_ = std::make_unique<membership::Membership>(*transport_, *client_, *service_, task::scheduler_ref::of(groups_.scheduler(0)),
														   executors(), pins, options_.tls, root_.get(), m);
	// Reachability (routed-write.md): the root leader's liveness table, and on any other node the root leader's
	// keepalive answer or miss, reach the router as the transport's reports do (a node never linked to a stopped one
	// hears no Control link end).
	membership_->on_transition = [this](const membership::Transition& x) {
		if (x.to == membership::Liveness::up) {
			hints_.heard(x.node);
		} else if (x.node != options_.node) {
			hints_.gone(x.node);
		}
		if (on_transition)
			on_transition(x);
	};
	membership_->on_leader_asked = [this](NodeId leader, bool answered) {
		if (answered) {
			hints_.heard(leader);
		} else {
			hints_.gone(leader);
		}
	};
	membership_->on_standing = [this](const membership::Transition& x) {
		if (renewal_ && x.to != membership::Liveness::suspect)
			renewal_->unheard(x.to == membership::Liveness::down);  // ca-replace.md "The cut cell"
		if (on_standing)
			on_standing(x);
	};
	membership_->on_refused = [this](const membership::Refusal& x) {
		if (on_refused)
			on_refused(x);
	};
	membership_->on_offer = [this](std::uint64_t n, std::function<void(bool)> saved) {
		asio::post(writer_.io, [state = options_.state, n, saved = std::move(saved)] {
			bool ok = true;
			try {
				save_admission(state, n);
			} catch (...) {
				ok = false;  // the old number is presented again and gets a new offer
			}
			saved(ok);
		});
	};
	membership_->on_admission = [this](membership::AdmissionOutcome a, std::uint64_t n) {
		if (a == membership::AdmissionOutcome::admitted) {
			departures_->resume();
			open_host();
		}
		if (on_admission)
			on_admission(a, n);
	};
	membership_->on_directory = [this, admit = m.admit](std::uint64_t version, std::size_t members) {
		if (!admit && membership_->directory().count(options_.node))
			open_host();  // a member without M7's admission: listed is its admission
		if (root_)
			root_->named(membership_->root_members());
		save_peers();
		save_removed();
		if (renewal_)
			renewal_->trust(membership_->ca(), members);  // ca-replace.md D8: ca.pem follows the directory's bundle
		if (on_directory)
			on_directory(version, members);
		if (on_members)
			on_members();
	};
	membership_->on_leader = [this](NodeId) {
		if (on_members)
			on_members();
	};
	if (root_) {
		// The keepalive table at the root leader, as strata's repair reads it (ms, steady clock).
		root_->liveness = [this] {
			const auto ms = [](membership::Clock::time_point t) {
				return std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count());
			};
			strata::placement::liveness l;
			const auto* table = membership_->liveness();
			if (!table) {
				l.full_at = std::numeric_limits<std::uint64_t>::max();  // no table yet: no node known up
				return l;
			}
			for (const auto& [node, heard] : table->down())
				l.down_since[node] = ms(heard);
			l.full_at = ms(table->elected() + options_.timing.interval * options_.timing.down_after);
			return l;
		};
		root_->on_installs = [this](const std::vector<NodeId>& nodes) {
			if (on_installs)
				on_installs(nodes);
		};
	}
	// Liveness as the router hears it: a search skips an unreachable replica and fails a shard with none at once.
	shard_map_ = std::make_unique<ShardMap>(root_.get(), options_.node, [this](NodeId node) { return hints_.reachable(node); }, home,
											ShardMap::Remote{client_.get(), [this] { return membership_->leader(); }});
	joins_ = std::make_unique<Joins>(root_.get(), options_.node, options_.cluster, home, task::scheduler_ref::of(groups_.scheduler(0)),
									 *client_, [this] { return membership_->leader(); }, options_.founding);
	joins_->on_founded = [this] {
		asio::post(writer_.io, [state = options_.state] {
			try {
				if (!state.empty())
					erase_ca_key(state);
			} catch (...) {
				// kept: the next start founds from it again, a no-op once the record holds the CA
			}
		});
	};
	membership_->on_root = [this](std::uint64_t known, std::uint64_t epoch, const rpc::RootChange& change) {
		shard_map_->changed(known, epoch, change);
		joins_->found();
	};
	if (!options_.state.empty()) {
		Renewal::Options r{options_.state, options_.node, options_.cluster, options_.name};
		r.bundle = read_bundle(options_.state);
		r.token_pin = options_.token_pin;
		if (const auto w = ca_switches().window) {
			r.floor = *w;
			r.per_member = std::chrono::microseconds(0);
		}
		renewal_ = std::make_unique<Renewal>(home, task::scheduler_ref::of(groups_.scheduler(0)), writer_.io.get_executor(), std::move(r), options_.tls,
											 [this] { return renewal_targets(); },
											 [this](std::shared_ptr<asio::ssl::context> tls, bool rotate, std::chrono::milliseconds drain_by,
													std::function<void()> applied) {
												 // links (rotated after a renewal under another CA, D9), pins' CAs, the join port
												 transport_->reload(tls, transport::Reload{rotate, drain_by, std::move(applied)});
												 membership_->reload(tls);  // seed dials
												 options_.tls = std::move(tls);
											 });
		membership_->ca_report = [this] {
			const auto r = renewal_->report();
			return std::pair(r.trusts, r.signed_by);
		};
		renewal_->on_log = [this](bool warning, const std::string& line) {
			if (on_renewal)
				on_renewal(warning, line);
		};
		if (root_) {
			renewal_->leads = [this] { return root_->leader() == options_.node; };
			renewal_->cold_ready = [this] { return root_->leader() == 0; };
			renewal_->local = [this](RenewalRequest request, std::function<void(Renewal::Issued)> done) {
				renew_from_copy(*root_, options_.node, options_.cluster, options_.name, std::move(request), std::move(done));
			};
		}
	}
	if (root_) {
		CaDriver::Options o;
		o.interval = std::chrono::duration_cast<std::chrono::milliseconds>(options_.timing.interval);
		o.state = options_.state;
		if (const auto d = ca_switches().deadline)
			o.trusting = o.resigning = *d;
		if (const auto b = ca_switches().drained)
			o.drained = *b;
		CaDriver::Hooks h;
		h.leads = [this] { return root_->leader() == options_.node && membership_->liveness() != nullptr; };
		h.full_at = [this]() -> std::optional<CaDriver::Clock::time_point> {
			const auto* table = membership_->liveness();
			if (!table)
				return std::nullopt;
			return table->elected() + options_.timing.interval * options_.timing.down_after;
		};
		h.members = [this] { return ca_members(); };
		h.record = [this](std::function<void(std::optional<ClusterRecord>)> done) { root_->cluster_record(unrequested.deadline(), std::move(done)); };
		h.advance = [this](std::uint64_t g, CaStep from, std::function<void(std::optional<ClusterRecord>)> done) {
			root_->ca_advance(g, from, std::move(done));
		};
		h.log = [this](bool warning, const std::string& line) {
			if (on_renewal)
				on_renewal(warning, line);
		};
		ca_driver_ = std::make_unique<CaDriver>(home, std::move(o), std::move(h));
	}
	departures_ = std::make_unique<Departures>(root_.get(), *membership_, options_.node, home, *client_,
											   std::chrono::duration_cast<std::chrono::milliseconds>(options_.timing.interval));
	departures_->save_marker = [this](std::function<void(bool)> saved) {
		asio::post(writer_.io, [state = options_.state, node = options_.node, cluster = options_.cluster, saved = std::move(saved)] {
			bool ok = true;
			try {
				if (!state.empty())
					save_retired(state, node, cluster);
			} catch (...) {
				ok = false;  // asked again at the next interval
			}
			saved(ok);
		});
	};
	departures_->on_retired = [this] {
		if (on_retired)
			on_retired();
	};
	membership_->serve();
	departures_->serve(*service_);
	shard_map_->serve(*service_);
	joins_->serve(*service_);
	serve_replicas(*service_, options_.replicas);
	write_peers_ = std::make_unique<RpcWritePeers>(*client_);
	// Reachability's probe: any answer is the point.
	service_->serve(rpc::Method::ping, [](std::shared_ptr<rpc::ServerCall> call) { call->reply({}); });
	probe_alive_ = std::make_shared<bool>(true);
	probe_timer_ = std::make_unique<asio::steady_timer>(groups_.io(0));
	service_->serve(rpc::Method::forward_write, [this](std::shared_ptr<rpc::ServerCall> call) {
		auto* local = options_.writes ? options_.writes() : nullptr;
		if (local == nullptr) {
			call->fail(rpc::Status::unavailable, "no writes served yet");
			return;
		}
		serve_forward_write(task::scheduler_ref::of(groups_.scheduler(0)), *local, std::move(call));
	});
	// D10's parts: served by the server side (SearchParts), which runs them off the cluster's loops.
	for (const auto method : {rpc::Method::stats, rpc::Method::search_partial}) {
		service_->serve(method, [this, method](std::shared_ptr<rpc::ServerCall> call) {
			auto* parts = options_.searches ? options_.searches() : nullptr;
			if (parts == nullptr) {
				call->fail(rpc::Status::unavailable, "no searches served yet");
				return;
			}
			task::spawn(task::scheduler_ref::of(groups_.scheduler(0)), parts->serve(method, std::move(call->envelope()), WaitBound::rpc_entry(*call)),
				[call](std::exception_ptr error, std::optional<std::string> answer) {
					call->post([call, error, answer = std::move(answer)]() mutable {
						if (call->ended()) {
							return;
						}
						if (!error && answer) {
							call->reply(std::move(*answer));
							return;
						}
						if (!error) {
							call->fail(rpc::Status::internal, "part answered nothing");
							return;
						}
						try {
							std::rethrow_exception(error);
						} catch (const PartRefused& refused) {
							call->fail(refused.status, refused.what());
						} catch (const std::exception& e) {
							call->fail(rpc::Status::internal, e.what());
						} catch (...) {
							call->fail(rpc::Status::internal, "part failed");
						}
					});
				});
		});
	}
	writer_.thread = std::thread([this] {
		set_thread_name("CW");
		writer_.io.run();
	});
	running_ = true;
	if (root_) {
		root_->open(options_.found_root);  // before the port serves: the first keepalive answered finds its records
	}
	if (!closed_) {
		at_home([this] { transport_->serve(acceptor_); });
	}
	if (root_) {
		root_->start();
	}
	at_home([this] { departures_->start(); });  // before admission, which resumes a leave
	membership_->start();
	if (!closed_) {
		at_home([this] { renew(); });  // a closed node renews once listen() serves its port
	}
	if (options_.multicast && !closed_) {
		at_home([this] { multicast(); });
	}
	at_home([this] { probe(); });
}

void Node::probe() {
	for (const NodeId node : hints_.marked()) {
		if (!probing_.insert(node).second)
			continue;
		client_->unary(node, rpc::Method::ping, {}, {}, rpc::Clock::now() + options_.probe,
					   [this, &home = groups_.io(0), alive = probe_alive_, node](std::optional<rpc::Failure> failure, rpc::Reply) {
						   // A status is the peer's service refusing: it answered all the same.
						   const bool answered = !failure || failure->fault == rpc::Fault::status;
						   asio::post(home, [this, alive, node, answered] {
							   if (!*alive)
								   return;
							   probing_.erase(node);
							   if (answered)
								   hints_.heard(node);
						   });
					   });
	}
	probe_timer_->expires_after(options_.probe);
	probe_timer_->async_wait([this, alive = probe_alive_](asio::error_code e) {
		if (!e && *alive)
			probe();
	});
}

// On the home loop: starts M8's renewal, once (Renewal::start is idempotent).
void Node::renew() {
	if (renewal_)
		renewal_->start();
	if (ca_driver_)
		ca_driver_->start();
}

// On the home loop, the addresses a renewal round asks in turn: the root leader's, the other members', this
// node's own (a cluster of one renews through itself), then the seeds and saved peers start() dialed.
std::vector<PeerAddress> Node::renewal_targets() const {
	std::vector<PeerAddress> out;
	const auto add = [&](const PeerAddress& a) {
		if (std::none_of(out.begin(), out.end(), [&](const PeerAddress& o) { return o.host == a.host && o.port == a.port; }))
			out.push_back(a);
	};
	const auto& directory = membership_->directory();
	const auto leader = membership_->leader();
	if (const auto it = directory.find(leader); leader && it != directory.end())
		if (const auto a = membership::parse_peer(it->second.peer))
			add(*a);
	for (const auto& [node, m] : directory)
		if (node != options_.node)
			if (const auto a = membership::parse_peer(m.peer))
				add(*a);
	if (!closed_)
		add(address());
	for (const auto& a : contacts_)
		add(a);
	return out;
}

// On the home loop: the other members' cluster addresses, saved on the writer thread when changed.
void Node::save_peers() {
	if (options_.state.empty())
		return;
	std::vector<std::string> peers;
	for (const auto& [node, m] : membership_->directory())
		if (node != options_.node && !m.peer.empty())
			peers.push_back(m.peer);
	std::sort(peers.begin(), peers.end());
	if (peers.empty() || peers == peers_)
		return;
	peers_ = peers;
	asio::post(writer_.io, [this, state = options_.state, peers = std::move(peers)] {
		try {
			cluster::save_peers(state, peers);
		} catch (...) {
			asio::post(groups_.io(0), [this] { peers_.clear(); });  // saved again at the next directory
		}
	});
}

// On the home loop: the saved retired nodes and the applied directories' ones, less the applied members (retired is
// terminal, so a member was never retired), saved on the writer thread when changed (M5, S7).
void Node::save_removed() {
	if (options_.state.empty())
		return;
	auto removed = removed_;
	removed.insert(membership_->retired().begin(), membership_->retired().end());
	for (const auto& [node, member] : membership_->directory())
		removed.erase(node);
	if (removed == removed_ && removed_saved_)
		return;
	removed_ = removed;
	removed_saved_ = true;
	asio::post(writer_.io, [this, state = options_.state, removed = std::vector<NodeId>(removed.begin(), removed.end())] {
		try {
			cluster::save_removed(state, removed);
		} catch (...) {
			asio::post(groups_.io(0), [this] { removed_saved_ = false; });  // saved again at the next directory
		}
	});
}

task::task<std::uint32_t> Node::check_boot(Node* node, transport::NodeHello peer) {
	const membership::Hello hello{membership::boot_of(peer.boot), peer.directory};
	co_return co_await task::await_asio<void(std::uint32_t)>([node, id = peer.node, hello](auto done) {
		asio::post(node->groups_.io(0), [node, id, hello, done = std::move(done)]() mutable {
			const auto code = node->membership_->check_boot(id, hello);
			if (code && node->on_boot_refused)
				node->on_boot_refused(id, hello.boot, code, true);
			done(code);
		});
	});
}

void Node::mint_token(std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses, std::chrono::steady_clock::time_point until,
					  std::function<void(std::optional<IssuedToken>)> done) {
	joins_->mint(ttl, uses, until, std::move(done));
}

std::vector<CaMember> Node::ca_members() const {
	std::vector<CaMember> out;
	const auto* table = membership_->liveness();
	const auto& heard = membership_->ca_heard();
	for (const auto& [node, m] : membership_->directory()) {
		if (membership_->retired().count(node))
			continue;
		CaMember c{node, false, {}};
		if (node == options_.node) {
			c.up = true;
			if (renewal_)
				c.report = renewal_->report();
		} else {
			c.up = table && table->state(node) != membership::Liveness::down;
			if (const auto it = heard.find(node); it != heard.end())
				c.report = {it->second.first, it->second.second};
		}
		out.push_back(c);
	}
	return out;
}

void Node::ca_status(std::chrono::steady_clock::time_point until, std::function<void(std::optional<std::string>)> done) {
	if (!root_ || !ca_driver_ || root_->leader() != options_.node) {
		done(std::nullopt);
		return;
	}
	root_->cluster_record(until, [this, done = std::move(done)](std::optional<ClusterRecord> r) {
		if (!r || r->cas.empty()) {
			done(std::nullopt);
			return;
		}
		done(describe_ca(*r, ca_driver_->status(), ca_members()));
	});
}

void Node::ca_replace(std::optional<CaFile> file, std::chrono::steady_clock::time_point until, std::function<void(int, std::string)> done) {
	if (!root_ || !ca_driver_ || root_->leader() != options_.node) {
		done(503, "this node does not lead the root group");
		return;
	}
	root_->cluster_record(until, [this, file = std::move(file), done = std::move(done)](std::optional<ClusterRecord> r) mutable {
		if (!r || r->cas.empty()) {
			done(503, "the root group did not read its cluster record");
			return;
		}
		if (r->step() != CaStep::settled) {
			done(409, "in progress: generation " + std::to_string(r->ca_generation) + " " + cluster::name(r->step()) + ", behind: " +
						  [&] {
							  std::string out;
							  for (const auto n : ca_driver_->status().behind)
								  out += (out.empty() ? "" : ", ") + std::to_string(n);
							  return out.empty() ? std::string("none") : out;
						  }());
			return;
		}
		auto made = new_ca(options_.cluster, file, *r, certificate_lifetime());
		if (!made.refusal.empty()) {
			done(400, made.refusal);
			return;
		}
		const auto pem = made.entry.certificate;
		root_->ca_begin(std::move(made.entry), [this, pem, done = std::move(done)](membership::RootRecords::CaCommand c) {
			if (!c.record) {
				done(c.refusal.starts_with("in progress") ? 409 : 503, c.refusal);
				return;
			}
			ca_driver_->committed(*c.record);
			done(200, "generation " + std::to_string(c.record->ca_generation) + " trusting\nca " + ca_line(pem) +
						  "\nevery token is revoked; mint one once settled for nodes down now");
		});
	});
}

void Node::ca_record(std::chrono::steady_clock::time_point until, std::function<void(std::optional<ClusterRecord>)> done) {
	if (!root_) {
		done(std::nullopt);
		return;
	}
	root_->cluster_record(until, std::move(done));
}

bool Node::ca_held(std::string_view point) const {
	return cluster::ca_held(options_.state, point);
}

std::string Node::ca_local() {
	struct Local {
		std::vector<std::string> bundle;
		std::string issuer;
		CaReport report;
	};
	std::packaged_task<Local()> home([this] {
		Local l;
		if (!renewal_)
			return l;
		l.report = renewal_->report();
		for (const auto& pem : renewal_->loaded_bundle())
			if (auto line = ca_line(pem); !line.empty())
				l.bundle.push_back(line.substr(0, line.find('\t')));
		if (const auto i = issuer_index(renewal_->leaf(), renewal_->loaded_bundle()))
			l.issuer = l.bundle.size() > *i ? l.bundle[*i] : std::string();
		return l;
	});
	// Each loop answers within 2 s, else the answer names it: a loop that does not run never hangs the socket.
	constexpr auto wait = std::chrono::seconds(2);
	auto at = std::make_shared<std::packaged_task<Local()>>(std::move(home));
	auto answered = at->get_future();
	asio::post(groups_.io(0), [at] { (*at)(); });
	if (answered.wait_for(wait) != std::future_status::ready)
		return "unanswered: the home loop did not answer in 2 s\n";
	const auto local = answered.get();
	std::uint64_t unverified = 0, rotated = 0, rotate_aborted = 0;
	for (std::uint32_t k = 0; k != groups_.loops() + groups_.bulk_loops(); ++k) {
		auto read = std::make_shared<std::packaged_task<std::uint64_t()>>([this, k] { return transport_->link_stats(k).unverified; });
		auto got = read->get_future();
		asio::post(groups_.io(k), [read] { (*read)(); });
		if (got.wait_for(wait) != std::future_status::ready)
			return "unanswered: loop " + std::to_string(k) + " did not answer in 2 s\n";
		unverified += got.get();
		rotated += transport_->stats(k).rotated.load(std::memory_order_relaxed);
		rotate_aborted += transport_->stats(k).rotate_aborted.load(std::memory_order_relaxed);
	}
	std::string out;
	for (const auto& pin : local.bundle)
		out += "bundle " + pin + "\n";
	out += "issuer " + (local.issuer.empty() ? std::string("none") : local.issuer) + "\n";
	out += "trusts " + std::to_string(local.report.trusts) + "\nsigned " + std::to_string(local.report.signed_by) + "\n";
	out += "unverified " + std::to_string(unverified) + "\n";
	out += "pins_unverified " + std::to_string(pins_ ? pins_->refused(transport::PinFault::unverified) : 0) + "\n";
	out += "rotated " + std::to_string(rotated) + "\nrotate_aborted " + std::to_string(rotate_aborted) + "\n";
	return out;
}

void Node::revoke_token(std::uint64_t id, std::function<void(bool)> done) {
	joins_->revoke(id, std::move(done));
}

void Node::list_tokens(std::chrono::steady_clock::time_point until, std::function<void(std::optional<std::vector<JoinTokenRecord>>)> done) {
	joins_->list(until, std::move(done));
}

// On the home loop: announces the cluster port, and dials each announced one as a seed.
void Node::multicast() {
	seeds_ = std::make_unique<transport::Seeds>(groups_.io(0).get_executor(), options_.cluster,
												std::vector<transport::SeedService>{{seed_service, port_.load()}},
												std::set<std::string>{seed_service}, *options_.multicast);
	seeds_->on_unavailable = [this](const std::string& reason) {
		if (on_multicast_unavailable)
			on_multicast_unavailable(reason);
	};
	seeds_->on_dial = [this](const transport::Seed& seed) {
		const auto id = seed.id;
		membership_->dial({seed.address.to_string(), seed.port(seed_service)}, [this, id](NodeId node) {
			if (!seeds_)
				return;
			if (node)
				seeds_->joined(id);
			else
				seeds_->failed(id);
		});
	};
	seeds_->start();
}

// On the home loop, once this boot is a member: the journal host opens off the loops, before the
// root or a shard group names this node, so a learner's open finds it ready.
void Node::open_host() {
	if (opening_ || !groups_.hosting())
		return;
	opening_ = true;
	asio::post(writer_.io, [g = &groups_] {
		try {
			g->open();
		} catch (...) {
			// the first hosted group opens it, or fails there
		}
	});
}

void Node::stop() {
	quiesce();
	unbind();
}

namespace {

// Runs `f` on `io` and waits for its answer until `deadline`: nullopt past it, the call left to run there.
template <class F> std::optional<bool> on_loop(asio::io_context& io, F f, std::chrono::steady_clock::time_point deadline) {
	auto call = std::make_shared<std::packaged_task<bool()>>(std::move(f));
	auto answer = call->get_future();
	asio::post(io, [call] { (*call)(); });
	if (deadline == std::chrono::steady_clock::time_point::max())
		return answer.get();  // no deadline: no time arithmetic near the clock's end
	if (answer.wait_until(deadline) != std::future_status::ready)
		return std::nullopt;
	return answer.get();
}

// Polls `drained` on `io` every 5 ms until it holds: false past `deadline`, the last poll left to run there.
template <class F> bool drain(asio::io_context& io, F drained, std::chrono::steady_clock::time_point deadline) {
	for (;;) {
		const auto done = on_loop(io, drained, deadline);
		if (!done)
			return false;
		if (*done)
			return true;
		if (std::chrono::steady_clock::now() >= deadline)
			return false;
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
}

} // namespace

bool Node::quiesce(std::chrono::steady_clock::time_point deadline) {
	if (!running_)
		return !root_left_;
	if (!stopping_) {
		// Posted once, unwaited: every later wait on the home loop (the seeds' drain, the root's close, the
		// transport's drain) runs behind them, so each one that ends sees them done.
		stopping_ = true;
		asio::post(groups_.io(0), [this] {
			*probe_alive_ = false;
			probe_timer_->cancel();
			if (shard_map_ && !closed_)
				shard_map_->quiesce();  // an open node's root closes below: its lookups in flight answer unknown
			departures_->stop();
			membership_->stop();
			if (renewal_)
				renewal_->stop();
			if (ca_driver_)
				ca_driver_->stop();
			if (seeds_)
				seeds_->stop();
		});
	}
	if (seeds_ && !drain(groups_.io(0), [this] { return seeds_->drained(); }, deadline))
		return false;  // the seeds still run: nothing more stops, and a later quiesce() waits on
	if (root_ && !closed_)
		root_left_ = !root_->close(deadline);  // on the loops, which still run; the closed node's own root serves its drain until unbind()
	running_ = false;
	quiesced_ = true;
	return !root_left_;
}

bool Node::unbind(std::chrono::steady_clock::time_point deadline) {
	if (running_ || root_left_)
		return !root_left_ && !stopping_;  // quiesce() first, and to its end; a left root keeps the transport and the loops
	if (!quiesced_) {
		if (transport_)
			groups_.unbind();  // a start that failed before its loops' work began
		root_.reset();
		return true;
	}
	if (!draining_) {
		// The closed node's own root, after the drain it served, by the same deadline; the loops still run.
		if (root_ && closed_ && !root_->close(deadline)) {
			root_left_ = true;
			return false;  // left, as by quiesce(): it keeps the transport and the loops
		}
		draining_ = true;  // the transport stops once; a later unbind() waits on its drain
		transport_->stop();
	}
	for (std::uint32_t k = 0; k != groups_.loops() + groups_.bulk_loops(); ++k)
		if (!drain(groups_.io(k), [this, k] { return transport_->drained(k); }, deadline))
			return false;  // a task still runs on loop k: nothing goes, and a later unbind() waits on
	quiesced_ = false;
	draining_ = false;
	groups_.unbind();  // the groups it hosts stay open; their sends wait for the next transport
	writer_.work.reset();  // a save under way finishes; its answer finds the membership stopped
	if (writer_.thread.joinable())
		writer_.thread.join();
	// The loops run on: what the stops above posted (cancelled timers, closed links) runs before
	// anything it names is destroyed. The shard map's later timers and answers find it gone (N26).
	for (int round = 0; round != 2; ++round)
		for (std::uint32_t k = 0; k != groups_.loops() + groups_.bulk_loops(); ++k) {
			std::promise<void> p;
			asio::post(groups_.io(k), [&p] { p.set_value(); });
			p.get_future().get();
		}
	seeds_.reset();
	shard_map_.reset();
	renewal_.reset();
	joins_.reset();
	departures_.reset();
	membership_.reset();
	root_.reset();
	service_.reset();
	client_.reset();
	transport_.reset();
	return true;
}

task::task<IndexShards> Node::shards(std::string index, rpc::Clock::time_point deadline) {
	if (!shard_map_) {
		co_return IndexShards{};
	}
	co_return co_await shard_map_->shards(index, deadline);
}

task::task<Asked> Node::ask(NodeId node, rpc::Method method, std::string envelope, rpc::Clock::time_point deadline) {
	struct Pending {
		task::event done;
		Asked asked;
	};
	auto pending = std::make_shared<Pending>();
	client_->unary(node, method, std::move(envelope), {}, deadline, [pending](std::optional<rpc::Failure> failure, rpc::Reply reply) {
		pending->asked.failure = std::move(failure);
		pending->asked.envelope = std::move(reply.envelope);
		pending->done.set();
	});
	co_await pending->done;
	co_return std::move(pending->asked);
}

task::task<std::optional<Routed>> Node::route(ShardReplicas s, bool read, rpc::Relayed request, std::string body,
	rpc::Clock::time_point deadline) {
	auto* local = options_.writes ? options_.writes() : nullptr;
	if (local == nullptr || !shard_map_ || !write_peers_) {
		co_return std::nullopt;
	}
	// In place: a read at a holder, or the shard's lone voter. A write this node led as last heard goes through
	// route_write too, served in process: a lead it lost is redirected there, never answered 503 forever.
	const bool holds = std::find(s.replicas.begin(), s.replicas.end(), options_.node) != s.replicas.end();
	if ((read && holds) || s.replicas == std::vector<NodeId>{options_.node}) {
		co_return std::nullopt;
	}
	co_return co_await route_write(*shard_map_, hints_, *local, *write_peers_, s, std::move(request), std::move(body), deadline);
}

task::task<std::optional<Routed>> Node::route_stream(ShardReplicas s, rpc::Relayed request, BodyReader& body,
	rpc::Clock::time_point deadline) {
	if (!shard_map_ || !write_peers_ || s.replicas == std::vector<NodeId>{options_.node}) {
		co_return std::nullopt;
	}
	co_return co_await cluster::route_stream(*shard_map_, hints_, *write_peers_, s, std::move(request), body, deadline);
}

} // namespace cluster
