# snapshot-begin-resend review: correctness

Commit: consensus:3ffcd17739e4c9c5802d9f28083f52d9443f382c
Verdict: APPROVE
Date: 2027-01-01

## Evidence I relied on

The evidence round, all ended at 3ffcd17: 270101-164958-e1895b (`lost`, 85 ms) and
270101-165010-2b9594 (`unanswered` + begin_repeat) pass; 270101-165005-7bb185 and
270101-165016-75ca55 fail at the mutant as required (`lost` at 30000 ms, 8 FAIL lines);
270101-165021-7ec331 (plain set) and the TSan shards 270101-165028-f463a4,
270101-165035-1efc81, 270101-165043-8271d1 pass. CI was not terminal when I read it. The
mutant consensus:d9fa12b differs from the head only in the resend's `if` (`false && ...`,
snapshot_channel.h:171), so the A1/A2 fails-without jobs test exactly the resend.

## What I checked myself

Code reading of `git log main..3ffcd17` (2a07db0, 3ffcd17) against the four named risks:

1. Receiver vs a repeated identical Begin (snapshot_channel.h:244-261; receiver code unchanged
   on this branch). Order of checks: same session+key canceling -> taken unanswered (:247); own
   control busy -> Busy, reprocessed by run_one (:250, :127-133); completed same key -> Result
   with the completed key and body (:251-253); in-progress same key -> Accepted on the same
   reservation (:255-258); another transfer -> Busy (:256); else reserve (:260). No path
   reserves twice or throws "conflicting Begin" for an identical descriptor: the resend
   re-encodes `sending_->info`, the copy taken at the first Begin (:168, :173, :232-235). A
   resend cannot follow the sender's Cancel: the source-change branch runs first and returns
   (:158-164), Cancel waits for an empty control slot, and `sending_` is reset with it. Across
   a session close: the sender resets `sending_` (:77), so no repeat crosses a sender-side
   close; a receiver-side close resets `completed` (:80), and the Driver's reopened session is
   identical (driver_install.h:85-94), so a later repeat is swallowed while the old transfer
   cancels, then reserves once after it clears. All transfer frames ride the Bulk lane in
   order (transport/host_transport.h:918-921), so every repeat precedes the Chunks and every
   repeat's Accepted precedes the first Credit; a stale repeat after a completion cannot
   arrive without reordering.
2. Sender: the resend needs `!accepted`, an open session and an empty control slot (:171-173),
   at most one Begin queued; it calls no Worker function, so it neither resets nor extends the
   flight's progress clock (the Core's `peer.snapshot->active`, core_drive.h:31). It fires only
   on a group step (the Driver arms on the Worker's deadline, driver_loop.h:172); a leader with
   a flight always has its heartbeat deadline and cannot rest (core_drive.h:18, :75), so the
   effective interval is `rpc_timeout` rounded up to a heartbeat step, as documented.
3. Timing: the Driver's Install is the only production constructor (driver.h:311,
   driver_install.h:72); Xapiand and strata construct none; Detent keeps rpc_timeout 500
   (detent_authority/service_options.cc:307). The remaining defaults are tests. rpc_timeout 0
   is refused by the Core (core_lifecycle.h:39) and the channel (snapshot_channel.h:44); a
   tiny value cannot spin: a repeat needs `now_` to advance by `resend` (>= 1 ms) and an empty
   slot, and the step loop is bounded by turn_budget.
4. Tests: snapshot_first_flight_test runs on a simulated clock (Cluster::round advances the
   inline schedulers, test/snapshot_first_flight_test.cc:210-238), so the `4 * resend` bound is
   not load-sensitive. `lost` and `unanswered` check values (elapsed ms, Begin count 2,
   Accepted-per-Begin before the last Credit, one Result, Installed release, the image and
   state by value, the replayed Begin's second Result).

Probe job 270101-170038-1e12a5 (exit 0; every expectation met), from
`.scratch/xapiand/review-snapshot-begin-resend-correctness/probe.sh` and
`snapshot_first_flight_probe.cc` (the test plus two cases), in its own slot:

- P1 `blackhole`: every Begin of the first flight dropped: the flight must still end TimedOut
  within [snapshot_timeout, +1 s], the second must install, and the repeats be at most
  flight / resend + 2.
- P2 `mute`: every Accepted from node 3 dropped during the first flight: one reservation, the
  first flight ends TimedOut at the flight length, its Cancel not undone, the second installs
  once (one validation, one activation, state equal by value).
- P3: the Driver's Install reverted to the default resend (driver.h:311 without rpc_timeout):
  `lost` must FAIL, a job-level fails-without for 3ffcd17's Timing plumbing (the journal's
  545 ms is a local run).

Results: P1 the first flight released after 60000 ms with 1500 Begins dropped (= flight / 40 ms),
the second installed; P2 1500 Accepted dropped, 1501 Begins taken, one Result, first flight
released after 60000 ms, one validation and activation; P3 `lost` FAILs at 545 ms on the
default resend (the Timing plumbing has a job-level fails-without).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | gap | this branch | A Busy receiver holds up to snapshot_timeout / rpc_timeout repeats per flight (the doc's own bound), but the group's transfer inbox is 256 (driver.h:328) and drops past it (driver_calls.h:74); nothing ties the two. At defaults 120 fit; below 234 ms rpc_timeout (the test's own 40 ms gives 1500) a long Busy fills the inbox with repeats and drops other peers' frames behind them (a Cancel, a Chunk). | driver_calls.h:74, driver.h:328, snapshot_channel.h:171 | Owner's call: keep (defaults and Detent's 500 ms fit 2x); back the resend off (double per repeat, about log2 repeats per flight); or refuse a Timing whose ratio exceeds the inbox. | resend bounded by receiver capacity | |
| F2 | no | gap | main | Head-of-line across peers: a Busy frame at the front of a group's transfer inbox stops the loop (driver_install.h:131), so another peer's frames behind it (the old leader's Chunks or Cancel) wait until the Busy one clears, at worst the receive timeout. Repeats only queue behind it. Hunt candidate. | driver_install.h:119-132 | Hunt row for the lead. | transfer inbox ordering | |
| F3 | no | nit | this branch | snapshot_begin_repeat_test checks only the answer's kind; it does not decode the repeat's Result key and body against the first Result. It characterizes receiver behavior this branch does not change, so it passes at the mutant too (expected, not a fails-without). | test/snapshot_begin_repeat_test.cc:50-55 | Compare the decoded key and body of both Results. | | |
| F4 | no | nit | this branch | docs/mechanisms/snapshot-channel.md's last paragraph has one line past the file's wrap width ("its Accepted is lost, install on the first flight within four of the group's 40 ms ..."). | docs/mechanisms/snapshot-channel.md:80-82 | Rewrap. | | |

## Not run

- CI at 3ffcd17: not terminal when read (A5 is the tool's gate).
- No TSan run of my own: the quest's three shards cover it.
- Host-transport (real sockets, real clock) behavior of the resend under load: no test there
  counts Begins (grep of test/ for TransferKind::Begin), so extra repeats cannot fail one.
- Session: a subagent of the lead's session, not a session of its own.
