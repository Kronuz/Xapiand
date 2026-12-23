# consensus-rotate: journal

State: ready for review
Quest: .campaign/xapiand/quests/consensus-rotate.md (the lead's; never edit it)

## Doing

- Round 1 (consensus quest/xapiand/consensus-rotate): Reload struct and overload, rotation per
  loop, stale-at-establishment rotation, rotated/rotate_aborted, applied; Links rotation count per
  connection and the N14 read-out rule in `wins`; Connection test hooks (handshaken, reading);
  join over a pin set; tests rotate_test (C1-C8), admission_nodes_test pins (C9), groups_test
  rotate-sender/receiver/held (C11, N14); mutants; docs. Local runs pass; evidence jobs next.

## Next

1. Commit the C11 cases and docs, queue the suite, each mutant's fails-without job, verify; push.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <pending jobs> |
| A2 | <pending jobs> |
| A3 | <pending jobs> |
| A4 | <pending jobs> |
| A5 | CI on the quest branch (macOS, ASan/UBSan, TSan rows) |

## Result

<pending>

## Rulings I made

- R1. Tests: a new `test/transport/rotate_test.cc` holds C1-C8 (one ctest entry per case) in
  place of more rpc_host_test cases, so each criterion's case and its control are named alone;
  C11 and N14 run in `groups_test` (rotate-sender, rotate-receiver, rotate-held), which has the
  Driver install path; C9 is `admission_nodes_test pins`. Mutants live in `rpc_mutants.py` and
  `admission_mutants.py`, as the quest's file set allows.
- R2. Stale-at-establishment (spec step 3) is a per-Links count of rotating reloads,
  `Links::rotation()`, recorded per connection where its handshake begins (`Link::rotation`, passed
  along with the pins epoch for an accept moved to its home loop). Loops run the same reload
  sequence, so comparing the accept loop's count with the home loop's is exact either way.
- R3. N14 settled by implementing its fix and proving it with the held-reads run: `wins` refuses a
  hello while the slot's draining link has not read its peer's stream to close_notify
  (`Connection::read_out`). Scoped to read-out, not "until the old link ends", so a link the peer
  closed first (whose stream is already read) takes the redial at once: links_test `draining`
  keeps its contract.
- R4. A Bulk dial that made no link (lost or failed) now arms the redial for queued groups' frames
  too (`waiting`), not only calls and holds; without it a refused redial under R3 leaves a
  transfer waiting for its own snapshot_timeout.
- R5. `rotated` counts a link once, when the rotation starts moving it; a Bulk lane already in an
  idle drain keeps its own deadline and is not counted. Both counters live in
  HostTransportStats.
- R6. `join`'s signature takes (cluster, pins, secret) in place of JoinToken, as D6 says; callers
  migrate (consensus's tests here; Xapiand's identity.cc:372 at its pin bump). No overload kept.
- R7. C5's "no group's term changes" is checked in groups_test's rotate cases (real Driver
  groups, Control and Bulk both rotate); rotate_test `control` checks C5's frame counts.
- R8. C9's mutant "checks only the first pin" is killed by a {B, A} order case the spec's {A, B}
  case cannot catch (the member is under A, the first pin); both run.
