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

// Hosts over loopback TLS for the cluster tests: a CA and node certificates made in process
// (ECDSA P-256), each host's loops on their own threads, its transport pinned to every node.

#pragma once

#include <chrono>                                    // for std::chrono
#include <cstdio>                                    // for std::fprintf
#include <filesystem>                                // for std::filesystem
#include <future>                                    // for std::packaged_task
#include <map>                                       // for std::map
#include <memory>                                    // for std::unique_ptr
#include <stdexcept>                                 // for std::runtime_error
#include <string>                                    // for std::string
#include <thread>                                    // for std::thread
#include <utility>                                   // for std::pair
#include <vector>                                    // for std::vector

#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <consensus/transport/host_transport.h>
#include "cluster/membership_liveness.h"  // for cluster::membership::Timing
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

namespace cluster_test {

using namespace kronuz::consensus::transport;
using kronuz::consensus::Identity;
using kronuz::consensus::Member;
using kronuz::consensus::MemberRole;
using kronuz::consensus::NodeId;
using namespace std::chrono_literals;
using steady = std::chrono::steady_clock;

// Certificates in `dir`: ca.pem, and nodeN.pem with nodeN.key for each node; rogue-ca signs
// rogue.pem, which no host pins.
class Certificates {
  public:
	// With `uri`, each node's certificate names `URI:<uri><n>` (the cluster CA policy's prefix).
	Certificates(std::filesystem::path dir, NodeId nodes, std::string uri = {})
		: dir_(std::move(dir)), ca_key_(key()), ca_(make(ca_key_.get(), nullptr, ca_key_.get(), "Xapiand-Test-CA", true, {})),
		  rogue_ca_key_(key()), rogue_ca_(make(rogue_ca_key_.get(), nullptr, rogue_ca_key_.get(), "Rogue-CA", true, {})) {
		std::filesystem::create_directories(dir_);
		write(ca_.get(), nullptr, "ca");
		for (NodeId n = 1; n <= nodes; ++n)
			issue("node" + std::to_string(n), uri.empty() ? std::string() : uri + std::to_string(n));
		issue("rogue", {}, true);
	}
	// One more leaf, `name`.pem and `name`.key, naming `uri` when given: signed by the CA, or with
	// `rogue` by a CA no host trusts.
	void issue(const std::string& name, const std::string& uri, bool rogue = false) {
		auto k = key();
		auto leaf = rogue ? make(k.get(), rogue_ca_.get(), rogue_ca_key_.get(), name, false, uri)
						  : make(k.get(), ca_.get(), ca_key_.get(), name, false, uri);
		write(leaf.get(), k.get(), name);
	}
	std::filesystem::path path(const std::string& name) const { return dir_ / name; }
	Fingerprint pin(const std::string& name) const {
		std::unique_ptr<BIO, decltype(&BIO_free)> in(BIO_new_file(path(name + ".pem").c_str(), "r"), BIO_free);
		std::unique_ptr<X509, decltype(&X509_free)> leaf(PEM_read_bio_X509(in.get(), nullptr, nullptr, nullptr), X509_free);
		if (!leaf)
			throw std::runtime_error("certificates: cannot read " + name);
		return key_pin(leaf.get());
	}
	std::shared_ptr<asio::ssl::context> context(const std::string& name) const {
		auto c = std::make_shared<asio::ssl::context>(asio::ssl::context::tls);
		reactor::tls::configure(*c, {path(name + ".pem").string(), path(name + ".key").string(), path("ca.pem").string()},
								reactor::tls::Role::Peer);
		return c;
	}

