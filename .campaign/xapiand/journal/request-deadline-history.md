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

## Doing and Next, rounds 7-8

- Round 8, the design re-check of 6c0caedb5 (reviews/request-deadline-design.md, last section), no change in src:
  D6: the 6 request-path `await_asio` rows (9 waits) say the lookup's bound holds where a remote root answers; on the
  root leader `ShardMap::answer` takes no deadline and the root group ends the wait. The open rows' text (note, the
  `read_applied` row and "Open rows") covers that path, and so does the carrier below (item 2). N10: the census keys a
  site by file, line and column; its control has a line with two awaits (CONTROL_WANTS event-await 5). N11: four limits
  in the note and the census's docstring. N12: the rule's first category names a shared load's joiner on a write.
  N13: the `add_test` line (below) is for Clang and Ninja only. N14: A8 cites slip2 as a probe.

- Round 7, the converge ruling's increment (reviews/request-deadline-architecture.md section 4, items 1-5), no
  change in src:
  1. Claim: the note's gate section and the gate's docstring say the gate is a regression net (matched lines and
     rows agree, an `open:` row fails, nothing about a wait written another way); completeness is the census's.
  2. tests/test_request_deadline_census.py: the architect's census.py made a test. EXPECTED counts by kind and file
     (37 waits: 13 event awaits, 5 locks, 4 sleeps, 15 `await_asio`; 40 empty tokens, 8 deadline tokens, 2 armed
     deadlines, 4 cancel callbacks); each wait must lie on a matched line one row names; the task include path comes
     from the build's commands; its scratch is BUILD/request_deadline_census. Rows: the 15 `await_asio`, the relay's
     push (pattern `co_await .*push(`), every `unrequested` line (D5) and each asio timer: 113 rows to 161.
  3. Rows made true: lua `resident_lock.lock(token)` an exclusion (the turn token is empty on a write); the
     schemas_lru joiners end with the leader's load on a write; the proposal (N9) a local append (exclusion) plus a
     library's own quorum wait. The rule's fourth category: a library's own wait, its end named.
  4. D4: `matches` reports each pattern match on its own line (one per line); a row names the matched lines whose
     statement from that line on holds its key. Rekeyed: node.cc `return r.get()` (was hidden in its joined
     statement), membership_node.cc interval ×3, shard.cc's chore turn and autocommit commit. D5 (a): `unrequested`,
     `await_asio`, `steady_timer>(` with a duration, `expires_after(`/`expires_at(`. Self-test: 7 new cases (two
     D4 lambdas, unrequested on a request path, two asio timers, `await_asio`, an awaited push); 24 cases. Patterns
     frozen.

Next:

0. Round 8 at Xapiand:9999c01c8: local runs (gate: 215 matches, 161 rows, exactly the two open rows fail, the
   `read_applied` row now also naming the leader path; self-test 24 cases; the census control 5 event awaits). Jobs:
   census 261227-160438-792b77 (A8); its mutant mutant/request-deadline/census-line (sites keyed by line only, the
   control then reports 4) 261227-160442-b866aa; self-test 261227-160446-ecc442; gate probe 261227-160447-1ef610
   (expected exit 1: only the open rows).

1. Round 7 at Xapiand:6c0caedb5: local runs passed (census 37 waits, 0 failures; gate 215 matches, 161 rows, only the
   two open rows fail; self-test 24 cases). Mutants: mutant/request-deadline/census-hide (the Placement row removed),
   gate-r6 (the gate of 119abc032). Jobs: census 261227-152518-3e12f5, its mutant 261227-152523-260b71; self-test
   261227-152526-2adda7, its mutant 261227-152529-b3e735; probes slip2 261227-152531-d8a8ae, gate
   261227-152532-fa59b8. All ended as expected: census 0 failures (37 waits, 91 uses, 161 rows); census-hide
   `FAIL census: src/manager.cc:1871 await-asio-no-token: a wait named by 0 rows`; self-test 24 cases, 0 failures;
   gate-r6 7 FAIL lines (the D4 and D5 cases); slip2 8 SLIPPED, all N7 spellings (nits under the ruling), its D4
   lambda and D5 cases caught; the gate fails only on the two open rows.

## Rulings, rounds 5-7

