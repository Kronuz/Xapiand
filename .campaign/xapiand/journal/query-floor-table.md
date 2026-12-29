# query-floor-table: journal

State: ready for review (final table on master in docs/perf/query-floor-wiki.md; the 0.8x misses carry to query-fixed-cost, D230; C-logs identity 261224-185404-64369c pending)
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
- r1 read: every timing job ended exit 0 (logs round 1 from the rerun c5ee09); docs "Final table on master" written
  from `$T/tread.py` (medians and ratios), `$T/table.py` (the doc's tables, ratios in words) and closing_floor.py report
  at SF (extracted to `$T/sf/harness` from Xapiand:37f4fec42: `$Q/refs/SF` is now at another commit). A3 not met.

## Next

1. Lead: review the table; read the C-logs identity 261224-185404-64369c when it ends (a difference is a finding).
   Then the owner's choice (quest Outcome): accept the measured table or open a design quest for the per-request
   fixed cost. `$T/tread.py` and `$T/table.py` are uncommitted scratch the doc cites: keep them if the worktree goes.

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
| A3 | `docs/perf/query-floor-wiki.md`: "Final table on master" (the timing and identity jobs are cited there; earlier row moved below) |
| earlier: the table's jobs | 261224-160947-15c902, 261224-165754-c5ee09, 261224-160955-7c9134, 261224-160959-dbd435, 261224-161003-094045, 261224-161008-81eb52, 261224-161012-683ca2, 261224-161015-bef3de, 261224-161019-cadb31, 261224-161023-dc211e, 261224-161027-d6b7bb, 261224-161031-0d0d33, 261224-161035-99dfc1, 261224-161039-96c1a5, 261224-161044-e36905 (strict rounds: C-wiki before/after/aa; C-logs before+after; C-logs A/A), 261224-161048-c4439b, 261224-161052-024144 (exclusive finals C-wiki, C-logs); identity C-wiki 261224-160937-b334f5 (876 responses, 0 differ), C-logs 261224-185404-64369c (pending); table: `docs/perf/query-floor-wiki.md` "Final table on master". Result: not met (see Result) |
| (build) | before 261224-160907-75916a (bin/xapiand-S-1361d2b00); after's binary from 261224-125430-5418a6 |

Examined, not evidence: 261224-160951-311af6 (C-logs round 1, exit 124: quiet's CPU speed limit at 72%; rerun as
c5ee09); 261224-160942-739ce9 (C-logs identity, exit 125: its build slot moved; the lead's rerun is 64369c).

## Result

docs/perf/query-floor-wiki.md "Final table on master". A3 not met on master (after = Xapiand:5507a4064):
- C-wiki at the strict median: and/count p50 5% slower than X, and/search p50 14% slower, phrase/count p50 13%
  slower, phrase/search p50 8% slower, phrase/count p99 40% slower, phrase/search p99 1.15× faster (short of 1.25×).
  The exclusive final: and/count 11% slower, and/search equal, phrase 1.13× and 1.06× faster at p50 (misses); p99 meets.
- C-logs: agg_terms/search p50 0.819 and agg_stats/search p99 0.801 of X's time at the strict median (inside their
  rounds' spread); the final meets every cell. term, or and agg_histogram meet by 1.6-9.4×.
- Before -> after: no cell resolves a change past the A/A (src differs only by the node walk). Against r5's rounds
  S reads slower against X on phrase (before/X 33-35% slower here, r5 master/X 1.02-1.04× faster); master changed 12
  src files between them, which these rounds do not separate from host state.
- The gap is the per-request fixed cost (r4, r5's stage split, r6 p8, change 5 reverted): latclient's missing-id GET
  is 54-67% of S's time on and/count and phrase/count, within 0.01-0.05 ms of their 0.8 X targets.

## Rulings I made

- After's binary is `bin/xapiand-S-908ef1c2a` (query-floor-wiki's job 5418a6 built it with buildq.sh at
  Xapiand:908ef1c2a): `git diff 5507a4064 908ef1c2a -- src CMakeLists.txt cmake` is empty, so the landing's own build
  would be the same code; no rebuild. The before build runs in query-floor-wiki's warm slot (landed, idle).
- Identity runs at light, not strict: it times nothing (responses compared, timing keys dropped).
- The doc's verdict per cell is the median of per-round ratios (S over the X run beside it), as r5's tables; the
  cut is 1 - 0.8/ratio. Where pooled medians disagree (agg_terms p50: S 78.6 ms under 0.8 X's pooled 84.2) the doc
  says so and keeps the per-round verdict.
- No new timing job: every number the table needs came from the queued round.
- Every A3 job carries `--inputs 'harness/latency/*'`: its code is the harness and the named binaries, so docs and
  journal commits on this branch do not supersede it.
