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

// Write routing (src/cluster/write_route.h, cluster-release D8) over three hosts on loopback TLS. Every
// node serves forward_write over a fake group: one leader, the hint each other node answers, and a
// versioned store that applies a write once at its expected version.
//   fresh     a fresh hint: one forward, the leader itself: none
//   stale     a stale hint, no hint, a stale hint at the receiving node itself: followed once
//   election  a second miss answers 503 with Retry-After even when its redirect names the leader;
//             a redirect with no hint answers 503 after one forward
//   quorum    a leader with no quorum: 503 with Retry-After, the hint forgotten
//   unknown   a proposal cancelled after it applied answers 504 as an unknown outcome and is never
//             sent again; the client's retry at its version applies nothing twice
//   down      a hinted node with no connection: the next replica, which serves
//   bounds    a request relayed past D8's bound, a body past the buffered bound
//   deadline  the request's one deadline: a hinted node with no connection, then the next serves; a replica set
//             none of which connects answers 503 with Retry-After; a stalled leader 504 unknown, by the deadline
//   lookup_deadline  a root lookup with no leader known asks again only until the request's deadline
//   dead_hint the hinted node is routed but never accepts: its forward takes only its share, the next serves
//   record_deadline  a read's record reads over 3 indexes with no root leader end by the request's deadline
//   paths_deadline  a pattern's prefix read with no root leader ends by the request's deadline
//   xapiand_cluster_test_route [case]

#include "bounds.h"   // for cluster::testing::Bounds
#include "cluster/shard_map.h"
#include "cluster/write_route.h"
#include "rpc_pair.h"
#include "test_harness.h"

#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>

#include <algorithm>  // for std::min
#include <future>     // for std::promise
#include <thread>     // for std::thread
#include <cstring>  // for std::strcmp
#include <map>      // for std::map

namespace {

using cluster::LeaderHints;
using cluster::Routed;
using cluster::Served;
using cluster::ShardReplicas;
using cluster::StaticShardMap;

constexpr cluster::GroupId group = 7;
constexpr std::uint64_t incarnation = 3;

// The group as every node sees it.
struct World {
	std::mutex mutex;
	NodeId leader = 2;
	std::map<NodeId, NodeId> hint;            // what each non-leader answers; 0: no hint
	bool quorum = true;
	bool cancel_after_apply = false;          // the leader applies, then its proposal is cancelled
	std::map<std::string, std::uint64_t> versions;  // by path
	std::uint64_t applies = 0;
	std::map<NodeId, int> served;             // serve() calls by node
	std::map<NodeId, int> streamed;           // serve_stream() calls by node
	std::shared_ptr<task::event> stall;       // set: the leader's serve waits on it
	std::chrono::milliseconds slow{0};        // the leader's serve takes this long first
};

rpc::Failure status(rpc::Status s, std::string text = {}, NodeId leader = 0) {
	rpc::Failure f;
	f.fault = rpc::Fault::status;
	f.status = s;
	f.text = std::move(text);
	f.leader = leader;
	return f;
}

class FakeGroup final : public cluster::LocalWrites {
  public:
	FakeGroup(World& world, NodeId self) : world_(world), self_(self) {}
	task::task<Served> serve(rpc::Relayed request, std::string body, rpc::Clock::time_point) override {
		std::shared_ptr<task::event> stall;
		std::chrono::milliseconds slow{0};
		{
			std::lock_guard hold(world_.mutex);
			stall = world_.leader == self_ ? world_.stall : nullptr;
			slow = world_.leader == self_ ? world_.slow : slow;
		}
		if (stall) {
			co_await *stall;
		}
		if (slow > 0ms) {
			std::this_thread::sleep_for(slow);
		}
		std::lock_guard hold(world_.mutex);
		++world_.served[self_];
		Served s;
		if (request.group != group || request.incarnation != incarnation) {
			s.failure = status(rpc::Status::unknown_group);
		} else if (world_.leader != self_) {
			s.failure = status(rpc::Status::not_leader, {}, world_.hint[self_]);
		} else if (!world_.quorum) {
			s.failure = status(rpc::Status::unavailable, "no quorum");
		} else {
			const std::uint64_t expected = std::stoull(request.query.substr(request.query.find('=') + 1));
			auto& current = world_.versions[request.path];
			if (current != expected) {
				s.failure = status(rpc::Status::conflict, std::to_string(current));
			} else {
				current = expected + 1;
				++world_.applies;
				if (world_.cancel_after_apply) {
					s.failure = status(rpc::Status::unknown_outcome, "cancelled");
				} else {
					s.answer = {201, "text/plain", {{"X-Version", std::to_string(current)}}};
					s.body = "node " + std::to_string(self_) + " applied " + std::to_string(body.size()) + " bytes";
				}
			}
		}
		co_return s;
	}
	task::task<Served> serve_stream(rpc::Relayed request, std::shared_ptr<cluster::StreamedBody> body, rpc::Clock::time_point) override {
		{
			std::lock_guard hold(world_.mutex);
			++world_.streamed[self_];
		}
		std::uint64_t bytes = 0;
		for (bool more = true; more;) {
			std::string chunk;
			more = co_await body->read(chunk);
			bytes += chunk.size();
		}
		Served s;
		std::lock_guard hold(world_.mutex);
		if (world_.leader != self_ || request.streamed != body->length()) {
			s.failure = status(rpc::Status::not_leader);
		} else {
			s.answer = {201, "text/plain", {}};
			s.body = "node " + std::to_string(self_) + " streamed " + std::to_string(bytes) + " bytes";
		}
		co_return s;
	}

