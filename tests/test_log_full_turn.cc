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

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <memory>
#include <thread>
#include <vector>

#include "database/pool.h"
#include "database/shard_group.h"   // for LogMeasure
#include "pool_support.h"           // for control_loop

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

}  // namespace

TEST_MAIN(test_an_unpinned_end_settles_the_listed_measure, test_the_listing_calls_nothing_under_its_lock)
