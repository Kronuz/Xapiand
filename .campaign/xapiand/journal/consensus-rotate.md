# consensus-rotate: journal

State: ready for review; waiting on jobs 261223-115748-6c99b6 261223-115753-3e954a 261223-115758-2eca64 261223-115804-d8ee72 261223-115810-523b6a 261223-115606-c1f8f0 261223-115612-4cf102 261223-115619-98f354 261223-115625-ea0854 261223-104024-3d24e0 261223-104027-d0afd4 and CI at consensus:18887dc
Quest: .campaign/xapiand/quests/consensus-rotate.md (the lead's; never edit it)

## Doing

- Round 1 (consensus quest/xapiand/consensus-rotate): Reload struct and overload, rotation per
  loop, stale-at-establishment rotation, rotated/rotate_aborted, applied; Links rotation count per
  connection and the N14 read-out rule in `wins`; Connection test hooks (handshaken, reading);
  join over a pin set; tests rotate_test (C1-C8), admission_nodes_test pins (C9), groups_test
  rotate-sender/receiver/held (C11, N14); mutants; docs. Done at consensus:4666a27; 40 touched/new ctest entries pass locally.

## Messages

- Fix round 1 (lead, CHANGES at 4666a27; reviews/consensus-rotate-correctness.md): F1 fixed
  (R9), F2 fixed (pins case issued under the offer's second CA, control join-ca-offer-order),
  F3 closed by rotate_test redial (R10, lead's ruling), N2 folded (peer-calls asserts refused > 0), N1 kept as specified, N3-N5 notes.

## Next

1. Lead: launch the correctness reviewer; jobs and CI (macos-arm64, linux-asan-ubsan, linux-tsan) decide A1-A5.
2. Xapiand's identity.cc:372 migrates to join(cluster, pins, secret) at its consensus pin bump (R6);
   Detent's lead may want the Reload API note (C10).

## Blocked on

Nothing.

## Evidence

Fix round 1 at consensus:18887dc (round 1 at 4666a27: every job passed, each mutant failed):

| Criterion | Evidence |
|---|---|
| A1 | 261223-115748-6c99b6 (rotate calls, peer-calls, drain-by, redial); fails-without 261223-115606-c1f8f0 (redial-after-failed), 261223-115612-4cf102 (redial-unbounded), 261223-115619-98f354 (remove-keeps-frames), 261223-115625-ea0854 (frames-not-waiting); round 1's 261223-104001-328053, 261223-104004-aea6d7, 261223-104006-f7e56d, 261223-104015-f09950 |
| A2 | 261223-115753-3e954a (groups rotate-sender, rotate-receiver, rotate-held); round 1's 261223-104018-ef1dc2 (rotate-drained-abort), 261223-104021-0819be (wins-while-reading) |
| A3 | 261223-115758-2eca64 (rotate handshake, control, applied); round 1's 261223-104009-10b8f1, 261223-104012-14265c |
| A4 | 261223-115804-d8ee72 (admission_nodes pins, issue, flood, remove_ca); fails-without 261223-115810-523b6a (join-ca-offer-order), 261223-104024-3d24e0 (join-first-pin), 261223-104027-d0afd4 (join-ca-issuer-only) |
| A5 | CI on quest/xapiand/consensus-rotate at consensus:18887dc (macOS, ASan/UBSan, TSan rows) |

A2's groups_test rotate cases at 18887dc give the 64 MiB checkpoint a 60 s bound, up from 10 s,
which timed out under host load with three 64 MiB cases in parallel (R11).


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
- R9. F1: frames redial only after lost dials (the hello refused), within dead_after plus one
  redial spacing of the first lost dial in a row (`Lane::lost_since`, reset by any other dial
  end or a link), the bound of a peer's old link reading out; a failed dial never redials for
  frames. remove_node drops the node's queued Bulk frames (counted dropped). rotate_test redial:
  handshake-failing peer 1 dial in 3 s (base 1, 4666a27 15); hello-refusing peer 6 dials in 2.5 s,
  0 in the next 2.5 s; remove drops 1. Lifecycle table in rpc-lane.md, Rotation.
- R10. F3 closed by rotate_test redial (lead's ruling): its control frames-not-waiting
  (261223-115625-ea0854) fails it, 1 dial instead of 6 after a refused hello. Note: a groups_test
  timing of a refused transfer's resumption was tried and not needed; holding node 3's old Bulk
  reads gave no refused hello in 7 of 7 runs on this loaded host; the attempt is kept at
  consensus-wt/xapiand/consensus-rotate/.scratch/rotate/groups_test.f3-attempt.cc.
- R11. groups_test's checkpoint bound is 60 s for the 64 MiB image (10 s timed out under three
  parallel 64 MiB cases on a loaded host).
- R8. C9's mutant "checks only the first pin" is killed by a {B, A} order case the spec's {A, B}
  case cannot catch (the member is under A, the first pin); both run.
