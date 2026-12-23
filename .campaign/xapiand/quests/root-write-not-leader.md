# root-write-not-leader: Root writes at a non-leading replica are retried, not answered unknown

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status root-write-not-leader`.

## Outcome

A stamp-conditioned root write (create, attributes, delete) asked while the root copy's `leads()`
lags its replica, or while the leader stalls, is retried to its deadline like a read is, so the
caller gets the write's real outcome instead of an unknown that was never proposed. Today
`serve` (src/cluster/shard_map.cc:415) answers every root non-answer as `unavailable`, which
writes do not retry, and the leader branch (shard_map.cc:323) retries reads only; `create` fails
once as `Placement::Outcome::unknown` (shard_map.cc:755-759). This is the cause of
cluster_parity_delete_writers' 503 (hunt row, about 2 failures in 100 suite runs on master;
records-view's converge design check, N1, in reviews/records-view-design.md).

## Acceptance criteria

- A1 A write refused before it was proposed is retried: `serve` answers `not_leader` when its
  replica does not lead (or the root write's answer reports "not proposed" apart from unknown), and
  writes retry it with the read retry's backoff to their deadline; a stamp-conditioned replace
  asked again is safe. A test reuses `root_read_handoff`'s fixture with `replace_attributes` and
  `create` through the handoff, checks every answer's value (the record's version and attributes,
  none unknown), and has a --fails-without job.
- A2 A write whose proposal was made and whose outcome is unknown still answers unknown (never
  retried into a double apply): a test at the proposal boundary with a --fails-without job.
- A3 cluster_parity_delete_writers passes 20 of 20 runs under the suite's load (a probe job beside
  busy loops declaring --cpus), against its failure at master (jobs ending cb65fe, 940d7b, 0d1457).
- A4 The suite passes at the landed code; TSan on the shard_map and server cluster tests.

## Contracts

Consumes the root's leader state (`leads()`) and the read retry's backoff in shard_map.cc. No
wire or format change: `not_leader` is an existing answer.

## Decisions

- Lead, 2026-12-23: opened from records-view's converge design check (N1). The fix stays in
  shard_map.cc; if it needs membership_root.cc's proposal answer (sites :710-714, :852-861), stop
  and ask the lead: cert-renewal holds membership_root.* now.

- Lead, 2026-12-23 (ruling on Blocked on): Option R. `submit` returns `unplaced` when the writer
  answers unavailable with no reply; everything past placement stays unknown; the attributes and
  create answers carry it; `serve` answers it `not_leader` and the leader branch retries it with the
  read retry's backoff. Option P (a role pre-check) is racy and rejected. Build the whole fix on the
  branch now, membership_root.* included (gates decide landing, not starting): cert-renewal holds
  those files for its cold path (`cold_issue`, a new function apart from `submit`), so the lead adds
  membership_root.* to this set when cert-renewal lands, and this quest merges master then.
  tests/cluster/CMakeLists.txt moved to cert-renewal (2026-12-23) and comes back with them.
- Lead, 2026-12-23: A2's evidence is the unit test of `membership::placed` with mutant m2
  (a placed write reported unplaced must FAIL it); the stopped-followers process test can't
  separate m2, since such a write commits or is superseded. A superseded write stays unknown: it
  is retry-safe, but turning it into unplaced is a separate change if a workload needs it.
- Lead, 2026-12-23 (delete_twice regression): concurrent DELETEs of one index fail 8 of 20 at
  the fix (probe 261223-074254-b9f98f) and 0 of 20 at master (261223-074255-b633b2): the second
  answers 503 unknown in 4-5 ms. Fix round 2 root-causes it; a decided write answers its
  decision. delete_twice x20 joins A1's evidence.

## May land early

None.

## Tasks

- T1 The fix and its tests (src/cluster/shard_map.*, tests/cluster/*; implementation, strong, high).
