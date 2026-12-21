# clean-close review: architecture

Commit: Xapiand:fdf5f0215
Verdict: split: land clean-close at fdf5f0215 on A1, A2, A4 and A3's stop bound; delete A3's "the arm64-flakes t10 job passes 6 of 6" here (it is arm64-flakes' A2), and file t10's 503 before the SIGTERM (master's 8 s request deadline, pool.cc:2043) as a hunt row for arm64-flakes and request-deadline
Date: 2026-12-17

Read: the quest file, both reviews (APPROVE at Xapiand:fdf5f0215, accepted at Xapiand:ab4070af4 and
Xapiand:1309f2693), the journal and its history file at Xapiand:fdf5f0215, hunt.md, the quests arm64-flakes,
flake-hunt, request-deadline and root-close-deadline, `git diff 64cfeb1e5 fdf5f0215`, and every job log named
below (~/.scratch/campaign/jobs/<id>/a1/log). No build and no probe: reading and the existing jobs settle the
question. CI run 50075628456 at fdf5f0215 is green.

## 1. The blocking rows

No review row has blocked since the ruling (Xapiand:aa402d0ed). The item opened on six evidence rounds; this is
what kept each from being the landing round, counted by cause.

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| 1, Xapiand:b272dcfaa (12-16 14:21) | | | | 1: the ASan build timed out (261216-142438-5b2fdb, exit 124), so the six t10 runs were skipped | |
| 2, Xapiand:1bd1a0017 (12-16 15:16) | | | | | 1: every job passed (A1/A2 261216-151631-14bbbd; t10 6 of 6, 261216-165435-fe0d46 to 261216-165611-013b04); CI at Xapiand:aeb905d60 was red on the TSan use-after-free at exit, master's (hunt.md:705), which came here as msg-10 |
| 3, Xapiand:4581f347a (12-17 04:04, fix Xapiand:e013363a1) | 2: design D1 (a status raised in the join is dropped) and D3 (the exit test cannot fail on the removed throw) | | | 1: the review was written with every job queued; 12 of 13 jobs were cancelled | 1: design D2 (cleanup_manager joins at exit) |
| 4, Xapiand:1c8c7324b (04:58, fix Xapiand:24c0e926d) | 1: a SIGTERM during the admission exits 78 where it exited 0; the lead ruled 0 | | | 1: all 12 jobs cancelled or skipped within 20 minutes | |
| 5, Xapiand:b66b808cf (05:20, fix Xapiand:df421a27e) | | | | 1: the two flood failures had no body and no base run | 1: t10 4 of 6; the flood's PUTs answered 503 before the SIGTERM (261217-052150-2425bf `[503]`, 261217-052200-eb61d9 `[400, 503]`) |
| 6, Xapiand:29f654f7d (06:23, harness Xapiand:4ff4ef190) | 1: the allowlist row for round 4's `::write` (main.cc:943) arrived as Xapiand:fdf5f0215 | | | 1: the script's prints and the allowlist row made every passed job "ran other code" (261217-052059-22660a; its rerun 261217-062454-5030ef was cancelled) | 1: t10 failed 1 of 6 at the head and 2 of 6 at the merge base |

Totals: 4 introduced by the previous fix, 0 same class at a new site, 0 new, 5 proof gaps, 4 already on main.
None is in the clean close itself: shard.cc, pool.h and groups.{h,cc} are byte-identical from 1bd1a0017 to
fdf5f0215 (`git diff --stat 1bd1a0017 fdf5f0215 -- src/database src/cluster/groups.*` shows only master's
handler.cc). The four "introduced" rows are msg-10's exit lifecycle, which is closed: one store
(manager.cc:723-730), one join (manager.cc:1147-1157), ManagerScope (main.cc:823-835), each with a killed mutant
(261217-052133-9525c0, 261217-052136-0b4b86, 261217-052139-4cf7dc, 261217-052142-3edaa0).

The counts in the lead's question, checked against the logs:

1. Round 5 passed 261217-052059-22660a (A1/A2), 261217-052127-6a0a40 (exit test), 261217-052130-336ad9 (status
   test) and killed five mutants (261217-052114-1e5975 and the four above). Confirmed.
2. Round 5's t10: 4 of 6. Both failures are "the flooding requests answered" a 503; both stops exited 0 (27.8 s
   and 28.4 s after the SIGTERM). Confirmed.
3. The pairs (261217-062349-7ed79e, 261217-062354-c1f63e, 261217-062356-e45bad, 261217-062358-19c4c9,
   261217-062404-8c0de1, 261217-062406-e162fc; base Xapiand:64cfeb1e5, head Xapiand:29f654f7d, order
   alternating). The base failed 2 of 6: 7ed79e "library-call loops answered [503, 503, 503, 503]" and e162fc
   "[204, 503, 503, 503]". The head failed 1 of 6: e162fc "the flooding requests answered [503]". Confirmed.
4. One correction: the base's 49.6 s stop (e162fc) is not over the bound. 24.1 s of it is the in-flight PUT; the
   stop took 25.5 s after that PUT answered (Stop 3 to the last line 23.1 s) against the 35 s that count from when
   the stop is asked (manager.cc:401-404, 1007-1009, 1511-1513), and it exited 0. It is about 9.5 s short of
   exit 75, the overrun clean-close removes, and it is not why that run failed.

## 2. The invariant the current shape cannot hold

A criterion's verdict changes only when the quest's diff changes. A3's last sentence breaks it: the t10 row's
verdict is decided before the SIGTERM, on code the quest does not change.

- The head's failure is master's request deadline. e162fc at the head: 16 of 16 flood answers were 503, one per
  client, the first 8.96 s and the last 10.11 s after the flood began, each with the body `The index
  'lua_floodN/.__1' did not open by the request's deadline`. That is `DatabasePool::pin` (pool.cc:2026-2046,
  thrown at :2043) when a request's WaitBound expires, and the bound is `request_budget`, 8 s
  (src/cluster/deadline.h:42, :91). The line is cluster's D208 (Xapiand:ecddaa011), on master at the merge base
  (`git grep` finds it at 64cfeb1e5:src/database/pool.cc:2043, the same line).
- The harness asks for it. Each flood client's first PUT creates its own index inside the measured window, and
  the check accepts only 400 (harness/lua_bounds.py:554-561, :575-576). The library-call loops do the same and
  accept only 2xx (:522-526, :541-542). Both checks end before `node.terminate()` (:580). They predate D208.
- The quest's diff cannot reach that path. `close_group` passes `Close::deferred` only when
  `database_pool.finishing()` (shard.cc:496; pool.h:800-802 reads `finished_`, set by Stop 3's `finish()`,
  manager.cc:1620). Before that it passes `Close::now`, strata's default (group.hh:424 at strata:85c64fba), which
  is what master calls. The rest of the source diff is `Groups::stop` (groups.cc:417-472), signal_sig and
  shutdown_sig's status store, run()'s code after `run_loop()`, start_cluster's catch, join() and main.cc's scope
  and at-exit handler. No request before a signal runs any of it.
- The load decides. These runs are ASan builds at light beside other jobs: the load average at the flood was 32 to
  262 on 16 CPUs. A flood run that passed answered as few as 18 requests from 16 clients (7ed79e at the head,
  load 135.6): nearly every client's first PUT outlasted the 6 s window and still answered 400.

So each round rolls master's dice. Since the cluster merge the head failed 3 of 18 t10 runs (0 of 6 at
1bd1a0017, 2 of 6 at b66b808cf, 1 of 6 at 29f654f7d) and the base 2 of 6. At 5 in 6 per run, a 6-of-6 round
passes one time in three (0.83^6 = 0.33); at the base's 2 in 3, one in eleven. No fix in clean-close's file set
moves either number, and every commit made to explain a failure (4ff4ef190's prints) voids the round that passed.

What is not proven, stated:

1. The base's two failures are in the library-call loops and the head's three in the flood. With five failures
   that split is within chance (3 of 12 against 0 of 6, and 0 of 12 against 2 of 6), and both are a first PUT
   that creates an index. The base's 503 bodies were never captured: the script greps the row log and deletes it
   (tests/test_clean_close_t10.sh:174-175), and lua_bounds.py:526's body line is not in the grep. Round 5's two
   bodies are lost the same way.
2. Why a 5-shard create takes more than 8 s at this load is not measured. The catalog's executor runs one task
   per partition (pool.cc:866), the mechanism arm64-flakes named for the closes; whether it is the create's is a
   guess until a run shows it.

## 3. The design that ends it

Delete, and build nothing. A3's last sentence, "The arm64-flakes t10 job (`harness/lua_bounds.py` with a 25 s PUT
in flight) passes 6 of 6 at the head", goes from clean-close. It is already arm64-flakes' A2 for its item 3 ("the
same job at the head, at least 3x as many runs ... with zero failures"), whose journal's next step is "rerun A2
(t10 x6 with the 25 s PUT) at a head with the fix", and arm64-flakes is blocked `after=clean-close`. Today the
two quests wait on each other: clean-close cannot land until t10 passes, and the quest that owns t10's harness
(harness/lua_bounds.py, harness/gate7c_rows.sh) cannot run until clean-close lands.

