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

#include "cluster/server.h"
#include "cluster/tombstone.h"   // for cluster::tombstoned

#include <algorithm>    // for std::count, std::find_if
#include <atomic>       // for std::atomic
#include <condition_variable>  // for std::condition_variable
#include <mutex>        // for std::mutex
#include <charconv>     // for std::from_chars
#include <ctime>        // for gmtime_r, strftime
#include <cstdio>       // for std::fputs
#include <fstream>      // for std::ofstream
#include <stdexcept>    // for std::runtime_error
#include <string_view>  // for std::string_view
#include <utility>      // for std::exchange, std::move
#include <vector>       // for std::vector

#include <unistd.h>  // for geteuid, chdir

#include <asio/post.hpp>
#include <openssl/ssl.h>

#include "cluster/control.h"   // for ControlSocket
#include "cluster/identity.h"  // for resolve_identity
#include "cluster/node.h"      // for Node

namespace cluster {

namespace {

// "HOST[:PORT]" (an IPv6 host bare or in brackets) as host:port, the port defaulting to 9880.
PeerAddress seed_address(const std::string& seed) {
	std::string full = seed;
	const auto colons = std::count(seed.begin(), seed.end(), ':');
	if (!seed.empty() && seed.front() == '[') {
		if (seed.find("]:") == std::string::npos)
			full += ":" + std::to_string(default_cluster_port);
	} else if (colons == 0) {
		full += ":" + std::to_string(default_cluster_port);
	} else if (colons > 1) {
		full = "[" + seed + "]:" + std::to_string(default_cluster_port);
	}
	auto address = membership::parse_peer(full);
	if (!address)
		throw std::runtime_error("cluster: --seed " + seed + " is not HOST[:PORT]");
	return *address;
}

std::string level_text(membership::Liveness l) { return membership::name(l); }

std::int64_t now_ms() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// A query value's %XX escapes decoded; nullopt for a malformed one.
std::optional<std::string> percent_decoded(std::string_view v) {
	std::string out;
	for (std::size_t i = 0; i < v.size(); ++i) {
		if (v[i] != '%') {
			out += v[i];
			continue;
		}
		unsigned value = 0;
		if (i + 2 >= v.size() || std::from_chars(v.data() + i + 1, v.data() + i + 3, value, 16).ptr != v.data() + i + 3)
			return std::nullopt;
		out += char(value);
		i += 2;
	}
	return out;
}

std::string utc(std::int64_t ms) {
	if (!ms)
		return "never";
	const std::time_t t = static_cast<std::time_t>(ms / 1000);
	std::tm tm{};
	gmtime_r(&t, &tm);
	char out[32];
	std::strftime(out, sizeof(out), "%Y-%m-%dT%H:%M:%SZ", &tm);
	return out;
}

// `never`, or digits and a unit (s, m, h, d) as a token's lifetime; nullopt in `ok` when invalid.
std::optional<std::chrono::milliseconds> parse_ttl(std::string_view text, bool& ok) {
	ok = true;
	if (text == "never")
		return std::nullopt;
	std::uint64_t n = 0;
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), n);
	const std::string_view unit(end, static_cast<std::size_t>(text.data() + text.size() - end));
	const std::uint64_t scale = unit == "s" ? 1000 : unit == "m" ? 60'000 : unit == "h" ? 3'600'000 : unit == "d" ? 86'400'000 : 0;
	if (error != std::errc{} || end == text.data() || !scale || !n || n > (std::uint64_t(1) << 40) / scale) {
		ok = false;
		return std::nullopt;
	}
	return std::chrono::milliseconds(n * scale);
}

const char* token_state(const JoinTokenRecord& t, std::int64_t now) {
	if (t.revoked)
		return "revoked";
	if (t.limited && !t.uses)
		return "used";
	if (t.expires && t.expires <= now)
		return "expired";
	return "live";
}

} // namespace

struct Server::Impl {
	ServerOptions options;
	NodeIdentity identity;
	std::filesystem::path state;
	// The node from the constructor to the end: closed (no cluster port, the root a lone voter here) for a founder
	// before its first token, whose port then opens in place (Node::listen).
	std::unique_ptr<Node> cluster;
	std::atomic<Node*> running{nullptr};  // the node once it serves its cluster port: a liveness only
	// The identity, not a liveness: node 1 with no `open` marker is its own root, a closed cluster of one, before,
	// during and after its stop; false from its first token's marker on.
	std::atomic<bool> closed{false};
	// Whether the root can be read here (docs/mechanisms/shard-groups.md, "The root view"): through the open node, at
	// the closed node's own root, or unknown (before start(), after an open node's quiesce(), after unbind()). The
	// node lives through every read: unbind() runs after the drains.
	struct Root {
		enum class State : std::uint8_t { unknown, open, own };
		State state = State::unknown;
		Node* node = nullptr;
	};
	std::atomic<Root::State> readable{Root::State::unknown};
	// M7: the boot's admission outcome, set on the home loop and awaited by start().
	std::mutex admission_mutex;
	std::condition_variable admission_changed;
	std::optional<membership::AdmissionOutcome> admission;
	std::unique_ptr<ControlSocket> control;
	bool started = false;
	task::cancel_source stopped;  // requested by stop(): the waits of the server's callers end
	// M6: `node leave` callers waiting for this node's retirement, answered once; the list is the
	// home loop's (the leave's answer and on_retired both run there).
	struct Waiter {
		std::atomic<bool> answered{false};
		std::function<void(ControlAnswer)> done;
	};
	std::vector<std::shared_ptr<Waiter>> leaving;

