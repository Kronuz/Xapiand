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

// The shard map over the root's placement records (src/cluster/shard_map.h,
// docs/mechanisms/shard-groups.md): a lone root voter's RootRecords on a Groups of one loop, its
// nodes recorded as membership records them.
//   place    rf honored: rf 3, 2 (two data voters and a witness) and 5 (short) on three nodes,
//            leaderships spread; a second create answers the record it has
//   join     a node recorded after the first index takes the next index's shard (the fewest groups)
//   leave    a leaving node takes no shard of a later index; its earlier shard stays recorded
//   restart  the map reads the same after the root group closes and reopens; nested paths by prefix
//   install  what each node opens of a shard's group: founders with the voters, a joiner, none
//   drop     an index's record erased as a delete erases it (its tombstone, then the last ack's empty one); a path
//            already erased is done, a path no record can have is refused; nested records stay
//   read     the record read at the root (R1): present, absent at a moving root index; unknown off the root
//   quiesce  a lookup that knows no root leader, asked again to its 30 s bound, answers unknown within one
//            backoff of the map's quiesce, and one begun after answers at once (docs/mechanisms/stop.md)
//   destroyed a map destroyed off its home loop with a timer, a root op, a found or its answer, a post, an ask's
//            reply or a served call pending: each finds it gone (ASan names a handler that runs it); `destroyed PART` runs one
//   patterns the root's answer to each pattern set of master's walk fixture is the walk's (parity, nested paths)
//   departure_size    M6's leave check: refused naming each index whose rf the active nodes left
//                     (none down) cannot hold, and naming the root on its node; a leaving node answers its state
//   departure_race    two leaves issued together on 4 nodes at rf 3: one passes, one refused naming the index
//   departure_concurrent  M6's concurrent-leave guard: 20 rounds of 5 leaves issued together on 6 active
//                     nodes at rf 4; each round exactly 2 pass and 3 are refused naming the index
//   departure_retire  a leaving node retires only once it holds no group; then it is no member and
//                     its key's join is refused `retired`
//   departure_remove  a node not down is refused `up` without force; the root's node `root`; a removed
//                     node is no member
//   xapiand_cluster_test_shard_map [case [part]]

#include "bounds.h"
#include "cluster/groups.h"
#include "cluster/replica_calls.h"
#include "cluster/shard_map.h"
#include "cluster/tombstone.h"
#include "index_pattern.h"
#include "nested_patterns.h"
#include "rpc_pair.h"
#include "test_harness.h"

#include <algorithm>   // for std::sort
#include <atomic>      // for std::atomic
#include <cstring>     // for std::strcmp
#include <filesystem>  // for std::filesystem
#include <fstream>     // for std::ofstream
#include <functional>  // for std::function
#include <future>      // for std::promise
#include <mutex>       // for std::mutex
#include <set>         // for std::set
#include <thread>      // for std::thread
#include <unistd.h>    // for getpid

#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <asio/post.hpp>

#include "task_asio.hh"  // for task::asio_scheduler

namespace {

namespace membership = cluster::membership;
namespace sp = strata::placement;
using cluster::GroupInstall;
using cluster::NodeId;

kronuz::consensus::Identity cluster_id() {
	kronuz::consensus::Identity id{};
	id.fill('M');
	return id;
}

// The root's records on node 1, their home loop on a thread of its own.
struct Root {
	std::filesystem::path dir = std::filesystem::current_path() / ("test_shard_map." + std::to_string(::getpid()));
	asio::io_context io;
	task::asio_scheduler scheduler{io.get_executor()};
	std::optional<asio::executor_work_guard<asio::io_context::executor_type>> work;
	std::thread thread;
	std::unique_ptr<cluster::Groups> groups;
	std::unique_ptr<membership::RootRecords> records;

	Root() {
		std::filesystem::remove_all(dir);
		open();
	}
	~Root() {
		close();
		std::filesystem::remove_all(dir);
	}
	// The home loop runs before the group opens and after it closes; the group runs on the host's loop.
	void open() {
		make();
		records->open(true);
		records->start();
	}
	// The records constructed, their group not yet opened: open(true) and start() are the caller's.
	void make() {
		io.restart();
		work.emplace(io.get_executor());
		thread = std::thread([this] { io.run(); });
		groups = std::make_unique<cluster::Groups>(dir / "journal");
		records = std::make_unique<membership::RootRecords>(*groups, dir / "root", 1, cluster_id(), io.get_executor(), io.get_executor());
	}
	void close() {
		if (!records)
			return;
		records->close();
		records.reset();
		groups.reset();
		work.reset();
		io.stop();
		thread.join();
	}

	// Runs `start(done)` on the home loop and waits for `done`'s value.
	template <class T, class F> T call(F start) {
		std::promise<T> p;
		auto f = p.get_future();
		asio::post(io, [&] { start([&p](T v) { p.set_value(std::move(v)); }); });
		return f.get();
	}
	template <class T> T await(task::task<T> work) {
		std::promise<T> p;
		auto f = p.get_future();
		task::spawn(task::scheduler_ref::of(scheduler), std::move(work), [&p](std::exception_ptr e, std::optional<T> v) {
			e ? p.set_exception(e) : p.set_value(std::move(*v));
		});
		return f.get();
	}

