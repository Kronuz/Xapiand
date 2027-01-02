# snapshot-begin-resend: journal

State: waiting on jobs (evidence round at consensus:3ffcd17; ids follow) 270101-164958-e1895b 270101-165005-7bb185 270101-165010-2b9594 270101-165016-75ca55 270101-165021-7ec331 270101-165028-f463a4 270101-165035-1efc81 270101-165043-8271d1
Quest: .campaign/xapiand/quests/snapshot-begin-resend.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- consensus:2a07db0: `SnapshotChannel` resends its Begin at the first `run_one` tick `resend`
  after the last one, until Accepted or the flight ends. Tests: `snapshot_first_flight_test
  lost|unanswered` (new cases), `snapshot_begin_repeat_test` (new); docs/mechanisms/
  snapshot-channel.md, "The Begin resend".
- consensus:3ffcd17 (msg-1): the Driver's `Install` takes the group's `Timing` and passes
  `snapshot_timeout` and `rpc_timeout` to the channel (driver.h:311, driver_install.h:72). The
  first-flight test's bound is now four of its group's 40 ms `rpc_timeout` (was the 500 ms
  default): `lost` and `unanswered` install 85 ms after the heal; with the two driver lines
  reverted (local, quiet light) `lost` FAILs at 545 ms. So the test shows a non-default
  `rpc_timeout` reaches the channel.
- Mutant: `mutant/snapshot-begin-resend-nosend` = consensus:d9fa12b (3ffcd17 with the resend's
  `if` made false; a local branch, the jobs' --commit).
- Local iteration (quiet light, `build-iter/`, RelWithDebInfo; not evidence): ctest -R
  `consensus_worker|consensus_driver|consensus_snapshot|consensus_install_request|
  consensus_transport_peers|consensus_consensus`: 76 of 76 pass at 3ffcd17.
- Job commands: `.scratch/snapshot-begin-resend/submit.py FIX MUTANT` in the code worktree
  (ignored; three TSan shards cover the 76 tests exactly).

## Next

1. When the jobs end: fill the Evidence rows from their results; all passed, State "ready for review";
   a failure, reproduce it in `build-iter` (a TSan one: check it at main's commit first).

## Blocked on

Nothing.

## Messages

- msg-1 (lead: pass the group's Timing to the channel, then evidence and push): done at
  consensus:3ffcd17 as option 1; the first-flight test's 40 ms bound shows the group's value
  arrives (545 ms FAIL on the default). Evidence submitted this round.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 270101-164958-e1895b `first_flight_lost` at 3ffcd17 (pending); 270101-165005-7bb185 fails-without at the no-resend mutant d9fa12b (pending) |
| A2 | 270101-165010-2b9594 `first_flight_unanswered` + `snapshot_begin_repeat` at 3ffcd17 (pending); 270101-165016-75ca55 `unanswered` fails-without at d9fa12b (pending) |
| A3 | 270101-165021-7ec331 plain set + host-transport snapshot cases (pending); macOS TSan, D251 options, shards 270101-165028-f463a4, 270101-165035-1efc81, 270101-165043-8271d1 (pending) |
| A4 | docs/mechanisms/snapshot-channel.md, "The Begin resend": when, how often, until, its cost, and the receiver's answer to a repeat in each state (why it is safe), at consensus:3ffcd17 |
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
- The channel keeps its `resend` default (`Timing{}.rpc_timeout`) for callers that build one
  directly (tests); the Driver always passes its group's.
- A3's plain job adds the host transport's snapshot-carrying `groups` cases (install,
  rotate-sender/-receiver/-held, upload, driver); its TSan shards run the 76-test set above.
  The rest of the suite is CI's (A5).
- Session title: this is a subagent of the lead's session, not a session of its own.
