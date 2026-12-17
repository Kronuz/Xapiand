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
//   xapiand_cluster_test_cert_renewal [case]

#include "cluster/cert_renewal.h"
#include "cluster/identity.h"
#include "cluster/node.h"
#include "hosts.h"
#include "test_harness.h"

#include <cstdlib>     // for setenv
#include <cstring>     // for std::strcmp
#include <fstream>     // for std::ifstream
#include <future>      // for std::promise
#include <iterator>    // for std::istreambuf_iterator
#include <mutex>       // for std::mutex
#include <unistd.h>    // for getpid

#include <openssl/pem.h>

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
			one->at_home([&] { one->mint_token(std::nullopt, 0, [&p](std::optional<cluster::IssuedToken> t) { p.set_value(std::move(t)); }); });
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

// Node 2's Renewal on loops of its own, its clock `lag` behind the wall clock, logging into `lines`.
struct Renewer {
	Loop home, writer;
	std::unique_ptr<cluster::Renewal> renewal;
	std::mutex mutex;
	std::vector<std::string> lines;
	std::atomic<int> reloads{0};

	Renewer(Founded& f, sys_clock::duration lag, std::uint16_t member = 0) {
		home.start();
		writer.start();
		cluster::Renewal::Options o;
		o.state = f.dir / "two";
		o.node = f.two.node;
		o.cluster = f.cluster;
		o.name = "two";
		o.now = [lag] { return sys_clock::now() - lag; };
		const auto port = member ? member : f.one->port();
		home.at([&] {
			renewal = std::make_unique<cluster::Renewal>(
				home.io.get_executor(), task::scheduler_ref::of(home.scheduler), writer.io.get_executor(), o, f.two.tls,
				[port] { return std::vector<cluster::PeerAddress>{{"127.0.0.1", port}}; },
				[this](std::shared_ptr<asio::ssl::context>) { ++reloads; });
			renewal->on_log = [this](bool, const std::string& line) {
				std::printf("  %s\n", line.c_str());
				std::lock_guard hold(mutex);
				lines.push_back(line);
			};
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
	bool logged(const std::string& part) {
		std::lock_guard hold(mutex);
		for (const auto& l : lines)
			if (l.find(part) != std::string::npos)
				return true;
		return false;
	}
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

// A member of node 1's identity on a port of its own, whose joins sign for node 2 with a clock `ahead`.
struct AheadMember {
	jd::Key ca_key;
	std::unique_ptr<ct::Issuer> issuer;
	Host host{1};

	AheadMember(Founded& f, std::chrono::seconds ahead) : ca_key(jd::key_of(f.record.ca_key)) {
		std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(f.record.ca.data(), int(f.record.ca.size())), BIO_free);
		const jd::Certificate ca(bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr);
		issuer = std::make_unique<ct::Issuer>(ca.get(), ca_key.get(), cluster::node_prefix(f.cluster),
			[](const ct::JoinRequest&) -> task::task<ct::Issuer::Assignment> { co_return ct::Issuer::Assignment{2, ct::JoinFault::refused, {}}; }, 12s, 1s);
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
		options.join = [this, ahead](ct::JoinRequest r) { return ahead_answer(*issuer, ca_key.get(), ahead, std::move(r)); };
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
	AheadMember member(f, 3600s);
	Renewer r(f, 0s, member.host.port());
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

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"renew", test_renew}, {"skew", test_skew}, {"issued", test_issued}, {"retired", test_retired}};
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
