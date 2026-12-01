# rocksdb-parity review: durability

Commit: strata:f564509486
Verdict: APPROVE
Date: 2026-11-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Scope: task 7 step 2 (runs at any size, `cap_runs`, `key_ranges`) and the per-layout run cap
(`segment_policy<Layout>::max_runs`), strata main...f564509486, 23 non-doc files.

## Evidence I relied on

- Suite 261125-064610-50f941 at strata:5f3ec344, 139 of 139. Everything after it is docs only
  (`git diff 5f3ec344 f5645094 -- include test bench` is empty), so it stands for the head.
- Mutant 261125-043931-f778e3 (`layout-cap`): fails at exactly index_test.cc:1862 and 1889, so the
  layout default and its override are tested.
- Step-2 A/Bs 261125-020727-610311 and 261125-064621-f029b4, search A/B 261130-082027-ed2478: read
  for context only (the same get digest on A and B after fillseq is an identity check of reads over
  62 runs). The fillrandom row is the lead's, not judged here.
- The existing crash and merge tests (`background_merge` carry_over, sorted_runs, random_schedules;
  `index_test` power-loss cases) cover the publish path, which this increment does not change.

## What I checked myself

Probes under the strata worktree's `.scratch/xapiand/review-rocksdb-parity-durability/`
(`runs_probe.cc`, built beside `background_merge_test.cc` with its fixtures; asserts on and ASan on
the probe's translation unit, which holds the header-only core). `run.sh` runs it as a job;
`local.sh` runs it against a build directory. It ran locally under `quiet light` at
strata:f5645094 (log `probe.log` there): the job slot was held by the lead's exclusive A/B
261130-083235-1ce080 for over an hour, so jobs 261130-085228-9d5f2f and 261130-100251-c02bb6 were
cancelled unrun; 261130-084038-345aa0 hung on a bug in my probe's gate (the flush blocked on it) and
was cancelled.

1. Crash safety (question 1). P1, 72 seeded runs (inline, one and two merge threads; caps 0, 2, 64;
   auto_merge on and off), 600 steps each: sequential appends (runs), rewrites and deletes of older
   keys (overlaps), flushes, tier and cap merges, commits, crashes (about 1,800 `fs.crash` + reopen)
   and power cuts inside a commit with merges running (about 1,800 `power_off_after(0..47)` + crash +
   reopen). After every crash the index answers exactly the last acknowledged commit for every key
   (get and find_key), holds one live copy per key, and passes `check()`; an unacknowledged commit
   leaves the old state or the new one whole (both seen). No mismatch, no ASan report, no failed
   open. The diff touches no manifest, log or segment byte: runs are ordinary segments, a cap merge
   is an ordinary merge through `install_merge`, so a run is named only after its file is synced by
   the commit, as before.
2. Read correctness (question 2). P1 checks get and find_key against the newest-wins model every
   four steps, over 0 to 64 runs plus tiers. P2: six runs, cap 2, a cap merge held after reading its
   sources (worker-only gate); while it runs, deletes and replaces of keys in its sources, a new key
   in a gap, a flush overlapping the merging runs, a second merge round seeing the busy ranges; then
   publish, commit, crash, reopen; and the same with a crash while the merge still runs. Every check
   passes. By reading: `key_ranges::finish` and `find` keep oldest-first positions and skip only
   segments whose mapped range cannot hold the key (the same min/max `may_hold` already trusts);
   unmapped segments are always probed; ranges are rebuilt after every `segs_` change except one
   (F2), where the length guard makes lookups probe everything; string views point into bodies that
   live until the record is dropped (`open_segment` maps once, frees in its destructor); `ranges_` is
   read and written only under the write lease (`lease_.check_read()`), so no TSan question arises.
3. The cap (question 3). P3: 200 one-key commits in key order on `document_layout`'s default: peak 64
   segments, 60 after, 60 runs; on `layout<keys_plugin>` (default segment policy, cap 0): peak 8
   segments. No path takes runs on a cap-0 layout: `find_merges` sets no run when `max_runs` is 0,
   and `cap_runs` then does nothing. P4: `max_runs` is an open-time option, not on disk; reopening
   the 60-run index at 0, then 64, then 2 merges or keeps runs per the cap given, with the same
   contents and one live copy per key each time. The cap does not always bind: F1.
4. Landing as an increment (question 4). No format change: no bytes of segments, manifest or log
   differ; the on-disk shape differs only in segment count (up to 64 runs plus the tiers on the
   document layout), which every reader already handles and P4 reopens at any cap. Nothing for
   `format-freeze` or the later record-format tasks (3, 5) to carry. The journal's A2 row says so.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | no | gap | The run cap is soft: `cap_runs` merges only windows of key-adjacent runs, so runs separated in key order by overlapping non-run segments the tiers leave alone stay past `max_runs`. At cap 2, P1 settled at 3 or 4 runs in 17 of 24 runs (the probe's only failing CHECK, runs_probe.cc:155); `cap_gaps.cc` reproduces it on `merge_policy` alone (3 runs, cap 2, 0 merges). The count is bounded by max(cap, gaps + 1) with gaps under half the tier budget's non-runs, so at the default 64 it did not trip (P3, P1 cap 64 peaked at 14). sorted-runs.md says "repeated down to the cap". No data at risk. | `.scratch/xapiand/review-rocksdb-parity-durability/probe.log`, `cap_gaps.cc` (exits 1 today) | Owner's call: keep the soft cap and state its bound in sorted-runs.md "The rule"/Limits, with `cap_gaps.cc`'s case in merge_policy_test as the bound's test; or let `cap_runs` merge across a gap (its output is then no run) with that case as the fails-without test. |
