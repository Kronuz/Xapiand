# footprint-residue: journal

State: waiting on jobs 261230-080249-11d3b1 261230-080259-89ce91 (relief probe; the MSL probe is done, below)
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

## Next

1. Done (see Doing): MSL probe 261230-071348-e665f7 (e586, master, head; 2 rounds, out ~/.scratch/xapiand/footprint-residue/
   probe-msl-r3): live MiB by site and size class at the peak snapshot (`python3 msl_cmp.py <out> e586 master head`
   and `msl_zone.py <files>`, run from ~/.scratch/xapiand/footprint-regression/). The 15.5 MiB gap is bytes in use
   (doc "What the remaining gap is"): name its sites. Prior MSL at 2e8125e90 had Region::block 18.8 MiB live medium
   against e586's pending documents in small allocations (~16.7), so check whether the Region holds more than the
   pending documents (block tails, a generation kept longer) or the gap is elsewhere (msgpack map pools, bodies).
2. When relief probe 261230-080259-89ce91 ends (after build 261230-080249-11d3b1): `python3 fp_summ.py relief-r3 head
   e586 relief0 relief250 relief1000` in ~/.scratch/xapiand/footprint-residue/. It prices giving freed pages back
   (`malloc_zone_pressure_relief` after a Region release, exp Xapiand:41685a85c, ref refs/exp/footprint-residue/relief,
   never for landing as is): footprint against docs/s. Exclusive, so its docs/s counts.
3. Then: a fix in handler.{h,cc} with a bound test and mutant if a site in the file set holds the gap; otherwise
   Blocked on with the numbers and options (relief is a speed-for-memory policy: the lead's).
4. Linux A2 (document-gate's VM is cluster-gate's lane: 261230-042834-405cb1 running there, more queued): resubmit
   the three builds and three measure jobs with --after cluster-gate's VM jobs once the macOS answer is in.

## Blocked on

- Lead: harness/async_allowlist.tsv (outside the file set) needs a row for the Region's spares lock, or CI's
  async_check --strict stays red. Proposed row (tabs):
  `src/database/handler.cc  mutex  (lock_guard lk|unique_lock spares_lk)\(spares\.mutex\)  allow  2  Region's spares
  (released 64 KiB blocks, process-wide): O(1) pop in block(), a bounded push/trim in release(); CPU only, no I/O,
  never held across an await (footprint-residue A1)`. Option: widen the file set to that file and I add it.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | build-test is CI's (ci:Build + unit + smoke) on the pushed branch; fails-without: 261230-040424-4c0104 (test_handler_region at the mutant Xapiand:300186cab) |
| A2 | not met (interim): 261230-042856-b84da6 (exclusive macOS, 7 rounds) head 151.6-171.9 (157.5) MiB against e5864abe0 136.9-151.8 (141.2) and master 157.6-173.1 (163.6), head/master 0.960 paired; Linux not run (261230-043426-564cd0 failed: the VM is in use, its 5 successors skipped) |
| A3 | 261230-042856-b84da6: head/master docs/s 0.992 (0.981-1.066), mix p50 1.031, p99 0.995, paired by round |
| A4 | CI, after the push |

Other jobs: probes 261230-071345-5b952e (vmmap) and 261230-072445-ec1810 (malloc env), both passed, in the doc; CI 52729522188 at 5565920c8 failed (async_check: the Region's spares lock, Blocked on; ASan cluster_ca_replace_process partition-K5 and cold-resigning, off this code; master CI 52587402816 failed rotate-stall of the same family); 261230-020632-606321 (master build, cancelled when the head moved); 261230-021457-acae2f (Region only,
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
