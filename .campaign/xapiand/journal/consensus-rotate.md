# consensus-rotate: journal

State: ready for review; waiting on jobs 261223-133323-7081d0 261223-133326-de8d2b 261223-133329-642315 261223-133332-0e85ef 261223-133334-59749b 261223-133337-447b02 and CI on quest/xapiand/consensus-rotate at consensus:7fa6d4a
Quest: .campaign/xapiand/quests/consensus-rotate.md (the lead's; never edit it)

## Doing

- Fix round 2 (CI at consensus:18887dc, runs 51400842987 and 51384913607, failed on every row).
  Causes below at 18887dc's lines; every fix is in the tests (no transport code moved).

## Causes (round 2)

- K1. Sanitizer rows, "install never completes" (rotate-* at groups_test.cc:1752): not a lost
  frame. groups_test.cc:1246 gives every snapshot case `snapshot_timeout` 3000 ms; Core times a
  transfer from its first frame (core.h:1023 `started`, core.h:1912 TimedOut) and starts it over.
  A 64 MiB image is 1028 frames of 64 KiB; under ASan/TSan on CI 13214 frames went in ~62 s
  (13.6 MiB/s, 4.7 s per image), so every attempt timed out: 11 to 13 attempts, 0 activations.
  ASan rows show sent == delivered with the same failure; TSan's 1-frame gap is a frame in flight
  when the counters were read mid-restart. macos-x86_64 at 4666a27 shows the same restarts
  (7196 frames) before one attempt fit.
- K2. rotate-held restarted its transfer on every platform, locally too (1268-1449 frames for a
  1028-frame image): node 3's reads are held from the rotate, so the transfer's next frames wait
  on node 3's progress and nothing waits on the leader's Bulk lane when its old link ends
  (host_transport.h:1297 pumps only for active frames or pending calls): no redial until the 3 s
  timeout abandoned the transfer and its restart dialed. Probe: hold 2822-2841 ms, leader
  timed out 1; with `snapshot_timeout` 30 s the hold reached its 5 s cap with no hello.
  Not a transport defect: a receiver that reads makes progress; the hold is the test's.
- K3. "no node's term changes" (groups_test.cc:1756) on every non-sanitizer row: terms were read
  at groups_test.cc:1690-1692, during the cut, before the heal and the reload (:1719). Every CI
  row shows 2 2 1 there: 1 and 2 elected at term 2 while 3 was cut off, before any rotation;
  node 3 takes term 2 from the leader on heal. The leaders' terms are unchanged across the
  rotate (2, 2 -> 2, 2). Not caused by the rotation, nor by a stall during it. Why CI elects
  during the cut (node 3 leading term 1, or the 64 MiB checkpoint stalling a loop) is not
  determined; the heal step now prints the leader and terms.
- K4. rotate_test redial TSan race: rotate_test.cc:305 read `LinkStats` (plain counters, written
  on the loop at links.h:386 in `Links::adopt`) from the main thread at :367/:369.

## Fixes (round 2, test/transport only, docs/mechanisms/rpc-lane.md)

- K1: rotate_install sets `snapshot_timeout` 15 s (a cut-refused transfer still restarts within
  `started`'s 30 s); asserts the leader abandoned no transfer (`transfers_timed_out == 0`, from
  `SnapshotReleased` TimedOut in the sink).
- K2: rotate-held keeps the hold from the rotate and places a call (echo, 16 bytes) once reads are
  held; the leader redials for it, the hello meets the unread old link and is refused, the call
  ends ok. Prints "(refused)" when the settled hello was a refusal.
- K3: terms read once node 3 holds the leader's term (with the held call in place), just before
  the reload; the check across the rotation is unchanged.
- K4: links_total reads each loop's LinkStats on that loop, as rotate_test.cc:138 does.

## Messages

- Fix round 1 (lead, CHANGES at 4666a27; reviews/consensus-rotate-correctness.md): F1 fixed
  (R9), F2 fixed (pins case issued under the offer's second CA, control join-ca-offer-order),
  F3 closed by rotate_test redial (R10, lead's ruling), N2 folded (peer-calls asserts refused > 0), N1 kept as specified, N3-N5 notes.

## Next

1. Jobs at consensus:7fa6d4a and CI on the pushed branch decide A1-A5.
2. Lead: rule R12 (where the terms are read); Xapiand's identity.cc:372 migrates at its pin bump (R6).

## Blocked on

Nothing.

## Evidence

Fix round 2 at consensus:7fa6d4a (round 1's mutant jobs hold: the code they revert did not move):

| Criterion | Evidence |
|---|---|
| A1 | 261223-133332-0e85ef (rotate calls, peer-calls, drain-by, redial); round 1's fails-without below |
| A2 | 261223-133323-7081d0 (groups rotate-sender, rotate-receiver, rotate-held); 261223-133326-de8d2b (the three x20, -j3); fails-without 261223-133329-642315 (rotate-held-no-call, consensus:e2334dc); round 1's below |
| A3 | 261223-133334-59749b (rotate handshake, control, applied); round 1's below |
| A4 | 261223-133337-447b02 (admission_nodes pins, issue, flood, remove_ca); round 1's below |
| A5 | CI on quest/xapiand/consensus-rotate at consensus:7fa6d4a (every row; at 18887dc runs 51400842987 and 51384913607 failed K1-K4) |

Local at 7fa6d4a, 8 rounds of the three rotate cases and redial under ctest -j4: every entry passed in 8 of 8 rounds;
every rotate line "transfers timed out 0", 1028 sent = 1028 delivered; rotate-held 8 of 8
"hello settled yes (refused)", the echo ok. One run had terms 2 2 2 at the heal (an election
before the cut) and passed.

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
- R12. K3: the rotate cases read the terms just before the reload, once node 3 holds the leader's
  term, in place of during the cut. The check across the rotation is as strict as before (all
  three unchanged); it no longer counts node 3 adopting a term 1 and 2 elected without it before
  any rotation. Lead to confirm: this is the property's window, not a loosened bound.
- R13. K1: rotate_install's `snapshot_timeout` is 15 s for the 64 MiB image (others keep 3 s), and
  the cases now assert the transfer never reached it, which round 1 did not check (rotate-held
  restarted unseen).
- R14. K2: rotate-held's leader places a call while node 3's reads are held, so its redial is
  certain; the hold still runs from the rotate, as N14 states. Local: 8 of 8 runs "(refused)".
- R15. K1 and K4 reproduce only in sanitizer builds and K3 only with an election during the cut;
  CI's rows at 18887dc (two runs) are their before, the pushed branch's rows their after. K2 has
  a local mutant (rotate-held-no-call, refs/mutants/consensus-rotate/rotate-held-no-call).
- R8. C9's mutant "checks only the first pin" is killed by a {B, A} order case the spec's {A, B}
  case cannot catch (the member is under A, the first pin); both run.
