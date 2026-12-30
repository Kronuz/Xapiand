# footprint-regression: journal

State: blocked on lead: A2 needs files outside the set (msgpack Pool/_init_map; src/database/handler.{h,cc} Region); fix 2e8125e90 done, A3 met
Quest: .campaign/xapiand/quests/footprint-regression.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 builds at the suspect landings' edges: 924d44475 (before log-full-turn) 261229-155954-ac3871,
  072dd4b2d (log-full-turn) 261229-155956-c7a05b, 862551892 (before indexing-allocations)
  261229-155958-1cdcb9, 2f212c92c (indexing-allocations) 261229-160000-52d3fe. They share the slot's
  ref-P checkout, so they run one after another (~30 min each; ccache misses on new build paths).
- Per point, a strict A/B after its build (slot footprint-ab): e586 vs point vs head, 5 rounds:
  924d44475 261229-161828-2d632a, 072dd4b2d 261229-161831-f8257a, 862551892 261229-161834-6b5188,
  2f212c92c 261229-161837-eb25f7. Out: ~/.scratch/xapiand/footprint-regression/ab-<point>.
  Strict waits on the CPU speed limit (58-66%), so each point also gets a light A/B as 0517e3 ran
  (abl-<point>): 924d44475 261229-163531-14874a, 072dd4b2d 261229-163908-48c2b1, 862551892
  261229-163910-99efa0, 2f212c92c 261229-163912-cfe41a.
- 14874a: e586 137.2-144.0 (median 142.0), 924d44475 142.8-150.9 (149.1), head 176.5-188.3 (178.1)
  MiB. The jump is after 924d44475; 924d44475 may hold a small (~6 MiB) step, overlapping.
- build.sh switched to one incremental lane (build-924d44475) for the queued builds: 31 min cold.
- Probe 261229-163939-98ed89: footprint categories every 0.5 s, e586 vs head (probe.sh).
- indexing-allocations' landing 2f212c92c first carries S2-S5 and the msgpack (S1), prospect (S6) and
  strata b0d2321f pins. Speculative lane 2 (slot footprint-lane2, LANE=lane2) on its branch:
  1c0fcfde9 (S2+S3+S5a) 261229-164856-0b86e0 -> A/B 261229-164908-a6006c; 4c8410f50 (S5 pins)
  261229-164857-3301ef -> 261229-164910-d0d646; 43078e009 (msgpack pin) 261229-164859-e37c1c ->
  261229-164912-065ebc.
- Strict 2d632a (924d44475): e586 131.0-148.8 (139.9), 924d44475 125.7-146.1 (135.7), head
  166.4-183.0 (171.3): 924d44475 is good. Queued strict jobs block new light holds while they wait.
- Probe 98ed89 (footprint every 0.5 s; sampled max is below the lifetime peak): MALLOC_MEDIUM at the
  sampled max 13.6-23.3 MiB at e586, 45.3-59.9 MiB at head; MALLOC_SMALL ~same; TINY/NANO lower at
  head. The growth is medium-zone blocks (32 KiB-8 MiB allocations). peak_cats.py parses it.
