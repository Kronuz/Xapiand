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

// Membership over the transport (src/cluster/membership_node.h, docs/mechanisms/cluster-membership.md)
// on loopback TLS hosts whose certificates the cluster CA signed, each host starting with only its own
// pin and no address. Node 1 holds the root, a fake one that commits each record at once.
//   form     nodes 2 and 3 seeded with node 1 alone: every node routes and pins the other two from
//            the directory, at its version, and node 1 logs each up once
//   refused  a node of another cluster (the same CA, another cluster's URI) and one of another CA
//            are refused by name both ways and never listed; a re-keyed certificate for a listed
//            node is refused `repinned` by a node that never met that node (the directory's pin)
//   retired  a node the root removes is refused and its links closed on every node within `bounds::membership_change`
//            (the leader's tick, a member's keepalive and fetch, one of them retried)
//   down     a killed node is logged suspect, then down, between `bounds::down_earliest` and `bounds::down_latest` after the kill
//   restart_window  M7: a restart answered `duplicate` by one root election, whose retry meets a later
//            election's 2 s window, waits that window out and is admitted, never refused
//   xapiand_cluster_test_node [case]

#include "cluster/membership_node.h"
#include "hosts.h"
#include "test_harness.h"

#include <atomic>   // for std::atomic
#include <cstring>  // for std::strcmp
#include <future>   // for std::promise
#include <mutex>    // for std::mutex
#include <thread>   // for std::this_thread::sleep_for
#include <unistd.h>  // for getpid

namespace {

using namespace cluster_test;
namespace membership = cluster::membership;
namespace rpc = cluster::rpc;
using Member = rpc::DirectoryAnswer::Member;

const std::string uri = "spiffe://c1/xapiand/node/";

std::string bytes(const Fingerprint& f) { return std::string(reinterpret_cast<const char*>(f.data()), f.size()); }

Identity cluster_id(char c) {
	Identity id{};
	id.fill(c);
	return id;
}

// The root at node 1: its leader and node records, each record committed at once.
class FakeRoot final : public membership::Root {
  public:
	FakeRoot(asio::any_io_executor home, Member founder) : home_(std::move(home)) { members_[founder.node] = std::move(founder); }
	NodeId leader() const override { return leader_; }
	std::uint64_t version() const override { return version_; }
	std::uint64_t epoch() const override { return version_; }
	std::vector<Member> members() const override {
		std::vector<Member> r;
		for (const auto& [node, m] : members_)
			r.push_back(m);
		return r;
	}
	void record(NodeId node, Record r, std::function<void(std::optional<std::uint64_t>)> done) override {
		asio::post(home_, [this, node, r = std::move(r), done = std::move(done)] {
			members_[node] = {node, r.peer, bytes(r.pin)};
			++records;
			done(++version_);
		});
	}
	// On the home loop: the leader this root names from now on (0 for none).
	void lead(NodeId node) { leader_ = node; }
	// On the home loop: node `node` retired.
	void remove(NodeId node) {
		members_.erase(node);
		++version_;
	}
	// M7: the admission records, each step committed at once; `asked` the times a node's were read.
	membership::AdmissionRecord admission(NodeId node) const override {
		const auto it = admissions.find(node);
		if (it == admissions.end())
			return {};
		asked[node].push_back(steady::now());
		return it->second;
	}
	void admit(NodeId node, std::uint64_t boot, std::uint64_t number, std::function<void(std::optional<membership::AdmitAnswer>)> done) override {
		asio::post(home_, [this, node, boot, number, done = std::move(done)] { done(membership::admit(admissions[node], next, boot, number)); });
	}
	int records = 0;
	std::map<NodeId, membership::AdmissionRecord> admissions;
	std::uint64_t next = 100;
	mutable std::map<NodeId, std::vector<steady::time_point>> asked;

  private:
	asio::any_io_executor home_;
	NodeId leader_ = 1;
	std::uint64_t version_ = 1;
	std::map<NodeId, Member> members_;
};

struct Node {
	Host host;
	NodePins pins;
	std::unique_ptr<rpc::Client> client;
	std::unique_ptr<rpc::Service> service;
	std::unique_ptr<FakeRoot> root;
	std::unique_ptr<membership::Membership> membership;
	std::mutex mutex;
	std::vector<std::pair<membership::Transition, steady::time_point>> transitions;
	std::vector<membership::Refusal> refusals;
	std::vector<std::pair<membership::AdmissionOutcome, steady::time_point>> outcomes;

