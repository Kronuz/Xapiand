# cluster-gate-sim review: correctness

Commit: strata:15db11ba2c818234c5edbaeb24a317b5512bddf2
Verdict: CHANGES
Date: 2026-12-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

(strata:98006d2f adds only the doc's Result over the reviewed code head.)

## Evidence I relied on

- A1 261230-222213-2957bc (args, range, range_empty, faults_3, corruption pass at 15db11ba).
- A2 261230-222223-afc374 (3 voters) and 261230-222226-31d7ba (5 voters): seeds 1-1000 at 10,000
  steps, exit 0 at 15db11ba. I accept them as runs at this commit. F1 is about the commits they
  count at.
- A5 261230-222220-4025fb (five seed rows pass) and fails-without 261230-222232-7f2beb at
  strata:49318942 (the policy reverted; exit 8, the rows FAIL).

## What I checked myself

Read `git diff origin/main...15db11ba`: test/group/sim_test.cc, sim/CMakeLists.txt and both docs.
I also read the group's checkpoint path in include/strata/group/group.hh:436-570 and the world's
settle in test/group/world.hh:480.

Question 1. Is the policy a faithful host?
- `due` (sim_test.cc:634) checkpoints only an open data member that is not a witness, not fenced
  and not damaged. A real host gets nothing from the excluded members: a fenced group throws
  `group_fenced`, a damaged one repairs by install, and a witness holds no state.
- A policy checkpoint can overlap the fault model's checkpoint on the same member, which a real
  host can also do. `checkpoint()` serializes them (`checkpoints_.lock()`, group.hh:442-444).
- A policy checkpoint that meets an install flight on the leader waits for its release (Busy,
  group.hh:1535-1560), as a real host's would. A checkpoint that never completes does not pass
  silently: `due` stays true, so `run_until(truncated, 40000)` fails its check.
- `w.settle()` (world.hh:480) does not run the host's policy, so `finish`'s wait stands in for the
  policy a real host keeps running. Consensus refuses appends past `log_entries` by design: the
  group cannot truncate itself, and truncating is the host's job (REPLICATION.md, "Xapiand
  mapping").
- I found no checkpoint a real host could not make. Two things are still unproven, and probe
  261230-224645-0699a0 settles both:
  1. Whether any policy checkpoint fails with an unexpected error. `k->error` is never read
     (sim_test.cc:637-639).
  2. Whether the run-phase policy alone, without `finish`'s two waits, passes the 1,000-seed rows.

Question 2. Does the one-seed ruling weaken the full runs? No. `covers` (sim_test.cc:831-832)
returns early only when `opts.seeds` is set and FIRST == LAST. The gate rows `1 1000`, the
two-seed `range` row and every default run (no `opts.seeds`) still check every count. The A2 jobs
end `: ok` with the counts above zero.

Question 3. Do the defaults keep today's ranges and CI time?
- The ranges are identical:
  - faults: 1..8 at 2000 events.
  - device: 1..16, still stopping at `found < 2` when no range is given.
  - corruption: 1..3 at 1500 events.
- The runs are not identical. `truncate()` now runs in every `step` of every row, and `finish`
  waits on it, so each existing row simulates a host that checkpoints more often. A5 intends this.
- CI time is not unchanged:
  1. Seven ctest rows are added, five of them at 10,000 steps.
  2. The policy's checkpoints are added to every row.
- Timing jobs 261230-224743-38db3b (merge-base strata:8ff48815) and 261230-224746-5f6b71 (head)
  measure the change. Both were still queued when I wrote this.

Probe scripts: `.scratch/xapiand/review-cluster-gate-sim-correctness/` in the Xapiand home
checkout. `instrument.py` tallies the outcomes of the policy's checkpoints and counts overlaps with
the fault model's checkpoint and `finish` entries that were not yet truncated.
`STRATA_SIM_NO_FINISH_WAIT=1` skips the two waits. `probe.sh` builds the instrumented binary from
`$JOB_SRC`, restores the file, and runs `faults V 1 1000 10000` at 3 and 5 voters, with and without
the waits.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | The gate's evidence is keyed to the test's files only. The A1, A2 and A5 jobs carry `inputs: [test/group/sim_test.cc, sim/CMakeLists.txt, CMakeLists.txt]`, and the doc says this makes "their result hold at any commit where those bytes are unchanged". The code under test (include/strata/group/**, src/**) is not among the inputs, so the 10^7-step result would count at a release-candidate commit whose group code differs. A2 requires the run "at the strata commit Xapiand pins at the release candidate". | `campaign job show 261230-222223-afc374` / `-31d7ba` (inputs); docs/perf/group-sim-gate.md:38-39 | Resubmit A2 (and the A5 rows) without `--inputs`, or with inputs that cover the group's code. Drop the doc's "hold at any commit" sentence. Check: `campaign job show` lists inputs that include the group's sources. | gate evidence scoped to the code under test | |
| N1 | no | nit | this branch | The policy's checkpoint errors are discarded (`k->error` unread). A failure that fences a member drops it from `due` and goes unreported. The fault model's `ckpt` has the same habit. | sim_test.cc:637-639 | Tally error kinds and check that none is unexpected. Probe 261230-224645-0699a0 measures it. | errors pass silently | |
| N2 | no | nit | this branch | A seed range or budget given to `barriers`, `membership` or `growth` (and EVENTS given to `device`) is accepted and ignored. `group_sim_test barriers 3 1 1000` runs the default and prints ok. | sim_test.cc:1254-1256; parse | Refuse FIRST/LAST/EVENTS for rows that do not take them. | arguments | |
| N3 | no | nit | this branch | The policy bounds entries (32 of `log_entries` 64) but not `log_bytes` (64 KiB). The faults row's commands are tiny, so bytes never bind there. The device row's 1,800-byte entries put 32 of them near 58 KiB. | sim_test.cc:634; world.hh:78-79 | Note the bound in the doc, or bound bytes too. | policy faithful to consensus limits | |

## Probe results (added after the jobs ended; same commit, same verdict)

- Policy probe 261230-224645-0699a0 (exit 0), `faults V 1 1000 10000`:
  - Every policy checkpoint whose outcome was reaped ended ok: 603 at 3 voters and 1,029 at 5. The
    one exception at 5 voters was a single `rejected 6`. No outcome was `OTHER`, so N1 stays a nit.
  - The policy fires rarely: about 600 to 1,000 of its checkpoints, against 51,000 to 55,000 in
    total. 128 to 138 of them overlapped the fault model's checkpoint on the same member.
  - Without `finish`'s two waits, both voter counts still end `: ok`, although 17 and 19 `finish`
    entries were not yet truncated.
  - Answer to Question 1: the waits are a safeguard. They hide no settle failure the group should
    recover from by itself.
- Timing jobs, every `simulation_group_*` row in Release:
  - 261230-224743-38db3b at the merge-base strata:8ff48815: nine rows in 1.45 s.
  - 261230-224746-5f6b71 at the head: 17 rows in 1.98 s.
  - The existing rows run in the same time, within noise. The exception is corruption, from 0.37 s
    to 0.63 s.
  - The new rows add about 1.4 s of test time in all. The CI cost is under a second of wall time in
    Release, plus each sanitizer's factor.
  - Answer to Question 3: the ranges are kept exactly, and CI time grows slightly, mostly from the
    A5 rows.

## Not run

I ran no sanitizer builds and checked no other platforms; strata CI (A4) was still running at
98006d2f. I did not review the new head strata:4edce986 or its jobs. I am a subagent, so no session
title applies.
