# cluster-test-resend: Cluster tests survive a loaded suite: one resend helper, the holders race, log-stamp bounds

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status cluster-test-resend`.

## Outcome

The cluster tests that fail only inside a loaded suite (docs/dev/explore/loaded-suite-flakes.md, classes H1, H2,
H3 and the harness race) stop failing for reasons a client would handle, without masking product defects. One
helper, beside `landed` in tests/cluster/test_cluster_process.py, resends a request once when it gets a 503
carrying Retry-After, after sleeping that long; it counts the resend in the check's message and fails on a second
503. It is the rule the lead ruled for cert-ca-replace's stall tests (2026-12-25). Checks that assert a 503 itself
keep a single send.

## Acceptance criteria

- A1 The resend helper applies at the note's H1 sites (test_query_dsl_date_http.py:85 and :102,
  test_serialize_validation_date_http.py:83, test_index_delete_http.py:150, cluster_process_single's token loop),
  and a unit check of the helper shows: one Retry-After 503 then 200 passes with one resend counted; two 503s fail;
  a 503 without Retry-After fails at once: a job `--for A1` running those tests and the helper check.
- A2 `holders()` (test_cluster_parity.py:124-126) treats a directory dropped while listed as gone; the
  delete_down cases pass: a job `--for A2` running cluster_parity_delete_down 20 times.
- A3 admission's bound (test_cluster_process.py:1509) is measured from the copy's own log stamps (`stamp_of`,
  `--log microseconds`) against the 2.5 s refusal timer plus `SLACK.worst`; delete_leader_down's placement check
  prints `placed_as`'s reason; schema_deadline and restore_deadline take another stop when `cache_drops(holder)`
  moved during the measured call: a job `--for A3` running those cases 10 times each beside a CPU load (the
  explorer's E1 load, at most 30 minutes).
- A4 No product 503 is masked: the parity DELETE cases (delete_leader_down, _writers, _removed, _twice) keep a
  single send, since their 503 is N1 (shard_map.cc:415), a product quest of its own: `[artifact]`
  `docs/dev/flakes.md` names the rule and the N1 exclusion.
- A5 The suite passes: the build-test check at the landed code.

## Contracts

None: tests only.

## Decisions

Lead, 2026-12-25: from the loaded-suite-flakes exploration (note at Xapiand:7b2ee2d8c; trial branch
explore/xapiand/loaded-suite-flakes at Xapiand:c1e7f3a36, whose test changes may be reused, except its 30 s loop,
which becomes the single resend). The load in E1 and E2 did not reproduce the flakes, so no fail-before is
required for the resend; the helper's own check (A1) proves its rule. When cert-ca-replace lands, its stall-test
resend moves onto this helper in a follow-up (test_ca_replace.py is cert-ca-replace's file today).
root_close_in_flight is out of scope: it belongs to root-close-answers-pending.

## May land early

None.

## Tasks

None: one contributor (implementation, economical tier is enough, but use strong: the classes need care).