	void log(ServerOptions::Level level, const std::string& line) const {
		if (options.log)
			options.log(level, line);
	}

	// Binds the cluster port: a joined node, or a founder once a token was made; a `closed` node
	// binds none and announces nothing.
	void make_node(bool closed = false) {
		NodeOptions n;
		n.node = identity.node;
		n.cluster = identity.cluster;
		n.tls = identity.tls;
		n.bind = options.bind;
		n.port = options.port;
		n.closed = closed;
		n.name = options.name;
		n.http = options.http;
		for (const auto& s : options.seeds)
			n.seeds.push_back(seed_address(s));
		if (options.multicast)
			n.multicast = multicast_options();  // announced once the port serves
		n.root = options.root;  // a replica while the root names this node (A10)
		n.founding = founder_record(state, options.cluster);
		n.found_root = n.founding.has_value();  // the founder's start: ca.key is its until the root holds the CA
		n.boot = options.boot;
		n.state = state;
		if (!options.token.empty()) {
			try {
				n.token_pin = kronuz::consensus::transport::decode_join_token(options.token).ca;  // resolve_identity read it already
			} catch (const std::exception&) {
			}
		}
		n.replicas = [this] { return replicas.load(); };
		n.writes = [this] { return writes.load(); };
		n.searches = [this] { return searches.load(); };
		cluster = std::make_unique<Node>(*options.groups, std::move(n));
		auto& c = *cluster;
		auto out = options.log;
		const auto self = identity.node;
		c.on_transition = [out](const membership::Transition& t) {
			if (out)
				out(t.to == membership::Liveness::up ? ServerOptions::Level::notice : ServerOptions::Level::warning,
					"cluster: node " + std::to_string(t.node) + " " + level_text(t.from) + " -> " + level_text(t.to));
		};
		c.on_standing = [out, self](const membership::Transition& t) {
			if (out)
				out(t.to == membership::Liveness::up ? ServerOptions::Level::notice : ServerOptions::Level::warning,
					"cluster: this node (" + std::to_string(self) + ") " + level_text(t.from) + " -> " + level_text(t.to));
		};
		c.on_refused = [out](const membership::Refusal& r) {
			if (out)
				out(ServerOptions::Level::warning, "cluster: seed " + r.seed.host + ":" + std::to_string(r.seed.port) + " refused (" + r.reason + "): " + r.text);
		};
		c.on_boot_refused = [out](NodeId peer, std::uint64_t boot, std::uint32_t reason, bool here) {
			if (out)
				out(ServerOptions::Level::warning, here ? "cluster: boot check refused node " + std::to_string(peer) + " boot " + std::to_string(boot) + ": " + membership::name(membership::BootCheck(reason))
														: "cluster: node " + std::to_string(peer) + " refused this boot " + std::to_string(boot) + ": " + membership::name(membership::BootCheck(reason)));
		};
		c.on_installs = [out](const std::vector<NodeId>& nodes) {
			if (!out)
				return;
			std::string at;
			for (const NodeId n : nodes)
				at += (at.empty() ? "" : ", ") + std::to_string(n);
			out(ServerOptions::Level::notice, nodes.empty() ? std::string("cluster: no root install under way")
														  : "cluster: root install under way to node " + at);
		};
		c.on_directory = [out](std::uint64_t version, std::size_t members) {
			if (out)
				out(ServerOptions::Level::notice, "cluster: directory version " + std::to_string(version) + ", " + std::to_string(members) + " members");
		};
		c.on_members = [members = options.on_members, &c] {
			if (!members)
				return;
			std::vector<ServerMember> out;
			const auto leader = c.membership().leader();
			const auto root = c.membership().root_members();
			for (const auto& [node, m] : c.membership().directory()) {
				const auto r = std::find_if(root.begin(), root.end(), [node = node](const rpc::RootMember& x) { return x.node == node; });
				// The role as consensus's MemberRole numbers it: voter, learner, witness.
				const char* role = r == root.end() ? "" : r->role == 0 ? "voter" : r->role == 1 ? "learner" : "witness";
				out.push_back({node, m.name, c.closed() ? std::string() : m.peer, node == leader, role});
			}
			members(std::move(out));
		};
		n_admission(c);
		c.on_retired = [this] {
			const auto line = "node " + std::to_string(identity.node) + " left cluster " + hex(identity.cluster) +
							  ": it stops and deletes its data; a restart exits `retired`\n";
			std::vector<std::shared_ptr<Waiter>> waiting;
			waiting.swap(leaving);
			for (auto& w : waiting)
				if (!w->answered.exchange(true))
					w->done({200, line});
			log(ServerOptions::Level::warning, "cluster: " + line.substr(0, line.size() - 1));
			if (options.on_retired)
				options.on_retired();
		};
		c.on_multicast_unavailable = [out](const std::string& why) {
			if (out)
				out(ServerOptions::Level::warning, "cluster: multicast unavailable: " + why);
		};
		c.on_renewal = [out](bool warning, const std::string& line) {
			if (out)
				out(warning ? ServerOptions::Level::warning : ServerOptions::Level::notice, line);
		};
	}