- Round 7, census: only the six wait kinds need a row; empty tokens, armed deadlines, deadline tokens and cancel
  callbacks are counted (EXPECTED), and the wait an empty token feeds has the row (the architect's 9). A new empty
  token fails the count until EXPECTED moves.
- Round 7, http_relay.cc:89: a row needs a matched line, so the gate matches an awaited `push(` (one site in src);
  the other `->push(` calls are not awaited. A name, like `read_applied(`, added before the freeze.
- Round 7, D4: a match's key text is its statement from the match's line on, so a key on a continuation line still
  names it and a wait inside a lambda is not named by the call's row.
- Round 7, N9: the rule's fourth category, "a library's own wait, ended by that library's mechanism, named", for
  strata's quorum wait; the placement is an exclusion.
- Round 6, R2: the save's gate is an `enter` the requester takes before it posts the save (with its bound), not one
  the detached work takes: a work posted late would enter after a delete that ran meanwhile. The requester holds the
  path's write already, so the enter is immediate; the hold lives in `save_and_publish`'s frame (a shared_ptr: the
  flight's load is copied).
- Round 6, gate: matching is per statement (a line joined while a parenthesis is open, 8 lines at most); a matched
  statement must be named by exactly one row; future names come from the same file's declarations (a global set
  matched unique_ptr `.get()`s), events and SingleFlights from any file's; an event name followed by `(` is a call.
  SingleFlight declarations are found in every declarator form; the declaration itself is not a row.
- Round 6, commit join: it waits as a turn would (`turn_deadline(bound)`, the turn timeout or the request's
  deadline, and its token), so the join and the turn share one bound; past it busy, as the turn's.
- Round 6, R5: the token is the turn holder's own (`cancel`, the request's), not a deadline: the placement is a
  local append whose cancel leaves the outcome unknown, so `unapplied_` makes the next holder catch up. No test:
  no seam outside consensus holds a placement, and strata's quorum wait after it takes no token.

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

## Rounds 9-10 (moved from the journal in round 11)


Round 10 at Xapiand:157341a98 (the lead's option (a) for cluster_record):
1. `RootRecords::cluster_record(until, done)`, required; its read by `applied_until` (until or the loop's stop).
2. Callers: server.cc's control routes pass `r.bound.deadline()` to Node's `ca_status`, `ca_replace`, `ca_record`,
   `mint_token`, `list_tokens` (each takes `until`), and on to Joins' `mint`, `list`; the join RPC passes
   `rpc_entry(*call).deadline()` to `issue`; a joiner's transport ask (`Joins::request`) and the CA driver's hook
   `unrequested.deadline()`.
3. Gate: the open row is gone (the read goes through `read_by`'s row, its text extended); rows for the two
   `unrequested` sites; `driver().state(` ×6. Self-test's D4 anchor moved to joins.cc's await_asio lambda.
4. Test `cluster_server_record_read_deadline` (test_cluster_node.cc): each root read held 3 s in the seam;
   list_tokens, mint_token, ca_record at node 1 answer nothing in 300-302 ms, one read ended by its token each.
   Mutant mutant/request-deadline/record-stop (Xapiand:b23362399): the read by the stop alone.
Local (quiet light): record_read_deadline, root_read_deadline, join, first_token, cert_renewal issued pass; gate 225
matches, 168 rows, 0 failures; self-test 24 cases, 0 failures.

Round 9 at Xapiand:194a29c88 (master 43ab64563 merged at 3f969c04f, no conflicts):
1. A3 N-g: consensus pin 9093b49 to main 1f288fc (CI green there, run 52337666527; it holds ab917c9).
   `ServerCall::deadline()` keeps `lane::Incoming::deadline`; `rpc_entry(call)` (now in rpc.cc) returns it.
2. A4 control route: `ControlRequest::bound`, `WaitBound::control_entry()` (request_budget from the head's arrival
   at the control socket); server.cc `route` takes `until = r.bound.deadline()`.
3. A4 root reads (D6): Group's reads go through `read_by(fn, token)`; `applied_until(fn, until)` arms a
   `task::deadline` on the group's loop (`Groups::scheduler_of`) under the loop's stop (`Groups::stopping`).
   `RootRecords::index_at/paths/tombstones/replace_attributes` take `until`; `ShardMap::answer` takes the lookup's
   `until`, the placement RPC passes `rpc_entry(*call).deadline()`. Refresh, repair, a node record's re-read and the
   open's read take the stop alone. `cluster_record` keeps its own read by the stop: open row (Blocked on).
   Test seam `membership::held_read` (a token-ended hold before each leader read).
4. Allowlist: the six edits plus a row for HeldRead's mutex (membership_root.h ×2). async_check --strict local: 0
   unclassified.
5. CMake: request_deadline_waits, _selftest, _census under Clang and Ninja; root_read_deadline in cluster_server.
6. D238 (owner's W4 ruling): test_node's late-write case re-based (release at 5 s, within the write's 8 s deadline;
   checks PUT_ANSWER 2xx), and a new case: release at 10 s answers 503, exit 0, nothing abandoned.
7. Gate rows for the merged-in waits (ca_replace.cc ×2, cert_renewal.cc ×3, node.cc ca_local ×4).

Local runs (quiet light): root_read_deadline OK (node 1: unknown in 302 ms; node 2: 301 ms; one held read ended by its
token each); 65 cluster ctests (shard_map, parity_placement, rpc, route, server socket/handoffs/paths/placement)
pass; both test_node cases OK; control case OK (8.1 s, `no root leader answers`); gate 225 matches, 167 rows, one
failure: the cluster_record open row; census before its EXPECTED update: only membership_root.cc's +1 armed
deadline and +1 deadline token.
