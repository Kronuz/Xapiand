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

// Membership's admission rule and keepalive table (src/cluster/membership_*.h):
//   admission  M7's three steps: first start, refresh, crashes between steps, backups, a copy
//              that ran, a record that lags (F17), the largest number
//   histories  4,000 random histories of starts, refreshes, kills and copies (the model's
//              explore()): no directory is admitted after another confirmed since they diverged,
//              and the last to confirm is never locked out
//   cold       a root voter's answer against its own copy while the root has no leader
//   liveness   up, suspect at 1 s, down at 1.5 s, logged once each; a new leader counts from its
//              election; a restart is a new boot
//   duplicate  another boot is refused within 2 s of the admitted one's last keepalive
//   hello      a transport hello's boot at the root leader and at a member: a hot copy, a
//              restart past the window, an admission replaced (C1), a member behind the hello's
//   gate       M7's root gate holds the last hello per peer, in every order of two hellos
//   retry      `duplicate` answers before admission end the boot 2.5 s after one leader window's first
//   xapiand_cluster_test_membership [case]

#include "cluster/membership_admission.h"
#include "cluster/membership_liveness.h"
#include "test_harness.h"

#include <array>    // for std::array
#include <cstring>  // for std::strcmp
#include <limits>   // for std::numeric_limits
#include <map>      // for std::map
#include <optional> // for std::optional
#include <random>   // for std::mt19937_64
#include <vector>   // for std::vector

namespace {

using namespace cluster::membership;
using std::chrono::milliseconds;
constexpr std::uint64_t original_boot = 11;

// The three steps for a boot whose directory holds `disk`; `crash` stops after the offer's commit
// (1) or after the node saved it (2). Returns the last answer.
AdmitAnswer steps(AdmissionRecord& node, std::uint64_t& next, std::uint64_t boot, std::uint64_t& disk, int crash = 0) {
	auto a = admit(node, next, boot, disk);
	if (a.outcome != Admission::offer || crash == 1) {
		return a;
	}
	disk = a.number;
	if (crash == 2) {
		return a;
	}
	return admit(node, next, boot, disk);
}

void test_admission() {
	AdmissionRecord node;
	std::uint64_t next = 1, disk = 0;

	// First start: an offer, then the record with the boot.
	auto a = admit(node, next, 11, disk);
	CHECK(a == (AdmitAnswer{Admission::offer, 1}));
	CHECK(node.offered == 1 && node.offer_boot == 11 && node.record == 0);
	disk = a.number;
	CHECK(admit(node, next, 11, disk) == (AdmitAnswer{Admission::admitted, 1}));
	CHECK(node == (AdmissionRecord{1, 0, 0, 11}));

	// The hourly refresh by the running boot.
	CHECK(steps(node, next, 11, disk).outcome == Admission::admitted);
	CHECK(node.record == 2 && disk == 2 && node.boot == 11);

	// A crash after the offer's commit, before the save: the next boot starts over.
	CHECK(steps(node, next, 12, disk, 1).outcome == Admission::offer);
	CHECK(disk == 2);
	CHECK(steps(node, next, 13, disk).outcome == Admission::admitted);
	CHECK(node.boot == 13 && node.record == disk);

	// A crash after the save: the offer is the dead boot's, so the next boot gets a fresh one.
	CHECK(steps(node, next, 14, disk, 2).outcome == Admission::offer);
	const auto saved = disk;
	CHECK(node.offered == saved && node.record < saved);
	a = admit(node, next, 15, disk);
	CHECK(a.outcome == Admission::offer && a.number > saved);
	disk = a.number;
	CHECK(admit(node, next, 15, disk).outcome == Admission::admitted);

	// A backup older than one refresh is stale, on every restart, and changes nothing.
	auto backup = node.record;
	CHECK(steps(node, next, 15, disk).outcome == Admission::admitted);
	const auto before = node;
	for (std::uint64_t boot = 100; boot < 200; ++boot) {
		auto n = backup;
		CHECK(steps(node, next, boot, n) == (AdmitAnswer{Admission::stale, 0}));
	}
	CHECK(node == before);

	// A cold copy that ran makes its original stale.
	auto copy = disk;
	CHECK(steps(node, next, 300, copy).outcome == Admission::admitted);
	CHECK(steps(node, next, 301, disk).outcome == Admission::stale);

	// A record that lags the node (a root salvage lost its refresh, F17): re-admitted.
	AdmissionRecord lagging{5, 0, 0, 0};
	std::uint64_t next2 = 6, ahead = 9;
	CHECK(steps(lagging, next2, 400, ahead).outcome == Admission::admitted);
	CHECK(lagging.record == ahead && ahead > 9 && next2 > ahead);

	// The largest number has no offer above it.
	std::uint64_t top = std::numeric_limits<std::uint64_t>::max();
	CHECK(admit(lagging, next2, 401, top).outcome == Admission::stale);

	// Only the boot an offer was made to confirms it: a copy of a saved offer gets its own.
	AdmissionRecord race;
	std::uint64_t next3 = 1, d1 = 0;
	d1 = admit(race, next3, 1, d1).number;  // boot 1 saved its offer, then its directory was copied
	auto d2 = d1;
	a = admit(race, next3, 2, d2);
	CHECK(a.outcome == Admission::offer && a.number > d1 && race.offer_boot == 2);
	d2 = a.number;
	CHECK(admit(race, next3, 2, d2).outcome == Admission::admitted);
	CHECK(admit(race, next3, 1, d1).outcome == Admission::stale);
}

// The model's History (m7_admission.py): one identity's directories under one root.
struct History {
	AdmissionRecord root;
	std::uint64_t next = 1;
	std::vector<std::uint64_t> n{0};
	std::vector<std::map<std::size_t, int>> div{{}};  // divergence time from each other directory
	std::vector<int> last{-1};                         // time of each directory's last confirm
	int violations = 0;