	// The refusal's line: what happened and what to do (M7).
	std::string refusal(membership::AdmissionOutcome a) const {
		const auto node = std::to_string(identity.node);
		if (a == membership::AdmissionOutcome::stale)
			return "cluster: refused: stale: this directory is an older copy of node " + node + " (a backup or a copy that lost to a newer one); empty " +
				   state.string() + " and run with a token to join as a new node";
		return "cluster: refused: duplicate: another process runs node " + node + " of cluster " + hex(identity.cluster) + "; stop one of them";
	}

	void n_admission(Node& c) {
		c.on_admission = [this](membership::AdmissionOutcome a, std::uint64_t number) {
			bool ran;
			{
				std::lock_guard hold(admission_mutex);
				ran = admission == membership::AdmissionOutcome::admitted;
				if (!ran)
					admission = a;
			}
			admission_changed.notify_all();
			if (a == membership::AdmissionOutcome::admitted)
				log(ServerOptions::Level::notice, "cluster: admitted node " + std::to_string(identity.node) + " (admission " + std::to_string(number) + ")");
			else if (ran) {
				log(ServerOptions::Level::warning, refusal(a));
				if (options.on_refused)
					options.on_refused(refusal(a));
			}
		};
	}

	// Waits for this boot's admission: groups open only once admitted; a refusal throws naming it.
	void admitted() {
		std::unique_lock hold(admission_mutex);
		while (!admission) {
			if (options.stopping && options.stopping())
				throw std::runtime_error("cluster: stopped while waiting for admission");
			admission_changed.wait_for(hold, std::chrono::milliseconds(100));
		}
		if (*admission != membership::AdmissionOutcome::admitted)
			throw AdmissionRefused(refusal(*admission));
	}

	void start_node() {
		log(ServerOptions::Level::notice, "cluster: node " + std::to_string(identity.node) + " admitting at the root leader");
		cluster->start();
		readable = cluster->closed() ? Root::State::own : Root::State::open;
		admitted();
		if (cluster->closed()) {
			log(ServerOptions::Level::notice, "cluster: node " + std::to_string(identity.node) + " holds the root records, its cluster port closed");
			return;
		}
		listening();
	}

	void listening() {
		running = cluster.get();
		log(ServerOptions::Level::notice, "cluster: node " + std::to_string(identity.node) + " of cluster " + hex(identity.cluster) +
											  " listening on TCP " + options.bind + ":" + std::to_string(cluster->port()) + " (TLS)");
	}

	// Runs `f` at the root leader, on the socket's thread, waiting until `until` (the request's) for one to be elected.
	void at_leader(std::function<void(ControlAnswer)> done, std::function<void(std::function<void(ControlAnswer)>)> f,
				   std::chrono::steady_clock::time_point until) {
		auto* node = running.load();
		const NodeId leader = node->at_home([node] { return node->membership().leader(); });
		if (leader == identity.node) {
			f(std::move(done));
		} else if (!leader && std::chrono::steady_clock::now() < until) {
			control->after(std::chrono::milliseconds(50), [this, done = std::move(done), f = std::move(f), until]() mutable {
				at_leader(std::move(done), std::move(f), until);
			});
		} else {
			done({503, "refused: " + (leader ? "node " + std::to_string(leader) + " leads the root group: run this on it" : std::string("no root leader answers")) + "\n"});
		}
	}

	// Mints at the root leader, on the socket's thread, retrying while a new root has no CA yet.
	void mint(std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses, std::chrono::steady_clock::time_point until,
			  std::function<void(ControlAnswer)> done) {
		at_leader(std::move(done), [this, ttl, uses, until](std::function<void(ControlAnswer)> done) {
			auto* node = running.load();
			node->at_home([this, node, ttl, uses, until, done = std::move(done)]() mutable {
				node->ca_record(until, [this, node, ttl, uses, until, done = std::move(done)](std::optional<ClusterRecord> r) mutable {
				if (r && !r->cas.empty() && r->step() != CaStep::settled) {
					done({409, "refused: in progress: CA generation " + std::to_string(r->ca_generation) + " " + cluster::name(r->step()) +
								   ": mint once settled (cluster ca)\n"});
					return;
				}
				node->mint_token(ttl, uses, until, [this, node, ttl, uses, until, done = std::move(done)](std::optional<IssuedToken> t) mutable {
					if (!t) {
						if (std::chrono::steady_clock::now() >= until) {
							done({503, "refused: the root group did not mint a token\n"});
							return;
						}
						control->post([this, ttl, uses, until, done = std::move(done)]() mutable {
							control->after(std::chrono::milliseconds(50), [this, ttl, uses, until, done = std::move(done)]() mutable {
								mint(ttl, uses, until, std::move(done));
							});
						});
						return;
					}
					const auto expires = ttl ? utc(now_ms() + ttl->count()) : std::string("never");
					const auto seed = node->address();
					const auto host = seed.host.find(':') == std::string::npos ? seed.host : "[" + seed.host + "]";
					done({200, "token " + std::to_string(t->id) + ", expires " + expires + ", " +
								   (uses ? std::to_string(uses) + " uses" : std::string("unlimited uses")) + "\nXAPIAND_TOKEN=" + t->text +
								   " xapiand --seed " + host + ":" + std::to_string(seed.port) + "\n"});
				});
				});
			});
		}, until);
	}

