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

// A stored blob is readable whenever the index that points at it is (Shard::storage_get_stored, the group's
// readable(); strata's replication-group.md, "Recovery"). A kill -9 after strata committed past the group's last
// bundle (P_H > P_b) leaves documents whose records recovery cuts from the volume (truncated to the bundle's
// lengths) until the replay rewrites them. A replica that does not lead serves reads as soon as its open returns:
// its blob read waits for the replay and, past its bound, answers 503, never "ends before its locator's size".
// A lone voter's reopen replays past P_H before it serves, and every blob reads back byte-equal.

#include "test_harness.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include "cluster/bounds.h"             // for cluster::testing::Bounds
#include "cluster/groups.h"             // for cluster::Groups
#include "completion/posix.h"           // for kronuz::journal::PosixIO
#include "database/data.h"              // for Data, Locator, STORED_BLOB
#include "database/flags.h"
#include "database/pool.h"
#include "database/shard.h"
#include "database/shard_group.h"       // for checkpoint, read_marker, write_marker
#include "engine/chores.h"              // for engine::ChoreClass
#include "engine/document.h"
#include "engine/error.h"
#include "engine/strata/io_options.h"   // for engine::strata::posix_io_options
#include "engine/sync.h"
#include "length.h"                     // for unserialize_string_at
#include "pool_support.h"

using namespace std::chrono_literals;

struct PoolTestAccess {
	static ShardGroup* group(ShardEndpoint& entry) { return entry.group_.get(); }
	// Strata committed at its applied head, past the group's last bundle: what a checkpoint leaves whose commit ran
	// and whose bundle never published before the kill.
	static void commit_past_bundle(ShardEndpoint& entry) {
		engine::sync_wait(entry.index_chores().run(engine::ChoreClass::flush, [&] {
			entry.index_->check_in();
			entry.index_->commit();
		}));
	}
};

