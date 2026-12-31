# footprint-residue: journal

State: waiting on jobs 261231-022318-263fa2 261231-022319-cbada4 (evidence round at 4555da3f5); macOS fbd148 passed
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
  prepares copy each document onto the default resource, so the Region stays empty), builds 261230-123658-b63638
  (head fdbf7ee12) -> 261230-123659-353232, exclusive 261230-123659-3ff74c (head, e586, heapdocs; 7 rounds; out
  ~/.scratch/xapiand/footprint-residue/heap-r4; summary at the log's end).

- Closing round (lead's D246, quest amended: A1 a [decision], A2 below master's, A3 no worse than master): merged
  master dc1676a2f (Xapiand:f396a612f, pushed); the heapdocs A/B 261230-123659-3ff74c in the doc's "Pending documents
  on the heap" (Xapiand:40e412e6c): head 152.2-169.1 (162.1) MiB / 10,303-11,937 (11,684) docs/s, e586 137.6-151.8
  (145.9) / 10,824-11,142 (10,918), heapdocs 154.6-166.0 (159.7) / 9,632-11,825 (11,577); paired vs head e586 mem
  0.879 docs/s 0.937, heapdocs mem 0.984 docs/s 0.983. Not taken. Linux lane (`linux/job.sh`, `linux/vm/measure.sh`)
  now runs master and head only, without the harness umask (the lead: no workaround; umask-state-dirs fixes it).

## Next

1. When the evidence round's jobs end: paste ranges into Evidence; State "ready for review" only if all pass.
2. Linux A2: umask-state-dirs is merged (master 70b46bc1c); if 261231-022318-263fa2 still exits 78, report it.

## Blocked on

- Nothing for the owner: D246 ruled the options this section held (the Region keeps its blocks; pin only).
- Possibly umask-state-dirs: Linux A2 runs the VM's server under Ubuntu's umask 002, which exits 78 at start until
  that quest lands (see Next 2).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [decision] PLAN D246: the Region keeps its blocks (its fix measured 1.012 of master, reverted at Xapiand:fdbf7ee12); the gap's sites in docs/perf/footprint-regression.md "Where the gap's bytes are" and "Pending documents on the heap" |
| A2 | pending: macOS 261230-231711-fbd148 (exclusive, master 70b46bc1c vs head 4555da3f5, 7 rounds; after builds 261230-231532-a81819, 261230-231544-56feec); Linux cgroup memory.peak 261231-022318-263fa2 (rounds 1-4), 261231-022319-cbada4 (5-7), after VM builds 261230-231549-e607bd, 261231-022318-d6d515 |
| A3 | pending: 261230-231711-fbd148 (speed-floor's driver, 3 latency runs: docs/s, mix p50/p99, paired by round) |
| A4 | CI on the pushed head; the last failure (52789678073 at 31092e274: ASan cluster_ca_replace_process_cold-resigning) is pre-existing: master CI 52748894896 and 52688482681 failed the same test |

Other jobs: the round at refs dc1676a2f/40e412e6c (before umask-state-dirs Xapiand:992c3a586): macOS 261230-144326-c4dcb2 passed (head/master peak median 0.986, range 0.931-1.012), Linux 261230-144352-d20293 and 261230-144358-b0947a failed (xapiand exit 78, the shared-directory refusal), superseded by the round above (master 70b46bc1c merged, head 4555da3f5); builds 261230-144309-01d0ef, 261230-144320-6dc9fd, 261230-144341-880248, 261230-144346-d7002c. The heapdocs A/B 261230-123659-3ff74c (passed; in the doc, no criterion) after builds 261230-123658-b63638,
261230-123659-353232; round 2's 261230-042856-b84da6 (ran 5565920c8, superseded) and its Linux chain 261230-043426-564cd0
(failed: the VM was in use) with skipped 261230-043438-b00c6a, 261230-043443-ab7c39, 261230-043500-7eca27,
261230-043506-33e78c, 261230-043513-08e7ff; 261230-040424-4c0104 (the reverted Region fix's mutant, no longer evidence);
round 3's probes 261230-071345-5b952e, 261230-072445-ec1810, 261230-071348-e665f7, relief 261230-080259-89ce91 and its
build 261230-080249-11d3b1, all in the doc; 261230-021457-acae2f (round 1) after 261230-021447-ed7c43; 261230-020632-606321
(cancelled); CI 52729522188 at 5565920c8 failed (async_check on the reverted Region lock; ASan cluster CA tests).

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

Lead, 2026-12-31: macOS A/B 261230-231711-fbd148 (master 70b46bc1c vs head 4555da3f5, 7 paired rounds): peak
footprint ratio median 0.960 (0.888-1.006), RSS 1.017 (0.981-1.083), docs/s 1.001 (0.978-1.085), mix p50 1.063
(0.901-1.208, noisy). Linux 261230-231725-f51c80 failed on a missing ~/fr/stamp-head although build a370ff passed:
the stamp was written right before the VM's power-off stop and never flushed. job.sh now syncs after the stamp;
head build rerun 261231-022318-d6d515 with the measures 261231-022318-263fa2 and 261231-022319-cbada4.

