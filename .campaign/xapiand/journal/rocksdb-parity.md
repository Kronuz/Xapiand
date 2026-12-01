# rocksdb-parity: journal

State: ready for review
Quest: .campaign/xapiand/quests/rocksdb-parity.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Launch 1 (2026-11-24): first commit, gap table, one strata-only task.

1. Done: strata:7823c51a adds the lost bound's first-open limit to the design's A2 (item 3), closed
   by detent:journal-bound-first-open (journal:870382d, on journal main through journal:fc5c59b);
   strata's journal pin (journal:9c7e31c) predates it.
2. Done: the gap table below.
3. Task 7 (D9 sorted runs), step 1 at strata:19ddcbd0 (doc strata:faff0726,
   `docs/mechanisms/sorted-runs.md`): `run_merges` maps each candidate (a map point, as
   `schedule()`) and passes its key range to the policy, which already settled disjoint runs
   (strata:1d50e0ab) but never received a range; merging or damaged segments count as occupied
   key space (`candidate::overlapped`). Tests: `background_merge` `sorted_runs` (sequential load
   merges nothing before and after a reopen; a segment across the runs merges them; contents equal
   a tiered twin's), `merge_policy` overlapped case. Mutant branch
   `mutant/rocksdb-parity/no-ranges` (strata:19ddcbd0 with base `index_merge.hh`).
   Light probe (shared host, 1 trial, bodied-only variant): tenx1 fillseq written 210.8 -> 134.2
   MiB (wamp 1.91 -> 1.21), CPU 4.19 -> 2.73 us/op, 275k -> 362k ops/s; random-key rows unmoved
   within noise. Identity (light): fillseq --after readall, get digest eb2a3ad93b05aafe, 1,000,000
   hits on both base and fix.

4. Task 7 step 2 (launch 2), strata:34791d51 (code, tests), strata:e2c18e42 (note), strata:54b4c043
   (probe `bench/kv/probes/rocksdb-parity/runs-readall.sh`):
   - Runs at any size: `run_bytes` is gone; a segment whose range overlaps no other is a run.
     Light probe (`run_bytes = 0` build, shared host): tenx1 fillseq wamp 1.17-1.30 -> 0.575,
     62 segments (one per flush, about 1 MiB each); RocksDB in the same session 0.642, 103 files.
   - Run cap: `merge_policy::max_runs` = 64; past it `cap_runs` merges the key-adjacent window (no
     other segment between, up to the merge factor) writing the fewest bytes per segment removed.
     Simulation, 200 sequential 12 MiB flushes: 60 segments, write amp 1.80 (none at cap 1000).
   - Range index: `key_ranges` (`include/strata/core/key_ranges.hh`): mapped runs by first key,
     binary-searched; the rest (overlapping, unmapped) probed by position. `lookup_key` (every
     upsert's read) and `get` use it; `index_ranges()` rebuilds it after every `segs_` change
     (flush x2, merge publish, checkpoint install, open, close, destroy, warm twins, heal) and after
     `run_merges` maps segments; a list of another length or an unfinished rebuild probes all.
     Debug build confirmed 62 runs of 62 segments after tenx1 fillseq (debug line not committed).
     Without it (the `run_bytes = 0` build) the fill ran 0.3 us/op slower on the writer: every
     upsert's `lookup_key` walked 62 segments.
   - Light probes (3 interleaved, shared host at load 50+): fill CPU 3.29 -> 1.97-2.08 us/op;
     readall after fillseq 369k -> 323-333k ops/s in one session, 390k -> 442k in another: noise;
     the exclusive job decides. Identity: get digest eb2a3ad93b05aafe, 1,000,000 hits, A and B.
   - Mutant branches (each one change on strata:34791d51): `mutant/rocksdb-parity/size-gate`
     (runs need 4 MiB, baeda3b4), `no-cap` (97d5d86b), `no-key-ranges` (find probes all, 6aaa31e3).

5. Suite fix round (lead: full suite 261125-020751-9cf6ff failed 13 of 139 at strata:54b4c043):
   - Real regression, apply_atomic (commit alloc N=120-122: retry broke the docid invariant):
     `index_ranges()` ran after the `segs_` change and its `bad_alloc` escaped, leaving a flush
     half done and the commit unfenced. Fix strata:8888ecf2: `index_ranges()` is
     noexcept; a failed allocation leaves the ranges unfinished (lookups probe all). Class: every
     `index_ranges()` call site follows a `segs_` change (flush x2, merge publish, checkpoint,
     open, close, destroy, warm, heal, run_merges); noexcept covers all. Test that fails without:
     apply_atomic (failed in 261125-020751-9cf6ff, passes locally after).
   - Old merge shape (tests that force tier merges with segments_per_tier 2 / floor 1 over
     ordered keys, now runs): write_buffer, reclaim_backlog(+_mapped), defer_io(+_mapped),
     shared_read(+_mapped), catalog_host, warm and index_prereq (cold_hooks fixture). New
     behavior is right (disjoint segments are runs); `max_runs = 0` now means no runs, the tiers
     alone (strata:d80addd0), and those tests set it, so they count the merges they did. A first
     try with max_runs 0 as "cap 0" kept merging outputs into the next run (warm demote,
     close_ready, reclaim counts failed): rejected.
   - index(+_mapped): the commit-driven index keeps 40 one-key runs under cap 64 (checked ==
     40) and stays under 20 at cap 8 (strata:d80addd0).
   - Local (quiet light): all 16 affected ctest entries pass with the edits.

6. msg-1 search row (strata:3292724f probe, strata:e73c2683 notes; pushed):
   - Probe `bench/kv/probes/rocksdb-parity/search-runs.sh` + `search_runs.py`: prospect
     `prospect_engine` (prospect:c99e6be, task at strata's pin, one line: `STRATA_MAX_RUNS` sets
     `merge_policy::max_runs` for `index`) built against the quest's strata; 550k Zipfian docs keyed
     in order (zero-padded ids), 4 MiB buffer; A, A2 at max_runs 0 (tiers, built apart = A/A),
     B at 64, C at 16; 200 term / phrase / `+a +b` queries, TOP_10 and COUNT (COUNT = identity).
     strata has no query bench of its own (search is prospect's); new code is in bench/kv/.
   - Light probe (shared host, 2 rounds, 500k docs, A2 = same index): A 4 segments, B 62 runs.
     TOP_10 term p50 59 -> 440 us (7.5x), p99 317 -> 802 (2.5x); AND p50 6.4x, p99 1.5x; phrase
     p50 3.7x, p99 1.17x; COUNT term 14x/12.9x; COUNT AND 4.0x/2.1x; COUNT phrase p99 tie 0.94.
     0 count mismatches. About 6.6 us a run per TOP_10 term query. Indexing 43.8 s -> 20.7 s.
   - Notes: `docs/perf/search-runs.md` (method, light table, reading), sorted-runs.md "Why 64"
     (search fan-out binds; maps/vnodes per segment; range index negligible; RocksDB and Lucene).
   - Jobs: strict smoke 261125-041712-dedde3, exclusive A/B with A/A 261125-041728-c7bab8 (after
     the smoke), both at strata:3292724f, `--ref PROSPECT=prospect@c99e6be`.

7. Lead's decision (2026-11-25, quest Decisions): the run cap follows the layout's read shape.
   strata:60e6cf55: `segment_policy<Layout>::max_runs` (primary 0, `document_layout`
   `merge_policy::run_cap` = 64) initializes `basic_index_options::policy.max_runs`; an explicit
   value overrides. merge_policy's own default stays `run_cap` (its tests use runs). index_test:
   each layout's default (static_assert + options), a key-ordered load keeps 40 runs in
   document_layout, merges by tiers (< 20) in `layout<keys_plugin>` (the default policy, the
   search layout's shape; strata has no postings plugin), and max_runs 64 overrides (== 40).
   Local (quiet light): index, merge_policy, background_merge pass. Mutant
   `mutant/rocksdb-parity/layout-cap` (options ignore the layout) -> job 261125-043931-f778e3, must
   fail only at index_test.cc:1862 and 1889. Full suite 261125-044001-59906a at 60e6cf55 (7398ae
   cancelled before it started; `campaign verify` holds build-test to the round's end, so a plain
   job, as the lead's 7398ae). sorted-runs.md states the rule and names a run-aware query path as
   the follow-up that could lift the postings cap; search-runs.md points at it (strata:5f3ec344,
   docs only, not pushed: the push would cancel 60e6cf55's CI).

8. Jobs read (after the outage):
   - Suite 261125-064610-50f941 at strata:5f3ec344: 139 of 139 pass.
   - Mutant 261125-043931-f778e3 (`mutant/rocksdb-parity/layout-cap`, 7c197c60): exactly two
     failing CHECKs, index_test.cc:1862 and 1889, as named.
   - Search smoke 261125-064615-6fb846 done; exclusive 261130-082027-ed2478 (the lead's rerun of
     c7bab8, skipped when its smoke was cancelled in the outage) at strata:5f3ec344: A/A per query
     0.995-1.058; 58 runs vs the tiers' 3 segments, per query: TOP_10 term 6.13x [5.63, 6.66]
     (p99 2.18x), phrase 2.83x, AND 4.50x, COUNT term 15.6x; 16 runs: 2.20x, 1.67x, 2.06x, 4.23x;
     0 mismatches. Per run: TOP_10 term 3.2 us, AND 5.7, phrase 6.7, COUNT term 0.78.
   - Step-2 A/B 261125-020727-610311 (A = 31fcb7b3, B = 54b4c043): tenx1 fillseq wamp 1.30 -> 0.57,
     CPU 2.27 -> 1.37 us/op, 1.15x [1.06, 1.27]; twox1 fillseq wamp 1.62 -> 0.58, 1.08x; random-key
     rows within the A/A (2.6-17.5%; twox1 fillrandom 0.93 [0.90, 0.99] inside it); readall after
     fillseq unchanged, digest eb2a3ad93b05aafe on both.
   - msg-1 answered: the search row is measured (exclusive 261130-082027-ed2478, above); 64 runs
     costs postings queries 2.8x to 6.1x per query, so postings layouts keep no runs (step 7) and
     the cap's mechanism is named in sorted-runs.md "Why 64".
   - Step-2 A/B at the head's code, 261125-064621-f029b4 (5f3ec344; A/A 0-6.4%; counts at
     da6611f4+, docs only since): tenx1 fillseq 1.17x [1.14, 1.47], wamp 1.29 -> 0.57, CPU 2.13 ->
     1.25; twox1 fillseq 1.17x, wamp 1.62 -> 0.58; readall same digest. Open: tenx1 fillrandom
     0.90 [0.88, 1.00] (CPU 3.52 -> 4.01) where 610311 tied (3.97/3.93): B stable across jobs, A
     moved 13%, write amp equal. Five-trial exclusive rerun queued: 261130-083235-1ce080.
   - Docs: strata:da6611f4, f5645094 (the f029b4 rows and the open fillrandom row) (search-runs.md exclusive section and per-run cost; sorted-runs.md
     "Measured" step 2 and "Why 64" on the exclusive rows). Docs only after the suite's 5f3ec344;
     not pushed (a push restarts CI).

9. Launch 3 (2026-11-30): task 7 landed (strata:f5645094); strata main merged (fast-forward to
   strata:98834302). Job 261130-083235-1ce080 (5 trials at the head, read): tenx1 fillrandom 1.009
   [0.892, 1.127] tie, so step 2's open row closed with no regression.
   Task choice: 5 (D7, one admission bound per log). Largest gap a strata-only change closes:
   `wal` p99.99 130-193x (gap table), caused by one record a group a turn (design "Tails").
   journal's half (6187a32, repeat sealer calls) is already in strata's pin (journal:9c7e31c), so
   the diff is strata's alone. Task 3 (disk 39.5x) and 2 (peak memory 3.4x) need journal diffs
   through Detent's lead; 6 needs journal's `covers`; 11 adds a public API.

10. Task 5 (D7) at strata:b756dd38 (code, index_test, ab.py `packed` set + p99.9/p99.99 columns,
   design "How it works (task 5, built)"):
   - One admission bound per log in `turn_sealer` (`admitted_` in record_cost units against the
     driver's half room); joins past it wait in arrival order (`turn_sealer::ticket`, a FIFO under
     `admit_mu_`, waiting through `await_sealed` so D5's cohort counts them); `log_state::seal`
     drops the one-record-a-group-a-turn gate and hands every record that fits. Checkpoint
     records take the same bound; `detach_log` drops unsealed charges.
   - First build: seal lag 2 (a record missed its next turn): a seal frees room mid-pass, and a
     record admitted with it in a group the pass had not reached took the pass's room. Fix: passes
     are counted (`pass_`, before `commit`), each record carries its admission pass, a pass seals
     only earlier ones, and a join into an open record of an earlier pass closes it first.
   - Local (quiet light, build-t): `index_test packed-turn` 1 writer: 42 turns, seal lag 1, sync
     worst 2 turns, 150 records (3.6 a turn; one a turn before); 8 writers: seal lag 1, sync worst
     2. Also pass: test_large_tx, test_ryw, test_checkpoint_window, test_barrier_cohort,
     test_reopen_loops.
   - Out-of-set tests that encode one record a group a turn (fail at b756dd38):
     standalone_turn_log t8 (two near-command records split at admission now: the second join
     writes the first's turn inline) and `lag` (worst <= 2 records: now the bound's records), and
     test_reopen_damaged chunk_covered (100 KiB run packs into the log's last turn, so the flipped
     bit reads as a torn tail; 200 KiB keeps two turns). Fixed on `pending/rocksdb-parity/d7-tests`
     (strata:682e12a9, on b756dd38, pushed); locally both pass (lag worst 8, bounds 4 and 6).
   - Mutant `mutant/rocksdb-parity/per-group-bound` (strata:b0660b79, pushed): the bound per group.
   - Jobs: mutant 261130-160514-a7b698 (must fail at index_test.cc:547, seal lag); suite at
     682e12a9 261130-160518-7c5290; strict smoke 261130-160528-530109 and exclusive A/B with A/A
     261130-160537-62cd82 (A = 98834302, B = b756dd38, `packed` set: wal1 fillseq, fillrandom,
     overwrite, sync1 fillrandom batch 1 and 100; `pmset -g therm` printed before and after).

11. Launch 4 (2026-11-30): file set widened by the lead (d7-tests already in the head); strata
   main merged at strata:9f6a7201 (clean; main touched no `include/strata/core` file since
   98834302); pushed. Jobs read:
   - Exclusive A/B 261130-213951-94c849 (the lead's priority-2 resubmit of 62cd82), A = 98834302,
     B = b756dd38, `packed` set, 5 interleaved trials a row, CPU_Speed_Limit 100 before and after:
     wal1 fillseq 1.42x faster [1.35, 1.49]; wal1 fillrandom 1.31x [1.27, 1.33]; wal1 overwrite
     1.62x [1.50, 1.73]; sync1 fillrandom batch 100 0.99 [0.97, 1.01] tie, batch 1 1.00 [0.95,
     1.07] tie. p99.99: fillseq 15.1 ms -> 0.55 ms, fillrandom 16.2 -> 0.54, overwrite 9.8 ->
     0.42 (18-30x lower); p99.9 12-17 -> 11.6-12.0 us. CPU/op unchanged on fills (2.29/2.28,
     2.69/2.71), overwrite 3.76 -> 3.15; write amp equal on fills, overwrite 3.05 -> 2.78. Disk
     equal. Peak RSS +3-4 MiB (42 -> 45, 45 -> 48, 69 -> 73). sync1 batch 100: CPU/op 2.89 ->
     3.35 (+16%), p99 29.8 -> 33.0 us at tied throughput: a cost to watch, not a row loss.
   - Honest reading: the A/A is `points` (fits1, durability none), 2 runs a side: A fillrandom
     spread 26.1%, B 9.2%, readrandom 6.7%/0.2%, ycsb_c 2.7%/2.0%. fillseq (1.42x) and overwrite
     (1.62x) clear the worst spread; fillrandom's 1.31x sits at its edge, so what holds is "not
     slower, probably about 1.3x" (its own 5-trial CI is tight, but A/A noise on this host is
     larger than the CI says). The tail result holds by a wide margin: one record a group a turn
     made every record wait a turn behind a full one (design "Tails"); the per-log bound lets a
     turn take every record that fits. CPU flat on fills says the throughput comes from fewer
     stalls, not less work.
   - Strict smoke 261130-160528-530109 (CPU_Speed_Limit 66-68: strict throttles), 1 trial: the same
     direction and size (1.41x, 1.31x, 1.71x, two ties); not evidence, a pre-check.
   - Mutant 261130-160514-a7b698 (`per-group-bound`, b0660b79): index_test fails at 547 (seal lag
     2, 1 writer; 8 at 8 writers) and 548, as required.
   - Suite 261130-160518-7c5290 at strata:682e12a9: 139 of 139 pass (187 s).
   - Reruns at the head: mutant rebuilt as `mutant/rocksdb-parity/per-group-bound-head`
     (strata:72a5e2a5 = 9f6a7201 + b0660b79's one change; pushed) -> 261130-220637-73912f; A/B at
     9f6a7201 vs 98834302 -> 261130-220639-3b1115 (exclusive, priority 2); build-test from
     `campaign verify` once State is ready for review.
   - Task 7's jobs (48aa2b, d66cf1, 96fc88, cd1920, 245609, 610311, f778e3, f029b4, ed2478,
     1ce080) are not rerun: they proved task 7, which landed at strata:f5645094 as an increment;
     at this head they would A/B 31fcb7b3 against task 7 + D7 and prove neither. The Evidence
     table now cites D7's jobs (ruling below).

12. Launch 5 (2026-11-30): durability re-check (D7) CHANGES, R1 (a discharge that is not a seal
   wakes no waiter). Fixed by class at strata:d0fafb1c: `turn_sealer::discharge` lowers
   `admitted_` and then notifies `cv_` under `mu_`; the seal path's separate `sealed()` call is
   gone. Every path that lowers `admitted_` (its only `fetch_sub`, turn_seal.hh:404) and the line
   that now wakes each (turn_seal.hh:405-406, inside `discharge`):
   1. Seal of a closed record: index.hh:560 `log->discharge(c.charge)`.
   2. Seal of the open record: index.hh:569 `log->discharge(open_charge)`.
   3. Join retry after a pass began: index.hh:512 `log->discharge(grown - open_charge)`.
   4. Detach: index.hh:584 `drop_charges`, from `detach_log` (index_turns.hh:274).
   A failed CAS in `admit` lowers nothing; the queue's other wake, a ticket leaving, is
   `dequeue` (turn_seal.hh:455, unchanged). New lock edge: a group's `mu` then `mu_` (a seal,
   join or drop discharging); nothing takes a group's `mu` under `mu_` (watchers run outside it).
   Tests (strata:732c8a05, standalone_turn_log): `wake` (the reviewer's probe as a test: drop
   with no turn after it; the waiter must return and `turns_written` stay put) and `wake_retry`
   (`turn_sealer::admit_seam`, a test seam after each charge: inside A's join a waiter B queues
   and a pass begins, so A's retry discharges and queues behind B; B must return with no turn).
   No sleeps order anything: each wait polls a state (`waiting()`, `pass()`, done flags) under a
   10 s deadline that only bounds a failure. Locally (light): both pass at the fix; on the
   mutant both fail, at test lines 1432 and 1469.
   - Mutant `mutant/rocksdb-parity/discharge-no-wake` (strata:3102f453 = 732c8a05 with d0fafb1c
     reverted): 261130-224338-91f03c (`wake`), 261130-224340-805a66 (`wake_retry`), both
     `--fails-without`.
   - TSan, turn-log and index suites (`standalone_turn_log`, `index`, `index_prereq`) at
     strata:732c8a05: 261130-224348-3d7aeb.
   - R3 (nit) fixed at strata:02725e49: `log_state::handed` removed. R2 (nit) not fixed: see
     "Blocked on".

## Next

1. Read 261130-224338-91f03c and 261130-224340-805a66 (must fail: `wake` at test line 1432,
   `wake_retry` at 1469), 261130-224348-3d7aeb (TSan, must pass) and `campaign verify`'s
   build-test 261130-224427-8c4a4b at strata:732c8a05; any miss reopens step 12.
2. Earlier, still to read: 261130-220637-73912f (mutant per-group-bound at the old head) and
   261130-220639-3b1115 (A/B at the old head).
3. Review: durability re-check of R1 (step 12).
4. After landing: the next task by the gap table (3, 2 or 6 need journal diffs through Detent's
   lead; 11 adds a public API).

## Jobs read (launch 1)

- 261124-231305-3c9f9c, tests at strata:19ddcbd0: merge_policy and background_merge pass (exit 0).
- 261124-231315-48aa2b, mutant `mutant/rocksdb-parity/no-ranges`: background_merge fails at
  sorted_runs' `segments().size() == 6` (lines 244 and 251), as required (exit 0 of the inverted
  check). A plain `--fails-without` needs `--for`, and no criterion fits a merge-policy test (A2 is
  log formats), so the job greps for the failing CHECK instead.
- 261124-231329-08a553, strict smoke beside 7 light holds, 1 trial, B/A: tenx1 fillseq 1.16x
  faster, CPU 5.78 -> 4.63 us/op, write amp 1.78 -> 1.32, peak RSS 160 -> 103 MiB; tenx1 fillrandom
  1.02x (tie); twox1 fillseq 0.94x, write amp 1.04 -> 1.63; twox1 fillrandom 1.04x; tenx1
  readrandom 0.95x. Noise band unknown until the exclusive A/A.
- 261124-231350-d66cf1, exclusive, A=strata:7823c51a B=strata:19ddcbd0, 3 trials, medians: tenx1
  fillseq write amp 2.08 -> 1.31, CPU 2.84 -> 2.10 us/op, peak RSS 134 -> 89 MiB, ops/s 1.07x
  [1.00, 1.24]; tenx1 fillrandom 0.97x tie (wamp 2.10/2.09); twox1 fillseq tie (wamp 1.62/1.62,
  CPU 2.05/1.88): the smoke's 1.04 -> 1.63 does not reproduce, the base reads 1.62 here too, so it
  was merge timing under load; twox1 fillrandom tie (wamp 1.71/1.22, timing); tenx1 readrandom
  0.96x tie. A/A spread: A 3.3-10.5%, B 4.5-37.5% (fillrandom). Identity: readall get digest
  eb2a3ad93b05aafe, 1,000,000 hits, on A and B. Verdict: land; no row loses past the A/A band.

## Gap table (launch 1)

Source: document-gate's report on strata main (`docs/gates/document-profile.md`, strata:d956c0f4,
rows at strata:dd02c63d). No exclusive row has rerun since (turn-log-parity's journal, "No A6
exclusive rows yet"), so these are the gaps at main; landed since: task 1 (cohort wait, light smoke
only), task 4's checkpoint window (`checkpoint_floor_bytes`), task 8, and D9's policy half
(strata:1d50e0ab, not wired: see task 7). Ratios strata over RocksDB.

| Row (axis) | Short by | Task |
|---|---|---|
| Disk: sync/1 fillrandom; sync/10; sync/100 fillrandom; `wal1` fillseq, fillrandom; `wal1` overwrite; sync/100 overwrite; VM sync/1 | 39.5×; 7.9×; 3.3×; 3.7×; 2.6×; 1.74×; 13.8× | 3 (journal: segment ladder, spare pool) |
| Peak memory: sync/1 YCSB A, F; sync/100 overwrite; `wal1` | 3.4×, 3.1×; 2.6×; 2.2-2.9× | 2 (D3, turn-path buffers; half journal) |
| Peak memory: `big1` fillrandom, `tenx1` fillseq, fillrandom; `tenx1` overwrite; other `big1`/`tenx1`; `fits1`; `twox1` | 2.3×; 2.1×; 1.23-1.87×; 1.11-1.73×; up to 1.69× | 6 (D4 background flush, smaller active buffer) |
| Bytes written: `tenx1` fillseq; `twox1` fillseq | 3.2× (wamp 2.05 vs 0.64); 2.5× (1.62 vs 0.65) | 7 (D9) |
| Bytes written: `wal1`; sync rows | 1.82-2.2×; 1.36-1.92× | 3 (zero-fill), 4 (forward copies; landed), 2 |
| CPU/op: `tenx1` fillseq | 1.97× (3.32 vs 1.68 µs) | 7 |
| CPU/op: `tenx1` overwrite | 1.42× (5.14 vs 3.63 µs) | 11 (read before upsert), then 6, 7 |
| CPU/op: sync/1 fillrandom | 1.15× | none: not reproduced (design, CPU item 4); A1's rerun decides |
| CPU/op: `wal1` in the VMs | 1.40-1.62× | 2, then 12 (VM profile) |
| p99.99 `wal` | 130-193× (9.5-17.2 ms vs 73-92 µs) | 5 (journal side: one bound per log), 3 (preallocation off the turn) |
| `wal1` throughput in the VMs; p99 | 1.15-1.38× slower; 1.42-1.87× | 5, 2, 3, 12 |
| Group commit K=4 on 4 logs; K=8 on 8 logs | 2.1×, 1.9× slower | 10 (journal: one log per device) |
| Group commit K=4 on 1 log | 1.39× slower | 1 (landed; light smoke 181 vs 131 ops/s, exclusive row owed) |
| 1 KiB fillrandom, tier none | 0.78× | 6 |
| p99 tier none: `tenx1` fillseq, fillrandom, overwrite; `twox1` overwrite | 1.19-2.08×; 1.64× | 6 (inline flush); 7 for fillseq's merges |
| p99 sync/100 fillrandom, overwrite | 1.30×, 1.13× | none named (both engines vary 2× between trials); 6 |
| Time to durable: `fits1` overwrite; YCSB A | 1.14× (0.79-0.96× over 4 trials); tie 0.93× | 6 |
| sync/1 fillrandom, YCSB F throughput | 1-2% | none: A1's rerun decides |

Task choice (strata-only: 1, 2, 4, 6, 7, 11): 1 and 4 have landed. The largest gaps a strata-only
change closes whole are task 7's: bytes written 3.2× and CPU 1.97× on `tenx1` fillseq (2.5× bytes
on `twox1`). Task 2's peak memory (3.4×) is larger, but half its megabyte buffers are journal's
(`logical()`, the emitter's string, forward copies), so strata's half alone cannot be shown to close
it; task 6 needs journal's `covers`; task 11 adds a public API (1.42×).

## Tasks that change journal (not started)

What each needs before it starts, per the quest's contract (Detent's lead sees each diff, with its
journal test, before it lands):

- 3: journal `turn_log.h`, `turn_driver.h`, `framing.h` (segment ladder, room following the
  segment, off-turn spares, copy flag, per-fragment checksum); a record-format change, so
  `format-freeze` review and a `--fails-without` crash test; journal test "the room follows the
  segment" (no turn throws, every admitted record seals next turn); copy-flag tests (a group
  rewritten after double damage recovers, one not rewritten reports the loss).
- 5: strata `log_state::join`/`seal` and `turn_seal.hh` (one admission counter per log), journal's
  packed-turn half already on main (6187a32): needs strata's pin moved to journal main first;
  test: 8 saturating `ack=none` groups and one `ack=sync`, every record seals in the turn after
  admission, mutant with the per-group bound fails (probe G).
- 9: journal `host.h`, `turn_log.h`: refuse a current-generation log with loop >= L and a
  `block_bytes` neither a multiple nor a divisor of 512; tests for both refusals.
- 10: journal `host.h`, `turn_driver.h` plus strata loop wiring; needs `probe-e.sh` and `probe-f.sh`
  floors on bare-metal Linux first (no such host: only VMs), D6's handoff protocol and its test
  (a wake on a non-owner loop, power cut at every operation).

## Blocked on

Lead's call (non-blocking): R2 (a charge taken before an allocation leaks on `bad_alloc` in
`join_chunk` and `checkpoint`) is not a line or two: a deque `push_back` allocates too, so moving
the payload build first is not enough; the fix is a try/catch that discharges, four lines a site.
Options: (a) take it now as a follow-up commit; (b) leave it (the index fences on that
`bad_alloc` and only the log's room is lost). Recommendation: (a), in the next round.

Otherwise nothing. (Earlier: the d7-tests merge, settled by the lead widening the file set, launch 4; the
mechanism note's home in `docs/mechanisms/` stays the design's "How it works (task 5, built)"
until the lead widens the set to it.)

Owner's open call, not mine: strata CI at 682e12a9 failed only on freebsd-x86_64, after 139 of 139
tests passed, in the VM action's rsync copy-back (code 12): infra.

## Re-check scope for durability

Durability was accepted at strata:f5645094. Since then, at the head strata:9f6a7201:

- From main, landed by their own quest (strata-applied-term): 2ef1b921 (the applied
  entry's term in the manifest: `manifest_log.hh`, `index_apply/open/commit/checkpoint.hh`,
  `files.hh`) and 98834302 (refuse an impossible term). They reach this branch by fast-forward
  and the merge; nothing of this quest's touches them.
- This quest's own: b756dd38 (code) and 682e12a9 (tests only). Files: `turn_seal.hh`,
  `index.hh` (`log_state`), `index_turns.hh`, `bench/kv/ab.py` (bench only). Mechanisms to check:
  1. Per-log bound (`turn_sealer::admitted_`, `half_`; `ticket` FIFO under `admit_mu_`): every
     charge is discharged exactly once (seal, `drop_charges` on `detach_log`, the re-charge when a
     pass begins mid-join); a leaked charge would block a log's writers forever, a double
     discharge would underflow and admit past the room. A record larger than the bound passes
     only when nothing is admitted. Lock order: `admit_mu_` under `mu_` or alone, never before it.
  2. Pass counting (`pass_` incremented before `turns_.commit()`; each record carries its
     admission pass; `seal()` hands only `c.pass < now`): the claim is that every admitted record
     seals in the next turn (seal lag 1), so the applied-not-durable window stays one barrier
     plus one turn (D4) per log.
  3. Join into an open record of an earlier pass: `join` closes the open record when
     `open_pass != pass`, and re-checks the pass after charging (discharges and retries if a pass
     began between): a record whose bytes a pass may already be sealing must never grow.
  4. Removed gate: `seal()` no longer waits for `handed <= synced` (one record a group a turn), so
     a group may have several records handed before the first is durable; V (`visible`) must
     still advance only through durable records, oldest first, and a torn tail must still lose
     only a suffix (test_reopen_damaged chunk_covered now packs a 100 KiB run into the log's last
     turn, so it uses 200 KiB to keep two turns).
  5. Checkpoint records now wait on the bound (`stage_checkpoint`), and a throw while waiting
     fences the index (`fenced_ = true`) before rethrowing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | Whole quest, not met by this increment (it needs the exclusive rerun of every gate row). D7's rows: exclusive 261130-213951-94c849 (b756dd38 vs 98834302, 5 trials): wal1 fillseq 1.42x, fillrandom 1.31x (at the edge of a 26% A/A spread: holds as not slower), overwrite 1.62x; p99.99 9.8-16.2 ms -> 0.42-0.55 ms; sync1 batch 1 and 100 tie. At the head: 261130-220639-3b1115. Task 7's rows landed with strata:f5645094. Lands as an increment under "May land early". |
| A2 | R1 (durability re-check D7): fix strata:d0fafb1c; `wake` fails without it 261130-224338-91f03c, `wake_retry` 261130-224340-805a66 (mutant strata:3102f453); TSan turn-log and index suites at strata:732c8a05 261130-224348-3d7aeb; build-test 261130-224427-8c4a4b. D7 changes no log or record format: record kinds, framing and payloads are the journal's, unchanged; only how many records a turn takes changes. No journal diff (journal's half, 6187a32, was already in the pin). Suite 261130-160518-7c5290 (139/139 at 682e12a9, the turn-log and reopen-damaged crash tests included); build-test at the head from `campaign verify`. Mutant (bound per group) fails at its named line: 261130-160514-a7b698, at the head 261130-220637-73912f. |
| A3 | Whole quest: the gate table at the landed commit is A1's. Task 7's rows are in strata `docs/mechanisms/sorted-runs.md` "Measured" and `docs/perf/search-runs.md` (strata:da6611f4); D7's are this journal's step 11 until A1's rerun fills the table. |

## Result

Task 5 (D7, one admission bound per log), strata:b756dd38 and 682e12a9 on the quest branch
(strata:9f6a7201 with main merged). Records joined and not yet sealed are charged to their log
at `record_cost` against half a segment's turn room; joins past it wait in arrival order; a seal
pass takes every record admitted before it began, so each seals in the turn after admission. The
one-record-a-group-a-turn gate is gone. wal1 p99.99 drops 18-30x (to 0.42-0.55 ms); wal1
throughput 1.31-1.62x; sync rows tie. Notes: `docs/design/rocksdb-parity.md` "How it works (task
5, built)"; tests `index_test packed-turn`, standalone_turn_log t8 and `lag`, test_reopen_damaged
chunk_covered.