The cost of the deletion: clean-close lands without a t10-row gate. Nothing regresses, because the row fails at
master today (2 of 6 at 64cfeb1e5) for a cause the quest does not touch, and the row keeps its owner and its
criterion. No revert is on the table: reverting msg-10's rounds (e013363a1, 24c0e926d, df421a27e) brings back the
use-after-free at exit on master's TSan runs, and they are reviewed, tested and green.

A3 as it stays, "t10's node stops gracefully with exit 0 in well under the 35 s bound, with the stop's phases
timed before and after, at named commits", is the quest's own mechanism and is shown by the stop lines of the
same jobs, at source identical to fdf5f0215 (`git diff df421a27e fdf5f0215` changes only the t10 script's prints
and one allowlist row):

| Runs (light, ASan, 25 s PUT in flight) | Exit 0 | After the PUT's answer | Stop 3 | Stop 4 to the last line |
|---|---|---|---|---|
| head, round 5 at b66b808cf (6) | 6 of 6 | 2.28-4.23 s | 0.204-1.030 s | 0.174-2.120 s |
| head, pairs at 29f654f7d (6) | 6 of 6 | 2.45-6.99 s | 0.220-1.304 s | 0.281-4.000 s |
| base, pairs at 64cfeb1e5 (6) | 6 of 6 | 2.69-25.53 s | 0.600-23.109 s (to the last line; no Stop 4) | - |

