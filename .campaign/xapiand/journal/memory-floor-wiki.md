# memory-floor-wiki: journal

State: waiting on jobs 261222-130734-55b2bc, 261222-130841-25523a (F1 test at 056b92ef7 and its fails-without at mutant 80d91a6db)
Quest: .campaign/xapiand/quests/memory-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A3 at option 2 (`a3/c-logs` combined from c-logs-r1..3, reports `a3/c-{logs,wiki}.report.txt`): C-logs p99
  agg_terms/search misses at head (S/X 0.897, head/master 1.284 in 2 of 3 rounds) and meets at master (0.692): a lost
  verdict. C-logs docs/s head/master 0.923 (0.922-0.925; head 13.4-13.6k, master 14.55-14.7k every round; at fix 1b
  1.028): real, the A2 driver's 0.921 agrees, well past the A/A band. C-wiki: no lost verdict (head meets p99
  and/search, term/count where master misses), docs/s 1.027, peak_rss 0.725, but disk_bytes 1.150 (0.586 S/X).
  Hypothesis: the held-bytes bound flushes a 1,000-doc request in several small batches (master: one at close).
  Probe Xapiand:d4fc7bc8e (branch memory-floor-wiki-probe-bound in the scratch mutant worktree, never land): bound
  from `XAPIAND_PROBE_PENDING_BYTES`, a line per flush in `XAPIAND_PROBE_LOG`. `bound.sh` (dry run passed): master and
  the probe at 4, 8, 16 MiB and no bound, load only, 2 rounds, rotating: 261222-082853-3bc990 C-logs,
  261222-082854-04b0be C-wiki (`.scratch/.../bound/<corpus>`).

