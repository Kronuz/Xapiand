# query-fixed-cost: journal

State: waiting on jobs 261226-160436-2e43f0, 261226-160448-dabb70, 261226-160452-f60621, 261226-160455-850342
Quest: .campaign/xapiand/quests/query-fixed-cost.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- F1's class: a value a thread-local cache keeps owns nothing whose destructor reaches another thread-local. Sites
  this branch adds: `read_schemas` (Schema: its SlotValues was the one, fixed; specification_t, MsgPack and strings
  hold no thread-local), the Accept sets and the default set (immutable `accept_set_t` of ct_type_t strings), the
  summary children (strings and pointers into a process-lifetime family). Only the first had such a member, by
  reading each; the new thread test covers the schema site, and CI's ASan row runs all four on exiting reactors.

## Next

1. Read 2e43f0 (test), dabb70 (suite), f60621 and 850342 (identity, master vs 157cdf41f); then State ready for review.
2. When a95a96 (C-logs stage) and f4b57f (C-logs wall) report: add their rows beside the C-wiki ones in
   docs/perf/query-fixed-cost.md ("r5"), stated, not gating.

## Review findings (correctness, 2026-12-26)

- F1 (blocking): fixed by option (a) at 2bd0a5f6f (history: the correctness fix round 1 entry, with the local ASan runs). Fails-without: CI's ASan row failed at c5231051c (run
  51955923639, the pre-fix code) and the local LSan run at the lease mutant a2cf10b53 reported the leak; the fixed
  code ran clean locally. CI's ASan row at the pushed head: pending.
- F2 (gap): confirmed by the bypass run (history, same entry); fixed by b28ed336e: the first read of a new version builds exactly
  one Schema (test:479-486), and a std::thread's two reads of a version get the same Schema by identity, a new version
  a new one with its field (test_a_read_schema_is_shared_by_identity_on_a_thread_that_exits). Fails-without: the share
  mutant e61fef36c, job 261226-104707-c95bde (--fails-without); the head's test 261226-104703-169d23.
- N1: no change; a missing-id GET or HEAD now counts in the census at 404, as the review says (diagnostic only).
- N2: done in b28ed336e: `index_delete::at` awaits the seam only when one is set.
- N3: no change. The map is per reactor, so `schemas->forget` (one thread) cannot reach the other reactors' maps;
  the 64-entry cap bounds what a deleted index's Schema keeps, and correctness holds by the version key.

## Blocked on

- Earlier, the lead's: The lead's: the converge item (a design-lens APPROVE of the 2026-12-26 ruling) and the
  correctness review (the review names src/database/handler.cc:418, 444-448, change 5's `thread_local` map read after a
  `co_await`, for that lens). Change 2's condition 2 and change 4's `Server::shards` skip moved to
  query-fixed-cost-server (lead, 2026-12-26); A3 moved to query-fixed-cost-table.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 [artifact] | `docs/design/query-fixed-cost.md` (the stage split, ranked changes, the fast path and resolver hit with their lifecycle table; corrected at aa6a0fc47 per the architecture review section 4: engine and CPU from `docs/perf/engine-stage-split.md`'s clean load, the dirty-load ratios dropped) and `docs/perf/query-fixed-cost.md`; the fixed-cost rows restated from the pb arm of 261226-104724-7d34a7 (clean load: server fixed 51.5-86.3 us per query; the cut of changes 1-5 measured at 3.4-7.3 us, predicted 10-15) and the r5 section of the perf note |
| A2 | test 261226-160436-2e43f0 at the head 157cdf41f (changes 2-6, F1 lease, F2 checks; change 1 reverted at 250827305), pending; fails-without at the mutants 261224-221002-51af26 (gates), 261224-221005-4fcd4a (summary), 261224-221009-a1fb74 (resolver), 261226-001848-c5cc3d (schema), 261226-001902-6699a2 (missing), 261226-104707-c95bde (share, F2); identity across builds (idpair.sh, self-test on), wiki and logs: master 3f22590d2 against the head 157cdf41f 261226-160452-f60621, 261226-160455-850342, pending; per change, pending: change 3 261226-070647-4c7cdd, 261226-070650-b30582; change 2 261226-070653-f7fac3, 261226-070655-77e5df; change 4 261226-070658-e7bf4d, 261226-070700-d12232; change 5 261226-070440-4111be, 261226-070442-d7cca0; change 6 261226-070445-8d0929, 261226-070448-bca538; the cut, pending: exclusive C-wiki stage deltas 261226-104724-7d34a7 (pa - pb beside pb2 - pb; pa 67eb3b1a0), wall 261226-111105-156e6f (the repeat the rule asks for after 774e9a flagged and/count p50 +8.0 us against A/A 7.0; it reads -13.0, but its A/A is wide, up to 108 us; sa b28ed336e), each on a held load loadstate.sh passes, every arm's clone checked after its stop; the tool's proof light 261224-210820-5b1c3a |
| A4 | suite 261226-160448-dabb70 at 157cdf41f, pending; TSan 261226-104742-80657d (at a10b518f0, not resubmitted: Rulings); CI's ASan + UBSan row passed at 0852760b7 (run 51977834289; F1's fails-without: run 51955923639 failed at c5231051c) |

