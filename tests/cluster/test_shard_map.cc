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
// docs/mechanisms/shard-groups.md): a lone root voter's RootRecords in a directory of its own, its
// nodes recorded as membership records them.
//   place    rf honored: rf 3, 2 (two data voters and a witness) and 5 (short) on three nodes,
//            leaderships spread; a second create answers the record it has
//   join     a node recorded after the first index takes the next index's shard (the fewest groups)
//   leave    a leaving node takes no shard of a later index; its earlier shard stays recorded
//   restart  the map reads the same after the root group closes and reopens; nested paths by prefix
//   install  what each node opens of a shard's group: founders with the voters, a joiner, none
//   xapiand_cluster_test_shard_map [case]

#include "cluster/shard_map.h"
#include "test_harness.h"

#include <algorithm>   // for std::sort
#include <cstring>     // for std::strcmp
#include <filesystem>  // for std::filesystem
#include <future>      // for std::promise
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
	std::unique_ptr<membership::RootRecords> records;

	Root() {
		std::filesystem::remove_all(dir);
		open();
	}
	~Root() {
		close();
		std::filesystem::remove_all(dir);
	}
	void open() {
		io.restart();
		work.emplace(io.get_executor());
		records = std::make_unique<membership::RootRecords>(dir, 1, cluster_id(), io.get_executor());
		records->open();
		records->start();
		thread = std::thread([this] { io.run(); });
	}
	// The home loop stops first, so no membership step runs while the group closes.
	void close() {
		if (!records)
			return;
		work.reset();
		io.stop();
		thread.join();
		records->close();
		records.reset();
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
		return call<std::optional<sp::namespace_record>>([&](auto done) { records->create_index(path, shards, rf, done); });
	}
	std::optional<sp::namespace_record> at(const std::string& path) {
		return call<std::optional<sp::namespace_record>>([&](auto done) { records->index_at(path, done); });
	}
	std::vector<std::string> paths(const std::string& prefix) {
		return call<std::vector<std::string>>([&](auto done) { records->paths(prefix, done); });
	}
	bool set_leaving(NodeId n) {
		return call<bool>([&](auto done) { records->set_leaving(n, done); });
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

void test_place() {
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
	CHECK(root.await(map.shards("a")) == replicas);
	CHECK(root.await(map.shards("missing")).empty());
	const auto order = cluster::replica_order(map, replicas.at(1));
	CHECK_EQ(order.size(), 3u);
	CHECK_EQ(order.front(), 1u);  // this node first, node 2 (down) last
	CHECK_EQ(order.back(), 2u);
	std::printf("place: a %zu shards on {1,2,3}; b voters 2, witness 1; c short at 3 of rf 5\n", a->shards.size());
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
	CHECK(root.await(map.indexes("twitter")) == (std::vector<std::string>{"twitter", "twitter-a", "twitter/user"}));
	CHECK(root.await(map.shards("twitter/user")) == cluster::replicas_of(*before[1]));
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

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"place", test_place}, {"join", test_join}, {"leave", test_leave}, {"restart", test_restart}, {"install", test_install}};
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