| F2 | no | nit | `commit` drops fully dead segments (`std::erase_if(segs_, ...)`, index_commit.hh:185) without `index_ranges()`, against index.hh:2594's "called right after every change to segs_". Safe: `find`'s length guard then probes every segment until the next rebuild; the cost is lost skipping. | index_commit.hh:185, key_ranges.hh `find` | Call `index_ranges()` when the erase removes any, or narrow the comment. |
| F3 | no | nit | Outside the lens: every merge decision now maps every candidate (`run_merges`, index_merge.hh:63-75), so a warm or cold index's first merge decision after a commit maps all its segments (maps and vnodes, the many-indexes budget). sorted-runs.md states it; the journal's step-1 ruling ("never maps a cold segment just to decide") reads as superseded. | index_merge.hh:63-75 | None needed here; worth a line in the journal's rulings. |

## Not run

- TSan: no concurrency question found (`ranges_` is owner-only under the lease).
- The probes as campaign jobs (slot blocked; see above); the result is the local run's `probe.log`.
- Linux and FreeBSD, real disks, faultfs sector-tear policies other than `crash(seed)`'s default.
- Cold-tier eviction paths with runs (catalog demote/promote under load) beyond `demote()`'s rebuild
  by reading; scans over many runs (their correctness is unchanged code).
