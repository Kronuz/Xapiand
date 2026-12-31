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

// Certificate renewal (src/cluster/cert_renewal.h, docs/mechanisms/cert-renewal.md), the Renewal
// constructed directly against a founder's cluster::Node over loopback TLS; node 1 lives a year, and
// node 2's certificates XAPIAND_CLUSTER_CERT_LIFETIME = 12 s (R about 7 s after an issue, a backdate of 1 s):
//   renew    node 2's Renewal renews twice through node 1, each certificate newer, the key unchanged,
//            each reloaded
//   skew     with its clock 3 s behind the issuer (past the 1 s backdate) the issued certificate is
//            logged as clock skew and nothing is saved; 0.5 s behind (within it) it renews (D1)
//   issued   a member whose issuer's clock runs an hour ahead answers a certificate not yet valid:
//            consensus's join refuses it `issued`, the round logs it as clock skew, nothing is saved
//   retired  after node 2's removal its renewal is refused `retired` and stops (A3)
//   copy     node 2's cold path through node 1's copy of the root: an active copy signs; after node 2's
//            removal the copy refuses it `retired`, the renewal stops, nothing saved (D3)
//   seed-rejoin  node 2 as a cluster::Node renews through node 1; past its first notAfter, Membership's
//            seed dial (nobody()'s seed turn) reaches node 1 with no refusal, presenting node.pem as
//            saved (D2)
//   not-newer  a member whose issuer caches its answer an hour: the first renewal saves, every later
//            round gets the same certificate, logged "no newer", backing off, nothing saved (R4)
//   reload-throws  the first reload throws: a warning, a backoff, and the next round renews (R6)
//   close-run  a token's mint in node 1's root, its work held at the chore, when node 1 stops: the root's close
//            answers it with its fallback, before the work ends (docs/mechanisms/node-teardown.md)
//   close-record  the same for a node record
//   close-join  a join's admission in the root when node 1 stops: the root's close answers it, the
//            transport drains, the stop ends in time and throws nothing
//   unbind-bound  a Links task held past unbind's deadline: unbind answers false by it, throws nothing, and a
//            later unbind drains
//   unbind-bound-closed  a closed founder's unbind, its home loop held: its own root's close is left at unbind's
//            deadline, and unbind answers false by it and again later
//   unbind-reserve  a closed founder whose steps before unbind spend their whole share of the stop's bound: unbind,
//            given the stop's deadline, has the reserve (Server::before_unbind), closes its root and answers true
//   xapiand_cluster_test_cert_renewal [case]

#include "cluster/cert_renewal.h"
#include "cluster/identity.h"
#include "cluster/node.h"
#include "cluster/server.h"
#include "hosts.h"
#include "test_harness.h"

#include <cstdlib>     // for setenv
#include <cstring>     // for std::strcmp
#include <fstream>     // for std::ifstream
#include <functional>  // for std::function
#include <future>      // for std::promise, std::async
#include <iterator>    // for std::istreambuf_iterator
#include <mutex>       // for std::mutex
#include <thread>      // for std::this_thread::sleep_for
#include <utility>     // for std::exchange
#include <sys/wait.h>  // for waitpid
#include <unistd.h>    // for getpid, fork

#include <openssl/pem.h>
#include <openssl/ssl.h>

namespace {

namespace ct = kronuz::consensus::transport;
namespace jd = kronuz::consensus::transport::join_detail;
using namespace cluster_test;
using namespace std::chrono_literals;
using cluster::NodeId;
using sys_clock = std::chrono::system_clock;

constexpr const char* lifetime = "12";

std::string read(const std::filesystem::path& p) {
	std::ifstream in(p, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(in), {});
}

// node.pem's validity in `dir`.
std::optional<cluster::RenewalTimes> times_in(const std::filesystem::path& dir) {
	const auto pem = read(dir / "node.pem");
	std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.data(), int(pem.size())), BIO_free);
	const std::unique_ptr<X509, decltype(&X509_free)> c(bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr, X509_free);
	return cluster::renewal_times(c.get(), 0.0);
}