In the pairs the time from the "Stop 3" line to the log's last line has a median of 0.91 s at the head against
1.38 s at the base, 1.5x shorter, and a worst case of 5.3 s against 23.1 s. The head is shorter in 4 of 6
pairs; the other two (e45bad, 19c4c9) are load.

One observation stays open and goes to the hunt list, not to a round: at 1bd1a0017 (the same close code) run
261216-165515-87c6c9 exited 0 after 21.2 s past the PUT's answer, 18.6 s of it after the "Stop 4" line, and
261216-165435-fe0d46 took 5.8 s there. The node logs were deleted. Stop 4 is not under the stop's deadline:
only Stop 3's wait reads it (manager.cc:1624-1637), and `Groups::stop` polls each loop for up to 10,001 sleeps
of 1 ms (groups.cc:431-436), a loop that master has too. No job failed on it, the base's teardown shows the same
scale (23.1 s), and 12 of 12 runs at the final source stayed at or under 4.0 s. So A3's "well under" holds in 17
of 18 head runs since the merge, and the eighteenth is unexplained rather than attributed.

The proof at fdf5f0215 is one evidence-only round, no code and no commit to the quest's file set while it runs:

1. A1 and A2: the four test_pool cases (22660a's command) and A2's mutant (1e5975's).
2. The exit and status tests (6a0a40's and 336ad9's commands), and whichever of the four exit mutants
   `campaign status clean-close` still lists.
3. A3: six pairs of `SCENARIO=stop BASE=<64cfeb1e5>` with FIRST alternating
   (tests/test_clean_close_stop.py: t10's 70 indexes x 5 shards, all clean, the 25 s PUT, no flood, about a
   minute a run). Exit 0 in 6 of 6 at the head and the phases printed for both commits. The flood is not run:
   its verdict is arm64-flakes'.

## 4. What lands now and what splits

Lands: quest `clean-close` at Xapiand:fdf5f0215, the code both reviews approved (src/database/shard.cc,
src/database/pool.h, src/cluster/groups.{h,cc}, src/manager.cc, src/main.cc, the tests, the allowlist row and
docs/mechanisms/clean-close.md), on A1, A2, A4 and A3 without its last sentence, after the round above. The lead
amends A3 in the quest file and records `campaign converge clean-close --ruling` citing this file's commit; a
ruling needs a design-lens APPROVE reviewed after it, which here is a check of the ruling's text against a head
the lens already approved, with no probe.

Splits:

1. `arm64-flakes` (blocked, `after=clean-close`; it unblocks at the landing) keeps "t10 passes": its item 3 and
   its A2, in its own files. It inherits the second cause as a hunt row the lead writes: since cluster, a flood
   or library-loop client's first PUT creates its index inside the measured window, and a create whose open
   outlasts the 8 s request deadline answers 503 (pool.cc:2043), which lua_bounds.py:541-542 and :575-576 fail.
   Rates: 3 of 18 at clean-close's heads, 2 of 6 at 64cfeb1e5, light, ASan, load 32 to 262. Its A1 is those
   jobs. The fix that removes the cause in the harness is to create the clients' indexes before the timed
   window, or to send again on that 503 as flake-hunt's `delete()` does; never to accept 503 in the measured set.
2. `request-deadline` (blocked on one-delete) owns the product side, as a hunt row until it starts: whether a
   5-shard create-open that outlasts 8 s on a loaded host is a needless 503 (its Outcome), and what serializes
   it. D208 itself works as ruled: the request answered by its deadline.
3. Not `flake-hunt`. Its RESTORE rows (cluster_process_restore_deadline and restore_twice, hunt.md:718;
   docs/dev/flakes.md:197-215 at Xapiand:cddc70e69) are another 503, "The root did not answer the record of
   index", a record read refused while a multi-node root flaps. t10 is one node and its 503 is the pin's
   deadline. Its parity-delete section (flakes.md:61-73, the same 8 s budget outlived at load 50) is the
   precedent for the harness fix, nothing more.
4. A hunt row for the open observation in section 3: Stop 4's tail under load (87c6c9, 18.6 s), with the node
   log kept the next time a stop's tail passes 10 s. The nearest quest is `root-close-deadline` (every phase of
   the stop ends by the stop's one deadline); src/cluster/groups.cc is free once clean-close lands.

If the lead prefers the tool's split to a ruling, A3's last sentence becomes its own criterion and
`--split NEWID --criteria` moves it, but the new quest would duplicate arm64-flakes' A2; folding it there is
the shape with one owner.

## 5. Process causes

| Cause | What it cost here | The change that stops it |
|---|---|---|
| A criterion borrowed another quest's gate row. A3 asks for "the arm64-flakes t10 job" while arm64-flakes waits on `after=clean-close`, and clean-close's script patches lua_bounds.py at run time (test_clean_close_t10.sh:53-150) because the harness is the other quest's file | A cycle between two quests, and rounds 5 and 6 spent on a verdict the diff cannot change | A criterion names only checks whose verdict the quest's diff can change. Another quest's row is that quest's criterion, ordered with `after=` |
| An "N of N" criterion on a load-dependent job with no base rate. The base ran for the first time in round 6, though the journal's own rule was "a failure is investigated at master first" | Round 5 read 4 of 6 as the head's; the base's 2 of 6 arrived an hour later | A repeat-count criterion on a job that shares the host runs as interleaved base and head pairs from its first round (the script already takes BASE), and only a head-minus-base difference opens a round |
| The evidence script deletes what attributes a failure (test_clean_close_t10.sh:174-175) | Round 5's two bodies and the base's two are lost; a round of six pairs ran to print one body; 87c6c9's 18.6 s cannot be explained | A run that fails, or whose stop passes a stated tail, copies its row log and node log to `$JOB_OUT` before cleanup |
| A master defect was folded into an approved quest that only waited to land. msg-10 (hunt.md:705, "Pre-existing on master ... Owner: clean-close") grew the file set by src/manager.cc, src/main.cc and the allowlist (Xapiand:cc0ecd3e4, Xapiand:6af6467e5, Xapiand:04c862fb0) | Three code rounds in 74 minutes (04:03, 04:57, 05:17); main.cc and manager.cc are 154 of the quest's 198 changed source lines; two more review rounds per lens | A pre-existing defect found while a quest waits to land becomes its own quest, as msg-11 did the same night (root-close-deadline, Xapiand:0e0062dec); the waiting quest lands first |
| Reviews ran before evidence, and non-blocking rows started code rounds. The design review at 4581f347a says "None has run yet"; its D1-D3 are `Blocking: no`, and rounds 3 and 4 were each replaced before a job of theirs ran | 24 jobs cancelled or skipped across two rounds; the item reached its sixth evidence round without one more proven criterion | references/review.md step 1 as written: a review starts when the round's jobs have ended. A non-blocking row goes to hunt.md (as D4-D6 did) or rides the next round a blocking row or failed job opens; it never cancels a queued round |
| A commit to any file of the set voids every job. 4ff4ef190 (prints in one test script) and fdf5f0215 (one allowlist row) turned A1-A3's passed jobs and killed mutants into "ran other code" | The evidence at b66b808cf stands for nothing at the head that differs from it by prints; one more round is needed to land | Diagnostics go in a `.scratch` probe, not in a file of the set, once a round is in. `harness/async_check --strict` runs locally before a round is queued. For campaign-v3: a job's evidence should hold until a file its command reads changes, as a mutant's already does |