Examined, not cited: change 1's mutant 261224-220959-618c74 and identity 261226-070642-c6f0e8, -070645-0084e6 (change 1 reverted); master against e0a942c58 261226-131719-f169b5, 261226-070454-daec40 (passed; e0a942c58 carries change 1: replaced by f60621, 850342); test 261226-104703-169d23 and suite 261226-104754-2a58fb (passed, pre-revert code); wall 261226-104728-774e9a (flagged and/count p50; repeated as 156e6f); identity 261226-070451-ff5190 (failed; replaced by f169b5); C-logs 261226-104733-2f28ba, -104737-2e21ae (exit 124, their bound; rerun as a95a96, f4b57f, pending); r5 stage, wall, logs and TSan 261226-091242-005eac, -091247-617efe, -091251-41c695, -091253-3940ac, -091305-926671 (cancelled by the lead: pre-fix code); suite 261226-032734-bc0cc4 (passed at 6180052fc5ef, other code); test 261226-073321-032970 (passed, pre-fix code); the review's probe 261226-092310-249a38 (cancelled when the head moved; rerun locally, Doing history); r3 identity 261224-221019-7b170d .. 261224-221036-c5eea8 (passed; raced, other code: rerun
above); r3 stage 261224-221107-36efdb and wall 261224-221108-5fc4d6 (void, dirty load); r3 build-chain jobs and
TSan 261224-221134-54a972, 261225-005146-ede92c (other code); r4 identity 261226-001936-b82227 .. -001954-b9b7fa
(raced: `--after` 02664b with 294cbf between); r4 wall 261226-002017-294cbf (exit 3, the guard), probes build
261226-001920-5a7b35 and TSan 261226-002027-dbffbc (exit 125, slot moved), stage 261226-002014-3ee809 (skipped);
suites 261226-002033-00b862, 261226-010238-44c144, 261226-021555-87c86b (timeout; bc0cc4 passed); r4b wall
261226-070426-cd48af and stage 261226-070428-396160 (exit 3: 10 of 10 loads dirty, the unheld stop); TSan
261226-043010-c15cc3 and 261226-073322-f4799b (exit 125: `--after` a build of another directory; replaced by 926671
without it); r1/r2 A1 jobs 261224-193625-6f1c97, -205457-8abc11, -205458-4210d3, -205459-7816df, -204943-106a59,
-210822-d00c1e and builds -193614-609c6b, -193624-3bf0e1, -193615-fb99ff (other code, dirty loads: X's columns
of the design's stage table come from them; S's are restated from 005eac).

## Result

r5 (clean load, C-wiki; docs/perf/query-fixed-cost.md "r5", design rows restated): changes 2-6 are proved and change 1
is not. Changes 1-5 cut 3.4-7.3 us of a query's 51.5-86.3 us server fixed cost (predicted 10-15). The floor drops
from 119.2 to 68.5 us stamped; and/count moves -2.0 of 130. Wall: the floor is 21-58 us faster at p50; no query cell
regresses after the repeat, though the repeat's and/count A/A is wide (up to 108 us). A3 is no longer this quest's
criterion (quest file on master).

T1 r2: at the median the C-wiki misses are the engine (S/X per query 1.63-2.08); S's server fixed cost is 57-78 us
and changes 1-5 cut 10-15 us: 21-32% of and/count's gap, 15-23% phrase/count, 11-16% and/search, 14-22%
phrase/search, 6-9% phrase/count p99; under 1% and 10-16% of the agg cells' per-round gaps. Docs as A1's row.

## Rulings I made

- Lead, 2026-12-26 (on the Blocked-on item): option (a). The pre-stated r5 reading rule decides: change 1 cut its
  stage beyond its A/A on 1 of 4 C-wiki query classes, so it is reverted (250827305, a new commit; changes 2-6 kept).
  Measured beats argued; no weakening of A2.
- Revert: TSan and LSan are not resubmitted. The revert removes change 1's own lines only (search_views.cc's Accept
  map and default set, the header's pointer member and counter, its test) and restores master's per-request
  accept_set; it touches no code TSan 80657d or the LSan pair cover beyond them.
- Revert: the identity jobs are new submissions of f169b5 and daec40's build and command (qfc_build4.sh, idpair.sh,
  3 draws) with `at=` the new head, not `campaign job rerun`: their command names the e0a942c58 binary, so a rerun
  at the head would compare the same two builds again.
- Revert: the ~/.scratch harness joined the tracked .scratch at a952696ec (harness/, SHA256SUMS), per the r4b/r4c/r5
  rulings below, since the revert moves the code tree anyway.

- Correctness round: fix (a) touches src/database/schema.h and schema/index.cc, outside the file set at the start;
  I asked the lead (msg-1485), who added both to the set; the fix was committed after that.
