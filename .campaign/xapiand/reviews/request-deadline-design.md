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

## Re-check (fix round, Xapiand:119abc032)

Commit: 119abc032
Verdict: CHANGES
Date: 2026-12-27

Scope: `git diff 0bec7a579 119abc032` (the head 3bfa98c5d differs only in the journal), D1-D3 and N1-N6, the gate
and its self-test, and the A6 shape of the commit join and the proposal token.

### Evidence I relied on

- 261227-115202-1af678 (self-test passes) and 261227-115205-7ae2c2 (gate-old fails it): the self-test's 13 cases
  and 3 RPC completions are caught by this gate and not by round 5's.
- 261227-115206-de17e5: the gate at this code fails exactly on the two `open:` rows.
- `campaign status request-deadline`: A3 and A4 pending, A8 met; "to land" lists A4's failed gate job.

### What I checked myself

- slip.py (round 1) cannot run against this gate: its baseline now fails (the open rows), so every case would read
  CAUGHT, and `matches()` takes a dict of files. slip2.py (same directory) supersedes it: it runs the gate's
  `check()` in memory, like the self-test, and counts a case as caught only when it adds a failure the tree lacks.
  It holds round 1's 12 cases and 2 controls, and 15 new ones.
- 261227-142412-49aa90 (slip2.py at 119abc032): failed, as a probe that finds slips does. Baseline 156 matches,
  113 rows, 2 failures (the open rows). The 12 round-1 cases are all CAUGHT, both controls too, and so is a seventh
  `loop->driver().state(` on a ×6 row. These SLIPPED:
  1. Two of four waits inserted inside an existing matched statement's lambda argument:
     groups.cc:380 (`t.on_node_gone(l->index, [this, l](NodeId node) {`) and membership_root.cc:745
     (`co_await group->read_applied([this](index_type& ix) {`). `statements()` (test_request_deadline_waits.py:79-99)
     joins lines while a parenthesis is open, up to 8 lines, so a lambda body passed as an argument becomes part of
     the outer statement. `check()` (:139-158) counts one wait per statement, so a second wait inside it adds
     nothing. The other two cases sat under an `if (...) {` line, where depth is 0 at the brace, and were caught.
  2. `cluster::unrequested` named by a request handler (search_views.cc, a `resolve_index_endpoints` call): a fresh
     30 s per wait (deadline.h:86) on a request path. No pattern matches `unrequested`. The table's only row for it,
     deadline.h `now() + budget_`, claims "work no request waits on", and nothing checks that claim at a call site.
  3. An asio timer armed with a fixed 5 s (`std::make_shared<asio::steady_timer>(io, 5 s)` then `async_wait`).
     This is src's own callback sleep on a request path (shard_map.cc:417 and :996, ShardMap's retry backoff), and
     the gate's comment claims sleeps.
  4. Spelling variants of claimed shapes:
     - an event bound to a local reference (`auto& ev = state->done; co_await ev;`);
     - `co_await (*e);` (src has `co_await (*held.lock)`, search_host.cc:512);
     - a stored `m.lock()` awaitable;
     - `co_await` ending a line;
     - a `std::async` future's `get()`;
     - a `std::future<int>&`'s `get()` (FUTURE, :44, needs whitespace right after `>`);
     - a 5 s deadline built from a saved `now()`, not spelled `now() +`.
  5. An existing bound changed in place: pool.cc `turn.lock(expiry.token())` made `turn.lock(task::cancel_token{})`
     passes, because the row's key `turn.lock(` ×2 leaves out the bound.
  261227-142406-c2d1ee is the same probe piped through `tee`, so its exit status is lost. Cite 49aa90.
- D3, read in state: A4 is pending, and landing waits on its failed gate job (de17e5) or an explicit
  `land --waive`. A3 is pending on N-g. The journal's "Blocked on" names the carriers: the pin bump after
  cert-ca-replace releases CMakeLists.txt, and the exact edits for server.cc's control route and membership_root's
  `read_applied`. A8 reads met on unit-test jobs (982261, ce89e0, 825718), but its text includes the grep gate, and
  that gate fails.
