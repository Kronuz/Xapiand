# request-deadline review: correctness

Commit: 0bec7a579
Verdict: CHANGES
Date: 2026-12-27

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- A9: 261227-110921-a1b598 (test_request_deadline.py at 285d9c5b6, code = 0bec7a579) passed; fails without:
  261227-093056-522807 (a9-from-arrival). 261227-110922-9eaac5 (test_replica_checkpoint.py at the head) passed.
- A1, A2: 261227-110921-911ac7 at the head passed.
- G1: 261227-104055-eb0c4d; mutants g1-wake2 (cc34a4, fe913da09 drops the leaving delete's `changed(e)`), g1-write
  (d38c02), g1-pass (ca748a) all FAIL as they must.
- W2: 261227-104100-d63c78; mutants w2-load (7536b9, 144679f20) and w2-save (0e8a90, aa38707df) post nothing and FAIL.
- A5: S10 80fd97 (5525f35ea removes the `*settled || now >= deadline` stop), S11 d1504e (3f1f1aaa0 disables the
  count), S13 4b3f73 (766594808 calls `leave` instead of `leave_once`), N1 4119aa; runs f3fe68, 7835a4, e1e219.
- A6: e56583; a6-default 17f57b (14c685349 defaults the bound; the static_asserts fail the compile).
- W3/W4: 6cd402; mutants 5b8f8a, ef8acb, 7c8a9f.
- Gate: df095d. Suite: e52ca0.

Each mutant reverts exactly the line its criterion names, and its FAIL line is the targeted check.

## What I checked myself

Scripts in .scratch/xapiand/review-request-deadline-correctness/.

- R2, 261227-111944-acb945 (`w2_save_after_delete.py`, which adds a case to test_index_delete_node.cc in the job's
  checkout): a first PUT of `w2race` with its detached save held (`before_settings_save`) answers 503 "The settings
  save ... did not end by the request's deadline" and releases its write gate. A DELETE of `w2race` then answers 204.
  The held save is released and lands. Afterwards `GET /.xapiand/indexes/w2race` answers 200 and `GET /w2race/`
  answers 200 with its settings: an index deleted with a 204 comes back. `FAIL test_index_delete_node.cc:1808`.
- R1, 261227-111705-528428 (`gate_widened.py`): the quest's own gate plus the pattern `co_await \w+(->|\.)\w+;`
  finds 5 `task::event` awaits that neither the gate nor the table names (FAIL lines below).
- By reading:
  - Q1 (A9): `deadline_of` is `max(begins, received)`. `received` is set at dispatch (search_views.cc:732, 4291) and
    again at the body's eof (:4095). A buffered body's deadline therefore counts from dispatch, after the http
    library read the body. A streamed body's counts from dispatch until eof, then from eof. Every streamed view that
    reads a body re-bounds after it: index_streamed_blob (:1295) and RESTORE's part_of per batch. The only reader is
    `read_chunk`.
  - Q2 (G1): matches the lifecycle table on every row. The token callback takes the entry's event only while it is
    still `w` (the waiter's `wait` outlives the callback: no ABA) and sets it unlocked. A woken waiter re-checks under
    `mtx_` and makes a fresh event, so no waiter waits on a set event. A leaving delete takes the event under `mtx_`
    before it lowers the counts, so no wake is lost. task's cancel_callback runs at once when the token was already
    requested, and its destructor handles a same-thread run (task docs/design/cancellation.md D2). No defect found.
  - Q3 (W2): a requester's token reaches only `await_end`, never the posted work. The work runs to its end, and
    `unrequested` bounds each of its own waits (30 s). The 503 text ("did not end by the request's deadline") is
    honest about the outcome. But the save outlives the request's gate hold: see R2.
  - Q4 (W3/W4): `take_turn` changes only the lock's deadline. The async_mutex's leave is task's, as on master. A
    `caught_up` that fails drops `taken`, so the turn is released. `Pins::take` leaves by its token before
    `free_ -= n`, so no count is taken. A head that leaves drops `line_`'s guard. Each `room_` is new per wait. No leak.
  - Q6: the gate's rows name every line it matches (df095d; 116 matches, 78 rows). The gate's patterns miss event
    awaits through a pointer (R1).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| R1 | yes | gap | this branch | The A8 gate misses `task::event` awaits written `co_await p->done` / `x.done`. Its patterns match only `co_await *` and a bare `done`/`wake`, though W4's definition includes every event await. Five waits have no row: src/cluster/node.cc:681 and src/cluster/write_route.cc:507 (an RPC's answer, bounded by the call's deadline), write_route.cc:599 and :602 (forward_stream's call end), and src/database/shard.cc:943. The last is a request's COMMIT joining another holder's commit flight (the autocommit's, `unrequested`) with no token and no bound: shared work joined without the requester's bound, D208's class. That flight runs `group.checkpoint()`, which can wait behind an install flight (shard-checkpoint.md "Every co_await under a shard's turn"). | 261227-111705-528428 (5 FAIL lines) | Widen the gate's event-await pattern (as gate_widened.py does) and add the five rows. Then shard.cc:943 either joins by the request's bound and token (D208, as `await_end` does) or gets an exclusion row naming why its holder's work is bounded. The widened gate passing is the test; its fails-without is this probe at 0bec7a579. | A8 gate: every wait a request reaches is matched | round 4 |
| R2 | yes | defect | this branch | A detached settings save outlives the write gate that serialized it with a DELETE. Its request answers 503 and releases its gate, a DELETE of the index then runs to 204, and the save lands afterwards: the deleted index's settings document is back in .xapiand/indexes, and the index answers 200. Before round 5 the save ran inline under the request's gate, so the delete waited for it. The epoch guards only the cache, not the stored document (index_resolver_lru.cc:532-538, 786-794). | 261227-111944-acb945 (`FAIL test_index_delete_node.cc:1808`: delete 204, then settings 200) | The detached work holds the path's gate for its own life: an `unrequested` `enter` taken by the work, or the request's hold moved into it, so a DELETE waits behind it (503 Retry-After by its bound under G1). Or the work re-checks under the gate that no delete ran since its read. The test is this probe's case, added to tests/test_index_delete_node.cc. | W2: detached work keeps the serialization its request had | round 5 |
| R3 | no | gap | this branch | `settings_own`'s reload flight (index_resolver_lru.cc:745-758) has no fails-without test. Only the load and save flights have mutants (w2-load, w2-save); a reload run inline would pass every test. | file:line | A reload held past its bound answers busy (the existing W2 test shape with `reload=true`), plus its mutant. | W2 sites, a test each | |
| R4 | no | gap | main | A streamed body that trickles (at least one byte per 60 s) holds its request, write gate and pin forever. The http library's `request_timeout` is off: manager.cc:1400-1402 sets only idle, header and inactivity (60 s per read), and forward_stream reads the whole body even after its call ends (write_route.cc:557-560). A stalled body ends at 60 s. A9 does not change this: the body loop and its token are master's. | manager.cc:1400-1402, http_asio.h:99 | A hunt row: an absolute body limit (a rate floor or `request_timeout`) for streamed bodies. That is the security lens's call. | client time bounded | |
| R5 | no | gap | main | A write's quorum wait, `shard_group.group.propose(entry, level)` (shard_group.cc:1065), passes no token, though strata's `propose` takes one (strata group.hh:393). It ends only when consensus ends it. W4's literal list does not name it, so the gate does not either. | file:line | The lead decides: give it a row (its bound is consensus's leadership check) or a token from the request's bound (an unknown outcome past it). | A8 gate: every wait a request reaches is matched | |
| R6 | no | nit | this branch | One row's key names many lines, so a new wait with the same text passes the gate unlisted: shard.cc `endpoint().take_turn(flags, bound, cancel)` names 14 lines, membership_root.cc `loop->driver().state(` 6. The write_route.cc `co_await *ready` row (StreamedBody::read at the serving node) says "the request's token", but that read takes no token: it ends when the call fails (`body->fail()`). | gate run over the worktree | Use keys unique per line (or a count per row), and reword the `*ready` row. | | |
| R7 | no | nit | this branch | SingleFlight now has two shapes: `run`, whose inline leader runs under its own bound (schemas_lru's loads, `leaves`), and `join` (detached). A `run` joiner receives the leader's busy error at the leader's deadline, not its own. The table states this; it is the lead's call whether D208's shape extends to them. | single_flight.h:150-180, index_delete.cc:800 | (owner's/lead's call) | one shape for shared work | |

## Not run

TSan (CI's). No probe of the shutdown order between the pool's detached work and `IndexResolverLRU`'s lifetime: the
work captures `this`, and `detached_` is drained before the pool goes. I read that, but did not run it. A3 N-g and
the A4 rows held by cert-ca-replace, as stated in the prompt. Not checked: whether HTTP views ever run where
`engine::Host::current()` is null, in which case `bounded`, search_batch and `take_turn` arm no deadline (manager.cc:1418
gives each reactor an AsioHost). Required probes next round: R2's case and R1's widened gate at the fix head.