	// A test build's hold at `point` (Node::ca_held): `then` runs once it is released.
	void ca_hold(std::string_view point, std::function<void()> then) {
		auto* node = running.load();
		if (node && node->ca_held(point)) {
			control->after(std::chrono::milliseconds(100), [this, point, then = std::move(then)]() mutable { ca_hold(point, std::move(then)); });
			return;
		}
		then();
	}

	// D11's routes: the replacement's state and its start at the root leader, the node's loaded state here.
	bool ca_route(const ControlRequest& r, std::function<void(ControlAnswer)>& done, std::chrono::steady_clock::time_point until) {
		if (r.path == "/:cluster/ca/:local" && r.method == "GET") {
			auto* node = running.load();
			done(node ? ControlAnswer{200, node->ca_local()} : ControlAnswer{503, "refused: the cluster's node does not run\n"});
			return true;
		}
		const bool status = r.path == "/:cluster/ca" && r.method == "GET";
		const bool replace = r.path == "/:cluster/ca/:replace" && r.method == "POST";
		if (!status && !replace)
			return false;
		if (closed.load()) {
			done({409, "refused: a closed cluster of one: open it with `xapiand token create` first\n"});
			return true;
		}
		std::optional<std::filesystem::path> file;
		if (auto f = r.query.find("ca"); replace && f != r.query.end()) {
			const auto path = percent_decoded(f->second);
			if (!path || path->empty() || !std::filesystem::path(*path).is_absolute()) {
				done({400, "refused: ca " + f->second + " is not an absolute path\n"});
				return true;
			}
			file = *path;
		}
		at_leader(std::move(done), [this, status, file, until](std::function<void(ControlAnswer)> done) {
			auto* node = running.load();
			if (status) {
				node->at_home([node, until, done = std::move(done)]() mutable {
					node->ca_status(until, [done = std::move(done)](std::optional<std::string> text) {
						done(text ? ControlAnswer{200, std::move(*text)} : ControlAnswer{503, "refused: the root group did not read its CA\n"});
					});
				});
				return;
			}
			// The operator's file is read here, on the socket's thread, so no loop reads a file.
			std::optional<CaFile> ca;
			if (file) {
				auto read = read_ca_file(*file);
				if (!read.file) {
					done({400, "refused: " + read.refusal + "\n"});
					return;
				}
				ca = std::move(read.file);
			}
			ca_hold("begin", [this, node, ca = std::move(ca), until, done = std::move(done)]() mutable {
				node->at_home([this, node, ca = std::move(ca), until, done = std::move(done)]() mutable {
					node->ca_replace(std::move(ca), until, [this, done = std::move(done)](int code, std::string text) mutable {
						control->post([this, code, text = std::move(text), done = std::move(done)]() mutable {
							ca_hold("answer", [code, text = std::move(text), done = std::move(done)]() mutable {
								done({code, (code == 200 ? "" : "refused: ") + text + "\n"});
							});
						});
					});
				});
			});
		}, until);
		return true;
	}

