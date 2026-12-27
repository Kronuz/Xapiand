# request-deadline: journal

State: ready for review at Xapiand:18911214c (round 4 jobs ended; suite green); W2, W1 apply half, N-g blocked; g1-wake mutant survives (below)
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

0. Round 4 (this run): G1 built (gates take bound and token, the lead's table; three tests, three mutants); N1 and S13
   tests on the delete's seams (index_delete::step, new index_delete::asking) with mutants; handler.h's stale
   `group_proposer` deleted; A4's table closure-first with its gate tests/test_request_deadline_waits.py; W2's table
   written, the build blocked (below); A6 and A9 mutants re-made at the head; then `campaign verify`.
1. Round 4's jobs all ended at 18911214c: every run passed, every mutant failed with a FAIL line except g1-wake
   (261227-093013-8b5d08 passed: equivalent, see Blocked on). Suite 261227-093104-65bf82 GREEN. Round 3's four
   pending jobs passed (0d8bdc, 56bf3e, 772b15) or failed as they must (2b8225).
2. After the blocks clear: W2 (SingleFlight with detached work; detached save), W1's apply half (strata pin bump),
   N-g (consensus-incoming-deadline), the two open rows of A4's table.

## Blocked on

- G1's wake mutant (the lead asked for one): g1-wake (Xapiand:3ed26b927) drops the leaving delete's own wake, and
  test_a_gate_wait_behind_a_delete_that_leaves_runs_at_once still passes (261227-093013-8b5d08), because the delete's
  token callback already sets the entry's shared event as it expires, which wakes the writes behind it. The leave's
  wake covers only the race where the deadline passes while the delete is awake (between a wake and its relock), which
  no test can force without a seam. Options: (a) a test seam in IndexGates::remove between its count and its first
  check, so a test holds the delete awake past its deadline and the mutant fails (recommended, small); (b) accept the
  mutant as equivalent under every schedule a test forces, the table's row stated.

- W2 (A8): D208's shape needs the flight's work detached, so the first caller joins like the others under its own
  token; SingleFlight's leader runs the load inline (src/single_flight.h, outside the set). Lifecycle table in
  docs/mechanisms/request-deadline.md "Shared settings loads and saves". Options: (a) widen the set to
  src/single_flight.h and tests/test_single_flight* and build the table as written: settings_loads runs its load
  detached, every caller joins with its token (recommended); (b) A4 lists `settings_loads.run(` as an exclusion
  (local `.xapiand/indexes` read), which the lead's ruling forbids unless the holder is bounded local I/O (it is
  not: it waits a turn behind other holders). `save_settings`/`save_shards` is per request content, not shared: a
  shape D208 does not settle. Options: (1) the save runs detached `unrequested`, its PUT waits under its token and
  answers 503 past it, the save finishes and a retry finds it saved (recommended); (2) keep it inline under the
  turn's 30 s as an exclusion. Both a lead ruling.
- W1's apply half: waits on group-read-token (strata `read_applied`'s `applied_at` takes the token) and the strata
  pin bump, which waits with the consensus bump for cert-ca-replace to free the root CMakeLists.txt.
- A3 N-g: consensus-incoming-deadline (`rpc::Incoming::deadline`) lands after Detent's TSan fix; no ref to build the
  use site against yet. The consensus pin bump waits as above.
- A4's open rows (outside the set): src/cluster/server.cc's control routes bound their asks by a fixed 5 s;
  src/cluster/membership_root.cc's directory reads call `read_applied` with no token. Options: widen the set or a
  follow-up quest (recommended: a follow-up, membership is not a request path's data).
- tests/test_index_delete_mutants.sh (outside the set) `no-gate` matches `gates().remove(path)`, which no line has
  since leave's gate (it already matched two lines): it reports "not applied". Its pattern wants
  `remove(path, bound, cancel)`.
- New test cases in tests/cluster register in tests/cluster/CMakeLists.txt (cert-ca-replace holds it).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | round 3: 261227-084416-56bf3e passed (route attributes_deadline, at d226bc053). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` |
| A2 | round 3: 261227-084416-56bf3e passed (route and search rf1_share). Fails-without from cluster round 92: cluster-r92-s1w `FAIL test_route.cc:598`, cluster-r92-s1s `FAIL test_search.cc:766` |
| A3 | N-h: 261227-084249-0d8bdc passed (test_request_deadline.py at d226bc053); fails without: 261227-084256-2b8225 at nh-share `FAIL: fan: the info view at node2 answers 504 in 4.0 s`. N-g: blocked |
| A4 | round 4: 261227-093030-0bc9ae (tests/test_request_deadline_waits.py: 114 matches, 77 rows, 0 failures locally); the table in docs/mechanisms/request-deadline.md "Every wait the gate matches"; closure-first review pending |
| A5 | S10, S11: 261227-084424-f3fe68 passed; fails without: 261227-075307-80fd97 (`FAIL test_shard_map.cc:550`), 261227-075310-d1504e. S13: 261227-093021-7835a4 (node tests); fails without: 261227-093024-4b3f73 (s13-join Xapiand:766594808). S12: TSan in CI |
| A6 | 261227-084303-f9dbfb passed (test_request_deadline at d226bc053); fails without at the head: 261227-093053-17f57b (a6-default Xapiand:14c685349) |
| A8 | G1: 261227-093010-016303 passed; fails without: 261227-093016-d38c02 (g1-write Xapiand:95788607f, FAIL), 261227-093019-ca748a (g1-pass Xapiand:4ea0dc1dc, FAIL); g1-wake 261227-093013-8b5d08 survived (Blocked on). N1: 261227-093021-7835a4; fails without: 261227-093027-4119aa (n1-fixed Xapiand:c28f4a6a8). W3: 261227-084303-f9dbfb; fails without 261227-075305-7c8a9f. W4, W1 probe: 261227-084213-6cd402 passed; fails without: 261227-084228-5b8f8a (`FAIL test_pool.cc:1140: CHECK(waited < 5s)`), 261227-084243-ef8acb (w1-token, `FAIL ../tests/test_pool.cc:1168: CHECK(cancelled)`). Gate: 261227-093030-0bc9ae. Suite: 261227-093104-65bf82. W2, W1 apply half: blocked |
| A9 | round 3: 261227-084249-0d8bdc and 261227-084430-772b15 passed; fails without at the head: 261227-093056-522807 (a9-from-arrival Xapiand:2063c664d) |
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
