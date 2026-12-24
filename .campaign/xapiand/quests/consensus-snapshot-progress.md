# consensus-snapshot-progress: consensus: a snapshot transfer times out on no progress, not on its total time

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-snapshot-progress`.

## Outcome

A snapshot transfer of any size completes on a link that keeps making progress. Today the leader
releases a transfer `snapshot_timeout` (60 s default, types.h:116) after it started sending
(core.h:1023 sets `started`, core.h:1912 releases on `now_ - started`, never refreshed by
progress), and the receiver's channel ends at a timeout from `active` (driver.h:962-964): an
image that needs longer than the timeout restarts forever. Seen in consensus-rotate fix round 2:
sanitizer CI moved 64 MiB at 13.6 MiB/s and restarted 11-13 times under a 3 s test bound; at the
60 s default, any image larger than about 60 s of the link's rate (750 MB at 100 Mbit/s, 6.6 GB
at 1 Gbit/s) never installs. The deadline becomes a no-progress deadline on both sides.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 An image whose transfer takes at least 3x `snapshot_timeout` at a steady rate completes in one attempt (no `TimedOut` release, `transfers_timed_out == 0`): a driver or core test with a throttled channel; fails without the change.
- A2 A transfer that stops making progress (no frame acknowledged, or no frame received, for `snapshot_timeout`) is still released on both sides and retried, as today: the existing timeout tests pass, plus a stalled-mid-transfer case.
- A3 The rotate cases in test/transport/groups_test.cc no longer need a raised bound to finish under sanitizers; K1's 15 s returns to the default timing or the bound is shown unnecessary.
- A4 [ci] CI green on consensus's main at the landed commit (macOS, ASan/UBSan, TSan).

## Contracts

<What this quest provides or consumes (APIs, formats, protocols), stated precisely enough that a
quest depending on it can start before it lands.>

## Decisions

<Decisions made, and by whom; open questions, naming the owner or the lead.>

Lead, 2026-12-23 (converge): ruling: One site moves the install position: every receiver install step (each 64 KiB read back, each bundle chunk, each storage step) calls one advance function; the docs claim only the steps a test drives. One parameterized test makes each step in turn outlast snapshot_timeout while each step stays within it, and checks the flight ends Installed; the mutant at the one site (position only on phase change, probe 64bae5's) fails it for every step. N6's exact-Accepted count folds into the same test.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

<Internal code behind tests, unless the quest is a format, wire or public API. "None" when
everything waits for the review; `land --upto` refuses then.>

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
- Lead, 2026-12-24 (owner rule V5, round 4 on this mechanism): the converge re-check (reviews/consensus-snapshot-progress-design.md, at 789353d) found the code implements the ruling as a class (one writer, `advance_install`, worker.h:1257; no bypass) and all 15 mutants killed, but C1: `step` misses per-step bypasses (phase-only, publish-skip, open-skip pass step-storage). The fix is test-only: an exact receiver Accepted count in `step`, fails-without jobs for those three mutants, and a multi-chunk bundle case or docs narrowed to the single chunk. Confirmed by jobs (`accept design --confirm C1=...`), no new design review: no code changes.
