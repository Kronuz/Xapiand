# request-deadline: journal

State: round 3 ready for review at Xapiand:d226bc053 (A8 W1, W4; A5 S13 and A8 N1 code; A3 N-h); G1 and W2 blocked on lead: design check of their lifecycle tables
Quest: .campaign/xapiand/quests/request-deadline.md (the lead's; never edit it)

## Design (one paragraph per criterion; sites at master 6c26ac763)

- A1, A2 (moved back to cluster by D205): already on master. `ShardMap::replace_attributes(..., deadline)`
  (shard_map.cc:607, shard_map.h:130) and the shares `possible(...)` (write_route.cc:298) and `waits`
  (search.cc:201); tests test_search.cc:755 `rf1_share`, test_shard_map.cc. Evidence here is their tests rerun
  at this head; no code.
- A9 (this round): the deadline counts from when the body is complete. `deadline_of` =
  `max(begins, received) + request_budget` (search_views.cc:163); `Request::received` is set at dispatch
  (buffered: the body is already whole) and again at a streamed body's eof (`Request::read_chunk`,
  search_views.cc:~4065); `index_streamed_blob` re-bounds its handler after `upload_stored` with
  `db_handler.part(bound_of(request))` (search_views.cc:~1268), so the record read in `index_uploaded`
  (schemas_lru.cc record_schema, `stamped`) has the budget. The other named sites (shard_map.cc:143-146 erase,
  schemas_lru.cc:398-400 unavailable) are correct as they are: the cache erase is right, only the bound was
  wrong. A relayed stream's serving node gets the same (its Request's read_chunk eof). The forwarder's forward
  call keeps `deadline + 1 s per MiB` (write_route.cc:540): the lane fixes a call's deadline at its first
  frame, so that ceiling stays (SN1, A8's table). A9 is self-contained: it can land alone.
- A3 N-g (forwarded deadline): the existing wire field is the lane Call frame's `timeout_ms` (consensus
  transport/rpc.h:49, :791, :852): the serving lane already holds the forwarder's deadline as `c.deadline`, but
  `lane::Incoming` does not expose it. Mechanism: the lane exposes it (Incoming gains `deadline`, a consensus API
  change, no wire change), `rpc::ServerCall::deadline()` (rpc.h/.cc), `WaitBound::rpc_entry(call)` =
  `min(call.deadline(), now + request_budget)` (deadline.h), and HttpRelay gives the relayed Request that bound
  (http_relay.cc, search_views.h: outside the set). Blocked on: see below.
- A3 N-h (fan_view): any shard's failure answers the request (search_views.cc:1203-1230), so a later shard
  has no use for time an earlier one leaves: each relay takes what remains, `deadline` (search_views.cc:1217),
  not `share(deadline, n - k)`. Test: a fan whose first shard needs more than D/n answers whole; mutant restores
  the equal share.
- A4: docs/mechanisms/request-deadline.md, the grep table (every wait: site, source of time), built with A8's
  gate definition (design fourth check W4).
- A5: S10 `found_here` (shard_map.cc:952-963) stops chaining once `*settled` or past `deadline`; test on
  `replica_step` holding the second found (test_shard_map.cc). S11 `forward_stream` (write_route.cc:538-575)
  counts bytes and cancels on a mismatch with `length()`; S12 `StreamedBody::resume` cleared through a method
  under `mutex_` (write_route.cc:392-403). S13 `gone()` is index_delete.cc:639-757: outside the set.
- A6: `XapiandManager::resolve_index_endpoints` defaults `bound = cluster::unrequested` (manager.h:292); the
  bound becomes required. Callers in the set: manager.cc:215, :1783, wide_search.cc:117; outside: main.cc:743,
  index_resolver_lru.cc:183, :231.
- A8: G1 and N1 are index_delete.{h,cc}; W1 pool.cc:390-403, shard_group.cc:1069-1075, shard.cc; W2
  index_resolver_lru.cc:186, :326, :650; W4 pool.cc:370, shard.cc:681, :691; all outside the set. W3
  `wide_search::Pins::take` (wide_search.cc:45-65) is in the set: wait for `room` under the token, and a wide
  search always carries a budget (handler.cc:1593, outside).
- A7: CI at the landed head.

## Doing

- Round 1 (A9): passed. Code Xapiand:1387941cb, note Xapiand:c5d45c8db; jobs 261227-070708-671826, 261227-070710-b1ef63
  pass; mutant mutant/request-deadline/a9-from-arrival (Xapiand:cefd40814) job 261227-070720-2cf265 `FAIL: relayed: a
  8 MiB blob over 11.0 s at node2 answers 503 0.0 s after its body, within 8 s: ... The root did not answer the record
  of index 'late'`.