  private:
	World& world_;
	NodeId self_;
};

// Three nodes serving forward_write; node 4 is pinned and has no address, or, `silent`, an address whose listener
// never accepts: a call to it is routed and held pending until its deadline.
struct Cluster {
	Certificates certs{std::filesystem::current_path() / ("test_route.tls." + std::to_string(::getpid())), 4};
	asio::io_context silent_io;
	asio::ip::tcp::acceptor silent{silent_io};
	World world;
	Host hosts[3]{Host{1}, Host{2}, Host{3}};
	std::vector<std::unique_ptr<rpc::Client>> clients;
	std::vector<std::unique_ptr<rpc::Service>> services;
	std::vector<std::unique_ptr<FakeGroup>> groups;
	std::vector<std::unique_ptr<cluster::RpcWritePeers>> peers;
	std::vector<std::unique_ptr<StaticShardMap>> maps;
	std::vector<std::unique_ptr<LeaderHints>> hints;
	ShardReplicas shard{group, incarnation, {2, 3, 1}};
	std::chrono::milliseconds budget = 4s;   // each request's deadline, from when it is received

	explicit Cluster(std::uint64_t body_bytes = rpc::envelope_bytes, bool silent4 = false) {
		auto a = addresses({&hosts[0], &hosts[1], &hosts[2]});
		if (silent4) {
			const asio::ip::tcp::endpoint loopback(asio::ip::make_address("127.0.0.1"), 0);
			silent.open(loopback.protocol());
			silent.bind(loopback);
			silent.listen();
			a[4] = {"127.0.0.1", silent.local_endpoint().port()};
		}
		for (auto& h : hosts) {
			h.open(certs, 4, a);
			clients.push_back(std::make_unique<rpc::Client>(*h.transport, h.executors()));
			services.push_back(std::make_unique<rpc::Service>(*h.transport, h.executors()));
			groups.push_back(std::make_unique<FakeGroup>(world, h.node));
			peers.push_back(std::make_unique<cluster::RpcWritePeers>(*clients.back()));
			maps.push_back(std::make_unique<StaticShardMap>(h.node));
			hints.push_back(std::make_unique<LeaderHints>());
			auto* local = groups.back().get();
			auto scheduler = task::scheduler_ref::of(h.loops[0]->scheduler);
			services.back()->serve(rpc::Method::forward_write, [scheduler, local, body_bytes](std::shared_ptr<rpc::ServerCall> call) {
				cluster::serve_forward_write(scheduler, *local, std::move(call), body_bytes);
			});
		}
		for (auto& h : hosts)
			h.start();
	}
	// A write received at `node`, expecting the path's version `expected`.
	Routed write(NodeId node, std::uint64_t expected = 0, std::string path = "/idx/doc", std::string body = "{}") {
		rpc::Relayed r;
		r.verb = "PUT";
		r.path = std::move(path);
		r.query = "version=" + std::to_string(expected);
		r.content_type = "application/json";
		const auto n = node - 1;
		return task::sync_wait(cluster::route_write(*maps[n], *hints[n], *groups[n], *peers[n], shard, std::move(r), std::move(body), rpc::Clock::now() + budget));
	}
	// A write received at `node` whose body streams.
	std::optional<Routed> stream(NodeId node, cluster::BodyReader& body) {
		rpc::Relayed r;
		r.verb = "PUT";
		r.path = "/idx/blob";
		r.query = "version=0";
		r.content_type = "application/octet-stream";
		const auto n = node - 1;
		return task::sync_wait(cluster::route_stream(*maps[n], *hints[n], *peers[n], shard, std::move(r), body, rpc::Clock::now() + budget));
	}
	NodeId hinted(NodeId node) { return hints[node - 1]->leader(group, incarnation); }
	void set(NodeId leader, std::map<NodeId, NodeId> hint) {
		std::lock_guard hold(world.mutex);
		world.leader = leader;
		world.hint = std::move(hint);
	}
	std::uint64_t applies() {
		std::lock_guard hold(world.mutex);
		return world.applies;
	}
	// What the groups' loops write, read under the mutex they write it under: the serve() and serve_stream() calls
	// `node`'s group took, a path's version.
	int served(NodeId node) {
		std::lock_guard hold(world.mutex);
		return world.served[node];
	}
	int streamed(NodeId node) {
		std::lock_guard hold(world.mutex);
		return world.streamed[node];
	}
	std::uint64_t version(const std::string& path) {
		std::lock_guard hold(world.mutex);
		return world.versions[path];
	}
	~Cluster() {
		if (world.stall)
			world.stall->set();
		for (auto& h : hosts)
			h.stop();
	}
};

// A client's body of `total` bytes, read `chunk` bytes at a time.
class Chunks final : public cluster::BodyReader {
  public:
	Chunks(std::uint64_t total, std::uint64_t chunk) : total_(total), chunk_(chunk) {}
	std::uint64_t length() const override { return total_; }
	task::task<bool> read(std::string& chunk) override {
		const auto n = std::min(chunk_, total_ - read_);
		chunk.assign(n, 'y');
		read_ += n;
		co_return read_ < total_;
	}