	// The membership routes, on the socket's thread.
	void route(ControlRequest r, std::function<void(ControlAnswer)> done) {
		constexpr std::string_view tokens = "/:cluster/tokens";
		const auto until = r.bound.deadline();
		// A closed cluster of one answers as one (`closed`, below); an open cluster's routes need its running node.
		if (!closed.load() && running.load() == nullptr) {
			done({503, "refused: the cluster's node does not run\n"});
			return;
		}
		if (r.path == tokens && r.method == "POST") {
			bool ok = true;
			std::optional<std::chrono::milliseconds> ttl = default_token_ttl;
			if (auto t = r.query.find("ttl"); t != r.query.end())
				ttl = parse_ttl(t->second, ok);
			if (!ok) {
				done({400, "refused: ttl " + r.query["ttl"] + " is not `never` or digits and s, m, h or d\n"});
				return;
			}
			std::uint32_t uses = 0;
			if (auto u = r.query.find("uses"); u != r.query.end()) {
				const auto& v = u->second;
				const auto [end, error] = std::from_chars(v.data(), v.data() + v.size(), uses);
				if (error != std::errc{} || end != v.data() + v.size() || v.empty()) {
					done({400, "refused: uses " + v + " is not a count\n"});
					return;
				}
			}
			if (closed.load()) {
				grow([this, ttl, uses, until, done = std::move(done)](const std::string& refused) mutable {
					if (!refused.empty()) {
						done({503, "refused: " + refused + "\n"});
						return;
					}
					mint(ttl, uses, until, std::move(done));
				});
				return;
			}
			mint(ttl, uses, until, std::move(done));
			return;
		}
		if (r.path == tokens && r.method == "GET") {
			if (closed.load()) {
				done({200, "id\tstate\texpires\tuses\n"});
				return;
			}
			at_leader(std::move(done), [this, until](std::function<void(ControlAnswer)> done) {
				auto* node = running.load();
				node->at_home([node, until, done = std::move(done)]() mutable {
					node->list_tokens(until, [done = std::move(done)](std::optional<std::vector<JoinTokenRecord>> list) {
						if (!list) {
							done({503, "refused: the root group did not list its tokens\n"});
							return;
						}
						const auto now = now_ms();
						std::string out = "id\tstate\texpires\tuses\n";
						for (const auto& t : *list)
							out += std::to_string(t.id) + "\t" + token_state(t, now) + "\t" + utc(t.expires) + "\t" +
								   (t.limited ? std::to_string(t.uses) : std::string("unlimited")) + "\n";
						done({200, std::move(out)});
					});
				});
			}, until);
			return;
		}
		if (r.path.starts_with(std::string(tokens) + "/") && r.method == "DELETE") {
			const auto digits = std::string_view(r.path).substr(tokens.size() + 1);
			std::uint64_t id = 0;
			const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id);
			if (error != std::errc{} || end != digits.data() + digits.size() || !id) {
				done({400, "refused: " + std::string(digits) + " is not a token id\n"});
				return;
			}
			if (closed.load()) {
				done({404, "refused: no token " + std::to_string(id) + "\n"});
				return;
			}
			at_leader(std::move(done), [this, id](std::function<void(ControlAnswer)> done) {
				auto* node = running.load();
				node->at_home([node, id, done = std::move(done)]() mutable {
					node->revoke_token(id, [id, done = std::move(done)](bool ok) {
						done(ok ? ControlAnswer{200, "token " + std::to_string(id) + " revoked\n"} : ControlAnswer{404, "refused: no token " + std::to_string(id) + "\n"});
					});
				});
			}, until);
			return;
		}
		if (ca_route(r, done, until))
			return;
		if (r.path == "/:cluster/leave" && r.method == "POST") {
			leave(std::move(done));
			return;
		}
		constexpr std::string_view nodes = "/:cluster/nodes/";
		if (r.path.starts_with(nodes) && r.method == "DELETE") {
			const auto digits = std::string_view(r.path).substr(nodes.size());
			std::uint64_t id = 0;
			const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id);
			if (error != std::errc{} || end != digits.data() + digits.size() || !id) {
				done({400, "refused: " + std::string(digits) + " is not a node id\n"});
				return;
			}
			remove(id, r.query.count("force") != 0, std::move(done));
			return;
		}
		done({404, "refused: no route " + r.method + " " + r.path + "\n"});
	}

	static ControlAnswer departure_refused(const rpc::DepartureAnswer& a) {
		return {a.reason.starts_with("unavailable") ? 503 : 409, "refused: " + a.reason + "\n"};
	}

	// M6: this node's leave, answered once it is retired, or with the drain's state after 10 s
	// (the drain goes on at the root and this node retires once it ends).
	void leave(std::function<void(ControlAnswer)> done) {
		auto* node = running.load();
		if (closed.load()) {
			done({409, "refused: root: this node is a cluster of one and holds the root group's only replica\n"});
			return;
		}
		auto w = std::make_shared<Waiter>();
		w->done = std::move(done);
		node->at_home([this, node, w] {
			node->leave([this, w](rpc::DepartureAnswer a) {
				if (a.state == rpc::DepartureAnswer::State::refused || a.state == rpc::DepartureAnswer::State::active) {
					if (!w->answered.exchange(true))
						w->done(departure_refused(a));
					return;
				}
				leaving.push_back(w);
				const auto groups = a.groups;
				control->post([this, w, groups] {
					control->after(std::chrono::seconds(10), [this, w, groups] {
						if (!w->answered.exchange(true))
							w->done({200, "node " + std::to_string(identity.node) + " is leaving: " + std::to_string(groups) +
											  " groups to move; the drain goes on and the node retires once it ends\n"});
					});
				});
			});
		});
	}

	// M6: `node remove N` at the root leader, wherever it runs.
	void remove(NodeId id, bool force, std::function<void(ControlAnswer)> done) {
		auto* node = running.load();
		if (closed.load()) {
			done({404, "refused: unknown: no node " + std::to_string(id) + "\n"});
			return;
		}
		node->at_home([node, id, force, done = std::move(done)]() mutable {
			node->remove(id, force, [id, done = std::move(done)](rpc::DepartureAnswer a) {
				if (a.state != rpc::DepartureAnswer::State::retired) {
					done(departure_refused(a));
					return;
				}
				done({200, "node " + std::to_string(id) + " retired: its pin is revoked on every node\n"});
			});
		});
	}

	// A founder's first token, on the socket's thread: its schemas move into the root's records with schema writes
	// held (SchemaMoves::run, a task), then the port opens here. A token create while the move runs joins it; `then`
	// answers each, with why it was refused (empty: grown).
	void grow(std::function<void(const std::string&)> then) {
		growing.push_back(std::move(then));
		if (growing.size() > 1) {
			return;
		}
		auto* moves = schema_moves.load();
		if (moves == nullptr) {
			grown(nullptr, nullptr);
			return;
		}
		moves->run(move_schemas(*moves, cluster->shard_map()), [this, moves](std::exception_ptr failed) {
			control->post([this, moves, failed] { grown(moves, failed); });
		});
	}

	// On the socket's thread, the move ended: the port opens unless it failed; the hold ends either way.
	void grown(SchemaMoves* moves, std::exception_ptr failed) {
		if (!failed) {
			try {
				open_port();
			} catch (...) {
				failed = std::current_exception();
			}
		}
		std::string refused;
		if (failed) {
			try {
				std::rethrow_exception(failed);
			} catch (const std::exception& e) {
				refused = e.what();
			} catch (...) {
				refused = "the schemas did not move";
			}
		}
		if (moves != nullptr) {
			moves->release(!failed);
		}
		for (auto& then : std::exchange(growing, {})) {
			then(refused);
		}
	}

	// The closed node leads the root alone: with schema writes held, each recorded index's record takes the schema
	// its shards' metadata holds, at the stamp read; a step that fails throws, and the port stays closed. A delete is
	// not held: an index it tombstones or erases meanwhile is skipped, and a conflict reads the record again.
	static task::task<void> move_schemas(SchemaMoves& moves, const ShardMap& map) {
		if (!co_await moves.hold())
			throw std::runtime_error("a schema write in flight did not end; try again");
		const auto paths = co_await map.paths("", 0, unrequested);   // a closed node's own work: no request waits on it
		if (!paths)
			throw std::runtime_error("the root did not list its indexes to move their schemas");
		for (const auto& path : *paths) {
			if (!co_await move_schema(moves, map, path))
				throw std::runtime_error("the root did not take the schema of " + path);
		}
	}

	// One index's schema moved, or none to move (the same, deleted, or tombstoned); false when the root kept refusing.
	static task::task<bool> move_schema(SchemaMoves& moves, const ShardMap& map, const std::string& path) {
		for (int attempt = 0; attempt < 16; ++attempt) {
			const auto stamped = co_await map.stamped(path, unrequested.deadline());
			if (stamped.outcome == membership::RootRead::Outcome::absent)
				co_return true;   // deleted since the list: no schema to move
			if (stamped.outcome != membership::RootRead::Outcome::present)
				throw std::runtime_error("the root did not answer the record of " + path);
			if (tombstoned(stamped.record->attributes))
				co_return true;   // a delete's tombstone, which no schema replaces
			auto attributes = co_await moves.attributes(path);
			if (!attributes) {
				const auto again = co_await map.stamped(path, unrequested.deadline());
				if (again.outcome == membership::RootRead::Outcome::absent ||
					(again.outcome == membership::RootRead::Outcome::present && tombstoned(again.record->attributes)))
					co_return true;   // a delete took its shards meanwhile
				throw std::runtime_error("the schema of " + path + " could not be read to move it");
			}
			if (stamped.record->attributes == *attributes)
				co_return true;
			const auto a = co_await map.replace_attributes(path, stamped.stamp(), std::move(*attributes),
				unrequested.deadline());
			if (a.outcome == membership::AttributesAnswer::Outcome::applied)
				co_return true;
			if (a.outcome != membership::AttributesAnswer::Outcome::conflict)
				co_return false;
		}
		co_return false;
	}

	// A founder's first token opens its cluster port in place: the `open` marker is written once the port is bound, so
	// every start after opens it; a bind or a marker that fails leaves the node closed.
	void open_port() {
		cluster->listen([this] { replace_marker(); });
		closed = false;
		readable = Root::State::open;
		listening();
	}

	// Whether the root can be read here, one load: through the open node, at this node's own root (the closed node,
	// until unbind closes it), or unknown.
	Root root() const {
		const auto state = readable.load(std::memory_order_acquire);
		return {state, state == Root::State::unknown ? nullptr : cluster.get()};
	}

	// The root is read here no more: an open node's at quiesce, the closed node's own at unbind, before it closes.
	void unreadable(bool own) {
		if (own || !closed.load()) {
			readable = Root::State::unknown;
		}
		running = nullptr;
	}

	// The root's index records, through root(): the open node's shard map or the closed node's own.
	struct Records final : IndexRecords {
		Impl& i;
		explicit Records(Impl& impl) : i(impl) { }
		template <class T, class F> T at_node(T fallback, F f) {
			const auto root = i.root();
			return root.state != Root::State::unknown ? f(root.node->shard_map()) : fallback;
		}
		std::optional<std::vector<Founding>> record_index(const std::string& index, const WaitBound& bound) override {
			auto out = at_node(std::optional<std::vector<Founding>>{}, [&](ShardMap& m) { return m.record_index(index, bound); });
			if (out) {
				for (auto& f : *out) {
					f.cluster = i.identity.cluster;
				}
			}
			return out;
		}
		RecordRead read_index(const std::string& index, const WaitBound& bound) override {
			auto out = at_node(RecordRead{}, [&](ShardMap& m) { return m.read_index(index, bound); });
			for (auto& f : out.shards) {
				f.cluster = i.identity.cluster;
			}
			return out;
		}
		void place_index(std::string index, std::size_t shards, std::uint32_t rf, const WaitBound& bound,
						 std::function<void(Placement)> done) override {
			// Called on a request's path, maybe a loop: a node starting or stopped answers unknown (503) at once.
			if (i.root().state == Root::State::unknown) {
				unplaced(done);
				return;
			}
			// Resolved again on the home loop, which owns the directory. A node counts itself before its first
			// directory applies.
			asio::post(i.options.groups->io(0), [this, local = i.replicas.load(), index = std::move(index), shards, rf, bound, done = std::move(done)]() mutable {
				const auto root = i.root();
				if (root.state == Root::State::unknown) {
					unplaced(done);
					return;
				}
				Node* node = root.node;
				const auto nodes = std::max<std::size_t>(node->membership().directory().size(), 1);
				node->shard_map().place(std::move(index), shards, rf, nodes, local, bound, std::move(done));
			});
		}
		void unplaced(const std::function<void(Placement)>& done) const {
			done({Placement::Outcome::unknown, i.stopped.requested() ? "the cluster's node is stopping" : "the cluster's node is starting"});
		}
		std::optional<std::vector<std::string>> index_paths(const std::string& prefix, std::size_t limit, std::chrono::steady_clock::time_point deadline) override {
			return at_node(std::optional<std::vector<std::string>>{}, [&](ShardMap& m) { return m.index_paths(prefix, limit, deadline); });
		}
	};
	Records records{*this};
	std::atomic<ReplicaCalls*> replicas{nullptr};
	std::atomic<LocalWrites*> writes{nullptr};
	std::atomic<SearchParts*> searches{nullptr};
	std::atomic<std::uint64_t> shard_reads{0};  // Server::shards' reads of the shard map
	std::atomic<SchemaMoves*> schema_moves{nullptr};
	std::vector<std::function<void(const std::string&)>> growing;  // the socket's thread: the token creates a move answers

	// The open node for a request's path, or null: a closed cluster of one serves the request here, as its own root;
	// no node runs (starting, stopped).
	Node* serving() {
		const auto r = root();
		return r.state == Root::State::open ? r.node : nullptr;
	}

	void replace_marker() {
		const auto open = state / "open";
		std::ofstream out(open, std::ios::trunc);
		if (!out)
			throw std::runtime_error("cluster: cannot write " + open.string());
	}
};

