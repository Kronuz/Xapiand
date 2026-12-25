# cluster-test-resend: journal

State: ready for review
Quest: .campaign/xapiand/quests/cluster-test-resend.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 code done: `resent` beside `landed`, its stub case `resend`, the H1 sites, `holders()`, admission by
  line stamps, `create`'s placed_as reason, leaderless_save's drop check, docs/dev/flakes.md section.

## Next

1. Submit A1-A3 jobs and the A1 mutant, then `campaign verify cluster-test-resend` (A5).

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | pending |
| A2 | pending |
| A3 | pending |
| A4 | [artifact] docs/dev/flakes.md, section "A first write meets the open-deadline 503, and other loaded-suite races": the rule, its four sites, and the N1 exclusion of the parity DELETE cases (delete_leader_down, _writers, _removed, _twice keep one send; untouched in this diff) |
| A5 | pending |

## Result

<pending jobs>

## Rulings I made

- The helper is `resent(call) -> (status, body, note)`: `call` answers (status, Retry-After, body) as `http_put`
  does; the note ("" or ", resent once after a 503 with Retry-After N") goes in the check's message. A second 503 or
  a 503 without Retry-After is returned as the answer; every site's check refuses a 503, so it fails there.
- `http_status` now returns the Retry-After too (status, retry, body), like `http_put`/`http_post`; its two callers
  moved.
- The helper's check is a case of test_cluster_process.py (`resend`), not registered with ctest:
  tests/cluster/CMakeLists.txt is outside the file set (precedent: `free_ports` is unregistered too). The A1 job runs
  it directly. It needs no node; the binary argument is only read by `tsan_build`.
- test_index_delete_http's `until_placed` (5 tries on any 503, the foreign-race setup) stays: the note's site is
  :150 only, and the race's setup 503 can be the tombstone refusal, which one resend does not cover.
- Admission's bound keeps 0.5 s (DUPLICATE_REACH) beside the 2.5 s timer: the timer starts at the first `duplicate`
  answer, after the seed's dial and a keepalive's answer, and the refusal needs one more answer; plus two wakes of
  SLACK.worst over the copy's life. The refusal line is the copy's L_CRIT `cluster: refused: duplicate` line.
- leaderless_save: the measured call moved inside the STOPS loop; a whole-drop counter change during it makes the
  stop unheld (literal to A3), even if the call passed.
- `create` (parity) names `placed_as`'s reason for every case, not only delete_leader_down: one function serves all.