  private:
	std::uint64_t total_, chunk_, read_ = 0;
};

// A body that says `length` bytes and yields `yields`, `chunk` at a time.
class Misread final : public cluster::BodyReader {
  public:
	Misread(std::uint64_t length, std::uint64_t yields, std::uint64_t chunk) : length_(length), chunks_(yields, chunk) {}
	std::uint64_t length() const override { return length_; }
	task::task<bool> read(std::string& chunk) override { co_return co_await chunks_.read(chunk); }

  private:
	std::uint64_t length_;
	Chunks chunks_;
};

bool served_by(const Routed& r, NodeId node) {
	return r.served.body.starts_with("node " + std::to_string(node) + " applied");
}

void test_fresh() {
	Cluster c;
	c.set(2, {{1, 2}, {3, 2}});
	c.hints[0]->learn(group, incarnation, 2);
	auto r = c.write(1);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 1u);
	CHECK(served_by(r, 2));
	CHECK(!r.retry_after && !r.unknown_outcome);
	CHECK(r.served.answer.headers == (std::vector<std::pair<std::string, std::string>>{{"X-Version", "1"}}));
	// The leader receives a write: no forward.
	r = c.write(2, 1);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 0u);
	CHECK(served_by(r, 2));
	CHECK_EQ(c.applies(), 2u);
	// A hint learned from the answer: node 3 asks the record's preferred leader, 2, and keeps it.
	r = c.write(3, 2);
	CHECK_EQ(r.forwards, 1u);
	CHECK_EQ(c.hinted(3), NodeId(2));
}