// A founder's node 1 serving joins, and node 2 joined in its own state directory (no node runs it).
struct Founded {
	std::filesystem::path dir;
	std::unique_ptr<cluster::Groups> groups;
	std::unique_ptr<cluster::Node> one;
	cluster::NodeIdentity two;
	cluster::Identity cluster{};
	cluster::ClusterRecord record;  // the CA and its key

	explicit Founded(const char* name) : dir(std::filesystem::current_path() / (std::string(name) + "." + std::to_string(::getpid()))) {
		std::filesystem::remove_all(dir);
		// Node 1 lives a year: it never renews here, and a renewer refuses a member whose leaf expired (`ca`).
		::unsetenv("XAPIAND_CLUSTER_CERT_LIFETIME");
		auto founded = cluster::found_cluster(dir / "one", "one");
		::setenv("XAPIAND_CLUSTER_CERT_LIFETIME", lifetime, 1);  // read when the leader's issuer is made, at the first join
		cluster = founded.identity.cluster;
		record = founded.record;
		cluster::NodeOptions o;
		o.node = 1;
		o.cluster = cluster;
		o.tls = founded.identity.tls;
		o.name = "one";
		o.dial = bounds::dial;
		o.boot = 2001;
		o.root = dir / "root";
		o.founding = founded.record;
		o.found_root = true;
		groups = std::make_unique<cluster::Groups>(dir / "journal");
		one = std::make_unique<cluster::Node>(*groups, std::move(o));
		one->start();
		std::string token;
		CHECK(until([&] {
			std::promise<std::optional<cluster::IssuedToken>> p;
			auto f = p.get_future();
			one->at_home([&] { one->mint_token(std::nullopt, 0, cluster::unrequested.deadline(), [&p](std::optional<cluster::IssuedToken> t) { p.set_value(std::move(t)); }); });
			auto t = f.get();
			if (t)
				token = t->text;
			return t.has_value();
		}, bounds::token_issue));
		two = cluster::join_cluster(dir / "two", token, {{"127.0.0.1", one->port()}}, "two", 10s);
		CHECK_EQ(two.node, 2u);
	}
	~Founded() {
		one.reset();
		groups.reset();
		std::filesystem::remove_all(dir);
	}
};

// How a Renewer asks: `member`'s port (0: node 1's), the first `throws` reloads throwing, or, with
// `from_copy`, no target and the cold path through node 1's copy of the root.
struct Asks {
	std::uint16_t member = 0;
	int throws = 0;
	bool from_copy = false;
};

// Node 2's Renewal on loops of its own, its clock `lag` behind the wall clock, logging into `lines`
// ("warning: " before a warning's).
struct Renewer {
	Loop home, writer;
	std::unique_ptr<cluster::Renewal> renewal;
	std::mutex mutex;
	std::vector<std::string> lines;
	std::atomic<int> reloads{0};

