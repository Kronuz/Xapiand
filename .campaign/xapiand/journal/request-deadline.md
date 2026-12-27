# request-deadline: journal

State: waiting on jobs 261227-075258-3053cf 261227-075300-13b816 261227-075302-d1f37d 261227-075305-7c8a9f 261227-075307-80fd97 261227-075310-d1504e (round 2 at Xapiand:3aa85b810)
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

1. Round 2's jobs (code Xapiand:3aa85b810; local runs passed, and each mutant failed locally): mutants
   mutant/request-deadline/a6-default (Xapiand:3a18e410e, `static assertion failed ... FAIL: resolve_index_endpoints
   makes its own bound`), w3-room (Xapiand:670d4a9b7, `FAIL test_request_deadline.cc:76: CHECK(cancelled)`),
   s10-chain (Xapiand:5525f35ea, `FAIL test_shard_map.cc:550`), s11-count (Xapiand:3f1f1aaa0, `terminating ...
   logic_error: shard rpc: push past the stream's total`).
2. Round 3: A8 W1, W4 (need pool.h, shard_group.h: msg-1502), W2 (settings loads under the requester's token: a
   detached load, D208's shape; design first), G1 and N1 (index_delete; G1 adds a gate event: lifecycle table first),
   A5 S13, A3 N-h (fan_view: each relay takes what remains; needs a slow-shard hook for its test), A4's table, A3 N-g.

## Blocked on

- A6's suite: making the bound required breaks 16 test calls outside the set (msg-1501): tests/test_clean_close_status.cc,
  test_indexing_restructure_counted.cc, test_indexing_restructure_region.cc, test_loop_yield.cc,
  test_memory_floor_restore.cc, test_more_like_this.cc, test_node.cc, test_query_fixed_cost.cc,
  test_query_floor_count.cc, test_stopword_search.cc: each `resolve_index_endpoints(e, ...)` gains `cluster::unrequested`
  as its 2nd argument. The same class, Shard's defaulted bound (src/database/shard.h:93, used only by tests): `Shard(IndexPin pin,
  int flags_, task::cancel_token cancel_, cluster::WaitBound bound_)` with no defaults, and `{}, cluster::unrequested` in tests/pool_support.h,
  test_blocking_guard.cc, test_cheap_reopen.cc, test_engine_error.cc, test_index_delete.cc,
  test_indexing_restructure_crash.cc, test_pool.cc, test_reactor_requests.cc, test_shutdown_applies.cc,
  test_wide_search.cc.
- A8 W1/W4 (msg-1502): src/database/pool.h (`caught_up(task::cancel_token)`, `take_turn` with the caller's WaitBound,
  deadline `min(turn_timeout, bound)`, `checkpoint_in_turn(task::cancel_token)`), src/database/shard_group.h
  (`caught_up(ShardGroup&, task::cancel_token)` into `read_applied`; the `checkpoint_in_turn` function takes the
  proposer's token), src/database/shard.h.
- New test cases in tests/cluster register in tests/cluster/CMakeLists.txt (cert-ca-replace holds it): this round's
  checks run inside registered cases (route `bounds`, shard_map `place`) instead.
- A3 N-g: consensus-incoming-deadline (`rpc::Incoming::deadline`) is in progress; the consensus pin bump in the root
  CMakeLists.txt waits for it to land, and cert-ca-replace holds that file now.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261227-070723-263ed0 (route attributes_deadline, at the head; passed). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` (cluster journal, round 92); not rerun here |
| A2 | 261227-070723-263ed0 (route and search rf1_share, at the head; passed). Fails-without from cluster round 92: cluster-r92-s1w Xapiand:16994ee2d `FAIL test_route.cc:598`, cluster-r92-s1s Xapiand:bbe2954cb `FAIL test_search.cc:766`; not rerun here |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | S10, S11: 261227-075300-13b816 (shard_map place, route bounds; pending); fails without: 261227-075307-80fd97 (s10-chain), 261227-075310-d1504e (s11-count) (pending). S12: TSan in CI. S13: round 3 |
| A6 | 261227-075258-3053cf (test_request_deadline, static; pending); fails without: 261227-075302-d1f37d (a6-default, pending). Suite blocked on msg-1501 |
| A8 | W3: 261227-075258-3053cf (pending); fails without: 261227-075305-7c8a9f (w3-room, pending). W1, W2, W4, G1, N1: round 3 |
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