- The throughput rows (lead's).

## Re-check (D7)

Commit: strata:9f6a7201
Verdict: CHANGES
Date: 2026-11-30

Scope: the journal's "Re-check scope for durability": b756dd38 (the per-log admission bound) and
682e12a9 (tests), `git diff f5645094..9f6a7201 -- include/strata/core test` less the merge from
main (2ef1b921, 98834302 and a16bd14f are their own quests').

### Evidence I relied on

- Suite 261130-160518-7c5290 (139/139 at 682e12a9, turn-log and reopen-damaged crash tests); the
  per-group-bound mutant 261130-160514-a7b698. Not rerun.

### What I checked myself

Probes in the strata worktree's `.scratch/xapiand/review-rocksdb-parity-durability-d7/`:
`d7_probe.cc` is compiled in `standalone_turn_log_test.cc`'s translation unit (its crash harness);
`local.sh asan|tsan [cases]` builds it (asserts on; ASan on the probe's TU against `build-t`, or a
fully TSan-instrumented `build-tsan-d7`) and runs it. Run locally under `quiet light` at
strata:9f6a7201 (the job queue held 34 jobs); logs `out-wake.log`, `out-asan.log`,
`out-tsan.log`, `out-tsan-stock.log` there.

1. Removed gate (question 1). `mr`: T1's sweep shaped so one group packs several records a turn
   (1.50 records a barrier, seal lag 1, bound 29,517): 268 power-loss cases (4 seeds) and 67
   process-crash cuts over 66 mutations. `chunks`: chunk runs past the bound, so a run spans turns
   (1.57 records a barrier): 560 power-loss cases and 140 process-crash cuts over 139 mutations.
   Every case keeps every acknowledged transaction and one prefix of the apply order, and a second
   crash after more writes keeps all of it; unacknowledged writes survive in 139/260 (power) and
   46/75 (process) cases, whole or not at all. By reading: V moves only in `durable_through(s)`, the
   watcher's step after `turns_.commit()` returns (one synchronous barrier), over `sealed` entries
   in sequence order; the driver writes a turn's records as one write with its end-of-turn record,
   so nothing is acknowledged or published to readers before its barrier.
2. Pass counting (question 2). Seal and join both run under the group's `mu`; `seal` pops the
   oldest record and stops at the first whose pass is not before `now`, so it never skips or
   reorders; passes are read after each charge, so a group's records carry non-decreasing passes;
   the join's retry discharges exactly the growth it charged before closing the record. The driver
   refuses an out-of-sequence record (fail-stop). Seal lag 1 in `mr`, `chunks` and `churn`.
3. Checkpoints and detach (question 3). `detach_log` unseals before `drop_charges`, and the
   driver's unseal waits out a running sealer call, so no seal follows the drop: no double
   discharge (`churn`: `admitted() == 0` after 6 writers were destroyed and recreated with records
   unsealed every 7 ms). A checkpoint that throws while waiting holds no charge (`admit` failed).
   But a drop frees room without waking anyone: R1.
4. Cohort wait with FIFO joins (question 4). TSan build: `churn` (6 ack=none writers of 1-61 KB
   values, a sync writer, the destroy/recreate churn, 4 ms barriers) and the stock `served`,
   `rival`, `lag`, `t8`: no report, every case passes. Lock order (`mu_` then `admit_mu_`;
   `dequeue` releases `admit_mu_` before `mu_`) holds by reading. A ticket waiter's predicate is
   room, not durability, so it never acknowledges early; its ack is the unchanged `await`.

### Findings

| ID | Blocking | Kind | Finding | Probe | Fix |
|---|---|---|---|---|---|
| R1 | yes | bug | A discharge with no seal wakes no waiter. `drop_charges` (index.hh:582, from `detach_log`, index_turns.hh:278) lowers `admitted_` through `discharge` (turn_seal.hh:407), which notifies nothing; a writer queued for the bound waits in `await_sealed` (turn_seal.hh:399) on a predicate that is now true. If the next turn writes nothing (the holder's group is unsealed) no `notify_all` comes, so the writer hangs until some other group on the log opens a record. The same holds by reading for the join's retry discharge (index.hh:513): the retrying writer then queues behind the head (`ahead(nullptr)`), and both park with nothing admitted if the pass that caused the retry writes nothing. No data is lost; a write never returns. | `d7_probe wake` (deterministic, the test writes serve()'s turn after the destroy: X charged 80,080, after drop 0, A not back in 3 s, back at once after `wake()`); `wake_served` with the real `serve()` loop, the destroy inside its cohort wait: 3 of 3 rounds hung, under ASan and under TSan | Wake the waiters when a discharge does not come from `seal` (e.g. `drop_charges` and the retry notify under `mu_`, or `discharge` notifies while `queued_count_` is non-zero); `wake` as a turn-log test is the fails-without test. |
| R2 | no | nit | A charge taken before an allocation can leak: `join_chunk` admits, then builds `chunk_payload` in `push_back` (index.hh:536); `checkpoint` admits, then copies the payload twice (598, 600). A `bad_alloc` there fences the index, but the charge is in no record, so `drop_charges` misses it and the log loses that room for good. | index.hh:536, 598-600 | Build the payload before admitting, or discharge in a catch. |
| R3 | no | nit | `log_state::handed` is written (index.hh:564, 577) and never read since the gate went. | index.hh:477 | Drop it, or keep it with a reader. |
| R4 | no | closed | Question 1: no acknowledgement or V before the barrier; crash recovery keeps acknowledged writes and a prefix, with several records of a group per turn and with chunk runs across turns. | `d7_probe mr`, `chunks` (ASan) | None. |
| R5 | no | closed | Question 2: no record sealed twice, skipped or out of its group's order; seal lag 1. | reading above; `mr`, `chunks`, `churn` | None. |
| R6 | no | closed | Question 3, double free and stranded charge on a seal or checkpoint: none (R1 is the wake, not the count). | `churn` (`admitted() == 0`), reading | None. |
| R7 | no | closed | Question 4: no data race, no early wake; the missed wake is R1. | TSan `churn`, `served`, `rival`, `lag`, `t8` | None. |

### Not run

- The probes as campaign jobs (34 jobs queued); the results are the local logs named above.
- A deterministic probe of R1's retry path (its window sits between two atomic reads in `join`);
  it rests on reading and on R1's shared root cause.
- index_test `packed_turn_cases` under TSan (the churn probe covers the same loop with detaches).
- Linux and FreeBSD, real disks, faultfs tear policies other than `crash(seed)`'s default.