	bool run(std::size_t i, std::uint64_t boot, int crash, int clock) {
		if (steps(root, next, boot, n[i], crash).outcome != Admission::admitted || crash) {
			return false;
		}
		for (std::size_t j = 0; j < n.size(); ++j) {
			const auto d = div[i].find(j);
			if (j != i && last[j] > (d == div[i].end() ? -1 : d->second)) {
				++violations;
			}
		}
		last[i] = clock;
		return true;
	}

	void copy(std::size_t s, int clock) {
		const auto c = n.size();
		n.push_back(n[s]);
		div.push_back(div[s]);
		last.push_back(-1);
		for (std::size_t j = 0; j < c; ++j) {
			const auto d = div[j].find(s);
			div[j][c] = j == s ? clock : (d == div[j].end() ? -1 : d->second);
		}
		div[c][s] = clock;
	}
};

void test_histories() {
	std::mt19937_64 rng(20261121);
	std::uniform_real_distribution<double> event(0, 1);
	int violations = 0, lockouts = 0;
	for (int trial = 0; trial < 4000; ++trial) {
		History h;
		bool holding = false;
		std::size_t held = 0;
		std::uint64_t held_boot = 0;
		for (int clock = 0; clock < 40; ++clock) {
			const double e = event(rng);
			const int crash = std::array{0, 0, 1, 2}[rng() % 4];
			if (clock == 0 || e < 0.3) {
				const auto i = std::size_t(rng() % h.n.size());
				const auto boot = (rng() >> 2) + 1;
				if (!holding && h.run(i, boot, crash, clock)) {
					holding = true, held = i, held_boot = boot;
				}
			} else if (e < 0.5) {
				if (holding && !h.run(held, held_boot, crash, clock)) {
					holding = false;  // killed mid-refresh, or refused
				}
			} else if (e < 0.65) {
				holding = false;
			} else {
				h.copy(std::size_t(rng() % h.n.size()), clock);
			}
		}
		std::size_t newest = 0;
		for (std::size_t j = 1; j < h.n.size(); ++j) {
			newest = h.last[j] > h.last[newest] ? j : newest;
		}
		lockouts += !h.run(newest, (rng() >> 2) + 1, 0, 40);
		violations += h.violations;
	}
	std::printf("  violations %d, lockouts %d over 4000 histories\n", violations, lockouts);
	CHECK_OP(violations, ==, 0);
	CHECK_OP(lockouts, ==, 0);
}

void test_cold() {
	const AdmissionRecord copy{4, 6, 77, 0};
	CHECK(cold_check(copy, 3) == ColdAnswer::stale);
	CHECK(cold_check(copy, 4) == ColdAnswer::accepted);
	CHECK(cold_check(copy, 6) == ColdAnswer::accepted);
	CHECK(cold_check(copy, 5) == ColdAnswer::wait);  // above the record: the copy may lag
	CHECK(cold_check(copy, 9) == ColdAnswer::wait);
	CHECK(cold_check(AdmissionRecord{4, 0, 0, 0}, 0) == ColdAnswer::stale);
}

void test_liveness() {
	const auto t0 = Clock::time_point{} + std::chrono::hours(1);
	LivenessTable table(t0);
	table.expect(1, 11, t0);
	table.expect(2, 22, t0);
	CHECK(table.sweep(t0 + milliseconds(999)).empty());

	// Node 1 keeps its keepalives; node 2 dies at the election.
	for (int ms = 500; ms <= 3000; ms += 500) {
		CHECK(!table.heard(1, 11, t0 + milliseconds(ms)));
	}
	auto s = table.sweep(t0 + milliseconds(1000));
	CHECK(s.size() == 1 && s[0] == (Transition{2, Liveness::up, Liveness::suspect}));
	CHECK(table.sweep(t0 + milliseconds(1250)).empty());  // logged once
	s = table.sweep(t0 + milliseconds(1500));
	CHECK(s.size() == 1 && s[0] == (Transition{2, Liveness::suspect, Liveness::down}));
	CHECK(table.state(2) == Liveness::down && table.state(1) == Liveness::up);
	CHECK(table.sweep(t0 + milliseconds(1750)).empty());

	// A sweep late by more than an interval reports up to down in one step.
	table.expect(3, 33, t0 + milliseconds(1750));
	s = table.sweep(t0 + milliseconds(3500));
	CHECK(s.size() == 1 && s[0] == (Transition{3, Liveness::up, Liveness::down}));

	// Node 2 restarts: a new boot comes back up; a further keepalive logs nothing.
	auto up = table.heard(2, 222, t0 + milliseconds(4000));
	CHECK(up && *up == (Transition{2, Liveness::down, Liveness::up}));
	CHECK(!table.heard(2, 222, t0 + milliseconds(4500)));

	// An untracked node is down until heard; its first keepalive logs `up`.
	CHECK(table.state(9) == Liveness::down);
	up = table.heard(9, 99, t0 + milliseconds(4500));
	CHECK(up && *up == (Transition{9, Liveness::down, Liveness::up}));
	table.forget(9);
	CHECK(table.state(9) == Liveness::down && table.size() == 3);

	// With 250 ms sweeps, a node killed right after a keepalive is logged down within 2 s.
	LivenessTable t2(t0);
	t2.expect(5, 55, t0);
	const auto killed = t0 + milliseconds(500);
	t2.heard(5, 55, killed);
	auto when = killed;
	while (t2.state(5) != Liveness::down) {
		when += milliseconds(250);
		t2.sweep(when);
	}
	CHECK(when - killed <= std::chrono::seconds(2));
}

void test_duplicate() {
	const auto t0 = Clock::time_point{} + std::chrono::hours(1);
	LivenessTable table(t0);
	// A boot this leader never heard counts from its election.
	CHECK(table.duplicate(1, 11, 12, t0 + milliseconds(1999)));
	CHECK(!table.duplicate(1, 11, 12, t0 + milliseconds(2000)));
	CHECK(!table.duplicate(1, 11, 11, t0));  // the admitted boot itself
	CHECK(!table.duplicate(1, 0, 12, t0));   // no admitted boot: a clean stop

	// A hot copy beside a running original is refused while the original is heard.
	table.expect(1, 11, t0);
	for (int ms = 0; ms <= 10000; ms += 500) {
		table.heard(1, 11, t0 + milliseconds(ms));
		CHECK(table.duplicate(1, 11, 12, t0 + milliseconds(ms + 250)));
	}
	// The original dies at 10 s: its successor is admitted from 12 s.
	CHECK(table.duplicate(1, 11, 13, t0 + milliseconds(11999)));
	CHECK(!table.duplicate(1, 11, 13, t0 + milliseconds(12000)));

	// The table heard another boot than the directory's admitted one: count from the election.
	LivenessTable t2(t0);
	t2.heard(1, 99, t0 + milliseconds(5000));
	CHECK(!t2.duplicate(1, 11, 12, t0 + milliseconds(5000)));
}

void test_hello() {
	const std::uint64_t original = 11, copy = 12;
	const auto at_leader = [](Hello h, std::uint64_t admitted, bool heard) { return check_hello(h, admitted, true, heard, 9); };
	const auto at_member = [](Hello h, std::uint64_t admitted, std::uint64_t version) { return check_hello(h, admitted, false, false, version); };
	// The root leader: the admitted boot, none recorded, or a hello without a boot pass.
	CHECK(at_leader({original, 0}, original, true) == BootCheck::admitted);
	CHECK(at_leader({original, 5}, original, true) == BootCheck::admitted);
	CHECK(at_leader({copy, 0}, 0, false) == BootCheck::admitted);
	CHECK(at_leader({0, 0}, original, true) == BootCheck::admitted);
	// A hot copy while the original is heard; the same boot presents once the window closed.
	CHECK(at_leader({copy, 0}, original, true) == BootCheck::duplicate);
	CHECK(at_leader({copy, 0}, original, false) == BootCheck::admitted);
	// C1: a boot claiming an admission the record replaced, heard or not.
	CHECK(at_leader({original, 5}, copy, false) == BootCheck::duplicate);
	CHECK(at_leader({original, 5}, copy, true) == BootCheck::duplicate);

	// A member: unadmitted hellos pass (they find the leader through it); an admitted one is checked
	// against the directory it holds, and passes when its version is newer (a newcomer's dial).
	CHECK(at_member({copy, 0}, original, 9) == BootCheck::admitted);
	CHECK(at_member({original, 5}, original, 9) == BootCheck::admitted);
	CHECK(at_member({original, 9}, original, 9) == BootCheck::admitted);
	CHECK(at_member({original, 5}, copy, 9) == BootCheck::duplicate);
	CHECK(at_member({original, 9}, copy, 9) == BootCheck::duplicate);
	CHECK(at_member({copy, 10}, original, 9) == BootCheck::admitted);  // newer: fetched, the leader decides
	CHECK(at_member({copy, 5}, 0, 9) == BootCheck::admitted);
	CHECK(std::uint32_t(BootCheck::admitted) == 0 && std::uint32_t(BootCheck::duplicate) == 1);
}

// The root gate holds the last hello per peer (consensus c4d1833: the last check_boot call per peer
// names the boot that links): each sequence of hellos leaves the gate as its last one says, whatever
// came before, and only moves report a state.
void test_gate() {
	const std::uint64_t peer = 2, admitted = 11, copy = 12, accepted = 13;
	RootGate gate;
	CHECK(!gate.passes(peer));
	CHECK(gate.hello(peer, admitted, admitted) == RootGate::Moved{true});
	CHECK(gate.hello(peer, copy, admitted) == RootGate::Moved{false});   // a copy dialed last: closed
	CHECK(!gate.passes(peer));
	CHECK(gate.hello(peer, admitted, admitted) == RootGate::Moved{true});  // the admitted boot again, last
	CHECK(gate.passes(peer));
	CHECK(gate.hello(peer, admitted, admitted) == std::nullopt);            // no move, no report
	// Every order of two calls ends as the last.
	for (const auto first : {admitted, copy, accepted, std::uint64_t(0)}) {
		for (const auto last : {admitted, copy, accepted, std::uint64_t(0)}) {
			RootGate g;
			g.cold(peer, accepted, admitted);
			g.hello(peer, first, admitted);
			g.hello(peer, last, admitted);
			CHECK(g.passes(peer) == (last == admitted || last == accepted));
		}
	}
	// A cold acceptance opens the boot the last hello named; a directory that admits it keeps it open
	// after the cold answer names another boot.
	RootGate c;
	CHECK(c.hello(peer, accepted, 0) == std::nullopt);
	CHECK(c.cold(peer, accepted, 0) == RootGate::Moved{true});
	CHECK(c.cold(peer, copy, 0) == RootGate::Moved{false});
	CHECK(c.admitted(peer, accepted) == RootGate::Moved{true});
	CHECK(c.admitted(peer, admitted) == RootGate::Moved{false});
	CHECK(c.peers() == std::vector<std::uint64_t>{peer});
	CHECK(!c.passes(3) && c.hello(3, 0, 0) == std::nullopt);  // no boot never passes
}

// A root leader's elections, each with its own liveness table, as a boot of node 2 asks node 1.
struct Election {
	Clock::time_point at;
	std::uint64_t number;
};

struct Asked {
	bool refused = false;     // the clock ended the boot; else the leader no longer answered `duplicate`
	Clock::time_point at;     // the answer that refused it, or the first that was not `duplicate`
	Clock::time_point since;  // the clock's start at that answer
};

// The boot (22) asks every 100 ms from t0: its hellos are refused (no election named) up to `hellos`,
// then nothing reaches the leader until `asks`, its first keepalive answer, which names the election.
// The original boot keepalives every 500 ms when `live`, else it was last heard at `last`.
std::optional<Asked> ask(const std::vector<Election>& elections, bool live, Clock::time_point last,
						 Clock::time_point t0, Clock::time_point hellos, Clock::time_point asks) {
	const auto retry = milliseconds(2500);
	std::vector<LivenessTable> tables;
	for (const auto& e : elections) {
		tables.emplace_back(e.at);
		tables.back().expect(2, original_boot, e.at);
		if (!live && last >= e.at) {
			tables.back().heard(2, original_boot, last);
		}
	}
	DuplicateClock clock;
	for (auto now = t0; now < t0 + std::chrono::seconds(10); now += milliseconds(100)) {
		std::size_t e = 0;
		while (e + 1 < elections.size() && elections[e + 1].at <= now) {
			++e;
		}
		if (live && (now - t0) % milliseconds(500) == Clock::duration::zero()) {
			tables[e].heard(2, original_boot, now);
		}
		if (now > hellos && now < asks) {
			continue;
		}
		if (!tables[e].duplicate(2, original_boot, 22, now)) {
			return Asked{false, now, clock.since.value_or(now)};
		}
		if (clock.ends(1, now <= hellos ? 0 : elections[e].number, now, retry)) {
			return Asked{true, now, *clock.since};
		}
	}
	return std::nullopt;
}

void test_retry() {
	const auto t0 = Clock::time_point{} + std::chrono::hours(1);
	const auto retry = milliseconds(2500);
	DuplicateClock clock;
	CHECK(!clock.ends(1, 0, t0, retry));  // a hello's refusal by the leader, node 1: a provisional start
	CHECK(clock.since == t0 && clock.window == 0);
	CHECK(!clock.ends(1, 0, t0 + milliseconds(900), retry));
	CHECK(clock.since == t0);
	CHECK(!clock.ends(1, 7, t0 + milliseconds(1000), retry));  // its keepalive answer names its election: a new start
	CHECK(clock.since == t0 + milliseconds(1000) && clock.window == 7);
	CHECK(!clock.ends(1, 0, t0 + milliseconds(3499), retry));  // a later hello's refusal keeps the named start
	CHECK(!clock.ends(1, 7, t0 + milliseconds(3499), retry));
	CHECK(clock.since == t0 + milliseconds(1000));  // later answers of the same window keep the first
	CHECK(clock.ends(1, 7, t0 + milliseconds(3500), retry));
	const auto ms = [&](int n) { return t0 + milliseconds(n); };
	// A supervisor's restart, the original last heard at -0.2 s by node 1 in election 7. Its hellos
	// are refused to 0.7 s; node 1 loses the root under load and is elected again (election 8) at
	// 2.6 s, whose window for the old boot runs to 4.6 s; its first keepalive answer comes at 2.8 s.
	// The provisional start at 0 s ends nothing: the boot is answered an offer at 4.6 s.
	const std::vector<Election> e7{{t0 - std::chrono::seconds(10), 7}};
	const std::vector<Election> e78{{t0 - std::chrono::seconds(10), 7}, {ms(2600), 8}};
	auto a = ask(e78, false, ms(-200), t0, ms(700), ms(2800));
	CHECK(a && !a->refused && a->at == ms(4600) && a->since == ms(2800));
	// Its answers name election 7 from 1 s, and node 1 is elected again at 1.5 s: the window to 3.5 s.
	const std::vector<Election> e78early{{t0 - std::chrono::seconds(10), 7}, {ms(1500), 8}};
	a = ask(e78early, false, ms(-200), t0, ms(300), ms(1000));
	CHECK(a && !a->refused && a->at == ms(3500) && a->since == ms(1500));
	// A hot copy of a running original is refused 2.5 s after the first answer of the election it
	// ends in: its first keepalive answer at 0.3 s, or election 8's first at 1.5 s; a copy whose
	// hellos only are refused, 2.5 s after the first.
	a = ask(e7, true, t0, t0, t0, ms(300));
	CHECK(a && a->refused && a->at == ms(2800) && a->since == ms(300));
	a = ask(e78early, true, t0, t0, t0, ms(300));
	CHECK(a && a->refused && a->at == ms(4000) && a->since == ms(1500));
	a = ask(e7, true, t0, t0, ms(9000), ms(9000));
	CHECK(a && a->refused && a->at == ms(2500) && a->since == t0);
	// A leader elected after the clock started answers from a window of its own: node 3's at 1.9 s
	// (whose window runs to 3.9 s), or node 1 elected again (election 8) at 1.9 s. The restart is
	// refused only 2.5 s after that window's first answer, past its 2 s.
	for (const auto [by, election] : {std::pair<std::uint64_t, std::uint64_t>{3, 9}, {1, 8}}) {
		DuplicateClock moved;
		CHECK(!moved.ends(1, 7, t0, retry));
		CHECK(!moved.ends(by, election, t0 + milliseconds(1900), retry));
		CHECK(!moved.ends(by, election, t0 + milliseconds(2500), retry));
		CHECK(!moved.ends(by, 0, t0 + milliseconds(4399), retry));
		CHECK(moved.ends(by, election, t0 + milliseconds(4400), retry));
	}
	clock.reset();  // an offer
	CHECK(!clock.ends(3, 9, t0 + milliseconds(5000), retry) && clock.since == t0 + milliseconds(5000));
	// The window a supervisor's restart waits out: the original's last keepalive at or before the
	// first refusal, its window 2 s from it, so the retry outlasts it by 0.5 s.
	LivenessTable table(t0 - std::chrono::hours(1));
	table.expect(2, original_boot, t0);
	table.heard(2, original_boot, t0);
	DuplicateClock first;
	auto now = t0;
	bool ended = false;
	for (; table.duplicate(2, original_boot, 99, now); now += milliseconds(100)) {
		ended = ended || first.ends(1, 7, now, retry);
	}
	CHECK(!ended);
	CHECK(now == t0 + milliseconds(2000));
}

} // namespace

int main(int argc, char** argv) {
	struct Case {
		const char* name;
		void (*run)();
	};
	const Case cases[] = {{"admission", test_admission}, {"histories", test_histories}, {"cold", test_cold},
	                      {"liveness", test_liveness}, {"duplicate", test_duplicate},
	                      {"hello", test_hello}, {"gate", test_gate}, {"retry", test_retry}};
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
