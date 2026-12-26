# query-fixed-cost: journal

State: ready for review (r5: evidence round, no code change; design doc corrected per the architecture review section 4)
Quest: .campaign/xapiand/quests/query-fixed-cost.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- r4b harness, in ~/.scratch/xapiand/query-fixed-cost/ (see Rulings): stamp4.sh (stamp3.sh plus up to QFC_LOADS=5
  fresh loads until loadstate.sh exits 0; every load's size and verdict in load.txt; exit 3 with none clean or any
  other loadstate exit), qfc_build4.sh (at= and sp= as qfc_build.sh, one build dir per ref, each binary's sha256
  printed), delta4.py (delta.py's tables, change 5's schema row added, then every stampread stage so change 6's
  floor rows show; checked on r3/stamps-wiki).
- r4b jobs at 4b14c36dd, each building its own binaries (`--build`, no `--after`): wall 261226-070426-cd48af
  (exclusive; sb = master 3f22590d2, sb2 A/A, sa = head e0a942c58), stage deltas 261226-070428-396160 (exclusive;
  pb = probe before-r4 2070cacf8, pb2 A/A, pa = after-r4 a27610137); identity change 5 261226-070440-4111be (wiki),
  261226-070442-d7cca0 (logs); change 6 261226-070445-8d0929, 261226-070448-bca538; master against head
  261226-070451-ff5190, 261226-070454-daec40. The lead's TSan rerun: build 261226-043010-4fe758 passed, TSan
  261226-043010-c15cc3 queued.
- r4b: r3's per-change identity jobs (changes 1-4) passed at b52842584 but count nowhere (raced, and other code).
  Rerun at 4b14c36dd with r3's binaries (pre-merge pins, so not rebuildable here; their sha256 in the new logs must
  equal r3's: 55d7c63b2 f4593025, b19a26307 59922c70, 70dab7cec 0c5e842f, f1f598b32 2e76a671, e002c3c99 d97b838a),
  no `--after`: change 1 261226-070642-c6f0e8 (wiki), 261226-070645-0084e6 (logs); change 3 261226-070647-4c7cdd,
  261226-070650-b30582; change 2 261226-070653-f7fac3, 261226-070655-77e5df; change 4 261226-070658-e7bf4d,
  261226-070700-d12232.
- r4b results: wall 261226-070426-cd48af and stage deltas 261226-070428-396160 both exit 3: 5 of 5 loads dirty
  each (seg-18.sx 25.8-29.4 MB, id 18 uncommitted; 208.0-211.3 MB), 12 of 12 C-wiki loads at master over S and SP.
  Probes (no --for): H1 261226-071506-4c0893, an idle reopen (15 s, 60 s) changes nothing (the index is never
  opened): false. H2 261226-073322-dc22d8, a reopen with one missing-id GET: the open reclaims seg-18.sx and reruns
  the merge; stopped after 5 s it leaves seg-20.sx; after 90 s it commits (head seg-1, 10, 21; 182.6 MB; no file
  left) but ids 18 and 20 stay uncommitted, so loadstate.sh exits 1 for good. Written in docs/perf/query-fixed-cost.md
  ("The C-wiki load state at master (r4)").