Earlier increment: task 7 (D9 sorted runs), landed at strata:f5645094.

## Rulings I made

- R1's fix notifies on every discharge, not only while `queued_count_` is non-zero: that check
  would need sequentially consistent orders on both counters to avoid a lost wake, and the
  unconditional lock and notify costs what the removed `sealed()` cost per sealed record. The
  waiter woken by a seal may now block briefly on its group's `mu`, which the sealer holds.
- `wake_retry` needs a seam inside the join's window (between charge and pass check):
  `turn_sealer::admit_seam`, a public `std::function` checked after each successful charge; an
  empty function's test is the hot path's only cost.
- Launch 4: task 7's evidence jobs are not rerun at this head (they proved a landed increment;
  an A/B of 31fcb7b3 against task 7 + D7 proves neither); the Evidence table cites D7's jobs.
- Launch 4: the mutant at the head is a new commit (strata:72a5e2a5, head + b0660b79's one
  change) on its own branch, `mutant/rocksdb-parity/per-group-bound-head`, so the old mutant's
  job stays reproducible.
- Task 5 charges `record_cost` (the driver's own check), not `turn_framed_bytes`: the latter adds
  half a block per record and would cap a log at about 850 small records a turn (8,000 today).
- A pass seals only records admitted before it began (fix for seal lag 2); the cost is a record
  boundary at each pass per writing group, one header more a turn.
- Host-staged records (a reopened group's table record) stay uncharged: rare, and at worst one
  record slips one turn (stated in the design as a limit).

- Layout cap: the number lives on `segment_policy` (the layout's existing declaration of its read
  shape), not a new trait; `merge_policy::run_cap` names 64 once, and a bare `merge_policy` keeps
  it as its default so its own tests keep runs on.

- Task 7 chosen for launch 1 (reasons under the gap table).
- Task 7's first step passes key ranges only for mapped segments: an unmapped candidate stays
  unranged, so nothing settles until every candidate is mapped (the policy's own rule), and the
  merge scheduler never maps a cold segment just to decide.
- Task 7 step 2: `run_bytes` removed rather than lowered: the per-segment costs it stood for are
  a count, so the cap counts runs (D9's "caps the run count by per-segment fixed costs").
- `max_runs` = 64: about twice the segments the tiers hold at their largest (8 a tier, about four
  tiers to the 2.5 GiB half-maximum); RocksDB caps nothing (103 SSTs after tenx1 fillseq). It is
  the default only; see "Blocked on" for the search-cost side.
- The range index covers the index's own `lookup_key` and `get`; snapshots and views keep the
  walk, scans keep opening every run past their start (both listed under Limits in the note).
- Lead's narrowed file set (2026-11-25, for strata-journal-behind): the branch's seven paths
  (`include/strata/core/index_merge.hh`, `merge_policy.hh`, `test/background_merge_test.cc`,
  `test/merge_policy_test.cc`, `bench/kv/ab.py`, `docs/design/rocksdb-parity.md`,
  `docs/mechanisms/sorted-runs.md`) are all inside it; nothing to move. Task 7 step 2 needs no
  path outside it (`index.hh`, `index_read.hh` are under `include/strata/core/**`).
