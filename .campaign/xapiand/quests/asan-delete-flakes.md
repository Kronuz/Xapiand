# asan-delete-flakes: Master's ASan flakes: the power-cut marker test and name recovery

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status asan-delete-flakes`.

## Outcome

Master's ASan + UBSan unit run passes repeatably. `test_index_delete`'s `test_a_power_cut_at_each_marker_step_keeps_the_marker_first` fails under ASan at create cuts 0, 1, 2, 4, 5 and 9 ("the marker (live) and the list disagree after the start", test_index_delete.cc:1676-1677) in CI runs 50015689754 (indexing-restructure), 50906451260 twice (one-zstd, no src change against the master that passed) and 50921659942 (root-close-deadline); master run 50916740996 at a7b3fd2e5 timed out `cluster_process_name_recovery` (180 s). Root-cause each: a race in the test's power-cut model, or a start that lists a live marker late (a real durability gap), and fix the cause.

## Acceptance criteria

- A1 The power-cut test passes 50 times in a row under ASan + UBSan at the head (a job), and a mutant restoring the race fails it on a FAIL line.
- A2 The cause is named with file:line in the journal: test model or product; a product cause gets its own regression test that fails without the fix.
- A3 cluster_process_name_recovery under ASan: root-caused in the journal with file:line and a probe job showing the mechanism (a slow ASan path, a real hang, or a bound to raise); its fix lands in quest name-recovery-window (the file is root-close-deadline's).
- A4 [ci] CI green on every platform at the landed commit.

## Contracts

<What this quest provides or consumes (APIs, formats, protocols), stated precisely enough that a
quest depending on it can start before it lands.>

## Decisions

- Lead, 2026-12-21: A3's fix (one wait in test_name_recovery, tests/cluster/test_cluster_process.py:1165) moves to quest name-recovery-window, after root-close-deadline, which holds the file; this quest lands A1/A2 now so one-zstd can land.

<Decisions made, and by whom; open questions, naming the owner or the lead.>

## May land early

<Internal code behind tests, unless the quest is a format, wire or public API. "None" when
everything waits for the review; `land --upto` refuses then.>

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