	Renewer(Founded& f, sys_clock::duration lag, Asks asks = {}) {
		home.start();
		writer.start();
		cluster::Renewal::Options o;
		o.state = f.dir / "two";
		o.node = f.two.node;
		o.cluster = f.cluster;
		o.name = "two";
		o.now = [lag] { return sys_clock::now() - lag; };
		const auto port = asks.member ? asks.member : f.one->port();
		home.at([&] {
			renewal = std::make_unique<cluster::Renewal>(
				home.io.get_executor(), task::scheduler_ref::of(home.scheduler), writer.io.get_executor(), o, f.two.tls,
				[port, asks] { return asks.from_copy ? std::vector<cluster::PeerAddress>{} : std::vector<cluster::PeerAddress>{{"127.0.0.1", port}}; },
				[this, throws = asks.throws](std::shared_ptr<asio::ssl::context>, bool, std::chrono::milliseconds, std::function<void()> applied) {
					if (++reloads <= throws)
						throw std::runtime_error("test: the reload throws");
					if (applied)
						applied();
				});
			renewal->on_log = [this](bool warning, const std::string& line) {
				std::printf("  %s%s\n", warning ? "warning: " : "", line.c_str());
				std::lock_guard hold(mutex);
				lines.push_back((warning ? "warning: " : "") + line);
			};
			if (asks.from_copy) {
				renewal->cold_ready = [] { return true; };
				renewal->local = [&f, at = home.io.get_executor()](cluster::RenewalRequest request, std::function<void(cluster::Renewal::Issued)> done) {
					asio::post(f.groups->io(0), [&f, at, request = std::move(request), done = std::move(done)]() mutable {
						cluster::renew_from_copy(*f.one->root(), f.two.node, f.cluster, "two", std::move(request),
							[at, done = std::move(done)](cluster::Renewal::Issued i) mutable {
								asio::post(at, [done = std::move(done), i = std::move(i)]() mutable { done(std::move(i)); });
							});
					});
				};
			}
			renewal->start();
			return 0;
		});
	}
	~Renewer() {
		home.at([&] {
			renewal->stop();
			return 0;
		});
		writer.join();
		home.at([&] {
			renewal.reset();
			return 0;
		});
		home.join();
	}
	int count(const std::string& part) {
		std::lock_guard hold(mutex);
		int n = 0;
		for (const auto& l : lines)
			n += l.find(part) != std::string::npos;
		return n;
	}
	bool logged(const std::string& part) { return count(part) > 0; }
	std::uint64_t renewed() { return home.at([&] { return renewal->renewed(); }); }
	cluster::Renewal::State state() { return home.at([&] { return renewal->state(); }); }
};

// The answer of an issuer whose clock runs `ahead`: its certificate re-dated to start `ahead` from
// now and re-signed by the cluster's CA.
task::task<ct::JoinAnswer> ahead_answer(ct::Issuer& issuer, EVP_PKEY* ca_key, std::chrono::seconds ahead, ct::JoinRequest request) {
	auto answer = co_await issuer.issue(std::move(request));
	if (!answer.fault) {
		auto c = jd::certificate_of(answer.certificate);
		if (!c || !X509_gmtime_adj(X509_getm_notBefore(c.get()), long(ahead.count())) ||
			!X509_gmtime_adj(X509_getm_notAfter(c.get()), long(ahead.count()) + 12) || X509_sign(c.get(), ca_key, EVP_sha256()) <= 0)
			throw std::runtime_error("ahead: re-signing");
		answer.certificate = jd::der(c.get());
	}
	co_return answer;
}

// A member of node 1's identity on a port of its own, whose joins sign for node 2 with a clock `ahead`
// (0: its Issuer's answers as they are), each answer kept for `retry`.
struct IssuerMember {
	jd::Key ca_key;
	std::unique_ptr<ct::Issuer> issuer;
	Host host{1};

	IssuerMember(Founded& f, std::chrono::seconds ahead, std::chrono::seconds retry = 1s) : ca_key(jd::key_of(f.record.cas.at(0).key)) {
		const auto& pem = f.record.cas.at(0).certificate;
		std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.data(), int(pem.size())), BIO_free);
		const jd::Certificate ca(bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr);
		issuer = std::make_unique<ct::Issuer>(ca.get(), ca_key.get(), cluster::node_prefix(f.cluster),
			[](const ct::JoinRequest&) -> task::task<ct::Issuer::Assignment> { co_return ct::Issuer::Assignment{2, ct::JoinFault::refused, {}}; }, 12s, retry);
		auto tls = cluster::load_identity(f.dir / "one")->tls;  // node 1's files, a context of its own
		HostTransportOptions options;
		options.member_of = [](GroupId, NodeId) -> std::optional<Member> { return std::nullopt; };
		options.open_of = [](GroupId) {
			GroupOpen o;
			o.cluster.fill('X');
			o.group.fill('G');
			o.epoch.fill('E');
			return o;
		};
		options.join = [this, ahead](ct::JoinRequest r) {
			return ahead.count() ? ahead_answer(*issuer, ca_key.get(), ahead, std::move(r)) : issuer->issue(std::move(r));
		};
		NodePins pins(1, {{1, ct::key_pin(SSL_CTX_get0_certificate(tls->native_handle()))}}, tls->native_handle());
		auto [at, bulk] = host.host_loops();
		host.tls = tls;
		host.transport = std::make_unique<HostTransport>(at, bulk, tls, pins, f.cluster, std::map<NodeId, PeerAddress>{}, options);
		host.start();
	}
};