- A6, read by hand:
  - The commit join (shard.cc:946-972) waits by `turn_deadline(bound)` and the caller's token. `bound` is
    `commit`'s required argument, and `unrequested` takes the turn timeout alone (pool.cc:378-386), so the shape
    holds. Its row is shard.cc `co_await *wake`.
  - The proposals: `propose` and `propose_upload_command` lost their defaults (shard.cc:1141, :1151). Every
    `propose_entry`/`group_proposer` call names a token (handler.cc:723/751, shard.cc:1144/1157/1261/1268), and
    `group.propose` takes it (shard_group.cc:1065). The turn holder's token is member state set by the one turn
    acquisition (pool.cc:418), so it is always the current holder's.
  - For document writes that token is empty: write_document_view, update_document_view and write_database_view arm
    `task::budget script_budget(REQUEST_SLICE, {}, ...)` (search_views.cc:1335, :1443, :1906), and `turn_token()`
    returns the budget's token (handler.h:196). The placement is ended by nothing of the request's. The lead's R5
    ruling treats it as a local append, which makes it an exclusion. The row (note, shard_group.cc
    `group.propose(entry, level, cancel)`) instead names the token as its source of time.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | no | gap | this branch | Closed. The seven new-file shapes are caught, and the five waits in src have rows: shard.cc `co_await *wake` (now bounded by the join's deadline), and node.cc and write_route.cc completions checked by the self-test's MATCHED list. | 261227-142412-49aa90 (r1 cases CAUGHT); 261227-115202-1af678, fails without 261227-115205-7ae2c2; tests/test_request_deadline_waits.py:25-45; tests/test_request_deadline_waits_selftest.py:28-64 | none | the wait gate fails on every new wait | round 4 (18911214c) |
| D2 | no | gap | this branch | Closed. Each row names exactly one statement or `×N`, and a mismatch fails. The five existing-file seconds and a ×6 row's seventh are caught. | 261227-142412-49aa90; tests/test_request_deadline_waits.py:143-155 | none | the wait gate fails on every new wait | round 4 (18911214c) |
| D3 | no | gap | this branch | Closed. An `open:` row fails the gate (:156-157), so A4 reads pending and landing waits on its failed job or an explicit waive. A3 is pending on N-g, and the journal's "Blocked on" names both carriers and their edits. A8's state is N8. | `campaign status request-deadline`; 261227-115206-de17e5; journal, Blocked on | none | the remainders stated in the ruling are enforced | |
| D4 | yes | gap | this branch | The statement joiner hides waits. A lambda body passed as an argument is joined into its call's statement, and `check()` counts one wait per statement. A wait inside the lambda of an existing matched call therefore adds nothing. This is the codebase's common shape: SingleFlight `run` loads and `read_applied` lambdas. | 261227-142412-49aa90 (groups.cc:380, membership_root.cc:745 SLIPPED); tests/test_request_deadline_waits.py:79-99, :143-152 | Count every pattern match in a statement, each by its own line, not one match per statement. Alternatively, end a join at a `{` that opens a block inside the parentheses. Add a self-test case: a wait inserted into membership_root.cc:745's lambda. | the wait gate fails on every new wait | round 6 (the joiner, 119abc032) |
| D5 | yes | gap | this branch | Two routes to a fresh or fixed bound on a request path are outside the patterns. One is `cluster::unrequested` named on a request path: A6's one request-free maker, whose "no request waits on it" the table claims only at deadline.h. The other is an asio timer armed with a fixed duration, src's callback sleep (shard_map.cc:417, :996). Both pass the gate. | 261227-142412-49aa90 (r2 unrequested, asio timer SLIPPED); src/cluster/deadline.h:86; tests/test_request_deadline_waits.py:25-40 | (a) Match every `unrequested` use, each row naming its runner as the "Who states a bound" table does, and match asio timer arming (`steady_timer>(` with a duration, `expires_after(`, `expires_at(`). Add self-test cases from slip2.py. (b) For the lexical class as a whole (N7 too): make the unbounded local forms fail to compile in Xapiand. A wrapper or a check would reject `async_mutex::lock()` with no token and an event awaited with none, which is A6's shape applied to local waits. That reaches into task, so it is the owner's call. | the wait gate fails on every new fixed or fresh bound | round 4 (18911214c) |
| N1 | no | nit | this branch | Partly addressed. The note now states `part_of`'s per-part budget (note line 37, the search_views.cc `now() + cluster::request_budget` row). A6's text still says "no self-made bound", and `part_of` still ignores its request (search_views.cc:180). | search_views.cc:177-183 | Name it in A6 as the one bound made by design, or drop the parameter. | A6 | |
| N2 | no | nit | main | Unchanged. The row states it. | shard_map.h:141, shard_map.cc:681 | Keep, or bound the grace by the loop's liveness. | fixed bound on a request path | |
| N3 | no | nit | main | Unchanged: node.h:147 and membership_root.h:226 still default to `time_point::max()`. | node.h:147, membership_root.h:226 | Note the scope in A6's section. | A6 | |
| N4 | no | nit | this branch | Closed: pool.cc `pin_request(key, false` now reads "not a request's: the intent's finisher". | note, pool.cc rows | none | exclusion list | |
| N5 | no | nit | this branch | The ruling text (quest file, Decisions) still counts 77 rows. The gate now counts 113 rows and 156 matches. | 261227-142412-49aa90 baseline line | Update the count when the ruling is next restated. | | |
| N6 | no | nit | this branch | Stated, not unified: the note gives each SingleFlight shape a sentence, and the schemas_lru rows still run the leader's load under the leader's bound. | note, schemas_lru.cc rows | Consider D208's detached shape there. | one shape per mechanism | |
| N7 | no | nit | this branch | Spelling variants of claimed shapes slip: an event through a local reference, `co_await (*e)`, a stored lock awaitable, `co_await` at a line's end, `std::async` and by-reference futures, and a deadline from a saved `now()`. So does a bound changed in place on a key that leaves the bound out (pool.cc `turn.lock(` ×2). | 261227-142412-49aa90 (r2 SLIPPED cases) | Add the cheap ones (FUTURE from `&` declarators and `= std::async(`, `co_await (`, a statement ending in `co_await` joined to the next line). Give rows keys that include the bound argument. D5 (b) ends the class. | the wait gate fails on every new wait | |
| N8 | no | nit | this branch | A8 reads met on unit-test jobs, but its text includes the grep gate, and that gate fails on the two open rows (de17e5). Landing is held by A4, so nothing lands early; the state is still mislabeled. | `campaign status request-deadline` (A8 met); 261227-115206-de17e5 | Cite the gate job under A8 too, so A8 reads pending with A4. | the remainders stated in the ruling are enforced | |
| N9 | no | nit | this branch | The propose row names the turn holder's token as the placement's source of time. For every document write that token is empty (search_views.cc:1335/1443/1906, handler.h:196), so nothing of the request's ends the placement. The lead's R5 ruling (a local append) makes it an exclusion, and the quorum wait after it is a fourth category that the note's rule (request-deadline.md lines 162-165) does not list. | note, shard_group.cc `group.propose(entry, level, cancel)` row; journal, Rulings, round 6 R5 | Relabel the placement an exclusion (a local append). State the quorum wait's category in the rule, or record it as an owner decision. | exclusion list | |

### Answers to the lead's questions

1. D1, D2 and D3 are closed at the lines above. All twelve round-1 slips are caught. New slips still pass. Two are
   blocking: waits nested in a matched statement's lambda (D4, a gap this round's joiner created), and the
   `unrequested` and asio-timer routes to a fresh or fixed bound (D5). The rest are spelling variants (N7).
