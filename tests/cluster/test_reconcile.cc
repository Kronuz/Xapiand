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

// D8's reconcile (src/cluster/reconcile.h), T9a of docs/design/shard-group-host/reconcile.md:
//   table     each row of D8's table, a live replica and a tombstone, with each answer
//   unknown   every replica, record and leave set with an unknown answer does nothing
//   evidence  every input: a replica is deleted, left or closed only on what the answer read
//   xapiand_cluster_test_reconcile [case]

#include "cluster/reconcile.h"
#include "test_harness.h"

#include <cstring>  // for std::strcmp
#include <vector>   // for std::vector

namespace {

using namespace cluster::reconcile;

constexpr std::uint64_t self = 7, other = 8, G = 42, H = 43, m = 3;

const Replica live{G, m, true};
const Replica tomb{G, m, false};

Record unread() { return {}; }
Record absent() { return {Record::State::absent, {}}; }
Record names(std::vector<std::uint64_t> nodes, std::uint64_t group = G) {
	return {Record::State::present, {{H + 1, {self}}, {group, std::move(nodes)}}};
}
Answer known(std::vector<Leave> leaves = {}) { return {true, 100, std::move(leaves)}; }
Leave dropped(std::uint64_t group = G) { return {group, Leave::Kind::dropped, 0}; }
Leave removed(std::uint64_t member, std::uint64_t group = G) { return {group, Leave::Kind::removed, member}; }

#define CHECK_ACT(r, record, a, want) \
	do { \
		const auto got_ = decide(r, self, record, a); \
		if (got_ != want) \
			std::fprintf(stderr, "  %s: %s, want %s\n", #r " " #record " " #a, name(got_), name(want)); \
		CHECK(got_ == want); \
	} while (0)

void test_table() {
	// any marker, unknown: nothing.
	CHECK_ACT(live, names({self}), Answer{}, Act::nothing);
	CHECK_ACT(tomb, absent(), Answer{}, Act::nothing);
	// live (G, m), a pending leave drops G: leaves (a record still naming it is older than the row).
	CHECK_ACT(live, absent(), known({dropped()}), Act::leave);
	CHECK_ACT(live, names({self}), known({dropped()}), Act::leave);
	CHECK_ACT(live, unread(), known({dropped()}), Act::leave);
	// live, a record names G and this node: keeps.
	CHECK_ACT(live, names({other, self}), known(), Act::keep);
	CHECK_ACT(live, names({self}), known({dropped(H)}), Act::keep);  // another group's row
	// live, a record names G without this node, or a pending leave removes m: asks the group's leader.
	CHECK_ACT(live, names({other}), known(), Act::ask);
	CHECK_ACT(live, names({self}), known({removed(m)}), Act::ask);
	CHECK_ACT(live, unread(), known({removed(m)}), Act::ask);
	// a removal of an older member incarnation is not this replica's.
	CHECK_ACT(live, names({self}), known({removed(m - 1)}), Act::keep);
	// live, no record names G: unclaimed, at start (the record read); an epoch move reads none: nothing.
	CHECK_ACT(live, absent(), known(), Act::unclaimed);
	CHECK_ACT(live, names({self}, H + 2), known(), Act::unclaimed);  // the path reused by another group
	CHECK_ACT(live, unread(), known(), Act::nothing);
	CHECK_ACT(live, unread(), known({removed(m - 1)}), Act::nothing);
	// tombstone, an answer: finishes and acks; removed once neither a record nor a pending leave names it.
	CHECK_ACT(tomb, absent(), known({dropped()}), Act::finish);
	CHECK_ACT(tomb, absent(), known({removed(m)}), Act::finish);
	CHECK_ACT(tomb, names({self}), known(), Act::finish);       // a tombstone before the root's commit (T9)
	CHECK_ACT(tomb, names({other}), known(), Act::finish);
	CHECK_ACT(tomb, unread(), known(), Act::finish);            // an epoch move cannot tell
	CHECK_ACT(tomb, absent(), known(), Act::remove);
	CHECK_ACT(tomb, names({self}, H + 2), known({dropped(H)}), Act::remove);
}

// Every replica, record and leave set the sweep runs: both markers, two member incarnations, the
// record unread, absent, naming G with and without this node, or naming another group, and every
// subset of four leave rows (G dropped, m removed, an older m removed, another group dropped).
template <class F> void sweep(F f) {
	const std::vector<Record> records{unread(), absent(), names({self}), names({other}), names({self}, H + 2)};
	const std::vector<Leave> rows{dropped(), removed(m), removed(m - 1), dropped(H)};
	for (bool is_live : {true, false}) {
		const Replica r{G, m, is_live};
		for (const auto& record : records) {
			for (unsigned set = 0; set != 1u << rows.size(); ++set) {
				std::vector<Leave> leaves;
				for (std::size_t i = 0; i != rows.size(); ++i)
					if (set & (1u << i))
						leaves.push_back(rows[i]);
				f(r, record, leaves);
			}
		}
	}
}

void test_unknown() {
	int n = 0;
	sweep([&](const Replica& r, const Record& record, const std::vector<Leave>& leaves) {
		// What an unknown read may carry, in a reader that folds it into absent: nothing is done.
		CHECK(decide(r, self, record, Answer{false, 0, leaves}) == Act::nothing);
		++n;
	});
	CHECK_EQ(n, 160);
}

void test_evidence() {
	sweep([&](const Replica& r, const Record& record, const std::vector<Leave>& leaves) {
		const auto act = decide(r, self, record, Answer{true, 100, leaves});
		bool g_dropped = false, m_removed = false;
		for (const auto& l : leaves) {
			g_dropped = g_dropped || (l.group == G && l.kind == Leave::Kind::dropped);
			m_removed = m_removed || (l.group == G && l.kind == Leave::Kind::removed && l.member == m);
		}
		bool g_named = false, here = false;
		for (const auto& s : record.shards) {
			if (s.group == G) {
				g_named = true;
				for (auto n : s.nodes)
					here = here || n == self;
			}
		}
		const bool read = record.state != Record::State::unread;
		// A tombstone goes only when the answer read its record and nothing names its group.
		CHECK(act != Act::remove || (!r.live && read && !g_named && !g_dropped && !m_removed));
		CHECK(r.live || act == Act::finish || act == Act::remove);
		// A live replica leaves only on its group's drop, and is closed unclaimed only when its record was read naming none.
		CHECK(act != Act::leave || (r.live && g_dropped));
		CHECK(act != Act::unclaimed || (r.live && read && !g_named && !g_dropped && !m_removed));
		CHECK(act != Act::keep || (r.live && here && !g_dropped && !m_removed));
		// An epoch move's scan (no record read) deletes, keeps and unclaims nothing live by itself.
		CHECK(read || !r.live || act == Act::nothing || act == Act::leave || act == Act::ask);
	});
}

}  // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"table", test_table}, {"unknown", test_unknown}, {"evidence", test_evidence}};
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