void test_renew() {
	Founded f("test_cert_renewal_renew");
	const auto key = read(f.dir / "two" / "node.key");
	const auto first = times_in(f.dir / "two");
	CHECK(first.has_value());
	CHECK(first && first->expires - first->begins <= 14s);  // 12 s and its 1 s backdate
	Renewer r(f, 0s);
	CHECK(until([&] { return r.renewed() >= 2; }, 40s));
	const auto now = times_in(f.dir / "two");
	CHECK(now && first && now->expires > first->expires + 5s);  // a new certificate each time, never the cached one
	CHECK(read(f.dir / "two" / "node.key") == key);
	CHECK_GE(r.reloads.load(), 2);
	CHECK(cluster::load_identity(f.dir / "two")->node == 2u);
}

void test_skew() {
	Founded f("test_cert_renewal_skew");
	const auto before = read(f.dir / "two" / "node.pem");
	{
		Renewer r(f, 3s);
		CHECK(r.logged("ahead of this node's clock: clock skew"));  // its own certificate, at start
		CHECK(until([&] { return r.logged("nothing saved"); }, 25s));  // the issued one
		CHECK_EQ(r.renewed(), 0u);
		CHECK(read(f.dir / "two" / "node.pem") == before);
	}
	Renewer r(f, 500ms);
	CHECK(until([&] { return r.renewed() >= 1; }, 25s));
	CHECK(read(f.dir / "two" / "node.pem") != before);
}

void test_issued() {
	Founded f("test_cert_renewal_issued");
	const auto before = read(f.dir / "two" / "node.pem");
	IssuerMember member(f, 3600s);
	Renewer r(f, 0s, {member.host.port()});
	CHECK(until([&] { return r.logged("clock skew past the issuer's backdate"); }, 25s));  // cert_renewal.cc's `issued` line
	CHECK(r.logged("the issued certificate is not this joiner's"));  // consensus's JoinFault::issued
	CHECK_EQ(r.renewed(), 0u);
	CHECK(read(f.dir / "two" / "node.pem") == before);
}

void test_retired() {
	Founded f("test_cert_renewal_retired");
	std::promise<cluster::rpc::DepartureAnswer> p;
	auto answer = p.get_future();
	f.one->at_home([&] { f.one->remove(2, true, [&p](cluster::rpc::DepartureAnswer a) { p.set_value(std::move(a)); }); });
	CHECK(answer.get().state == cluster::rpc::DepartureAnswer::State::retired);
	Renewer r(f, 0s);
	CHECK(until([&] { return r.state() == cluster::Renewal::State::stopped; }, 25s));
	CHECK(r.logged("refused: retired"));
	CHECK_EQ(r.renewed(), 0u);
}

void test_copy() {
	Founded f("test_cert_renewal_copy");
	const auto key = read(f.dir / "two" / "node.key");
	const auto first = times_in(f.dir / "two");
	{
		Renewer r(f, 0s, {.from_copy = true});
		CHECK(until([&] { return r.renewed() >= 1; }, 25s));
		CHECK(r.logged("node 2 renews from its copy of the root"));
		const auto now = times_in(f.dir / "two");
		CHECK(now && first && now->expires > first->expires);
		CHECK(read(f.dir / "two" / "node.key") == key);
		CHECK(cluster::load_identity(f.dir / "two")->node == 2u);
	}
	const auto renewed = read(f.dir / "two" / "node.pem");
	std::promise<cluster::rpc::DepartureAnswer> p;
	auto answer = p.get_future();
	f.one->at_home([&] { f.one->remove(2, true, [&p](cluster::rpc::DepartureAnswer a) { p.set_value(std::move(a)); }); });
	CHECK(answer.get().state == cluster::rpc::DepartureAnswer::State::retired);
	Renewer r(f, 0s, {.from_copy = true});
	CHECK(until([&] { return r.state() == cluster::Renewal::State::stopped; }, 25s));
	CHECK(r.logged("refused: retired (retired)"));
	CHECK_EQ(r.renewed(), 0u);
	CHECK(read(f.dir / "two" / "node.pem") == renewed);
}