	bool add(NodeId n) {
		membership::Root::Record r{"node" + std::to_string(n), "127.0.0.1:" + std::to_string(8880 + n), "127.0.0.1:" + std::to_string(9880 + n), {}};
		r.pin.fill(static_cast<unsigned char>(n));
		return call<std::optional<std::uint64_t>>([&](auto done) { records->record(n, r, done); }).has_value();
	}
	std::optional<sp::namespace_record> create(const std::string& path, std::size_t shards, std::uint32_t rf) {
		return call<membership::CreateAnswer>([&](auto done) { records->create_index(path, shards, rf, done); }).record;
	}
	std::optional<sp::namespace_record> at(const std::string& path) {
		return call<membership::RootRead>([&](auto done) { records->index_at(path, cluster::unrequested.deadline(), done); }).record;
	}
	std::vector<std::string> paths(const std::string& prefix) {
		return call<std::optional<std::vector<std::string>>>([&](auto done) { records->paths(prefix, 0, cluster::unrequested.deadline(), done); }).value();
	}
	bool set_leaving(NodeId n) {
		return call<bool>([&](auto done) { records->set_leaving(n, done); });
	}
	using Departure = membership::RootRecords::Departure;
	Departure leave(NodeId n, std::set<NodeId> down = {}) {
		return call<Departure>([&](auto done) { records->leave(n, down, done); });
	}
	Departure retire(NodeId n) {
		return call<Departure>([&](auto done) { records->retire(n, done); });
	}
	Departure remove(NodeId n, bool up, bool force) {
		return call<Departure>([&](auto done) { records->remove(n, up, force, done); });
	}
	// The copy's answers once it reads `ok` (it refreshes every 250 ms), or the last one after 5 s.
	template <class T, class Read, class Ok> T settled(Read read, Ok ok) {
		T v{};
		for (int i = 0; i != 100; ++i) {
			v = call<T>([&](auto done) { done(read()); });
			if (ok(v))
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		return v;
	}
	Departure departure(NodeId n, Departure::State want) {
		return settled<Departure>([&] { return records->departure(n); }, [want](const Departure& d) { return d.state == want; });
	}
	std::set<NodeId> members(std::size_t want) {
		return settled<std::set<NodeId>>([&] {
			std::set<NodeId> out;
			for (const auto& m : records->members())
				out.insert(m.node);
			return out;
		}, [want](const std::set<NodeId>& m) { return m.size() == want; });
	}
};

std::set<NodeId> nodes_of(const sp::shard& s) {
	std::set<NodeId> out;
	for (const auto& m : s.members)
		out.insert(m.node);
	return out;
}

std::size_t count(const sp::shard& s, sp::role r) {
	return static_cast<std::size_t>(std::count_if(s.members.begin(), s.members.end(), [&](const sp::member& m) { return m.role == r; }));
}

void place_records() {
	Root root;
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(root.add(n));
	// rf 3 on three nodes: every shard on all three, as voters, each node the preferred leader of one.
	const auto a = root.create("a", 3, 3);
	CHECK(a.has_value());
	if (!a)
		return;
	CHECK_EQ(a->rf, 3u);
	CHECK_EQ(a->shards.size(), 3u);
	std::set<NodeId> leaders;
	std::set<std::uint64_t> groups;
	for (const auto& s : a->shards) {
		CHECK(nodes_of(s) == (std::set<NodeId>{1, 2, 3}));
		CHECK_EQ(count(s, sp::role::voter), 3u);
		leaders.insert(s.members.front().node);
		groups.insert(s.group);
		CHECK(s.group != 0);
	}
	CHECK(leaders == (std::set<NodeId>{1, 2, 3}));
	CHECK_EQ(groups.size(), 3u);
	const auto replicas = cluster::replicas_of(*a);
	CHECK_EQ(replicas.size(), 3u);
	for (std::size_t i = 0; i != replicas.size(); ++i) {
		CHECK_EQ(replicas[i].group, a->shards[i].group);
		CHECK_EQ(replicas[i].replicas.size(), 3u);
		CHECK_EQ(replicas[i].replicas.front(), a->shards[i].members.front().node);
	}

	// rf 2 on three nodes: two data voters and a witness; search reads the two data members.
	const auto b = root.create("b", 1, 2);
	CHECK(b.has_value());
	if (b) {
		const auto& s = b->shards.at(0);
		CHECK_EQ(s.members.size(), 3u);
		CHECK_EQ(count(s, sp::role::voter), 2u);
		CHECK_EQ(count(s, sp::role::witness), 1u);
		CHECK(s.members.front().role == sp::role::voter);
		const auto r = cluster::replicas_of(*b).at(0);
		CHECK_EQ(r.replicas.size(), 2u);
		for (const auto& m : s.members)
			CHECK_EQ(std::count(r.replicas.begin(), r.replicas.end(), m.node), m.role == sp::role::witness ? 0 : 1);
	}

	// rf 5 on three nodes runs short: three voters, the rf kept for when nodes join.
	const auto c = root.create("c", 1, 5);
	CHECK(c.has_value());
	if (c) {
		CHECK_EQ(c->rf, 5u);
		CHECK(nodes_of(c->shards.at(0)) == (std::set<NodeId>{1, 2, 3}));
		CHECK_EQ(count(c->shards.at(0), sp::role::voter), 3u);
	}

	// A second create of a path answers the record it has, whatever it asks.
	const auto again = root.create("a", 1, 1);
	CHECK(again.has_value() && *again == *a);
	CHECK(root.at("a") == a);
	CHECK(!root.at("missing").has_value());
	CHECK(!root.create("/bad", 1, 1).has_value());

	// The map over the records: what search reads, liveness from `up`.
	cluster::ShardMap map(root.records.get(), 1, [](NodeId n) { return n != 2; }, root.io.get_executor());
	CHECK(root.await(map.shards("a", cluster::rpc::Clock::now() + std::chrono::seconds(6))) == (cluster::IndexShards{cluster::IndexShards::Outcome::present, replicas}));
	CHECK(root.await(map.shards("missing", cluster::rpc::Clock::now() + std::chrono::seconds(6))) == cluster::IndexShards{cluster::IndexShards::Outcome::absent});
	const auto order = cluster::replica_order(map, replicas.at(1));
	CHECK_EQ(order.size(), 3u);
	CHECK_EQ(order.front(), 1u);  // this node first, node 2 (down) last
	CHECK_EQ(order.back(), 2u);
	std::printf("place: a %zu shards on {1,2,3}; b voters 2, witness 1; c short at 3 of rf 5\n", a->shards.size());
}

void founds_end_at_the_deadline();

// Each in a root of its own.
void test_place() {
	place_records();
	founds_end_at_the_deadline();
}

void test_join() {
	Root root;
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(root.add(n));
	const auto a = root.create("a", 3, 1);
	CHECK(a.has_value());
	// Nodes 1 to 3 hold one group each; node 4 joins with none and takes the next one.
	CHECK(root.add(4));
	const auto d = root.create("d", 1, 1);
	CHECK(d.has_value());
	if (d)
		CHECK(nodes_of(d->shards.at(0)) == (std::set<NodeId>{4}));
	// rf 3 with four nodes: three distinct data voters, never more.
	const auto e = root.create("e", 2, 3);
	CHECK(e.has_value());
	if (e)
		for (const auto& s : e->shards) {
			CHECK_EQ(nodes_of(s).size(), 3u);
			CHECK_EQ(count(s, sp::role::voter), 3u);
		}
	std::printf("join: d on node %llu\n", d ? static_cast<unsigned long long>(d->shards.at(0).members.at(0).node) : 0ull);
}

void test_leave() {
	Root root;
	for (NodeId n = 1; n <= 4; ++n)
		CHECK(root.add(n));
	const auto d = root.create("d", 4, 1);  // one shard on each node
	CHECK(d.has_value());
	CHECK(root.set_leaving(4));
	const auto e = root.create("e", 6, 1);
	CHECK(e.has_value());
	if (e)
		for (const auto& s : e->shards)
			CHECK(!nodes_of(s).contains(4));
	const auto f = root.create("f", 2, 3);
	CHECK(f.has_value());
	if (f)
		for (const auto& s : f->shards)
			CHECK(nodes_of(s) == (std::set<NodeId>{1, 2, 3}));
	// The leaving node's shard stays recorded until repair moves it.
	CHECK(root.at("d") == d);
	std::printf("leave: e and f placed off node 4\n");
}

void test_restart() {
	Root root;
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(root.add(n));
	const std::vector<std::string> paths = {"twitter", "twitter/user", "twitter-a", "other/deep/x"};
	std::vector<std::optional<sp::namespace_record>> before;
	for (std::size_t i = 0; i != paths.size(); ++i)
		before.push_back(root.create(paths[i], 1 + i, 1 + static_cast<std::uint32_t>(i % 3)));
	const auto all = root.paths("");
	CHECK(all == (std::vector<std::string>{"other/deep/x", "twitter", "twitter-a", "twitter/user"}));
	CHECK(root.paths("twitter") == (std::vector<std::string>{"twitter", "twitter-a", "twitter/user"}));
	CHECK(root.paths("twitter/") == (std::vector<std::string>{"twitter/user"}));
	CHECK(root.paths("other/") == (std::vector<std::string>{"other/deep/x"}));
	CHECK(root.paths("nothing").empty());

	root.close();
	root.open();
	for (std::size_t i = 0; i != paths.size(); ++i) {
		CHECK(before[i].has_value());
		CHECK(root.at(paths[i]) == before[i]);
	}
	CHECK(root.paths("") == all);
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	CHECK(root.await(map.paths("twitter", 0, cluster::unrequested)) == (std::vector<std::string>{"twitter", "twitter-a", "twitter/user"}));
	CHECK(root.await(map.shards("twitter/user", cluster::rpc::Clock::now() + std::chrono::seconds(6))).shards == cluster::replicas_of(*before[1]));
	// A create after the restart takes the next group id: none is handed out twice.
	const auto next = root.create("later", 1, 1);
	CHECK(next.has_value());
	std::set<std::uint64_t> groups;
	for (const auto& r : before)
		for (const auto& s : r->shards)
			groups.insert(s.group);
	if (next)
		CHECK(!groups.contains(next->shards.at(0).group));
	std::printf("restart: %zu indexes read back equal\n", paths.size());
}

// A delete's two root writes at `path` through `map`: the tombstone naming node 1, then its last ack's empty
// tombstone, the record's erase at the stamp it read. True once no record is there.
bool erase(Root& root, const cluster::ShardMap& map, const std::string& path) {
	using Applied = membership::AttributesAnswer::Outcome;
	const auto deadline = [] { return cluster::rpc::Clock::now() + std::chrono::seconds(6); };
	const auto read = root.await(map.stamped(path, deadline()));
	if (read.outcome != membership::RootRead::Outcome::present) {
		return read.outcome == membership::RootRead::Outcome::absent;
	}
	const auto marked = root.await(map.replace_attributes(path, read.stamp(), cluster::tombstone({1}), deadline()));
	if (marked.outcome != Applied::applied || !marked.current.record) {
		return false;
	}
	return root.await(map.replace_attributes(path, marked.current.stamp(), cluster::tombstone({}), deadline())).outcome == Applied::applied &&
		root.await(map.read(path, cluster::unrequested)).outcome == membership::RootRead::Outcome::absent;
}

// The record read at the root leader (shard-group-host R1): present or absent at a root index that
// moves with each commit; a path no record can have, and a node that holds no root and knows no
// leader, read unknown, never absent.
void test_read() {
	using Outcome = membership::RootRead::Outcome;
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	const auto missing = root.await(map.read("a", cluster::unrequested));
	CHECK(missing.outcome == Outcome::absent && missing.index > 0 && !missing.record);
	const auto created = root.create("a", 1, 1);
	REQUIRE(created);
	const auto a = root.await(map.read("a", cluster::unrequested));
	CHECK(a.outcome == Outcome::present && a.record == created);
	CHECK_GT(a.index, missing.index);
	CHECK(erase(root, map, "a"));
	const auto gone = root.await(map.read("a", cluster::unrequested));
	CHECK(gone.outcome == Outcome::absent && !gone.record);
	CHECK_GT(gone.index, a.index);
	CHECK(root.await(map.read("a/", cluster::unrequested)).outcome == Outcome::unknown);
	cluster::ShardMap away(nullptr, 2, {}, root.io.get_executor());
	CHECK(root.await(away.read("a", cluster::unrequested)).outcome == Outcome::unknown);
	CHECK_FALSE(root.await(away.record("a", cluster::unrequested)).has_value());
	// N16: the shards a search and a resolve read tell no answer from no record.
	CHECK(root.await(away.shards("a", cluster::rpc::Clock::now() + std::chrono::seconds(6))).outcome == cluster::IndexShards::Outcome::unknown);
	CHECK(root.await(map.shards("a", cluster::rpc::Clock::now() + std::chrono::seconds(6))).outcome == cluster::IndexShards::Outcome::absent);
}

// A lookup in flight at an open node's quiesce, here in a backoff, answers unknown at the quiesce, not at its own
// bound, and one begun after answers unknown at once: the stop's drain waits on neither (docs/mechanisms/stop.md).
void test_quiesce() {
	using Outcome = membership::RootRead::Outcome;
	Root root;
	// No root here and no leader known: every lookup is asked again to its bound. The client is never called (asks
	// go only to a known leader); a non-null one marks a node that has a transport.
	cluster::ShardMap::Remote remote{reinterpret_cast<cluster::rpc::Client*>(&root), [] { return NodeId(0); }};
	cluster::ShardMap away(nullptr, 2, {}, root.io.get_executor(), remote);
	std::promise<membership::RootRead> p;
	auto answered = p.get_future();
	task::spawn(task::scheduler_ref::of(root.scheduler), away.read("a", cluster::unrequested), [&p](std::exception_ptr e, std::optional<membership::RootRead> v) {
		e ? p.set_exception(e) : p.set_value(std::move(*v));
	});
	CHECK(answered.wait_for(std::chrono::milliseconds(1500)) == std::future_status::timeout);   // still asking again
	const auto quiesced = std::chrono::steady_clock::now();
	asio::post(root.io, [&away] { away.quiesce(); });
	REQUIRE(answered.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
	const auto took = std::chrono::steady_clock::now() - quiesced;
	CHECK(answered.get().outcome == Outcome::unknown);
	CHECK(took < std::chrono::milliseconds(500));   // at the quiesce, not after its backoff (up to 1 s) or its 30 s bound
	const auto began = std::chrono::steady_clock::now();
	CHECK(root.await(away.read("a", cluster::unrequested)).outcome == Outcome::unknown);
	CHECK_FALSE(root.await(away.tombstones(2, cluster::unrequested)).has_value());
	CHECK(std::chrono::steady_clock::now() - began < std::chrono::milliseconds(500));
}

// At the root leader a lookup waits on its own root's op, whose answer the root's close drops: the quiesce, which
// comes before that close, answers it unknown. The root's group loop is held, so the read is in flight there.
void test_quiesce_leading() {
	using Outcome = membership::RootRead::Outcome;
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	CHECK(root.await(map.read("a", cluster::unrequested)).outcome == Outcome::absent);   // it leads: answered locally
	std::promise<void> release;
	auto held = release.get_future().share();
	std::promise<void> holding;
	asio::post(root.groups->io(0), [held, &holding] {
		holding.set_value();
		held.wait();
	});
	holding.get_future().wait();
	std::promise<membership::RootRead> p;
	auto answered = p.get_future();
	task::spawn(task::scheduler_ref::of(root.scheduler), map.read("a", cluster::unrequested), [&p](std::exception_ptr e, std::optional<membership::RootRead> v) {
		e ? p.set_exception(e) : p.set_value(std::move(*v));
	});
	CHECK(answered.wait_for(std::chrono::milliseconds(300)) == std::future_status::timeout);   // its root's op waits
	const auto quiesced = std::chrono::steady_clock::now();
	asio::post(root.io, [&map] { map.quiesce(); });
	const bool ready = answered.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
	release.set_value();
	REQUIRE(ready);
	CHECK(answered.get().outcome == Outcome::unknown);
	CHECK(std::chrono::steady_clock::now() - quiesced < std::chrono::milliseconds(500));
	CHECK(root.await(map.read("a", cluster::unrequested)).outcome == Outcome::unknown);   // begun after: at once
}

// Holds `io`'s loop until the returned promise is set.
std::promise<void> hold_loop(asio::io_context& io) {
	std::promise<void> release;
	auto holding = std::make_shared<std::promise<void>>();
	auto entered = holding->get_future();
	asio::post(io, [held = release.get_future().share(), holding] {
		holding->set_value();
		held.wait();
	});
	entered.wait();
	return release;
}

// Runs what `io` holds queued, then what that queued, then returns.
void drain_loop(asio::io_context& io) {
	for (int round = 0; round != 3; ++round) {
		std::promise<void> p;
		asio::post(io, [&p] { p.set_value(); });
		p.get_future().wait();
	}
}

// The part of `destroyed` the command line names, or null for all.
const char* destroyed_part = nullptr;

// Whether `destroyed` runs its part `name`, printing `what` when it does.
bool part(const char* name, const char* what) {
	if (destroyed_part && std::strcmp(destroyed_part, name) != 0)
		return false;
	std::printf("  %s\n", what);
	return true;
}

// This node's replicas, each found held until the test answers it, from the test's thread.
struct HeldFounds final : cluster::ReplicaCalls {
	std::mutex mutex;
	std::vector<Done> founds;
	void found(cluster::rpc::FoundRequest, const cluster::WaitBound&, Done done) override {
		std::lock_guard hold(mutex);
		founds.push_back(std::move(done));
	}
	void join(cluster::rpc::ReplicaJoinRequest, Done done) override { done({std::nullopt, cluster::rpc::Status::unavailable}); }
	void leave(cluster::rpc::LeaveRequest, Done done) override { done({std::nullopt, cluster::rpc::Status::unavailable}); }
	std::vector<Done> take() {
		std::lock_guard hold(mutex);
		return std::exchange(founds, {});
	}
	std::size_t held() {
		std::lock_guard hold(mutex);
		return founds.size();
	}
};

// A cluster of one founds its shards here one after another, and past the create's deadline it founds no more (S10):
// the placement answers once the found it waits on does, holding nothing for the shards after it.
void founds_end_at_the_deadline() {
	using namespace std::chrono_literals;
	Root root;
	CHECK(root.add(1));
	HeldFounds local;
	std::atomic<int> placed{0};
	std::atomic<bool> unfounded{false};
	auto map = std::make_unique<cluster::ShardMap>(root.records.get(), 1, nullptr, root.io.get_executor());
	const auto deadline = std::chrono::steady_clock::now() + 1s;
	map->place("many", 4, 1, 1, &local, cluster::testing::Bounds::until(deadline), [&](cluster::Placement p) {
		unfounded = p.outcome == cluster::Placement::Outcome::unfounded;
		++placed;
	});
	REQUIRE(until([&local] { return local.held() == 1; }, 5s));   // the first shard's found, held
	std::this_thread::sleep_until(deadline + 100ms);
	for (auto& done : local.take())
		done(cluster::rpc::ReplicaAnswer::Outcome::ok);
	CHECK(until([&placed] { return placed == 1; }, 2s));
	CHECK_EQ(local.held(), std::size_t{0});   // no second found started past the deadline
	CHECK(unfounded);
	for (auto& done : local.take())
		done({std::nullopt, cluster::rpc::Status::unavailable});
	drain_loop(root.io);
}

// A map destroyed off its home loop while its handlers are pending, here after a quiesce answered their callers:
// each one that runs after finds it gone and names nothing of it (docs/mechanisms/stop.md, "The shard map's life").
// One part per pending handler: a backoff's timer, its own root's op, a found's retry, a found's answer, a place's
// post, a lookup's post, an ask's reply, a served call's post and a served call's root op.
void test_destroyed() {
	using Outcome = membership::RootRead::Outcome;
	Root root;
	CHECK(root.add(1));
	const auto read_in_flight = [&root](cluster::ShardMap& map) {
		auto p = std::make_shared<std::promise<membership::RootRead>>();
		auto answered = p->get_future();
		task::spawn(task::scheduler_ref::of(root.scheduler), map.read("a", cluster::unrequested), [p](std::exception_ptr e, std::optional<membership::RootRead> v) {
			e ? p->set_exception(e) : p->set_value(std::move(*v));
		});
		return answered;
	};
	const auto quiesced = [&root](cluster::ShardMap& map, std::future<membership::RootRead>& answered) {
		asio::post(root.io, [&map] { map.quiesce(); });
		REQUIRE(answered.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
		CHECK(answered.get().outcome == Outcome::unknown);
	};
	if (part("timer", "a backoff's timer")) {
		cluster::ShardMap::Remote remote{reinterpret_cast<cluster::rpc::Client*>(&root), [] { return NodeId(0); }};
		auto away = std::make_unique<cluster::ShardMap>(nullptr, 2, nullptr, root.io.get_executor(), remote);
		auto answered = read_in_flight(*away);
		CHECK(answered.wait_for(std::chrono::milliseconds(1500)) == std::future_status::timeout);   // in a backoff
		quiesced(*away, answered);
		away.reset();   // its timer still armed, up to 1 s
		std::this_thread::sleep_for(std::chrono::milliseconds(1100));
		drain_loop(root.io);
	}
	if (part("root_op", "its own root's op")) {
		auto map = std::make_unique<cluster::ShardMap>(root.records.get(), 1, nullptr, root.io.get_executor());
		CHECK(root.await(map->read("a", cluster::unrequested)).outcome == Outcome::absent);   // it leads
		auto release = hold_loop(root.groups->io(0));
		auto answered = read_in_flight(*map);
		CHECK(answered.wait_for(std::chrono::milliseconds(300)) == std::future_status::timeout);   // its root's op waits
		quiesced(*map, answered);
		map.reset();
		release.set_value();   // the op answers now
		drain_loop(root.groups->io(0));
		drain_loop(root.io);
	}
	if (part("found", "a found's retry")) {
		// No local replica calls: this node's own found fails and is called again after a backoff, to the bound.
		std::atomic<int> placed{0};
		auto map = std::make_unique<cluster::ShardMap>(root.records.get(), 1, nullptr, root.io.get_executor());
		map->place("f", 1, 1, 1, nullptr, cluster::unrequested, [&placed](cluster::Placement) { ++placed; });
		std::this_thread::sleep_for(std::chrono::milliseconds(400));
		const auto founds = root.call<std::uint64_t>([&map](auto done) { done(map->founds()); });
		CHECK_GT(founds, std::uint64_t(1));   // retried
		map.reset();   // a retry's timer armed
		std::this_thread::sleep_for(std::chrono::milliseconds(1100));
		drain_loop(root.io);
		CHECK(placed == 0);
	}
	if (part("found_answer", "a found's answer")) {
		// This node's found waits at its replicas past the map's end, then fails there: its answer starts off the home
		// loop and hops home.
		HeldFounds local;
		std::atomic<int> placed{0};
		auto map = std::make_unique<cluster::ShardMap>(root.records.get(), 1, nullptr, root.io.get_executor());
		map->place("k", 1, 1, 1, &local, cluster::unrequested, [&placed](cluster::Placement) { ++placed; });
		REQUIRE(until([&local] { return local.held() == 1; }, 5s));
		map.reset();
		for (auto& done : local.take())
			done({std::nullopt, cluster::rpc::Status::unavailable});
		drain_loop(root.io);
		CHECK(placed == 0);
	}
	if (part("place", "a place's post")) {
		std::atomic<int> placed{0};
		auto map = std::make_unique<cluster::ShardMap>(root.records.get(), 1, nullptr, root.io.get_executor());
		auto release = hold_loop(root.io);
		map->place("g", 1, 1, 1, nullptr, cluster::unrequested, [&placed](cluster::Placement) { ++placed; });
		map.reset();
		release.set_value();
		drain_loop(root.io);
		CHECK(placed == 0);
	}
	if (part("lookup", "a lookup's post")) {
		// The place's post runs first and posts its record lookup behind the second hold, which the map's end passes.
		std::atomic<int> placed{0};
		auto map = std::make_unique<cluster::ShardMap>(nullptr, 2, nullptr, root.io.get_executor());
		auto first = hold_loop(root.io);
		map->place("h", 1, 1, 1, nullptr, cluster::unrequested, [&placed](cluster::Placement) { ++placed; });
		auto second = std::make_shared<std::promise<void>>();
		auto entered = std::make_shared<std::promise<void>>();
		asio::post(root.io, [held = second->get_future().share(), entered] {
			entered->set_value();
			held.wait();
		});
		first.set_value();
		entered->get_future().wait();   // the place ran: its lookup's post is queued behind this
		map.reset();
		second->set_value();
		drain_loop(root.io);
		CHECK(placed == 0);
	}
	const auto placement = [] {
		cluster::rpc::PlacementRequest request;
		request.path = "a";
		return request.encode();
	};
	// The call ends at its deadline: the map that served it is gone and answers nothing.
	const auto unanswered = [](const std::shared_ptr<::Outcome>& o) {
		REQUIRE(o->wait(5s));
		CHECK(o->failure && o->failure->fault == cluster::rpc::Fault::timed_out);
	};
	if (part("ask", "an ask's reply")) {
		// Node 2 holds the map's ask of the root leader until the map is gone, then refuses it: the reply starts on the
		// client's loop and hops home.
		Pair pair;
		std::mutex mutex;
		std::shared_ptr<cluster::rpc::ServerCall> asked;
		pair.service->serve(cluster::rpc::Method::placement, [&](std::shared_ptr<cluster::rpc::ServerCall> call) {
			std::lock_guard hold(mutex);
			asked = std::move(call);
		});
		pair.start();
		cluster::ShardMap::Remote remote{pair.client.get(), [] { return NodeId(2); }};
		auto away = std::make_unique<cluster::ShardMap>(nullptr, 1, nullptr, root.io.get_executor(), remote);
		auto answered = read_in_flight(*away);
		REQUIRE(until([&] {
			std::lock_guard hold(mutex);
			return asked != nullptr;
		}, 5s));
		quiesced(*away, answered);
		away.reset();   // its ask unanswered
		std::shared_ptr<cluster::rpc::ServerCall> call;
		{
			std::lock_guard hold(mutex);
			call = std::move(asked);
		}
		call->post([call] { call->fail(cluster::rpc::Status::not_leader); });
		call.reset();
		std::this_thread::sleep_for(500ms);   // the reply crosses loopback and hops home
		drain_loop(root.io);
	}
	if (part("served", "a served call's post")) {
		// The map serves the placement method at node 2, leading no root: a call is refused while it lives; one that
		// arrives while its home loop is held posts behind the hold, past the map's end.
		Pair pair;
		auto map = std::make_unique<cluster::ShardMap>(nullptr, 2, nullptr, root.io.get_executor());
		map->serve(*pair.service);
		pair.start();
		auto live = pair.unary(cluster::rpc::Method::placement, placement());
		REQUIRE(live->wait());
		CHECK(live->failure && live->failure->status == cluster::rpc::Status::not_leader);
		auto release = hold_loop(root.io);
		auto o = pair.unary(cluster::rpc::Method::placement, placement(), {}, 1s);
		std::this_thread::sleep_for(300ms);   // the call is in: its post waits behind the hold
		map.reset();
		release.set_value();
		drain_loop(root.io);
		unanswered(o);
	}
	if (part("served_op", "a served call's root op")) {
		// The map leads at node 1 and serves at node 2's transport: a call is answered while it lives; one whose root
		// op is held on the root's group loop is answered there past the map's end.
		Pair pair;
		auto map = std::make_unique<cluster::ShardMap>(root.records.get(), 1, nullptr, root.io.get_executor());
		map->serve(*pair.service);
		pair.start();
		CHECK(root.await(map->read("a", cluster::unrequested)).outcome == Outcome::absent);   // it leads
		auto live = pair.unary(cluster::rpc::Method::placement, placement());
		REQUIRE(live->wait());
		CHECK(!live->failure);
		auto release = hold_loop(root.groups->io(0));
		auto o = pair.unary(cluster::rpc::Method::placement, placement(), {}, 1s);
		std::this_thread::sleep_for(300ms);   // served: its root op waits behind the hold
		map.reset();
		release.set_value();
		drain_loop(root.groups->io(0));
		drain_loop(root.io);
		unanswered(o);
	}
}

// R-P2b's schema record: an index's attributes are replaced only at the stamp the caller read (version and first
// shard's group). A stale version is refused naming the current record; a delete and re-create restarts the version,
// and the old stamp is refused by its group even where the version matches.
void test_attributes() {
	using Outcome = membership::AttributesAnswer::Outcome;
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("s", 2, 1));
	const auto first = root.await(map.stamped("s", cluster::rpc::Clock::now() + std::chrono::seconds(6)));
	REQUIRE(first.outcome == membership::RootRead::Outcome::present);
	CHECK_GT(first.version, 0u);
	CHECK(first.record->attributes.empty());
	const auto applied = root.await(map.replace_attributes("s", first.stamp(), "A", cluster::rpc::Clock::now() + std::chrono::seconds(6)));
	CHECK(applied.outcome == Outcome::applied);
	REQUIRE(applied.current.record);
	CHECK_EQ(applied.current.record->attributes, std::string("A"));
	CHECK_GT(applied.current.version, first.version);
	CHECK(applied.current.record->shards == first.record->shards);  // only the attributes change
	const auto stale = root.await(map.replace_attributes("s", first.stamp(), "B", cluster::rpc::Clock::now() + std::chrono::seconds(6)));
	CHECK(stale.outcome == Outcome::conflict);
	REQUIRE(stale.current.record);
	CHECK_EQ(stale.current.record->attributes, std::string("A"));
	CHECK_EQ(stale.current.version, applied.current.version);
	const auto now = root.await(map.stamped("s", cluster::rpc::Clock::now() + std::chrono::seconds(6)));
	REQUIRE(now.outcome == membership::RootRead::Outcome::present);
	CHECK_EQ(now.version, applied.current.version);
	CHECK_EQ(now.record->attributes, std::string("A"));

	// Another incarnation: dropped and created again, with no attributes and another group.
	CHECK(erase(root, map, "s"));
	REQUIRE(root.create("s", 2, 1));
	const auto again = root.await(map.stamped("s", cluster::rpc::Clock::now() + std::chrono::seconds(6)));
	REQUIRE(again.outcome == membership::RootRead::Outcome::present);
	CHECK(again.record->attributes.empty());
	CHECK_NE(again.stamp().group, first.stamp().group);
	const auto old = root.await(map.replace_attributes("s", sp::namespace_stamp{first.stamp().group, again.version}, "C", cluster::rpc::Clock::now() + std::chrono::seconds(6)));
	CHECK(old.outcome == Outcome::conflict);
	REQUIRE(old.current.record);
	CHECK(old.current.record->attributes.empty());
	CHECK(root.await(map.replace_attributes("s", again.stamp(), "C", cluster::rpc::Clock::now() + std::chrono::seconds(6))).outcome == Outcome::applied);
	CHECK(root.await(map.replace_attributes("missing", again.stamp(), "C", cluster::rpc::Clock::now() + std::chrono::seconds(6))).outcome == Outcome::conflict);
	CHECK(root.await(map.stamped("missing", cluster::rpc::Clock::now() + std::chrono::seconds(6))).outcome == membership::RootRead::Outcome::absent);   // absent, not unknown
	std::printf("attributes: replaced at the read stamp only, by version and incarnation\n");
}

// A2's proposal boundary (docs/mechanisms/shard-groups.md): a root write is asked again only when strata's writer
// placed nothing and nothing replied; once placed, an answer that did not apply accepted is unknown, never unplaced,
// so no second ask can apply it twice.
void test_placed_boundary() {
	using membership::Placed;
	CHECK(membership::placed(0, false, false) == Placed::unplaced);  // deposed or not ready before its propose
	CHECK(membership::placed(1, false, false) == Placed::unknown);   // placed, then deposed at its resubmit
	CHECK(membership::placed(3, false, false) == Placed::unknown);
	CHECK(membership::placed(1, true, false) == Placed::unknown);    // replied, not applied accepted
	CHECK(membership::placed(3, true, false) == Placed::unknown);    // the placements' bound spent
	CHECK(membership::placed(1, true, true) == Placed::applied);
	CHECK(membership::placed(2, true, true) == Placed::applied);
	std::printf("placed_boundary: unplaced only with no placement and no reply\n");
}

// Path invalidation's ring (docs/design/shard-group-host/schema-record.md): at a real root, the paths its commands
// wrote since an epoch, none for a command that writes no namespace; then the ring's own bounds, fed entries by hand:
// the floor (none applied, the first applied, a gap past an installed checkpoint, CHANGES overflow) and PATHS.
void test_changes() {
	using Whole = cluster::rpc::RootChange::Whole;
	using cluster::rpc::RootChange;
	Root root;
	CHECK(root.add(1));
	const auto changes = [&](std::uint64_t known, std::uint64_t at) {
		return root.call<RootChange>([&](auto done) { done(root.records->changes(known, at)); });
	};
	// The epochs as the leader reads them (it refreshes every 250 ms): before the creates, then once y's applied.
	const auto eb = root.settled<std::uint64_t>([&] { return root.records->epoch(); }, [&](std::uint64_t e) { return e != 0 && changes(e, e).whole == Whole::no; });
	REQUIRE(root.create("x", 1, 1));
	REQUIRE(root.create("y", 1, 1));
	const auto has = [](const RootChange& c, const std::string& path) {
		return std::find(c.paths.begin(), c.paths.end(), path) != c.paths.end();
	};
	const auto e0 = root.settled<std::uint64_t>([&] { return root.records->epoch(); }, [&](std::uint64_t e) { return has(changes(eb, e), "y"); });
	CHECK(changes(eb, e0) == (RootChange{Whole::no, {"x", "y"}}));
	REQUIRE(root.create("twitter/user", 1, 1));
	CHECK(root.add(2));  // a node record: no namespace path among the changes
	const auto e1 = root.settled<std::uint64_t>([&] { return root.records->epoch(); }, [&](std::uint64_t e) { return e > e0 + 1; });
	CHECK_GT(e1, e0 + 1);
	CHECK(changes(e0, e1) == (RootChange{Whole::no, {"twitter/user"}}));
	CHECK(changes(e1, e1) == (RootChange{Whole::no, {}}));

	membership::RootChanges ring;
	const auto erase = [](std::vector<std::string> paths) {
		sp::command c;
		for (auto& p : paths)
			c.writes.push_back(sp::write{sp::write::erase, sp::namespace_key(p), std::nullopt, {}});
		return sp::encode(c);
	};
	CHECK(ring.since(0, 10).whole == Whole::floor);  // none applied here yet
	ring.applied(5, true, erase({"a"}));
	CHECK(ring.since(3, 5).whole == Whole::floor);
	CHECK(ring.since(4, 5) == (RootChange{Whole::no, {"a"}}));
	ring.applied(6, false, {});
	ring.applied(7, true, erase({"b", "a/c"}));
	ring.applied(8, true, erase({"a"}));
	CHECK(ring.since(4, 8) == (RootChange{Whole::no, {"a", "b", "a/c"}}));  // each path once
	CHECK(ring.since(6, 7) == (RootChange{Whole::no, {"b", "a/c"}}));       // up to the epoch asked
	ring.applied(20, true, erase({"d"}));  // a gap: an installed checkpoint, the ring starts over
	CHECK(ring.since(8, 20).whole == Whole::floor);
	CHECK(ring.since(19, 20) == (RootChange{Whole::no, {"d"}}));

	// PATHS distinct paths answer them; one more is a whole drop.
	std::uint64_t at = 20;
	for (std::size_t i = 1; i != membership::RootChanges::PATHS; ++i)
		ring.applied(++at, true, erase({"p" + std::to_string(i)}));
	CHECK_EQ(ring.since(19, at).paths.size(), membership::RootChanges::PATHS);
	ring.applied(++at, true, erase({"q"}));
	CHECK(ring.since(19, at).whole == Whole::paths);
	CHECK(ring.since(20, at).whole == Whole::no);

	// Past CHANGES entries the oldest go and the floor follows them.
	for (std::size_t i = 0; i != membership::RootChanges::CHANGES; ++i)
		ring.applied(++at, true, erase({"r"}));
	CHECK(ring.since(at - membership::RootChanges::CHANGES - 1, at).whole == Whole::floor);
	CHECK(ring.since(at - membership::RootChanges::CHANGES, at) == (RootChange{Whole::no, {"r"}}));
	std::printf("changes: the paths since an epoch, the floor and PATHS\n");
}

void test_drop() {
	Root root;
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(root.add(n));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	CHECK(map.record_index("twitter", cluster::unrequested));
	CHECK(map.record_index("twitter/user", cluster::unrequested));
	CHECK(map.record_index("twitter", cluster::unrequested));  // a create of a recorded index finds it
	CHECK(map.index_paths("", 0, cluster::rpc::Clock::now() + std::chrono::seconds(6)) == (std::vector<std::string>{"twitter", "twitter/user"}));
	CHECK(erase(root, map, "twitter"));
	CHECK(!root.at("twitter").has_value());
	CHECK(map.index_paths("", 0, cluster::rpc::Clock::now() + std::chrono::seconds(6)) == (std::vector<std::string>{"twitter/user"}));  // the nested index stays
	CHECK(erase(root, map, "twitter"));  // none left: done
	CHECK(!erase(root, map, "/bad"));
	CHECK(map.index_paths("twitter", 1, cluster::rpc::Clock::now() + std::chrono::seconds(6)) == (std::vector<std::string>{"twitter/user"}));
	CHECK(map.record_index("a", cluster::unrequested));
	CHECK(map.record_index("b", cluster::unrequested));
	CHECK(map.index_paths("", 2, cluster::rpc::Clock::now() + std::chrono::seconds(6)) == (std::vector<std::string>{"a", "b"}));  // the first `limit` of them
	std::printf("drop: records erased through their tombstones, nested ones kept\n");
}

// A3's parity: master's walk fixture recorded at the root as the pool records it, and every pattern set expanded over
// the root's answer by literal prefix is what the walk listed over the tree.
void test_patterns() {
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	for (const auto& index : nested_patterns::recorded)
		CHECK(map.record_index(index, cluster::unrequested));
	const index_pattern::Source source = [&](const std::string& prefix, std::size_t limit) {
		auto found = map.index_paths(prefix, limit, cluster::rpc::Clock::now() + std::chrono::seconds(6));
		CHECK(found.has_value());
		return found ? *found : std::vector<std::string>{};
	};
	for (const auto& c : nested_patterns::cases) {
		const auto got = index_pattern::expand(c.items, {100, 1000}, source);
		if (got != c.walked) {
			std::fprintf(stderr, "pattern %s: %zu names, the walk's %zu\n", c.items.at(0).c_str(), got.size(), c.walked.size());
		}
		CHECK(got == c.walked);
	}
	std::printf("patterns: %zu pattern sets answer as master's walk\n", nested_patterns::cases.size());
}

void test_install() {
	sp::shard s{7, 3, {{2, sp::role::voter}, {3, sp::role::voter}, {1, sp::role::witness}}};
	const auto two = cluster::install_of(cluster_id(), s, 2), three = cluster::install_of(cluster_id(), s, 3);
	CHECK(two.role == GroupInstall::Role::founder);
	CHECK(three.role == GroupInstall::Role::founder);
	CHECK(two.configuration.voters == (std::vector<NodeId>{2, 3}));
	CHECK_EQ(two.configuration.local, 2u);
	CHECK_EQ(three.configuration.local, 3u);
	CHECK(two.configuration.cluster == cluster_id());
	// Founders agree on everything but `local`.
	CHECK(two.configuration.configuration == three.configuration.configuration);
	CHECK(two.configuration.voters == three.configuration.voters);
	CHECK_EQ(two.group, 7u);
	CHECK_EQ(two.incarnation, 3u);
	const auto witness = cluster::install_of(cluster_id(), s, 1);
	CHECK(witness.role == GroupInstall::Role::joiner);
	CHECK(witness.configuration.voters.empty());
	CHECK(witness.configuration.configuration == two.configuration.configuration);
	CHECK(cluster::install_of(cluster_id(), s, 4).role == GroupInstall::Role::none);
	// Another incarnation of the group is another configuration.
	sp::shard t = s;
	t.incarnation = 4;
	CHECK(cluster::install_of(cluster_id(), t, 2).configuration.configuration != two.configuration.configuration);
	// A record's installs: only the shards a node holds a member of, in shard order.
	sp::namespace_record r{2, 0, {s, {8, 1, {{4, sp::role::voter}}}, {9, 1, {{2, sp::role::learner}, {4, sp::role::voter}}}}};
	const auto mine = cluster::installs_of(cluster_id(), r, 2);
	CHECK_EQ(mine.size(), 2u);
	if (mine.size() == 2) {
		CHECK_EQ(mine[0].group, 7u);
		CHECK_EQ(mine[1].group, 9u);
		CHECK(mine[1].role == GroupInstall::Role::joiner);
	}
}


using State = membership::RootRecords::Departure::State;

bool names(const membership::RootRecords::Departure& d, const std::string& what) {
	return d.reason.find(what) != std::string::npos;
}

void test_departure_size() {
	{
		Root solo;  // a cluster of one holds the root's only replica: its leave is refused
		CHECK(solo.add(1));
		const auto alone = solo.leave(1);
		CHECK(alone.state == State::refused && alone.reason.starts_with("root"));
	}
	Root root;
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(root.add(n));
	CHECK(root.create("twitter", 1, 3).has_value());
	CHECK(root.create("logs", 1, 2).has_value());
	CHECK(root.create("solo", 1, 1).has_value());
	const auto three = root.leave(3);
	CHECK(three.state == State::refused);
	CHECK(names(three, "number_of_replicas") && names(three, "twitter") && !names(three, "logs") && !names(three, "solo"));
	CHECK(root.departure(3, State::active).state == State::active);
	CHECK(root.leave(9).reason.starts_with("unknown"));
	CHECK(root.add(4));
	// A down node holds nothing: with node 4 down, two would remain for twitter's three copies.
	const auto down = root.leave(2, {4});
	CHECK(down.state == State::refused && names(down, "twitter"));
	const auto two = root.leave(2);
	CHECK(two.state == State::leaving || two.state == State::drained);
	const auto again = root.leave(2);
	CHECK(again.state == two.state && again.groups == two.groups);
	CHECK(root.departure(2, two.state).state == two.state);
	std::printf("departure_size: %s; %s; node 2 %s with %llu groups\n", three.reason.c_str(), down.reason.c_str(),
				cluster::rpc::name(two.state), static_cast<unsigned long long>(two.groups));
}

void test_departure_race() {
	Root root;
	for (NodeId n = 1; n <= 4; ++n)
		CHECK(root.add(n));
	CHECK(root.create("twitter", 2, 3).has_value());
	std::promise<membership::RootRecords::Departure> a, b;
	asio::post(root.io, [&] {
		root.records->leave(2, {}, [&a](auto d) { a.set_value(d); });
		root.records->leave(3, {}, [&b](auto d) { b.set_value(d); });
	});
	const auto da = a.get_future().get(), db = b.get_future().get();
	const bool a_left = da.state != State::refused, b_left = db.state != State::refused;
	CHECK(a_left != b_left);
	const auto& refusal = a_left ? db : da;
	CHECK(names(refusal, "twitter"));
	std::printf("departure_race: node %d leaves, node %d refused: %s\n", a_left ? 2 : 3, a_left ? 3 : 2, refusal.reason.c_str());
}

// Each check sees the leaves before it still uncommitted (the root's pending view), so a burst
// passes exactly as many as the rf leaves room for, whatever commits meanwhile.
void test_departure_concurrent() {
	Root root;
	constexpr std::uint32_t rf = 4;
	constexpr std::size_t want_active = 6;
	std::set<NodeId> active;
	NodeId next = 1;
	for (; next <= want_active; ++next) {
		CHECK(root.add(next));
		active.insert(next);
	}
	CHECK(root.create("twitter", 1, rf).has_value());
	int rounds_ok = 0;
	for (int round = 0; round != 20; ++round) {
		for (; active.size() < want_active; ++next) {
			CHECK(root.add(next));
			active.insert(next);
		}
		std::vector<NodeId> leaving(std::next(active.begin()), active.end());  // node 1 holds the root
		std::vector<std::promise<membership::RootRecords::Departure>> answers(leaving.size());
		asio::post(root.io, [&] {
			for (std::size_t i = 0; i != leaving.size(); ++i)
				root.records->leave(leaving[i], {}, [&answers, i](auto d) { answers[i].set_value(d); });
		});
		std::size_t passed = 0, named = 0;
		for (std::size_t i = 0; i != leaving.size(); ++i) {
			const auto d = answers[i].get_future().get();
			if (d.state == State::leaving || d.state == State::drained) {
				++passed;
				active.erase(leaving[i]);
			} else {
				named += d.state == State::refused && names(d, "twitter (4 copies)") && names(d, "the 3 that would remain");
			}
		}
		CHECK_EQ(passed, want_active - rf);
		CHECK_EQ(named, leaving.size() - passed);
		rounds_ok += passed == want_active - rf && named == leaving.size() - passed;
	}
	CHECK_EQ(rounds_ok, 20);
	std::printf("departure_concurrent: %d of 20 rounds passed exactly %zu of 5 leaves\n", rounds_ok, want_active - rf);
}

void test_departure_retire() {
	Root root;
	for (NodeId n = 1; n <= 4; ++n)
		CHECK(root.add(n));
	const auto t = root.create("twitter", 1, 3);
	CHECK(t.has_value());
	if (!t)
		return;
	NodeId x = 0, y = 0;
	const auto on = nodes_of(t->shards[0]);
	for (NodeId n = 1; n <= 4; ++n) {
		if (on.contains(n) && n != 1 && !x)
			x = n;  // node 1 holds the root
		if (!on.contains(n))
			y = n;
	}
	CHECK(x && y);
	const auto leaving = root.leave(x);
	CHECK(leaving.state == State::leaving && leaving.groups == 1);
	CHECK(root.retire(x).state == State::leaving);  // it still holds a group
	CHECK(root.departure(x, State::leaving).state == State::leaving);
	CHECK(root.retire(y).reason.starts_with("active"));
	// Repair moves its member off, as the group binding will.
	auto next = *t;
	for (auto& m : next.shards[0].members)
		if (m.node == x)
			m.node = y;
	CHECK(root.call<bool>([&](auto done) { root.records->replace_index("twitter", next, done); }));
	CHECK(root.departure(x, State::drained).state == State::drained);
	CHECK(root.retire(x).state == State::retired);
	CHECK(!root.members(3).contains(x));
	CHECK(root.retire(x).state == State::retired);
	membership::RootRecords::Join join{"no secret", "copy", {}};
	join.key.fill(static_cast<unsigned char>(x));
	const auto admitted = root.call<membership::RootRecords::Admission>([&](auto done) { root.records->admit(join, done); });
	CHECK(admitted.node == 0 && admitted.refusal == "retired");
	membership::Root::Record r{"again", "", "127.0.0.1:1", {}};
	r.pin.fill(static_cast<unsigned char>(x));
	CHECK(!root.call<std::optional<std::uint64_t>>([&](auto done) { root.records->record(x, r, done); }).has_value());
	std::printf("departure_retire: node %llu retired after its shard moved to node %llu; its key refused `retired`\n",
				static_cast<unsigned long long>(x), static_cast<unsigned long long>(y));
}

void test_departure_remove() {
	Root root;
	for (NodeId n = 1; n <= 3; ++n)
		CHECK(root.add(n));
	CHECK(root.create("twitter", 1, 3).has_value());
	const auto up = root.remove(2, true, false);
	CHECK(up.state == State::refused && up.reason.starts_with("up"));
	CHECK(root.remove(9, false, false).reason.starts_with("unknown"));
	CHECK(root.members(3).contains(2));
	CHECK(root.remove(2, true, true).state == State::retired);
	CHECK(root.remove(3, false, false).state == State::retired);
	CHECK(root.remove(3, false, false).state == State::retired);
	CHECK(root.members(1) == (std::set<NodeId>{1}));
	CHECK(root.remove(1, false, false).reason.starts_with("root"));  // the last node: a cluster of one
	std::printf("departure_remove: %s; nodes 2 (forced) and 3 (down) retired\n", up.reason.c_str());
}

// A thread of its own that reads the map, so a test can hold the home loop while it reads.
struct Reader {
	asio::io_context io;
	task::asio_scheduler scheduler{io.get_executor()};
	asio::executor_work_guard<asio::io_context::executor_type> work{io.get_executor()};
	std::thread thread{[this] { io.run(); }};
	~Reader() {
		work.reset();
		thread.join();
	}
	template <class T> std::future<T> start(task::task<T> t) {
		auto p = std::make_shared<std::promise<T>>();
		auto f = p->get_future();
		task::spawn(task::scheduler_ref::of(scheduler), std::move(t), [p](std::exception_ptr e, std::optional<T> v) {
			e ? p->set_exception(e) : p->set_value(std::move(*v));
		});
		return f;
	}
	template <class T> T await(task::task<T> t) { return start(std::move(t)).get(); }
	// Everything posted to this thread before ran: a task started before has reached its first wait.
	void drain() {
		std::promise<void> p;
		auto f = p.get_future();
		asio::post(io, [&p] { p.set_value(); });
		f.get();
	}
};

// Holds the home loop until release(): what a read posts there waits. The held loop reads only its own copy of the
// gate, so the Hold may go once released; `then` runs on the loop once it holds (a test's pause at that moment).
struct Hold {
	std::promise<void> gate;
	explicit Hold(Root& root, std::function<void()> then = {}) {
		std::promise<void> held;
		auto f = held.get_future();
		asio::post(root.io, [&held, g = gate.get_future().share(), then = std::move(then)] {
			held.set_value();
			if (then)
				then();
			g.wait();
		});
		f.get();
	}
	void release() { gate.set_value(); }
};

auto soon() { return cluster::rpc::Clock::now() + std::chrono::seconds(6); }

// An attributes replace committed through the root's records, not the map: only this replica's apply empties the view.
membership::AttributesAnswer replace_at_root(Root& root, const std::string& path, sp::namespace_stamp read, std::string attributes) {
	return root.call<membership::AttributesAnswer>([&](auto done) { root.records->replace_attributes(path, read, std::move(attributes), cluster::unrequested.deadline(), done); });
}

// The records view (docs/design/records-view.md): a schema replaced at the root is what the next stamped() names.
void test_view_schema_replace() {
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("p", 1, 1));
	const auto first = root.await(map.stamped("p", soon()));
	REQUIRE(first.outcome == membership::RootRead::Outcome::present);
	CHECK_EQ(map.cached(), 1u);
	const auto replaced = replace_at_root(root, "p", first.stamp(), "S");
	REQUIRE(replaced.outcome == membership::AttributesAnswer::Outcome::applied);
	const auto now = root.await(map.stamped("p", soon()));
	REQUIRE(now.outcome == membership::RootRead::Outcome::present);
	CHECK_EQ(now.version, replaced.current.version);
	CHECK_EQ(now.record->attributes, std::string("S"));
	std::printf("view_schema_replace: version %llu, then %llu\n", (unsigned long long)first.version, (unsigned long long)now.version);
}

// A tombstone applied at the root: the shards read absent, the record names its holder.
void test_view_tombstone() {
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("p", 1, 1));
	CHECK(root.await(map.shards("p", soon())).outcome == cluster::IndexShards::Outcome::present);
	const auto first = root.await(map.stamped("p", soon()));
	REQUIRE(first.outcome == membership::RootRead::Outcome::present);
	REQUIRE(replace_at_root(root, "p", first.stamp(), cluster::tombstone({2})).outcome == membership::AttributesAnswer::Outcome::applied);
	CHECK(root.await(map.shards("p", soon())).outcome == cluster::IndexShards::Outcome::absent);
	const auto now = root.await(map.stamped("p", soon()));
	REQUIRE(now.outcome == membership::RootRead::Outcome::present);
	CHECK(cluster::tombstone_holders(now.record->attributes) == std::optional(std::vector<std::uint64_t>{2}));
	std::printf("view_tombstone: absent shards, holder 2\n");
}

// The last ack's erase applied at the root: the record reads absent and the view holds nothing.
void test_view_erase() {
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("p", 1, 1));
	const auto first = root.await(map.stamped("p", soon()));
	REQUIRE(first.outcome == membership::RootRead::Outcome::present);
	const auto marked = replace_at_root(root, "p", first.stamp(), cluster::tombstone({1}));
	REQUIRE(marked.outcome == membership::AttributesAnswer::Outcome::applied);
	const auto held = root.await(map.stamped("p", soon()));
	REQUIRE(held.outcome == membership::RootRead::Outcome::present);
	CHECK_EQ(map.cached(), 1u);
	REQUIRE(replace_at_root(root, "p", held.stamp(), cluster::tombstone({})).outcome == membership::AttributesAnswer::Outcome::applied);
	CHECK(root.await(map.stamped("p", soon())).outcome == membership::RootRead::Outcome::absent);
	CHECK_EQ(map.cached(), 0u);
	std::printf("view_erase: absent, none held\n");
}

