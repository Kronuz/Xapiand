# memory-floor: journal

State: blocked on lead: A1 attribution in docs/perf/memory-floor.md; widen the file set for A2
Quest: .campaign/xapiand/quests/memory-floor.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

A1 done: docs/perf/memory-floor.md attributes S's peak. Tooling in the home's `.scratch/xapiand/memory-floor/`
(`capture.py` wrapper: phys_footprint timeline, `MallocStackLogging=lite` snapshots with the server stopped;
`run.sh` drives speed-floor's `closing_floor.py` at Xapiand:37f4fec42; `sites.py`, `classes.py` group sites).

Findings: X's real peak footprint is 126-144 MiB (dry run's 79.9 MB was sampled before X's peak); S/X is
1.05-1.08 on C-logs and 1.32-1.44 on C-wiki (3 strict rounds each). S's peak is a spike 0.5-0.75 s into the
load: the four requests' 4,000 documents parsed and prepared at once, at 48-53 KiB live per document, from
fixed-size per-document allocations (StrataDocument reserves, an empty `prepared` MsgPack's 8 KiB zone per
admitted object, a zone per parsed object, engine::Document's deque and map, msgpack's key index).

## Next

1. Lead: widen the file set to src/engine/strata/document.{cc,h}, src/engine/document.{cc,h},
   src/database/handler.cc, src/server/search_views.cc (A2 fixes 1-4, 6); Kronuz/msgpack is a library change
   (fixes 3, 5) if wanted.
2. Lead: the quest's Outcome cites X at 79.9 MB; the measured bar is 126-144 MiB (see doc). Restate if needed.
3. Undisturbed near-peak snapshot rows 261208-172943-7113ff (C-logs), 261208-172946-d5ee2d (C-wiki), queued
   behind other quests' exclusive holds: fold their composition into the doc's "Open 1" when they finish.

## Blocked on

Lead: the file-set widening above (A2 starts there), and whether the Outcome's 79.9 MB baseline is restated.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `docs/perf/memory-floor.md`; footprint rows 261208-153956-0e3494, 261208-153958-55a5da, 261208-161141-1b020f, 261208-161143-6becd3, 261208-161145-c57bb2, 261208-161147-0eeb56; site snapshots 261208-161853-d6231c, 261208-161856-65b737 |
| A2 | not started (needs the file set) |
| A3 | not started |

Other jobs: smoke 261208-152819-16f40c (full MallocStackLogging, cancelled: too slow), 261208-152635-004c29 and
261208-152649-b2860a (cancelled, script fixes), 261208-153954-4cded3 (failed: port held by the cancelled full-MSL
smoke's server, killed by hand; capture.py now has a watchdog), 261208-155035-36ee9d (lite smoke, passed),
261208-152829-eaadbc, -152834-203bec, -152839-13f08e, -152844-d740df (cancelled with that smoke), -g builds
261208-152512-a1d465 (done, unused) and 261208-152516-51c24f (cancelled: symbols suffice).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

1. Attribution by `MallocStackLogging=lite` snapshots with the server stopped, not full logging's high-water
   mark: full logging slowed S's requests to 15 s and changed what the load holds at once.
2. Footprint read from `proc_pid_rusage` (phys_footprint and its lifetime max) at 20-100 Hz and `vmmap`'s peak:
   the same number `footprint` reports, checked against it on a 200 MB test process.
3. Lines cited by reading the source at the measured commits from symbolized frames (Release without debug
   info); each named function has one definition. The -g builds were not needed.
4. Scripts stay in the home's `.scratch/xapiand/memory-floor/` (outside the file set); the doc names them.
