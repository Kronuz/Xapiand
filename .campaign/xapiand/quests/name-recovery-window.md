# name-recovery-window: test_name_recovery waits for the root's third voter before a member dies

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status name-recovery-window`.

## Outcome

tests/cluster/test_cluster_process.py's test_name_recovery no longer kills a node while the root
has only two voters. The root grows 1 -> 3 voters one promotion at a time (strata
`placement/repair.hh` step 2); killing node3 while it is one of two voters leaves no root leader,
so `node remove` is refused and the test runs into ctest's 180 s timeout (asan-delete-flakes A3,
probe job 261221-225900-662ccc; journal on quest/xapiand/asan-delete-flakes).

## Acceptance criteria

- A1 One wait before `wipe(three, id3)` (tests/cluster/test_cluster_process.py:1165):
  `check(root_grown([one, two, three], 3, 120.0), "the root grows to three voters before a member dies")`;
  cluster_process_name_recovery passes 10 rounds in a row under ASan beside 4 busy processes (a
  job), and the build-test check passes.
- A2 [ci] CI green on every platform at the landed commit.

## Decisions

- Lead, 2026-12-21: split from asan-delete-flakes because root-close-deadline holds the file.

## May land early

None.

## Tasks

None: the lead or one economical contributor.