// A fill whose stripe an erase moved while it was asked is refused.
void test_view_fill_race() {
	Reader reader;  // outlives the root, whose home loop posts into it until close joins it
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("p", 1, 1));
	Hold hold(root);
	auto read = reader.start(map.stamped("p", soon()));
	reader.drain();  // the miss read the generations and posted its ask
	root.records->view()->erase(membership::ViewKey{"p"});
	hold.release();
	CHECK(read.get().outcome == membership::RootRead::Outcome::present);
	CHECK_EQ(map.cached(), 0u);
	std::printf("view_fill_race: the fill refused\n");
}

// A hit answers on the reader's thread: the home loop held, a held record still answers.
void test_view_hit_no_post() {
	Reader reader;  // outlives the root, whose home loop posts into it until close joins it
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("p", 1, 1));
	REQUIRE(root.await(map.stamped("p", soon())).outcome == membership::RootRead::Outcome::present);
	Hold hold(root);
	auto read = reader.start(map.stamped("p", soon()));
	auto shards = reader.start(map.shards("p", soon()));
	const bool answered = read.wait_for(std::chrono::seconds(1)) == std::future_status::ready &&
		shards.wait_for(std::chrono::seconds(1)) == std::future_status::ready;
	CHECK(answered);
	hold.release();
	CHECK(read.get().outcome == membership::RootRead::Outcome::present);
	CHECK(shards.get().outcome == cluster::IndexShards::Outcome::present);
	// A Hold released and gone before its loop resumes: the loop reads nothing of it (ASan names a read of it).
	std::promise<void> gone;
	{
		Hold outlived(root, [g = gone.get_future().share()] { g.wait(); });
		outlived.release();
	}
	gone.set_value();
	drain_loop(root.io);
	std::printf("view_hit_no_post: answered with the home loop held\n");
}

