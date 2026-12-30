# footprint-residue: journal

State: waiting on jobs 261230-021447-ed7c43 261230-021457-acae2f 261230-040424-4c0104 (and CI on the branch for build-test)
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

## Next

1. When build 261230-021444-d77b23 ends (still queued at 02:35, deep queue): `campaign verify footprint-residue --for A1`.
2. When build 261230-021447-ed7c43 ends, the mutant, after the suite job (slot `build`, incremental):
   `campaign job submit --quest footprint-residue --for A1 --fails-without --commit 300186cab --after <suite job>
   --build "cmake --build build --target xapiand_test_handler_region" -- ctest --test-dir build -R '^test_handler_region$' --output-on-failure`.
3. When the A/B 261230-021457-acae2f ends: its table (footprint, RSS from r*.json `peak_rss_bytes`, docs/s, p50/p99,
   paired ratios) into docs/perf/footprint-regression.md "The Region" (its "Measured: pending" line).
4. After msgpack-map-pool-footprint lands: its pin, A2's full A/B (e5864abe0, master, fix) and Linux memory.peak.

## Blocked on

Nothing.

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
| A2 | interim only (counts for no criterion): footprint and RSS from 261230-021457-acae2f |
| A3 | 261230-021457-acae2f (strict A/B, master 18e1e8e48 vs fix 7311eadd5, 7 rounds), after builds 261230-021444-d77b23 (master) and 261230-021447-ed7c43 (fix), lane ~/.scratch/xapiand/footprint-residue/build-fr |
| A4 | CI, after the push |

Other jobs: 261230-020632-606321 (master build, cancelled when the head moved).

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