2. Yes, for landing. A4 cannot read met while an `open:` row exists, A3 waits on N-g, and both carriers are named
   with their edits. The one mislabel left is A8, which reads met (N8). It is not blocking, because A4 holds the
   landing.
3. N1 is partly addressed, N4 is closed, and N2, N3, N5 and N6 stand as before. The commit join keeps A6's shape:
   a required bound through `turn_deadline(bound)`. The proposals keep it in signature: no default, and every caller
   names a token. For document writes, though, the token is empty by design, so the propose row overstates its
   source of time (N9).

### Not run

- No build or cluster run. The empty write token is read from code (search_views.cc:1335, handler.h:196,
  pool.cc:418, shard.cc:1261).
- The correctness of each row's source of time, and the join's test (test_pool.cc), belong to the correctness lens.

## Re-check (the architecture ruling's increment, Xapiand:6c0caedb5)

Commit: 6c0caedb5
Verdict: CHANGES
Date: 2026-12-27

Scope: `git diff 119abc032 6c0caedb5` (no change in src; the head 24a707cf1 differs only in the journal), against
the converge ruling and reviews/request-deadline-architecture.md sections 3 and 4: the census, the restated claim,
the new and corrected rows, D4, D5 (a), and the remainders.

### Evidence I relied on

- 261227-152518-3e12f5 (census at the code: 107 units, 37 waits, 91 uses, 161 rows, 0 failures) and its mutant
  261227-152523-260b71 (the Placement row removed: `FAIL census: src/manager.cc:1871 ... named by 0 rows`).