- Probes done (exit 0). Sweep 3bc990 / 04b0be (load only, 2 rounds; docs/s, flushes per load):
  C-logs master 14,840 / 14,477; 4 MiB 13,384 / 13,482 (595 flushes, 362 lines, 54 KiB data each, 13.0 KiB held a
  line); 8 MiB 13,889 / 13,721 (400); 16 MiB 14,822 / 14,029 (200); none 14,856 / 14,295 (200 = one per request,
  master's shape). C-wiki (18.3 KiB held a doc): 4 MiB 6,937 / 7,008 (222), 8 MiB 7,316 / 7,410 (141), 16 MiB
  7,012 / 7,120 (95), none 7,158 / 7,332 (50), master 7,192 / 7,208: no speed cost. Cause: the flush count (each a
  proposal waiting on the group's syncs, ~3 ms wall each at 4 clients), not the held count. Mid-request flushes
  left 220-223 vs 191 MB disk in 4 of 6 C-wiki runs (A3's disk 1.150). Footprint at 8 vs 16 MiB (abx, 3 rounds,
  `abx/p816`): C-wiki 261222-085432-edc790 8 MiB 116.8 (X 131.2: 0.890), 16 MiB 137.7 (1.050, misses); C-logs
  261222-085433-03be71 8 MiB 110.6, 16 MiB 111.1 (X 135.5), docs/s 14,068 vs 14,605. Perf note: "Fix 2, measured",
  "The bound's flushes cost C-logs 8% of its indexing" (Xapiand:e03090cf7).

- Step 7 (fresh contributor, 2026-12-22): master merged (Xapiand:917f88518, cluster files only). Lifecycle table
  below (Xapiand:7958bd500). Probe Xapiand:f4a9fdca8 (branch memory-floor-wiki-probe-pipe, scratch worktree
  `probe-pipe`, never land; on d4fc7bc8e's env bound and flush log): `XAPIAND_PROBE_PIPELINE` runs apply_run's
  rounds beside the flight (`when_all` with the apply in a counted task), joining at the next bound, a schema offer
  and the run's end. Jobs, no --for: 261222-093328-e0c89f (light: test_memory_floor* and test_loop_yield with the
  pipeline on), 261222-093337-16c6be (strict, after it: `bound2.sh`, C-logs, master / s4 serial 4 MiB / p4
  pipelined 4 MiB / none, 3 rounds, `.scratch/.../bound2/logs`). Decides: p4 recovers >= half of s4's loss.

- Step 8 (fresh contributor, 2026-12-22, Decision Xapiand:f6eb04730): the pipelined-flush probe dropped (its code
  stays on probe branch memory-floor-wiki-probe-pipe only). Two in parallel: (1) profile 261222-101256-0cc15a
  (strict, no --for, `prof.sh`: probe d4fc7bc8e at 4 MiB and unbounded, C-logs, rounds 1-2, `sample` on each
  xapiand for its life, `.scratch/.../prof/logs`), diffed by function for the per-flush fixed cost; (2) the 8 MiB
  bound at Xapiand:062c21e26 with test `test_the_default_bound_holds_8_mib_per_child`, mutant Xapiand:ff04657fe
  (branch memory-floor-wiki-mutant-8mib in the scratch mutant worktree, 4 MiB: the test must fail).
  Jobs at Xapiand:aa42f704a (code 062c21e26), M = master Xapiand:47526bacf: test 03e5a8, mutant 66e1cc; A2 footprint
  8839d0 C-wiki, 8e326e C-logs (`abx/b3-*`); A3 8d9456 C-wiki rounds 1-3 x 10, 5991b0 / 8a4040 / 9aefb1 C-logs
  rounds 1 / 2 / 3 x 5 (`a3/b3-*`); suite 9a4e44.

- Profile done. 0cc15a failed (its own wrapper sampled the `--version` run only; superseded). 1d25d9 (harness
  `--profile 40`, exit 0): 4 MiB 1,183 flushes vs 400, +3,153 CPU samples (4.0 ms per extra flush); strata merges
  (`merge_layout` under `basic_index::schedule`) 5,204 vs 3,625 = 50% of the extra, `lookup_key`/`may_hold` 7%,
  syncs 3%, proposals/appends none. Not a cost of the flush in DocIndexer: no 4 MiB fix in the set; 8 MiB is the
  head. Perf note "What a flush costs, profiled", "Fix 2 at 8 MiB". 8 MiB: test 03e5a8 passed, mutant 66e1cc
  exit 8 (at 4 MiB at most 4,041,864 bytes held: `most >= bound - bound / 8` fails); C-wiki footprint
  8839d0 head 115.9 / master 143.9 / X 127.9 (0.906); C-logs 8e326e 104.2 / 106.3 / 136.3 (0.764), docs/s 0.956.
- A3 at 8 MiB (lead's msg: all four exit 0): reports `a3/b3-wiki.report.txt`, `a3/b3-logs.report.txt` (C-logs
  rounds combined in `a3/b3-logs`). No verdict lost on either corpus. C-wiki docs/s 1.016, peak_rss 0.784 (head
  meets, master misses), disk 0.998; C-logs docs/s 1.010, p99 agg_terms meets at both (head/master 0.921). Suite
  9a4e44: only the known cluster_server_departure_voters flake; rerun with `campaign verify` at the head.

## Next

1. Review (lead). Linux memory.peak: pending (lead); no VM started here.
2. Open (strata's, outside the set): segments per checkpoint grow with the flush count; fewer segments or cheaper
   merges would let the bound go back to 4 MiB.

## Pipeline lifecycle (the flush of `DocIndexer::take`'s pending writes)

Held: P = `_pending` (prepared, pended, under the bound); F = the flight, the writes whose apply runs (moved out of
P at a bound). The flight lives inside one `apply_run` (a `when_all` of its apply and the run's next rounds): it
never outlives the run, the take, or the DocIndexer. A run ends at a stored-read object or at the batch's end.

| state | P | F | what a lookup answers |
|---|---|---|---|
| idle | empty | none | nothing pending: a stored read sees every earlier write |
| preparing | < bound | none | `_pending_terms` = P's keys |
| applying | empty | running | P's keys none; F's writes land in input order, then F joins |
| both | < bound | running | `_pending_terms` = P's keys only; F's keys are not in it (the run joins F first) |

| event (trigger) | idle | preparing | applying | both |
|---|---|---|---|---|
| pend, under bound | preparing | preparing | both | both |
| pend reaches the bound (`pend` true) | -> start F = P: applying | same | join F, then start F = P: applying | same |
| round changes the schema (`accept` would offer) | offer | offer | join F, then offer | join F, offer |
| run ends (stored-read object, batch end) | - | pend the rest (stays P) | join F: idle | join F: preparing |
| update of a pending id / other stored read (`take_one`) | prepare | apply P, then prepare | (cannot: run joined F) | (cannot) |
| close (`take(close)`, `commit`) | - | apply P: idle | (cannot) | (cannot) |
| a write fails (slice throw, placement, stale) | - | recorded as its object's result | same, in F's apply | same |
| F's apply throws (cancel at a checkpoint, a flush chore) | - | - | rounds end, join, rethrow from the run | same; P kept, the take throws |
| rounds throw (a pull chore) | - | rethrow | join F (its writes recorded), rethrow | same |
| request cancelled (token) | - | checkpoint throws | as F's throw | as F's throw |

What each join guards: the next bound's, write order of one id (F's writes before P's, one flight at a time); the
schema offer's, changes commit after the writes prepared on the old schema (one turn per task); the run's end,
read-your-writes for a stored read and the close's durability (the closing apply and commit see F written), and
F's error surfaced in the take that started it. Turns: F runs in a task of its own (`engine::counted`), so the run's
schema reads hold a turn of their own; on the serial path (no reactor) nothing pipelines.

## Blocked on


Nothing. The options (pipeline, 8 MiB, accept) are answered by the lead's Decision Xapiand:6d4ff19ee: pipeline,
8 MiB the fallback. Gate dacf41's test_index_delete_http failure (foreign-schema DELETE race, a PUT path) is pre-existing,
the lead's, as flake-hunt 261217-065318-8f1959 and query-floor 261217-101231-cb65fe.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A2 | F1: 261222-130734-55b2bc (test at 056b92ef7; local run 34 checks pass: 40 short writes hold 473816 >= 344000, long 1014488 >= short + 40 * 1423), fails-without 261222-130841-25523a (mutant 80d91a6db, pend drops held_bytes()); 261222-101349-03e5a8 (passed at d9829fdbe77b; ignores docs-only docs/perf/memory-floor.md), 261222-101354-8839d0 (measured at d9829fdbe77b: C-wiki head/X 0.906), 261222-101356-8e326e (measured at d9829fdbe77b: C-logs head/X 0.764); fails without: 261222-010732-5d23bd, 261222-015657-e6c439, 261222-015659-508652, 261222-052530-e5c583, 261222-101351-66e1cc; Linux memory.peak: pending (lead) |
| A3 | 261222-131408-d4c31a (C-wiki rounds 1-3), 261222-131412-780eba, 261222-131417-8e1906, 261222-131421-6baca6 (C-logs rounds 1-3), at 75f155258c16: no class goes from meets to misses; misses to meets: C-wiki p99:and/search and peak_rss, C-logs p50:agg_terms/search (lead's per-class diff of the head and master D198 tables). Same code as 8d9456/5991b0/8a4040/9aefb1 (d9829fdbe77b, which agree). Noise at equal code: C-wiki p50 phrase head/master 1.04 in 8d9456 and 1.24-1.27 here, disk_bytes 0.998 vs 1.146 (its range is 0.998-1.146 in both: a merge done or not at measurement) At the merged head 5afaf12ec (a816f6 C-wiki, 936c4f/1228f4/43fa92 C-logs): C-logs keeps every verdict (peak_rss misses to meets); C-wiki p99:and/search goes meets (master S/X 0.705) to misses (head 0.881), both ranges straddling 0.8. Three runs at the same server code give head S/X 0.701, 0.754, 0.881 and master 0.703, 0.815, 0.705, head/master 0.897, 0.986, 1.137: a class on the line, not a loss (lead). |

Other jobs: profile 261222-101755-1d25d9 (done), 261222-101256-0cc15a (failed: its sampler caught `--version` only); suite 261222-101413-9a4e44 (failed only cluster_server_departure_voters, 8 of 20 rounds, test_cluster_node.cc:763: a known flake, passes 5 of 5 alone at master 261222-115032-64c796, the class root-leave3-tsan fixes); option 2 at 7b894bae8: A2 test 261222-052527-ceef20, mutant 261222-052530-e5c583, footprint 261222-052534-fa7fbe, 261222-052537-c1767a, A3 261222-052540-dcb1f3, 261222-052544-857d1a, 261222-052547-79b579, 261222-052550-04c675 (superseded by 8 MiB); probes 261222-082853-3bc990, 261222-082854-04b0be (bound sweep), 261222-085432-edc790, 261222-085433-03be71 (footprint at 8 and 16 MiB); gate 261222-052554-dacf41 (failed: pre-existing test_index_delete_http race), attribution 261222-052552-77c418 (option 2); fix 1b test 261222-015654-9c5e21, mutants 261222-015657-e6c439, 261222-015659-508652 (passed, superseded by option 2's code); probes for C-logs head/master 261222-051232-319669 (A/A), 261222-051235-b9a465 (attribution); fix 1b A2 footprint 261222-015701-9d7f34, 261222-015704-6c35fa (failed: abx.sh made no per-arm directory; nothing measured), attribution 261222-015715-ff02e5, gate 261222-015717-2c7dbc (passed). Fix 1a at 417c9252a: 261222-010727-e7a0fd (test, passed), 261222-010732-5d23bd (mutant, failed as it
must), 261222-010759-e0bf87 (C-wiki 1.067), 261222-010803-b9745b (C-logs 0.744), A3 261222-010807-54b702,
261222-010812-1c4611, 261222-010816-311492, 261222-010820-fb587c (superseded, left to run). Earlier: 261221-233258-a93591 (exit 124: CPU speed limit 68%, rows informative), 261221-233306-7c837f and
261221-233307-dc6b30 (skipped behind it), 261221-235858-1de0e0 (attribution, exit 0).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- No StrataDocument change this round: its best in-set saving (exact sizing, ~11 MiB) cannot close 17 MiB and needs
  a handler hook; spent no experiment on it.
- The coordinator's note on a93591 said it hit the 30-minute cap; its log shows the 5 rounds finished in 241.6 s and
  quiet invalidated it for the CPU speed limit. Kept 5 rounds in one ~4-minute job (8701e5 passed).
- Fix 1 frees the parsed body in the run's chore rather than at the prepare: an object prepared in a round can be
  prepared again (a schema change earlier in the round, a refused offer, a schema that gained a script), so its body
  is needed until it is accepted; a body chunk holds a few objects, so the run's end comes soon. The update path
  (prepared on the loop) frees its one body on the loop, beside its loop-run prepare.
- A3 compares head with master (abfd7c7ea) in the same jobs, each against the same X run, so a class's change is
  attributed to fix 1 or to master; C-logs at 5 latency runs (not the driver's 10) to fit one round in a 10-minute
  strict job.
- No 4 MiB fix: the profile puts the per-flush cost in strata's merges and key lookups, outside the file set
  (strata, src/database/shard.cc); the lead's fallback, 8 MiB, is the head.
- Session: a subagent of the lead, not a titled session of its own.