// A leading replica dropped (the root's members no longer name it): the view holds nothing it read as leader.
void test_view_lead_loss() {
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("p", 1, 1));
	REQUIRE(root.await(map.stamped("p", soon())).outcome == membership::RootRead::Outcome::present);
	root.call<bool>([&](auto done) {
		root.records->named({cluster::RootMember{1, 2, 0}});
		done(true);
	});
	CHECK(root.await(map.stamped("p", soon())).outcome == membership::RootRead::Outcome::unknown);
	CHECK_EQ(map.cached(), 0u);
	std::printf("view_lead_loss: unknown once dropped\n");
}

// The root closed: its records read unknown and the view holds nothing.
void test_view_close() {
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("p", 1, 1));
	REQUIRE(root.await(map.stamped("p", soon())).outcome == membership::RootRead::Outcome::present);
	CHECK(root.records->close());
	CHECK(root.await(map.stamped("p", soon())).outcome == membership::RootRead::Outcome::unknown);
	CHECK_EQ(map.cached(), 0u);
	std::printf("view_close: unknown once closed\n");
}

// The view's bound: an insert at it clears the view, counted; every answer stays right.
void test_view_bound() {
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor(), {}, 2);
	for (const char* p : {"a", "b", "c"})
		REQUIRE(root.create(p, 1, 1));
	for (int round = 0; round != 2; ++round)
		for (const char* p : {"a", "b", "c"}) {
			const auto r = root.await(map.stamped(p, soon()));
			CHECK(r.outcome == membership::RootRead::Outcome::present && r.record == root.at(p));
			CHECK_LE(map.cached(), 2u);
		}
	CHECK_GE(map.bounded(), 1u);
	std::printf("view_bound: at most 2 held, %llu clears\n", (unsigned long long)map.bounded());
}