- 261227-152526-2adda7 (self-test, 24 cases, 0 failures) and 261227-152529-b3e735 (the same self-test against the
  gate of 119abc032: the 7 new D4 and D5 cases FAIL).
- 261227-152532-fa59b8 (the gate: 215 matches, 161 rows, exactly the two `open:` rows fail).
- 261227-152531-d8a8ae (slip2 at this code: the D4 lambda cases and the D5 cases CAUGHT; 8 SLIPPED, all N7
  spellings plus the in-place token change, nits under the ruling).

### What I checked myself

- The census enumerates by the compiler: it copies the pinned task, marks each primitive `[[deprecated("CENSUS:kind")]]`
  (exact-text marks that abort setup when a pin bump moves them), and compiles every src unit from `ninja -t compdb`
  with -fsyntax-only. All 105 src .cc files are in the compile database (107 units; two built twice). Its control
  proves the spellings the gate misses. The task primitives it does not mark are not used in src (`task::group::join`)
  or compose marked ones (`sync_wait`, `when_all`, awaiting a task).
- Hiding a wait, as a job: 261227-154513-e48543 (census_hide.py) reruns the census's compile with columns.
  1. No src line holds two uses of one kind today (0 lines), so the census's by-line key loses nothing at this code.
  2. A second `co_await pending->done;` on node.cc:681's line: the compiler reports 3 waits in node.cc, the census
     counts 2, and the gate adds no failure. It hides from both (N10).
  3. The same wait on its own line under `#pragma clang diagnostic ignored "-Wdeprecated-declarations"`: the census
     sees nothing, and the gate fails it (`co_await pending->done` names 2 waits). The net catches it.
  4. By reading: no wait lies in a preprocessor branch the macOS build drops (the platform and XAPIAND_* branches of
     the 11 files with both hold none), and src has no deprecation pragma (xapiand_colors.h:40 silences only
     -Wvariadic-macros).
- The leader path of the request-path `await_asio` rows (D6): `lookup_until` answers its caller only by the lookup's
  end or the quiesce (shard_map.cc:336-357). On the root leader, `lookup_from` answers through `ShardMap::answer`
  (shard_map.cc:379-391), which takes no deadline, into `RootRecords::run` (membership_root.cc:1478), with no timer,
  and then `Group::applied`, whose `read_applied` takes no token (membership_root.cc:801-808), or `create_index`'s
  proposal. `answer` also serves the remote askers' RPC (shard_map.cc:483).
- The three corrected rows, read:
  - The Lua lock (processor.cc:908-911): the token is the budget's, which is empty on a write, and the holder runs a
    script under its limits. The row is true.
  - The schemas_lru joiners (schemas_lru.cc:564-568, :816-820): on a write, the joiner ends with the leader's load,
    or runs its own. The row is true (N12).
  - The proposal (N9): now an exclusion plus a library's own quorum wait, the rule's fourth category.