- Round 2: master merged. A6: `resolve_index_endpoints(endpoint, bound, writable, ...)`, the bound required, every
  caller names one (table in docs/mechanisms/request-deadline.md "Who states a bound"); test
  tests/test_request_deadline.cc (static_asserts: no call without a bound compiles). A8 W3: `Pins::take`'s head waits
  for room under its token; `search_batch` arms the token at the request's deadline (503 past it); test
  test_request_deadline.cc `test_the_head_of_the_pins_line_leaves_at_its_token`. A5 S10: `found_here` stops at
  `*settled` or the deadline, the rest answer unfounded; test test_shard_map.cc `place` (founds_end_at_the_deadline,
  HeldFounds). S11: `forward_stream` counts bytes, cancels on a mismatch with `length()`; test test_route.cc `bounds`
  (Misread). S12: `StreamedBody::resume(fn)` under `mutex_`.

## Next

1. Round 3 (this agent): required bounds in the widened tests and Shard (msg-1501); W1, W4 (take_turn at
   min(turn_timeout, bound), caught_up under the bound's token, every caller names bound and token; msg-1502); N1 and
   S13's code (nudge: peer asks at min(bound, now + 5 s), this node's inline leave deduped through `leaving`); N-h's code
   (fan_view relays take what remains). Build, targeted tests, mutants.
2. G1: lifecycle table in docs/mechanisms/request-deadline.md "The index gate's waits end": design check first.
3. W2: SingleFlight's leader runs the load inline, so a token covers joiners only; D208's shape needs a detached leader
   (a new state for the flight): lifecycle table and design check before code.
4. Tests still to write: N1/S13 (tests/test_index_delete_node.cc, outside the set), N-h (a slow-shard seam and a
   cluster case), A3 N-g against consensus-incoming-deadline.

## Blocked on

- N1/S13 tests: their cluster fixture (a node with a cluster server, `index_delete::gone`, `met`) is
  tests/test_index_delete_node.cc, outside the set: widen it.
- W1's apply half: strata `group::read_applied` passes its token to the quorum probe only; `applied_at` waits with none
  (a strata change; noted under "Open" in the mechanism note). Options: strata takes the token there (recommended), or
  the A4 table lists it as an exclusion (local apply at a leader).
- New test cases in tests/cluster register in tests/cluster/CMakeLists.txt (cert-ca-replace holds it).
- A3 N-g: consensus-incoming-deadline (`rpc::Incoming::deadline`) lands first; the consensus pin bump in the root
  CMakeLists.txt waits for it and for cert-ca-replace, which holds that file.
- src/database/handler.h:412 still declares `group_proposer(ShardGroup&, Proposer)`, now defined nowhere: the definition
  takes the request's token (`group_proposer(ShardGroup&, Proposer, task::cancel_token)`, declared in shard_group.h).
  Exact change: delete handler.h:410-412 (the comment and the old declaration).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261227-070723-263ed0 (route attributes_deadline, at the head; passed). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` (cluster journal, round 92); not rerun here |
| A2 | 261227-070723-263ed0 (route and search rf1_share, at the head; passed). Fails-without from cluster round 92: cluster-r92-s1w Xapiand:16994ee2d `FAIL test_route.cc:598`, cluster-r92-s1s Xapiand:bbe2954cb `FAIL test_search.cc:766`; not rerun here |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | S10, S11: 261227-075300-13b816 (shard_map place, route bounds; passed); fails without: 261227-075307-80fd97 (s10-chain, `FAIL test_shard_map.cc:550`), 261227-075310-d1504e (s11-count, `logic_error: shard rpc: push past the stream's total`, ctest failed). S12: TSan in CI. S13: round 3 |
| A6 | 261227-075258-3053cf (test_request_deadline, static; passed); fails without: 261227-075957-7d64ce (a6-default, `FAIL test_request_deadline.cc: its static_asserts refuse ...`; 261227-075302-d1f37d failed only because the compiler's line was not a FAIL line). Suite blocked on msg-1501 |
| A8 | W3: 261227-075258-3053cf (passed); fails without: 261227-075305-7c8a9f (w3-room, `FAIL test_request_deadline.cc:76: CHECK(cancelled)`). W1, W2, W4, G1, N1: round 3 |
| A9 | 261227-070708-671826 (test_request_deadline.py, passed); 261227-070710-b1ef63 (test_replica_checkpoint.py, stream case without its re-cache write, passed); fails without: 261227-070720-2cf265 at mutant/request-deadline/a9-from-arrival, `FAIL: relayed: a 8 MiB blob over 11.0 s at node2 answers 503 0.0 s after its body` |
| A7 | <CI at the head> |

## Result

<pending>

## Rulings I made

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
- W4 pinned proposer: `checkpoint_in_turn(token)` waits by the turn timeout and the request's token, no deadline: an
  upload's chunks stream in the client's time (A9). The token travels through `group_proposer(group, proposer, token)`,
  declared in shard_group.h because handler.h is outside the set; in-turn proposers pass `{}` (no turn wait).
- N1/S13: one change in `nudge`: peer asks at `min(bound.deadline(), now + 5 s)`, and this node's inline leave goes
  through the `leaving` set, so a leave already running (met's or another request's) is not run again.
- N-h: each fan_view relay takes what remains (the journal's design); test seam XAPIAND_PART_VIEW_DELAY="K=MS" delays
  the serving of shard K's info part.