void test_seed_rejoin() {
	Founded f("test_cert_renewal_seed_rejoin");
	const auto first = times_in(f.dir / "two");
	CHECK(first.has_value());
	std::mutex mutex;
	std::vector<cluster::membership::Refusal> refusals;
	auto groups = std::make_unique<cluster::Groups>(std::filesystem::path());
	cluster::NodeOptions o;
	o.node = f.two.node;
	o.cluster = f.cluster;
	o.tls = f.two.tls;
	o.name = "two";
	o.dial = bounds::dial;
	o.boot = 2002;
	o.seeds = {{"127.0.0.1", f.one->port()}};
	o.state = f.dir / "two";
	auto two = std::make_unique<cluster::Node>(*groups, std::move(o));
	two->on_refused = [&](const cluster::membership::Refusal& r) {
		std::printf("  refused (%s): %s\n", r.reason.c_str(), r.text.c_str());
		std::lock_guard hold(mutex);
		refusals.push_back(r);
	};
	two->on_renewal = [](bool, const std::string& line) { std::printf("  %s\n", line.c_str()); };
	two->start();
	// Renewed through node 1, and past the first certificate's notAfter.
	CHECK(until([&] {
		const auto now = times_in(f.dir / "two");
		return now && first && now->expires > first->expires && sys_clock::now() > first->expires + 1s;
	}, 40s));
	const auto before = [&] {
		std::lock_guard hold(mutex);
		return refusals.size();
	}();
	// Membership's own seed dial, as nobody()'s seed turn makes it, with the context Membership holds.
	std::promise<NodeId> reached;
	auto found = reached.get_future();
	two->at_home([&] {
		two->membership().dial({"127.0.0.1", f.one->port()}, [&reached](NodeId n) { reached.set_value(n); });
		return 0;
	});
	const bool answered = found.wait_for(20s) == std::future_status::ready;
	CHECK(answered);
	CHECK_EQ(answered ? found.get() : NodeId(0), NodeId(1));
	{
		std::lock_guard hold(mutex);
		CHECK_EQ(refusals.size(), before);
	}
	// The dialer's handshake ends before the seed judges its certificate (TLS 1.3), so the dial alone
	// cannot show which one it presented: the context Membership dials with is the renewed one. The next
	// renewal may land between the two reads (node.pem renamed on the writer, the reload one directory
	// sync, one load and one post to home later), so the context reaches the saved certificate within
	// a bound, not at every instant.
	std::optional<cluster::RenewalTimes> dials, saved;
	int reads = 0;
	const bool same = until([&] {
		++reads;
		saved = times_in(f.dir / "two");
		dials = two->at_home([&] {
			const auto& tls = two->membership().tls();
			return cluster::renewal_times(tls ? SSL_CTX_get0_certificate(tls->native_handle()) : nullptr, 0.0);
		});
		return dials && saved && dials->expires == saved->expires;
	}, 2s);
	if (reads > 1)
		std::printf("  the reads raced a renewal: %d reads\n", reads);
	CHECK(same && dials->expires > first->expires);
	two.reset();
	groups.reset();
}

// Node 1's root chore waits until open() (or the gate's end): the root's writes stay in its group.
struct ChoreGate {
	std::promise<void> opened;
	std::shared_future<void> gate = opened.get_future().share();
	bool open_ = false;
	explicit ChoreGate(cluster::Groups& groups) {
		CHECK(groups.chore().post_call([](void* p) { static_cast<std::shared_future<void>*>(p)->wait(); }, &gate));
	}
	~ChoreGate() { open(); }
	void open() {
		if (!std::exchange(open_, true))
			opened.set_value();
	}
};

