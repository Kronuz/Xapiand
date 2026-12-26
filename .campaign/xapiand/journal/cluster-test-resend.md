# cluster-test-resend: journal

State: ready for review at 307e93fe8de5 (lead 2026-12-25: master merged in, docs only; every criterion passed at c6eb39f51fd4, same code; CI green at 307e93fe8; low risk, the lead reads the diff)
Quest: .campaign/xapiand/quests/cluster-test-resend.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 code done: `resent` beside `landed`, its stub case `resend`, the H1 sites, `holders()`, admission by
  line stamps, `create`'s placed_as reason, leaderless_save's drop check, docs/dev/flakes.md section.

## Next

1. Read the five jobs; when all pass, set State "ready for review at <head>" and fill Result.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261225-172204-4c6ac6 (date tests, test_index_delete_http, cluster_process_single, which runs check_resent first), passed; 261225-172207-2e3b41 fails-without: cluster_process_single at mutant Xapiand:9dc1b8c6c (resent loops on every 503, the trial's form; dangling commit on Xapiand:c257513ac), failed as required |
| A2 | 261225-183940-05433b (cluster_parity_delete_down, ctest --repeat until-fail:20, at c6eb39f51fd4), passed; 261225-171946-beeeda at 76135c1d6 passed too |
| A3 | 261225-183944-cfa60e (at c6eb39f51fd4; 3e9ffa at 76135c1d6 passed too) (admission, schema_deadline, restore_deadline, delete_leader_down, until-fail:10 each at -j4 beside E1's load: ~/.scratch/xapiand/cluster-test-resend/run_a3.sh, E1's load_probe.py 4 hogs and open_probe.py, with a TERM handler so their cleanup runs), passed |
| A4 | [artifact] docs/dev/flakes.md, section "A first write meets the open-deadline 503, and other loaded-suite races": the rule, its four sites, and the N1 exclusion of the parity DELETE cases (delete_leader_down, _writers, _removed, _twice keep one send; untouched in this diff) |
| A5 | 261225-182121-b6fa38 (build-test at c6eb39f51fd4), passed 293 of 293. 261225-172401-8e427b (b54a1ffc6) and 261225-174654-f433ab (c6eb39f51) failed 1 of 293 each on cluster_root_close_in_flight (node3: "root close did not end by the stop's deadline"); the lead's attribution: 261225-181015-d8494c failed 1 of 5 at the head, 261225-181023-5b4e1d passed 12 of 12 at master, and test_root_close.py uses no helper this quest changes: master's flake (root-close-answers-pending), not this quest |

## A3's runner (outside the file set: kept in scratch, hashed so the run can be repeated)

- /Users/kronuz/.scratch/xapiand/cluster-test-resend/run_a3.sh
  sha256 2e985d107a50e4932d3a1ca912b0c6438e2241b660a72a2f18d68c4ac4abf8e6
- /Users/kronuz/.scratch/xapiand/cluster-test-resend/load_probe.py
  sha256 953ad358c736160573a0be3af86a6d9713232ff96ec9bfc1c54da1eccd602108
- /Users/kronuz/.scratch/xapiand/cluster-test-resend/open_probe.py
  sha256 3d54b6b948764bcc4983351d154f1ea95f564a558d68fd0b0f80fc11b5c18257
- The probes are E1's (~/.scratch/xapiand/loaded-suite-flakes/) with a SIGTERM handler prepended so their cleanup
  (hogs killed, probe node terminated) runs; run as `sh run_a3.sh 10 4` from the build checkout.

Superseded, not cited (their command or mutant predates check_resent's move into single; not cancelled by me):
261225-171941-9961e9, 261225-171944-4f4519, 261225-171955-98b568.

Lead message of 2026-12-25 (CMakeLists is cert-ca-replace's; run the stub check in `single`; hash the A3 script;
admission slack accepted): done at Xapiand:c257513ac and in this journal.

## Result

<pending jobs>

## Rulings I made

- The helper is `resent(call) -> (status, body, note)`: `call` answers (status, Retry-After, body) as `http_put`
  does; the note ("" or ", resent once after a 503 with Retry-After N") goes in the check's message. A second 503 or
  a 503 without Retry-After is returned as the answer; every site's check refuses a 503, so it fails there.
- `http_status` now returns the Retry-After too (status, retry, body), like `http_put`/`http_post`; its two callers
  moved.
- The helper's check is `check_resent`, run at the start of cluster_process_single with no node (lead, msg of
  2026-12-25: tests/cluster/CMakeLists.txt is cert-ca-replace's), so ctest and CI run it; the separate `resend` case
  is gone (Xapiand:c257513ac).
- test_index_delete_http's `until_placed` (5 tries on any 503, the foreign-race setup) stays: the note's site is
  :150 only, and the race's setup 503 can be the tombstone refusal, which one resend does not cover.
- Admission's bound (accepted by the lead, 2026-12-25) keeps 0.5 s (DUPLICATE_REACH) beside the 2.5 s timer: the timer starts at the first `duplicate`
  answer, after the seed's dial and a keepalive's answer, and the refusal needs one more answer; plus two wakes of
  SLACK.worst over the copy's life. The refusal line is the copy's L_CRIT `cluster: refused: duplicate` line.
- leaderless_save: the measured call moved inside the STOPS loop; a whole-drop counter change during it makes the
  stop unheld (literal to A3), even if the call passed.
- `create` (parity) names `placed_as`'s reason for every case, not only delete_leader_down: one function serves all.