void test_stale() {
	Cluster c;
	c.set(2, {{1, 2}, {3, 2}});
	// Node 1 last heard 3 lead: 3 redirects to 2, which node 1 follows.
	c.hints[0]->learn(group, incarnation, 3);
	auto r = c.write(1);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 2u);
	CHECK(served_by(r, 2));
	CHECK_EQ(c.hinted(1), NodeId(2));
	r = c.write(1, 1);
	CHECK_EQ(r.forwards, 1u);
	CHECK_EQ(r.status, 201);
	// No hint, and the record prefers 3, which no longer leads: its redirect is followed once.
	c.shard.replicas = {3, 2, 1};
	c.hints[0]->forget(group, incarnation);
	r = c.write(1, 2);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 2u);
	CHECK(served_by(r, 2));
	// Node 3 is the record's first and no longer leads: its own miss, then one forward to 1.
	c.set(1, {{2, 1}, {3, 1}});
	r = c.write(3, 3);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 1u);
	CHECK(served_by(r, 1));
	CHECK_EQ(c.hinted(3), NodeId(1));
	// The receiving node led before: its own miss, then one forward.
	c.hints[0]->learn(group, incarnation, 1);
	c.set(3, {{1, 3}, {2, 3}});
	r = c.write(1, 4);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 1u);
	CHECK(served_by(r, 3));
	CHECK_EQ(c.applies(), 5u);
	CHECK_EQ(c.version("/idx/doc"), 5u);
}

void test_election() {
	Cluster c;
	// Node 1 leads, but its hint names 3, 3's names 2 and 2's names 1: the second miss ends it.
	c.set(1, {{3, 2}, {2, 1}});
	c.hints[0]->learn(group, incarnation, 3);
	auto r = c.write(1);
	CHECK_EQ(r.status, 503);
	CHECK_EQ(r.forwards, 2u);
	CHECK(r.retry_after == cluster::retry_after);
	CHECK(r.served.failure && r.served.failure->status == rpc::Status::not_leader);
	CHECK_EQ(c.applies(), 0u);
	CHECK_EQ(c.served(1), 0);
	// A redirect with no hint (a replica that has not heard a leader): the next untried replica, which leads.
	c.set(2, {{1, 0}, {3, 0}});
	c.hints[0]->learn(group, incarnation, 3);
	r = c.write(1);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 2u);
	CHECK(served_by(r, 2));
	CHECK_EQ(c.hinted(1), NodeId(2));
	CHECK_EQ(c.applies(), 1u);
	// An election with no leader anywhere: two misses with no hint end it.
	c.set(0, {{1, 0}, {2, 0}, {3, 0}});
	c.hints[0]->learn(group, incarnation, 3);
	r = c.write(1, 1);
	CHECK_EQ(r.status, 503);
	CHECK_EQ(r.forwards, 2u);
	CHECK(r.retry_after == cluster::retry_after);
	CHECK_EQ(c.hinted(1), NodeId(0));
	CHECK_EQ(c.applies(), 1u);
}

void test_quorum() {
	Cluster c;
	c.set(2, {{1, 2}, {3, 2}});
	{
		std::lock_guard hold(c.world.mutex);
		c.world.quorum = false;
	}
	c.hints[0]->learn(group, incarnation, 2);
	auto r = c.write(1);
	CHECK_EQ(r.status, 503);
	CHECK_EQ(r.forwards, 1u);
	CHECK(r.retry_after == cluster::retry_after);
	CHECK(r.served.failure && r.served.failure->status == rpc::Status::unavailable);
	CHECK_EQ(c.hinted(1), NodeId(0));
	CHECK_EQ(c.applies(), 0u);
}

