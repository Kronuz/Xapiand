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

// A read barrier the shard's group refuses (read_refusal, src/database/shard_group.h) answers what the refusal means:
// every reason a retry clears is a 503 (NotLeader naming the leader for a replica that does not lead, or not yet),
// the rest a named 500, never consensus's bare "consensus call rejected". Both barriers raise it: a linearizable
// read's (ShardEndpoint::caught_up) and the ready point's (ShardGroup::catch_up), at a replica with no leader.

#include "test_harness.h"

#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "cluster/groups.h"             // for cluster::Groups
#include "cluster/shard_map_view.h"     // for cluster::Founding, cluster::RecordRead
#include "database/flags.h"
#include "database/pool.h"
#include "database/shard.h"
#include "database/shard_group.h"       // for read_refusal, NotLeader
#include "engine/error.h"
#include "engine/strata/io_options.h"   // for engine::strata::posix_io_options
#include "engine/sync.h"
#include "pool_support.h"
#include "server/http_utils.h"          // for catch_http_errors

using namespace std::chrono_literals;

struct PoolTestAccess {
	static ShardGroup* group(ShardEndpoint& entry) { return entry.group_.get(); }
};

namespace {

namespace cs = kronuz::consensus;
using R = cs::RejectReason;

constexpr R every_reason[] = {R::Busy, R::NotLeader, R::NotReady, R::LogFull, R::TooLarge, R::DuplicateRequest, R::InvalidCheckpoint,
	R::InvalidRepair, R::LeaderMustTransfer, R::InvalidMembership, R::InvalidTarget, R::Current};

bool retry_clears(R reason) {
	return reason == R::NotLeader || reason == R::NotReady || reason == R::Busy || reason == R::LogFull || reason == R::LeaderMustTransfer;
}

// What a refused read raised: its kind, the leader a NotLeader names (nullopt for any other error), its text.
struct Raised {
	bool engine_error = false;
	engine::errc kind = engine::errc::internal;
	std::optional<std::uint64_t> leader;
	std::string text;
	enum http_status status = HTTP_STATUS_OK;
};

template <typename F>
Raised raised(F&& f) {
	Raised out;
	try {
		f();
	} catch (const NotLeader& e) {
		out = {true, e.kind, e.leader, e.reason()};
	} catch (const engine::Error& e) {
		out = {true, e.kind, std::nullopt, e.reason()};
	} catch (const std::exception& e) {
		out.text = e.what();
	}
	out.status = catch_http_errors([&] { f(); return 0; }).error_code;
	return out;
}

// Each reason read_refusal maps: what a retry clears is a 503 (busy), NotLeader naming the leader for a replica that
// does not lead or not yet; the rest a 500 (internal). Every error names its reason.
void test_each_refusal_answers_what_it_means() {
	for (const auto reason : every_reason) {
		const auto out = raised([&] { std::rethrow_exception(read_refusal(reason, 7)); });
		std::fprintf(stderr, "  %s: %d %s\n", reject_reason(reason), int(out.status), out.text.c_str());
		CHECK_TRUE(out.engine_error);
		CHECK(out.text.find(reject_reason(reason)) != std::string::npos);
		CHECK(out.text.find("consensus call rejected") == std::string::npos);
		if (retry_clears(reason)) {
			CHECK(out.kind == engine::errc::busy);
			CHECK_EQ(int(out.status), int(HTTP_STATUS_SERVICE_UNAVAILABLE));
		} else {
			CHECK(out.kind == engine::errc::internal);
			CHECK_EQ(int(out.status), int(HTTP_STATUS_INTERNAL_SERVER_ERROR));
		}
		const bool not_leader = reason == R::NotLeader || reason == R::NotReady;
		CHECK_EQ(out.leader.has_value(), not_leader);
		if (not_leader) {
			CHECK_EQ(*out.leader, 7u);
		}
	}
}

std::string fresh(const char* name) {
	std::string path = std::string("linearizable_rejected_") + name + ".db";
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(path + ".deleted");
	return path;
}

// The root's record of a one-shard index whose group this node founds with two voters that never answer: its
// replica here has no leader, ever.
struct LeaderlessRecord final : cluster::IndexRecords {
	cluster::RecordRead read;
	LeaderlessRecord() {
		cluster::Founding f;
		f.group = 900;
		f.incarnation = 1;
		f.member = 1;
		f.cluster = LOCAL_CLUSTER;
		f.voters = {1, 8, 9};
		read = {cluster::RecordRead::Outcome::present, 1, {f}};
	}
	std::optional<std::vector<cluster::Founding>> record_index(const std::string&, const cluster::WaitBound&) override { return read.shards; }
	cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override { return read; }
	std::optional<std::vector<std::string>> index_paths(const std::string&, std::size_t, std::chrono::steady_clock::time_point) override { return std::vector<std::string>{}; }
};

constexpr int READ = DB_CREATE_OR_OPEN | DB_LINEARIZABLE;

// Runs `fn` with the pin of a one-shard index whose replica here has no leader, and that replica's group.
template <typename F>
void at_a_leaderless_replica(F&& fn) {
	const auto journal = fresh("journal");
	const auto path = fresh("index");
	LeaderlessRecord record;
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		pool.set_records(&record);
		{
			auto entry = pin_index(pool, path, READ);
			auto* group = PoolTestAccess::group(entry.entry());
			REQUIRE(group != nullptr);
			CHECK_EQ(group->marker.group, 900u);
			fn(pool, entry, *group);
		}
		pool.set_records(nullptr);
	}
	fresh("journal");
	fresh("index");
}