- http_relay.cc:89: the detached pump's `push` waits with `{}` until the view reads, or until `abandon()` after
  `handle` returns (http_relay.cc:172, :197-198). The row is true. The pump's `from->read` after that is http's own
  wait, which the census states it cannot see.
- Remainders: `harness/async_check.py --strict` (local run on the tree) fails on exactly the journal's six allowlist
  edits: search_views.cc:1219 unclassified, and async_allowlist.tsv:41, :83, :96, :131, :134 over their counts.
  A3 is pending on N-g (the consensus pin), and A4 on the two open rows. The journal names the owner's W4 call with
  its default (a). The census's CMake line is in the journal, and its registration is outside the file set.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D4 | no | gap | this branch | Closed. Each pattern match counts on its own line, so a wait inside a matched call's lambda is a line of its own. Self-test cases for membership_root.cc:745 and groups.cc:380 are caught, and so are slip2's four dynamic lambda cases. | 261227-152526-2adda7, fails without 261227-152529-b3e735; 261227-152531-d8a8ae; tests/test_request_deadline_waits.py:125-137 | none | the wait gate matches what it claims | round 6 (119abc032) |
| D5 | no | gap | this branch | Closed as (a). `unrequested`, `await_asio`, asio timers armed with a duration, and an awaited `push` are matched, with a row each (each `unrequested` row names its runner) and a self-test case each. (b) is quest typed-waits. | 261227-152526-2adda7, fails without 261227-152529-b3e735; tests/test_request_deadline_waits.py:43-46 | none | the wait gate matches what it claims | round 4 (18911214c) |
| D6 | yes | gap | this branch | The rows for the 9 request-path `await_asio` waits (shard_map.cc ×8, manager.cc:1871) name the lookup's bound. That holds only where a remote root answers. On the root leader the answer comes from `ShardMap::answer`, with no deadline: a root read whose `read_applied` takes no token, or a create's proposal. So the wait there ends by the root group, not by the request. The open row (note:225) and its carrier (journal, Blocked on, 2) cover only served RPCs (`rpc_entry`), so after the carrier lands the local leader path still has no bound, and the remainder list does not name it. | shard_map.cc:336-357, :379-391, :483; membership_root.cc:801-808, :1478-1494; note lines 240-244, 339, 225 | In this increment, docs only: the 9 rows add "on the root leader: the root's read or proposal (the open row)", and the open row and its carrier name the local path. `answer` takes the lookup's `until`, which arms the root read's token (a served RPC gets `rpc_entry`'s), and a create's quorum wait is strata's own. The carrier's test: a lookup on the root leader with its read probe held ends by its deadline. | a wait a request reaches that does not end by its bound | round 7 (rows added, 6c0caedb5) |
| N10 | no | gap | this branch | The census keys a site by file and line, so a second use of one kind on a line that already holds one is not counted. The gate also counts one match per line, so such a wait hides from both. No src line holds one today. | 261227-154513-e48543 (h1_same_line: compiler 3 waits, census 2, gate 0 new failures; 0 duplicate lines in src); tests/test_request_deadline_census.py:139, :244 | Key sites by line and column, and add two awaits on one line to CONTROL, with CONTROL_WANTS event-await 4 as its fails-without. | the census lists every task wait | round 7 |
| N11 | no | nit | this branch | The census's and the note's "cannot see" lists omit four limits. A call that leaves a src function's defaulted token is seen at the default, not at the call (pool.h:833/838/847/851/873, index_delete.h:211, single_flight.h:164); the gate's patterns cover those callers. Code in a preprocessor branch the build drops is not compiled. A use under a deprecation pragma is not reported (the gate caught the probe's case). Two uses of one kind on one line count once (N10). None of these holds a wait today. | 261227-154513-e48543 (h2_pragma); tests/test_request_deadline_census.py:12; note line 161 | Add them to both lists. | the census lists every task wait | |
| N12 | no | nit | this branch | The schemas_lru joiner rows are true, but on a write the wait ends by another request's bound, the leader's. The rule's first category reads "a WaitBound", not its own request's. | note line 314; schemas_lru.cc:564-568 | Say it in the rule (a shared load's joiner, in its turn, ends with the leader's bound), or take N6's detached shape in typed-waits. | one shape per mechanism | |
| N13 | no | nit | this branch | The journal's `add_test` line for the census would fail a GCC or non-Ninja build: it passes clang-only flags (-ferror-limit, -Wno-everything) and runs `ninja -t compdb`. | tests/test_request_deadline_census.py:176-190; journal, Blocked on | Register it only under a Clang compiler and the Ninja generator, and say so in the line. | | |
| N14 | no | nit | this branch | A8 cites slip2 (261227-152531-d8a8ae), the reviewer's probe, which exits 1 while N7 slips remain. Under the ruling those slips are nits, so A8 can land only with a waive. | `campaign status request-deadline` (A8) | Cite slip2 in the journal as a probe, not as A8's evidence, or waive it with the ruling as the reason. | the remainders stated in the ruling are enforced | |
| N7 | no | nit | this branch | Stands, as the ruling rates it: 8 shapes slip. Also, an asio timer declared (`asio::steady_timer t(io, d)`) or armed by `expires_from_now(` slips the D5 timer pattern. | 261227-152531-d8a8ae; tests/test_request_deadline_waits.py:45 | None now: the patterns are frozen, and typed-waits ends the class. | the wait gate matches what it claims | |
| N8 | no | nit | this branch | Closed: A8 reads pending, and cites the census and the gate's jobs. | `campaign status request-deadline` | none | the remainders stated in the ruling are enforced | |
| N9 | no | nit | this branch | Closed: the placement row is an exclusion, and the quorum wait is the rule's fourth category, a library's own wait. | note, shard_group.cc `group.propose(entry, level, cancel)` row | none | exclusion list | |
| N5 | no | nit | this branch | Closed: the new ruling states no row count. | quest file, Decisions | none | | |
| N1 | no | nit | this branch | Unchanged (part_of's per-part budget). | search_views.cc:177-183 | As before. | A6 | |
| N2 | no | nit | main | Unchanged. | shard_map.h:141, shard_map.cc:681 | As before. | fixed bound on a request path | |
| N3 | no | nit | main | Unchanged. | node.h:147, membership_root.h:226 | As before. | A6 | |
| N6 | no | nit | this branch | Unchanged; see N12. | note, schemas_lru.cc rows | As before. | one shape per mechanism | |

### Answers to the lead's questions

1. Yes, by the compiler. The census marks the declarations of task's primitives and compiles every src unit, so
   each use is reported in any spelling. Its one hiding route is a second use of one kind on a line that already
   holds one (N10). It hid in 261227-154513-e48543, and no such line exists in src today. A pragma hid a wait from the
   census, but the gate caught it. The remaining blind spots are unstated limits, not misses (N11).
2. Every row I checked is true, with one exception: on the root leader, the 9 request-path `await_asio` rows do not
   name their wait's real source of time (D6). That covers the Lua lock, the schemas_lru joiners, the proposal, the
   6 other `await_asio` rows (joins ×2, check_boot, the signal pipe, the seed dial ×2) and http_relay.cc:89.
3. D4 and D5 (a) are closed as specified, each with self-test cases that fail at the old gate. The N7 slips stay
   nits.
4. Honest, with one omission: A4's membership_root carrier covers served RPCs only, not a request's own lookup on
   the root leader (D6). A3 N-g, the six allowlist edits (matched by a local async_check run), the CMake line (N13)
   and the owner's W4 call with its default are stated in the journal.

### Not run

- No cluster run of D6: the leader path is read from code (shard_map.cc, membership_root.cc), not probed with a held
  read probe.
- The `await_asio` rows not on a request's path were read, not probed.
- Session: a subagent of the lead, not titled `xapiand · reviewer request-deadline design`.