// One call of `kind` in node 1's root, its work held at the chore, when node 1 stops: the root's close answers it
// with its fallback before the work ends, never dropping it. `call` starts it on the home loop; its answer says
// whether it is the fallback.
void closes_answered(const char* name, const std::function<void(cluster::membership::RootRecords&, std::function<void(bool)>)>& call) {
	Founded f(name);
	ChoreGate gate(*f.groups);
	std::atomic<int> answers{0}, fallbacks{0};
	f.one->at_home([&] {
		call(*f.one->root(), [&](bool fallback) {
			fallbacks += fallback;
			++answers;
		});
	});
	std::this_thread::sleep_for(300ms);
	CHECK_EQ(answers.load(), 0);  // in the group, its work waiting on the chore
	std::atomic<int> before_open{-1};
	std::thread release([&] {
		std::this_thread::sleep_for(1s);  // past the close's step on the home loop
		before_open = answers.load();
		gate.open();
	});
	f.one->quiesce();
	release.join();
	std::printf("  answers before the work ended %d, after %d, fallbacks %d\n", before_open.load(), answers.load(), fallbacks.load());
	CHECK_EQ(before_open.load(), 1);
	CHECK_EQ(answers.load(), 1);
	CHECK_EQ(fallbacks.load(), 1);
}

// A `run` call (a token's mint) in the root at close.
void test_close_run() {
	closes_answered("test_cert_renewal_close_run", [](cluster::membership::RootRecords& root, std::function<void(bool)> done) {
		root.mint(std::nullopt, 1, [done = std::move(done)](std::optional<cluster::MintedToken> m) { done(!m); });
	});
}

// A node record in the root at close.
void test_close_record() {
	closes_answered("test_cert_renewal_close_record", [](cluster::membership::RootRecords& root, std::function<void(bool)> done) {
		root.record(3, {"three", "", "", {}}, [done = std::move(done)](std::optional<std::uint64_t> version) { done(!version); });
	});
}

// A join whose admission is in the root when the founder stops: the root's close answers it (unavailable), so
// the join service's hook returns, the transport drains and the stop ends; none of it throws.
void test_close_join() {
	Founded f("test_cert_renewal_close_join");
	std::string token;
	CHECK(until([&] {
		std::promise<std::optional<cluster::IssuedToken>> p;
		auto t = p.get_future();
		f.one->at_home([&] { f.one->mint_token(std::nullopt, 0, cluster::unrequested.deadline(), [&p](std::optional<cluster::IssuedToken> i) { p.set_value(std::move(i)); }); });
		auto issued = t.get();
		if (issued)
			token = issued->text;
		return issued.has_value();
	}, bounds::token_issue));
	ChoreGate gate(*f.groups);  // the admission stays in the root until the stop's close has begun
	std::thread joiner([&] {
		try {
			cluster::join_cluster(f.dir / "three", token, {{"127.0.0.1", f.one->port()}}, "three", 10s);
		} catch (const std::exception&) {
			// refused unavailable, or cut: the founder stopped
		}
	});
	CHECK(until([&] { return f.one->join_service().verified() >= 1; }, 10s));
	std::this_thread::sleep_for(300ms);  // the request reaches the root, whose work waits on the chore
	std::thread release([&gate] {
		std::this_thread::sleep_for(1s);  // past the close's first step on the home loop
		gate.open();
	});
	const auto began = std::chrono::steady_clock::now();
	std::string thrown;
	try {
		f.one->stop();
	} catch (const std::exception& e) {
		thrown = e.what();
	}
	const auto took = std::chrono::steady_clock::now() - began;
	std::printf("  the stop took %lld ms%s%s\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()),
				thrown.empty() ? "" : ", threw: ", thrown.c_str());
	CHECK(thrown.empty());
	CHECK(took < 8s);
	release.join();
	joiner.join();
}

