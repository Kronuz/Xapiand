# indexing-table: journal

State: waiting on jobs 261224-073539-1a8a63 261224-073553-f1045b 261224-073556-d63348 261224-073559-321659 261224-073602-e09cd8 261224-073605-571913 261224-073608-1a8651 261224-065734-115f23 261224-065736-a5f449 261224-065738-870e7f 261224-065741-1fab3c 261224-065743-b4f718 261224-065746-dd275a 261224-065748-26b8aa 261224-065751-8c2b12 261224-065753-36ebd7 261224-065756-f085cd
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
   `table.py linux .scratch/indexing-table/linux/out 5`.
   Linux rows wait on the logs smoke 261224-055241-2daac8 (after build B 261224-055234-b75961).
2. Table into docs/perf/indexing-restructure.md with commits, job ids, host, rerun commands; a Linux loss goes here
   with numbers and stops for the lead (quest Outcome).

- msg (lead, the macOS rows): the first six macOS rows (10eeff, e3f2f2, 0dea97, d324f9, 7af79f, 9df90a, prefix
  261224-0657) exited 125 before measuring: the VM build 261224-055227-0cce1c ran in the same slot
  (xapiand-indexing-table) between the smoke's build and theirs. Resubmitted in their own slot
  xapiand-indexing-table-mac, chained off one macOS build there, each with its own `--build` (a no-op rebuild);
  the VM jobs keep xapiand-indexing-table and build nothing in it. 261224-071315-38c367 is indexing-allocations'
  light job in its own slot (xapiand-indexing-allocations, port 19047, done exit 0): no overlap with these rows.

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
| A6 | pending: macOS (slot xapiand-indexing-table-mac, build 261224-073539-1a8a63; exclusive, 5 rounds each) C-logs ab 261224-073553-f1045b, aa 261224-073556-d63348, sx 261224-073559-321659; C-wiki ab 261224-073602-e09cd8, aa 261224-073605-571913, sx 261224-073608-1a8651. Linux VM (exclusive, one job per corpus and round, arms S B X A): r1 logs 261224-065734-115f23, wiki 261224-065736-a5f449; r2 870e7f, 1fab3c; r3 b4f718, dd275a; r4 26b8aa, 8c2b12; r5 36ebd7, f085cd (same 261224-0657 prefix); then the table in docs/perf/indexing-restructure.md |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Peak memory per phase: the footprint (macOS, capture.py at 100 Hz) or the cgroup's memory.current (Linux, 20 Hz)
  split at the harness's phase times: start, load (create and send), after (commit, settle, stop); index bytes are the
  harness's disk_bytes after settle. The load runs no query phase (`--runs 0`), as speed-floor's rows did.
- macOS rows run in their own slot xapiand-indexing-table-mac; VM jobs in the quest's slot (they build in the guest).
- Jobs at `--commit e5864abe0436`, the landing itself: the quest head's src, CMakeLists.txt and cmake equal it.