// Puts in the view a record of `path` the root never held, as a fill from before a transition would hold it.
bool plant(Root& root, const membership::RootRead& real) {
	auto stale = *real.record;
	stale.attributes = "stale";
	const auto& view = root.records->view();
	return view->try_insert(membership::ViewKey{"p"}, std::make_shared<const membership::Kept>(membership::Kept{stale, real.version + 1000}), view->generation());
}

membership::RootRead index_at(Root& root, const std::string& path) {
	return root.call<membership::RootRead>([&](auto done) { root.records->index_at(path, cluster::unrequested.deadline(), done); });
}

bool held(Root& root) { return root.records->view()->get(membership::ViewKey{"p"}).has_value(); }

// Until `ok()` or 5 s, polled every 50 ms.
template <class Ok> bool within5s(Ok ok) {
	for (int i = 0; i != 100 && !ok(); ++i)
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	return ok();
}

// An install's decode empties the view: recovery's adopt decodes the close's checkpoint as an install's activation does,
// and a record held from before it is not served.
void test_view_install() {
	Root root;
	CHECK(root.add(1));
	REQUIRE(root.create("p", 1, 1));
	const auto real = index_at(root, "p");
	REQUIRE(real.outcome == membership::RootRead::Outcome::present);
	root.close();
	root.make();
	REQUIRE(plant(root, real));
	root.records->open(true);
	CHECK(!held(root));  // before start(): no refresh has run, only the decode
	root.records->start();
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	const auto now = root.await(map.stamped("p", soon()));
	REQUIRE(now.outcome == membership::RootRead::Outcome::present);
	CHECK_EQ(now.version, real.version);
	CHECK(now.record == real.record);
	std::printf("view_install: version %llu after the decode (planted %llu)\n", (unsigned long long)now.version,
				(unsigned long long)(real.version + 1000));
}

