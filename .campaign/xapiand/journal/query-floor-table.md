# query-floor-table: journal

State: waiting on jobs 261224-160907-75916a 261224-160937-b334f5 261224-160942-739ce9 261224-160947-15c902 261224-160951-311af6 261224-160955-7c9134 261224-160959-dbd435 261224-161003-094045 261224-161008-81eb52 261224-161012-683ca2 261224-161015-bef3de 261224-161019-cadb31 261224-161023-dc211e 261224-161027-d6b7bb 261224-161031-0d0d33 261224-161035-99dfc1 261224-161039-96c1a5 261224-161044-e36905 261224-161048-c4439b 261224-161052-024144
Quest: .campaign/xapiand/quests/query-floor-table.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- r1: A3's final table on master. Arms: before = the landing's first parent Xapiand:1361d2b00 (built here,
  `$Q/bin/xapiand-S-1361d2b00`), after = the landing Xapiand:5507a4064 (`$Q/bin/xapiand-S-908ef1c2a`, built by job
  261224-125430-5418a6 at Xapiand:908ef1c2a, whose src/, CMakeLists.txt and cmake/ equal 5507a4064's), X =
  `$Q/bin/xapiand-X` (alpha.11, cfc2a5b80, sha256 dc1447f7...). Before and after differ in src only by the resolver's
  node walk (src/index_resolver_lru.*). `$Q` = /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor-wiki,
  `$T` = this worktree's .scratch/xapiand/query-floor-table (outputs).

## Next

1. Queued (`$T/submit.sh`, ids in `$T/jobs.txt` and Evidence): wait for them. A round with exit 124 (CPU speed
   limit) or 125 reruns alone; a failed identity is a finding (results differ), not a rerun.
2. Read with `harness/latency/abread.py` and `$Q/r5read.py wiki|logs`; finals with closing_floor.py report at SF;
   write docs "Final table on master" and the owner's choice below.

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
| A3 identity | before -> after: C-wiki 261224-160937-b334f5, C-logs 261224-160942-739ce9 (light, `$Q/idcheck.sh`) |
| A3 rounds (strict) | C-wiki 15c902, dbd435, 683ca2, dc211e, 99dfc1; C-logs before+after 311af6, 094045, bef3de, d6b7bb, 96c1a5; C-logs A/A 7c9134, 81eb52, cadb31, 0d0d33, e36905 (prefixes 261224-1609/1610: `$T/jobs.txt`) |
| A3 final (exclusive) | C-wiki 261224-161048-c4439b, C-logs 261224-161052-024144 |
| (build) | before 261224-160907-75916a (bin/xapiand-S-1361d2b00); after's binary from 261224-125430-5418a6 |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- After's binary is `bin/xapiand-S-908ef1c2a` (query-floor-wiki's job 5418a6 built it with buildq.sh at
  Xapiand:908ef1c2a): `git diff 5507a4064 908ef1c2a -- src CMakeLists.txt cmake` is empty, so the landing's own build
  would be the same code; no rebuild. The before build runs in query-floor-wiki's warm slot (landed, idle).
- Identity runs at light, not strict: it times nothing (responses compared, timing keys dropped).
- Every A3 job carries `--inputs 'harness/latency/*'`: its code is the harness and the named binaries, so docs and
  journal commits on this branch do not supersede it.
