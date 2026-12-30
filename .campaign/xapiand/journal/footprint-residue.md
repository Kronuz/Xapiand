# footprint-residue: journal

State: waiting on jobs 261230-101405-12275e 261230-101417-f2e5fc 261230-101434-f3d60e (the Region's speed A/B)
Quest: .campaign/xapiand/quests/footprint-residue.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Fix at Xapiand:7311eadd5: a released Region's 64 KiB blocks become process-wide spares, taken before the
  heap by the next regions; spares <= live regions' bytes after every release, none at idle; ASan poisons
  spares. Test tests/test_handler_region.cc. Mutant Xapiand:300186cab (ref refs/mutants/footprint-residue/region,
  its scratch worktree removed): release frees every block.
- Round 1 (Region only; msgpack-map-pool-footprint's pin and A2 come after it lands): find the Region's
  freed-dirty mechanism, fix it (A1), strict A/B for A3, suite, doc row.
- Round 2 (measurement, the lead's pin Xapiand:5565920c8 = msgpack:6893226 + the Region fix): head build
  261230-042826-181ca0 (lane fr, after the fix build); exclusive A/B 261230-042856-b84da6 (master 18e1e8e48, head,
  e5864abe0's binary from footprint-regression; 7 rounds; RSS beside the footprint: `speed_ab.sh` in the home's
  ~/.scratch/xapiand/footprint-residue/); Linux: `linux/job.sh` there (document-gate's VM, one incremental lane
  ~/fr, cgroup memory.peak per server): builds 261230-043426-564cd0 (e586) -> 261230-043438-b00c6a (master) ->
  261230-043443-ab7c39 (head), then exclusive measure jobs 261230-043500-7eca27 (rounds 1-2), 261230-043506-33e78c
  (3-4), 261230-043513-08e7ff (5-6); `linux/dry.sh` is their 1,000-document dry run (passed under quiet light,
  04:42: rows for the three arms, VM 36 GiB free).
- Round 3 (place the ~16 MiB): A/B tables in docs/perf/footprint-regression.md "The Region" (Xapiand:16c10d5f9).
  vmmap probe 261230-071345-5b952e (3 arms, 3 rounds, every 2 s): the peak comes during the load; at the sampled
  maxima MALLOC_MEDIUM dirty is 14.9-50.0 MiB at e586 and 34.8-76.2 at head, SMALL 61.9-84.6 against 63.8-74.8,
  TINY+NANO 11-13 against 5-7: the gap is medium-zone pages, and medium dirty swings ~40 MiB within a run.
- CI 52729522188 at 5565920c8 failed: (a) async_check --strict, two unclassified mutex hits in my Region fix
  (handler.cc:3217 `lock_guard lk(spares.mutex)`, :3299 `unique_lock spares_lk(spares.mutex)`): the row belongs in
  harness/async_allowlist.tsv, outside the file set (Blocked on); (b) ASan cluster_ca_replace_process partition-K5 and
  cold-resigning: cluster CA tests, off this quest's code; master's CI 52587402816 failed the same family
  (rotate-stall), so pre-existing.
- Env probe 261230-072445-ec1810 (light, 5 rounds, loads only): peak MiB e586 134.0-144.8 (139.0), head 154.8-174.1
  (157.4); with MallocAggressiveMadvise=1 e586 53.7-63.5 (59.8), head 73.7-79.0 (75.3); MallocMediumZone=0 e586 173.5,
  head 184.5. About 80 MiB of either peak is freed pages malloc keeps dirty; the gap (head - e586) stays 15.5 MiB under
  madvise, so it is bytes in use, not retention. docs/s at light too noisy to price madvise (head 0.950 paired).
- MSL probe 261230-071348-e665f7 done (2 rounds; snapshots at different load phases, so site rows are noisy): live
  MiB, mean of rounds, e586 / master / head: Region::block 0 / 18.1 / 21.7 against e586's pending documents
  (intern 10.0 + add_posting 3.5 + append_write 1.8 = 15.3), so the Region holds ~6 MiB more for the same documents;
  MsgPack::_init_map 4.1 / 7.4 / 7.5 (the msgpack 6893226 pin does not move it at the peak: tell the lead);
  request body zone 14.0 / 11.9 / 15.7; strata basic_index 17.7 / 13.2 / 24.0 and prospect chunked 11.6 / 7.7 / 14.9
  (phase-dependent). Next fresh step: why the Region's blocks hold 1.4x the documents' bytes (lease tails per
  thread, the 64 B tail floor, generations live longer), with a counter of taken vs used bytes at release.
- Not pushed: CI run 52729522188 is in progress at 5565920c8 (the lead's push); a journal push would cancel it.
  Push with the doc commit that carries the tables.

- Round 4 (lead's ruling, 12-30): the Region fix reverted with its test (Xapiand:fdbf7ee12; src/ and tests/ equal
  master's, the branch carries only the msgpack 6893226 pin); its mutant ref refs/mutants/footprint-residue/region
  stays, no longer evidence. Doc Xapiand:17d5a9a66: the fix as tried and measured, the relief table, and "Where the
  gap's bytes are" (MSL 261230-071348-e665f7 by site, scripts msl_snap.py and msl_gap.py in
  ~/.scratch/xapiand/footprint-residue/r4/). Sites of head over e5864abe0 at the peak: pending documents +9.5 MiB
  (Region::block 21.7 + intern/add_posting 3.1 against e586's intern/add_posting/append_write 15.3; S3,
  f26cd00ee..a9e1c7603); MsgPack::_init_map +3.4 (pin c3a7b36, 43078e009; 6893226 leaves it); body zone +1.7 (same
  pin, level in an earlier probe); TurnLog::stage +1.0 (journal pin unchanged); misc +2.9; index builders +9.6 at
  the peak snapshot but -1.6 at the run's max (phase); journal maps -9.2 (file-backed).
- Speed A/B of the Region site: exp Xapiand:04c5ff6bd (ref refs/exp/footprint-residue/heapdocs, never for landing:
  prepares copy each document onto the default resource, so the Region stays empty), builds 261230-101405-12275e
  (head fdbf7ee12) -> 261230-101417-f2e5fc, exclusive 261230-101434-f3d60e (head, e586, heapdocs; 7 rounds; out
  ~/.scratch/xapiand/footprint-residue/heap-r4; summary at the log's end).

## Next

1. (It waits for every hold: a 12 h TSan light hold, job 261230-010625-b4daf7, runs until about 22:06, so a fresh
   agent picks this up.) When 261230-101434-f3d60e ends: its summary (`fp_summ.py` lines at the log's end) into the doc's "Where the gap's
   bytes are" as the Region site's price (heapdocs/head footprint and docs/s), and into Blocked on.
2. The map-pool site's speed: an A/B needs a msgpack branch reverting msgpack:6f010cc on 6893226 (not cheap: a pin
   build); footprint-regression's light run had the pin's step within noise (9,160 against 9,467 docs/s).
3. Linux A2 waits on the owner's decision below (document-gate's VM lane).

## Blocked on

- Owner (through the lead): A2 cannot be met by the Region fix; the gap is bytes in use. Per site, options:
  1. Pending documents in the Region (+9.5 MiB, S3): (a) keep, A2 amended to "e586 + the Region's ~10 MiB";
     (b) documents back on the heap (one line, exp 04c5ff6bd) if its A/B shows no speed loss; (c) a smaller
     pending bound for region-held documents (PENDING_BYTES 8 -> ~5 MiB per shard), costs batch size.
  2. Map pools (+3.4 MiB, msgpack c3a7b36): keep (one pool per map is S1's design), or a msgpack follow-up.
  3. Relief (malloc_zone_pressure_relief, all zones): 250 ms spacing -8.7% footprint for -4.9% docs/s; every release
     -45% for -15%: a policy, not a fix.
  Recommendation: pending the heapdocs A/B; if heapdocs costs under 2% docs/s, (b) closes most of the gap.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | not met: the Region fix is reverted by the lead's ruling (Xapiand:fdbf7ee12); 261230-040424-4c0104 tested the reverted code |
| A2 | not met (interim): 261230-042856-b84da6 (exclusive macOS, 7 rounds) head 151.6-171.9 (157.5) MiB against e5864abe0 136.9-151.8 (141.2) and master 157.6-173.1 (163.6), head/master 0.960 paired; Linux not run (261230-043426-564cd0 failed: the VM is in use, its 5 successors skipped) |
| A3 | 261230-042856-b84da6: head/master docs/s 0.992 (0.981-1.066), mix p50 1.031, p99 0.995, paired by round |
| A4 | CI, after the push |

Pending (no criterion, for the owner's decision): 261230-101434-f3d60e, the Region's speed A/B, after builds 261230-101405-12275e and 261230-101417-f2e5fc.
Other jobs: round 3's relief probe 261230-080259-89ce91 and its build 261230-080249-11d3b1, MSL 261230-071348-e665f7, both in the doc; probes 261230-071345-5b952e (vmmap) and 261230-072445-ec1810 (malloc env), both passed, in the doc; CI 52729522188 at 5565920c8 failed (async_check: the Region's spares lock, Blocked on; ASan cluster_ca_replace_process partition-K5 and cold-resigning, off this code; master CI 52587402816 failed rotate-stall of the same family); 261230-020632-606321 (master build, cancelled when the head moved); 261230-021457-acae2f (Region only,
master vs 7311eadd5: interim rows for the doc, no criterion), after build 261230-021447-ed7c43.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Reuse over small-zone blocks: a probe (~/.scratch/xapiand/footprint-residue/fp2.c: 8 MiB generations by 4
  threads, freed by a fifth, two live, mixed churn) peaks at 26.6 MiB with 64 KiB blocks and 63-74 MiB with
  8-32 KiB ones (small zone, <= 32 KiB on this host); sizing for the small zone is worse, not better.
- Spares are process-wide (C-wiki's load is 4 clients' RESTOREs of 1,000 docs, one indexer each), bounded by the
  live regions' bytes rather than a constant: they serve regions in flight and vanish at idle.
- Give-back (madvise) not taken: reuse bounds the pages without syscalls or refaults; revisit if A2 falls short.
- Round 4: the two rulings above describe the reverted fix (Xapiand:fdbf7ee12) and no longer apply. The mutant ref
  and the exp refs (relief, heapdocs) stay as records; nothing on the branch uses them.
- The heapdocs A/B leaves master out (exclusive jobs cap at 10 minutes); head fdbf7ee12 is master's src plus the pin.
