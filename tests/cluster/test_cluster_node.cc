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
//   ports      the ports the test binds are below the ephemeral range, handed out once, reserved host-wide
//   crossed    nodes 2 and 3, each seeded with the other first and node 1 second, find each other
//              while node 1 is down: neither knows a leader, so both go back to their seeds, and
//              the three form once node 1 starts
//   standing   with the root leader stopped, nodes 2 and 3 judge themselves suspect, then down,
//              within 2 s; node 1 restarted, they are up again, and node 1 never left up
//   placement  nodes without the root read the index records the root holds, through the
//              placement RPC and their cache: equal after a create from any node, a record
//              replaced at the root, a join, a leave and the root's restart
//   departure_voters  M6's concurrent-leave guard at a root of three voters: 20 rounds of 5 leaves
//              issued together at the leader, 8 active nodes at rf 6; each round exactly 2 pass
//   joincap    the join pool (M4, A14): 8 joiners from one address and the 9th refused, none
//              evicted; 64 at once and the 65th refused; an address past 10 a second delayed;
//              idle slots freed 10 s after their accept
//   close_home_late  a root close whose home step is still queued at its deadline is left: the group
//              stays whole on its loop once the step runs (RootRecords::close)
//   close_loop_late  a root close whose group close is still queued on its loop at its deadline is left:
//              the group stays whole on its loop once the close runs (RootRecords::close)
//   closed_unbind  a closed node's quiesce past its deadline keeps its own root, which unbind then closes
//   xapiand_cluster_test_server [case]
// The multicast cases exit 77 (skipped) where neither loopback nor the default interface carries
// multicast, and fail instead where CI or XAPIAND_MULTICAST_REQUIRE is set.

#include "cluster/control.h"
#include "completion/posix.h"  // for kronuz::journal::PosixIO
#include "crc32c/crc32c.hh"     // for kronuz::crc32c::crc32c
#include "cluster/identity.h"
#include "cluster/membership_root.h"  // for membership::held_read
#include "cluster/node.h"
#include "bounds.h"   // for cluster::testing::Bounds
#include "cluster/stored_groups.h"
#include "hosts.h"
#include "test_harness.h"

#ifdef __APPLE__
#include <malloc/malloc.h>  // for malloc_size
#else
#include <malloc.h>  // for malloc_usable_size
#endif
#include <algorithm>  // for std::reverse
#include <atomic>     // for std::atomic
#include <climits>    // for PATH_MAX
#include <condition_variable>  // for std::condition_variable
#include <cmath>      // for std::floor
#include <cerrno>     // for errno
#include <set>        // for std::set
#include <cstdlib>    // for std::getenv, std::exit, std::malloc, std::free
#include <cstring>    // for std::strcmp
#include <fstream>    // for std::ifstream, std::ofstream
#include <future>     // for std::promise
#include <iterator>   // for std::istreambuf_iterator
#include <map>        // for std::map
#include <mutex>      // for std::mutex
#include <new>        // for std::align_val_t, std::nothrow_t, std::bad_alloc
#include <random>     // for std::random_device, std::mt19937
#include <system_error>  // for std::system_error
#include <fcntl.h>     // for fcntl, F_GETPATH
#include <sys/stat.h>  // for stat
#include <sys/wait.h>  // for waitpid
#include <unistd.h>   // for getpid, geteuid, fork, readlink

#include <arpa/inet.h>   // for inet_pton
#include <netinet/in.h>  // for sockaddr_in
#include <poll.h>        // for poll
#include <sys/socket.h>  // for socket, connect
#ifndef __linux__
#include <sys/sysctl.h>  // for sysctlbyname
#endif

#include <asio/ip/multicast.hpp>
#include <asio/ip/udp.hpp>
#include <asio/post.hpp>

// The net bytes a thread allocates while its `counting` is set (T12: keep's own, on the group loops; the
// process's heap would count every other thread's allocations too). The whole family is replaced, so every
// block pairs with the free that releases it.
namespace {
thread_local bool counting = false;
std::atomic<std::int64_t> counted{0};
std::int64_t usable(void* p) noexcept {
#ifdef __APPLE__
	return std::int64_t(malloc_size(p));
#else
	return std::int64_t(malloc_usable_size(p));
#endif
}
void* allocated(void* p) noexcept {
	if (p != nullptr && counting) {
		counted += usable(p);
	}
	return p;
}
void* alloc(std::size_t size) noexcept { return allocated(std::malloc(size != 0 ? size : 1)); }
void* alloc_aligned(std::size_t size, std::size_t align) noexcept {
	void* p = nullptr;
	return ::posix_memalign(&p, align < sizeof(void*) ? sizeof(void*) : align, size != 0 ? size : 1) == 0 ? allocated(p) : nullptr;
}
void* alloc_or_throw(void* p) {
	if (p == nullptr) {
		throw std::bad_alloc();
	}
	return p;
}
void release(void* p) noexcept {
	if (p != nullptr && counting) {
		counted -= usable(p);
	}
	std::free(p);
}
}  // namespace