// A Links task held past unbind's deadline (an accepted connection awaiting its first byte, on a home loop held by a
// step that does not end): unbind answers false by its deadline and throws nothing; once the step ends, a later
// unbind drains and unbinds.
void test_unbind_bound() {
	Founded f("test_cert_renewal_unbind_bound");
	CHECK(f.one->quiesce());
	asio::io_context io;
	asio::ip::tcp::socket peer(io);
	asio::error_code error;
	peer.connect({asio::ip::make_address("127.0.0.1"), f.one->port()}, error);
	CHECK(!error);
	std::this_thread::sleep_for(200ms);  // accepted: the Links task waits for the first byte
	std::promise<void> opened;
	std::shared_future<void> gate = opened.get_future().share();
	asio::post(f.groups->io(0), [gate] { gate.wait(); });
	const auto began = std::chrono::steady_clock::now();
	std::string thrown;
	auto unbinding = std::async(std::launch::async, [&] {
		try {
			return f.one->unbind(std::chrono::steady_clock::now() + 500ms);
		} catch (const std::exception& e) {
			thrown = e.what();
			return true;
		}
	});
	const bool returned = unbinding.wait_for(5s) == std::future_status::ready;
	const auto took = std::chrono::steady_clock::now() - began;
	opened.set_value();
	const bool unbound = unbinding.get();
	std::printf("  the first unbind %s in %lld ms%s%s\n", unbound ? "unbound" : "answered false",
				static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()), thrown.empty() ? "" : ", threw: ", thrown.c_str());
	CHECK(returned);
	CHECK(!unbound);
	CHECK(thrown.empty());
	CHECK(took < 3s);
	CHECK(f.one->unbind());  // the step ended: the transport's stop aborts the connection, and the drain ends
	peer.close(error);
}

// A closed founder's node in a child process, which exits: a node whose root is left on its loop must outlive it,
// so the node is never destroyed. The parent checks the child's exit and removes its directory.
void closed_founder(const char* name, const std::function<void(cluster::Groups&, cluster::Node&)>& body) {
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid != 0) {
		int status = 0;
		CHECK(pid > 0 && ::waitpid(pid, &status, 0) == pid);
		CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
		std::filesystem::remove_all(std::filesystem::current_path() / (std::string(name) + "." + std::to_string(pid)));
		return;
	}
	const auto dir = std::filesystem::current_path() / (std::string(name) + "." + std::to_string(::getpid()));
	std::filesystem::remove_all(dir);
	::unsetenv("XAPIAND_CLUSTER_CERT_LIFETIME");
	auto founded = cluster::found_cluster(dir / "one", "one");
	cluster::NodeOptions o;
	o.node = 1;
	o.cluster = founded.identity.cluster;
	o.tls = founded.identity.tls;
	o.name = "one";
	o.dial = bounds::dial;
	o.boot = 2001;
	o.root = dir / "root";
	o.founding = founded.record;
	o.found_root = true;
	o.closed = true;
	auto* groups = new cluster::Groups(dir / "journal");
	auto* one = new cluster::Node(*groups, std::move(o));  // never destroyed
	one->start();
	CHECK(one->closed());
	CHECK(until([&] { auto r = one->root()->replica(); return r && r->leader; }, bounds::root_election));
	body(*groups, *one);
	std::fflush(nullptr);
	std::_Exit(testh::failures ? 1 : 0);
}

