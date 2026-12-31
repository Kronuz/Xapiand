# tsan-unit-races: master's TSan unit job green: the three recurring races named and fixed

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status tsan-unit-races`.

## Outcome

CI's "Unit tests under TSan" job passes at master whenever the product is right. Today it fails on master
(e16007cfb, run 52950654065) and on harness-only branches (cluster-gate-rows, runs 52904021692 and 52944193108) on
three tests, a different one per attempt:
1. test_linearizable_rejected: a data race on a NotLeader's message, freed by an io thread
   (engine::Error::~Error, src/engine/error.h:118, through an exception_ptr released at
   src/database/shard_group.cc:891) while the main thread copies it (src/server/http_utils.h:62,
   catch_http_errors, tests/test_linearizable_rejected.cc:169).
2. test_index_delete_node.cc:346 test_a_foreign_schema_save_during_a_delete_waits_for_it: 503 "being deleted"
   where the save should wait and land.
3. test_node.cc:4142 test_ack_none_answers_at_placement_and_linearizable_reads_wait_for_it: placement not 202.
hunt.md's two rows of 2026-12-31 hold the runs. A data race on an error's lifetime is a possible crash, and a red
master breaks release A8 (D247), so this is a release quest.

## Acceptance criteria

- A1 [artifact] Each failure's cause named in the journal at file:line, from the CI logs and a local TSan repro
  (each test 20x under a local TSan build beside a loaded `ctest -j4`): a product defect, a test race, or (for 1) a
  TSan false positive shown by who owns the exception_ptr and why the refcount is not instrumented.
- A2 Each cause fixed at its mechanism: a product race by ownership (the message copied before the exception
  crosses threads, or the exception owned by one thread), a test race by judging a state the node reaches, never
  by a longer sleep or a wider timeout alone; a proven false positive by a narrow, commented suppression or by
  removing the cross-thread exception_ptr. The three tests 50x each under TSan in a loaded suite, zero failures.
- A3 A product fix has a test that fails without it under TSan (a mutant job with a FAIL line).
- A4 [artifact] A fix needing src/database/shard_group.cc (held by blob-read-at-catchup) is written under Blocked on
  with its diff; the lead adds the file after that quest lands.
- A5 [ci] CI green at the landed commit, the TSan job included.

## Contracts

None.

## Decisions

The lead: no test is deleted, skipped or narrowed; a timeout changes only with a measured reason.

The lead, 2026-12-31 (fix 2): option a. The leave acks under its remove gate, so the gate frees only once the
tombstone no longer names this holder; test_a_stale_leave_keeps_a_recreated_index is rewritten to that (the
re-created index still stays) and docs/mechanisms/index-delete.md's R6 states the new order. One invariant, and it
stays out of manager.cc (option b).

The lead, 2026-12-31 (fix 1): src/database/shard_group.cc joins the file set when blob-read-at-catchup lands (this
quest lands after it); run_blocking drops the work's frame and every reference to the error before it wakes its
caller, the journal's diff.

The lead, 2026-12-31 (failure 3, D247): test_node.cc:4142 (ack_none placement) did not reproduce in 40 local TSan
runs and has no named cause; it moves to hunt.md with its runs. A1 and A2 cover failures 1 and 2; A5's CI is the
check that it stays rare.

## May land early

None.