Server::Server(ServerOptions o) : impl_(std::make_unique<Impl>()) {
	auto& i = *impl_;
	i.options = std::move(o);
	if (!i.options.groups)
		throw std::invalid_argument("cluster: no journal host for its groups");
	i.state = i.options.state;
	std::vector<PeerAddress> seeds;
	for (const auto& s : i.options.seeds)
		seeds.push_back(seed_address(s));
	auto waiting = [&i](const std::string& line) {
		if (i.options.stopping && i.options.stopping())
			throw std::runtime_error("cluster: stopped while joining");
		i.log(ServerOptions::Level::warning, line);
	};
	// A token join also asks the members multicast hears (D141); the listener closes before make_node binds the port.
	std::optional<JoinMulticast> multicast;
	if (i.options.multicast)
		multicast = JoinMulticast{multicast_options(), seed_service};
	auto resolved = resolve_identity(i.state, i.options.token, seeds, i.options.name, i.options.cluster, join_limit(i.options.join_limit),
									 waiting, i.options.rename, multicast);
	i.identity = std::move(resolved.identity);
	if (resolved.joined)
		i.options.name = std::move(resolved.name);
	std::filesystem::permissions(i.state, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace);
	if (resolved.founded)
		i.log(ServerOptions::Level::warning, "cluster: founded cluster " + hex(i.identity.cluster) +
												 " as a cluster of one; `xapiand token create` opens it to joins");
	else if (resolved.joined)
		i.log(ServerOptions::Level::notice, "cluster: joined cluster " + hex(i.identity.cluster) + " as node " + std::to_string(i.identity.node));
	const bool closed = i.identity.node == 1 && !std::filesystem::exists(i.state / "open");
	i.closed = closed;
	i.make_node(closed);
	if (closed && i.options.on_members)
		i.options.on_members({{i.identity.node, i.options.name, {}, true}});
	i.control = std::make_unique<ControlSocket>(i.state / "control.sock", [&i](ControlRequest r, std::function<void(ControlAnswer)> done) {
		i.route(std::move(r), std::move(done));
	}, ::geteuid());
}

