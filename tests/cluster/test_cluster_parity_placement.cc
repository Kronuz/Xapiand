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

// The create's coordinator at the root's leader (src/cluster/shard_map.cc, ShardMap::place): a delete another node
// coordinates erases the record through the placement RPC, which this map never hears, so the leader places from its
// own records on every create, never from what it placed before.
//   xapiand_cluster_test_parity_placement

#include "cluster/groups.h"
#include "cluster/shard_map.h"
#include "cluster/tombstone.h"
#include "bounds.h"   // for cluster::testing::Bounds
#include "test_harness.h"

#include <chrono>      // for std::chrono
#include <cstdio>      // for std::printf
#include <filesystem>  // for std::filesystem
#include <future>      // for std::promise
#include <memory>      // for std::unique_ptr
#include <optional>    // for std::optional
#include <string>      // for std::string
#include <thread>      // for std::thread
#include <unistd.h>    // for getpid

#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <asio/post.hpp>

namespace {

namespace membership = cluster::membership;
namespace sp = strata::placement;
using cluster::NodeId;
using cluster::Placement;

// The root's records on node 1, a lone root voter, their home loop on a thread of its own.
struct Root {
	std::filesystem::path dir = std::filesystem::current_path() / ("test_parity_placement." + std::to_string(::getpid()));
	asio::io_context io;
	std::optional<asio::executor_work_guard<asio::io_context::executor_type>> work;
	std::thread thread;
	std::unique_ptr<cluster::Groups> groups;
	std::unique_ptr<membership::RootRecords> records;

	Root() {
		std::filesystem::remove_all(dir);
		work.emplace(io.get_executor());
		thread = std::thread([this] { io.run(); });
		kronuz::consensus::Identity id{};
		id.fill('P');
		groups = std::make_unique<cluster::Groups>(dir / "journal");
		records = std::make_unique<membership::RootRecords>(*groups, dir / "root", 1, id, io.get_executor(), io.get_executor());
		records->open(true);
		records->start();
	}
	~Root() {
		records->close();
		records.reset();
		groups.reset();
		work.reset();
		io.stop();
		thread.join();
		std::filesystem::remove_all(dir);
	}

	// Runs `start(done)` on the home loop and waits for `done`'s value.
	template <class T, class F> T call(F start) {
		std::promise<T> p;
		auto f = p.get_future();
		asio::post(io, [&] { start([&p](T v) { p.set_value(std::move(v)); }); });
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
	// What the leader runs for another node's delete (its tombstone, then the last ack's erase): its own map hears
	// nothing.
	bool drop(const std::string& path) {
		using Applied = membership::AttributesAnswer::Outcome;
		const auto read = call<membership::RootRead>([&](auto done) { records->index_at(path, cluster::unrequested.deadline(), done); });
		if (read.outcome != membership::RootRead::Outcome::present) {
			return false;
		}
		const auto marked = call<membership::AttributesAnswer>([&](auto done) { records->replace_attributes(path, read.stamp(), cluster::tombstone({1}), cluster::unrequested.deadline(), done); });
		if (marked.outcome != Applied::applied || !marked.current.record) {
			return false;
		}
		return call<membership::AttributesAnswer>([&](auto done) { records->replace_attributes(path, marked.current.stamp(), cluster::tombstone({}), cluster::unrequested.deadline(), done); }).outcome == Applied::applied;
	}
};

// `map`'s placement of `index` at 3 shards, rf 1 on one node. No replica answers a found here (no ReplicaCalls), so a
// create's founds run out at a short deadline: unfounded, the record kept.
Placement place(const cluster::ShardMap& map, const std::string& index) {
	std::promise<Placement> p;
	auto f = p.get_future();
	map.place(index, 3, 1, 1, nullptr, cluster::testing::Bounds::until(cluster::rpc::Clock::now() + std::chrono::milliseconds(300)), [&p](Placement placed) { p.set_value(std::move(placed)); });
	return f.get();
}

// A delete coordinated elsewhere, then a create of the same index at the root's leader: the create reads the record
// (gone), records the index again with new groups and founds them, never answering "placed" from its earlier placement.
void test_the_leader_places_from_its_records() {
	Root root;
	CHECK(root.add(1));
	const auto first = root.create("d", 3, 1);   // created at another node: the record is the placement
	REQUIRE(first.has_value());
	cluster::ShardMap map(root.records.get(), 1, {}, root.io.get_executor());
	CHECK(place(map, "d").outcome == Placement::Outcome::placed);   // read placed: a follower would keep it in placed_

	CHECK(root.drop("d"));   // deleted by another node's coordinator
	CHECK_FALSE(root.at("d").has_value());

	const auto again = place(map, "d");
	CHECK(again.outcome == Placement::Outcome::unfounded);   // created again: the founds this test answers none of
	const auto second = root.at("d");
	CHECK(second.has_value());
	if (second) {
		CHECK_EQ(second->shards.size(), 3u);
		CHECK_NE(second->shards.front().group, first->shards.front().group);   // new groups, not the deleted ones
	}
	std::printf("leader_places_from_its_records: re-created with %zu shards\n", second ? second->shards.size() : 0);
}

}  // namespace

int main() {
	test_the_leader_places_from_its_records();
	if (testh::failures) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
