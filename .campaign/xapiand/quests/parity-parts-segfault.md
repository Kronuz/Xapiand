# parity-parts-segfault: cluster_parity_parts never crashes

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status parity-parts-segfault`.

## Outcome

`cluster_parity_parts` (tests/cluster/test_cluster_parity_parts.cc, in-process cluster nodes) crashes with SIGSEGV
and no output: on master CI at token-join-multicast's landing (Xapiand:518b7d4cd, run 53191050178, job Build + unit +
smoke 164716262759, 5.16 s) and locally in 1 of 17 Release runs (job 270101-164220-a54aba at Xapiand:778746fd7, the
same code: run 17 printed `ok test_a_stale_ask_or_relay_is_refused` then crashed at 4.07 s, so the crash is in
`test_a_held_pin_answers_by_its_deadline` (:445-446) or in the first case's teardown). A crash is a release
criterion (D247), and the crashing code may be the server's, not the test's. After this quest the test never
crashes, and the cause, if in src/, is fixed there.

## Acceptance criteria

- A1 [artifact] The journal names the crash at file:line with a backtrace (lldb on a core or a reproduced run, or
  ASan/UBSan naming the access), whether the faulting code is the test's or src/'s, and when it came in (a loop at
  the commit before it, or `git log` for the code that faults); every other site of the same class, each with its
  verdict.
- A2 A deterministic reproduction (a held step or a test switch at the moment A1 names), or, if none exists, a loop
  that crashes at the base with a rate stated; it fails without the fix (a job with the crash at the base or a
  mutant) and passes at the fix.
- A3 cluster_parity_parts passes 100x in Release and 20x under ASan + UBSan at the fix (light jobs, shards under
  their limits), with no crash.
- A4 [ci] CI green at the landed commit.

## Contracts

None.

## Decisions

- Lead, 2027-01-01: a second crashing cluster test joins (same class, test code): cluster_shard_map_view_hit_no_post's
  heap-use-after-free under ASan on master (run 53191050178 attempt 2, job 164779651965): `Hold`'s posted lambda
  calls `gate.get_future()` on the loop thread (tests/cluster/test_shard_map.cc:1133-1134) after the main thread may
  have called release() and destroyed the Hold (freed at ~Hold, :1128). Fix: take the future before posting
  (`g = gate.get_future().share()` captured by value). tests/cluster/test_shard_map.cc joins the set; A1 lists it
  as a site, A3 adds its test 20x under ASan.

- Lead, 2027-01-01 (D247): release-breaking (a crash).
- Lead: the file set starts at the test (docs/dev/flakes.md is replica-missing-prefix's); when A1 names src/ files, write them under Blocked
  on with the planned diff and the lead widens the set (src/database/shard*.cc and pool* are held by
  deposed-turn-held; src/server/search_views.*, src/cluster/node.*, groups.cc, search_host.cc by
  replica-missing-prefix).

## May land early

Nothing.

## Tasks

One contributor (implementation; strong tier, high effort).