- Correctness round: the six identity jobs are not resubmitted: the fix changes where `SlotValues` gets its buffers
  and N2 whether the seam's frame exists, not a value a response carries.
- Correctness round: F1's fails-without is CI's ASan row (pre-fix run 51955923639; the head's run pending) and the
  local LSan pair above, not a job: LSan needs the LLVM toolchain, whose cold configure and build here took about
  28 minutes, at the edge of `--build`'s 30-minute cap.

- r4b: the clean-load harness, the per-ref builds and delta4.py live in ~/.scratch/xapiand/query-fixed-cost/, not
  the tracked .scratch: a commit there changes the code tree (only docs and .campaign carry evidence), which would
  void the suite bc0cc4 at 4b14c36dd and the lead's queued TSan c15cc3. The jobs record each script's hash. They
  move into the tracked .scratch with the next code commit.
- r4b: the slot race: each measurement and identity job builds its binaries inside itself (`--build`, light, then
  the run at its level) with no `--after`, so no other job can run in the slot between its build and its run. One
  build dir per ref (qfc_build4.sh) makes a later job's build a near no-op.
- r4b: a dirty load is reloaded from scratch (at most 5 loads), never cleaned: the guard (loadstate.sh) is
  unchanged, and only a load it passes is measured.
- r4b: r3's per-change identity reruns use r3's binaries as built (pre-merge pins: qfc_build.sh refuses them at this
  checkout's pins), tied to r3's build 261224-220943-66e39a by the sha256 r3's identity logs printed.
- r5: the reading rule's class count is mine (the review's item 6 names the per-stage test, not how many classes):
  3 of the 4 C-wiki query classes, change 5 on both count classes, change 6 on the floor. Written and committed
  (a5054e954) before any r5 job ran.
- r5: the per-arm clone check compares the corpus index's generation and head only, with loadstate.sh exit 0 on the
  whole directory: the root records commit at each start (dry run), on every arm's fresh clone alike.
- r5: the harness stays in ~/.scratch/xapiand/query-fixed-cost/ (stamp5.sh, delta4.py, submit-r5.sh): a commit to
  the tracked .scratch moves the code tree past the queued identity jobs at 4b14c36dd and the reused suite bc0cc4,
  which the lead ruled stand. Each job's record holds the scripts' bytes.
- r5: the stage-delta job is --for A2 only: the tool refuses --for on an [artifact] criterion (A1's row cites it).
- r4c: the scripts stay in ~/.scratch/xapiand/query-fixed-cost/ (hashes above and in each job's record), not the
  tracked .scratch: a commit there moves the code tree past the queued identity jobs and TSan c15cc3 at 4b14c36dd.
  They go into the tracked .scratch with the round's next code commit, or now if the lead rules so.
- r4b: change 6 acts on a missing-id GET, so its cut is read from the floor class (stamprun.py's default classes
  include it), in delta4.py's every-stage table.
- Lead, 2026-12-24 (msg on the r3 blocks): change 2 option (a) less src/cluster/server.{h,cc} (cert-ca-replace
  holds them); the set adds src/cluster/shard_map.{h,cc}; if the view is reachable only through cluster::Server,
  build condition 1 now and record condition 2's Server half as blocked. Change 4b: the set adds src/manager.cc and
  src/database/wide_search.cc; build 4 whole. Changes 5 and 6 wait for indexing-allocations (handler.cc). The agg
  cells: option (a), already in A3 (five exclusive rounds, the median round decides).
- r3: the test registers by CMakeLists.txt's `tests/test_*.cc` glob (CMakeLists.txt:1881), so no
  tests/test_query_fixed_cost.cmake is needed (an include of one would be a CMakeLists.txt edit).
- r3: idcross.py masks only the top-level object's `took` (N13), and its mutation sequence adds a live
  `number_of_replicas` change on `twitter` with its reads (N13).
- S's split stands on SP (probe overhead 0.5-2 us, 12-22 on phrase); XP's handoff rows are upper bounds.
- The floor is not used as the query fixed cost: 56 of its 136 us are the not-found throw and error response.
- r2: the split is read over each pass's p40-p60 wall band (means kept beside), not per-stage medians, so the stages
  still add up to the band's wall.
- r2: "S now" in the reachability is query-floor-table's strict median on master (five rounds), not this probe's
  s arm (it moved 206.5 -> 250.5 us on phrase/count between r1 and r2).
- r2: the C-logs agg split ran S's and X's arms as two strict jobs (strict's 10 minutes); it is a split, not A3's
  table.
- r2: the identity tool's mutant is a binary patch of the one `aggregations` literal (re-signed ad hoc), not a
  source build: one response byte changes, nothing else.
- Failed jobs: 261224-205018-4b5613, 261224-205019-6724ac, 261224-205021-3d2643 (argument bug, resubmitted);
  261224-205404-11cdfa (MessagePack took not masked, fixed).
