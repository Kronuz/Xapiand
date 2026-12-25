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
// close was refused owes its checkpoint again on the debounce, and settles nothing once the group is unlisted.

#include "test_harness.h"

#include <cstddef>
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

// Listed and past half: the unpinned end is a failed attempt, owed again on the debounce. Unlisted, or another key:
// nothing settles. A reopen's measure listed at the key replaces the old one, whose unlisting then leaves it.
void test_an_unpinned_end_settles_the_listed_measure() {
	DatabasePool pool(control_loop(), 8);
	LogMeasure m(1000);
	Owes om;
	om.watch(m);
	m.counted(600);   // past half: owed at once
	REQUIRE_EQ(om.calls.size(), 1u);
	CHECK_TRUE(om.calls[0]);

	pool.settled_unpinned("/k");   // nothing listed yet
	CHECK_EQ(om.calls.size(), 1u);
	CHECK_TRUE(m.owed.load());

	pool.measure_open("/k", m);
	pool.settled_unpinned("/other");
	CHECK_EQ(om.calls.size(), 1u);
	pool.settled_unpinned("/k");   // a slot closing whose close is refused: the group is listed
	REQUIRE_EQ(om.calls.size(), 2u);
	CHECK_FALSE(om.calls[1]);   // on the debounce
	CHECK_TRUE(m.owed.load());

	m.cut(m.applied_bytes.load(), m.applied_entries.load());
	pool.settled_unpinned("/k");   // under half: the attempt clears `owed` and owes nothing
	CHECK_EQ(om.calls.size(), 2u);
	CHECK_FALSE(m.owed.load());

	LogMeasure n(1000);   // the key's next open
	Owes on;
	on.watch(n);
	n.counted(600);
	REQUIRE_EQ(on.calls.size(), 1u);
	pool.measure_open("/k", n);
	pool.measure_closed("/k", m);   // the old group's late unlisting leaves the new one listed
	pool.settled_unpinned("/k");
	REQUIRE_EQ(on.calls.size(), 2u);
	CHECK_FALSE(on.calls[1]);
	CHECK_EQ(om.calls.size(), 2u);

	pool.measure_closed("/k", n);   // the close began: its checkpoints cover what applied, the next open recounts
	pool.settled_unpinned("/k");
	CHECK_EQ(on.calls.size(), 2u);
	CHECK_TRUE(n.owed.load());   // the unlisted measure is the closing group's, never settled again
}

}  // namespace

TEST_MAIN(test_an_unpinned_end_settles_the_listed_measure)