	// `name`'s certificate; `seeds` the cluster ports it starts from; a root when `founder`.
	// With `with_root`, a node other than the founder holds a root too, naming node 1 the leader.
	Node(const Certificates& certs, NodeId id, const std::string& name, Identity cluster, bool founder, bool with_root = false)
		: host(id), pins(host.open_alone(certs, name, cluster)) {
		client = std::make_unique<rpc::Client>(*host.transport, host.executors());
		service = std::make_unique<rpc::Service>(*host.transport, host.executors());
		const auto peer = "127.0.0.1:" + std::to_string(host.port());
		if (founder || with_root)
			root = std::make_unique<FakeRoot>(host.executors()[0], Member{id, peer, bytes(certs.pin(name))});
	}
	// `tune` changes the options before the start (M7's admission, the timing).
	void begin(std::vector<PeerAddress> seeds, const std::function<void(membership::Options&)>& tune = {}) {
		membership::Options o;
		o.name = "node" + std::to_string(host.node);
		o.http = "127.0.0.1:8880";
		o.peer = "127.0.0.1:" + std::to_string(host.port());
		o.seeds = std::move(seeds);
		o.boot = 1000 + host.node;
		o.dial = bounds::dial;
		if (tune)
			tune(o);
		membership = std::make_unique<membership::Membership>(*host.transport, *client, *service,
															   task::scheduler_ref::of(host.loops[0]->scheduler), host.executors(),
															   pins, host.tls, root.get(), o);
		membership->on_transition = [this](const membership::Transition& t) {
			std::lock_guard hold(mutex);
			transitions.emplace_back(t, steady::now());
		};
		membership->on_refused = [this](const membership::Refusal& r) {
			std::lock_guard hold(mutex);
			refusals.push_back(r);
		};
		membership->on_admission = [this](membership::AdmissionOutcome a, std::uint64_t) {
			std::lock_guard hold(mutex);
			outcomes.emplace_back(a, steady::now());
		};
		membership->serve();
		host.start();
		membership->start();
	}
	PeerAddress address() const { return {"127.0.0.1", host.port()}; }
	template <class F> auto home(F f) { return host.loops[0]->at(std::move(f)); }
	std::size_t members() { return home([&] { return membership->directory().size(); }); }
	std::uint64_t version() { return home([&] { return membership->version(); }); }
	NodeId leader() { return home([&] { return membership->leader(); }); }
	std::uint64_t keepalives() { return home([&] { return membership->keepalives(); }); }
	std::vector<std::string> refused_reasons() {
		std::lock_guard hold(mutex);
		std::vector<std::string> r;
		for (const auto& x : refusals)
			r.push_back(x.reason);
		return r;
	}
	// The answer of a keepalive this node sends `to` over its transport, or nullopt when it failed.
	std::optional<rpc::KeepaliveAnswer> ask(NodeId to) {
		std::promise<std::optional<rpc::KeepaliveAnswer>> p;
		client->unary(to, rpc::Method::keepalive, rpc::Keepalive{"probe", "a:1", "127.0.0.1:1", 1, 0}.encode(), {},
					  rpc::Clock::now() + 2s, [&](std::optional<rpc::Failure> f, rpc::Reply r) {
						  p.set_value(f ? std::nullopt : std::optional(rpc::KeepaliveAnswer::decode(r.envelope)));
					  });
		return p.get_future().get();
	}
	void end() {
		if (membership && host.running)
			home([&] { membership->stop(); });
		host.stop();
	}
	~Node() { end(); }
};

struct Three {
	Certificates certs{std::filesystem::current_path() / ("test_node.tls." + std::to_string(::getpid())), 3, uri};
	std::unique_ptr<Node> nodes[3];
	// With `root3`, node 3 holds a root too, naming node 1 (the founder's) as the leader.
	explicit Three(bool root3 = false) {
		for (NodeId n = 1; n <= 3; ++n)
			nodes[n - 1] = std::make_unique<Node>(certs, n, "node" + std::to_string(n), cluster_id('X'), n == 1, root3 && n == 3);
		nodes[0]->begin({});
		nodes[1]->begin({nodes[0]->address()});
		nodes[2]->begin({nodes[0]->address()});
	}
	Node& operator[](NodeId n) { return *nodes[n - 1]; }
	bool formed() {
		for (auto& n : nodes)
			if (n->members() != 3 || n->version() != 3)
				return false;
		return true;
	}
	~Three() {
		for (auto& n : nodes)
			n.reset();
		std::error_code ignored;
		std::filesystem::remove_all(certs.path(""), ignored);
	}
};

void test_form() {
	Three c;
	CHECK(until([&] { return c.formed(); }, bounds::formation));
	for (NodeId n = 1; n <= 3; ++n) {
		CHECK_EQ(c[n].leader(), 1u);
		const auto directory = c[n].home([&] { return c[n].membership->directory(); });
		for (NodeId m = 1; m <= 3; ++m) {
			CHECK(directory.count(m) == 1);
			CHECK(directory.count(m) && directory.at(m).peer == "127.0.0.1:" + std::to_string(c[m].host.port()));
			CHECK(directory.count(m) && directory.at(m).pin == bytes(c.certs.pin("node" + std::to_string(m))));
			if (m != n)
				CHECK(c[n].pins.pin(m) == std::optional(c.certs.pin("node" + std::to_string(m))));
		}
	}
	// Nodes 2 and 3 never shared a seed: each reaches the other through the directory alone.
	const auto a = c[2].ask(3);
	CHECK(a && a->leader == 1 && a->epoch == 3);
	const auto b = c[3].ask(2);
	CHECK(b && b->leader == 1 && b->epoch == 3);
	CHECK_EQ(c[1].root->records, 2);
	// Node 1 logged nodes 2 and 3 up once each, and nothing else.
	std::lock_guard hold(c[1].mutex);
	CHECK_EQ(c[1].transitions.size(), 2u);
	for (const auto& [t, at] : c[1].transitions)
		CHECK(t.to == membership::Liveness::up && t.from == membership::Liveness::down && (t.node == 2 || t.node == 3));
	CHECK(c[2].refused_reasons().empty() && c[3].refused_reasons().empty());
}

void test_refused() {
	Three c;
	CHECK(until([&] { return c.formed(); }, bounds::formation));
	using kronuz::consensus::transport::PinFault;
	// Another cluster under the same CA: its certificate names spiffe://c2/.
	c.certs.issue("other4", "spiffe://c2/xapiand/node/4");
	Node other(c.certs, 4, "other4", cluster_id('Y'), false);
	other.begin({c[1].address()});
	CHECK(until([&] { return other.refused_reasons().size() >= 2; }, bounds::refusals));
	for (const auto& reason : other.refused_reasons())
		CHECK_EQ(reason, std::string("cluster"));
	CHECK(until([&] { return c[1].pins.refused(PinFault::cluster) >= 2; }, bounds::refusals));
	CHECK_EQ(other.members(), 0u);
	other.end();
	// Another cluster's CA (D150: each cluster its own): refused before any pin, both ways.
	c.certs.issue("rogue5", "spiffe://c3/xapiand/node/5", true);
	Node rogue(c.certs, 5, "rogue5", cluster_id('Z'), false);
	rogue.begin({c[1].address()});
	CHECK(until([&] { return rogue.refused_reasons().size() >= 2; }, bounds::refusals));
	for (const auto& reason : rogue.refused_reasons())
		CHECK(reason == "tls" || reason == "cluster");
	std::printf("rogue: %s; node 1 unverified %llu\n", rogue.refused_reasons().front().c_str(),
				static_cast<unsigned long long>(c[1].pins.refused(PinFault::unverified)));
	CHECK_EQ(rogue.members(), 0u);
	rogue.end();
	CHECK_EQ(c[1].members(), 3u);
	CHECK_EQ(c[1].root->records, 2);
	// A re-keyed certificate for node 3, which node 2 never met: its pin is the directory's.
	c.certs.issue("rekeyed3", uri + "3");
	Node impostor(c.certs, 3, "rekeyed3", cluster_id('X'), false);
	const auto before = c[2].pins.refused(PinFault::repinned);
	impostor.begin({c[2].address()});
	CHECK(until([&] { return c[2].pins.refused(PinFault::repinned) > before; }, bounds::refusals));
	CHECK(c[2].pins.pin(3) == std::optional(c.certs.pin("node3")));
	impostor.end();
	const auto a = c[2].ask(3);
	CHECK(a && a->leader == 1);
}

void test_retired() {
	Three c;
	CHECK(until([&] { return c.formed(); }, bounds::formation));
	CHECK(c[2].ask(3).has_value());
	const auto at = steady::now();
	c[1].home([&] { c[1].root->remove(3); });
	CHECK(until([&] { return !c[1].pins.contains(3) && !c[2].pins.contains(3); }, bounds::membership_change));
	std::printf("retired: refused everywhere in %lld ms\n",
				static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(steady::now() - at).count()));
	CHECK(!c[2].ask(3).has_value());
	CHECK(!c[3].ask(2).has_value());
	CHECK_EQ(c[2].members(), 2u);
	CHECK_EQ(c[2].version(), 4u);
}

