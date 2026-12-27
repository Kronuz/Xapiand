# request-deadline review: design

Commit: 0bec7a579
Verdict: CHANGES
Date: 2026-12-27

Scope: the converge ruling of 2026-12-27 (quest file, Decisions), not the line-level code; a correctness reviewer
covers that in parallel. The ruling names one class and two things that end it: A6's required `cluster::WaitBound`
and A8's grep gate (tests/test_request_deadline_waits.py). A6's shape is sound. The gate is the right kind of
mechanism, but it does not yet do what the ruling relies on it for: twelve unbounded waits I added passed it, and
five waits already in src are outside its patterns. The remainders are named honestly in the ruling, but the
quest's state does not hold them: A3 and A4 read met, so nothing stops a landing without them.

## Evidence I relied on

- 261227-104121-df095d (A4, A8): the gate passes at this code. I reran it locally on the same tree: 116 matches,
  78 rows, 0 failures. Relied on only as "the table names every line the patterns match today".
- 261227-104118-e56583, fails without 261227-093053-17f57b (A6): a call naming no bound does not compile
  (tests/test_request_deadline.cc). Accepted for the shape of A6.
- The A3 jobs (N-h only; the journal marks N-g blocked) and A9's were not re-examined: outside this ruling.

## What I checked myself

Scripts under .scratch/xapiand/review-request-deadline-design/ (`slip.py ROOT OUT new|existing`): each case copies
src/ and the note, appends one wait in a function body, and runs the gate; SLIPPED means the gate passed a tree
holding that wait. Each run has a control the gate must catch (`co_await *probe_event`), and both controls were
caught.

- 261227-111858-01108e (a new file, src/probe_slip.cc): failed, as a probe that finds slips does. Seven of seven
  unbounded shapes SLIPPED:
  1. `co_await m.lock();`, async_mutex's unbounded form (task/sync.hh:340, `lock()` takes no token). The pattern
     `\.lock\([^)]` (test_request_deadline_waits.py:25) excludes it.
  2. `co_await state->done;`, an event awaited through a member. `co_await (done|wake)\b` (:24) matches only a bare
     name.
  3. `cv->wait(lk);`. `\.wait\(` (:26) needs a dot.
  4. `f.get();`, a future's wait. The note and the gate's comment claim future waits, but no pattern matches `.get()`.
  5. `co_await m.lock(` with its token on the next line. Matching is per line, and `[^)]` needs a character after
     the parenthesis.
  6. `co_await task::sleep_for(5 s, {})`, a fixed sleep. W4 does not list sleeps, but this is a fixed bound.
  7. `SingleFlight<...> probe_loads{};` then `probe_loads.run(...)`. FLIGHT (:34) finds only `name;` declarators.
- The same job lists four waits in src that the gate does not see:
  - src/database/shard.cc:943 `co_await joined->done;`, the commit flight's join, with no token. Its holder already
    holds the turn and does the local checkpoint (shard.cc:1005, shard_group.cc:889 "no peer is awaited"), so it is
    an exclusion the table must name, not an unbounded wait.
  - src/cluster/write_route.cc:507 and src/cluster/node.cc:681 `co_await pending->done;`, and write_route.cc:599
    and :602 `co_await state->done;`: RPC completions, bounded by the required `deadline` of `forward` and `ask`.
    They have no rows, so the table does not state their source of time.
- 261227-111859-ffb31d (existing files): failed. Five of five SLIPPED. A second wait on any line that contains an
  existing row's key passes, because a row names every matching line in its file (:77) and nothing counts them:
  - pool.cc `turn.lock(task::cancel_token{})`, a turn with an empty token;
  - index_delete.cc `co_await *wait`;
  - single_flight.h `co_await *wake`;
  - shard_group.cc `cv.wait(lk)`;
  - shard.cc `pool_->pin(key, task::cancel_token{})`.

  Today 78 rows cover 116 matches.
- A6, read by hand: there is no default on a cluster-wait API, and the compile test holds. Two APIs still make their
  own bound:
  - `WaitBound::rpc_entry(call)` (cluster/deadline.h:89-92) ignores its call: N-g, carried by
    consensus-incoming-deadline.
  - `part_of(request)` (server/search_views.cc:180-183) ignores its request and gives each part of a stream
    `now() + 8 s`. It is used at :2214, :2248, :2346 and :2355.

  Shutdown APIs default to `time_point::max()`: node.h:147, server.h:141, membership_root.h:226.
- The table (note "Every wait the gate matches"): every row has a source of time, so it is closure-first in shape.
  It is not closed:
  - Two rows say "open": cluster/server.cc's fixed 5 s on an HTTP control route, and membership_root.cc's
    `read_applied` with no token.
  - Fresh request_budget bounds: rpc_entry, and deadline_of at a forwarded request's serving node (N-g).
  - part_of's per-part budget.
  - `ShardMap::blocking`'s fixed 4 s grace past the deadline (shard_map.h:141, shard_map.cc:681).