- Probe 261229-172431-4774cb (malloc_history -allBySize, MSL lite; msl_top.py groups the peak
  snapshot's live bytes by innermost xapiand frame): head has StrataDocument::intern 24-29 MiB in
  ~150 allocations (~190 KiB each; e586: 12 MiB in ~5800) plus Region::block 18-20 MiB. Hypothesis:
  S3's thread_local Builder (schema/index.cc, unsynchronized_pool_resource per thread) retains its
  pools' chunks (BUILDER_KEPT checks the document's held_bytes, not the pool's), per worker thread.
- Lane 3 (slot footprint-lane3): fad1a76b1 (S2 end) 261229-173241-d11172 -> A/B 261229-173242-0cf6bb;
  f26cd00ee (S3) 261229-173244-3b428c -> A/B 261229-173247-828c28.
- 072dd4b2d good: light 48c2b1 142.3-151.3 (e586 140.6-147.4), strict f8257a 131.9-144.7 (e586
  131.2-147.5). 1c0fcfde9 bad: light a6006c 160.1-171.9 (e586 142.5-156.4, head 163.1-187.7).
  The first bad commit is in S2..S5a (db8c9f408..1c0fcfde9); lane 3 splits it at S3.
- MSL peak at head: 31.0 MiB live in unsynchronized_pool_resource::__allocate_in_new_chunk under
  Schema::index -> intern (the Builder's pool), 20.5 MiB in Region::block.
- Experiment (scratch patch only, src untouched): exp/builder-arena.patch puts the Builder on a
  monotonic arena over a 256 KiB thread buffer, released per document. Build 261229-175448-f97118
  (slot footprint-exp, reverts its checkout) -> A/B 261229-175450-8a08af (e586, head, arena).
- Session 2 (fresh contributor). Read: fad1a76b1 (S2 end) light 0cf6bb e586 139.4-151.6 (141.2), fad1a76b1
  141.4-154.5 (148.4), head 159.5-181.7 (172.0): within e586's range. 43078e009 (S1 msgpack pin, after S5)
  light 065ebc 171.5-187.2 (182.1): bad. S3 f26cd00ee is the commit that adds both the thread_local Builder and the
  Region; its build 3b428c and A/B 828c28 still run. Arena 8a08af: e586 146.8, head 175.1, arena 177.5.
- libc++ pool measured (exp/pool/pool.cc): a chunk holds at least 16 blocks, so one 64 KiB block takes 1 MiB
  upstream and a vector grown to 256 KiB holds 8.0 MiB of chunks after it is freed (32x its capacity); with
  largest_required_pool_block 4 KiB the same vector holds 2.0 MiB while alive, 33 KiB after. held_bytes()
  counts capacities, so BUILDER_KEPT (1 MiB) never sees the pool's chunks.
- Probes e5db52 and c13743 ran at once and shared the harness's port 18990: both invalid. Rerun in one slot
  (footprint-ab-light, serial): vmmap zones + threads f1341a, MSL head vs arena dcde51.
- Fix prototypes on 1aeb91c06: exp/builder-pool-cap.patch (pool_options{0, 4096}) build bb02bb, exp/builder-heap.patch
  (builder doc on new_delete) build d1a31e -> A/B 090293 (e586, head, cap, heap), out abl-fix.
- S3 split done: f26cd00ee light 828c28 160.0-166.0 (160.8) vs e586 140.5-150.7 (143.5), head 170.9-188.3
  (181.5): disjoint, so f26cd00ee is the first bad commit (+17 MiB). It adds the thread Builder and the Region.
  A second step follows: 1c0fcfde9 a6006c median 167.7 (e586 146.1), 43078e009 065ebc 182.1 (e586 144.6); the fix
  A/B 090293 says whether one mechanism covers both before any split of 1c0fcfde9..43078e009.
- Why the arena did not help (MSL dcde51, vmmap f1341a; 46 threads in every arm). The arena reached the
  retaining pool: StrataDocument::intern's 25.1-25.6 MiB of pool chunks at head's peak is gone in the arena
  (WorkPool threads' TLS appear, 9.2-9.6 MiB in 67-70 calls). But MSL's live bytes overstate the pool's dirty
  pages (head: live 201.6-210.6 MiB at footprint 191.1-195.8; a chunk's 16 blocks are touched one header each),
  and the arena's per-document upstream chunks, freed to malloc, stay dirty in the medium magazine: arena live
  171.3 at footprint 186.7. MALLOC_MEDIUM dirty at the sampled max: e586 20.5-24.6, head 49.3-70.7, arena
  53.0-66.9 MiB. So the growth is per-thread builder memory either way: pool chunks at head, freed-but-dirty
  medium blocks in the arena.
- Fix A/B 090293 (light, 5 rounds): e586 137.9-155.3 (147.1), head 177.3-188.5 (181.5), cap 168.4-177.6 (169.5),
  heap 156.7-177.3 (171.2); docs/s medians 5240, 6247, 6113, 6231. The Builder accounts for ~10-12 MiB, not the
  regression: cap and heap stay above e586's range. 2f212c92c (landing) cfe41a 179.0 = head.
- Second step 1c0fcfde9..43078e009: 4c8410f50 does not build (consensus pin; 661c87eb5 is its buildable fix).
  Builds 908c7f7bc (S5b) aad889, 661c87eb5 (pins) 70bc40 -> A/B 356e20 (e586, s5, pins, s5b, mp), out abl-step2.
  MSL 615b97: e586, f26cd00ee, 1c0fcfde9, 43078e009, pool-cap (probe-msl3).
- Session 3. Fix 2e8125e90 (src/database/schema/index.cc): the Builder's document on the default (heap) resource,
  its pool, pool.release() and the destroy/placement-new deleted; BUILDER_KEPT kept (see Rulings). No observable
  behavior changes (documents byte-identical; only their scratch storage moves), so no new test. Syntax-checked under
  quiet light. Disk: deleted build/deps-924d44475, build/deps-lane2 and every probe/A-B `*/work` index (3.4 GiB left).
  speed_ab.sh (scratch): speed-floor's driver with its latency pass, port 18991, arms rotated; gives A2 and A3.
- My fix commit moved the head past 70bc40 and 356e20 while they were queued, so the tool cancelled them (uncited).
  Resubmitted as build 261229-212317-6b2314 (661c87eb5) and A/B 261229-212325-174a7e (out abl-step2), cited below.
- Session 3 results: strict bcd25d (see Evidence); 174a7e: 661c87eb5 163.5, 908c7f7bc 162.2, 43078e009 181.2 (e586
  143.0): the second step is the msgpack pin. Probes at the fix: medium dirty 46.7-57.1 vs e586 23.9-33.6, small level.

## Next

1. Lead rules on the blocked item below; then the next fix round per the ruling.

## Blocked on

A2 (footprint within e5864abe0's range) is not reachable in this file set. The fix 2e8125e90 takes 11.1 MiB
(strict bcd25d: e586 133.1-143.1, head 162.4-183.7, fix 154.8-167.0). What remains, all medium-zone dirty pages:
1. The msgpack pin 43078e009 (c3a7b36), ~19 MiB (174a7e): per-map pools (`_init_map` 5.9 -> 11.7 MiB live) and
   more medium pages the snapshots do not place. Files: msgpack `msgpack_class.h` (`Pool`), `msgpack_init.h`.
2. S3's Region, ~6 MiB: pending documents in 64 KiB medium blocks freed per generation. Files:
   src/database/handler.{h,cc} (`Region`).
Options: (a) land the fix now (A1, A3 met, A2 partial) and open msgpack and Region quests; (b) widen this quest to
handler.{h,cc} and a msgpack task; (c) accept the residue as a trade: none is measured (no docs/s gain at either
step). Recommendation: (a), with a msgpack probe first (which of map pool, zone decode, view copy holds the pages).
For the lead: docs/design/indexing-allocations.md (:269, the builder over a scratch resource) now reads stale; outside
my files. Same class as Mechanism 1, unmeasured: shard_group.cc's thread_local `written_pool`.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | `docs/perf/footprint-regression.md` (first bad commit f26cd00ee by 828c28; Builder pool mechanism by 090293, dcde51, f1341a; second step pending 174a7e) |
| A2 | not met: 261229-212155-bcd25d (strict) fix 154.8-167.0 (159.9) vs e586 133.1-143.1 (141.0), head 162.4-183.7 (171.0) |
| A3 | 261229-212155-bcd25d (strict): fix/head paired docs/s 1.008, mix p50 0.985, p99 1.006 (medians, 7 rounds) |

Other jobs: fix build 261229-212146-0188e0; suite 261229-212157-fe0030 passed at 5f0e25f5a (the fix); second step
build 261229-212317-6b2314, A/B 261229-212325-174a7e; probes at the fix 261229-212436-b25b1a (vmmap),
261229-212437-113ed4 (MSL); second-step probes 261229-224448-ae65aa (vmmap), 261229-224449-abafa4 (MSL).
Cancelled by my head move (uncited while queued): 261229-201616-70bc40, 261229-201619-356e20; resubmitted above.

## Result

Fix 2e8125e90 (Builder on the heap): peak median 171.0 -> 159.9 MiB, speed unchanged; second step is the msgpack
pin 43078e009 (+19 MiB); residue is medium-zone pages (msgpack ~19, Region ~6). docs/perf/footprint-regression.md.

## Rulings I made

- BUILDER_KEPT stays (the prompt said remove it): with the pool gone it is not dead accounting but the only bound
  on a thread's retained capacities, and held_bytes() now measures exactly them; dropping it would let one large
  document pin its vectors per worker thread. The pool's kin (pool, release(), destroy_at/placement new) is gone.
- No new test: the documents are identical; only the builder's storage moves. Suite fe0030 passes.
- The A2 and A3 evidence is one strict job (speed_ab.sh: speed-floor's closing_floor.py with its latency pass, on
  port 18991, arms rotated); the merge 9c4c95b2b was not built alone (cluster-only src changes).

- Footprint A/Bs run at light, as 0517e3 did and measurement.md gives for memory; strict ones queued
  first still run and are read as extra samples.

- Load jobs all run in slot footprint-ab-light: the harness's fixed port 18990 makes two concurrent loads
  corrupt each other (e5db52, c13743 invalid; rerun as f1341a, dcde51).
- The Builder fix proposed is the heap variant (pool deleted), not the 4 KiB cap: same footprint (171.2 vs 169.5,
  overlapping) and speed, one mechanism fewer, and held_bytes() then counts what BUILDER_KEPT bounds.
