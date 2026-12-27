# request-deadline: journal

State: waiting on jobs 261227-070708-671826 261227-070710-b1ef63 261227-070720-2cf265 261227-070723-263ed0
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

- Round 1: A9. Code at search_views.cc (deadline_of, read_chunk, index_streamed_blob) and deadline.h comments;
  test tests/cluster/test_request_deadline.py (served and relayed blobs over 11 s with the record changed 3 s in;
  the deterministic form of probe 261224-131934-416027); test_replica_checkpoint.py's stream case without its
  re-cache write. Code Xapiand:1387941cb, note Xapiand:c5d45c8db; mutant
  mutant/request-deadline/a9-from-arrival (Xapiand:cefd40814: the three product lines reverted, the test kept).
  No local run: the local build was stopped to leave the machine to the jobs, which build the same.

## Next

1. Read the four jobs (each builds from a fresh slot, over 40 min in all, so this run ended on them); A9's row
   when they pass (a test bug: fix, resubmit).
2. Round 2 (a fresh agent): A3 N-h, A5 S10-S12, A6 in-set callers, A8 W3, each with a mutant; A4's table grows
   with A8 in docs/mechanisms/request-deadline.md.

## Blocked on

Nothing for A9. For later criteria (exact changes listed in Design): files outside the set (http_relay.cc,
search_views.h, index_delete.{h,cc}, pool.cc, shard.cc, shard_group.cc, index_resolver_lru.cc, handler.cc,
main.cc, docs/mechanisms/shard-groups.md "One request deadline" says "from its arrival"), and A3 N-g's consensus
lane accessor (an API addition in a library Detent shares; no wire change).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261227-070723-263ed0 (route attributes_deadline, at the head; pending). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` (cluster journal, round 92); not rerun here |
| A2 | 261227-070723-263ed0 (route and search rf1_share, at the head; pending). Fails-without from cluster round 92: cluster-r92-s1w Xapiand:16994ee2d `FAIL test_route.cc:598`, cluster-r92-s1s Xapiand:bbe2954cb `FAIL test_search.cc:766`; not rerun here |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |
| A6 | <no evidence yet> |
| A8 | <no evidence yet> |
| A9 | 261227-070708-671826 (test_request_deadline.py, pending); 261227-070710-b1ef63 (test_replica_checkpoint.py, stream case without its re-cache write, pending); fails without: 261227-070720-2cf265 at mutant/request-deadline/a9-from-arrival (pending) |
| A7 | <CI at the head> |

## Result

<pending>

## Rulings I made

- A9's test is a new file (tests/cluster/test_request_deadline.py), not only the checkpoint case: without the
  re-cache write that case meets the miss only when a notice lands after the leader's last read, so it cannot
  fail deterministically; the new test changes the record mid-body and so does.
- The relayed case streams 8 MiB over 11 s: the forward's call deadline is the request's plus 1 s per MiB, fixed
  at the call's first frame, so a relayed stream slower than about 1 MiB/s plus 8 s still answers 504 at the
  forwarder. That ceiling is SN1's (A8's table), not A9's.