Server::~Server() {
	try {
		stop();
	} catch (const std::exception&) {
	}
}

void Server::start() {
	auto& i = *impl_;
	if (i.started)
		return;
	i.started = true;
	i.start_node();
	i.control->start();
}

void Server::stop() {
	quiesce();
	unbind();
}

bool Server::quiesce(std::chrono::steady_clock::time_point deadline) {
	auto& i = *impl_;
	i.stopped.request(task::cancel_reason::shutdown);
	if (i.control)
		i.control->stop();  // no route runs after: the socket's thread is joined, so no token create opens the port
	i.unreadable(false);  // an open node's root reads answer unknown from here; the closed node's own root stays
	return !i.cluster || i.cluster->quiesce(deadline);
}

bool Server::unbind(std::chrono::steady_clock::time_point deadline) {
	if (!quiesce(deadline))
		return false;
	auto& i = *impl_;
	i.unreadable(true);  // the closed node's drain ended: its own root closes in Node::unbind, read no more
	return !i.cluster || i.cluster->unbind(deadline);
}

task::cancel_token Server::stopping() const noexcept { return impl_->stopped.token(); }

std::uint64_t Server::node() const noexcept { return impl_->identity.node; }
std::array<char, 16> Server::cluster() const noexcept { return impl_->identity.cluster; }

