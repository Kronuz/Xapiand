# arm64-flakes: journal

State: working
Quest: .campaign/xapiand/quests/arm64-flakes.md (the lead's; never edit it)

## Doing

Building ASan (build-asan/) and Release (build/) in the worktree to reproduce t10_lua_asan first.

## Next

1. Reproduce t10_lua_asan on this host (ASan, with added load if needed); find which check fails.
2. test_node settings-once: force the interleaving (a pending autocommit of `.xapiand/indexes` that commits the
   marker before HoldTurn takes the turn), then fix the test to wait on that event.
3. test_loop_yield:703: measure the ratio here at 16 and at 4 work-pool threads (CI's runner has 4).

## Findings so far

- Run 46612099832 is not a t10 failure: its suite failed on `test_serialize_validation_date_http` (mkdtemp under a
  missing `~/.scratch`), so the 7c rows never ran. The only t10_lua_asan failure is run 46615868914 (rc 1 in 181 s;
  passing runs take 178-216 s, so no 180 s timeout fired).
- test_node (run 46598926354): both `waiting() == N - 1` and `done == 0` failed while `loads == 1` held: the load
  ran to its end with the turn held, so the read did not need the turn (the marker was already refreshed).
- test_loop_yield (run 46605156092): 76.0 / 378.7 ms = 0.2007 against 0.2; "1 children at most": a 4-core runner
  gives the work pool 4 threads, so children = min(5, 3 / 2) = 1, where this 16-core host runs 5.
- This host is x86_64 (i9-9980HK, 16 threads), not arm64. LeakSanitizer is unsupported on macOS: local t10 runs
  use detect_leaks=0. `.scratch/arm64-flakes/ncpu/libncpu.dylib` (DYLD_INSERT_LIBRARIES, NCPU=4) makes
  hardware_concurrency 4, as on CI's runner.
- loop_yield measured here: CPU ratio 0.15-0.17 at 16 cores, 0.14-0.15 at NCPU=4; idle loop CPU 0.3 ms/s (not
  wakeups). The loop's chores-mode CPU is per-object platform cost (recv, parse, frees with madvise). Allocations on
  the loop: 0.113 (16) and 0.116 (4) every run, to the hundred; serial-writes mutant (seams.serial) 0.382-0.383;
  CPU ratio of that mutant 0.55-0.67. Fixed at Xapiand:b5c9021c1: bound `chores < on_loop / 5` on allocations.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

## Result

<pending>

## Rulings I made

<none yet>
