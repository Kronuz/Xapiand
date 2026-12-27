# request-deadline: journal

State: ready for review at Xapiand:0bec7a579 (round 5 jobs ended: runs passed, three mutants FAIL; suite green)
Quest: .campaign/xapiand/quests/request-deadline.md (the lead's; never edit it)

## Design

Each criterion's mechanism and sites: docs/mechanisms/request-deadline.md (the how-it-works note); the round 1 design
paragraphs, with their master 6c26ac763 line numbers, are in request-deadline-history.md.

## Doing

- Round 2: master merged. A6: `resolve_index_endpoints(endpoint, bound, writable, ...)`, the bound required, every
  caller names one (table in docs/mechanisms/request-deadline.md "Who states a bound"); test
  tests/test_request_deadline.cc (static_asserts: no call without a bound compiles). A8 W3: `Pins::take`'s head waits
  for room under its token; `search_batch` arms the token at the request's deadline (503 past it); test
  test_request_deadline.cc `test_the_head_of_the_pins_line_leaves_at_its_token`. A5 S10: `found_here` stops at
  `*settled` or the deadline, the rest answer unfounded; test test_shard_map.cc `place` (founds_end_at_the_deadline,
  HeldFounds). S11: `forward_stream` counts bytes, cancels on a mismatch with `length()`; test test_route.cc `bounds`
  (Misread). S12: `StreamedBody::resume(fn)` under `mutex_`.

## Next

1. Round 5 (this run, lead's rulings 1-6): g1-wake seam `index_delete::counted` in `IndexGates::remove` and test
   test_a_gate_wait_behind_a_delete_that_wakes_past_its_deadline_runs_at_once (the old g1-wake mutant fails it
   locally: `FAIL test_index_delete.cc:1271`); W2: `SingleFlight::join` (detached work, every caller a waiter by its
   own token), settings load, reload and save detached, the resolve's bound threaded through
   `resolve_index_settings(path, bound, ...)`; two node tests, mutants w2-load and w2-save fail them locally; W1
   recorded met (ruling 3); no-gate pattern fixed. Then the round's jobs and one suite.
2. Round 5 jobs ended at 0bec7a579: G1 eb0c4d, W2 d63c78, SingleFlight 633758, A6 e56583, gate df095d, delete node
   tests e1e219 passed; mutants failed with FAIL lines: cc34a4 g1-wake2 (`FAIL test_index_delete.cc:1271:
   CHECK(second_ms.load() < 1000)`), 7536b9 w2-load (`FAIL test_node.cc:771: CHECK(first.busy)`), 0e8a90 w2-save
   (`FAIL test_node.cc:797: CHECK(outcome.busy)`). Suite e52ca0 passed (at d734c8d91, the journal commit on 0bec7a579).
   No-gate (ruling 4): the pattern applies now; its test passing at the mutant is pre-existing (Blocked on).
3. Not rerun (lead: only what the new code touches): A1, A2, A3 N-h, A9's jobs ran at d226bc053; the suite at the
   head covers them unless the lead wants their own reruns.

## Blocked on

- A3 N-g: consensus-incoming-deadline (`rpc::Incoming::deadline`) lands after Detent's TSan fix (lead ruling 6).
- A4's two open rows, held by cert-ca-replace (lead ruling 5); the exact changes once the set widens:
  1. src/cluster/server.cc:360 `route(ControlRequest r, done)`: `until = now() + 5 s` becomes the HTTP request's
     bound: `ControlRequest` gains `cluster::WaitBound bound`, set from `bound_of(request)` where the HTTP side
     dispatches a control route, and `route` takes `until = r.bound.deadline()`; the row becomes "the request's
     deadline".
  2. src/cluster/membership_root.cc:745 (the root's scan) and :808 (`applied`): `group->read_applied(fn)` takes a
     token, `group->read_applied(fn, token)`: an RPC's reads arm it at `WaitBound::rpc_entry(call)`'s deadline
     (threaded from the membership RPC that asks), the repair loop's scan passes its loop's stop token; the row
     becomes "the asker's deadline, as a token".
- No-gate's test does not catch its mutant, pre-existing: at this head 261227-104124-79c736 (pattern applies, `ok
  test_a_write_during_a_delete_waits_for_it`), and at master ff75da620 the same mutant on the delete's own gate line
  261227-110220-d21234 (`ok`, the test passes; master's script pattern meets the leave's line first, so it never
  applied there: 261227-105721-361d26 "not applied"). The write during the delete waits behind something other
  than the gate (likely the delete's tombstone). F2 is index-delete's: its test wants a write path that meets no
  tombstone (a node-local index, or the gate's own unit test); the lead's call.
- New test cases in tests/cluster register in tests/cluster/CMakeLists.txt (cert-ca-replace holds it).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | round 3: 261227-084416-56bf3e passed (route attributes_deadline, at d226bc053). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` |
| A2 | round 3: 261227-084416-56bf3e passed (route and search rf1_share). Fails-without from cluster round 92: cluster-r92-s1w `FAIL test_route.cc:598`, cluster-r92-s1s `FAIL test_search.cc:766` |
| A3 | N-h: 261227-084249-0d8bdc passed (test_request_deadline.py at d226bc053); fails without: 261227-084256-2b8225 at nh-share `FAIL: fan: the info view at node2 answers 504 in 4.0 s`. N-g: blocked |
| A4 | round 5: 261227-104121-df095d. Round 4: 261227-093030-0bc9ae (tests/test_request_deadline_waits.py: 114 matches, 77 rows, 0 failures locally); the table in docs/mechanisms/request-deadline.md "Every wait the gate matches"; closure-first review pending |
| A5 | S10, S11: 261227-084424-f3fe68 passed; fails without: 261227-075307-80fd97 (`FAIL test_shard_map.cc:550`), 261227-075310-d1504e. S13: 261227-093021-7835a4 (node tests); fails without: 261227-093024-4b3f73 (s13-join Xapiand:766594808). S12: TSan in CI |
| A6 | round 5: 261227-104118-e56583 (settings resolves too). 261227-084303-f9dbfb passed (test_request_deadline at d226bc053); fails without at the head: 261227-093053-17f57b (a6-default Xapiand:14c685349) |
| A8 | round 5 (all ended as they must): G1 261227-104055-eb0c4d, fails without 261227-104058-cc34a4 (g1-wake2 FAIL); W2 261227-104100-d63c78, fails without 261227-104103-7536b9 (w2-load FAIL), 261227-104106-0e8a90 (w2-save FAIL); SingleFlight 261227-104116-633758; delete node 261227-104123-e1e219; gate 261227-104121-df095d; suite 261227-104126-e52ca0. W1: met (ruling 3). Round 4: G1: 261227-093010-016303 passed; fails without: 261227-093016-d38c02 (g1-write Xapiand:95788607f, FAIL), 261227-093019-ca748a (g1-pass Xapiand:4ea0dc1dc, FAIL); g1-wake 261227-093013-8b5d08 survived (no seam then). N1: 261227-093021-7835a4; fails without: 261227-093027-4119aa (n1-fixed Xapiand:c28f4a6a8). W3: 261227-084303-f9dbfb; fails without 261227-075305-7c8a9f. W4, W1 probe: 261227-084213-6cd402 passed; fails without: 261227-084228-5b8f8a (`FAIL test_pool.cc:1140: CHECK(waited < 5s)`), 261227-084243-ef8acb (w1-token, `FAIL ../tests/test_pool.cc:1168: CHECK(cancelled)`). Gate: 261227-093030-0bc9ae. Suite: 261227-093104-65bf82 |
| A9 | round 3: 261227-084249-0d8bdc and 261227-084430-772b15 passed; fails without at the head: 261227-093056-522807 (a9-from-arrival Xapiand:2063c664d) |
| A7 | <CI at the head> |

## Result

<pending>

## Rulings I made

- Round 5, g1-wake: the seam is a second `index_delete::Seam`, `counted`, awaited once per gate delete after its count
  and before its first check (a no-op unset); the test holds the delete there past its 200 ms deadline while a write
  queues behind it, so only the leave's own wake can wake the write.
- Round 5, W2: one mechanism, `SingleFlight::join(key, load, probe, post, token)`: the first caller posts the work to
  the pool's control loop (`DatabasePool::post_detached`), every caller waits by its own token; with no loop the first
  caller runs it inline (shutdown). The work's `Lead` is its parameter, so a frame destroyed unrun still ends the
  flight. `run` keeps its inline leader for schemas_lru and the leave.
- Round 5, W2: a save is per request content, so it is a flight of its own (`settings_own`, keyed by a number): no
  other request joins it. A reload (after a version conflict) is the same: it wants the settings as they are now.
  The save's work stores into the cache (with the request's epoch), so a request answered 503 still sees it land.
- Round 5, W2: `resolve_index_settings` and `IndexResolverLRU::resolve_index_endpoints` take a required
  `cluster::WaitBound` (A6's class); manager passes the resolve's bound, tests `unrequested`; test_request_deadline.cc
  asserts no call without one compiles. The requester's token is `task::deadline` on its host, as pool.pin's; past it
  `busy` (503 Retry-After).
- Round 5, W2: `waiting()` counts a join's first caller too: test_concurrent_first_uses waits for N, not N - 1.
- W1 (lead ruling 3): met by the token `caught_up` passes; the apply after the probe never parks (consensus settles a
  read only once applied >= read index; strata reports applied after its apply). Note: request-deadline.md "The
  apply after a read's probe".

- A6: the bound moves to the second parameter, `resolve_index_endpoints(endpoint, bound, writable, ...)`, as
  `DatabaseHandler(endpoints, bound, flags)` has it; a defaulted parameter cannot precede it.
- A6's fails-without is compile-time: static_asserts in tests/test_request_deadline.cc, whose message carries FAIL.
- S12 has no plain mutant: its defect is a data race, which TSan in CI shows; the fix is the method under `mutex_`.
- S11's mismatch answers the call's failure as `Fault::cancelled` (504, unknown outcome), the conservative answer.

- A9's test is a new file (tests/cluster/test_request_deadline.py), not only the checkpoint case: without the
  re-cache write that case meets the miss only when a notice lands after the leader's last read, so it cannot
  fail deterministically; the new test changes the record mid-body and so does.
- The relayed case streams 8 MiB over 11 s: the forward's call deadline is the request's plus 1 s per MiB, fixed
  at the call's first frame, so a relayed stream slower than about 1 MiB/s plus 8 s still answers 504 at the
  forwarder. That ceiling is SN1's (A8's table), not A9's.
- W4: `take_turn(flags, bound, cancel, use)` waits until `min(now + turn_timeout, bound.deadline())` for a requested
  bound and the turn timeout alone for `unrequested` (its own bound for a turn is the timeout: tests and config set it
  above 30 s). Callers with no request (autocommit, settle_merges, shutdown close, FLUSH) pass `unrequested`.
- W1: `caught_up(bound, cancel)` arms the bound as a token into `read_applied`; past it `not_available`. Only the quorum
  probe takes it; strata's `applied_at` does not (Blocked on).
- G1: `IndexGates(timers)` arms each waiter's deadline on the pool's control loop, so a gate taken on a thread with
  no host (a request's reactor) still ends by its bound; tests build the gates on their own ControlLoop.
- G1: past its token a waiter acquires when the gate is free at that moment (the check under `mtx_` comes first);
  else a write, an entered write or a pass only stops waiting, and a delete leaves as `release` does.
- G1: schemas_lru's foreign gates take the handler's bound and no token (the handler carries none); search_views'
  pass_gates takes `bound_of(request)` and http's cancel token; a requested leave's gate its bound, a detached one's
  none.
- N1, S13 tests use the delete's own seams, not `replica_step` (which only founds and joins await: a leave runs
  neither): S13 holds the delete's leave at `index_delete::step` "acking"; N1 records each peer ask's deadline through
  a new seam `index_delete::asking`, called before the ask.
- A4's gate is a script, tests/test_request_deadline_waits.py: every src line its patterns match is named by a row
  (file plus a text of its line) and every row names a line; declarations, definition heads and L_CALL lines are not
  waits. Rows say "not a request's" with their runner for membership, start and shutdown waits.
- W4 pinned proposer: `checkpoint_in_turn(token)` waits by the turn timeout and the request's token, no deadline: an
  upload's chunks stream in the client's time (A9). The token travels through `group_proposer(group, proposer, token)`,
  declared in shard_group.h because handler.h is outside the set; in-turn proposers pass `{}` (no turn wait).
- N1/S13: `nudge`'s peer asks at `min(bound.deadline(), now + 5 s)`. Round 3 skipped this node's leave when one ran,
  which broke test_a_write_during_a_delete_waits_for_it (the write answered 503 at once instead of waiting for the
  delete). Round 4: this node's leave is one SingleFlight per path (`leaves`, `leave_once`): met, reconcile and a
  nudge start or join it, a nudge's join ends by the request's deadline (an Expiry token); met still returns at once
  while one runs (`leaving`). A peer's ask (run with coordinator false, a relayed DELETE) runs its own leave: R6's
  test_a_stale_leave_keeps_a_recreated_index needs two leaves, which the ack's stamp orders.
- N-h: each fan_view relay takes what remains (the journal's design); test seam XAPIAND_PART_VIEW_DELAY="K=MS" delays
  the serving of shard K's info part.