// A replica that turns damaged (strata's marker, found at open: adopt_damaged) applies nothing: the refresh that first
// reports it empties the view, and a read answers unknown, never the record held from before.
void test_view_damaged() {
	Root root;
	CHECK(root.add(1));
	REQUIRE(root.create("p", 1, 1));
	const auto real = index_at(root, "p");
	REQUIRE(real.outcome == membership::RootRead::Outcome::present);
	root.close();
	{
		std::ofstream marker(root.dir / "root" / "records" / "rd");
		marker << "test_shard_map: view_damaged";
	}
	root.make();
	root.records->open(true);
	REQUIRE(plant(root, real));
	root.records->start();
	CHECK(within5s([&] { return !held(root); }));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	const auto now = root.await(map.stamped("p", cluster::rpc::Clock::now() + std::chrono::seconds(1)));
	CHECK(now.outcome == membership::RootRead::Outcome::unknown);
	CHECK(!now.record.has_value());
	std::printf("view_damaged: planted %llu, held %d after the refresh, the read %s\n", (unsigned long long)(real.version + 1000), int(held(root)),
				now.outcome == membership::RootRead::Outcome::unknown ? "unknown" : "answered");
}

// Readers on four threads against an applying root: no reader's version falls, and a read begun after the k-th replace
// answered names it or a later one.
void test_view_readers() {
	std::vector<std::unique_ptr<Reader>> readers;  // outlive the root, whose home loop posts into them until close joins it
	Root root;
	CHECK(root.add(1));
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	REQUIRE(root.create("p", 1, 1));
	auto cur = root.await(map.stamped("p", soon()));
	REQUIRE(cur.outcome == membership::RootRead::Outcome::present);
	std::atomic<std::uint64_t> published{cur.version};
	std::atomic<bool> stop{false};
	std::atomic<int> fell{0}, stale{0}, unknown{0};
	std::atomic<std::uint64_t> reads{0};
	std::vector<std::thread> loops;
	for (int t = 0; t != 4; ++t) {
		readers.push_back(std::make_unique<Reader>());
		loops.emplace_back([&, r = readers.back().get(), t] {
			std::uint64_t last = 0;
			while (!stop.load()) {
				const auto floor = published.load();
				if (t % 2) {
					static_cast<void>(r->await(map.shards("p", soon())));
				}
				const auto read = r->await(map.stamped("p", soon()));
				if (read.outcome != membership::RootRead::Outcome::present) {
					++unknown;
					continue;
				}
				fell += read.version < last;
				stale += read.version < floor;
				last = read.version;
				++reads;
			}
		});
	}
	for (int k = 0; k != 200; ++k) {
		const auto answer = replace_at_root(root, "p", cur.stamp(), "A" + std::to_string(k));
		REQUIRE(answer.outcome == membership::AttributesAnswer::Outcome::applied);
		cur = answer.current;
		published = cur.version;
	}
	stop = true;
	for (auto& l : loops)
		l.join();
	CHECK_EQ(fell.load(), 0);
	CHECK_EQ(stale.load(), 0);
	CHECK_EQ(unknown.load(), 0);
	CHECK_GT(reads.load(), 200u);
	std::printf("view_readers: %llu reads over 200 replaces, none stale\n", (unsigned long long)reads.load());
}

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"place", test_place}, {"join", test_join}, {"leave", test_leave}, {"restart", test_restart}, {"install", test_install}, {"drop", test_drop}, {"read", test_read}, {"quiesce", test_quiesce}, {"quiesce_leading", test_quiesce_leading}, {"destroyed", test_destroyed}, {"patterns", test_patterns}, {"attributes", test_attributes}, {"placed_boundary", test_placed_boundary}, {"changes", test_changes},
						 {"departure_size", test_departure_size}, {"departure_race", test_departure_race},
						 {"departure_concurrent", test_departure_concurrent},
						 {"departure_retire", test_departure_retire}, {"departure_remove", test_departure_remove},
						 {"view_schema_replace", test_view_schema_replace}, {"view_tombstone", test_view_tombstone},
						 {"view_erase", test_view_erase}, {"view_fill_race", test_view_fill_race}, {"view_hit_no_post", test_view_hit_no_post},
						 {"view_lead_loss", test_view_lead_loss}, {"view_close", test_view_close}, {"view_bound", test_view_bound},
						 {"view_readers", test_view_readers}, {"view_install", test_view_install},
						 {"view_damaged", test_view_damaged}};
	if (argc > 2)
		destroyed_part = argv[2];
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
