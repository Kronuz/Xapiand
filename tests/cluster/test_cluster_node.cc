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

// The node as the server runs it (src/cluster/node.h, docs/mechanisms/cluster-membership.md) over
// loopback TLS, its certificates signed by the cluster CA. Node 1 holds the root group's records,
// a lone voter in a directory of its own.
//   multicast  three nodes with no --seed find each other by multicast announcements and form
//   forged     announcements of another cluster naming a genuine node, and of this cluster naming
//              a node of another CA, add no member; the second is dialed and refused (`tls`)
//   root       the root's records survive node 1's restart: the version and members it reopens
//              with are the ones it stopped with, and the cluster forms again without a write
//   standing   with the root leader stopped, nodes 2 and 3 judge themselves suspect, then down,
//              within 2 s; node 1 restarted, they are up again, and node 1 never left up
//   xapiand_cluster_test_server [case]
// The multicast cases exit 77 (skipped) where neither loopback nor the default interface carries
// multicast, and fail instead where CI or XAPIAND_MULTICAST_REQUIRE is set.

#include "cluster/node.h"
#include "hosts.h"
#include "test_harness.h"

#include <atomic>     // for std::atomic
#include <cstdlib>    // for std::getenv, std::exit
#include <cstring>    // for std::strcmp
#include <mutex>      // for std::mutex
#include <random>     // for std::random_device
#include <unistd.h>   // for getpid

#include <asio/ip/multicast.hpp>
#include <asio/ip/udp.hpp>

namespace {

using namespace cluster_test;
namespace membership = cluster::membership;
using membership::Liveness;

const std::string uri = "spiffe://c1/xapiand/node/";

Identity cluster_id(char c) {
	Identity id{};
	id.fill(c);
	return id;
}

std::string interface_;  // where announcements go: loopback, or "" the default interface
std::uint16_t group_port = 0;

bool required() { return std::getenv("CI") || std::getenv("XAPIAND_MULTICAST_REQUIRE"); }

SeedOptions multicast() {
	SeedOptions o;
	o.port = group_port;
	o.interface = interface_;
	o.ttl = 0;
	o.interval = 200ms;
	o.jitter = 100ms;
	o.burst_spacing = 50ms;
	o.expire = 2s;
	o.backoff = 200ms;
	o.backoff_max = 1s;
	return o;
}

// Picks loopback, else the default interface: the first where one Seeds hears another.
void choose_interface() {
	group_port = std::uint16_t(40000 + std::random_device{}() % 20000);
	std::string why;
	for (const char* candidate : {"127.0.0.1", ""}) {
		interface_ = candidate;
		Loop loop;
		loop.start();
		std::unique_ptr<Seeds> a, b;
		loop.at([&] {
			a = std::make_unique<Seeds>(loop.io.get_executor(), cluster_id('Q'), std::vector<SeedService>{{"probe", 1}}, std::set<std::string>{}, multicast());
			b = std::make_unique<Seeds>(loop.io.get_executor(), cluster_id('Q'), std::vector<SeedService>{}, std::set<std::string>{"probe"}, multicast());
			a->start();
			b->start();
		});
		const bool heard = until([&] { return loop.at([&] { return !b->seeds().empty(); }); }, 2s);
		why += std::string(why.empty() ? "" : "; ") + (*candidate ? candidate : "default") + ": " +
			   loop.at([&] { return !a->unavailable().empty() ? a->unavailable() : !b->unavailable().empty() ? b->unavailable() : std::string("nothing heard"); });
		loop.at([&] {
			a->stop();
			b->stop();
		});
		until([&] { return loop.at([&] { return a->drained() && b->drained(); }); }, 2s);
		loop.at([&] {
			a.reset();
			b.reset();
		});
		if (heard)
			return;
	}
	std::fprintf(stderr, "multicast unavailable on this host: %s%s\n", why.c_str(), required() ? " (required)" : "");
	std::exit(required() ? 1 : 77);
}

struct Member {
	std::unique_ptr<cluster::Node> node;
	std::mutex mutex;
	std::vector<std::pair<membership::Transition, steady::time_point>> standings;
	std::vector<membership::Refusal> refusals;