void test_unknown() {
	Cluster c;
	c.set(2, {{1, 2}, {3, 2}});
	{
		std::lock_guard hold(c.world.mutex);
		c.world.cancel_after_apply = true;
	}
	c.hints[0]->learn(group, incarnation, 2);
	auto r = c.write(1);
	CHECK_EQ(r.status, 504);
	CHECK(r.unknown_outcome);
	CHECK(!r.retry_after);
	CHECK_EQ(r.forwards, 1u);
	CHECK_EQ(c.applies(), 1u);
	CHECK_EQ(c.served(2), 1);
	CHECK_EQ(c.served(3), 0);
	// The client retries at the version it sent: the write applied once, so the retry conflicts.
	{
		std::lock_guard hold(c.world.mutex);
		c.world.cancel_after_apply = false;
	}
	r = c.write(1, 0);
	CHECK_EQ(r.status, 409);
	CHECK(r.served.failure && r.served.failure->text == "1");
	CHECK_EQ(c.applies(), 1u);
}

void test_down() {
	Cluster c;
	c.set(2, {{1, 2}, {3, 2}});
	c.shard.replicas = {4, 2, 3};
	c.hints[0]->learn(group, incarnation, 4);
	auto r = c.write(1);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 2u);
	CHECK(served_by(r, 2));
	CHECK_EQ(c.hinted(1), NodeId(2));
	// The directory holds 4 down: the record's first replica up, with no hint.
	c.hints[2]->forget(group, incarnation);
	c.maps[2]->set_down(4, true);
	r = c.write(3, 1);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 1u);
}

// routed-write.md, "Reachability": a node the transport reported gone is never picked first, even as the hinted
// leader; a redirect naming it is followed, and its answer makes it reachable again.
void test_gone() {
	Cluster c;
	c.set(2, {{1, 2}, {3, 2}});
	c.hints[0]->learn(group, incarnation, 2);
	c.hints[0]->gone(2);
	auto r = c.write(1);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 2u);
	CHECK(served_by(r, 2));
	CHECK_EQ(c.served(3), 1);
	CHECK(c.hints[0]->reachable(2));
	// Heard again: the hint goes first.
	r = c.write(1, 1);
	CHECK_EQ(r.forwards, 1u);
	CHECK_EQ(c.served(3), 1);
	// Both other replicas gone and no hint: the receiving node asks itself, then follows its redirect.
	c.hints[0]->forget(group, incarnation);
	c.hints[0]->gone(2);
	c.hints[0]->gone(3);
	r = c.write(1, 2);
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 1u);
	CHECK_EQ(c.served(1), 1);
	CHECK_EQ(c.served(3), 1);
	CHECK(!c.hints[0]->reachable(3));
}