namespace {

constexpr int WRITE = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;
constexpr const char* CT = "application/x-blob";
constexpr int BEFORE = 3;   // documents a bundle covers
constexpr int AFTER = 3;    // documents past it, in strata's durable head only

std::string fresh(const char* name) {
	std::string path = std::string("blob_visibility_") + name + ".db";
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(path + ".deleted");
	return path;
}

std::string blob(int n) {
	std::string out(4096 + 97 * n, '\0');
	for (std::size_t i = 0; i < out.size(); ++i) {
		out[i] = static_cast<char>((i * 131 + n * 7 + i / 5) & 0xff);
	}
	return out;
}

void put(Shard& shard, int n) {
	Data data;
	data.update(ct_type_t(CT), -1, 0, 0, blob(n));
	data.flush();
	engine::Document doc;
	const auto key = "K" + std::to_string(n);
	doc.set_key(key);
	doc.add_term(doc.field("f"), "body", 2);
	doc.set_data(data.serialize());
	engine::sync_wait(shard.replace_document_term(key, std::move(doc)));
}

// The locator of document `did`'s blob: the index entry a read finds.
Locator locator_of(Shard& shard, engine::docid did) {
	auto view = engine::sync_wait(shard.get_view(did));
	if (view == nullptr) {
		throw std::runtime_error("no document " + std::to_string(did));
	}
	const Data data(view->data());
	for (const auto& locator : data) {
		if (locator.ct_type.to_string() == CT) {
			return locator;
		}
	}
	throw std::runtime_error("no stored blob in document " + std::to_string(did));
}

// Appends a membership that adds voter 2, a node that never runs: the lone voter's change can never commit, and
// from its append the group needs voter 2 to elect (Raft uses a configuration once it is in the log). Placed, not
// committed.
void add_absent_voter(ShardGroup& shard_group) {
	namespace cs = kronuz::consensus;
	cs::Membership next;
	next.members = {cs::Member{1, 1, cs::MemberRole::Voter}, cs::Member{2, 2, cs::MemberRole::Voter}};
	next.next_incarnation = 3;
	engine::sync_wait([](ShardGroup& g, cs::Membership m) -> task::task<void> {
		co_await task::schedule_on{g.group.owner().scheduler()};
		(void)co_await g.group.owner().driver().change_membership(g.group.id(), std::move(m));
	}(shard_group, std::move(next)));
}

double ms_since(std::chrono::steady_clock::time_point t0) {
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// Phase 1, in a child: BEFORE documents, a checkpoint (its bundle at P_b), AFTER documents, strata committed past the
// bundle (P_H), with `leaderless` a voter added that never runs, then kill -9 with no close.
void write_and_kill(const std::string& journal, const std::string& path, bool leaderless) {
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		::alarm(60);
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin_index(pool, path, WRITE);
		Shard shard = use_index(entry, WRITE);
		for (int n = 1; n <= BEFORE; ++n) {
			put(shard, n);
		}
		engine::sync_wait(checkpoint(*shard.group()));
		for (int n = BEFORE + 1; n <= BEFORE + AFTER; ++n) {
			put(shard, n);
		}
		PoolTestAccess::commit_past_bundle(entry.entry());
		if (leaderless) {
			add_absent_voter(*shard.group());
			std::this_thread::sleep_for(300ms);   // the configuration entry durable in the journal
		}
		std::fflush(nullptr);
		::raise(SIGKILL);
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	REQUIRE(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
}

// A replica that does not lead (its group needs a voter that never runs), reopened with P_H > P_b: the index names
// every document, its replay stays below P_H, and each blob read waits for it until its bound, then answers 503;
// never the corrupt "ends before its locator's size".
void test_a_blob_read_waits_for_the_replay_at_a_replica_that_does_not_lead() {
	const auto journal = fresh("journal");
	const auto path = fresh("index");
	write_and_kill(journal, path, true);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin_index(pool, path, WRITE);
		auto* group = PoolTestAccess::group(entry.entry());
		REQUIRE(group != nullptr);
		const auto bundle = group->group.recovered().position;
		const auto head = group->group.durable_head().index;
		std::fprintf(stderr, "  reopened not leading: bundle P_b %llu, strata's head P_H %llu, applied %llu, readable %d\n",
			static_cast<unsigned long long>(bundle), static_cast<unsigned long long>(head),
			static_cast<unsigned long long>(group->group.applied()), int(group->group.readable()));
		CHECK_GT(head, bundle);
		CHECK_FALSE(group->group.readable());
		for (int n = 1; n <= BEFORE + AFTER; ++n) {
			const auto t0 = std::chrono::steady_clock::now();
			const auto bound = cluster::testing::Bounds::until(t0 + 200ms);
			Shard shard(engine::sync_wait(pool.pin(Endpoint(path), DB_OPEN, bound)), DB_OPEN, {}, bound);
			const auto locator = locator_of(shard, static_cast<engine::docid>(n));   // the index entry is visible
			const auto volume = path + "/" + std::string(strata::group::bundle_detail::prefix) + volume_name(static_cast<std::uint64_t>(locator.volume));
			const auto length = std::filesystem::exists(volume) ? std::filesystem::file_size(volume) : 0;
			engine::errc kind = engine::errc::internal;
			std::string text = "answered";
			try {
				(void)engine::sync_wait(shard.storage_get_stored(locator));
			} catch (const engine::Error& error) {
				kind = error.kind;
				text = error.reason();
			}
			const auto waited = ms_since(t0);
			std::fprintf(stderr, "  K%d at %s:%zu+%zu (file %llu bytes), applied %llu, readable %d: after %.1f ms %s: %s\n", n,
				volume.c_str(), static_cast<std::size_t>(locator.offset), static_cast<std::size_t>(locator.size),
				static_cast<unsigned long long>(length), static_cast<unsigned long long>(group->group.applied()),
				int(group->group.readable()), waited, engine::to_string(kind), text.c_str());
			CHECK(text.find("ends before its locator's size") == std::string::npos);
			CHECK(kind == engine::errc::not_available);
			CHECK_GE(waited, 150.0);
		}
	}
	fresh("journal");
	fresh("index");
}

// The same kill with its lone voter intact: the reopen leads, its ready point replays past P_H, and every blob reads
// back byte-equal.
void test_a_blob_reads_back_once_the_replay_passes_the_index() {
	const auto journal = fresh("journal");
	const auto path = fresh("index");
	write_and_kill(journal, path, false);
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		auto entry = pin_index(pool, path, WRITE);
		auto* group = PoolTestAccess::group(entry.entry());
		REQUIRE(group != nullptr);
		CHECK_GT(group->group.durable_head().index, group->group.recovered().position);
		CHECK_TRUE(group->group.readable());
		Shard shard = use_index(entry, DB_OPEN);
		for (int n = 1; n <= BEFORE + AFTER; ++n) {
			const auto stored = engine::sync_wait(shard.storage_get_stored(locator_of(shard, static_cast<engine::docid>(n))));
			CHECK(std::string(unserialize_string_at(STORED_BLOB, stored)) == blob(n));
		}
	}
	fresh("journal");
	fresh("index");
}

}  // namespace

TEST_MAIN(test_a_blob_read_waits_for_the_replay_at_a_replica_that_does_not_lead, test_a_blob_reads_back_once_the_replay_passes_the_index)
