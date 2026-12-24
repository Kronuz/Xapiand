# indexing-table: journal

State: ready for review
Quest: .campaign/xapiand/quests/indexing-table.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Session titled by the lead's harness as a subagent (no own session title).
- Arms: after = Xapiand:e5864abe0436 (the landing), before = its first parent Xapiand:1f7e68553 (`--ref base`), X =
  v1.0.0-alpha.11 (macOS speed-floor/build-X; Linux ~/mf/build-X at Xapiand:cfc2a5b80, stamp-checked). Every job runs
  `--commit e5864abe0436`; SF Xapiand:37f4fec42, CH Xapiand:ec4e6d937. Drivers in `.scratch/indexing-table/` (copies of
  indexing-throughput's ab.sh, sx.sh, run.sh, capture.py, sx_summary.py and a6/linux, with the guest dir ~/itab, fresh
  FETCHCONTENT dirs per arm, a resumable build, and the peak per phase plus index bytes added).
- Smoke: macOS 261224-055222-66ed15 (build both arms, ab/aa/sx at 1,000 docs, 2 rounds, both corpora); Linux VM builds
  261224-055227-0cce1c (after) -> 261224-055234-b75961 (before) -> smokes 261224-055241-2daac8 (logs),
  261224-055242-d621d8 (wiki; queued without a chain to logs' smoke: if it meets the VM in use it fails, harmless).
- macOS smoke 261224-055222-66ed15 passed (186 s; both arms Mach-O x86_64, every mode and corpus summarized).
  Linux after build 261224-055227-0cce1c passed (291 s, 1.0.0-alpha.10, fresh ~/itab/deps-S).

## Next

1. When the smokes pass: commit State "ready for review", then the rows tagged --for A6: macOS exclusive ab, aa, sx
   per corpus (5 rounds each, one job each); Linux exclusive one job per corpus and round (arms S B X A, order
   alternated), chained.
2. Table into docs/perf/indexing-restructure.md with commits, job ids, host, rerun commands; a Linux loss goes here
   with numbers and stops for the lead (quest Outcome).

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
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Peak memory per phase: the footprint (macOS, capture.py at 100 Hz) or the cgroup's memory.current (Linux, 20 Hz)
  split at the harness's phase times: start, load (create and send), after (commit, settle, stop); index bytes are the
  harness's disk_bytes after settle. The load runs no query phase (`--runs 0`), as speed-floor's rows did.
- Jobs at `--commit e5864abe0436`, the landing itself: the quest head's src, CMakeLists.txt and cmake equal it.