void test_bounds() {
	Cluster c(1024);
	c.set(2, {{1, 2}, {3, 2}});
	c.hints[0]->learn(group, incarnation, 2);
	auto r = c.write(1, 0, "/idx/big", std::string(2048, 'x'));
	CHECK_EQ(r.status, 413);
	CHECK_EQ(r.forwards, 1u);
	CHECK(!r.unknown_outcome);
	CHECK_EQ(c.applies(), 0u);
	// A request relayed past D8's bound: refused before it reaches the group.
	rpc::Relayed relayed;
	relayed.verb = "PUT";
	relayed.path = "/idx/doc";
	relayed.query = "version=0";
	relayed.group = group;
	relayed.incarnation = incarnation;
	relayed.hops = cluster::max_attempts + 1;
	auto o = std::make_shared<Outcome>();
	c.clients[0]->unary(2, rpc::Method::forward_write, relayed.encode(), "{}", rpc::Clock::now() + 5s,
						[o](std::optional<rpc::Failure> f, rpc::Reply reply) {
							o->reply = std::move(reply);
							o->end(f);
						});
	REQUIRE(o->wait());
	REQUIRE(o->failure.has_value());
	CHECK(o->failure->status == rpc::Status::bad_request);
	CHECK_EQ(c.served(2), 0);
	// A body past the buffered bound that its sender streams: the leader's view reads it whole.
	Chunks blob(4096, 1000);
	auto s = c.stream(1, blob);
	REQUIRE(s.has_value());
	CHECK_EQ(s->status, 201);
	CHECK_EQ(s->forwards, 1u);
	CHECK_EQ(s->served.body, std::string("node 2 streamed 4096 bytes"));
	CHECK_EQ(c.streamed(2), 1);
	CHECK_EQ(c.served(2), 0);
	// A streamed length the call's own contradicts: refused before the group.
	relayed.hops = 1;
	relayed.streamed = 4096;
	auto m = std::make_shared<Outcome>();
	c.clients[0]->unary(2, rpc::Method::forward_write, relayed.encode(), "{}", rpc::Clock::now() + 5s,
						[m](std::optional<rpc::Failure> f, rpc::Reply reply) {
							m->reply = std::move(reply);
							m->end(f);
						});
	REQUIRE(m->wait());
	REQUIRE(m->failure.has_value());
	CHECK(m->failure->status == rpc::Status::bad_request);
	CHECK_EQ(c.streamed(2), 1);
	// A body that yields past its length, or ends short of it: its call is cancelled, never pushed past its length nor
	// ended short, and the leader's view answers no write (S11).
	for (const auto yields : {std::uint64_t{4096 + 500}, std::uint64_t{4096 - 500}}) {
		Misread misread(4096, yields, 1000);
		auto cut = c.stream(1, misread);
		REQUIRE(cut.has_value());
		CHECK_GE(cut->status, 500);
		CHECK(cut->served.failure.has_value());
		CHECK(!cut->served.body.starts_with("node 2 streamed"));
	}
	// The hint table's bound: the lowest group goes first.
	LeaderHints small(2);
	small.learn(1, 1, 5);
	small.learn(2, 1, 6);
	small.learn(3, 1, 7);
	CHECK_EQ(small.size(), 2u);
	CHECK_EQ(small.leader(1, 1), NodeId(0));
	CHECK_EQ(small.leader(3, 1), NodeId(7));
	CHECK_EQ(small.leader(3, 2), NodeId(0));  // another incarnation knows nothing
}