void test_down() {
	Three c;
	CHECK(until([&] { return c.formed(); }, bounds::formation));
	const auto killed = steady::now();
	c[3].end();
	CHECK(until(
		[&] {
			std::lock_guard hold(c[1].mutex);
			return c[1].transitions.size() >= 4;
		},
		bounds::down));
	std::lock_guard hold(c[1].mutex);
	CHECK_EQ(c[1].transitions.size(), 4u);
	if (c[1].transitions.size() == 4) {
		const auto& [suspect, suspect_at] = c[1].transitions[2];
		const auto& [down, down_at] = c[1].transitions[3];
		CHECK(suspect.node == 3 && suspect.from == membership::Liveness::up && suspect.to == membership::Liveness::suspect);
		CHECK(down.node == 3 && down.from == membership::Liveness::suspect && down.to == membership::Liveness::down);
		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(down_at - killed).count();
		std::printf("down: logged %lld ms after the kill\n", static_cast<long long>(ms));
		CHECK(ms >= bounds::down_earliest.count() && ms <= bounds::down_latest.count());
	}
	CHECK(c[1].home([&] { return c[1].membership->liveness()->state(2); }) == membership::Liveness::up);
}

// "Whom a node asks": a leader that answers naming none is left, not asked forever, and followed back;
// a leader learned by redirect is asked, never named in an answer before it answers itself.
void test_leader_none() {
	Three c;
	CHECK(until([&] { return c.formed(); }, bounds::formation));
	c[1].home([&] { c[1].root->lead(0); });
	CHECK(until([&] { return c[2].leader() == 0 && c[3].leader() == 0; }, bounds::leader_change));
	c[1].home([&] { c[1].root->lead(1); });
	CHECK(until([&] { return c[2].leader() == 1 && c[3].leader() == 1; }, bounds::leader_change));
	// Node 1 names node 3, whose membership stopped: a keepalive to it waits out its deadline unanswered.
	// Node 2 asks node 3 on node 1's redirect and, asked meanwhile, names none: an echo would name 3.
	c[3].home([&] { c[3].membership->stop(); });
	c[1].home([&] { c[1].root->lead(3); });
	for (int probe = 0; probe < 5; ++probe) {
		CHECK(until([&] { return c[2].leader() == 3; }, bounds::leader_change));
		const auto a = c[1].ask(2);
		CHECK(a && a->leader == 0);
	}
	c[1].home([&] { c[1].root->lead(1); });
	CHECK(until([&] { return c[2].leader() == 1; }, bounds::leader_change));
	const auto a = c[3].ask(2);
	CHECK(a && a->leader == 1);  // heard answer as the leader: named again
}