  private:
	using Key = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
	using Cert = std::unique_ptr<X509, decltype(&X509_free)>;
	static Key key() {
		Key k(EVP_EC_gen("P-256"), EVP_PKEY_free);
		if (!k)
			throw std::runtime_error("certificates: key");
		return k;
	}
	static void extension(X509* cert, X509* issuer, int nid, const char* value) {
		X509V3_CTX ctx;
		X509V3_set_ctx(&ctx, issuer ? issuer : cert, cert, nullptr, nullptr, 0);
		X509_EXTENSION* ext = X509V3_EXT_conf_nid(nullptr, &ctx, nid, value);
		if (!ext || !X509_add_ext(cert, ext, -1))
			throw std::runtime_error("certificates: extension");
		X509_EXTENSION_free(ext);
	}
	Cert make(EVP_PKEY* key, X509* issuer, EVP_PKEY* issuer_key, const std::string& cn, bool ca, const std::string& uri) {
		Cert owned(X509_new(), X509_free);
		X509* cert = owned.get();
		X509_set_version(cert, 2);
		ASN1_INTEGER_set(X509_get_serialNumber(cert), ++serial_);
		X509_gmtime_adj(X509_getm_notBefore(cert), -3600);
		X509_gmtime_adj(X509_getm_notAfter(cert), 86400);
		X509_set_pubkey(cert, key);
		std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> name(X509_NAME_new(), X509_NAME_free);
		X509_NAME_add_entry_by_txt(name.get(), "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char*>(cn.c_str()), -1, -1, 0);
		X509_set_subject_name(cert, name.get());
		X509_set_issuer_name(cert, issuer ? X509_get_subject_name(issuer) : name.get());
		extension(cert, issuer, NID_subject_key_identifier, "hash");
		if (ca) {
			extension(cert, issuer, NID_basic_constraints, "critical,CA:TRUE");
			extension(cert, issuer, NID_key_usage, "critical,keyCertSign,cRLSign");
		} else {
			extension(cert, issuer, NID_basic_constraints, "critical,CA:FALSE");
			extension(cert, issuer, NID_key_usage, "critical,digitalSignature");
			extension(cert, issuer, NID_ext_key_usage, "serverAuth,clientAuth");
			extension(cert, issuer, NID_subject_alt_name, ("DNS:localhost" + (uri.empty() ? std::string() : ",URI:" + uri)).c_str());
			extension(cert, issuer, NID_authority_key_identifier, "keyid");
		}
		if (!X509_sign(cert, issuer_key, EVP_sha256()))
			throw std::runtime_error("certificates: sign");
		return owned;
	}
	void write(X509* cert, EVP_PKEY* key, const std::string& name) {
		std::unique_ptr<BIO, decltype(&BIO_free)> out(BIO_new_file(path(name + ".pem").c_str(), "w"), BIO_free);
		PEM_write_bio_X509(out.get(), cert);
		if (key) {
			std::unique_ptr<BIO, decltype(&BIO_free)> k(BIO_new_file(path(name + ".key").c_str(), "w"), BIO_free);
			PEM_write_bio_PrivateKey(k.get(), key, nullptr, nullptr, 0, nullptr, nullptr);
			std::filesystem::permissions(path(name + ".key"), std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
		}
	}
	std::filesystem::path dir_;
	long serial_ = 0;
	Key ca_key_;
	Cert ca_;
	Key rogue_ca_key_;
	Cert rogue_ca_;
};

struct Loop {
	asio::io_context io;
	task::asio_scheduler scheduler{io.get_executor()};
	asio::executor_work_guard<asio::io_context::executor_type> work = asio::make_work_guard(io);
	std::thread thread;
	void start() {
		thread = std::thread([this] { io.run(); });
	}
	void join() {
		work.reset();
		io.stop();
		if (thread.joinable())
			thread.join();
	}
	template <class F> auto at(F f) -> decltype(f()) {
		std::packaged_task<decltype(f())()> call(std::move(f));
		auto result = call.get_future();
		asio::post(io, [&call] { call(); });
		return result.get();
	}
	~Loop() { join(); }
};

// One node: its loops, acceptor and transport. open(), then the caller installs handlers, then start().
// `loops` are the transport's in its order: L group loops, then one bulk loop.
struct Host {
	NodeId node;
	std::uint32_t groups;
	std::vector<std::unique_ptr<Loop>> loops;
	asio::ip::tcp::acceptor acceptor;
	std::unique_ptr<HostTransport> transport;
	std::shared_ptr<asio::ssl::context> tls;
	bool running = false;
	Host(NodeId n, std::uint32_t L = 1) : node(n), groups(L), loops(make(L + 1)), acceptor(loops[0]->io, {asio::ip::address_v4::loopback(), 0}) {}
	static std::vector<std::unique_ptr<Loop>> make(std::uint32_t L) {
		std::vector<std::unique_ptr<Loop>> loops;
		for (std::uint32_t k = 0; k != L; ++k)
			loops.push_back(std::make_unique<Loop>());
		return loops;
	}
	std::uint16_t port() const { return acceptor.local_endpoint().port(); }
	std::vector<asio::any_io_executor> executors() const {
		std::vector<asio::any_io_executor> r;
		for (auto& l : loops)
			r.push_back(l->io.get_executor());
		return r;
	}
	void open(const Certificates& certs, NodeId nodes, const std::map<NodeId, PeerAddress>& addresses) {
		auto tls = certs.context("node" + std::to_string(node));
		std::map<NodeId, Fingerprint> pins;
		for (NodeId n = 1; n <= nodes; ++n)
			pins[n] = certs.pin("node" + std::to_string(n));
		HostTransportOptions options;
		options.member_of = [](GroupId, NodeId) -> std::optional<Member> { return std::nullopt; };
		options.open_of = [](GroupId) {  // no group is stored: required, never sent
			GroupOpen o;
			o.cluster.fill('X');
			o.group.fill('G');
			o.epoch.fill('E');
			return o;
		};
		auto [at, bulk] = host_loops();
		Identity cluster{};
		cluster.fill('X');
		transport = std::make_unique<HostTransport>(at, bulk, tls, NodePins(node, pins, tls->native_handle()), cluster, addresses, options);
	}
	// The cluster CA policy alone: this node knows only its own pin and no address (membership's).
	NodePins open_alone(const Certificates& certs, const std::string& name, Identity cluster, HostTransportOptions options = {}) {
		tls = certs.context(name);
		NodePins pins(node, {{node, certs.pin(name)}}, tls->native_handle());
		options.member_of = [](GroupId, NodeId) -> std::optional<Member> { return std::nullopt; };
		options.open_of = [](GroupId) {
			GroupOpen o;
			o.cluster.fill('X');
			o.group.fill('G');
			o.epoch.fill('E');
			return o;
		};
		auto [at, bulk] = host_loops();
		transport = std::make_unique<HostTransport>(at, bulk, tls, pins, cluster, std::map<NodeId, PeerAddress>{}, options);
		return pins;
	}
	// The group loops and the bulk loop, as the transport takes them.
	std::pair<std::vector<HostLoop>, std::vector<HostLoop>> host_loops() const {
		std::pair<std::vector<HostLoop>, std::vector<HostLoop>> r;
		for (std::uint32_t k = 0; k != loops.size(); ++k)
			(k < groups ? r.first : r.second).push_back({loops[k]->io.get_executor(), task::scheduler_ref::of(loops[k]->scheduler)});
		return r;
	}
	void start() {
		transport->serve(acceptor);
		for (auto& l : loops)
			l->start();
		running = true;
	}
	// Runs f on the loop of calls to and from node `peer` (its Bulk connection's) and waits for it.
	template <class F> auto at(NodeId peer, F f) { return loops[transport->bulk_loop_of_node(peer)]->at(std::move(f)); }
	void stop() {
		if (!running)
			return;
		transport->stop();
		for (std::uint32_t k = 0; k != loops.size(); ++k)
			for (int i = 0; !loops[k]->at([&] { return transport->drained(k); }); ++i) {
				if (i > 2000)
					throw std::runtime_error("host: transport did not drain");
				std::this_thread::sleep_for(5ms);
			}
		for (auto& l : loops)
			l->join();
		running = false;
	}
	~Host() {
		try {
			stop();
		} catch (const std::exception& e) {
			std::fprintf(stderr, "host %llu: %s\n", static_cast<unsigned long long>(node), e.what());
		}
	}
};

inline std::map<NodeId, PeerAddress> addresses(std::initializer_list<const Host*> hosts) {
	std::map<NodeId, PeerAddress> r;
	for (auto* h : hosts)
		r[h->node] = {"127.0.0.1", h->port()};
	return r;
}

template <class P> bool until(P done, std::chrono::milliseconds limit) {
	const auto start = steady::now();
	while (!done()) {
		if (steady::now() - start > limit)
			return false;
		std::this_thread::sleep_for(2ms);
	}
	return true;
}

// Each until's limit, derived from the design's constants. An until is a deadline, not a timing
// assertion: a limit below its mechanism's worst case fails under load, a larger one only slows a
// failure. `kept` holds a former limit already above its derived worst case: no limit is lowered.
namespace bounds {
using ms = std::chrono::milliseconds;
constexpr ms kept(ms derived, ms former) { return derived > former ? derived : former; }

// The design's constants.
inline constexpr ms interval = std::chrono::duration_cast<ms>(cluster::membership::Timing{}.interval);  // the keepalive tick
inline constexpr unsigned down_after = cluster::membership::Timing{}.down_after;  // silent intervals before `down`
inline constexpr ms duplicate_window = std::chrono::duration_cast<ms>(cluster::membership::Timing{}.duplicate_window);  // M7
inline constexpr ms sweep = 250ms;     // membership::Options::sweep: the root leader's liveness sweep
inline constexpr ms dial = 1s;         // every test node's Options::dial: a seed's connect, a directory fetch's deadline
inline constexpr ms election = 500ms;  // the root group's longest election timeout (membership_root.cc, 250-500 ms)
inline constexpr ms probe = 1s;        // NodeOptions::probe: an unreachable node's ping period and deadline
inline constexpr ms join_idle = 10s;   // JoinService: an idle slot is freed this long after its accept
inline constexpr ms announce = 300ms;  // the tests' SeedOptions: an announcement interval plus its jitter

// Membership: one keepalive is the next tick and its answer within its deadline (one interval); a failed
// one is retried at the following tick, over a fresh connection within a dial.
inline constexpr ms exchange = 2 * interval;
inline constexpr ms retried_exchange = 3 * interval + dial;
inline constexpr ms membership_change = retried_exchange;  // the leader's tick, a member's keepalive and fetch, one retried
inline constexpr ms leader_change = retried_exchange;      // the leader a root names, in a member's keepalive answer, one retried
inline constexpr ms step_down = kept(interval, 2s);        // the root's node leaves or takes the lead at its next tick
inline constexpr ms formation = kept(dial + exchange + membership_change, 5s);  // a seed's dial, the keepalive recording it, the last record everywhere
inline constexpr ms refusals = kept(2 * (2 * interval + dial), 5s);  // two seed dials refused, a seed dialed every other tick
inline constexpr ms first_keepalives = kept(dial + 2 * interval, 5s);  // a seed's dial, then two ticks' keepalives
inline constexpr ms admission_asked = kept(retried_exchange, 3s);  // a new leader asked at the boot's next keepalive, one retried
inline constexpr ms admission = kept(duplicate_window + retried_exchange, 8s);  // a `duplicate` window waited out, then the retry
inline constexpr ms record_change = kept(retried_exchange, 3s);  // a committed record or epoch, at each member's next keepalive, one retried

// Liveness, measured from a kill: the last keepalive was sent at most one interval before it and is heard
// up to its deadline after; `down` follows down_after silent intervals, judged at the next sweep.
inline constexpr ms down_earliest = (down_after - 1) * interval;
inline constexpr ms down_latest = (down_after + 1) * interval + sweep;
inline constexpr ms down = kept(down_latest, 3s);
inline constexpr ms reachable_again = kept(2 * probe + dial, 5s);  // the next probe, its ping within its deadline, a reconnect

// The root group: an election (a split vote retried), then the replicas' next tick.
inline constexpr ms root_election = kept(2 * election + exchange, 5s);
inline constexpr ms root_formation = kept(election + formation, 5s);  // the root's first election, then the formation
inline constexpr ms seeded_formation = kept(root_formation + dial + exchange, 10s);  // an announcement or a refused seed redialed first
inline constexpr ms quorum_change = kept(election + retried_exchange, 5s);  // a commit after a voter stops: its election if it led
// The leader's repair pass takes one step an interval, each a commit reaching the members: growing to
// three voters is four steps (two learners added, two promoted), shrinking two (removed, recorded).
inline constexpr ms root_growth = kept(root_formation + 4 * (interval + retried_exchange), 20s);
inline constexpr ms root_shrink = kept(2 * (interval + retried_exchange), 10s);
inline constexpr ms replica_drop = kept(interval + retried_exchange, 10s);  // a removed member's replica closed and deleted
inline constexpr ms token_issue = kept(root_election + exchange, 5s);  // a token committed at the root's leader

// Transport and joins.
inline constexpr ms multicast_heard = kept(2 * announce, 2s);  // two announcement periods
inline constexpr ms join_accept = kept(dial, 2s);              // a joiner's connect and handshake
inline constexpr ms join_settle = kept(dial + exchange, 5s);   // the joiners' slots served or closed
inline constexpr ms join_freed = kept(join_idle + dial, 13s);  // idle slots freed after join_idle, their joiners closed
// A stopped component's or a cancelled call's handlers run out on their loops: no design wait.
inline constexpr ms loop_drain = 2s;
inline constexpr ms stream_bytes = 5s;  // 64 KiB of a stream over loopback: no design wait
} // namespace bounds

} // namespace cluster_test