IndexRecords& Server::records() noexcept { return impl_->records; }
void Server::set_replicas(ReplicaCalls* calls) noexcept { impl_->replicas.store(calls); }
void Server::set_writes(LocalWrites* writes) noexcept { impl_->writes.store(writes); }
void Server::set_searches(SearchParts* parts) noexcept { impl_->searches.store(parts); }

task::task<Asked> Server::ask(NodeId node, rpc::Method method, std::string envelope, rpc::Clock::time_point deadline) {
	Node* serving = impl_->serving();
	if (serving == nullptr) {
		Asked asked;
		asked.failure.emplace();
		asked.failure->fault = rpc::Fault::not_connected;
		asked.failure->text = "no cluster node runs";
		co_return asked;
	}
	co_return co_await serving->ask(node, method, std::move(envelope), deadline);
}

bool Server::up(NodeId node) noexcept {
	Node* serving = impl_->serving();
	return serving == nullptr || serving->shard_map().up(node);
}
void Server::set_schema_moves(SchemaMoves* moves) noexcept { impl_->schema_moves.store(moves); }

task::task<IndexShards> Server::shards(std::string index, rpc::Clock::time_point deadline) {
	const auto root = impl_->root();
	if (root.state == Impl::Root::State::own)
		co_return IndexShards{IndexShards::Outcome::closed};
	if (root.state == Impl::Root::State::unknown)
		co_return IndexShards{};
	impl_->shard_reads.fetch_add(1, std::memory_order_relaxed);
	co_return co_await root.node->shards(std::move(index), deadline);
}

std::uint64_t Server::shard_reads() const noexcept { return impl_->shard_reads.load(std::memory_order_relaxed); }

task::task<std::optional<Routed>> Server::route(ShardReplicas shard, bool read, rpc::Relayed request, std::string body,
	rpc::Clock::time_point deadline) {
	Node* node = impl_->serving();
	if (node == nullptr)
		co_return std::nullopt;
	co_return co_await node->route(std::move(shard), read, std::move(request), std::move(body), deadline);
}

task::task<std::optional<Routed>> Server::route_stream(ShardReplicas shard, rpc::Relayed request, BodyReader& body,
	rpc::Clock::time_point deadline) {
	Node* node = impl_->serving();
	if (node == nullptr)
		co_return std::nullopt;
	co_return co_await node->route_stream(std::move(shard), std::move(request), body, deadline);
}

task::task<membership::RootRead> Server::record(std::string index, rpc::Clock::time_point deadline) {
	const auto root = impl_->root();
	if (root.state == Impl::Root::State::unknown)
		co_return membership::RootRead{};
	co_return co_await root.node->shard_map().stamped(std::move(index), deadline);
}

task::task<membership::AttributesAnswer> Server::replace_attributes(std::string index,
	strata::placement::namespace_stamp read, std::string attributes, rpc::Clock::time_point deadline) {
	const auto root = impl_->root();
	if (root.state == Impl::Root::State::unknown)
		co_return membership::AttributesAnswer{};
	co_return co_await root.node->shard_map().replace_attributes(std::move(index), read, std::move(attributes), deadline);
}

task::task<membership::RootRead> Server::read(std::string index, WaitBound bound) {
	const auto root = impl_->root();
	if (root.state == Impl::Root::State::unknown)
		co_return membership::RootRead{};
	co_return co_await root.node->shard_map().read(std::move(index), bound);
}

task::task<std::optional<std::vector<std::string>>> Server::tombstones(WaitBound bound) {
	const auto root = impl_->root();
	if (root.state == Impl::Root::State::unknown)
		co_return std::nullopt;
	auto& map = root.node->shard_map();
	co_return co_await map.tombstones(map.self(), bound);
}

std::uint64_t Server::root_asks() const noexcept {
	auto* node = impl_->running.load();
	return node ? node->shard_map().asked() : 0;
}

bool Server::closed() const noexcept { return impl_->closed.load(); }

std::uint16_t Server::port() const noexcept {
	auto* node = impl_->running.load();
	return node ? node->port() : 0;
}

std::array<std::uint64_t, rpc::RootChange::reasons> Server::cache_drops() const noexcept {
	auto* node = impl_->running.load();
	return node ? node->shard_map().drops() : std::array<std::uint64_t, rpc::RootChange::reasons>{};
}

int control_command(const std::string& state, const std::string& method, const std::string& target) {
	// The socket's path, relative to the state directory, fits sun_path wherever the data lives.
	if (::chdir(state.c_str()) != 0) {
		std::fputs(("no node's state directory at " + state + "\n").c_str(), stderr);
		return 1;
	}
	const auto a = control_call("control.sock", method, target);
	std::fputs(a.body.c_str(), a.status == 200 ? stdout : stderr);
	if (a.status == 0)
		std::fputs(("is xapiand running with -D at " + state.substr(0, state.rfind("/.xapiand")) + "?\n").c_str(), stderr);
	return a.status == 200 ? 0 : 1;
}

void erase_retired(const std::string& data, const std::string& state) {
	cluster::erase_retired(std::filesystem::path(data), std::filesystem::path(state));
}

} // namespace cluster
