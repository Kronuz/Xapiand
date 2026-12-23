# consensus-rotate: journal

State: ready for review; waiting on jobs 261223-103951-a62005 261223-103953-32392d 261223-103955-de2a12 261223-103958-0a6b3d 261223-104001-328053 261223-104004-aea6d7 261223-104006-f7e56d 261223-104009-10b8f1 261223-104012-14265c 261223-104015-f09950 261223-104018-ef1dc2 261223-104021-0819be 261223-104024-3d24e0 261223-104027-d0afd4 and CI at consensus:4666a27
Quest: .campaign/xapiand/quests/consensus-rotate.md (the lead's; never edit it)

## Doing

- Round 1 (consensus quest/xapiand/consensus-rotate): Reload struct and overload, rotation per
  loop, stale-at-establishment rotation, rotated/rotate_aborted, applied; Links rotation count per
  connection and the N14 read-out rule in `wins`; Connection test hooks (handshaken, reading);
  join over a pin set; tests rotate_test (C1-C8), admission_nodes_test pins (C9), groups_test
  rotate-sender/receiver/held (C11, N14); mutants; docs. Done at consensus:4666a27; 40 touched/new ctest entries pass locally.

## Next

1. Lead: launch the correctness reviewer; jobs and CI (macos-arm64, linux-asan-ubsan, linux-tsan) decide A1-A5.
2. Xapiand's identity.cc:372 migrates to join(cluster, pins, secret) at its consensus pin bump (R6);
   Detent's lead may want the Reload API note (C10).

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261223-103951-a62005 (rotate calls, peer-calls, drain-by); fails-without 261223-104001-328053 (rotate-early-redial, N13), 261223-104004-aea6d7 (rotate-by-retire), 261223-104006-f7e56d (rotate-drain-by-ignored), 261223-104015-f09950 (applied-early) |
| A2 | 261223-103953-32392d (groups rotate-sender, rotate-receiver, rotate-held); fails-without 261223-104018-ef1dc2 (rotate-drained-abort), 261223-104021-0819be (wins-while-reading, N14) |
| A3 | 261223-103955-de2a12 (rotate handshake, control, applied); fails-without 261223-104009-10b8f1 (rotate-stale-kept), 261223-104012-14265c (rotate-skips-control) |
| A4 | 261223-103958-0a6b3d (admission_nodes pins, issue, flood); fails-without 261223-104024-3d24e0 (join-first-pin), 261223-104027-d0afd4 (join-ca-issuer-only) |
| A5 | CI on quest/xapiand/consensus-rotate at consensus:4666a27 (macOS, ASan/UBSan, TSan rows) |

Local values (consensus:4666a27): rotate-sender: rotate at frame 189 of 1028, 1028 sent = 1028
delivered, refused 0, malformed 0, 64 MiB image byte-equal, terms 1 1 1 unchanged, held call ok,
rotated 3. rotate-receiver: frame 313 of 1028, same values. rotate-held (3 runs): reads held yes,
hello settled yes, refused 0. rotate_test drain-by: held call ends 302 ms, rotate_aborted 1;
peer-calls: 16 of 16 not_processed, served 0.

## Result

consensus quest/xapiand/consensus-rotate (537e2b7, 63d57c7, 4666a27): `HostTransport::reload(tls,
Reload)` rotation, `Links` rotation count and the read-out rule in `wins`, join over pins;
tests test/transport/rotate_test.cc, groups_test rotate-*, admission_nodes_test pins; mutants in
rpc_mutants.py and admission_mutants.py; docs docs/mechanisms/rpc-lane.md (Rotation),
docs/mechanisms/admission.md (pin set).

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
