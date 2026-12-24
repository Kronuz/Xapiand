# indexing-table: journal

State: waiting on jobs 261224-065711-10eeff 261224-065713-e3f2f2 261224-065716-0dea97 261224-065718-d324f9 261224-065721-7af79f 261224-065723-9df90a 261224-065734-115f23 261224-065736-a5f449 261224-065738-870e7f 261224-065741-1fab3c 261224-065743-b4f718 261224-065746-dd275a 261224-065748-26b8aa 261224-065751-8c2b12 261224-065753-36ebd7 261224-065756-f085cd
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

1. When the rows end: `python3 -I .scratch/indexing-table/table.py mac .scratch/indexing-table/mac/rows` and
   `table.py linux .scratch/indexing-table/linux/out 200000|50000 5` (the Linux dirs are CORPUS-LIMIT-rK).
   Linux rows wait on the logs smoke 261224-055241-2daac8 (after build B 261224-055234-b75961).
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
| A6 | pending: macOS (exclusive, 5 rounds each) C-logs ab 261224-065711-10eeff, aa 261224-065713-e3f2f2, sx 261224-065716-0dea97; C-wiki ab 261224-065718-d324f9, aa 261224-065721-7af79f, sx 261224-065723-9df90a. Linux VM (exclusive, one job per corpus and round, arms S B X A): r1 logs 261224-065734-115f23, wiki 261224-065736-a5f449; r2 870e7f, 1fab3c; r3 b4f718, dd275a; r4 26b8aa, 8c2b12; r5 36ebd7, f085cd (same 261224-0657 prefix); then the table in docs/perf/indexing-restructure.md |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Peak memory per phase: the footprint (macOS, capture.py at 100 Hz) or the cgroup's memory.current (Linux, 20 Hz)
  split at the harness's phase times: start, load (create and send), after (commit, settle, stop); index bytes are the
  harness's disk_bytes after settle. The load runs no query phase (`--runs 0`), as speed-floor's rows did.
- Jobs at `--commit e5864abe0436`, the landing itself: the quest head's src, CMakeLists.txt and cmake equal it.