- The carriers of the remainders: N-g has consensus-incoming-deadline. The two open rows have none outside this quest:
  cert-ca-replace's quest file names neither, and the journal (Blocked on) only lists their edits. `campaign status`
  shows A3 met (on N-h's jobs) and A4 met (on df095d, which passes with the open rows). "to land" waits only on A7,
  CI and the reviews.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | yes | gap | this branch | The gate's patterns miss wait shapes that W4 names, and its own comment claims future waits. These pass it: async_mutex `lock()` with no token, an event awaited through a member, `->wait(`, a future's `.get()`, a call split over two lines, a SingleFlight declared with an initializer, and a fixed sleep. Five waits in src have no row (shard.cc:943, write_route.cc:507/599/602, node.cc:681). The ruling's "a new unbounded wait cannot land" does not hold. | 261227-111858-01108e; tests/test_request_deadline_waits.py:22-37 | Widen the patterns. Find event names from `task::event` declarations, as FLIGHT does for SingleFlights. Match `co_await …lock()`, `->wait`, a future's `get()` and sleeps; join each statement's continuation lines; accept any SingleFlight declarator. Add rows for the five sites (shard.cc:943 as an exclusion: the turn holder's local checkpoint). Add a gate self-test that runs slip.py's cases and fails without the widened patterns. | the wait gate fails on every new wait | round 4 (the gate, 18911214c) |
| D2 | yes | gap | this branch | A row covers every matching line of its file that contains its key, with no count. A second wait on a line with an existing key passes, even with an empty token. | 261227-111859-ffb31d; tests/test_request_deadline_waits.py:76-81 | Make each row name its line count, or a key that must match exactly one line, and fail on a mismatch. Make it a case of the same self-test. | the wait gate fails on every new wait | round 4 (18911214c) |
| D3 | yes | gap | this branch | The ruling's remainders are not held by the quest's state. A3 reads met on N-h alone. A4 reads met although its gate passes with two `open:` rows: a fixed 5 s on an HTTP request path, and a `read_applied` with no token. Nothing in cert-ca-replace carries those rows, so the quest can land with A4's "no fixed or fresh bound on any request path" untrue. | `campaign status request-deadline` (A3, A4 met; to land: A7 only); note's table, open rows; journal, Blocked on; quests/cert-ca-replace.md has no such rows | Options: (a) the gate fails on an `open:` row (a self-test case), so A4 fails until the rows close and A3 N-g stays pending here; (b) `converge --split` N-g into a quest after consensus-incoming-deadline, and the two open rows into one that consumes cert-ca-replace's files, each with its criterion; (c) an owner decision in PLAN.md naming the carriers. | the remainders stated in the ruling are enforced | |
| N1 | no | nit | this branch | `part_of(request)` ignores its request and makes `now() + request_budget` for each part of a stream. It is a self-made bound by A6's letter, defensible by the stream's design (A9, lead 2026-12-24), but no decision states it for a part's server work. | search_views.cc:177-183 | Record the decision. Name it in A6's table as the one bound made by design, or drop the unused parameter. | A6 | |
| N2 | no | nit | main | `ShardMap::blocking` waits `until + late_answer` (4 s): a fixed grace past the request's bound. It is reached only when the home loop fails to answer. The row states it. | shard_map.h:141, shard_map.cc:681 | Keep, or bound the grace by the loop's own liveness. | fixed bound on a request path | |
| N3 | no | nit | main | Shutdown APIs default their deadline to `time_point::max()`. They are not on a request path, but A6's text says "no defaulted bound". | node.h:147, server.h:141, membership_root.h:226 | Note the scope in A6's section. | A6 | |
| N4 | no | nit | this branch | pool.cc `pin_request(key, false` (end_drop, pool.cc:1929) is labeled "exclusion", but its reason is "the intent's finisher, unrequested". W4's exclusions are bounded local CPU or I/O holders. | note, table row | Relabel it "not a request's". | exclusion list | |
| N5 | no | nit | this branch | The ruling counts 77 rows; the gate counts 78. | local gate run | none | | |
| N6 | no | nit | this branch | schemas_lru's `metadata_loads` and `foreign_loads` run the leader's load under the leader's request bound. Settings loads now run detached (W2, D208's shape). A joiner with a later deadline fails with the leader. The class holds (each joiner ends by its token), but one SingleFlight mechanism has two shapes. | note, table rows for schemas_lru.cc | Consider D208's detached shape there too. | one shape per mechanism | |

## Answers to the lead's questions

1. No. The gate matches the W4 families only in their most common spellings. Twelve slip cases passed it, and five
   waits in src are unmatched (D1). Its exclusions are rows, mostly bounded local CPU or I/O holders, each named;
   one is mislabeled (N4). Keys shared by several lines let a new wait in an existing file pass (D2).
2. Every row names its source of time. Rows with a fixed or fresh bound on a request path remain:
   - the open 5 s control route;
   - rpc_entry and deadline_of at a forwarded serving node (N-g);
   - part_of (N1);
   - late_answer (N2).
3. A6's required bound is sound: no default on cluster-wait APIs, and a compile test. rpc_entry (N-g) and part_of
   (N1) still make their own deadline.
4. In text, yes: the ruling names its remainders. In state, no: A3 and A4 read met, and the open rows have no
   carrier (D3). "Ended by design" becomes true once D1 and D2 make the gate fail on every new wait and D3 makes
   the remainders block landing or move to carriers.

## Not run

- No build or cluster run. The waits D1 found are classified from code: shard.cc:943's holder is a local checkpoint
  (shard_group.cc:889), and the RPC completions are bounded by their required deadline arguments. A correctness
  probe could confirm that the commit join never outlasts the turn holder's checkpoint.
- The correctness of each row's stated source of time: the correctness lens.
