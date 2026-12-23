# consensus-rotate review: correctness

Commit: consensus:4666a27b57f625fbf41e405d4bd04a8a98774183
Verdict: CHANGES
Date: 2026-12-23

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

All 14 of the quest's jobs were still queued at review time (261223-103951-a62005 through
261223-104027-d0afd4), and so was CI (macos-arm64, linux-asan-ubsan, linux-tsan). None is a gap
here. Their results settle A1-A5 once they run. I checked that every fails-without commit
(548390a, f6be5da, 25bfc07, dc581db, b376470, 066ee1b, 3eba68a, 581ff46, ec4adfb, 96ea8b2) has
4666a27 as its parent and holds only its mutation. I also read each mutant against the case that
should kill it: all but the ordering hole in F2 are aimed right.

## What I checked myself

I read the lifecycle by hand: Drain, `pending`, the old link's slot, `feed`'s graceful close,
`ended` and its redial, the abort at `drain_by`, and `wins` (N14) at both ends. I walked a rotate
racing an idle drain, a peer rotating at the same time, a reload during a reload, a handshake in
flight on each side (including the accept rehomed across loops, R2's `Since`), and a dial failure.

Probes live in `.scratch/xapiand/review-consensus-rotate-correctness/` in the home checkout
(`run.sh`, `redial_probe.cc`, output in `run-4666a27.log`). They are a local Release build under
`quiet light`, at 4666a27 and at bc89f1a:

- `redial_probe`: one Bulk group frame is queued to node 2, whose address is a TCP listener that
  accepts and closes, and nothing else is sent. Head: 3 dials at 0.5 s, 15 at 3 s, 30 at 6 s
  (LOOP). Base: 1, 1, 1.
- Mutant `join-ca-offer-order` (`std::rotate(cas.begin(), issuer, issuer + 1);` deleted):
  `consensus_transport_admission_nodes_pins` still passes, so the mutant survives.

Rerun with `run.sh [head] [base]`.

Answers to the lead's questions, where nothing blocks:

1. Q1 (calls). No started call aborts before `drain_by`. Calls placed during the drain wait in
   `pending` and go out once on the next link. The rotator's own unsent calls, and the peer's
   calls above the Drain id, end `not_processed`, as the spec's step 1.1 says (N1). Group frames:
   what `feed` put on the old connection arrives before close_notify, and the rest stays in
   `active` for the redial. A Bulk link with its lane is aborted at `drain_by`. A link from a
   pre-rotation handshake is moved at `established` (host_transport.h:1227-1231), on both the dial
   and the accept side: links.h:196, :297, :344 carry `Since.rotation` through the rehome, and
   :544 records it.
2. Q2 (`wins`). It cannot deadlock. An end dials only after its old link `ended`, which needs that
   link's reader done, so its close_notify, or its abort's shutdown, is already on the wire to the
   refusing end. That end then reads out within the network delay, or `dead_after` (5 s) of
   silence. Two ends refusing each other would each need an old link not read out while dialing,
   which the dial precondition excludes. A refused Bulk dial ends `lost` and redials after `redial`
   through R4. A refused Control dial redials on Raft's next send.
3. Q3 (loops). Each loop's `Links::reload` and `rotate_links` run on that loop. `applied` is posted
   to loop 0 by whichever loop decrements `left` last (host_transport.h:556-564), and the `applied`
   case checks this. Two `reload` calls from different threads can land in different orders on
   different loops; that predates this branch (N5). TSan coverage of the new paths is CI's
   linux-tsan row, still running.
4. Q4 (`join`). The member's leaf must chain, with `chains_to` and a single-anchor store, to an
   offered CA whose key pin is in `pins`. The issued certificate must chain to an offered CA. A
   same-subject pair resolves by signature, and the pins case checks this both ways. The ordering
   gap is F2.
5. Q5 (tests and mutants). The tests check values. The gaps are F2 and F3; the notes N2 and N3.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | R4's frames-only redial never ends. `waiting()` (host_transport.h:1105-1109) counts the Bulk lane's queued group frames, and the dial callback re-arms `redial` for them after every failed dial (:1096-1100); `expire_rpc` pumps again (:1892-1898). Group frames on Bulk are never dropped (only `settle`/`reset` erase an `Active`, :1005, :1039), and `remove_node` (:531-540) does not clear the lane. So a Bulk transfer's leftover frames to a peer that is down, or removed, redial about every 200 ms for as long as the host runs. Base dials once, then only on the next send. R4's stated purpose, a dial refused by N14's `wins`, is a `lost` dial, not a `failed` one. | `redial_probe` at 4666a27: 30 dials in 6 s with nothing sent; bc89f1a: 1 | Re-arm for frames only after a `lost` dial (the refused-hello case R4 needs), or end it when the node is unrouted, or bound it by attempts. Test: a rotate/links case where one queued Bulk frame to a peer whose handshake fails makes at most a small number of dials in 3 s, with a fails-without mutant that re-arms after `failed` | Redial lifecycle: every armed redial has an end condition | "" |
| F2 | yes | gap | this branch | `Joined::ca`'s "issuing CA first" (admission_join.h:971, D6 item 3) is untested. Every success in `pins_case` is issued under B while the offer is `bundle.pem` = [ca2, ca] = [B, A] (admission_nodes_test.cc:1245-1268). The issuer is already first, so the `std::rotate` does nothing, and deleting it passes the suite. | Mutant `join-ca-offer-order` survives (`run-4666a27.log`) | Add a case where the issuer is not the offer's first CA (an Issuer under A with offer [B, A] expecting `{a, b}`, or offer [A, B] issued under B expecting `{b, a}`), and add `join-ca-offer-order` to admission_mutants.py as its control | Join over pins: each D6 rule has a killing case | "" |
| F3 | yes | gap | this branch | R4 has no fails-without test. No mutant in rpc_mutants.py reverts `waiting` at host_transport.h:1077, :1097 or :1894 to calls and holds only. `rotate-held` probably still passes without R4: the transfer restarts at `snapshot_timeout` (3 s) inside the case's 60 s, and frames sent and delivered stay equal. So the claim "a transfer never waits for its own timeout" (rpc-lane.md, Rotation) has no proof. | Mutant list in test/transport/rpc_mutants.py:85-111; groups_test.cc rotate_install's assertions check no latency | With F1's fix, a mutant that drops frames from `waiting` must fail a case that times the transfer's resumption after a refused (`lost`) redial, well under `snapshot_timeout` | Redial lifecycle | "" |
| N1 | no | nit | this branch | Calls placed at the rotator just before the rotation, begun on the lane but not yet sent (a pool ticket, or the queue), end `not_processed` at `drain()` (rpc.h:462-468) instead of joining `pending` for the redial. This is spec'd (step 1.1) and retry-safe, but it is a caller-visible outcome of a rotation. Owner's call: keep it, or move unsent calls back to `pending`. | rpc.h:466-468 `not_processed(~0)` | Optional | Calls cross a rotation | "" |
| N2 | no | gap | this branch | `peer-calls` (rotate_test.cc:241) checks `ok == served && ok + not_processed == K`. It also passes if all 16 are ok, so it never shows that any call was unstarted at the Drain. The journal's run had 16 of 16 not_processed. | rotate_test.cc:241 | Assert `refused > 0` | Values, not counts | "" |
| N3 | no | gap | this branch | C4 is tested on the dial side only. An accepted handshake in flight across a rotation, rehomed to its Bulk loop with `Since` (links.h:330-347), is correct by reading but has no case. | rotate_test.cc:259-287 holds only `connection.dialer()` | A `handshake` variant holding host 2's accept while host 2 rotates | Stale-at-establishment | "" |
| N4 | no | nit | this branch | A Control link, or a Bulk link with the RPC lane off, rotates by a graceful close with no `drain_by` abort (host_transport.h:1256-1257). Its life past the rotation is bounded by the peer's answer, `dead_after` and the stuck rule, not by "handshake deadline + drain_by" as the spec states. | host_transport.h:1243-1258 | Document the bound, or abort at `drain_by` too | Stale link's bound | "" |
| N5 | no | nit | main | `reload()` from two threads at once can apply in different orders on different loops, so loops end on different contexts. This predates the branch (the old loop of `asio::post` had the same shape). | host_transport.h:548-564 | Document "one caller at a time", or sequence through loop 0 | Reload ordering | "" |

## Not run

- The quest's 14 jobs and CI (TSan included) were still queued; I reran none of them.
- Not run with TSan locally.
- F3's claim that `rotate-held` survives without R4 is by reading, not a mutant run. Run that
  mutant with F1's fix.
- F1's removed-node variant (unrouted, so `connect` returns null at once and the loop is timer
  wakeups only) is by reading. The probe ran the down-but-routed variant.
- Not run: a reload that lands mid-way through another reload's drain, or the Bulk-lane-off
  rotation path; both by reading only.
- This reviewer runs as a subagent, not a titled session.
