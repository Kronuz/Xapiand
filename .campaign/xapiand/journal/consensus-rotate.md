# consensus-rotate: journal

State: waiting on CI run 51429593403 on quest/xapiand/consensus-rotate at consensus:c9620a7 (every job at c9620a7 passed)
Quest: .campaign/xapiand/quests/consensus-rotate.md (the lead's; never edit it)

## Doing

- Root-cause step C1 (lead): job 261223-133326-de8d2b, rotate-held SegFault at 2.42 s, once in 20.
  Stack (ASan/UBSan RelWithDebInfo at 7fa6d4a, `.scratch/held-crash/` in the code worktree):
  `runtime error: reference binding to null pointer of type Node` at groups_test.cc:1679
  (`auto &three = *c.nodes[3];` in rotate_install's `reading` hook), frame #0 the hook's
  coroutine `.resume`, on a `Loop::start()` thread via Connection's read loop
  (connection.h:348). Printed before the case's first step (stdout is line-buffered, the
  error unbuffered): during `c.start(3)`. In Release the next read, `three.host.transport`, is
  the SegFault; the ctest log of the crash has no step line either.
  Cause: test code. The hook runs on node 3's loops from `host.start()` inside Node's
  constructor (groups_test.cc:1230) and dereferences `c.nodes[3]`, which Cluster::start
  assigns only when the constructor returns (:1466); ~Cluster's `reset` nulls it before node 3's
  loops stop (the same window at shutdown). Lifetime violated: a loop-thread callback reaches a
  Node through an owner slot that is null for the Node's whole start and stop.
  Introduced by this quest at consensus:63d57c7 (the hook's first commit); same line at
  18887dc (:1659); consensus main has no rotate case (`git show main:test/transport/groups_test.cc
  | grep -c rotate` = 0), so nothing to run there.
  Class (a callback on a node's loops reaches state whose lifetime is not the node's): in
  rotate_install, the hook's `c.nodes[3]` (:1679), its atomics `reads_armed`, `reads_held`,
  `hello_settled`, `hello_refused` and before_start's handler state `held_mutex`, `held_call`,
  `held_request` (declared after the Cluster, so destroyed before ~Cluster stops the loops).
  Swept the file: the only other options_of hook, fetch-alongside (:3038), declares its state
  before the Cluster and reaches no `c.nodes`; Node's own callbacks capture `this`.
  Fix (c9620a7, test only): before_start hands node 3 to the hook (`held_node`, set before
  `host.start()`), and the hook's and handlers' state is declared before the Cluster.
  Local runs (ASan/UBSan RelWithDebInfo, rotate-held, `.scratch/held-crash/repeat.sh`, host load
  70-100 on 16 CPUs):
  - 7fa6d4a x45 (3 lanes): 37 pass; 3 null reference at :1679 (the crash); 5 `transfers_timed_out
    == 0` (below).
  - Probe widening the window (500 ms sleep after `host.start()` in Node's constructor, scratch
    copies only): 7fa6d4a 5 of 5 null reference at the hook; 18887dc 5 of 5 at its :1659 (so
    pre-existing on the branch since 63d57c7); c9620a7 0 of 5 (3 pass, 2 timeout asserts).
  - c9620a7 x45 (3 lanes): 45 of 45 pass, 21-34 s each, no sanitizer report.
  Observation for the lead (not this fix): `transfers_timed_out == 0` (groups_test.cc:1809) failed
  in 7 runs, each 48-101 s long (ASan plus host load 70-100; passing runs 21-34 s): timed out 1-3,
  sent == delivered, 6 of 7 sent 1878-3393 frames for the 1028-frame image (a restart after the
  heal), one sent 1028 with 1 timeout. None among c9620a7's 45 runs.
  Whether K1's bound should scale with the build (sanitizer) or this host's load is the lead's.

## Messages

- Fix round 1 (lead, CHANGES at 4666a27; reviews/consensus-rotate-correctness.md): F1 fixed
  (R9), F2 fixed (pins case issued under the offer's second CA, control join-ca-offer-order),
  F3 closed by rotate_test redial (R10, lead's ruling), N2 folded (peer-calls asserts refused > 0), N1 kept as specified, N3-N5 notes.

## Next

1. CI run 51429593403 decides A5; A1-A4 jobs at c9620a7 passed; 261223-133326-de8d2b is superseded by a82e57.
2. Lead: the timeout observation under C1 (K1's 15 s bound under sanitizers on a loaded host).

## Blocked on

Nothing.

## Evidence

Crash fix C1 at consensus:c9620a7:

| Criterion | Evidence |
|---|---|
| A1 | 261223-142124-70ce8a (passed; rerun of 261223-133332-0e85ef) |
| A2 | 261223-142044-ceb5df (passed: rotate-sender, rotate-receiver, rotate-held); 261223-142050-a82e57 (passed: rotate-* x40 -j3, rotate-held 40 of 40 under load); 261223-143305-756ce0 (passed: rotate-held 40 of 40 ASan/UBSan); the local probe above is the before (no mutant: the crash is timing; the widened probe shows it 5 of 5) |
| A3 | 261223-142124-b792f2 (passed; rerun of 261223-133334-59749b) |
| A4 | 261223-142125-d36226 (passed; rerun of 261223-133337-447b02) |
| A5 | CI on quest/xapiand/consensus-rotate at consensus:c9620a7 (pushed; run 51429593403) |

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