	void begin(cluster::NodeOptions o) {
		node = std::make_unique<cluster::Node>(std::move(o));
		node->on_standing = [this](const membership::Transition& t) {
			std::lock_guard hold(mutex);
			standings.emplace_back(t, steady::now());
		};
		node->on_refused = [this](const membership::Refusal& r) {
			std::lock_guard hold(mutex);
			refusals.push_back(r);
		};
		node->start();
	}
	std::size_t members() { return node->at_home([&] { return node->membership().directory().size(); }); }
	std::uint64_t version() { return node->at_home([&] { return node->membership().version(); }); }
	NodeId leader() { return node->at_home([&] { return node->membership().leader(); }); }
	Liveness standing() { return node->at_home([&] { return node->membership().standing(); }); }
	bool lists(NodeId n) { return node->at_home([&] { return node->membership().directory().count(n) == 1; }); }
	bool refused(const std::string& reason) {
		std::lock_guard hold(mutex);
		for (const auto& r : refusals)
			if (r.reason == reason)
				return true;
		return false;
	}
	// The time of this node's first standing transition to `to` after `since`, if any.
	std::optional<steady::time_point> became(Liveness to, steady::time_point since) {
		std::lock_guard hold(mutex);
		for (const auto& [t, at] : standings)
			if (t.to == to && at >= since)
				return at;
		return std::nullopt;
	}
};

struct Cluster {
	std::filesystem::path dir = std::filesystem::current_path() / ("test_server." + std::to_string(::getpid()));
	Certificates certs{dir / "tls", 5, uri};
	Member nodes[3];
	std::uint16_t port1 = 0;
	bool by_multicast;

