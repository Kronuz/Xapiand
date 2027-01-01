# snapshot-begin-resend: journal

State: blocked on lead: the resend interval's source needs include/consensus/driver.h and driver_install.h, outside the file set (see Blocked on); code at consensus:2a07db0, no evidence submitted
Quest: .campaign/xapiand/quests/snapshot-begin-resend.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- consensus:2a07db0 (quest/xapiand/snapshot-begin-resend, not pushed): `SnapshotChannel` resends
  its Begin at the first `run_one` tick `resend` after the last one, until Accepted or the flight
  ends. `resend` is a new constructor argument, default `Timing{}.rpc_timeout` (500 ms). The Driver
  still builds the channel with `snapshot_timeout` only, so a Driver group resends at 500 ms
  whatever its own `rpc_timeout`. Tests: `snapshot_first_flight_test lost|unanswered` (new cases,
  CMake entries), `snapshot_begin_repeat_test` (new); docs/mechanisms/snapshot-channel.md, "The
  Begin resend".
- Local iteration only (quiet light, `build-iter/` in the worktree, RelWithDebInfo; not evidence):
  first-flight `lost` and `unanswered` install 545 ms after the heal on one flight (the resend at
  500 ms + 45 ms of transfer); `first`, `gone`, `corrupt` unchanged (50 ms; 60.08 s and 60.00 s
  first flights). `snapshot_begin_repeat` 8 checks pass. ctest -R `consensus_worker|
  consensus_driver_install|consensus_snapshot|consensus_install_request|consensus_transport_peers`
  plus `consensus_consensus`: all 44 pass.

## Next

1. Lead rules on the resend interval's source (Blocked on). Option 1: apply the two-line patch,
   rebuild `build-iter`, rerun the first-flight cases, commit.
2. Evidence round at the head: A1 `ctest -R consensus_snapshot_first_flight_lost` plain, and the
   same `--fails-without` at `mutant/snapshot-begin-resend-nosend` (head with the resend's `if`
   made false); A2 `consensus_snapshot_first_flight_unanswered` + `consensus_snapshot_begin_repeat`
   plain, `unanswered` `--fails-without` at the same mutant; A3 macOS TSan of the ctest set above
   (`--env TSAN_OPTIONS=ignore_interceptors_accesses=0:ignore_noninstrumented_modules=0`, D251),
   sharded under 30 min each (first-flight gone/corrupt simulate 60 s flights: their own shard).
   Then push the branch once, State "waiting on jobs ...".

## Blocked on

Lead: where the resend interval comes from. The quest says "each rpc_timeout"; the channel learns
a group's `rpc_timeout` only through its constructor, which the Driver calls in
`include/consensus/driver.h:311` (`Install(Worker& worker, std::uint64_t timeout) : channel(worker, timeout)`)
and `include/consensus/driver_install.h:72` (`std::make_unique<Install>(*g.worker, g.timing.snapshot_timeout)`),
both outside the file set (the Worker's Timing is private, in worker.h, also outside).

1. Recommended: add those two files to the file set. `Install(Worker& worker, const Timing& timing) : channel(worker, timing.snapshot_timeout, timing.rpc_timeout)`
   and `std::make_unique<Install>(*g.worker, g.timing)`: each group resends at its own
   rpc_timeout, one source for the value. The tests stay as they are (the bound is four default
   intervals; at the test group's 40 ms the Begin counts stay 2, 1 and 2).
2. Keep the default: equal to option 1 for every consumer today (Xapiand sets no rpc_timeout;
   Detent's profile is 500 ms), but a group with another rpc_timeout resends at 500 ms.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <none: the round waits for the ruling> |
| A2 | <none> |
| A3 | <none> |
| A4 | docs/mechanisms/snapshot-channel.md, "The Begin resend": when, how often, until, its cost, and the receiver's answer to a repeat in each state (why it is safe), at consensus:2a07db0 |
| A5 | CI at the landed commit |

## Result

<Pending the evidence round.>

## Rulings I made

- The resend runs in `run_one`, the channel's one clock: it fires at the first tick past the
  interval, on a Driver at the group's next step. A leader with a flight keeps its heartbeat and
  keepalive deadlines (core_drive.h:18, :32), so its group steps each heartbeat; `lost` proves
  the Driver path end to end.
- A resend waits for an empty control slot (the previous Begin handed to the transport whole):
  at most one Begin queued in the channel. A receiver holding a Begin Busy holds at most
  snapshot_timeout / resend repeats behind it per flight (documented).
- The resend stops at the flight's first Accepted; a later repeat's Accepted is taken as today's
  (no-op while Chunks flow; on an ordered session it precedes every Credit).
- The receiver cases (a repeat after a lost Accepted, behind a Cancel, after the Result) got their
  own test, `test/snapshot_begin_repeat_test.cc`, instead of a function in worker_test_transfer.cc:
  that suite's registration is in worker_test.cc and worker_test_support.h, outside the file set.
- Session title: this is a subagent of the lead's session, not a session of its own.
