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

// The pool's listing of the open groups' measures (docs/mechanisms/shard-checkpoint.md, the autocommit's ends A1 and
// A2): an autocommit that holds no pin settles a failed attempt on the measure listed for its key, so a group whose
// close was refused owes its checkpoint again, and settles nothing once the group is unlisted. The listing decides
// under its lock and calls nothing there: the caller schedules what it owes once it unlocks.

#include "test_harness.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "cluster/groups.h"              // for cluster::Groups
#include "database/flags.h"              // for DB_WRITABLE, DB_CREATE_OR_OPEN, DB_DISABLE_AUTOCOMMIT
#include "database/pool.h"
#include "database/shard.h"              // for Shard
#include "database/shard_group.h"        // for LogMeasure, ShardGroup, checkpoint
#include "engine/document.h"             // for engine::Document
#include "engine/strata/io_options.h"    // for engine::strata::posix_io_options
#include "engine/sync.h"                 // for engine::sync_wait
#include "pool_support.h"                // for control_loop, pin_index, use_index

namespace {

struct Owes {
	std::vector<bool> calls;   // each owe's `now`
	void watch(LogMeasure& m) {
		m.owe = [this](bool now) { calls.push_back(now); };
	}
};

// Listed and past half: the unpinned end is a failed attempt, which owes again (true) and calls no owe hook: its caller
// schedules it on the debounce. Unlisted, or another key: nothing settles. A reopen's measure listed at the key
// replaces the old one, whose unlisting then leaves it.
void test_an_unpinned_end_settles_the_listed_measure() {
	DatabasePool pool(control_loop(), 8);
	LogMeasure m(1000);
	Owes om;
	om.watch(m);
	m.counted(600);   // past half: owed at once
	REQUIRE_EQ(om.calls.size(), 1u);
	CHECK_TRUE(om.calls[0]);

	CHECK_FALSE(pool.settled_unpinned("/k"));   // nothing listed yet
	CHECK_TRUE(m.owed.load());

	pool.measure_open("/k", m);
	CHECK_FALSE(pool.settled_unpinned("/other"));
	CHECK_TRUE(pool.settled_unpinned("/k"));   // a slot closing whose close is refused: the group is listed
	CHECK_EQ(om.calls.size(), 1u);   // decided, not scheduled: the caller schedules it
	CHECK_TRUE(m.owed.load());

	m.cut(m.applied_bytes.load(), m.applied_entries.load());
	CHECK_FALSE(pool.settled_unpinned("/k"));   // under half: the attempt clears `owed` and owes nothing
	CHECK_FALSE(m.owed.load());

	LogMeasure n(1000);   // the key's next open
	Owes on;
	on.watch(n);
	n.counted(600);
	REQUIRE_EQ(on.calls.size(), 1u);
	pool.measure_open("/k", n);
	pool.measure_closed("/k", m);   // the old group's late unlisting leaves the new one listed
	CHECK_TRUE(pool.settled_unpinned("/k"));
	CHECK_TRUE(n.owed.load());
	CHECK_FALSE(m.owed.load());

	pool.measure_closed("/k", n);   // the close began: its checkpoints cover what applied, the next open recounts
	CHECK_FALSE(pool.settled_unpinned("/k"));
	CHECK_TRUE(n.owed.load());   // the unlisted measure is the closing group's, never settled again
	CHECK_EQ(on.calls.size(), 1u);
	CHECK_EQ(om.calls.size(), 1u);
}

// Design check D14: no call leaves the listing while its lock is held. A listed measure whose owe hook re-enters the
// listing, as an autocommit run inline once the control is cleared does (its end settles unpinned, or a close
// unlists), settles on a thread joined with a timeout. Under the lock that hook would wait for itself.
void test_the_listing_calls_nothing_under_its_lock() {
	DatabasePool pool(control_loop(), 8);
	LogMeasure m(1000);
	m.counted(600);   // past half, no hook yet: owed
	REQUIRE(m.owed.load());
	int reentered = 0;
	m.owe = [&pool, &m, &reentered](bool) {
		++reentered;
		(void)pool.settled_unpinned("/k");
		pool.measure_closed("/k", m);
	};
	pool.measure_open("/k", m);

	auto settled = std::make_shared<std::promise<int>>();   // 1: owes again, 0: not, -1: threw
	auto answer = settled->get_future();
	std::thread settler([&pool, settled] {
		try {
			settled->set_value(pool.settled_unpinned("/k") ? 1 : 0);
		} catch (...) {
			settled->set_value(-1);   // a relock the mutex detects (EDEADLK)
		}
	});
	if (answer.wait_for(std::chrono::seconds(10)) != std::future_status::ready) {
		std::fprintf(stderr, "FAIL: settled_unpinned deadlocked: the listing called its measure's hook under its lock\n");
		std::fflush(stderr);
		std::_Exit(1);   // the settler holds the lock forever: the pool cannot be destroyed
	}
	settler.join();
	CHECK_EQ(answer.get(), 1);
	CHECK_EQ(reentered, 0);   // its caller schedules it, unlocked
	CHECK_TRUE(m.owed.load());
	m.owe(false);   // what the caller's schedule may reach: the listing takes its lock again
	CHECK_EQ(reentered, 1);
	CHECK_FALSE(pool.settled_unpinned("/k"));   // unlisted by the hook
}

// A checkpoint reads its group's chore on the group's loop (its on_checkpoint hop) and takes no lock there. The
// journal host's open lock is held by a thread that waits on that loop (Groups::holds, delete_group, an index's open
// or drop): read under that lock, the loop would wait for the thread that waits for it, and every group of the node
// would stop (the e2e hang under ASan). A thread asks holds() without pause while checkpoints run, each joined with a
// timeout.
void test_a_checkpoint_takes_no_host_lock_on_the_loop() {
	namespace fs = std::filesystem;
	const std::string journal = "log_full_turn_hold_journal.db", path = "log_full_turn_hold_group.db";
	fs::remove_all(journal);
	fs::remove_all(path);
	fs::remove_all(path + ".replicas");
	{
		cluster::Groups journal_host(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(control_loop(), 8);
		pool.set_groups(journal_host);
		constexpr int flags = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;
		auto entry = pin_index(pool, path, flags);
		Shard shard = use_index(entry, flags);
		auto* group = shard.group();
		REQUIRE(group != nullptr);
		REQUIRE(static_cast<bool>(group->on_checkpoint));   // the endpoint's refresh: the checkpoint's chore hop
		const auto id = group->marker.group;

		std::atomic<bool> stop{false};
		std::atomic<std::size_t> asked{0};
		std::thread asker([&] {
			while (!stop.load()) {
				(void)journal_host.holds(id);   // the open lock, held across a wait on the group's loop
				asked.fetch_add(1);
			}
		});
		auto rounds = std::make_shared<std::promise<int>>();
		auto ended = rounds->get_future();
		std::thread checkpointer([&shard, group, rounds] {
			int done = 0;
			try {
				for (; done < 40; ++done) {
					engine::Document doc;
					doc.set_key("held" + std::to_string(done));
					doc.add_term(doc.field("f"), "body", 2);
					doc.set_data(std::string(1024, 'h'));
					engine::sync_wait(shard.add_document(std::move(doc)));
					engine::sync_wait(checkpoint(*group));
				}
			} catch (...) {
				done = -1 - done;
			}
			rounds->set_value(done);
		});
		if (ended.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
			std::fprintf(stderr, "FAIL: a checkpoint deadlocked with Groups::holds: the loop waited for the host's open lock\n");
			std::fflush(stderr);
			std::_Exit(1);   // the loop and the asker wait for each other forever
		}
		stop.store(true);
		checkpointer.join();
		asker.join();
		CHECK_EQ(ended.get(), 40);
		CHECK_GT(asked.load(), 0u);
		CHECK_EQ(group->log_entries(), 0u);   // each checkpoint cut what applied before it
	}
	fs::remove_all(journal);
	fs::remove_all(path);
	fs::remove_all(path + ".replicas");
}

}  // namespace

TEST_MAIN(test_an_unpinned_end_settles_the_listed_measure, test_the_listing_calls_nothing_under_its_lock,
	test_a_checkpoint_takes_no_host_lock_on_the_loop)