// The request's one deadline (request_budget at a receiving node): every forward ends by it, whatever its target does.
void test_deadline() {
	Cluster c;
	c.budget = 1s;
	c.set(2, {{1, 2}, {3, 2}});
	c.shard.replicas = {4, 2, 3};
	// The hinted node has no connection: the next replica serves within the deadline.
	c.hints[0]->learn(group, incarnation, 4);
	auto t0 = rpc::Clock::now();
	auto r = c.write(1);
	auto took = rpc::Clock::now() - t0;
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 2u);
	CHECK(served_by(r, 2));
	CHECK(took < 1500ms);
	// No replica connects: 503 with Retry-After by the deadline, never the forward's own wait.
	c.shard.replicas = {4};
	c.hints[0]->forget(group, incarnation);
	t0 = rpc::Clock::now();
	r = c.write(1, 1);
	took = rpc::Clock::now() - t0;
	CHECK_EQ(r.status, 503);
	CHECK(r.retry_after.has_value());
	CHECK(r.served.failure && r.served.failure->retry_safe());
	CHECK(took < 1500ms);
	std::printf("deadline: no replica connects, 503 after %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
	// The leader stalls after the forward is sent: an unknown outcome (504) by the deadline, sent once.
	c.shard.replicas = {2, 3, 1};
	c.hints[0]->learn(group, incarnation, 2);
	{
		std::lock_guard hold(c.world.mutex);   // serve reads it under the mutex, on the peers' threads
		c.world.stall = std::make_shared<task::event>();
	}
	t0 = rpc::Clock::now();
	r = c.write(1, 1);
	took = rpc::Clock::now() - t0;
	CHECK_EQ(r.status, 504);
	CHECK(r.unknown_outcome);
	CHECK_EQ(r.forwards, 1u);
	CHECK(took < 1500ms);
	std::printf("deadline: the leader stalls, %d after %lld ms\n", r.status, static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
}

// T2: the hinted node is routed but never accepts, so its forward is held pending, never refused at once. The forward
// takes an equal share of the deadline, which leaves the next replica its turn: node 2 serves within the deadline.
void test_dead_hint() {
	Cluster c(rpc::envelope_bytes, true);
	c.budget = 1s;
	c.set(2, {{1, 2}, {3, 2}});
	c.shard.replicas = {4, 2, 3};
	c.hints[0]->learn(group, incarnation, 4);
	const auto t0 = rpc::Clock::now();
	const auto r = c.write(1);
	const auto took = rpc::Clock::now() - t0;
	CHECK_EQ(r.status, 201);
	CHECK_EQ(r.forwards, 2u);
	CHECK(served_by(r, 2));
	CHECK(took < 1500ms);
	std::printf("dead_hint: %d after %lld ms\n", r.status, static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
}

// S1: a forward to a shard's only replica (the default, num_replicas 0) is the last one possible, so it takes everything
// left of the deadline, never half: a serve needing 700, 1100 or 1500 ms of a 2000 ms budget answers 201 each time.
void test_rf1_share() {
	Cluster c;
	c.budget = 2s;
	c.set(2, {});
	c.shard.replicas = {2};
	for (const auto need : {700ms, 1100ms, 1500ms}) {
		{
			std::lock_guard hold(c.world.mutex);
			c.world.slow = need;
		}
		const auto t0 = rpc::Clock::now();
		const auto r = c.write(1, 0, "/idx/doc" + std::to_string(need.count()));
		const auto took = rpc::Clock::now() - t0;
		std::printf("rf1_share: node 2 needs %lld ms of a 2000 ms budget: %d after %lld ms\n", static_cast<long long>(need.count()),
					r.status, static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
		CHECK_EQ(r.status, 201);
		CHECK_EQ(r.forwards, 1u);
		CHECK(served_by(r, 2));
	}
	std::lock_guard hold(c.world.mutex);
	c.world.slow = 0ms;
}

// U1: a schema save's replace (SchemasLRU::record_schema -> ShardMap::replace_attributes) with no root leader known asks
// again only until the request's deadline, never lookup_budget.
void test_attributes_deadline() {
	Cluster c;
	asio::io_context io;
	auto work = asio::make_work_guard(io);
	std::thread loop([&io] { io.run(); });
	{
		cluster::ShardMap map(nullptr, 1, {}, io.get_executor(), {c.clients[0].get(), [] { return NodeId(0); }});
		const auto t0 = rpc::Clock::now();
		const auto a = task::sync_wait(map.replace_attributes("a", strata::placement::namespace_stamp{1, 1}, "A", t0 + 1s));
		const auto took = rpc::Clock::now() - t0;
		CHECK(a.outcome == cluster::membership::AttributesAnswer::Outcome::unknown);
		CHECK(took < 1500ms);
		std::printf("attributes_deadline: unknown after %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
		std::promise<void> stopped;
		asio::post(io, [&] {
			map.stop();
			stopped.set_value();
		});
		stopped.get_future().get();
	}
	work.reset();
	loop.join();
}

// A request's root lookup with no root leader known asks again only until the request's deadline, not lookup_budget.
void test_lookup_deadline() {
	Cluster c;
	asio::io_context io;
	auto work = asio::make_work_guard(io);
	std::thread loop([&io] { io.run(); });
	{
		cluster::ShardMap map(nullptr, 1, {}, io.get_executor(), {c.clients[0].get(), [] { return NodeId(0); }});
		const auto t0 = rpc::Clock::now();
		const auto s = task::sync_wait(map.shards("a", t0 + 500ms));
		const auto took = rpc::Clock::now() - t0;
		CHECK(s.outcome == cluster::IndexShards::Outcome::unknown);
		CHECK(took < 1500ms);
		std::printf("lookup_deadline: unknown after %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
		std::promise<void> stopped;
		asio::post(io, [&] {
			map.stop();
			stopped.set_value();
		});
		stopped.get_future().get();
	}
	work.reset();
	loop.join();
}

// A placement's found at its serving node (`node == self_`: found_here -> ReplicaCalls::found -> found_replica) reads
// the root's record with the placement's bound: with no root leader known, the read ends by that deadline, not a
// fresh budget of its own.
void test_found_read_deadline() {
	Cluster c;
	asio::io_context io;
	auto work = asio::make_work_guard(io);
	std::thread loop([&io] { io.run(); });
	{
		cluster::ShardMap map(nullptr, 1, {}, io.get_executor(), {c.clients[0].get(), [] { return NodeId(0); }});
		const auto t0 = rpc::Clock::now();
		const auto placement = cluster::testing::Bounds::until(t0 + 1s);
		const auto read = map.read_index("p", placement);
		const auto took = rpc::Clock::now() - t0;
		CHECK(read.outcome == cluster::RecordRead::Outcome::unknown);
		CHECK(took < 2s);
		std::printf("found_read_deadline: unknown after %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
		std::promise<void> stopped;
		asio::post(io, [&] {
			map.stop();
			stopped.set_value();
		});
		stopped.get_future().get();
	}
	work.reset();
	loop.join();
}

// T3: a read naming 3 indexes reads each one's record as pass_gates does, by half of the request's deadline; with no
// root leader known every read ends by it, never lookup_budget each.
void test_record_deadline() {
	Cluster c;
	asio::io_context io;
	auto work = asio::make_work_guard(io);
	std::thread loop([&io] { io.run(); });
	{
		cluster::ShardMap map(nullptr, 1, {}, io.get_executor(), {c.clients[0].get(), [] { return NodeId(0); }});
		const auto t0 = rpc::Clock::now();
		const auto reads_by = cluster::share(t0 + 1s, 2);
		for (const char* index : {"a", "b", "c"}) {
			const auto read = task::sync_wait(map.stamped(index, reads_by));
			CHECK(read.outcome == cluster::membership::RootRead::Outcome::unknown);
		}
		const auto took = rpc::Clock::now() - t0;
		CHECK(took < 1500ms);
		std::printf("record_deadline: 3 reads unknown after %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
		std::promise<void> stopped;
		asio::post(io, [&] {
			map.stop();
			stopped.set_value();
		});
		stopped.get_future().get();
	}
	work.reset();
	loop.join();
}

// A pattern's prefix read (expand_paths) from a chore with no root leader known ends by the request's deadline, never
// lookup_budget.
void test_paths_deadline() {
	Cluster c;
	asio::io_context io;
	auto work = asio::make_work_guard(io);
	std::thread loop([&io] { io.run(); });
	{
		cluster::ShardMap map(nullptr, 1, {}, io.get_executor(), {c.clients[0].get(), [] { return NodeId(0); }});
		const auto t0 = rpc::Clock::now();
		const auto found = map.index_paths("a", 0, t0 + 500ms);
		const auto took = rpc::Clock::now() - t0;
		CHECK(!found.has_value());
		CHECK(took < 1500ms);
		std::printf("paths_deadline: unknown after %lld ms\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(took).count()));
		std::promise<void> stopped;
		asio::post(io, [&] {
			map.stop();
			stopped.set_value();
		});
		stopped.get_future().get();
	}
	work.reset();
	loop.join();
}

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"fresh", test_fresh},       {"stale", test_stale}, {"election", test_election},
	                      {"quorum", test_quorum},     {"unknown", test_unknown}, {"down", test_down},
	                      {"bounds", test_bounds}, {"gone", test_gone}, {"deadline", test_deadline},
	                      {"lookup_deadline", test_lookup_deadline}, {"found_read_deadline", test_found_read_deadline}, {"dead_hint", test_dead_hint},
	                      {"record_deadline", test_record_deadline}, {"paths_deadline", test_paths_deadline},
	                      {"rf1_share", test_rf1_share}, {"attributes_deadline", test_attributes_deadline}};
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