// Two nodes whose stale views name each other: the redirects are hurried asks, at most two a tick
// beside the tick's own, and the real leader is followed once it answers.
void test_leaders_crossed() {
	Three c(true);
	CHECK(until([&] { return c.formed(); }, bounds::formation));
	c[1].home([&] { c[1].root->lead(3); });  // node 1 names node 3; node 3's root names node 1
	std::this_thread::sleep_for(500ms);
	const auto before = c[2].keepalives();
	std::this_thread::sleep_for(2s);
	const auto asked = c[2].keepalives() - before;
	std::printf("leaders_crossed: node 2 sent %llu keepalives in 2 s\n", static_cast<unsigned long long>(asked));
	CHECK(asked <= 15);  // three a tick, four ticks and one partial
	c[1].home([&] { c[1].root->lead(1); });
	CHECK(until([&] { return c[2].leader() == 1 && c[3].leader() == 1; }, bounds::leader_change));
}

// M7's retry per leader window (cluster-membership.md, the boot's table): node 2 restarts while the root
// records another boot of it, a process since gone. The root's first election answers its admission
// `duplicate` for 2 s; a second election 0.8 s after that first answer opens a window of its own, which
// still answers `duplicate` 2.5 s after the first. The restart waits that window out and is admitted.
void test_restart_window() {
	Certificates certs{std::filesystem::current_path() / ("test_node.tls." + std::to_string(::getpid())), 2, uri};
	constexpr std::uint64_t gone = 777;  // the admitted boot, whose process is gone
	Node one(certs, 1, "node1", cluster_id('X'), true);
	Node two(certs, 2, "node2", cluster_id('X'), false);
	one.root->lead(0);  // no election until node 2 asks
	one.root->admissions[2] = {5, 0, 0, gone};
	one.begin({});
	two.begin({one.address()}, [](membership::Options& o) {
		o.admit = true;
		o.admission = 5;
	});
	const auto asks = [&] { return one.home([&] { return one.root->asked[2]; }); };
	const auto elected = [&] {
		return one.home([&] { return one.membership->liveness() ? std::optional(one.membership->liveness()->elected()) : std::nullopt; });
	};
	// Node 2 reaches node 1, then the first election: node 2's next keepalive is answered `duplicate`.
	CHECK(until([&] { return two.keepalives() >= 2; }, bounds::first_keepalives));
	one.home([&] { one.root->lead(1); });
	CHECK(until([&] { return !asks().empty(); }, bounds::admission_asked));
	const auto first = asks().front();
	const auto e1 = elected();
	CHECK(e1 && first - *e1 < 1s);
	// The second election: node 1 steps down for a tick and leads again, its window open from then.
	std::this_thread::sleep_until(first + 800ms);
	one.home([&] { one.root->lead(0); });
	CHECK(until([&] { return !elected(); }, bounds::step_down));
	one.home([&] { one.root->lead(1); });
	CHECK(until([&] { return elected().has_value(); }, bounds::step_down));
	const auto e2 = *elected();
	std::printf("restart_window: second election %lld ms after the first answer\n",
				static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(e2 - first).count()));
	CHECK(e2 - first < 2s);  // its window holds past the first answer's 2.5 s retry
	CHECK(until(
		[&] {
			std::lock_guard hold(two.mutex);
			return !two.outcomes.empty();
		},
		bounds::admission));
	std::lock_guard hold(two.mutex);
	CHECK_EQ(two.outcomes.size(), 1u);
	if (!two.outcomes.empty()) {
		const auto& [outcome, at] = two.outcomes.front();
		std::printf("restart_window: %s %lld ms after the first answer\n", outcome == membership::AdmissionOutcome::admitted ? "admitted" : "refused",
					static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(at - first).count()));
		CHECK(outcome == membership::AdmissionOutcome::admitted);
		CHECK(at - e2 >= 2s);  // once the second election's window closed
	}
	CHECK(one.home([&] { return one.root->admissions[2].boot; }) == 1002u);
	two.end();
	one.end();
	std::error_code ignored;
	std::filesystem::remove_all(certs.path(""), ignored);
}

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"form", test_form}, {"refused", test_refused}, {"retired", test_retired}, {"down", test_down},
						  {"leader_none", test_leader_none}, {"leaders_crossed", test_leaders_crossed},
						  {"restart_window", test_restart_window}};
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