// unbind-bound's closed-node twin: a closed founder's own root closes in unbind, by unbind's deadline. With the home
// loop held by a step that does not end, the close is left at the deadline: unbind answers false by it, and again
// later, the root left on its loop.
void test_unbind_bound_closed() {
	closed_founder("test_cert_renewal_unbind_bound_closed", [](cluster::Groups& groups, cluster::Node& one) {
		CHECK(one.quiesce());
		std::promise<void> opened;
		std::shared_future<void> gate = opened.get_future().share();
		asio::post(groups.io(0), [gate] { gate.wait(); });
		const auto began = std::chrono::steady_clock::now();
		std::string thrown;
		auto unbinding = std::async(std::launch::async, [&] {
			try {
				return one.unbind(std::chrono::steady_clock::now() + 500ms);
			} catch (const std::exception& e) {
				thrown = e.what();
				return true;
			}
		});
		const bool returned = unbinding.wait_for(5s) == std::future_status::ready;
		const auto took = std::chrono::steady_clock::now() - began;
		opened.set_value();
		const bool unbound = unbinding.get();
		std::printf("  the closed node's first unbind %s in %lld ms%s%s\n", unbound ? "unbound" : "answered false",
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()), thrown.empty() ? "" : ", threw: ", thrown.c_str());
		CHECK(returned);
		CHECK(!unbound);
		CHECK(thrown.empty());
		CHECK(took < 3s);
		CHECK(!one.unbind());  // the root was left: final, nothing unbound
	});
}

// A closed founder whose steps before unbind spend all they were given (as Stop 3's pool join may) still closes its
// own root: the manager's unbind gets the stop's deadline, whose last slice (Server::before_unbind) is its own.
void test_unbind_reserve() {
	closed_founder("test_cert_renewal_unbind_reserve", [](cluster::Groups&, cluster::Node& one) {
		const auto deadline = std::chrono::steady_clock::now() + cluster::Server::unbind_reserve + 500ms;  // the stop's bound
		const auto stops = cluster::Server::before_unbind(deadline);
		CHECK(one.quiesce(stops));
		std::this_thread::sleep_until(stops);  // the steps before unbind ran to their end
		const auto began = std::chrono::steady_clock::now();
		const bool unbound = one.unbind(deadline);
		const auto took = std::chrono::steady_clock::now() - began;
		std::printf("  the closed node's unbind %s in %lld ms of its %lld ms\n", unbound ? "unbound" : "answered false",
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()),
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(deadline - began).count()));
		CHECK(unbound);
		CHECK(one.root() == nullptr);  // its own root closed, and its parts gone
	});
}

void test_not_newer() {
	Founded f("test_cert_renewal_not_newer");
	IssuerMember member(f, 0s, 3600s);  // every answer past the first is the first certificate again
	Renewer r(f, 0s, {member.host.port()});
	CHECK(until([&] { return r.renewed() >= 1; }, 25s));
	const auto saved = read(f.dir / "two" / "node.pem");
	CHECK(until([&] { return r.logged("no newer than this node's"); }, 25s));
	const int refused = r.count("no newer than this node's");
	std::this_thread::sleep_for(5s);
	// A backoff of at least 1 s between rounds, not a loop of saves and reloads.
	CHECK_LE(r.count("no newer than this node's") - refused, 6);
	CHECK_EQ(r.renewed(), 1u);
	CHECK_EQ(r.reloads.load(), 1);
	CHECK(read(f.dir / "two" / "node.pem") == saved);
	CHECK(r.state() != cluster::Renewal::State::stopped);
}

void test_reload_throws() {
	Founded f("test_cert_renewal_reload_throws");
	Renewer r(f, 0s, {.throws = 1});
	CHECK(until([&] { return r.logged("warning: cluster: node 2's certificate renewal failed (the renewed certificate does not reload: test: the reload throws)"); }, 25s));
	CHECK(until([&] { return r.renewed() >= 1; }, 25s));  // the backoff's next round
	CHECK_GE(r.reloads.load(), 2);
	CHECK(r.state() != cluster::Renewal::State::stopped);
}

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"renew", test_renew},		  {"skew", test_skew},				{"issued", test_issued},
						  {"retired", test_retired},	  {"copy", test_copy},				{"seed-rejoin", test_seed_rejoin},
						  {"not-newer", test_not_newer}, {"reload-throws", test_reload_throws}, {"close-run", test_close_run},
						  {"close-record", test_close_record}, {"close-join", test_close_join}, {"unbind-bound", test_unbind_bound},
						  {"unbind-bound-closed", test_unbind_bound_closed}, {"unbind-reserve", test_unbind_reserve}};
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