	explicit Cluster(bool multicast_) : by_multicast(multicast_) {
		for (NodeId n = 1; n <= 3; ++n)
			start(n);
	}
	cluster::NodeOptions options(NodeId n) {
		cluster::NodeOptions o;
		o.node = n;
		o.cluster = cluster_id('X');
		o.tls = certs.context("node" + std::to_string(n));
		o.name = "node" + std::to_string(n);
		o.http = "127.0.0.1:" + std::to_string(8880 + n);
		o.dial = 1s;
		o.boot = 1000 + n;
		if (n == 1) {
			o.root = dir / "root";
			o.port = port1;
		} else if (!by_multicast) {
			o.seeds = {{"127.0.0.1", port1}};
		}
		if (by_multicast)
			o.multicast = multicast();
		return o;
	}
	void start(NodeId n) {
		nodes[n - 1].begin(options(n));
		if (n == 1)
			port1 = nodes[0].node->port();
	}
	void stop(NodeId n) { nodes[n - 1].node.reset(); }
	Member& operator[](NodeId n) { return nodes[n - 1]; }
	bool formed(std::uint64_t version = 0) {
		for (auto& m : nodes)
			if (m.members() != 3 || m.leader() != 1 || (version && m.version() != version))
				return false;
		return true;
	}
	~Cluster() {
		for (auto& m : nodes)
			m.node.reset();
		std::error_code ignored;
		std::filesystem::remove_all(dir, ignored);
	}
};

void test_multicast() {
	choose_interface();
	Cluster c(true);
	CHECK(until([&] { return c.formed(); }, 10s));
	for (NodeId n = 1; n <= 3; ++n) {
		CHECK_EQ(c[n].members(), 3u);
		CHECK_EQ(c[n].leader(), 1u);
		for (NodeId m = 1; m <= 3; ++m)
			CHECK(c[n].lists(m));
		const auto heard = c[n].node->at_home([&] { return c[n].node->seeds()->stats().received; });
		CHECK(heard > 0);
	}
	std::printf("multicast: formed at version %llu\n", static_cast<unsigned long long>(c[1].version()));
}

// Sends `a` to the group every 50 ms for `span`.
void announce(const Announcement& a, std::chrono::milliseconds span) {
	asio::io_context io;
	asio::ip::udp::socket socket(io, asio::ip::udp::v4());
	if (!interface_.empty())
		socket.set_option(asio::ip::multicast::outbound_interface(asio::ip::make_address_v4(interface_)));
	socket.set_option(asio::ip::multicast::hops(0));
	socket.set_option(asio::ip::multicast::enable_loopback(true));
	const asio::ip::udp::endpoint to(asio::ip::make_address("239.192.168.1"), group_port);
	const auto bytes = encode_announcement(a);
	for (auto end = steady::now() + span; steady::now() < end; std::this_thread::sleep_for(50ms))
		socket.send_to(asio::buffer(bytes), to);
}

void test_forged() {
	choose_interface();
	Cluster c(true);
	CHECK(until([&] { return c.formed(); }, 10s));
	const auto version = c[1].version();
	// Node 4: a genuine certificate of this cluster's CA; node 5: another CA's.
	Host genuine(4), rogue(5);
	genuine.open_alone(c.certs, "node4", cluster_id('X'));
	rogue.open_alone(c.certs, "rogue", cluster_id('X'));
	genuine.start();
	rogue.start();
	std::thread other([&] { announce({cluster_id('O'), cluster_id('1'), {{cluster::seed_service, genuine.port()}}}, 3s); });
	std::thread impostor([&] { announce({cluster_id('X'), cluster_id('2'), {{cluster::seed_service, rogue.port()}}}, 3s); });
	other.join();
	impostor.join();
	std::this_thread::sleep_for(500ms);
	bool refused = false;  // another CA's certificate fails the handshake's chain check, or the pins
	std::uint64_t other_cluster = 0;
	for (NodeId n = 1; n <= 3; ++n) {
		CHECK_EQ(c[n].members(), 3u);
		CHECK(!c[n].lists(4));
		CHECK(!c[n].lists(5));
		CHECK_EQ(c[n].version(), version);
		refused = refused || c[n].refused("tls") || c[n].refused("unpinned");
		other_cluster += c[n].node->at_home([&] { return c[n].node->seeds()->stats().cluster; });
	}
	CHECK(refused);
	CHECK(other_cluster > 0);
	std::printf("forged: %llu other-cluster announcements dropped\n", static_cast<unsigned long long>(other_cluster));
}

void test_root() {
	Cluster c(false);
	CHECK(until([&] { return c.formed(3); }, 5s));
	const auto directory = c[1].node->at_home([&] { return c[1].node->membership().directory(); });
	c.stop(1);
	c.start(1);
	// What the records held at the stop, read back by the reopen before any keepalive.
	const auto [version, members] = c[1].node->at_home([&] {
		auto* root = c[1].node->root();
		return std::pair{root->version(), root->members().size()};
	});
	CHECK_EQ(version, 3u);
	CHECK_EQ(members, 3u);
	CHECK(until([&] { return c.formed(3); }, 5s));
	CHECK(c[1].node->at_home([&] { return c[1].node->membership().directory(); }) == directory);
	std::this_thread::sleep_for(1s);
	for (NodeId n = 1; n <= 3; ++n)
		CHECK_EQ(c[n].version(), 3u);  // no record rewritten
}

void test_standing() {
	Cluster c(false);
	CHECK(until([&] { return c.formed(3); }, 5s));
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(c[n].standing() == Liveness::up);
	const auto stopped = steady::now();
	c.stop(1);
	for (NodeId n = 2; n <= 3; ++n) {
		CHECK(until([&] { return c[n].became(Liveness::down, stopped).has_value(); }, 3s));
		const auto suspect = c[n].became(Liveness::suspect, stopped), down = c[n].became(Liveness::down, stopped);
		CHECK(suspect && down && *suspect <= *down);
		CHECK(down && *down - stopped <= 2s);
		if (down)
			std::printf("standing: node %llu down %lld ms after the root leader stopped\n", static_cast<unsigned long long>(n),
						static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(*down - stopped).count()));
	}
	// Only the root leader's answer keeps a node up: nodes 2 and 3 turn to each other once node 1
	// misses, and answers naming no live leader never bring either back up while node 1 is stopped.
	const auto held = steady::now();
	std::this_thread::sleep_for(3s);
	for (NodeId n = 2; n <= 3; ++n) {
		CHECK(!c[n].became(Liveness::up, held));
		CHECK(!c[n].became(Liveness::suspect, held));
		CHECK(c[n].standing() == Liveness::down);
	}
	const auto restarted = steady::now();
	c.start(1);
	for (NodeId n = 2; n <= 3; ++n)
		CHECK(until([&] { return c[n].became(Liveness::up, restarted).has_value(); }, 5s));
	CHECK(c[1].standing() == Liveness::up);
	CHECK(!c[1].became(Liveness::suspect, restarted));
}

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"multicast", test_multicast}, {"forged", test_forged}, {"root", test_root}, {"standing", test_standing}};
	for (const auto& c : cases) {
		if (argc > 1 && std::strcmp(argv[1], c.name) != 0)
			continue;
		std::printf("%s\n", c.name);
		c.run();
	}
	if (testh::failures) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