void* operator new(std::size_t size) { return alloc_or_throw(alloc(size)); }
void* operator new[](std::size_t size) { return alloc_or_throw(alloc(size)); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept { return alloc(size); }
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept { return alloc(size); }
void* operator new(std::size_t size, std::align_val_t a) { return alloc_or_throw(alloc_aligned(size, static_cast<std::size_t>(a))); }
void* operator new[](std::size_t size, std::align_val_t a) { return alloc_or_throw(alloc_aligned(size, static_cast<std::size_t>(a))); }
void* operator new(std::size_t size, std::align_val_t a, const std::nothrow_t&) noexcept { return alloc_aligned(size, static_cast<std::size_t>(a)); }
void* operator new[](std::size_t size, std::align_val_t a, const std::nothrow_t&) noexcept { return alloc_aligned(size, static_cast<std::size_t>(a)); }
void operator delete(void* p) noexcept { release(p); }
void operator delete[](void* p) noexcept { release(p); }
void operator delete(void* p, std::size_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t) noexcept { release(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { release(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { release(p); }
void operator delete(void* p, std::align_val_t) noexcept { release(p); }
void operator delete[](void* p, std::align_val_t) noexcept { release(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { release(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { release(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { release(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { release(p); }

namespace {

using namespace cluster_test;
namespace membership = cluster::membership;
namespace rpc = cluster::rpc;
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
		const bool heard = until([&] { return loop.at([&] { return !b->seeds().empty(); }); }, bounds::multicast_heard);
		why += std::string(why.empty() ? "" : "; ") + (*candidate ? candidate : "default") + ": " +
			   loop.at([&] { return !a->unavailable().empty() ? a->unavailable() : !b->unavailable().empty() ? b->unavailable() : std::string("nothing heard"); });
		loop.at([&] {
			a->stop();
			b->stop();
		});
		until([&] { return loop.at([&] { return a->drained() && b->drained(); }); }, bounds::loop_drain);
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
	std::unique_ptr<cluster::Groups> groups;  // the process's journal host: it outlives the node
	std::unique_ptr<cluster::Node> node;
	std::mutex mutex;
	std::vector<std::pair<membership::Transition, steady::time_point>> standings;
	std::vector<membership::Refusal> refusals;

	// A process start: its journal host (none for an empty `journal`), then its node.
	void begin(cluster::NodeOptions o, const std::filesystem::path& journal = {}) {
		end();
		groups = std::make_unique<cluster::Groups>(journal);
		node = std::make_unique<cluster::Node>(*groups, std::move(o));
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
	// A process stop.
	void end() {
		node.reset();
		groups.reset();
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

// The lowest port the kernel gives a bind to port 0 or a connect.
std::uint16_t ephemeral_first() {
#ifdef __linux__
	unsigned first = 0;
	if (std::ifstream range("/proc/sys/net/ipv4/ip_local_port_range"); range >> first)
		return static_cast<std::uint16_t>(first);
#else
	int first = 0;
	std::size_t size = sizeof first;
	if (::sysctlbyname("net.inet.ip.portrange.first", &first, &size, nullptr, 0) == 0)
		return static_cast<std::uint16_t>(first);
#endif
	return 32768;
}

// Whether this process now holds `port` against every other harness process on the host: the port's byte of the
// lock file the Python harness shares (test_cluster_process.py reserve()), locked until this process ends.
bool reserve(std::uint16_t port) {
	static const int fd = [] {
		constexpr const char* path = "/tmp/xapiand-test-ports.lock";  // the host's ports are one space: never $TMPDIR
		for (;;) {
			if (const int f = ::open(path, O_RDWR | O_CLOEXEC); f >= 0 || errno != ENOENT)
				return f;
			if (const int f = ::open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0666); f >= 0) {
				::fchmod(f, 0666);  // past the umask, for a harness of another user
				return f;
			} else if (errno != EEXIST) {
				return f;
			}
		}
	}();
	if (fd < 0)
		throw std::system_error(errno, std::generic_category(), "the test ports' lock file");
	struct flock byte {};
	byte.l_type = F_WRLCK;
	byte.l_whence = SEEK_SET;
	byte.l_start = port;
	byte.l_len = 1;
	if (::fcntl(fd, F_SETLK, &byte) == 0)
		return true;
	if (errno == EACCES || errno == EAGAIN)
		return false;
	throw std::system_error(errno, std::generic_category(), "the test ports' lock");
}

// A loopback port for a node to bind, now or at a restart (docs/dev/flakes.md, "A port the test picks"): below the
// ephemeral range, so no port-0 bind or connect on the host takes it, free now, never handed out twice here, and
// reserved against every other harness process while this one lives.
std::uint16_t free_port() {
	static std::set<std::uint16_t> handed;
	static std::mt19937 random{std::random_device{}()};
	constexpr std::uint16_t from = 20000;
	const std::uint16_t to = ephemeral_first();
	if (to < from + 1000) {  // an ephemeral range reaching this low: the kernel's pick
		asio::io_context io;
		asio::ip::tcp::acceptor a(io, {asio::ip::make_address("127.0.0.1"), 0});
		return a.local_endpoint().port();
	}
	for (;;) {
		const auto port = static_cast<std::uint16_t>(std::uniform_int_distribution<unsigned>(from, to - 1u)(random));
		if (handed.contains(port) || port == 18762 || port == 18763)  // 18762-3: other services' fixed ports here
			continue;
		asio::io_context io;
		asio::ip::tcp::acceptor a(io);
		asio::error_code error;
		a.open(asio::ip::tcp::v4(), error);
		if (!error)
			a.bind({asio::ip::make_address("127.0.0.1"), port}, error);
		if (error || (a.close(error), !reserve(port)))
			continue;
		handed.insert(port);
		return port;
	}
}

struct Cluster {
	std::filesystem::path dir = std::filesystem::current_path() / ("test_server." + std::to_string(::getpid()));
	Certificates certs{dir / "tls", 5, uri};
	Member nodes[5];
	std::uint16_t port1 = free_port();  // node 1's at every start: a restart binds it again
	bool by_multicast;
	NodeId size;    // the nodes formed() and dump() look at
	bool replicas;  // every node hosts groups, so the root grows; else node 1 alone hosts and leads it

	explicit Cluster(bool multicast_, bool start_all = true, NodeId size_ = 3, bool replicas_ = false)
		: by_multicast(multicast_), size(size_), replicas(replicas_) {
		for (NodeId n = 1; start_all && n <= size; ++n)
			start(n);
	}
	cluster::NodeOptions options(NodeId n) {
		cluster::NodeOptions o;
		o.node = n;
		o.cluster = cluster_id('X');
		o.tls = certs.context("node" + std::to_string(n));
		o.name = "node" + std::to_string(n);
		o.http = "127.0.0.1:" + std::to_string(8880 + n);
		o.dial = bounds::dial;
		o.boot = 1000 + n;
		if (n == 1 || replicas)
			o.root = dir / ("root" + std::to_string(n));
		if (n == 1) {
			o.found_root = true;
			o.port = port1;
		} else if (!by_multicast) {
			o.seeds = {{"127.0.0.1", port1}};
		}
		if (by_multicast)
			o.multicast = multicast();
		return o;
	}
	// Node n's journal host: none for a node that hosts no group.
	std::filesystem::path journal(NodeId n) const { return n == 1 || replicas ? dir / ("journal" + std::to_string(n)) : std::filesystem::path(); }
	void start(NodeId n) {
		nodes[n - 1].begin(options(n), journal(n));
		if (n == 1)
			port1 = nodes[0].node->port();
	}
	void stop(NodeId n) { nodes[n - 1].end(); }
	Member& operator[](NodeId n) { return nodes[n - 1]; }
	bool formed(std::uint64_t version = 0) {
		for (NodeId n = 1; n <= size; ++n)
			if (nodes[n - 1].members() != size || nodes[n - 1].leader() != 1 || (version && nodes[n - 1].version() != version))
				return false;
		return true;
	}
	// Formed, and settled: every node applied the root's member list, which the leader's repair
	// records once its liveness table knows the nodes up (about 2 s), the formation's last record.
	// Its version, or 0 when that does not happen within `limit`.
	std::uint64_t settled(std::chrono::milliseconds limit = bounds::seeded_formation) {
		std::uint64_t version = 0;
		const auto recorded = [&] {
			version = nodes[0].version();
			for (NodeId n = 1; n <= size; ++n)
				if (nodes[n - 1].node->at_home([&] { return nodes[n - 1].node->membership().root_members().empty(); }))
					return false;
			return formed(version);
		};
		return until(recorded, limit) ? version : 0;
	}
	// Each node's view, printed when a formation check fails.
	void dump(const char* what) {
		for (NodeId n = 1; n <= size; ++n) {
			auto& m = nodes[n - 1];
			std::string why;
			{
				std::lock_guard hold(m.mutex);
				for (const auto& r : m.refusals)
					why += " " + r.reason;
			}
			const auto seeds = m.node->at_home([&] { return m.node->seeds() ? m.node->seeds()->seeds().size() : std::size_t(0); });
			std::fprintf(stderr, "%s: node %llu members %zu leader %llu version %llu seeds %zu refusals:%s\n", what,
						 static_cast<unsigned long long>(n), m.members(), static_cast<unsigned long long>(m.leader()),
						 static_cast<unsigned long long>(m.version()), seeds, why.c_str());
		}
	}
	~Cluster() {
		for (auto& m : nodes)
			m.end();
		std::error_code ignored;
		std::filesystem::remove_all(dir, ignored);
	}
};

void test_multicast() {
	choose_interface();
	Cluster c(true);
	CHECK(until([&] { return c.formed(); }, bounds::seeded_formation));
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

bool root_is(Cluster& c, const std::set<NodeId>& running, const std::set<NodeId>& voters);

void test_forged() {
	choose_interface();
	Cluster c(true, true, 3, true);
	if (!until([&] { return c.formed(); }, bounds::seeded_formation)) {
		c.dump("forged formation");
		CHECK(false);
	}
	// The root grows to three voters once the leader's table knows the nodes up, each step a
	// version (the configuration, then its member list recorded): the version from then on.
	CHECK(until([&] { return root_is(c, {1, 2, 3}, {1, 2, 3}); }, bounds::root_growth));
	const auto version = c[1].version();
	CHECK(until([&] { return c.formed(version); }, bounds::root_formation));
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
		if (c[n].version() != version)
			std::fprintf(stderr, "forged: node %llu at version %llu, settled at %llu\n", static_cast<unsigned long long>(n),
						 static_cast<unsigned long long>(c[n].version()), static_cast<unsigned long long>(version));
		refused = refused || c[n].refused("tls") || c[n].refused("unpinned");
		other_cluster += c[n].node->at_home([&] { return c[n].node->seeds()->stats().cluster; });
	}
	CHECK(refused);
	CHECK(other_cluster > 0);
	std::printf("forged: %llu other-cluster announcements dropped\n", static_cast<unsigned long long>(other_cluster));
}

// The ports free_port hands out: below the ephemeral range, none twice, each reserved (a child process reserves none
// of them while this one lives), and node 1's of a Cluster, which its restart binds again, is one.
void test_ports() {
	const auto first = ephemeral_first();
	std::set<std::uint16_t> handed;
	for (int i = 0; i != 300; ++i)
		handed.insert(free_port());
	CHECK_EQ(handed.size(), std::size_t(300));
	CHECK(*handed.rbegin() < first);
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		int taken = 0;
		for (const auto port : handed)
			taken += reserve(port);
		std::_Exit(taken == 0 ? 0 : 1);
	}
	int status = 0;
	CHECK(pid > 0 && ::waitpid(pid, &status, 0) == pid);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
	Cluster c(false, true, 1);
	CHECK(c.port1 < first && !handed.contains(c.port1));
	CHECK_EQ(c[1].node->port(), c.port1);
	std::printf("ports: 300 below %u, none twice, none reservable by a child; node 1 on %u\n", unsigned(first), unsigned(c.port1));
}

void test_crossed() {
	Cluster c(false, false);
	const auto p1 = free_port(), p2 = free_port(), p3 = free_port();
	auto o1 = c.options(1), o2 = c.options(2), o3 = c.options(3);
	o1.port = p1;
	o2.port = p2;
	o3.port = p3;
	o2.seeds = {{"127.0.0.1", p3}, {"127.0.0.1", p1}};
	o3.seeds = {{"127.0.0.1", p2}, {"127.0.0.1", p1}};
	c[2].begin(std::move(o2), c.journal(2));
	c[3].begin(std::move(o3), c.journal(3));
	// They reach each other, which knows no leader, while node 1 is down.
	std::this_thread::sleep_for(2s);
	CHECK_EQ(c[2].leader(), 0u);
	CHECK_EQ(c[3].leader(), 0u);
	c[1].begin(std::move(o1), c.journal(1));
	c.port1 = p1;
	if (!until([&] { return c.formed(); }, bounds::seeded_formation)) {
		c.dump("crossed");
		CHECK(false);
	}
	std::printf("crossed: formed at version %llu once node 1 started\n", static_cast<unsigned long long>(c[1].version()));
}

void test_root() {
	Cluster c(false);
	// Formed, and settled: the root's records (nodes and its member list) stop moving.
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	const auto settled = c.settled();
	CHECK(settled != 0);
	const auto directory = c[1].node->at_home([&] { return c[1].node->membership().directory(); });
	c.stop(1);
	c.start(1);
	// What the records held at the stop, read back by the reopen before any keepalive.
	const auto [version, members] = c[1].node->at_home([&] {
		auto* root = c[1].node->root();
		return std::pair{root->version(), root->members().size()};
	});
	CHECK_EQ(version, settled);
	CHECK_EQ(members, 3u);
	CHECK(until([&] { return c.formed(settled); }, bounds::root_formation));
	CHECK(c[1].node->at_home([&] { return c[1].node->membership().directory(); }) == directory);
	std::this_thread::sleep_for(1s);
	for (NodeId n = 1; n <= 3; ++n)  // no node record rewritten (the root's member list may be recorded again)
		CHECK(c[n].node->at_home([&] { return c[n].node->membership().directory(); }) == directory);
}

// The root's members as node `m`'s applied directory names them: (node, voter) by incarnation.
std::vector<std::pair<NodeId, bool>> root_of(Member& m) {
	return m.node->at_home([&] {
		std::vector<std::pair<NodeId, bool>> out;
		for (const auto& r : m.node->membership().root_members())
			out.emplace_back(r.node, r.role == 0);
		return out;
	});
}

std::set<NodeId> voters_of(Member& m) {
	std::set<NodeId> out;
	for (const auto& [node, voter] : root_of(m))
		if (voter)
			out.insert(node);
	return out;
}

std::string text(const std::vector<std::pair<NodeId, bool>>& root) {
	std::string out;
	for (const auto& [node, voter] : root)
		out += (out.empty() ? "" : " ") + std::to_string(node) + (voter ? "v" : "l");
	return out;
}

// Every running node's directory names `voters` as the root's voters, and no other member.
bool root_is(Cluster& c, const std::set<NodeId>& running, const std::set<NodeId>& voters) {
	for (const auto n : running) {
		const auto root = root_of(c[n]);
		if (root.size() != voters.size() || voters_of(c[n]) != voters)
			return false;
	}
	return true;
}

// A10, D5: the root grows to 3 voters at 3 active nodes and to 5 at 5, never at 2 or 4; each
// member opens its replica as a learner, catches up and votes, and applies what the leader did.
void test_root_grow() {
	Cluster c(false, false, 5, true);
	const auto voters = [&](NodeId n) { return voters_of(c[n]); };
	const auto settled = [&](std::set<NodeId> running, std::size_t count) {
		return until([&] {
			const auto v = voters(*running.begin());
			return v.size() == count && std::includes(running.begin(), running.end(), v.begin(), v.end()) && root_is(c, running, v);
		}, bounds::root_growth);
	};
	c.start(1);
	c.start(2);
	CHECK(until([&] { return c[1].members() == 2 && c[2].members() == 2 && c[2].leader() == 1; }, bounds::root_formation));
	CHECK(settled({1, 2}, 1));
	std::this_thread::sleep_for(2s);  // two nodes: still the lone voter, and no learner
	CHECK(root_is(c, {1, 2}, {1}));
	CHECK(!c[2].node->root()->replica());
	// B42: a member hosting no group yet opens its journal host off the loops once it is listed, so
	// a learner's open later never waits on the turn logs' preallocation.
	CHECK(until([&] { return c[2].node->groups()->opened(); }, bounds::root_formation));
	c.start(3);
	CHECK(settled({1, 2, 3}, 3));
	CHECK(voters(1) == (std::set<NodeId>{1, 2, 3}));
	c.start(4);
	CHECK(until([&] { return c[4].members() == 4 && c[4].leader() != 0; }, bounds::root_formation));
	std::this_thread::sleep_for(2s);  // four nodes: still three voters
	CHECK(root_is(c, {1, 2, 3, 4}, {1, 2, 3}));
	CHECK(!c[4].node->root()->replica());
	CHECK(c[4].node->groups()->opened());
	c.start(5);
	CHECK(settled({1, 2, 3, 4, 5}, 5));
	std::printf("root_grow: voters %s at five nodes\n", text(root_of(c[1])).c_str());
	// Each member's replica votes and applies what the leader applied (any voter may lead by now).
	std::optional<membership::RootRecords::Replica> leader;
	CHECK(until([&] {
		for (NodeId n = 1; n <= 5 && !(leader && leader->leader); ++n)
			leader = c[n].node->root()->replica();
		return leader && leader->leader && leader->voter;
	}, bounds::root_election));
	for (NodeId n = 1; n <= 5; ++n) {
		const bool caught = until([&] {
			const auto r = c[n].node->root()->replica();
			return r && r->voter && leader && r->applied >= leader->applied;
		}, bounds::root_election);
		CHECK(caught);
		if (!caught)
			std::fprintf(stderr, "root_grow: node %llu replica behind\n", static_cast<unsigned long long>(n));
	}
	// Back to three voters once a node leaves (four active): the active node the root drops closes
	// its replica and deletes its root directory. The leaving node retires, its data going with it.
	std::promise<rpc::DepartureAnswer> left;
	c[5].node->at_home([&] { c[5].node->leave([&](rpc::DepartureAnswer a) { left.set_value(a); }); });
	CHECK(left.get_future().get().state != rpc::DepartureAnswer::State::refused);
	CHECK(settled({1, 2, 3, 4}, 3));
	CHECK(!voters(1).contains(5));
	for (NodeId n = 1; n <= 4; ++n) {
		if (voters(1).contains(n))
			continue;
		const auto dropped = until([&] { return !c[n].node->root()->replica() && !std::filesystem::exists(c.dir / ("root" + std::to_string(n))); }, bounds::replica_drop);
		CHECK(dropped);
		std::printf("root_grow: node %llu dropped its replica: %s\n", static_cast<unsigned long long>(n), dropped ? "yes" : "no");
	}
	std::printf("root_grow: voters %s once node 5 left\n", text(root_of(c[1])).c_str());
}

// B39: a root whose log a close cut (the founder's closed-to-open swap, any restart) still grows.
// Its learners are behind the leader's log base, so each installs the leader's checkpoint first.
void test_root_grow_reopened() {
	Cluster c(false, false, 3, true);
	c.start(1);
	CHECK(until([&] { return c[1].leader() == 1; }, bounds::root_election));
	c.stop(1);
	c.start(1);
	c.start(2);
	c.start(3);
	// Each replica as its Driver knows it, a line per change, printed when the root does not grow.
	const auto began = steady::now();
	std::atomic<bool> sampling{true};
	std::vector<std::string> trace;
	std::thread sampler([&] {
		std::string seen[3];
		while (sampling.load()) {
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(steady::now() - began).count();
			for (NodeId n = 1; n <= 3; ++n) {
				const auto r = c[n].node->root()->replica();
				std::string line = "record [" + text(root_of(c[n])) + "]";
				if (auto* g = c[n].node->groups()) {
					const auto t = g->transfers();
					line += " transfers sent " + std::to_string(t.sent) + " taken " + std::to_string(t.taken) + " unhosted " +
						std::to_string(t.unhosted) + " gated " + std::to_string(t.gated);
				}
				if (r)
					line += " inc " + std::to_string(r->incarnation) + " applied " + std::to_string(r->applied) + " committed " +
						std::to_string(r->committed) + " last " + std::to_string(r->last) + " installs " + std::to_string(r->installs) + " dropped " + std::to_string(r->dropped) +
						(r->leader ? " leader" : "") + " members [" + r->members + "] repair " + r->repair;
				if (line != seen[n - 1])
					trace.push_back(std::to_string(ms) + " ms node " + std::to_string(n) + ": " + (seen[n - 1] = line));
			}
			std::this_thread::sleep_for(100ms);
		}
	});
	const bool grown = until([&] {
		return voters_of(c[1]) == std::set<NodeId>{1, 2, 3} && root_is(c, {1, 2, 3}, {1, 2, 3});
	}, bounds::root_growth);
	sampling = false;
	sampler.join();
	CHECK(grown);
	std::printf("root_grow_reopened: voters %s in %lld ms\n", text(root_of(c[1])).c_str(),
				static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(steady::now() - began).count()));
	if (!grown || std::getenv("XAPIAND_TRACE"))
		for (const auto& line : trace)
			std::fprintf(stderr, "root_grow_reopened: %s\n", line.c_str());
	std::optional<membership::RootRecords::Replica> leader;
	CHECK(until([&] {
		for (NodeId n = 1; n <= 3 && !(leader && leader->leader); ++n)
			leader = c[n].node->root()->replica();
		return leader && leader->leader;
	}, bounds::root_election));
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(until([&] {
			const auto r = c[n].node->root()->replica();
			return r && r->voter && leader && r->applied >= leader->applied;
		}, bounds::root_election));
}

// A12's concurrent-leave guard over a root of three voters (B24): each leave commits over the
// network, so its check must count the leaves still pending. 20 rounds of 5 leaves of recorded
// nodes issued together at the root leader, 8 active nodes at rf 6: exactly 2 pass, 3 are refused
// naming the index. Under load a root election may move the leadership (elections at 250-500 ms):
// the old leader answers "did not commit it" or, once its root group closes, "the root is closed", and what it
// appended may still commit at the new one.
// That round does not count: the test follows the new leader, which must commit, and reads the fakes
// still active there. A root that stops committing fails it.
void test_departure_voters() {
	using Departure = rpc::DepartureAnswer;
	Cluster c(false, true, 3, true);
	CHECK(until([&] { return voters_of(c[1]).size() == 3 && root_is(c, {1, 2, 3}, voters_of(c[1])); }, bounds::root_growth));
	NodeId lead = 0;
	const auto leading = [&] {
		for (NodeId n = 1; n <= 3; ++n) {
			const auto r = c[n].node->root()->replica();
			if (r && r->leader && r->voter) {
				lead = n;
				return true;
			}
		}
		return false;
	};
	CHECK(until(leading, bounds::seeded_formation));
	const auto add = [&](NodeId n) {
		membership::Root::Record r{"node" + std::to_string(n), "127.0.0.1:" + std::to_string(8880 + n), "127.0.0.1:9", {}};
		r.pin.fill(static_cast<unsigned char>(n));
		std::promise<std::optional<std::uint64_t>> p;
		auto* root = c[lead].node->root();
		c[lead].node->at_home([&] { root->record(n, r, [&p](std::optional<std::uint64_t> v) { p.set_value(v); }); });
		return p.get_future().get().has_value();
	};
	const auto leave = [&](const std::vector<NodeId>& leaving) {
		std::vector<std::promise<Departure>> answers(leaving.size());
		auto* root = c[lead].node->root();
		c[lead].node->at_home([&] {
			for (std::size_t i = 0; i != leaving.size(); ++i)
				root->leave(leaving[i], {}, [&answers, i](Departure d) { answers[i].set_value(d); });
		});
		std::vector<Departure> out;
		for (auto& a : answers)
			out.push_back(a.get_future().get());
		return out;
	};
	constexpr std::uint32_t rf = 6;
	constexpr std::size_t want_fakes = 5;  // with the 3 running nodes, 8 active
	std::set<NodeId> fakes;
	NodeId next = 4;
	int moves = 0;
	// A commit refused at `lead`: the leader is found again and commits a fresh fake (applying all before it), then the
	// fakes are those it holds active, leaves of the extra ones (an add that committed after all) bringing them to 5.
	const auto moved = [&](int round, const char* what) {
		const NodeId was = lead;
		++moves;
		// A refused add may commit later: each attempt takes a fresh id, and the scan below reads them all.
		const bool found = until([&] { return leading() && (add(next) || (++next, false)); }, bounds::root_growth);
		std::fprintf(stderr, "departure_voters: round %d: %s at node %llu; the root's leader is node %llu, %s\n", round, what,
					 static_cast<unsigned long long>(was), static_cast<unsigned long long>(lead),
					 !found ? "and it commits nothing" : lead != was ? "which commits" : "again (a later term), which commits");
		CHECK(found);
		++next;
		auto* root = c[lead].node->root();
		fakes.clear();
		c[lead].node->at_home([&] {
			for (NodeId n = 4; n != next; ++n)
				if (root->departure(n).state == Departure::State::active)
					fakes.insert(n);
		});
		while (found && fakes.size() > want_fakes) {
			const auto d = leave({*fakes.begin()}).front();
			CHECK(d.state == Departure::State::leaving || d.state == Departure::State::drained);
			fakes.erase(fakes.begin());
		}
		return found;
	};
	const auto top_up = [&](int round) {
		while (fakes.size() < want_fakes) {
			if (add(next)) {
				fakes.insert(next++);
			} else if (++next; !moved(round, "a record refused")) {
				return false;
			}
		}
		return true;
	};
	CHECK(top_up(-1));
	{
		std::promise<bool> p;
		auto* root = c[lead].node->root();
		c[lead].node->at_home([&] { root->create_index("twitter", 1, rf, [&p](auto r) { p.set_value(r.record.has_value()); }); });
		CHECK(p.get_future().get());
	}
	const auto names = [](const Departure& d, const std::string& what) { return d.reason.find(what) != std::string::npos; };
	int rounds_ok = 0, round = 0;
	for (; rounds_ok != 20 && moves <= 5 && round != 40; ++round) {
		if (!top_up(round))
			break;
		const std::vector<NodeId> leaving(fakes.begin(), fakes.end());
		const auto answers = leave(leaving);
		std::size_t passed = 0, named = 0, unanswered = 0;
		for (std::size_t i = 0; i != leaving.size(); ++i) {
			const auto& d = answers[i];
			if (d.state == Departure::State::leaving || d.state == Departure::State::drained) {
				++passed;
				fakes.erase(leaving[i]);
			} else if (d.state == Departure::State::refused && names(d, "twitter (6 copies)") && names(d, "the 5 that would remain")) {
				++named;
			} else {
				unanswered += d.state == Departure::State::refused && (names(d, "did not commit") || names(d, "the root is closed"));
				std::fprintf(stderr, "departure_voters: round %d node %llu: %s %s\n", round, static_cast<unsigned long long>(leaving[i]),
							 rpc::name(d.state), d.reason.c_str());
			}
		}
		if (unanswered != 0) {
			if (!moved(round, "a leave refused"))
				break;
			continue;
		}
		CHECK_EQ(passed, std::size_t(2));
		CHECK_EQ(named, leaving.size() - passed);
		rounds_ok += passed == 2 && named == leaving.size() - passed;
	}
	CHECK_EQ(rounds_ok, 20);
	CHECK(moves <= 5);
	CHECK(voters_of(c[lead]).size() == 3);
	std::printf("departure_voters: %d of 20 rounds passed exactly 2 of 5 leaves at a root of %zu voters (%d leadership moves)\n",
				rounds_ok, voters_of(c[lead]).size(), moves);
}

// A10, B21: a root voter's leave hands its replica off before it retires, the leader's too:
// leadership moves first, a replacement votes, and only then is the node retired.
// The root's leader of `size` nodes leaves, once the root settled or as soon as every node is a member
// (the root still growing); the root after names the others alone. A root election may still run under
// TSan or load, or start during the leave (elections at 250-500 ms): the leave then answers
// `unavailable` with nothing decided, and is asked again once every node names one leader.
void root_leave_of(NodeId size, bool settled) {
	using Answer = rpc::DepartureAnswer;
	Cluster c(false, false, size, true);
	std::set<NodeId> all;
	for (NodeId n = 1; n <= size; ++n) {
		c.start(n);
		all.insert(n);
	}
	const std::size_t voters_before = size < 5 ? 3 : 5, voters_after = cluster::membership::root_voters(size - 1);
	if (settled)
		CHECK(until([&] { return voters_of(c[1]).size() == voters_before && root_is(c, all, voters_of(c[1])); }, bounds::root_growth));
	else  // every node a member and the root's record naming node 1, while the root still grows
		CHECK(until([&] { return c[1].members() == size && voters_of(c[1]).contains(1); }, bounds::root_growth));
	// The voter whose replica leads, its own copy naming it and every member's membership asking it.
	const auto named_leader = [&]() -> NodeId {
		NodeId lead = 0;
		for (NodeId n = 1; n <= size; ++n)
			if (const auto r = c[n].node->root()->replica(); r && r->voter && r->leader)
				lead = n;
		if (lead == 0 || c[lead].node->at_home([&] { return c[lead].node->root()->leader(); }) != lead || !voters_of(c[lead]).contains(lead))
			return 0;
		for (NodeId n = 1; n <= size; ++n)
			if (c[n].leader() != lead)
				return 0;
		return lead;
	};
	const auto leader_named = bounds::root_election + bounds::leader_change;  // an election, then its leader in the keepalive answers
	NodeId leaving = 0;
	CHECK(until([&] { return (leaving = named_leader()) != 0; }, leader_named));
	if (leaving == 0)
		return;
	std::set<NodeId> rest = all;
	rest.erase(leaving);
	const NodeId other = leaving == 1 ? 2 : 1;  // a node that stays, whose view the end reads
	const auto before = voters_of(c[leaving]);
	// The leader leaves: when it is told it retired, the root no longer names it.
	std::atomic<bool> retired{false};
	std::vector<std::pair<NodeId, bool>> at_retired;
	NodeId asked_at_retired = 0;  // the root leader the leaving node's membership asked when it retired
	std::mutex m;
	// On the leaving node's home loop: the root leader's own copy of its records, which answered `drained`.
	c[leaving].node->on_retired = [&] {
		std::lock_guard hold(m);
		asked_at_retired = c[leaving].node->membership().leader();
		for (NodeId n : rest)
			c[n].node->at_home([&] {
				auto* root = c[n].node->root();
				if (root->leader() == n)
					for (const auto& r : root->root_members())
						at_retired.emplace_back(r.node, r.role == 0);
			});
		retired = true;
	};
	const auto ask = [&] {
		std::promise<Answer> left;
		c[leaving].node->at_home([&] { c[leaving].node->leave([&](Answer a) { left.set_value(a); }); });
		return left.get_future().get();
	};
	const auto unavailable = [](const Answer& a) { return a.state == Answer::State::refused && a.reason.starts_with("unavailable: "); };
	auto answer = ask();
	for (int asked = 1; unavailable(answer) && asked != 10; ++asked) {
		std::fprintf(stderr, "root_leave: node %llu's leave answered %s; asked again once one leader is named\n",
					 static_cast<unsigned long long>(leaving), answer.reason.c_str());
		if (!until([&] { return named_leader() != 0; }, leader_named))
			break;
		answer = ask();
	}
	CHECK(answer.state != Answer::State::refused);
	if (answer.state == Answer::State::refused)
		std::fprintf(stderr, "root_leave: refused: %s\n", answer.reason.c_str());
	CHECK(until([&] { return retired.load(); }, bounds::root_growth));
	if (!retired)
		for (NodeId n = 1; n <= size; ++n)
			std::fprintf(stderr, "root_leave: node %llu leader %llu root %s state %s\n", static_cast<unsigned long long>(n),
						 static_cast<unsigned long long>(c[n].leader()), text(root_of(c[n])).c_str(),
						 rpc::name(c[n].node->at_home([&] { return c[n].node->root()->departure(leaving).state; })));
	for (NodeId n = 1; !retired && n <= size; ++n)
		if (const auto r = c[n].node->root()->replica())
			std::fprintf(stderr, "root_leave: node %llu replica %llu applied %llu voter %d leader %d\n", static_cast<unsigned long long>(n),
						 static_cast<unsigned long long>(r->incarnation), static_cast<unsigned long long>(r->applied), int(r->voter), int(r->leader));
	if (!retired)
		std::fprintf(stderr, "root_leave: node %llu member %d dir %d\n", static_cast<unsigned long long>(leaving),
					 int(c[leaving].node->at_home([&] { return c[leaving].node->root()->member(); })),
					 int(std::filesystem::exists(c.dir / ("root" + std::to_string(leaving)))));
	{
		std::lock_guard hold(m);
		CHECK(!at_retired.empty());
		for (const auto& [node, voter] : at_retired)
			CHECK(node != leaving);
		// Removed from the root, the leaving node found the new leader by asking the members ("Whom a node asks").
		CHECK(asked_at_retired != 0 && asked_at_retired != leaving);
		std::printf("root_leave: voters %zu before with node %llu, root %s when it retired\n", before.size(),
					static_cast<unsigned long long>(leaving), text(at_retired).c_str());
	}
	CHECK(until([&] {
		const auto leader = c[other].leader();
		for (NodeId n : rest)
			if (c[n].leader() != leader)
				return false;
		return leader != 0 && leader != leaving;
	}, bounds::root_election));
	CHECK(until([&] {
		return voters_of(c[other]).size() == voters_after && !voters_of(c[other]).contains(leaving) && root_is(c, rest, voters_of(c[other]));
	}, bounds::root_shrink));
	CHECK(before.contains(leaving));
}

void test_root_leave() {
	root_leave_of(4, true);
}

// Three nodes: the root shrinks from three voters to one while its leader leaves.
void test_root_leave3() {
	root_leave_of(3, true);
}

// Three nodes, the leave asked while the root still grows to three voters.
void test_root_leave_early() {
	root_leave_of(3, false);
}

// A consensus group on a process's journal host beside the root, as an index's shard group is
// (shard-group-host D1): a lone voter at `group` holding its records in `directory`, on its own
// home and work threads.
struct Standin {
	asio::io_context home, work;
	asio::executor_work_guard<asio::io_context::executor_type> home_guard = asio::make_work_guard(home),
																work_guard = asio::make_work_guard(work);
	std::thread home_thread{[this] { home.run(); }}, work_thread{[this] { work.run(); }};
	std::unique_ptr<membership::RootRecords> records;
	std::atomic<NodeId> next{10};  // each write records a node of its own

	Standin(cluster::Groups& groups, const std::filesystem::path& directory, cluster::Groups::GroupId group) {
		try {
			records = std::make_unique<membership::RootRecords>(groups, directory, 1, cluster_id('X'), home.get_executor(),
																work.get_executor(), 250ms, group);
			records->open(true);
			records->start();
		} catch (const std::exception& e) {
			std::fprintf(stderr, "group %llu did not open: %s\n", static_cast<unsigned long long>(group), e.what());
			records.reset();
		}
	}
	// Posts a write at its leader; the future answers the version it committed at, or nullopt.
	std::future<std::optional<std::uint64_t>> post(const std::string& name) {
		auto p = std::make_shared<std::promise<std::optional<std::uint64_t>>>();
		auto f = p->get_future();
		const NodeId n = next++;
		membership::Root::Record r{name, "127.0.0.1:" + std::to_string(8000 + n), "127.0.0.1:" + std::to_string(9000 + n), {}};
		r.pin.fill(static_cast<unsigned char>(n));
		asio::post(home, [this, n, r, p] { records->record(n, r, [p](std::optional<std::uint64_t> v) { p->set_value(v); }); });
		return f;
	}
	bool write(const std::string& name) {
		auto f = post(name);
		return f.wait_for(10s) == std::future_status::ready && f.get().has_value();
	}
	void close() {
		if (records)
			records->close();
		records.reset();
	}
	~Standin() {
		close();
		home_guard.reset();
		work_guard.reset();
		home_thread.join();
		work_thread.join();
	}
};

// Runs `f`, ending the test as failed when it has not returned within `bound`: a hang (a mutant's)
// is a failed check, never a stall to the runner's deadline.
template <class F> void within(std::chrono::seconds bound, const char* what, F f) {
	auto done = std::async(std::launch::async, std::move(f));
	if (done.wait_for(bound) != std::future_status::ready) {
		std::fprintf(stderr, "  FAIL: %s did not return within %lld s\n", what, static_cast<long long>(bound.count()));
		std::fflush(nullptr);
		std::_Exit(1);
	}
	done.get();
}

// T5 (shard-group-host D2): the root and the first index's shard group, placement's first id 1, on
// one journal host both open and commit; a host holding the root at group 1, the layout before D2,
// is refused naming the remedy (the server exits 65 on it).
void test_root_id() {
	Cluster c(false, false, 1);
	c.start(1);
	CHECK(until([&] { auto r = c[1].node->root()->replica(); return r && r->leader; }, bounds::root_election));
	within(30s, "the group-1 stand-in beside the root", [&] {
		Standin shard(*c[1].groups, c.dir / "shard", cluster::Groups::legacy_root_group);
		CHECK(shard.records != nullptr);
		CHECK(shard.records && shard.write("a"));
		CHECK(until([&] { auto r = c[1].node->root()->replica(); return r && r->leader; }, bounds::root_election));
	});
	within(30s, "the root's stop", [&] { c.stop(1); });

	const auto root = c.dir / "root1";
	std::filesystem::remove_all(root);
	std::filesystem::remove_all(c.journal(1));
	{
		cluster::Groups groups(c.journal(1));
		Standin legacy(groups, root, cluster::Groups::legacy_root_group);
		CHECK(legacy.records && legacy.write("a"));
	}
	std::string refused;
	within(30s, "the start over the legacy layout", [&] {
		try {
			c.start(1);
		} catch (const cluster::LayoutRefused& e) {
			refused = e.what();
		}
	});
	std::printf("root_id: %s\n", refused.c_str());
	CHECK(refused.find("at group 1") != std::string::npos);
	CHECK(refused.find("RESTORE") != std::string::npos);
}

// T6 (shard-group-host D1): a founder's first token replaces its closed Node with an open one on
// the same journal host (Server::open_port): a group open beside the root never closes, and the
// writes in flight through the swap commit.
void test_first_token() {
	Cluster c(false, false, 1);
	auto closed = c.options(1);
	closed.closed = true;
	c[1].begin(std::move(closed), c.journal(1));
	auto& groups = *c[1].groups;
	Standin shard(groups, c.dir / "shard", 1);
	CHECK(shard.records && shard.write("a"));
	std::vector<std::future<std::optional<std::uint64_t>>> inflight;
	for (int i = 0; i != 50; ++i)
		inflight.push_back(shard.post("w" + std::to_string(i)));
	within(10s, "the closed node's stop", [&] { c[1].node.reset(); });
	if (!groups.opened()) {
		std::fprintf(stderr, "first_token: the journal host closed with the node\n");
		std::_Exit(1);  // its groups are gone: nothing below can run
	}
	c[1].node = std::make_unique<cluster::Node>(groups, c.options(1));
	c[1].node->start();
	CHECK(c[1].node->port() != 0);
	std::size_t committed = 0;
	for (auto& f : inflight)
		committed += f.wait_for(10s) == std::future_status::ready && f.get().has_value();
	CHECK_EQ(committed, inflight.size());
	const auto replica = shard.records->replica();
	CHECK(replica && replica->leader && replica->incarnation == 1);
	CHECK(shard.write("b"));
	CHECK(until([&] { auto r = c[1].node->root()->replica(); return r && r->leader; }, bounds::root_election));
}

// T12 (shard-group-host D6, N1): 1,000,000 closed groups stored in a bound host, each at most 64 B
// across Groups' table and the transport's; none opens; a frame for one would wake it, not open it.
// The stored set against a model: ids inserted, restored as another incarnation and erased at
// random (backward-shift deletion across rehashes), each lookup and the walk checked.
void test_stored_set() {
	cluster::StoredGroups set;
	std::map<cluster::Groups::GroupId, NodeId> model;
	std::mt19937_64 rng(7);
	for (int step = 0; step != 200'000; ++step) {
		const auto id = cluster::Groups::GroupId(1 + rng() % 5000);
		const auto incarnation = NodeId(rng() % 8 == 0 ? 2 + rng() % 3 : 1);
		if (step == 50'000)
			set.reserve(set.size() + 3000);  // a bulk store's one rehash
		if (rng() % 3 == 0) {
			CHECK_EQ(set.erase(id), model.erase(id) == 1);
		} else {
			set.set(id, incarnation);
			model[id] = incarnation;
		}
		if (step % 997 == 0 || model.size() < 4) {
			CHECK_EQ(set.size(), model.size());
			std::map<cluster::Groups::GroupId, NodeId> walked;
			set.each([&](auto g, auto n) { walked[g] = n; });
			CHECK(walked == model);
		}
		CHECK_EQ(set.contains(id), model.contains(id));
		if (model.contains(id))
			CHECK_EQ(set.incarnation(id), model[id]);
	}
	for (auto it = model.begin(); it != model.end(); it = model.erase(it))
		CHECK(set.erase(it->first));
	CHECK_EQ(set.size(), 0u);
	CHECK(!set.contains(1));
}

void test_stored_closed() {
	Cluster c(false, false, 1);
	c.start(1);
	CHECK(until([&] { auto r = c[1].node->root()->replica(); return r && r->leader; }, bounds::root_election));
	auto& groups = *c[1].groups;
	constexpr std::size_t n = 1'000'000;
	std::vector<std::pair<cluster::Groups::GroupId, NodeId>> closed;
	closed.reserve(n);
	for (std::size_t g = 1; g <= n; ++g)
		closed.emplace_back(cluster::Groups::GroupId(g), NodeId(1));
	// Counted on each group loop from before keep's work there to after it: keep's own bytes, no other thread's.
	const auto count_on_loops = [&](bool on) {
		for (std::uint32_t l = 0; l != groups.loops(); ++l) {
			std::promise<void> set;
			asio::post(groups.io(l), [&] { counting = on; set.set_value(); });
			set.get_future().wait();
		}
	};
	const auto stored_before = groups.stored_count();
	count_on_loops(true);
	groups.keep(closed);
	count_on_loops(false);
	const double per = double(counted.load()) / double(n);
	std::printf("stored_closed: %zu groups, %.1f B each\n", n, per);
	CHECK_EQ(groups.stored_count(), stored_before + n);
	CHECK(per <= 64.0);
	CHECK(groups.stored(1) && groups.stored(n));
	CHECK_EQ(groups.transfers().woken, 0u);
}

void test_standing() {
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(c[n].standing() == Liveness::up);
	const auto stopped = steady::now();
	c.stop(1);
	for (NodeId n = 2; n <= 3; ++n) {
		CHECK(until([&] { return c[n].became(Liveness::down, stopped).has_value(); }, bounds::down));
		const auto suspect = c[n].became(Liveness::suspect, stopped), down = c[n].became(Liveness::down, stopped);
		CHECK(suspect && down && *suspect <= *down);
		CHECK(down && *down - stopped <= bounds::down_latest);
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
		CHECK(until([&] { return c[n].became(Liveness::up, restarted).has_value(); }, bounds::root_formation));
	CHECK(c[1].standing() == Liveness::up);
	CHECK(!c[1].became(Liveness::suspect, restarted));
}

// Reachability (routed-write.md): a node in no group with the root leader hears no Control link end when it stops;
// its first missed keepalive makes the leader unreachable to its router (its standing, which leaves up later, names no
// leader by then: the miss forgot it), and the leader's next answer makes it reachable again.
void test_reachable() {
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	for (NodeId n = 2; n <= 3; ++n)
		CHECK(c[n].node->reachable(1));
	c.stop(1);
	for (NodeId n = 2; n <= 3; ++n)
		CHECK(until([&] { return !c[n].node->reachable(1); }, bounds::down));
	c.start(1);
	for (NodeId n = 2; n <= 3; ++n)
		CHECK(until([&] { return c[n].node->reachable(1); }, bounds::reachable_again));
}

// Runs `work` on a loop of the test's own and waits for its value.
template <class T> T await(Loop& loop, task::task<T> work) {
	std::promise<T> p;
	auto f = p.get_future();
	task::spawn(task::scheduler_ref::of(loop.scheduler), std::move(work), [&p](std::exception_ptr e, std::optional<T> v) {
		e ? p.set_exception(e) : p.set_value(std::move(*v));
	});
	return f.get();
}

// Runs `start(done)` on node `m`'s home loop and waits for `done`'s value.
template <class T, class F> T at_root(Member& m, F start) {
	std::promise<T> p;
	auto f = p.get_future();
	m.node->at_home([&] { start(*m.node->root(), [&p](T v) { p.set_value(std::move(v)); }); });
	return f.get();
}

std::set<NodeId> nodes_of(const strata::placement::namespace_record& r) {
	std::set<NodeId> out;
	for (const auto& s : r.shards)
		for (const auto& m : s.members)
			out.insert(m.node);
	return out;
}

void test_placement() {
	using Record = std::optional<strata::placement::namespace_record>;
	Loop loop;  // outlives the nodes, whose loops resume this test's awaits on it
	loop.start();
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	const auto read = [&](Member& m, const std::string& index) { return await(loop, m.node->shard_map().record(index, cluster::unrequested)); };
	const auto cached = [&](Member& m) { return m.node->at_home([&] { return m.node->shard_map().cached(); }); };
	// Each node reads `index` as node 1, the root leader, has it; a cache refills within `limit`.
	const auto agree = [&](std::vector<Member*> nodes, const std::string& index, std::chrono::milliseconds limit = 0ms) {
		const Record root = read(c[1], index);
		bool all = root.has_value();
		for (auto* m : nodes) {
			const bool equal = limit > 0ms ? until([&] { return read(*m, index) == root; }, limit) : read(*m, index) == root;
			all = all && equal && await(loop, m->node->shard_map().shards(index, cluster::rpc::Clock::now() + std::chrono::seconds(6))) == await(loop, c[1].node->shard_map().shards(index, cluster::rpc::Clock::now() + std::chrono::seconds(6)));
		}
		return all;
	};

	// A create from node 2 goes to the root leader; every node then reads the record it placed.
	const Record a = await(loop, c[2].node->shard_map().create("a", 2, 2, cluster::unrequested));
	CHECK(a.has_value());
	CHECK(agree({&c[2], &c[3]}, "a"));
	CHECK(cached(c[2]) == 1u && cached(c[3]) == 1u);
	CHECK_EQ(cached(c[1]), 1u);  // the leader's hit answers the record
	CHECK(!read(c[3], "missing").has_value());
	CHECK(await(loop, c[3].node->shard_map().paths("", 0, cluster::unrequested)) == (std::vector<std::string>{"a"}));

	// A record replaced at the root (repair's change: members reordered, an incarnation moved):
	// the root epoch moves, the caches drop, and nodes 2 and 3 read the new record, not the old.
	auto next = *a;
	std::reverse(next.shards.at(0).members.begin(), next.shards.at(0).members.end());
	if (next.shards.at(0).members.front().role != strata::placement::role::voter)
		std::swap(next.shards.at(0).members.front(), next.shards.at(0).members.at(1));
	++next.shards.at(0).incarnation;
	CHECK(next != *a);
	CHECK(at_root<bool>(c[1], [&](auto& root, auto done) { root.replace_index("a", next, done); }));
	CHECK(read(c[1], "a") == Record(next));
	CHECK(until([&] { return read(c[2], "a") == Record(next) && read(c[3], "a") == Record(next); }, bounds::record_change));
	CHECK(agree({&c[2], &c[3]}, "a"));
	c[2].node->at_home([&] { c[2].node->shard_map().forget("a"); });
	CHECK_EQ(cached(c[2]), 0u);
	CHECK(read(c[2], "a") == Record(next));

	// A join: node 4 takes a shard of the next index, and every node reads it so.
	Member fourth;
	fourth.begin(c.options(4), c.journal(4));
	CHECK(until([&] { return c[1].members() == 4u && fourth.leader() == 1u; }, bounds::root_formation));
	const Record b = await(loop, c[3].node->shard_map().create("b", 4, 1, cluster::unrequested));
	CHECK(b.has_value() && nodes_of(*b).contains(4));
	CHECK(agree({&c[2], &c[3], &fourth}, "b", bounds::record_change));
	CHECK(agree({&fourth}, "a"));

	// A leave: node 4 leaving takes no shard of a later index.
	CHECK(at_root<bool>(c[1], [&](auto& root, auto done) { root.set_leaving(4, done); }));
	const Record d = await(loop, c[2].node->shard_map().create("d", 4, 1, cluster::unrequested));
	CHECK(d.has_value() && !nodes_of(*d).contains(4));
	CHECK(agree({&c[2], &c[3], &fourth}, "d", bounds::record_change));

	// The root's restart: no answer while it is gone, none stale after; then equal again.
	c.stop(1);
	CHECK(!read(c[2], "never").has_value());
	c.start(1);
	CHECK(until([&] { return c[2].leader() == 1u && c[3].leader() == 1u && fourth.leader() == 1u; }, bounds::root_formation));
	for (const char* index : {"a", "b", "d"})
		CHECK(agree({&c[2], &c[3], &fourth}, index, bounds::record_change));
	std::printf("placement: a, b and d equal on four nodes; b on node 4, d off it\n");
	fourth.node.reset();
}


// Path invalidation (docs/design/shard-group-host/schema-record.md): a field-adding write's attributes replace on index
// x, through node 3, leaves node 2's cached record of y in place: node 2's next read of y makes no placement RPC, and
// x is read again with the new attributes. Then the cache's whole drops, each counted by its reason: an answer past
// PATHS (the ring's own row is cluster_shard_map_changes) and a lower epoch, as a new root leader that applied less.
void test_paths() {
	using Whole = rpc::RootChange::Whole;
	Loop loop;
	loop.start();
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	auto& two = c[2];
	auto& map = two.node->shard_map();
	const auto read = [&](const std::string& index) { return await(loop, map.record(index, cluster::unrequested)); };
	const auto home = [&](auto f) { return two.node->at_home(f); };
	const auto asked = [&] { return home([&] { return map.asked(); }); };
	const auto cached = [&] { return home([&] { return map.cached(); }); };
	const auto drops = [&] { return home([&] { return map.drops(); }); };
	const auto epoch = [&](Member& m) { return m.node->at_home([&] { return m.node->membership().root_epoch(); }); };

	REQUIRE(await(loop, c[3].node->shard_map().create("x", 1, 1, cluster::unrequested)));
	REQUIRE(await(loop, c[3].node->shard_map().create("y", 1, 1, cluster::unrequested)));
	// The root's epoch refreshes every 250 ms: past two refreshes it is at or past y's create, and node 2 with it, so
	// no later change names x or y.
	std::this_thread::sleep_for(600ms);
	CHECK(until([&] { return epoch(two) == epoch(c[1]); }, bounds::record_change));
	REQUIRE(read("x"));
	REQUIRE(read("y"));
	CHECK_EQ(cached(), 2u);
	const auto before = drops();

	const auto e = epoch(two);
	const auto stamp = await(loop, c[3].node->shard_map().stamped("x", cluster::rpc::Clock::now() + std::chrono::seconds(6)));
	REQUIRE(stamp.outcome == membership::RootRead::Outcome::present);
	CHECK(await(loop, c[3].node->shard_map().replace_attributes("x", stamp.stamp(), "A", cluster::rpc::Clock::now() + std::chrono::seconds(6))).outcome ==
		  membership::AttributesAnswer::Outcome::applied);
	CHECK(until([&] { return epoch(two) > e && cached() == 1u; }, bounds::record_change));  // x forgotten, y kept
	const auto kept = asked();
	CHECK(read("y").has_value());
	CHECK_EQ(asked(), kept);  // y from the cache: no root call
	const auto x = read("x");
	CHECK(x && x->attributes == "A");
	CHECK_EQ(asked(), kept + 1);
	CHECK(drops() == before);  // no whole drop in steady state

	// An answer past PATHS: every record goes, counted under `paths`.
	// (Fed on the home loop at the cache's own epoch, as a keepalive answer that names none of its paths would be.)
	CHECK_EQ(cached(), 2u);
	home([&] {
		const auto at = two.node->membership().root_epoch();
		map.changed(at, at, rpc::RootChange{Whole::paths, {}});
	});
	CHECK_EQ(cached(), 0u);
	CHECK_EQ(drops()[std::size_t(Whole::paths)], before[std::size_t(Whole::paths)] + 1);
	// A lower epoch than the cache's (a new root leader that applied less), even naming no path: every record goes.
	REQUIRE(read("x"));
	REQUIRE(read("y"));
	CHECK_EQ(cached(), 2u);
	home([&] {
		const auto at = two.node->membership().root_epoch();
		map.changed(at, at - 1, rpc::RootChange{Whole::no, {}});
	});
	CHECK_EQ(cached(), 0u);
	CHECK_EQ(drops()[std::size_t(Whole::back)], before[std::size_t(Whole::back)] + 1);
	std::printf("paths: a change to x keeps y cached; past PATHS and a lower epoch drop whole\n");
}

// A placed index stays placed (the lead's rulings, round 64: placed_ caches the root's record, never a second source):
// the create's coordinator founds; any other node reads the record and founds nothing. Across a member's stop and
// another index's create (root epoch moves that name other paths), and after the coordinator's restart with a
// voter down, later places of it make no `found` call.
struct CountedCalls final : cluster::ReplicaCalls {
	std::atomic<int> founds{0};
	void found(rpc::FoundRequest, const cluster::WaitBound&, Done done) override {
		++founds;
		done(rpc::ReplicaAnswer::Outcome::ok);
	}
	void join(rpc::ReplicaJoinRequest, Done done) override { done(rpc::ReplicaAnswer::Outcome::ok); }
	void leave(rpc::LeaveRequest, Done done) override { done(rpc::ReplicaAnswer::Outcome::ok); }
};

void test_placed() {
	Loop loop;
	loop.start();
	CountedCalls calls[3];  // outlives the nodes, which answer `found` through it
	Cluster c(false, false);
	const auto begin = [&](NodeId n) {
		auto o = c.options(n);
		o.replicas = [&calls, n] { return static_cast<cluster::ReplicaCalls*>(&calls[n - 1]); };
		c[n].begin(std::move(o), c.journal(n));
		if (n == 1)
			c.port1 = c[1].node->port();
	};
	for (NodeId n = 1; n <= 3; ++n)
		begin(n);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	const auto place = [&](NodeId at, const std::string& index) {
		std::promise<cluster::Placement::Outcome> p;
		auto f = p.get_future();
		c[at].node->shard_map().place(index, 1, 3, 3, &calls[at - 1], cluster::testing::Bounds::until(rpc::Clock::now() + 10s),
									  [&p](cluster::Placement r) { p.set_value(r.outcome); });
		return f.get();
	};
	const auto founds = [&](NodeId at) { return c[at].node->at_home([&] { return c[at].node->shard_map().founds(); }); };
	const auto epoch = [&](NodeId at) { return c[at].node->at_home([&] { return c[at].node->membership().root_epoch(); }); };
	const auto answered = [&] { return calls[0].founds + calls[1].founds + calls[2].founds; };

	CHECK(place(1, "p") == cluster::Placement::Outcome::placed);  // the create: node 1 founds every voter
	CHECK_EQ(founds(1), 3u);
	CHECK(until([&] { return answered() == 3; }, bounds::record_change));  // placed at a quorum: the third may answer after
	CHECK(place(2, "p") == cluster::Placement::Outcome::placed);  // the record read: no found
	CHECK_EQ(founds(2), 0u);

	const auto e1 = epoch(1), e2 = epoch(2);
	c.stop(3);
	REQUIRE(await(loop, c[1].node->shard_map().create("q", 1, 1, cluster::unrequested)));
	CHECK(until([&] { return epoch(1) > e1 && epoch(2) > e2; }, bounds::quorum_change));
	for (int i = 0; i != 3; ++i) {
		CHECK(place(2, "p") == cluster::Placement::Outcome::placed);
		CHECK(place(1, "p") == cluster::Placement::Outcome::placed);
	}
	CHECK_EQ(founds(1), 3u);  // none after the first
	CHECK_EQ(founds(2), 0u);

	// Node 1, the coordinator (and the root), restarts with node 3 still down: its writes read the record, and
	// found nothing.
	c.stop(1);
	begin(1);
	CHECK(until([&] { return epoch(1) != 0; }, bounds::seeded_formation));
	for (int i = 0; i != 3; ++i) {
		CHECK(place(1, "p") == cluster::Placement::Outcome::placed);
	}
	CHECK_EQ(founds(1), 0u);
	CHECK_EQ(answered(), 3);
	std::printf("placed: p stays placed across node 3's stop, q's create and node 1's restart: %d found calls answered\n",
				int(answered()));

	// More copies than nodes (v0.4.0's clamp): the record holds one a node, and the answer names both counts.
	std::promise<cluster::Placement> wide;
	c[1].node->shard_map().place("wide", 2, 4, 3, &calls[0], cluster::testing::Bounds::until(rpc::Clock::now() + 10s),
								 [&wide](cluster::Placement r) { wide.set_value(std::move(r)); });
	const auto placed = wide.get_future().get();
	CHECK(placed.outcome == cluster::Placement::Outcome::placed);
	CHECK(placed.clamped.find("asks 4 copies; 3 placed") != std::string::npos);
	const auto record = await(loop, c[1].node->shard_map().record("wide", cluster::unrequested));
	REQUIRE(record.has_value());
	CHECK_EQ(record->rf, 3u);
	CHECK_EQ(record->shards.size(), 2u);
	for (const auto& s : record->shards)
		CHECK_EQ(s.members.size(), 3u);
	std::printf("placed: 4 copies asked on 3 nodes record rf %u (%s)\n", unsigned(record->rf), placed.clamped.c_str());
}


// The token join (M4): a founder's token joins an empty directory as node 2, which restarts from
// its saved identity; a wrong secret, an expired token and a used one-use token are refused by
// name, as is a revoked one, while a retry with a joined key gets its node again and spends no use.
void test_join() {
	namespace ct = kronuz::consensus::transport;
	const auto dir = std::filesystem::current_path() / ("test_join." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	auto founded = cluster::found_cluster(dir / "one", "one");
	CHECK_EQ(founded.identity.node, 1u);
	const Identity cluster = founded.identity.cluster;
	const auto options = [&](const cluster::NodeIdentity& id, const std::string& name) {
		cluster::NodeOptions o;
		o.node = id.node;
		o.cluster = id.cluster;
		o.tls = id.tls;
		o.name = name;
		o.dial = bounds::dial;
		o.boot = 2000 + id.node;
		return o;
	};
	Member one, two;
	{
		auto o = options(founded.identity, "one");
		o.root = dir / "root";
		o.founding = founded.record;
		o.found_root = true;
		one.begin(std::move(o), dir / "journal");
	}
	const auto seeds = std::vector<cluster::PeerAddress>{{"127.0.0.1", one.node->port()}};
	const auto issue = [&](std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses) {
		cluster::IssuedToken issued;
		until([&] {
			std::promise<std::optional<cluster::IssuedToken>> p;
			auto f = p.get_future();
			one.node->at_home([&] { one.node->mint_token(ttl, uses, cluster::unrequested.deadline(), [&p](std::optional<cluster::IssuedToken> t) { p.set_value(std::move(t)); }); });
			auto t = f.get();
			if (t)
				issued = std::move(*t);
			return t.has_value();
		}, bounds::token_issue);
		return issued;
	};
	const auto mint = [&](std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses) { return issue(ttl, uses).text; };
	const auto token = mint(std::nullopt, 0);
	CHECK(!token.empty());
	CHECK(ct::decode_join_token(token).cluster == cluster);
	const auto refusal = [&](const std::string& text, const char* name) -> std::string {
		try {
			cluster::join_cluster(dir / name, text, seeds, name, 5s);
		} catch (const ct::JoinRefused& e) {
			return std::string(ct::join_fault_name(e.fault)) + ":" + e.reason;
		} catch (const std::exception& e) {
			return std::string("error:") + e.what();
		}
		return "joined";
	};

	// A valid token joins an empty directory as node 2, which forms with node 1.
	const auto joined = cluster::join_cluster(dir / "two", token, seeds, "two", 10s);
	CHECK_EQ(joined.node, 2u);
	CHECK(joined.cluster == cluster);
	{
		auto o = options(joined, "two");
		o.seeds = seeds;
		two.begin(std::move(o));
	}
	CHECK(until([&] { return one.members() == 2u && two.members() == 2u && two.leader() == 1u; }, bounds::root_formation));

	// Refusals, each by name: another secret, an expired token, a one-use token used.
	auto wrong = ct::decode_join_token(token);
	wrong.secret[0] = char(wrong.secret[0] ^ 1);
	CHECK_EQ(refusal(ct::encode_join_token(wrong), "wrong"), std::string("token:token"));
	const auto brief = mint(1ms, 0);
	std::this_thread::sleep_for(20ms);
	CHECK_EQ(refusal(brief, "late"), std::string("refused:expired"));
	const auto once = mint(std::nullopt, 1);
	const auto third = cluster::join_cluster(dir / "three", once, seeds, "three", 10s);
	CHECK_EQ(third.node, 3u);
	CHECK_EQ(refusal(once, "fourth"), std::string("refused:used"));
	CHECK_EQ(refusal("DTJT0002zz", "garbled"), std::string("malformed:"));
	const auto pulled = issue(std::nullopt, 0);
	std::promise<bool> revoked;
	one.node->at_home([&] { one.node->revoke_token(pulled.id, [&revoked](bool ok) { revoked.set_value(ok); }); });
	CHECK(revoked.get_future().get());
	CHECK_EQ(refusal(pulled.text, "pulled"), std::string("refused:revoked"));
	// A retry with node 3's saved key (its certificate lost) is node 3 again, the use not spent twice.
	std::filesystem::remove(dir / "three" / "node.pem");
	const auto again = cluster::join_cluster(dir / "three", once, seeds, "three", 10s);
	CHECK_EQ(again.node, 3u);

	// A name another node holds is refused whatever its case (node 2 is `two`); a generated one is drawn again.
	const auto named_taken = [&](const char* directory, const char* name) {
		try {
			cluster::join_cluster(dir / directory, token, seeds, name, 5s);
		} catch (const ct::JoinRefused& e) {
			return std::string(ct::join_fault_name(e.fault)) + ":" + e.reason;
		}
		return std::string("joined");
	};
	CHECK_EQ(named_taken("twin", "TWO"), std::string("refused:name"));
	std::string named;
	const auto drawn = cluster::join_cluster(dir / "renamed", token, seeds, "Two", 10s, {}, [] { return std::string("fresh"); }, &named);
	CHECK_EQ(named, std::string("fresh"));
	CHECK_EQ(drawn.node, 4u);

	// Node 2 restarts from its saved identity: the same node, no token, up with node 1 again.
	two.node.reset();
	const auto saved = cluster::load_identity(dir / "two");
	CHECK(saved.has_value() && saved->node == 2u && saved->cluster == cluster);
	if (saved) {
		auto o = options(*saved, "two");
		o.seeds = seeds;
		two.begin(std::move(o));
		CHECK(until([&] { return two.members() >= 2u && two.leader() == 1u && two.standing() == Liveness::up; }, bounds::root_formation));
	}
	std::printf("join: node 2 joined and restarted; token, expired, used, malformed and revoked refused; node 3's retry is node 3\n");
	two.node.reset();
	one.node.reset();
	std::filesystem::remove_all(dir);
}


// Whether `source` is an address of this host (Linux's whole 127/8; macOS's 127.0.0.1 alone).
bool local_address(const char* source) {
	const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
	sockaddr_in a{};
	a.sin_family = AF_INET;
	const bool ok = ::inet_pton(AF_INET, source, &a.sin_addr) == 1 && ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0;
	::close(fd);
	return ok;
}

// A joiner from `source` that sent the join magic's first byte and holds its socket, opened only
// once `pool` took or refused the one before (the handshakes' pool, 2 per address until a first
// byte, never sees two at once): -1 when it could not connect.
int hold_slot(const kronuz::consensus::transport::JoinService& pool, const char* source, std::uint16_t port) {
	const auto before = pool.serving() + pool.busy();
	const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
	sockaddr_in from{}, to{};
	from.sin_family = to.sin_family = AF_INET;
	to.sin_port = htons(port);
	::inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);
	::inet_pton(AF_INET, source, &from.sin_addr);
	if (::bind(fd, reinterpret_cast<sockaddr*>(&from), sizeof from) != 0 || ::connect(fd, reinterpret_cast<sockaddr*>(&to), sizeof to) != 0 ||
		::send(fd, "D", 1, 0) != 1) {
		::close(fd);
		return -1;
	}
	until([&] { return pool.serving() + pool.busy() > before; }, bounds::join_accept);
	return fd;
}

// True once the member closed `fd` (end of stream or reset), waiting at most `wait`.
bool closed_by_member(int fd, std::chrono::milliseconds wait) {
	pollfd p{fd, POLLIN, 0};
	if (::poll(&p, 1, int(wait.count())) <= 0)
		return false;
	char c;
	return ::recv(fd, &c, 1, MSG_PEEK | MSG_DONTWAIT) <= 0;
}

void close_all(std::vector<int>& fds) {
	for (int fd : fds)
		if (fd >= 0)
			::close(fd);
	fds.clear();
}

// A14 (M4): the join pool's caps on a running member, checked by what each joiner gets.
void test_joincap() {
	const auto dir = std::filesystem::current_path() / ("test_joincap." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	auto founded = cluster::found_cluster(dir / "one", "one");
	const auto start = [&](Member& m, const char* name, std::optional<cluster::JoinOptions> joins) {
		cluster::NodeOptions o;
		o.node = founded.identity.node;
		o.cluster = founded.identity.cluster;
		o.tls = founded.identity.tls;
		o.name = name;
		o.dial = bounds::dial;
		o.root = dir / name;
		o.founding = founded.record;
		o.found_root = true;
		if (joins)
			o.joins = *joins;
		m.begin(std::move(o), dir / (std::string(name) + ".journal"));
	};
	const auto settle = [](const kronuz::consensus::transport::JoinService& pool, std::size_t n, std::chrono::milliseconds limit = bounds::join_settle) {
		return until([&] { return pool.serving() == n; }, limit);
	};
	const char* here = "127.0.0.1";
	std::vector<int> held;
	Member one;
	start(one, "one", std::nullopt);
	const auto& js = one.node->join_service();
	const auto port = one.node->port();

	// 8 joiners from one address hold their slots; the 9th is refused at once and evicts none.
	const auto opened = steady::now();
	for (int i = 0; i < 8; ++i)
		held.push_back(hold_slot(js, here, port));
	CHECK(std::count(held.begin(), held.end(), -1) == 0);
	CHECK(settle(js, 8));
	CHECK_EQ(js.delayed(), 0u);  // 8 is within a fresh address's 10 a second
	const int ninth = hold_slot(js, here, port);
	CHECK(closed_by_member(ninth, bounds::join_accept));
	::close(ninth);
	CHECK_EQ(js.busy(), 1u);
	CHECK_EQ(js.serving(), 8u);
	for (int fd : held)
		CHECK(!closed_by_member(fd, 0ms));

	// Idle slots are freed 10 s after their accept, not before, and their joiners closed.
	CHECK(until([&] { return js.serving() == 0; }, bounds::join_freed));
	CHECK(steady::now() - opened >= bounds::join_idle);
	CHECK_EQ(js.cut(), 8u);
	for (int fd : held)
		CHECK(closed_by_member(fd, 1s));
	close_all(held);

	// An address opening more than 10 a second waits. A burst of 16 from a full bucket owes a
	// delay to every joiner past 10 + 10 T, T the burst's measured length, and none to the first
	// 10; a burst too slow to owe one is retried after the bucket refills.
	bool owed = false;
	for (int round = 0; round < 5 && !owed; ++round) {
		std::this_thread::sleep_for(1100ms);  // the bucket refills to 10
		const auto before = js.delayed();
		const auto t0 = steady::now();
		for (int i = 0; i < 8; ++i)
			held.push_back(hold_slot(js, here, port));
		CHECK(settle(js, 8));
		close_all(held);
		CHECK(settle(js, 0));
		for (int i = 0; i < 8; ++i)
			held.push_back(hold_slot(js, here, port));
		CHECK(settle(js, 8));
		const double t = std::chrono::duration<double>(steady::now() - t0).count();
		const auto delayed = js.delayed() - before;
		const int bound = 15 - int(std::floor(10 + 10 * t));  // takes i > 10 + 10 T, less one
		CHECK(delayed <= 6u);
		if (bound > 0) {
			owed = true;
			CHECK(int(delayed) >= bound);
			std::printf("joincap: 16 joins from one address in %.3f s: %d owed a delay, %d delayed\n", t, bound, int(delayed));
		}
		close_all(held);
		CHECK(settle(js, 0));
	}
	CHECK(owed);
	one.node.reset();

	// 64 at once: with the per-address cap lifted, the 65th joiner is refused and the 64 stay.
	{
		Member two;
		auto lifted = cluster::join_limits();
		lifted.per_source = lifted.pool + 1;
		start(two, "two", lifted);
		const auto& pool = two.node->join_service();
		for (int i = 0; i < 64; ++i)
			held.push_back(hold_slot(pool, here, two.node->port()));
		CHECK(std::count(held.begin(), held.end(), -1) == 0);
		CHECK(settle(pool, 64));
		const int extra = hold_slot(pool, here, two.node->port());
		CHECK(closed_by_member(extra, bounds::join_accept));
		::close(extra);
		CHECK_EQ(pool.busy(), 1u);
		CHECK_EQ(pool.serving(), 64u);
		for (int fd : held)
			CHECK(!closed_by_member(fd, 0ms));
		close_all(held);
	}

	// With the real caps from 9 addresses, where this host has them (Linux's 127/8): 8 from each
	// of 8 fill the pool, and the 9th address is refused too.
	if (!local_address("127.0.0.9")) {
		std::printf("joincap: 127.0.0.9 is not local here: 64 from 8 addresses runs where 127/8 is\n");
#ifdef __linux__
		CHECK(!std::getenv("CI"));   // Linux CI routes all of 127/8; a BSD lo0 holds 127.0.0.1 alone
#endif
	} else {
		Member three;
		start(three, "three", std::nullopt);
		const auto& pool = three.node->join_service();
		const auto p = three.node->port();
		for (int a = 1; a <= 8; ++a) {
			const auto source = "127.0.0." + std::to_string(a);
			for (int i = 0; i < 8; ++i)
				held.push_back(hold_slot(pool, source.c_str(), p));
		}
		CHECK(std::count(held.begin(), held.end(), -1) == 0);
		CHECK(settle(pool, 64));
		const int extra = hold_slot(pool, "127.0.0.9", p);
		CHECK(closed_by_member(extra, bounds::join_accept));
		::close(extra);
		CHECK_EQ(pool.busy(), 1u);
		CHECK_EQ(pool.serving(), 64u);
		CHECK_EQ(pool.delayed(), 0u);
		for (int fd : held)
			CHECK(!closed_by_member(fd, 0ms));
		close_all(held);
	}
	std::printf("joincap: 8 per address, 64 at once, 10 a second, idle slots freed in 10 s\n");
	std::filesystem::remove_all(dir);
}


// A8: two foundings are two clusters; a joiner refuses a member whose CA is not its token's pin,
// and a member refuses a token of another cluster or another secret.
void test_clusters() {
	namespace ct = kronuz::consensus::transport;
	const auto dir = std::filesystem::current_path() / ("test_clusters." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	auto a = cluster::found_cluster(dir / "a", "a"), b = cluster::found_cluster(dir / "b", "b");
	CHECK(a.identity.cluster != b.identity.cluster);
	CHECK(a.record.cas != b.record.cas);
	Member one, two;
	const auto start = [&](Member& m, cluster::Founded& f, const char* root) {
		cluster::NodeOptions o;
		o.node = f.identity.node;
		o.cluster = f.identity.cluster;
		o.tls = f.identity.tls;
		o.name = root;
		o.dial = bounds::dial;
		o.root = dir / root;
		o.founding = f.record;
		o.found_root = true;
		m.begin(std::move(o), dir / (std::string(root) + ".journal"));
	};
	start(one, a, "root-a");
	start(two, b, "root-b");
	const auto mint = [&](Member& m) {
		std::string text;
		until([&] {
			std::promise<std::optional<cluster::IssuedToken>> p;
			auto f = p.get_future();
			m.node->at_home([&] { m.node->mint_token(std::nullopt, 0, cluster::unrequested.deadline(), [&p](std::optional<cluster::IssuedToken> t) { p.set_value(std::move(t)); }); });
			auto t = f.get();
			if (t)
				text = t->text;
			return t.has_value();
		}, bounds::token_issue);
		return text;
	};
	const auto ta = mint(one), tb = mint(two);
	CHECK(!ta.empty() && !tb.empty() && ta != tb);
	const auto at_b = std::vector<cluster::PeerAddress>{{"127.0.0.1", two.node->port()}};
	const auto refusal = [&](const std::string& text, const char* name) -> std::string {
		try {
			cluster::join_cluster(dir / name, text, at_b, name, 5s);
		} catch (const ct::JoinRefused& e) {
			return std::string(ct::join_fault_name(e.fault)) + ":" + e.reason;
		} catch (const std::exception& e) {
			return std::string("error:") + e.what();
		}
		return "joined";
	};
	// A's token at B: the joiner refuses a member of another cluster before its secret goes out.
	const auto a_at_b = refusal(ta, "a-at-b");
	CHECK_EQ(a_at_b.substr(0, 8), std::string("cluster:"));
	// B's cluster with A's CA pin: the joiner refuses B, whose CA is not the token's pin.
	auto pinned = ct::decode_join_token(tb);
	pinned.ca = ct::decode_join_token(ta).ca;
	CHECK_EQ(refusal(ct::encode_join_token(pinned), "pinned").substr(0, 3), std::string("ca:"));
	// B's cluster and pin with A's secret: B knows no such secret.
	auto stolen = ct::decode_join_token(tb);
	stolen.secret = ct::decode_join_token(ta).secret;
	CHECK_EQ(refusal(ct::encode_join_token(stolen), "stolen"), std::string("token:token"));
	// Each founder applies its directory at a tick after the root records it, which a mint does not wait for: the
	// directories as the refusals left them, then each holds its founder alone, as do the root's records.
	std::printf("clusters: directories after the refusals: a %zu, b %zu\n", one.members(), two.members());
	CHECK(until([&] { return one.members() == 1u && two.members() == 1u; }, bounds::root_formation));
	for (Member* m : {&one, &two}) {
		const auto [listed, recorded] = m->node->at_home([&] {
			auto* root = m->node->root();
			return std::pair{m->node->membership().directory().size(), root != nullptr ? root->members().size() : 0};
		});
		CHECK_EQ(listed, 1u);
		CHECK_EQ(recorded, 1u);
		if (listed != 1u || recorded != 1u) {
			std::printf("clusters: directory %zu, root records %zu\n", listed, recorded);
		}
	}
	std::printf("clusters: two foundings, two ids and CAs; another CA, cluster and secret refused\n");
	two.node.reset();
	one.node.reset();
	std::filesystem::remove_all(dir);
}

// The state directory's table (resolve_identity): each refusal by name, none holding the secret.
// S7: the state files a node acts on and peers see are sealed. `removed` and `admission` round-trip; a line that is not a
// whole id above the one before (`3x`, 0, a repeat, a sign, a space), a wrong or missing seal, or a flipped digit is
// refused naming the file; a founder's ca.key that is not ca.pem's key is refused naming ca.key.
void test_state_files() {
	const auto dir = std::filesystem::current_path() / ("test_state_files." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	const auto write = [&](const char* name, const std::string& text) {
		std::filesystem::create_directories(dir);
		std::ofstream(dir / name, std::ios::binary | std::ios::trunc) << text;
	};
	const auto read_text = [](const std::filesystem::path& path) {
		std::ifstream in(path, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), {});
	};
	const auto sealed = [](const std::string& body) {
		char seal[32];
		std::snprintf(seal, sizeof(seal), "crc32c %08x\n", static_cast<unsigned>(kronuz::crc32c::crc32c(body)));
		return body + seal;
	};
	const auto refusal = [&](auto load) -> std::string {
		try {
			load(dir);
		} catch (const std::exception& e) {
			return e.what();
		}
		return "loaded";
	};
	const auto names = [&](const std::string& message, const char* file) {
		return message.find((dir / file).string()) != std::string::npos && message.find("damaged") != std::string::npos;
	};
	// Absent: none. Saved: read back, sealed.
	CHECK(cluster::load_removed(dir).empty());
	CHECK_EQ(cluster::load_admission(dir), 0u);
	cluster::save_removed(dir, {2, 5, 18446744073709551615ull});
	CHECK((cluster::load_removed(dir) == std::vector<cluster::NodeId>{2, 5, 18446744073709551615ull}));
	CHECK_EQ(read_text(dir / "removed"), sealed("2\n5\n18446744073709551615\n"));
	cluster::save_removed(dir, {});
	CHECK(cluster::load_removed(dir).empty());
	cluster::save_admission(dir, 7);
	CHECK_EQ(cluster::load_admission(dir), 7u);
	// Each damaged `removed`, sealed or not, is refused naming it.
	for (const std::string body : {"3x\n", "3\n3\n", "5\n3\n", "0\n", "-1\n", " 3\n", "3 \n", "+3\n", "\n", "3\n\n", "18446744073709551616\n"}) {
		write("removed", sealed(body));
		const auto why = refusal([](const auto& d) { return cluster::load_removed(d); });
		CHECK(names(why, "removed"));
		if (!names(why, "removed"))
			std::printf("  removed %s: %s\n", body.c_str(), why.c_str());
	}
	const auto good = sealed("3\n");
	auto flipped = good;
	flipped[0] = '4';  // a flipped digit: the seal no longer matches
	for (const std::string text : {std::string("3\n"), good.substr(0, good.size() - 1), flipped, good + "3\n", std::string("crc32c 00000001\n")}) {
		write("removed", text);
		CHECK(names(refusal([](const auto& d) { return cluster::load_removed(d); }), "removed"));
	}
	for (const std::string text : {std::string("7\n"), sealed("7x\n"), sealed("7\n8\n"), sealed(""), sealed("7\n").replace(0, 1, "9")}) {
		write("admission", text);
		CHECK(names(refusal([](const auto& d) { return cluster::load_admission(d); }), "admission"));
	}
	// A founder's ca.key that is not its ca.pem's key, and a damaged ca.pem, are refused naming the file.
	std::filesystem::remove_all(dir);
	const auto founded = cluster::resolve_identity(dir, "", {}, "n", "c", 1s);
	CHECK(founded.founded);
	CHECK(cluster::founder_record(dir, "c").has_value());
	const auto other = dir / "other";
	(void)cluster::resolve_identity(other, "", {}, "n", "c", 1s);
	std::filesystem::copy_file(other / "ca.key", dir / "ca.key", std::filesystem::copy_options::overwrite_existing);
	CHECK(names(refusal([](const auto& d) { return cluster::founder_record(d, "c"); }), "ca.key"));
	std::filesystem::copy_file(other / "ca.pem", dir / "ca.pem", std::filesystem::copy_options::overwrite_existing);
	CHECK(cluster::founder_record(dir, "c").has_value());  // a matching pair loads
	auto damaged = read_text(other / "ca.pem");  // ca.key's own certificate, one character changed
	damaged[damaged.size() / 2] = damaged[damaged.size() / 2] == 'A' ? 'B' : 'A';
	write("ca.pem", damaged);
	CHECK(names(refusal([](const auto& d) { return cluster::founder_record(d, "c"); }), "ca.pem"));
	write("ca.pem", "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n");  // a block that does not decode
	CHECK(names(refusal([](const auto& d) { return cluster::founder_record(d, "c"); }), "ca.pem"));
	std::printf("state_files: removed and admission round-trip sealed; damaged lines, seals and flips refused naming the file; a foreign ca.key refused\n");
	std::filesystem::remove_all(dir);
}

// The descriptors open on `root`/records: the root group's PosixIO holds one for as long as the group
// lives; -1 where the platform names no descriptor's path.
int records_fds(const std::string& root) {
	int n = 0;
	char buf[PATH_MAX + 1];
	for (int fd = 0; fd < 4096; ++fd) {
#ifdef __APPLE__
		if (::fcntl(fd, F_GETPATH, buf) == -1)
			continue;
#else
		const auto l = ::readlink(("/proc/self/fd/" + std::to_string(fd)).c_str(), buf, PATH_MAX);
		if (l < 0)
			continue;
		buf[l] = 0;
#endif
		const std::string p(buf);
		if (p.size() >= root.size() + 8 && p.compare(0, root.size(), root) == 0 && p.compare(p.size() - 8, 8, "/records") == 0)
			++n;
	}
	return n != 0 ? n : -1;
}

// Runs `body` in a child process that ends as a left stop ends the process (_Exit): a left close's group must
// outlive the process, so nothing of the root is destroyed. The child's checks fail the case; its 77 skips it.
template <class Body> void in_child(Body body) {
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		body();
		std::fflush(nullptr);
		std::_Exit(testh::failures ? 1 : 0);
	}
	int status = 0;
	CHECK(pid > 0 && ::waitpid(pid, &status, 0) == pid);
	if (WIFEXITED(status) && WEXITSTATUS(status) == 77)
		std::exit(77);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}

// Skips the case (77) where descriptors name no path.
void need_fds(const char* name, const std::string& root) {
	if (records_fds(root) != -1)
		return;
	std::printf("%s: skipped: no descriptor names its path here\n", name);
	std::fflush(nullptr);
	std::_Exit(77);
}

// Runs `body` in a child (in_child) over a lone-voter root, opened and written once.
void left_close_case(const char* name, void (*body)(Standin&, cluster::Groups&, const std::string& root)) {
	in_child([&] {
		const auto dir = std::filesystem::current_path() / (std::string(name) + "." + std::to_string(::getpid()));
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir);
		const auto root = std::filesystem::canonical(dir).string();
		auto* groups = new cluster::Groups(dir / "groups");
		auto* s = new Standin(*groups, dir / "root", 7);
		CHECK(s->records && s->write("a"));
		if (!s->records)
			return;
		need_fds(name, root);
		body(*s, *groups, root);
	});
}

// Runs a step on the home loop and waits for it: every step posted before it has run.
void home_drained(Standin& s) {
	std::promise<void> ran;
	auto f = ran.get_future();
	asio::post(s.home, [&ran] { ran.set_value(); });
	f.wait();
}

// F1 (root-close-deadline): a close whose home step is still queued at its deadline is left: it answers
// false, and again at a second call, and once the home step runs the group is whole on its loop.
void test_close_home_late() {
	left_close_case("close_home_late", [](Standin& s, cluster::Groups&, const std::string& root) {
		const int before = records_fds(root);
		std::promise<void> go;
		auto held = go.get_future().share();
		asio::post(s.home, [held] { held.wait(); });
		const auto t0 = std::chrono::steady_clock::now();
		const bool closed = s.records->close(t0 + 200ms);
		const auto took = std::chrono::steady_clock::now() - t0;
		go.set_value();
		home_drained(s);
		const int after = records_fds(root);
		std::printf("close_home_late: close answered %d in %lld ms; records fds %d before, %d after the home step ran\n", int(closed),
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()), before, after);
		CHECK(!closed);
		CHECK(took >= 200ms && took < 2s);  // its deadline, then left
		CHECK(!s.records->close());  // a second close answers the first one's leave
		CHECK_EQ(after, before);  // left on its loop, never destroyed
	});
}

// Holds the thread of the loop `on` until `go` answers; `holding` answers once it does.
task::task<void> hold_loop(task::scheduler_ref on, std::shared_ptr<std::promise<void>> holding, std::shared_future<void> go) {
	co_await task::schedule_on{on};
	holding->set_value();
	go.wait();
}

// F1 (strata-pin-leave-rows): a close whose group close is still queued on the group's loop at its deadline is
// left: it answers false, and again at a second call, and once the loop runs the close the group is whole on it.
void test_close_loop_late() {
	left_close_case("close_loop_late", [](Standin& s, cluster::Groups& groups, const std::string& root) {
		const int before = records_fds(root);
		const auto on = groups.loop_of(7).scheduler();
		auto holding = std::make_shared<std::promise<void>>();
		auto held = holding->get_future();
		std::promise<void> go;
		auto released = go.get_future().share();
		task::spawn(on, hold_loop(on, holding, released), [](std::exception_ptr) {});
		held.wait();
		std::thread releaser([&go] {
			std::this_thread::sleep_for(1s);  // past the close's deadline: a close that waits on the loop answers late
			go.set_value();
		});
		const auto t0 = std::chrono::steady_clock::now();
		const bool closed = s.records->close(t0 + 200ms);
		const auto took = std::chrono::steady_clock::now() - t0;
		releaser.join();
		std::promise<void> ran;
		auto drained = ran.get_future();
		task::spawn(on, [](task::scheduler_ref at, std::promise<void>& r) -> task::task<void> {
			co_await task::schedule_on{at};
			r.set_value();
		}(on, ran), [](std::exception_ptr) {});
		drained.wait();
		const int after = records_fds(root);
		std::printf("close_loop_late: close answered %d in %lld ms; records fds %d before, %d after the loop ran\n", int(closed),
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()), before, after);
		CHECK(!closed);
		CHECK(took >= 200ms && took < 1s);  // its deadline, then left
		CHECK(!s.records->close());  // a second close answers the first one's leave
		CHECK_EQ(after, before);  // left on its loop, never destroyed
	});
}

// A closed node's quiesce past its deadline keeps its own root open; unbind, here with no deadline, closes it:
// quiesce and unbind answer true and the root's group is gone. The process's unbind takes the stop's deadline, whose
// last slice is its own (unbind-reserve in test_cert_renewal.cc).
void test_closed_unbind() {
	in_child([] {
		Cluster c(false, false, 1);
		auto closed = c.options(1);
		closed.closed = true;
		c[1].begin(std::move(closed), c.journal(1));
		auto& node = *c[1].node;
		CHECK(until([&] { auto r = node.root()->replica(); return r && r->leader; }, bounds::root_election));
		const auto root = std::filesystem::canonical(c.dir / "root1").string();
		need_fds("closed_unbind", root);
		const int before = records_fds(root);
		const auto t0 = std::chrono::steady_clock::now();
		const bool quiesced = node.quiesce(t0);  // a spent deadline: the closed node's root is not closed here
		const bool unbound = node.unbind();
		const auto took = std::chrono::steady_clock::now() - t0;
		const int after = records_fds(root);
		std::printf("closed_unbind: quiesce %d, unbind %d in %lld ms; records fds %d before, %d after\n", int(quiesced), int(unbound),
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()), before, after);
		CHECK(quiesced);
		CHECK(unbound);
		CHECK_EQ(after, -1);  // closed: no descriptor left on its records
	});
}

// A cut's prefixes of founding and joining (docs/design/cluster-membership.md, "Commands and directory states"): a
// torn founding (ca.key, no node.pem) founds a fresh cluster of one again without a token, and is discarded before
// a join with one; a torn join (a join key, no node.pem) still refuses naming the token; a whole identity loads.
void resolve_torn() {
	namespace ct = kronuz::consensus::transport;
	const auto dir = std::filesystem::current_path() / ("test_torn_founding." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	const std::vector<cluster::PeerAddress> none;
	const auto read_text = [](const std::filesystem::path& path) {
		std::ifstream in(path, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(in), {});
	};
	const auto resolve = [&](const std::filesystem::path& d, const std::string& token, cluster::Resolved& r) -> std::string {
		try {
			r = cluster::resolve_identity(d, token, none, "n", "c", 1s);
		} catch (const std::exception& e) {
			return e.what();
		}
		return "ran";
	};
	const auto whole = dir / "whole";
	cluster::Resolved first;
	CHECK_EQ(resolve(whole, "", first), std::string("ran"));
	CHECK(first.founded && first.identity.node == 1u);
	// Lays out `files` copied from the whole founding, each `name` or a staged `name.new` (renamed or not yet).
	const auto lay = [&](const std::filesystem::path& d, const std::vector<const char*>& files) {
		std::filesystem::create_directories(d);
		for (const std::string name : files) {
			const auto from = name.ends_with(".new") ? name.substr(0, name.size() - 4) : name;
			std::filesystem::copy_file(whole / from, d / name);
		}
	};
	// Founding: ca.key published (renamed, the directory synced), then Joined::save's node.key and ca.pem renamed
	// in either order, the directory synced, node.pem renamed. Each prefix with ca.key and no node.pem founds again.
	const std::vector<std::vector<const char*>> torn = {
		{"ca.key"},
		{"ca.key", "node.key.new", "ca.pem.new", "node.pem.new"},
		{"ca.key", "node.key", "ca.pem.new", "node.pem.new"},
		{"ca.key", "ca.pem", "node.key.new", "node.pem.new"},
		{"ca.key", "node.key", "ca.pem", "node.pem.new"},
		{"ca.key", "node.key", "ca.pem"},
	};
	int n = 0;
	for (const auto& files : torn) {
		const auto d = dir / ("torn" + std::to_string(n++));
		lay(d, files);
		cluster::Resolved r;
		const auto why = resolve(d, "", r);
		CHECK_EQ(why, std::string("ran"));
		if (why != "ran")
			std::printf("  torn founding %d: %s\n", n - 1, why.c_str());
		CHECK(r.founded && !r.joined && r.identity.node == 1u && r.identity.cluster != first.identity.cluster);
		cluster::Resolved again;
		CHECK_EQ(resolve(d, "", again), std::string("ran"));
		CHECK(!again.founded && again.identity.node == 1u && again.identity.cluster == r.identity.cluster);
		const auto record = cluster::founder_record(d, "c");  // ca.key is the fresh CA's
		CHECK(record.has_value() && record->cas.size() == 1u && record->cas[0].key == read_text(d / "ca.key"));
		CHECK(read_text(d / "ca.key") != read_text(whole / "ca.key"));
	}
	// A torn founding with a token: discarded before the join, which then fails for want of a seed; nothing of the
	// torn cluster stays, so the next start without a token founds.
	ct::JoinToken token{first.identity.cluster, {}, std::string(ct::join_secret_bytes, 's')};
	token.cluster[0] = char(token.cluster[0] ^ 1);
	{
		const auto d = dir / "torn_token";
		lay(d, {"ca.key", "node.key", "ca.pem"});
		cluster::Resolved r;
		const auto why = resolve(d, ct::encode_join_token(token), r);
		CHECK(why.find("no seed") != std::string::npos);
		CHECK(!std::filesystem::exists(d / "ca.key") && !std::filesystem::exists(d / "node.key") && !std::filesystem::exists(d / "ca.pem"));
		CHECK_EQ(resolve(d, "", r), std::string("ran"));
		CHECK(r.founded && r.identity.node == 1u);
	}
	// Joining: save_join_key's node.key, then Joined::save's node.key, ca.pem and node.pem. Each prefix with the key
	// and no node.pem refuses without a token as today, the directory untouched.
	const auto key = ct::fresh_join_key();
	n = 0;
	for (const bool ca : {false, true}) {
		const auto d = dir / ("join" + std::to_string(n++));
		std::filesystem::create_directories(d);
		{
			kronuz::journal::PosixIO io(d, {kronuz::journal::FlushMode::full});
			ct::save_join_key(io, key);
		}
		if (ca)
			std::filesystem::copy_file(whole / "ca.pem", d / "ca.pem");
		cluster::Resolved r;
		const auto why = resolve(d, "", r);
		CHECK(why.find("refused: token (" + d.string() + " holds a join key and no certificate") != std::string::npos);
		CHECK(read_text(d / "node.key") == key && !std::filesystem::exists(d / "node.pem"));
		CHECK(std::filesystem::exists(d / "ca.pem") == ca);
	}
	// A whole founding loads as itself.
	{
		const auto d = dir / "loaded";
		lay(d, {"ca.key", "node.key", "ca.pem", "node.pem"});
		cluster::Resolved r;
		CHECK_EQ(resolve(d, "", r), std::string("ran"));
		CHECK(!r.founded && r.identity.node == 1u && r.identity.cluster == first.identity.cluster);
		CHECK(read_text(d / "ca.key") == read_text(whole / "ca.key"));
	}
	std::printf("resolve: %zu torn foundings found again, one discarded before a join; 2 torn joins refused; a whole one loads\n", torn.size());
	std::filesystem::remove_all(dir);
}

void test_resolve() {
	namespace ct = kronuz::consensus::transport;
	const auto dir = std::filesystem::current_path() / ("test_resolve." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	const std::vector<cluster::PeerAddress> none;
	const auto error = [&](const std::filesystem::path& d, const std::string& token) -> std::string {
		try {
			cluster::resolve_identity(d, token, none, "n", "c", 1s);
		} catch (const std::exception& e) {
			return e.what();
		}
		return "ran";
	};
	// Nothing and no token founds; a saved identity runs as itself.
	auto first = cluster::resolve_identity(dir / "a", "", none, "n", "c", 1s);
	CHECK(first.founded && !first.joined && first.identity.node == 1u);
	auto again = cluster::resolve_identity(dir / "a", "", none, "n", "c", 1s);
	CHECK(!again.founded && again.identity.cluster == first.identity.cluster);
	// A member ignores a token of its own cluster.
	ct::JoinToken own{first.identity.cluster, {}, std::string(ct::join_secret_bytes, 's')};
	auto member = cluster::resolve_identity(dir / "a", ct::encode_join_token(own), none, "n", "c", 1s);
	CHECK(!member.joined && member.identity.node == 1u);
	// Another cluster's token at a member: refused naming both ids.
	ct::JoinToken foreign{first.identity.cluster, {}, std::string(ct::join_secret_bytes, '\x5a')};
	foreign.cluster[0] = char(foreign.cluster[0] ^ 2);
	const auto text = ct::encode_join_token(foreign);
	const auto e1 = error(dir / "a", text);
	CHECK(e1.find("refused: cluster") != std::string::npos);
	CHECK(e1.find(cluster::hex(first.identity.cluster)) != std::string::npos);
	CHECK(e1.find(cluster::hex(foreign.cluster)) != std::string::npos);
	// A malformed token: refused naming it, never founding.
	const auto e2 = error(dir / "b", "DTJT0002nothex");
	CHECK(e2.find("refused: malformed") != std::string::npos);
	CHECK(!std::filesystem::exists(dir / "b" / "node.pem"));
	// A token with no seed to ask: never founds.
	const auto e3 = error(dir / "c", text);
	CHECK(e3.find("no seed") != std::string::npos);
	CHECK(!std::filesystem::exists(dir / "c" / "node.pem"));
	// A saved key and no certificate, no token: refused naming the token.
	std::filesystem::create_directories(dir / "d");
	{
		kronuz::journal::PosixIO io(dir / "d", {kronuz::journal::FlushMode::full});
		ct::save_join_key(io, ct::fresh_join_key());
	}
	const auto e4 = error(dir / "d", "");
	CHECK(e4.find("refused: token") != std::string::npos);
	CHECK(!std::filesystem::exists(dir / "d" / "node.pem"));
	// No message holds the secret, in text or in hex.
	std::string secret_hex;
	for (unsigned char c : foreign.secret)
		secret_hex += "0123456789abcdef"[c >> 4], secret_hex += "0123456789abcdef"[c & 15];
	for (const auto& e : {e1, e2, e3, e4})
		CHECK(e.find(text) == std::string::npos && e.find(secret_hex) == std::string::npos && e.find(foreign.secret) == std::string::npos);
	std::printf("resolve: founds, runs, ignores its own token; cluster, malformed, no seed and token refused by name\n");
	std::filesystem::remove_all(dir);
	resolve_torn();
}

// The local socket: mode 0600, its owner's routes, anyone else refused 403 before any route runs.
void test_socket() {
	const auto dir = std::filesystem::current_path() / ("test_socket." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);
	const auto path = std::filesystem::relative(dir / "s.sock");
	std::atomic<int> routed{0};
	const auto handler = [&](cluster::ControlRequest r, std::function<void(cluster::ControlAnswer)> done) {
		++routed;
		done({200, r.method + " " + r.path + " uses=" + r.query["uses"] + "\n"});
	};
	{
		cluster::ControlSocket mine(path, handler, ::geteuid());
		mine.start();
		struct stat st {};
		CHECK(::stat(path.c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
		const auto a = cluster::control_call(path, "POST", "/:cluster/tokens?ttl=1h&uses=2");
		CHECK_EQ(a.status, 200);
		CHECK_EQ(a.body, std::string("POST /:cluster/tokens uses=2\n"));
		CHECK_EQ(routed.load(), 1);
	}
	CHECK(!std::filesystem::exists(path));
	{
		// Another uid's socket: this process is "another user" to it.
		cluster::ControlSocket theirs(path, handler, ::geteuid() + 1);
		theirs.start();
		const auto a = cluster::control_call(path, "GET", "/:cluster/tokens");
		CHECK_EQ(a.status, 403);
		CHECK(a.body.find("answers uid " + std::to_string(::geteuid() + 1) + " only") != std::string::npos);
		CHECK_EQ(routed.load(), 1);
	}
	{
		cluster::ControlSocket mine(path, handler, ::geteuid());
		mine.start();
		const auto a = cluster::control_call(path, "GET", "/:cluster/tokens?" + std::string(cluster::max_control_request, 'x'));
		CHECK_EQ(a.status, 400);
		CHECK_EQ(routed.load(), 1);
	}
	CHECK_EQ(cluster::control_call(path, "GET", "/").status, 0);
	std::printf("socket: 0600, its owner's routes, another uid 403, a long request 400, gone at stop\n");
	std::filesystem::remove_all(dir);
}
// The root leader's copy names it for up to a refresh after its replica handed the lead off (its leave): a record
// read at it in that window is asked again, as a failed ask of a gone leader is, and never answers unknown.
void test_root_read_handoff() {
	using Outcome = membership::RootRead::Outcome;
	Loop loop;  // outlives the nodes, whose loops resume this test's awaits on it
	loop.start();
	constexpr NodeId size = 4;
	Cluster c(false, false, size, true);
	std::set<NodeId> all;
	for (NodeId n = 1; n <= size; ++n) {
		c.start(n);
		all.insert(n);
	}
	CHECK(until([&] { return voters_of(c[1]).size() == 3 && root_is(c, all, voters_of(c[1])); }, bounds::root_growth));
	const auto lead = [&]() -> NodeId {
		for (NodeId n = 1; n <= size; ++n)
			if (const auto r = c[n].node->root()->replica(); r && r->voter && r->leader)
				return n;
		return 0;
	};
	NodeId leaving = 0;
	CHECK(until([&] { return (leaving = lead()) != 0 && c[leaving].node->at_home([&] { return c[leaving].node->root()->leader(); }) == leaving; },
				bounds::root_election + bounds::leader_change));
	if (leaving == 0)
		return;
	const auto h = await(loop, c[leaving].node->shard_map().create("h", 1, 1, cluster::unrequested));
	REQUIRE(h);
	std::atomic<bool> retired{false}, stop{false};
	c[leaving].node->on_retired = [&] { retired = true; };
	std::atomic<int> present{0}, unknown{0}, other{0};
	std::thread reader([&] {
		while (!stop.load()) {
			const auto r = await(loop, c[leaving].node->shard_map().read("h", cluster::unrequested));
			if (retired.load())
				break;  // a retired node reads through no root of its own
			++(r.outcome == Outcome::present ? present : unknown);
			// h's record: its shard's group and attributes (a leave may move its members, never its group).
			if (r.outcome == Outcome::present &&
				!(r.record && r.record->attributes == h->attributes && r.record->shards.size() == h->shards.size() &&
				  r.record->shards.front().group == h->shards.front().group))
				++other;
		}
	});
	std::promise<rpc::DepartureAnswer> left;
	c[leaving].node->at_home([&] { c[leaving].node->leave([&](rpc::DepartureAnswer a) { left.set_value(a); }); });
	const auto answer = left.get_future().get();
	// The lead moved, and the leaving node's copy names the new leader: its window passed.
	CHECK(until([&] {
		const NodeId now = lead();
		return retired.load() || (now != 0 && now != leaving && c[leaving].node->at_home([&] { return c[leaving].node->root()->leader(); }) == now);
	}, bounds::root_growth));
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	stop = true;
	reader.join();
	std::printf("root_read_handoff: node %llu left (%s): %d reads present, %d unknown\n", static_cast<unsigned long long>(leaving),
				rpc::name(answer.state), present.load(), unknown.load());
	CHECK_GT(present.load(), 0);
	CHECK_EQ(unknown.load(), 0);
	CHECK_EQ(other.load(), 0);
}

// The write side of root_read_handoff: an attributes replace at its path's stamp and a create, asked through the
// window the leaving leader's copy lags its replica, are refused before they are proposed and asked again, so each
// answers its outcome: the replace applied (the record names its attributes, past the stamp's version), the create its
// record. Writers at the leaving node take the leader branch; writers at another node ask it, and its `serve` answers
// them not_leader (counted), never unavailable.
void test_root_write_handoff() {
	using Outcome = membership::RootRead::Outcome;
	using Wrote = membership::AttributesAnswer::Outcome;
	Loop loop;  // outlives the nodes, whose loops resume this test's awaits on it
	loop.start();
	constexpr NodeId size = 4;
	Cluster c(false, false, size, true);
	std::set<NodeId> all;
	for (NodeId n = 1; n <= size; ++n) {
		c.start(n);
		all.insert(n);
	}
	CHECK(until([&] { return voters_of(c[1]).size() == 3 && root_is(c, all, voters_of(c[1])); }, bounds::root_growth));
	const auto lead = [&]() -> NodeId {
		for (NodeId n = 1; n <= size; ++n)
			if (const auto r = c[n].node->root()->replica(); r && r->voter && r->leader)
				return n;
		return 0;
	};
	NodeId leaving = 0;
	CHECK(until([&] { return (leaving = lead()) != 0 && c[leaving].node->at_home([&] { return c[leaving].node->root()->leader(); }) == leaving; },
				bounds::root_election + bounds::leader_change));
	if (leaving == 0)
		return;
	const NodeId far = leaving == 1 ? 2 : 1;  // stays; its copy names the leaving leader until the lead moves
	CHECK(until([&] { return c[far].node->at_home([&] { return c[far].node->root()->leader(); }) == leaving; }, bounds::root_growth));
	const auto h = await(loop, c[leaving].node->shard_map().create("h", 1, 1, cluster::unrequested));
	const auto g = await(loop, c[far].node->shard_map().create("g", 1, 1, cluster::unrequested));
	REQUIRE(h);
	REQUIRE(g);
	const auto within = [] { return rpc::Clock::now() + std::chrono::seconds(6); };
	std::atomic<bool> retired{false}, stop{false};
	c[leaving].node->on_retired = [&] { retired = true; };
	std::atomic<int> unknown{0}, other{0};
	std::mutex misses_mutex;
	std::vector<std::string> misses;  // each unknown or other: which ask, and how long it took
	const auto miss = [&](std::atomic<int>& count, const std::string& what, rpc::Clock::time_point since) {
		++count;
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(rpc::Clock::now() - since).count();
		std::lock_guard lock(misses_mutex);
		misses.push_back(what + " in " + std::to_string(ms) + " ms");
	};
	struct Side {
		NodeId node;
		std::string path, prefix;
		decltype(h->shards.front().group) group;  // its path's: a leave may move the shard's members, never its group
		std::atomic<int> replaced{0}, created{0};
	};
	Side sides[2] = {{leaving, "h", "c", h->shards.front().group}, {far, "g", "f", g->shards.front().group}};
	std::vector<std::thread> writers;
	for (auto& each : sides) {
		Side* const side = &each;
		const bool leaves = side->node == leaving;
		auto* const map = &c[side->node].node->shard_map();
		const std::string at = " at node " + std::to_string(side->node);
		// One writer of each path, so each replace is at the stamp its read named: an unknown, a conflict or a wrong
		// record fails.
		writers.emplace_back([&, side, map, leaves, at] {
			for (int i = 0; !stop.load(); ++i) {
				auto since = rpc::Clock::now();
				const auto read = await(loop, map->stamped(side->path, within()));
				if (leaves && retired.load())
					break;  // a retired node asks through no root of its own
				if (read.outcome != Outcome::present || !read.record || read.record->shards.empty()) {
					miss(read.outcome == Outcome::unknown ? unknown : other, (read.outcome == Outcome::unknown ? "read unknown" : "read other") + at, since);
					continue;
				}
				since = rpc::Clock::now();
				const auto mine = "w" + std::to_string(i);
				const strata::placement::namespace_stamp stamp{read.record->shards.front().group, read.version};
				const auto a = await(loop, map->replace_attributes(side->path, stamp, mine, within()));
				if (leaves && retired.load())
					break;
				if (a.outcome == Wrote::unknown)
					miss(unknown, "replace unknown" + at, since);
				else if (a.outcome == Wrote::applied && a.current.record && a.current.record->attributes == mine && a.current.version > read.version &&
						 a.current.record->shards.front().group == side->group)
					++side->replaced;
				else
					miss(other, (a.outcome == Wrote::conflict ? "replace conflict" : "replace other") + at, since);
			}
		});
		// Creates of fresh paths, each answering its own record: one shard, a group neither h nor g has.
		writers.emplace_back([&, side, map, leaves, at] {
			for (int i = 0; !stop.load(); ++i) {
				const auto since = rpc::Clock::now();
				const auto r = await(loop, map->create(side->prefix + std::to_string(i), 1, 1, cluster::unrequested));
				if (leaves && retired.load())
					break;
				if (!r)
					miss(unknown, "create unknown" + at, since);
				else if (r->shards.size() == 1 && r->shards.front().group != h->shards.front().group && r->shards.front().group != g->shards.front().group)
					++side->created;
				else
					miss(other, "create other" + at, since);
			}
		});
	}
	std::promise<rpc::DepartureAnswer> left;
	c[leaving].node->at_home([&] { c[leaving].node->leave([&](rpc::DepartureAnswer a) { left.set_value(a); }); });
	const auto answer = left.get_future().get();
	// The lead moved, and the leaving node's copy names the new leader: its window passed.
	CHECK(until([&] {
		const NodeId now = lead();
		return retired.load() || (now != 0 && now != leaving && c[leaving].node->at_home([&] { return c[leaving].node->root()->leader(); }) == now);
	}, bounds::root_growth));
	std::this_thread::sleep_for(std::chrono::milliseconds(300));
	stop = true;
	for (auto& w : writers)
		w.join();
	const auto served = c[leaving].node->shard_map().served_unplaced();
	std::printf("root_write_handoff: node %llu left (%s): at it %d replaced, %d created; at node %llu %d replaced, %d created, "
				"%llu of its asks served unplaced; %d unknown, %d other\n",
				static_cast<unsigned long long>(leaving), rpc::name(answer.state), sides[0].replaced.load(), sides[0].created.load(),
				static_cast<unsigned long long>(far), sides[1].replaced.load(), sides[1].created.load(), static_cast<unsigned long long>(served),
				unknown.load(), other.load());
	for (const auto& m : misses)
		std::printf("  %s\n", m.c_str());
	for (const auto& side : sides) {
		CHECK_GT(side.replaced.load(), 0);
		CHECK_GT(side.created.load(), 0);
	}
	CHECK_GT(served, 0u);  // node far's asks reached the leaving node's `serve` in its window
	CHECK_EQ(unknown.load(), 0);
	CHECK_EQ(other.load(), 0);
}

// Writes in flight at the root leader (3 nodes, node 1 leads): each round, writers at nodes 1 and 2, released at once,
// replace a fresh path's attributes at the stamp they all read, then create one more path. A replace refused against
// another's write not applied yet is decided: one applies, every other is a conflict naming that one's record; every
// create answers the same record. None is unknown, none answers no record.
void test_root_write_inflight() {
	using Wrote = membership::AttributesAnswer::Outcome;
	Loop loop;  // outlives the nodes, whose loops resume this test's awaits on it
	loop.start();
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	const auto within = [] { return rpc::Clock::now() + std::chrono::seconds(6); };
	constexpr int writers = 8, rounds = 12;
	int applied_total = 0, conflicts = 0, unknown = 0, wrong = 0, creates = 0, absent = 0;
	for (int round = 0; round < rounds; ++round) {
		const std::string path = "t" + std::to_string(round), made = "u" + std::to_string(round);
		REQUIRE(await(loop, c[2].node->shard_map().create(path, 1, 1, cluster::unrequested)));
		const auto held = await(loop, c[1].node->shard_map().stamped(path, within()));
		REQUIRE(held.outcome == membership::RootRead::Outcome::present);
		std::vector<membership::AttributesAnswer> answers(writers);
		std::vector<std::optional<strata::placement::namespace_record>> records(writers);
		std::mutex m;
		std::condition_variable cv;
		int phase = 0;  // 1 releases the replaces, 2 the creates
		std::vector<std::thread> threads;
		for (int k = 0; k < writers; ++k) {
			threads.emplace_back([&, k] {
				auto& map = c[k % 2 == 0 ? 1 : 2].node->shard_map();
				{
					std::unique_lock lock(m);
					cv.wait(lock, [&] { return phase >= 1; });
				}
				answers[k] = await(loop, map.replace_attributes(path, held.stamp(), "a" + std::to_string(k), within()));
				{
					std::unique_lock lock(m);
					cv.wait(lock, [&] { return phase >= 2; });
				}
				records[k] = await(loop, map.create(made, 1, 1, cluster::unrequested));
			});
		}
		const auto release = [&](int to) {
			{
				std::lock_guard lock(m);
				phase = to;
			}
			cv.notify_all();
		};
		release(1);
		std::this_thread::sleep_for(std::chrono::milliseconds(500));  // the replaces end well before
		release(2);
		for (auto& t : threads)
			t.join();
		int winner = -1, applied = 0;
		for (int k = 0; k < writers; ++k)
			if (answers[k].outcome == Wrote::applied) {
				++applied;
				winner = k;
			}
		applied_total += applied;
		if (applied != 1) {
			std::printf("  round %d: %d applied\n", round, applied);
			++wrong;
		}
		for (int k = 0; k < writers; ++k) {
			const auto& a = answers[k];
			const bool named = a.current.record && winner >= 0 && a.current.record->attributes == "a" + std::to_string(winner) &&
							   a.current.version > held.version && a.current.record->shards.front().group == held.record->shards.front().group;
			if (a.outcome == Wrote::unknown) {
				std::printf("  round %d: replace %d at node %d unknown\n", round, k, k % 2 == 0 ? 1 : 2);
				++unknown;
			} else if (!named) {
				std::printf("  round %d: replace %d names another record\n", round, k);
				++wrong;
			} else if (a.outcome == Wrote::conflict) {
				++conflicts;
			}
		}
		for (int k = 0; k < writers; ++k) {
			if (!records[k]) {
				std::printf("  round %d: create %d at node %d answered no record\n", round, k, k % 2 == 0 ? 1 : 2);
				++absent;
			} else if (records[k] != records[0]) {
				std::printf("  round %d: create %d answered another record\n", round, k);
				++wrong;
			} else {
				++creates;
			}
		}
	}
	std::printf("root_write_inflight: %d rounds of %d writers: %d applied, %d conflicts, %d unknown; %d creates answered "
				"the record, %d no record; %d wrong\n",
				rounds, writers, applied_total, conflicts, unknown, creates, absent, wrong);
	CHECK_EQ(unknown, 0);
	CHECK_EQ(absent, 0);
	CHECK_EQ(wrong, 0);
	CHECK_EQ(applied_total, rounds);
}

// The root's lead moving, its replicas staying (root of 3): `take` empties the view of the node that gains the lead
// and of the one that loses it. A record planted in each follower's view is gone at the new leader once it reads
// itself leader, which then answers the root's record; with its last peer stopped it steps down, and the record
// planted again is gone there too, its read unknown.
void test_view_lead_gain() {
	using Outcome = membership::RootRead::Outcome;
	Loop loop;  // outlives the nodes, whose loops resume this test's awaits on it
	loop.start();
	constexpr NodeId size = 3;
	Cluster c(false, false, size, true);
	std::set<NodeId> all;
	for (NodeId n = 1; n <= size; ++n) {
		c.start(n);
		all.insert(n);
	}
	CHECK(until([&] { return voters_of(c[1]).size() == 3 && root_is(c, all, voters_of(c[1])); }, bounds::root_growth));
	const auto leads = [&](NodeId n) { return c[n].node->at_home([&] { return c[n].node->root()->leader(); }) == n; };
	const auto lead = [&]() -> NodeId {
		for (NodeId n = 1; n <= size; ++n)
			if (c[n].node && leads(n))
				return n;
		return 0;
	};
	NodeId first = 0;
	CHECK(until([&] { return (first = lead()) != 0; }, bounds::root_election + bounds::leader_change));
	REQUIRE(first != 0);
	REQUIRE(await(loop, c[first].node->shard_map().create("p", 1, 1, cluster::unrequested)));
	const auto real = at_root<membership::RootRead>(c[first], [](auto& root, auto done) { root.index_at("p", cluster::unrequested.deadline(), done); });
	REQUIRE(real.outcome == Outcome::present);
	// Past two refreshes every replica applied the create, so nothing later erases p.
	std::this_thread::sleep_for(600ms);
	const auto key = membership::ViewKey{"p"};
	const auto plant = [&](NodeId n) {
		auto stale = *real.record;
		stale.attributes = "stale";
		const auto& view = c[n].node->root()->view();
		return view->try_insert(key, std::make_shared<const membership::Kept>(membership::Kept{stale, real.version + 1000}), view->generation());
	};
	const auto held = [&](NodeId n) { return c[n].node->root()->view()->get(key).has_value(); };
	std::vector<NodeId> followers;
	for (NodeId n = 1; n <= size; ++n)
		if (n != first) {
			REQUIRE(plant(n));
			followers.push_back(n);
		}
	c.stop(first);
	NodeId next = 0;
	CHECK(until([&] {
		for (const auto n : followers)
			if (leads(n))
				return (next = n) != 0;
		return false;
	}, bounds::root_election + bounds::leader_change));
	REQUIRE(next != 0);
	CHECK(!held(next));
	const auto gained = await(loop, c[next].node->shard_map().stamped("p", cluster::rpc::Clock::now() + std::chrono::seconds(6)));
	REQUIRE(gained.outcome == Outcome::present);
	CHECK_EQ(gained.version, real.version);
	CHECK(gained.record == real.record);

	// The loss: node `next`'s last peer stopped, CheckQuorum steps it down; its replica stays.
	const NodeId peer = followers[0] == next ? followers[1] : followers[0];
	REQUIRE(plant(next));
	c.stop(peer);
	CHECK(until([&] { return !leads(next); }, bounds::root_election + bounds::leader_change));
	CHECK(c[next].node->root()->replica().has_value());
	CHECK(!held(next));
	const auto lost = await(loop, c[next].node->shard_map().stamped("p", cluster::rpc::Clock::now() + std::chrono::seconds(1)));
	CHECK(lost.outcome == Outcome::unknown);
	CHECK(!lost.record.has_value());
	std::printf("view_lead_gain: node %llu gained the lead (version %llu, planted %llu), then lost it\n",
				static_cast<unsigned long long>(next), static_cast<unsigned long long>(gained.version),
				static_cast<unsigned long long>(real.version + 1000));
}

// A write's answer at a coordinator holding no replica (node 2; node 1 alone hosts the root) empties the path in its
// view: a read right after names the write's version and attributes, not the record its fill held from before.
void test_view_write_answer() {
	using Outcome = membership::RootRead::Outcome;
	Loop loop;  // outlives the nodes, whose loops resume this test's awaits on it
	loop.start();
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	auto& two = c[2];
	auto& map = two.node->shard_map();
	const auto soon = [] { return cluster::rpc::Clock::now() + std::chrono::seconds(6); };
	const auto cached = [&] { return two.node->at_home([&] { return map.cached(); }); };
	const auto epoch = [&](Member& m) { return m.node->at_home([&] { return m.node->membership().root_epoch(); }); };
	REQUIRE(two.node->root() == nullptr || !two.node->root()->replica());
	REQUIRE(await(loop, map.create("w", 1, 1, cluster::unrequested)));
	// Past two root refreshes node 2's epoch is at or past the create, so no later keepalive names w.
	std::this_thread::sleep_for(600ms);
	CHECK(until([&] { return epoch(two) == epoch(c[1]); }, bounds::record_change));
	const auto held = await(loop, map.stamped("w", soon()));
	REQUIRE(held.outcome == Outcome::present);
	CHECK_EQ(cached(), 1u);
	const auto answer = await(loop, map.replace_attributes("w", held.stamp(), "W", soon()));
	REQUIRE(answer.outcome == membership::AttributesAnswer::Outcome::applied);
	const auto now = await(loop, map.stamped("w", soon()));
	REQUIRE(now.outcome == Outcome::present);
	CHECK_EQ(now.version, answer.current.version);
	CHECK_NE(now.version, held.version);
	CHECK(now.record->attributes == "W");
	std::printf("view_write_answer: version %llu, then %llu at the answer\n", (unsigned long long)held.version,
				(unsigned long long)now.version);
}

// A read held at the root's leader ends by its asker's deadline (D6, A3 N-g). Each root read waits HELD in the
// held-read seam unless its token ends it first: a lookup at the leader (node 1) ends by its own deadline, and one
// node 2 asks of it by RPC ends there by the call's deadline (rpc_entry), not a fresh budget. The refresh's and
// repair's reads, by the loop's stop, wait HELD and are never ended in the test.
void test_root_read_deadline() {
	using Outcome = membership::RootRead::Outcome;
	constexpr auto HELD = std::chrono::seconds(3);
	constexpr auto BUDGET = std::chrono::milliseconds(300);
	constexpr auto SLACK = std::chrono::milliseconds(500);
	Loop loop;  // outlives the nodes, whose loops resume this test's awaits on it
	loop.start();
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	REQUIRE(await(loop, c[1].node->shard_map().create("d", 1, 1, cluster::unrequested)));
	std::mutex mutex;
	std::vector<steady::time_point> ended;  // each held read its token ended, when
	membership::held_read = [&](task::cancel_token token) -> task::task<void> {
		if (!co_await task::sleep_for(HELD, token)) {
			std::lock_guard hold(mutex);
			ended.push_back(steady::now());
		}
	};
	const auto ended_within = [&](steady::time_point from) {
		std::lock_guard hold(mutex);
		return std::count_if(ended.begin(), ended.end(), [&](auto at) { return at >= from && at <= from + BUDGET + SLACK; });
	};
	for (const NodeId at : {NodeId(1), NodeId(2)}) {
		const auto start = steady::now();
		const auto r = await(loop, c[at].node->shard_map().read("d", cluster::testing::Bounds::until(start + BUDGET)));
		const auto took = steady::now() - start;
		std::this_thread::sleep_for(SLACK);
		const auto count = ended_within(start);
		std::printf("root_read_deadline: at node %llu %s in %lld ms, %ld held reads ended by their token\n",
					static_cast<unsigned long long>(at), r.outcome == Outcome::unknown ? "unknown" : "answered",
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()), static_cast<long>(count));
		CHECK(r.outcome == Outcome::unknown);
		CHECK_LT(took, BUDGET + SLACK);
		CHECK_EQ(count, 1);   // the lookup's read at node 1, ended by its deadline: its own, or its call's
	}
	membership::held_read = nullptr;
}

// The cluster record's read at the root leader ends by its caller's deadline (A4, `cluster_record`): with each root
// read held HELD in the seam, the token routes' `list_tokens` and `mint_token` and the CA routes' `ca_record` at
// node 1 answer nothing by their `until`, each one read ended by its token.
void test_record_read_deadline() {
	constexpr auto HELD = std::chrono::seconds(3);
	constexpr auto BUDGET = std::chrono::milliseconds(300);
	constexpr auto SLACK = std::chrono::milliseconds(500);
	Loop loop;
	loop.start();
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	auto& one = *c[1].node;
	REQUIRE(until([&] { return one.at_home([&] { return one.membership().leader(); }) == 1; }, bounds::root_formation));
	std::mutex mutex;
	std::vector<steady::time_point> ended;
	membership::held_read = [&](task::cancel_token token) -> task::task<void> {
		if (!co_await task::sleep_for(HELD, token)) {
			std::lock_guard hold(mutex);
			ended.push_back(steady::now());
		}
	};
	const auto ended_within = [&](steady::time_point from) {
		std::lock_guard hold(mutex);
		return std::count_if(ended.begin(), ended.end(), [&](auto at) { return at >= from && at <= from + BUDGET + SLACK; });
	};
	// Runs `ask` on node 1's home loop with `until`; whether it answered a value, and when.
	const auto timed = [&](const char* what, auto ask) {
		const auto start = steady::now();
		std::promise<bool> p;
		auto f = p.get_future();
		one.at_home([&] { ask(start + BUDGET, [&p](bool answered) { p.set_value(answered); }); });
		const bool answered = f.get();
		const auto took = steady::now() - start;
		std::this_thread::sleep_for(SLACK);
		const auto count = ended_within(start);
		std::printf("record_read_deadline: %s %s in %lld ms, %ld held reads ended by their token\n", what, answered ? "answered" : "nothing",
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()), static_cast<long>(count));
		CHECK(!answered);
		CHECK_LT(took, BUDGET + SLACK);
		CHECK_EQ(count, 1);
	};
	timed("list_tokens", [&](steady::time_point at, std::function<void(bool)> done) {
		one.list_tokens(at, [done](std::optional<std::vector<cluster::JoinTokenRecord>> l) { done(l.has_value()); });
	});
	timed("mint_token", [&](steady::time_point at, std::function<void(bool)> done) {
		one.mint_token(std::nullopt, 0, at, [done](std::optional<cluster::IssuedToken> t) { done(t.has_value()); });
	});
	timed("ca_record", [&](steady::time_point at, std::function<void(bool)> done) {
		one.ca_record(at, [done](std::optional<cluster::ClusterRecord> r) { done(r.has_value()); });
	});
	membership::held_read = nullptr;
}

// An index list whose root read ends unread is no answer, never an empty list (C1): with a control reading ["d"],
// each root read held past a BUDGET deadline, `paths` at node 1 (the root leader) and at node 2 (by RPC) answers
// nullopt.
void test_paths_deadline() {
	constexpr auto HELD = std::chrono::seconds(3);
	constexpr auto BUDGET = std::chrono::milliseconds(300);
	Loop loop;
	loop.start();
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	REQUIRE(await(loop, c[1].node->shard_map().create("d", 1, 1, cluster::unrequested)));
	for (const NodeId at : {NodeId(1), NodeId(2)}) {
		const auto r = await(loop, c[at].node->shard_map().paths("", 0, cluster::testing::Bounds::until(steady::now() + std::chrono::seconds(6))));
		CHECK(r == (std::vector<std::string>{"d"}));
	}
	membership::held_read = [&](task::cancel_token token) -> task::task<void> { co_await task::sleep_for(HELD, token); };
	for (const NodeId at : {NodeId(1), NodeId(2)}) {
		const auto start = steady::now();
		const auto r = await(loop, c[at].node->shard_map().paths("", 0, cluster::testing::Bounds::until(start + BUDGET)));
		const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(steady::now() - start).count();
		std::printf("paths_deadline: held at node %llu: %s, %zu paths, in %lld ms\n", static_cast<unsigned long long>(at),
					r ? "answered" : "nothing", r ? r->size() : std::size_t(0), static_cast<long long>(took));
		if (r) {
			std::printf("FAIL paths_deadline: node %llu answered a list of %zu paths for an unread root\n",
						static_cast<unsigned long long>(at), r->size());
		}
		CHECK(!r);
	}
	membership::held_read = nullptr;
	std::this_thread::sleep_for(HELD);  // the held reads end before the nodes close
}

// A join whose cluster-record read ends unread is refused as unavailable for that, never as a root with no CA (C2):
// node 1 leads, holds a CA, and answers a join with its record read held past a BUDGET deadline.
void test_join_record_unread() {
	constexpr auto HELD = std::chrono::seconds(3);
	constexpr auto BUDGET = std::chrono::milliseconds(300);
	constexpr auto SLACK = std::chrono::milliseconds(500);
	Loop loop;
	loop.start();
	Cluster c(false);
	CHECK(until([&] { return c.formed(); }, bounds::root_formation));
	auto& one = *c[1].node;
	REQUIRE(until([&] { return one.at_home([&] { return one.membership().leader(); }) == 1; }, bounds::root_formation));
	membership::held_read = [&](task::cancel_token token) -> task::task<void> { co_await task::sleep_for(HELD, token); };
	const auto start = steady::now();
	std::promise<kronuz::consensus::transport::JoinAnswer> p;
	auto f = p.get_future();
	one.at_home([&] {
		kronuz::consensus::transport::JoinRequest request;
		request.secret = "unread";
		one.joins().answer(std::move(request), start + BUDGET, [&p](kronuz::consensus::transport::JoinAnswer a) { p.set_value(std::move(a)); });
	});
	const auto a = f.get();
	const auto took = steady::now() - start;
	std::printf("join_record_unread: refused \"%s\" in %lld ms\n", a.reason.c_str(),
				static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
	CHECK(a.fault == kronuz::consensus::transport::JoinFault::refused);
	CHECK(a.reason.starts_with(cluster::join_unavailable));
	if (a.reason.find("no CA") != std::string::npos) {
		std::printf("FAIL join_record_unread: an unread cluster record answered as a root with no CA\n");
	}
	CHECK(a.reason.find("did not read its cluster record") != std::string::npos);
	CHECK_LT(took, BUDGET + SLACK);
	membership::held_read = nullptr;
	std::this_thread::sleep_for(HELD);
}

} // namespace

// The layout before D2 in data directory `data`: the root's records at group 1 of `.xapiand/groups`,
// for the process test of the layout refusal (B47).
int make_legacy_layout(const std::filesystem::path& data) {
	cluster::Groups groups(data / ".xapiand" / "groups");
	Standin legacy(groups, data / ".xapiand" / "root", cluster::Groups::legacy_root_group);
	return legacy.records && legacy.write("a") ? 0 : 1;
}

int main(int argc, char** argv) {
	if (argc == 3 && std::strcmp(argv[1], "legacy_layout") == 0)
		return make_legacy_layout(argv[2]);
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"multicast", test_multicast}, {"forged", test_forged}, {"ports", test_ports}, {"crossed", test_crossed}, {"root", test_root}, {"root_grow", test_root_grow}, {"root_grow_reopened", test_root_grow_reopened}, {"root_leave", test_root_leave}, {"root_leave3", test_root_leave3}, {"root_leave_early", test_root_leave_early}, {"root_read_handoff", test_root_read_handoff}, {"root_write_handoff", test_root_write_handoff}, {"root_write_inflight", test_root_write_inflight}, {"view_lead_gain", test_view_lead_gain}, {"view_write_answer", test_view_write_answer}, {"root_read_deadline", test_root_read_deadline}, {"record_read_deadline", test_record_read_deadline}, {"paths_deadline", test_paths_deadline}, {"join_record_unread", test_join_record_unread}, {"departure_voters", test_departure_voters}, {"standing", test_standing}, {"reachable", test_reachable}, {"placement", test_placement}, {"paths", test_paths}, {"placed", test_placed}, {"join", test_join}, {"clusters", test_clusters}, {"resolve", test_resolve}, {"socket", test_socket}, {"joincap", test_joincap}, {"root_id", test_root_id}, {"first_token", test_first_token}, {"stored_closed", test_stored_closed}, {"stored_set", test_stored_set}, {"state_files", test_state_files}, {"close_home_late", test_close_home_late}, {"close_loop_late", test_close_loop_late}, {"closed_unbind", test_closed_unbind}};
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
