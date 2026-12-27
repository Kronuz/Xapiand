# request-deadline: journal

State: waiting on jobs 261227-115146-825718 261227-115149-f420c7 261227-115151-ce89e0 261227-115154-c4116a 261227-115156-e0e10d 261227-115159-a16760 261227-115202-1af678 261227-115205-7ae2c2 261227-115206-de17e5 261227-115208-982261 261227-115217-8b0cf8 (round 6 at Xapiand:119abc032)
Quest: .campaign/xapiand/quests/request-deadline.md (the lead's; never edit it)

## Design

Each criterion's mechanism and sites: docs/mechanisms/request-deadline.md (the how-it-works note); the round 1 design
paragraphs, with their master 6c26ac763 line numbers, are in request-deadline-history.md.

## Doing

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

## Next

1. Round 6 code at Xapiand:119abc032 (journal heads after it). Local runs passed: joined commit, settings (reload
   included), delete during a held save, the gate (156 matches, 113 rows, only the two open rows fail), the self-test
   (17 cases). Locally gate-old fails the self-test with 9 FAIL lines. Mutants: mutant/request-deadline/r2-gate,
   r3-reload, r1-join, gate-old (made by ~/.scratch/xapiand/request-deadline/mutant.py). Pushed. Run ended on the
   jobs in State (over 40 min of builds): a fresh agent reads them, cites them, sets State.

## Blocked on

- A3 N-g: consensus-incoming-deadline landed at consensus:ab917c9 (`rpc::Incoming::deadline`); the consensus pin
  in the root CMakeLists.txt is held by cert-ca-replace. Then: the pin bump, and `WaitBound::rpc_entry(call)`
  (src/cluster/deadline.h) takes `call.deadline`. A3 is not met until then.
- A4: the gate fails on its two open rows until cert-ca-replace lands and the lead widens the set (ruling 3); the
  exact changes:
  1. src/cluster/server.cc `route(ControlRequest r, done)`: `until = now() + 5 s` becomes the HTTP request's
     bound: `ControlRequest` gains `cluster::WaitBound bound`, set from `bound_of(request)` where the HTTP side
     dispatches a control route, and `route` takes `until = r.bound.deadline()`.
  2. src/cluster/membership_root.cc (the root's scan and `applied`): `group->read_applied(fn, token)`: an RPC's reads
     arm it at `WaitBound::rpc_entry(call)`'s deadline, the repair loop's scan passes its loop's stop token.
- No-gate's test does not catch its mutant, pre-existing: 261227-104124-79c736 at this quest, 261227-110220-d21234
  at master ff75da620 (`ok`); the write during the delete waits behind its tombstone, not the gate. F2 is
  index-delete's; the lead's call.
- New test cases in tests/cluster register in tests/cluster/CMakeLists.txt (cert-ca-replace holds it).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261227-110921-911ac7 (lead's rerun at 285d9c5b6). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` |
| A2 | 261227-110921-911ac7. Fails-without from cluster round 92: cluster-r92-s1w `FAIL test_route.cc:598`, cluster-r92-s1s `FAIL test_search.cc:766` |
| A3 | not met: N-g blocked (Blocked on). N-h: 261227-110921-a1b598; fails without: 261227-084256-2b8225 at nh-share |
| A4 | not met: the gate fails on its two open rows (ruling 3). Round 6: self-test 261227-115202-1af678; fails without: 261227-115205-7ae2c2 (gate-old); the gate as a probe 261227-115206-de17e5 (exactly the two open rows fail) |
| A5 | S10, S11: 261227-084424-f3fe68; fails without: 261227-075307-80fd97 (`FAIL test_shard_map.cc:550`), 261227-075310-d1504e. S13: 261227-093021-7835a4, 261227-104123-e1e219; fails without: 261227-093024-4b3f73. S12: TSan in CI |
| A6 | round 6: 261227-115208-982261. 261227-104118-e56583; fails without: 261227-093053-17f57b (a6-default Xapiand:14c685349) |
| A8 | round 5: G1 261227-104055-eb0c4d, fails without 261227-104058-cc34a4; W2 261227-104100-d63c78, fails without 261227-104103-7536b9, 261227-104106-0e8a90; SingleFlight 261227-104116-633758; suite 261227-104126-e52ca0. Round 4: G1 fails without 261227-093016-d38c02, 261227-093019-ca748a; N1 fails without 261227-093027-4119aa; W3 261227-084303-f9dbfb, fails without 261227-075305-7c8a9f; W4 261227-084213-6cd402, fails without 261227-084228-5b8f8a, 261227-084243-ef8acb. Round 6: R2 261227-115146-825718, fails without 261227-115149-f420c7 (r2-gate); R3 and W2 261227-115151-ce89e0, fails without 261227-115154-c4116a (r3-reload); R1 commit join 261227-115156-e0e10d, fails without 261227-115159-a16760 (r1-join); gate self-test 261227-115202-1af678, fails without 261227-115205-7ae2c2; suite 261227-115217-8b0cf8. R5: no test (Rulings) |
| A9 | 261227-110921-a1b598, 261227-110922-9eaac5; fails without: 261227-093056-522807 (a9-from-arrival Xapiand:2063c664d) |
| A7 | <CI at the head> |

## Result

<pending>

## Rulings I made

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