- Lead's converge ruling (2026-12-26, message): A2's stamp deltas and wall, and A3's gating agg cells, on C-logs
  loads that pass the check unchanged; C-wiki rows stated, not gating, on the dirty load with its size and leftover
  named; each measurement builds in its own job, no --after across jobs of different --env; the suite once at the
  landing head. No submission until the design re-check approves. Done for it: stamp4.sh takes --loads N,
  --dirty-ok (runs on the last load and heads delta.md with "DIRTY ... rows stated, not gating" and its leftovers)
  and --classes LIST (stamprun's classes without --env); every delta.md starts with its load's verdict.
  submit-r4c.sh holds the four jobs: C-logs wall and stage deltas (--for A2, clean load, up to 5 loads), C-wiki wall
  and stage deltas (no --for, --loads 1 --dirty-ok). Scripts (sha256 prefix): stamp4.sh af688841f937, qfc_build4.sh
  e8f6b9eab2be, delta4.py f2617dc0da9f, settle.py 11840c4412f0, settleprobe.sh 2c0ebb65365a, submit-r4c.sh
  2faa5e1be492. Not submitted. Still queued from before the ruling: the r4b and r3 identity jobs and TSan c15cc3.

- r5 (lead's second converge ruling, architecture review Xapiand:6b77e9b8d): no code change. Reverted the r4c
  harness: stamp4.sh's reload loop, --dirty-ok, the C-logs gate and settle.py are not used (kept in ~/.scratch only
  as r4's record). New: ~/.scratch/xapiand/query-fixed-cost/stamp5.sh. `load` (in each job's --build, light): loads
  through the checkout's docs/perf/retired-segments-linger/stopdelay.py with the stop held QFC_STOPDELAY=60 s (the
  review's bound), at most 3 loads, gated by loadstate.sh unchanged at exit 0 on the whole data directory; none
  clean: exit 3, no run. `run` (at the job's level): checks the load again, then every arm on an APFS clone of it;
  after each arm's stop the clone must pass loadstate.sh with the load's generation and head (per strata
  directory) or the job ends exit 4. delta.md heads with the load's verdict and each arm's binary sha256.
  delta4.py prints the pre-stated readings below.
- r5 reading rule, written before any r5 number exists (review section 3 item 6). Applied by delta4.py to C-wiki;
  C-logs rows are stated beside, not gating.
  1. Stage: a change's cut is proved on a class when `pb - pa` for its stage exceeds `|pb2 - pb|` for that stage
     (medians of the four passes, same job). The stages: change 1 header replay (X_HDL>X_HDRS; its routing row
     stated beside), 2 gates and records (X_EXP>X_GATE), 3 latency summary (X_SER>X_METRIC), 4 resolve
     (X_GATE>X_RES), 5 schema (X_OPEN>D_SCHEMA, X_BODY>M_SCHEMA), 6 the floor's not-found throw (D_THROW). A change is
     proved when its stage is proved on 3 of the 4 C-wiki query classes (change 5: both count classes, its predicted
     site; change 6: the floor). A change with no proved cut is reverted with its mutant and identity job, or kept by
     a recorded weakening of A2 (the lead's); never by another round.
  2. Wall (no regression): ten C-wiki cells (floor, and/count, and/search, phrase/count, phrase/search at p50, p99).
     Per cell over the four passes paired a-d: a regression is flagged when `sa - sb` is positive in all four and its
     median exceeds the A/A's largest `|sb2 - sb|`; a flagged cell is repeated once in a new job before it counts.

## Next

1. Once the lead's design re-check approves: `sh ~/.scratch/xapiand/query-fixed-cost/submit-r4c.sh`, record the four
   ids under State, `campaign wait` them. Read each delta.md's first line (the load's verdict) before its tables:
   C-logs must say clean; C-wiki says DIRTY and goes in the doc as stated rows. Then docs/perf/query-fixed-cost.md
   (sa - sb beside sb2 - sb at p50 and p99; pa - pb beside pb2 - pb per stage; change 6 in the floor rows) and the
   Evidence rows from `campaign brief`.
2. Read the identity jobs (r4b: change 5, 6, master against head; r3 reruns: changes 1-4, sha256 equal to r3's).

## Blocked on

- Lead: the converge re-check (design) of the 2026-12-26 ruling; `--for`, verify and rerun refuse until it approves.
- Lead, for the ruling (no change made): the C-wiki dirty load is not a static state. Each timed arm opens its clone,
  reclaims seg-18.sx and reruns the merge in the background during its passes (H2), so the stated C-wiki rows carry
  that merge's CPU. Option: settle the load first (one read, then wait for the merge's commit, 90 s in H2): 182.6 MB,
  no leftover file, but loadstate.sh still exits 1 on the uncommitted ids, so it is "dirty" by the check's rule.
  Recommendation: state C-wiki on the settled load, with both verdicts named; it is the state the C-logs-only gate
  cannot see. The defect itself (a running merge's file left at Xapiand's stop despite strata b0d2321f) is the
  lead's hunt row.
- cert-ca-replace (src/cluster/server.{h,cc}): change 2's condition 2. The shard map is reachable only through
  cluster::Server (its Impl owns the cluster::Node whose `shard_map()` it is; no other src/ path names ShardMap), so
  the synchronous "cached, no tombstone" answer needs a Server method beside the view's bit (shard_map.cc:206). Built
  now: condition 1 alone (`IndexGates::quiet()`). Change 4's skip of `Server::shards` in `_impl` waits too:
  `Server::closed()` is not the own-root state `shards` tests (before the start and after the unbind `shards`
  answers unknown, the read refused), so the skip needs a Server method.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 [artifact] | `docs/design/query-fixed-cost.md` (r2: median split, ranked fixed-cost changes, pass_gates fast path and resolver hit with lifecycle table, shares of each gap) and `docs/perf/query-fixed-cost.md`; strict 261224-193625-6f1c97 (r1), 261224-205457-8abc11 (r2 wiki: s, sp, sp0), 261224-205458-4210d3 and 261224-205459-7816df (r2 C-logs agg); light 261224-204943-106a59 and 261224-210822-d00c1e (median reads); builds 261224-193614-609c6b, 261224-193624-3bf0e1, 261224-193615-fb99ff; probe Xapiand:992171d02 |
| A2 | test 261226-001831-7135dc (tests/test_query_fixed_cost.cc, changes 1-6); fails-without at the mutants 261224-220959-618c74 (accept), 261224-221002-51af26 (gates), 261224-221005-4fcd4a (summary), 261224-221009-a1fb74 (resolver), 261226-001848-c5cc3d (schema), 261226-001902-6699a2 (missing); identity across builds (idpair.sh, self-test on), wiki and logs, pending: change 1 261226-070642-c6f0e8, 261226-070645-0084e6; change 3 261226-070647-4c7cdd, 261226-070650-b30582; change 2 261226-070653-f7fac3, 261226-070655-77e5df; change 4 261226-070658-e7bf4d, 261226-070700-d12232; change 5 261226-070440-4111be, 261226-070442-d7cca0; change 6 261226-070445-8d0929, 261226-070448-bca538; master against head 261226-070451-ff5190, 261226-070454-daec40; the cut, pending: exclusive stage deltas 261226-070428-396160 (pa - pb beside pb2 - pb), wall 261226-070426-cd48af (sa - sb beside sb2 - sb), each on a load loadstate.sh passes; the tool's proof light 261224-210820-5b1c3a |
| A4 | suite 261226-032734-bc0cc4 at 4b14c36dd; TSan 261226-043010-c15cc3 (pending; test_query_fixed_cost and test_index_delete under -fsanitize=thread: gates, resolver, the request caches, the delete seam) |

Examined, not cited: r3 identity 261224-221019-7b170d .. 261224-221036-c5eea8 (passed; raced, other code: rerun
above); r3 stage 261224-221107-36efdb and wall 261224-221108-5fc4d6 (void, dirty load); r3 build-chain jobs and
TSan 261224-221134-54a972, 261225-005146-ede92c (other code); r4 identity 261226-001936-b82227 .. -001954-b9b7fa
(raced: `--after` 02664b with 294cbf between); r4 wall 261226-002017-294cbf (exit 3, the guard), probes build
261226-001920-5a7b35 and TSan 261226-002027-dbffbc (exit 125, slot moved), stage 261226-002014-3ee809 (skipped);
suites 261226-002033-00b862, 261226-010238-44c144, 261226-021555-87c86b (timeout; bc0cc4 passed).

## Result

T1 r2: at the median the C-wiki misses are the engine (S/X per query 1.63-2.08); S's server fixed cost is 57-78 us
and changes 1-5 cut 10-15 us: 21-32% of and/count's gap, 15-23% phrase/count, 11-16% and/search, 14-22%
phrase/search, 6-9% phrase/count p99; under 1% and 10-16% of the agg cells' per-round gaps. Docs as A1's row.

T1 r1 (superseded by r2):
T1: fixed cost does not reach the 24-30% cuts. S's server fixed cost is 61-79 us per query; the ranked changes cut
21-30 us (10-15% on and/count and phrase/count). The phrase gap is S's engine stage, 120-128 us against X's 64-66.
S uses twice X's server CPU per request. Docs: docs/design/query-fixed-cost.md, docs/perf/query-fixed-cost.md.
Open: XP's 16-45 us probe overhead over plain X (cause not found); S's extra core by thread.

## Rulings I made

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
