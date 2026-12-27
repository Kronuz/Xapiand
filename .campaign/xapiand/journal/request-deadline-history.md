# request-deadline: journal history

Doing entries trimmed from the journal, oldest first.

- Round 1 (A9): passed. Code Xapiand:1387941cb, note Xapiand:c5d45c8db; jobs 261227-070708-671826, 261227-070710-b1ef63
  pass; mutant mutant/request-deadline/a9-from-arrival (Xapiand:cefd40814) job 261227-070720-2cf265 `FAIL: relayed: a
  8 MiB blob over 11.0 s at node2 answers 503 0.0 s after its body, within 8 s: ... The root did not answer the record
  of index 'late'`.


## Design (rounds 1-4) (one paragraph per criterion; sites at master 6c26ac763)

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

- Round 6 (reviews request-deadline-correctness R1-R7, request-deadline-design D1-D3; lead rulings 1-8):
  - R2: the detached save holds the index's gate for its life: `save_gate` (src/index_resolver_lru.cc), an `enter`
    the requester takes before it posts the save, passed into `save_and_publish`'s frame. Test
    tests/test_index_delete_node.cc `test_a_delete_waits_for_a_settings_save_in_flight`; mutant r2-gate.
  - R1/D1/D2/D3: tests/test_request_deadline_waits.py widened (statements joined across lines; event, future and
    SingleFlight names from their declarations; `->`, lock() with no token, `.get()`, sleeps, proposals); each row
    names exactly one statement or states `×N`; an `open:` row fails. Self-test
    tests/test_request_deadline_waits_selftest.py (the reviewers' 7 new-file and 5 existing-file slips, a row made
    open, the R1 completions matched); mutant gate-old restores the old patterns. 156 matches, 113 rows; the gate
    fails on exactly the two open rows (ruling 3).
  - shard.cc's commit join (R1, D208's class): `ShardEndpoint::commit` joins by `turn_deadline(bound)` and its token
    (per-joiner wakes, as SingleFlight's); `turn_deadline` factored out of take_turn. Test tests/test_pool.cc
    `test_a_joined_commit_ends_by_the_request_deadline`; mutant r1-join.
  - R5: `propose_entry` passes its token to `group.propose`; in-turn proposals carry the turn holder's token
    (`turn_cancel_`, `propose_in_turn`), and a cancelled placement sets `unapplied_`. No test: see Rulings.
  - R3: tests/test_node.cc `test_a_settings_reload_past_its_bound_answers_busy`; mutant r3-reload.
  - R6: counts per row; `*ready` row reworded. R7: one sentence per SingleFlight shape in the note. R4: hunt row
    (lead), untouched. N4 relabeled.

## Rulings, rounds 1-4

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