// Both barriers at a replica with no leader: a read=linearizable read (Shard::engine_for_read's caught_up) and the
// ready point's read (ShardGroup::catch_up) raise NotLeader, a 503, naming no leader.
void test_a_leaderless_replica_answers_its_reads_503() {
	at_a_leaderless_replica([](DatabasePool& pool, auto& entry, ShardGroup& group) {
		const auto read = raised([&] {
			Shard shard(engine::sync_wait(pool.pin(Endpoint(entry->path), READ, cluster::unrequested)), READ, {}, cluster::unrequested);
			engine::sync_wait(shard.engine_for_read());
		});
		std::fprintf(stderr, "  linearizable read: %d %s\n", int(read.status), read.text.c_str());
		CHECK_TRUE(read.engine_error);
		CHECK(read.kind == engine::errc::busy);
		CHECK_TRUE(read.leader.has_value());
		CHECK_EQ(int(read.status), int(HTTP_STATUS_SERVICE_UNAVAILABLE));
		const auto ready = raised([&] { group.catch_up(); });
		std::fprintf(stderr, "  ready point's read: %d %s\n", int(ready.status), ready.text.c_str());
		CHECK(ready.kind == engine::errc::busy);
		CHECK_TRUE(ready.leader.has_value());
		CHECK_EQ(int(ready.status), int(HTTP_STATUS_SERVICE_UNAVAILABLE));
	});
}

// The ready point's refusal is raised on the group's loop and read by the blocked caller: it reaches the caller as
// the only owner, so the caller reads and frees it while the loop keeps no reference (TSan sees no race on it).
void test_a_ready_point_s_refusal_is_its_caller_s_alone() {
	at_a_leaderless_replica([](DatabasePool&, auto&, ShardGroup& group) {
		constexpr int rounds = 300;
		int refused = 0;
		for (int round = 0; round < rounds; ++round) {
			const auto ready = raised([&] { group.catch_up(); });
			refused += ready.kind == engine::errc::busy && ready.leader.has_value() && !ready.text.empty() &&
				ready.status == HTTP_STATUS_SERVICE_UNAVAILABLE;
		}
		CHECK_EQ(refused, rounds);
	});
}

}  // namespace

TEST_MAIN(test_each_refusal_answers_what_it_means, test_a_leaderless_replica_answers_its_reads_503,
	test_a_ready_point_s_refusal_is_its_caller_s_alone)
