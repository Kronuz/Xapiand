# routing-504-window: cluster_process_routing's 503 window gets a 504 from a timed-out shard rpc

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status routing-504-window`.

## Outcome

cluster_process_routing's check "every answer before it is a 503 with Retry-After" holds for the answers the mechanism actually gives: during the routing window a shard rpc that times out answers what its retry safety says (src/cluster/rpc.cc:151: 503 when retry-safe, 504 for an unknown outcome), and the test names which calls it sends and expects that answer. Seen once: cluster-flakes suite 261224-022655-858c15 at 7261f9853 got `504 shard rpc: timed_out` then 204. Either the call is retry-safe and the 504 is a product defect (fix the mapping or the call's retry safety, with a test that fails without it), or it is a write whose outcome is unknown and the test's expectation is wrong (fix the test to derive the expected status from the call).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 [artifact] The cause is named at file:line with a repro (a job that shows the 504 in the window, or the code path that makes it), and whether it is the product or the test: the journal's Diagnosis (the 504 is rare, seen once; the test before the fix passed 20 of 20 in 261229-235500-f772ef, so the code path is the repro).
- A2 The fix: a product fix with a test that fails without it, or a test that derives the expected status from the call; either way cluster_process_routing passes 20 of 20 beside the suite (one job, `--cpus 8`).
- A3 The suite passes at the landed code; [ci] CI green.

## Contracts

None changed unless the product maps a status differently; then the HTTP status of a timed-out shard rpc is the contract.

## Decisions

- Lead, 2026-12-24: from the hunt list to fill idle slots; normal risk; one correctness review only if the product changes.

## May land early

None.

## Tasks

T1 root-cause and fix (all files; exploration then implementation, economical, medium).
