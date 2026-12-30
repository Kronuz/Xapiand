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

## Re-check (rounds 9-10, Xapiand:157341a98)

Commit: 157341a98
Verdict: CHANGES
Date: 2026-12-29

Scope: the quest's own src, tests, CMake and harness changes since this lens's acceptance at 3bfa98c5d
(`git log --no-merges 3bfa98c5d..157341a98`: 6c0caedb5, 9999c01c8, 194a29c88, 9b45b6660, 157341a98), against the
five risks the lead named. The design lens's approval at 157341a98 is not redone. D238 was read against pool.cc and
test_node.cc.

### Evidence I relied on

- 261229-130756-1a4a73, record_read_deadline at the code (24799258193, which is 157341a98 plus the journal):
  passed. Its fails-without is 261229-130759-24650e (record-stop, b23362399): exit 8.
- 261229-130801-dee9d9, root_read_deadline: passed. Its fails-withouts are 261229-115538-f650bc (rpc-entry-fresh)
  and 261229-115541-071ec6 (read-token), each exit 8.
- 261229-130814-37fdc9, the cluster check (3 and 5 nodes), at the new consensus pin: exit 0.
- D238: the round 9 jobs that the design lens names (16e3dd, e180b3, with fails-withouts 816d3a and ffbaf2).

### What I checked myself

Scripts are in .scratch/xapiand/review-request-deadline-correctness/.

- Probe C1, 261229-143545-c8d72e (`paths_deadline.py` adds `probe_paths_deadline` to test_cluster_node.cc in the
  job's checkout; `run_case.sh` runs it). It was still queued behind the slot's evidence jobs when I wrote this.
  The finding rests on the lines it names. The probe is the test the fix adds: the control reads ["d"], and with each
  root read held past a 300 ms deadline, `paths` at node 1 (the root leader) and at node 2 (by RPC) must answer
  nullopt. It prints `FAIL probe_paths_deadline` when either one answers an engaged empty list.
- Risk 1 (a wait ends by deadline, its work or callback fires later), read:
  - `applied_until` keeps its `task::deadline` on the coroutine frame across the whole read
    (membership_root.cc:833-836). The token reaches only `driver().read`, whose waiter the consensus driver
    completes once (driver_waiters.h:21-26).
  - The read lambdas capture `[&]` into frames that outlive the `co_await` (`read_by`, :704-709). No callback
    outlives its frame.
  - `asio_scheduler::start_timer` arms from any thread, posting when off the loop (task_asio.hh:162-173), and
    `~deadline` disarms from any thread (timing.hh). Building the deadline before `applied`'s `schedule_on` is safe.
  - `run` posts `done` once, through `alive` (membership_root.cc:1559-1576). The CA driver's `record` hook clears
    `busy_` on nullopt and decides nothing (ca_replace.cc:231-243), so a 30 s end leaves no state.
  - The served placement and join RPCs reply through `call->post` after a deadline the lane also enforces, as before
    this branch.
- Risk 2 (the timeout answer is wrong for the client):
  - Record, tombstones, attributes and the cluster record turn an unread root into unknown or nullopt. Their callers
    answer 503 (the control routes, server.cc:356-372, :421-446, :501-505) or ask again only before `until`
    (shard_map.cc:383-388, :406-411).
  - The mint route retries only on nullopt and before `until`. A token minted twice by an unknown outcome is an
    orphan whose secret nobody holds. That predates this branch.
  - D238's 503 comes from the turn wait, before any proposal (pool.cc:378-387), so a retried write applies once.
  - Paths answers an empty list: C1.
- Risk 3 (a token or deadline outlives its owner): `until` is a value everywhere it is captured (joins.cc:64, :182;
  server.cc lambdas; shard_map.cc:484). `stopping()` hands out a token of the Loop's `stop` source, which lives
  as long as Groups (groups.cc:219-221). The deadline is a frame local. `held_read` is N17's (design lens).
- Risk 4 (the repair scan's stop token): it is `loops_[i]->stop`, which Groups::stop requests
  (groups.cc:434). On Node::stop that runs after `RootRecords::close` returns (node.cc:790, then unbind). Inside the
  close, the strata close (`g->close()`) ends a pending read: the consensus driver completes each waiter that holds
  no record with `closed` (driver_close.h:26). The token is what ends a read only when the close left at its
  deadline and released the group (membership_root.cc:1670-1686), and that is the case it exists for. No defect.
- Risk 5 (the pin bump, consensus 9093b49 to 1f288fc): Xapiand depends on two consensus behaviors, and each has a
  test.
  - `lane::Incoming::deadline` (5a6c7e8) is read before any `late` extension and capped at `max_call_deadline`,
    1 h (rpc.h:315-333). consensus's rpc_host_test checks it, and so does root_read_deadline's rpc-entry-fresh
    mutant.
  - The request-deadline note's W1 rule says a read settles only once `applied_index() >= read_index`. It still
    holds at 1f288fc, moved to driver_waiters.h:175 by the class restructure, including after 1ec1bb3 ("a ReadIndex
    read completes while its leader or follower persists"). So strata's untokened `applied_at` still never parks.

  The other commits in the range (lazy leader rest, crossing dials, late fetch extension, writer yields) are covered
  by the cluster check and by CI (A7). strata b0d2321f pins consensus f6bc278, which is an ancestor of 1f288fc, so
  Xapiand's suite is the only run of this pairing (C4).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | yes | defect | this branch | At the root leader, an index list whose read ends at its deadline answers as an empty list, not as no answer. `Group::paths` turns an unread `applied_until` into `std::vector<std::string>{}` (membership_root.cc:918-920, and `run`'s fallback, :1617). `ShardMap::answer` sends it as a `PlacementAnswer` (shard_map.cc:266-269). `lookup_from` passes an engaged answer through (:383-391), and `ShardMap::paths` returns it engaged (:775-781). A pattern search whose prefix reads end at a third of its deadline (search_views.cc:3234-3240) therefore matches no index and answers as an empty search, where the code means 503 "try again shortly". The closed node's `move_schemas` (server.cc:666-668) moves no schema and opens its port, and the start's registration (pool.cc:2164) sees no recorded index. Before this branch the read waited for its answer; only the not-leader race reached the empty fallback. A served RPC's empty list also reaches the asker when the reply beats its own deadline. | membership_root.cc:918-920, :1617; shard_map.cc:266-269, :383-391, :775-781; probe 261229-143545-c8d72e (queued) | Make `Group::paths` (and `RootRecords::paths`' `done`) answer `std::optional`, nullopt when unread, and have `ShardMap::answer` answer `done(std::nullopt, false)` as tombstones does. Test: `probe_paths_deadline` in tests/cluster/test_cluster_node.cc, registered, with its fails-without at 157341a98. | an unread root answers as an answer | round 9 (194a29c88) |
| C2 | no | nit | this branch | A cluster-record read that ends by its deadline makes `Joins::issue` answer "the root holds no CA yet" and call `found()` (joins.cc:101-104). `found()` does nothing once founded, and the joiner asks again on `unavailable`, but the text names the wrong cause. | joins.cc:101-104 | Tell "not read by its deadline" apart from "no CA". | an unread root answers as an answer | |
| C3 | no | nit | this branch | The note's W1 paragraph cites "consensus driver.h, the read's settle". At the new pin the rule is in driver_waiters.h:175. | docs/mechanisms/request-deadline.md:362-367 | Update the citation. | | |
| C4 | no | gap | this branch | The pin bump carries about 100 consensus commits beyond 5a6c7e8, and strata's own pin (f6bc278) never ran against 1f288fc. Only Xapiand's suite and CI cover the pairing. | CMakeLists.txt:753; strata b0d2321f CMakeLists.txt:37 | None beyond A7's CI. Or bump strata's consensus pin to match. | | |
| C5 | no | nit | main | A relayed join asks the leader with a fixed `now() + 10s` (joins.cc:151) and ignores the `until` that `answer` now takes. It is a joiner's handshake, not a request's path. | joins.cc:151 | Pass `until` to `relay`. | fixed bound on a request path | |
| R1 | no | gap | this branch | Closed: accepted at 3bfa98c5d. The census and gate at the head have 0 failures (design lens: 130808-bdfc86, 130803-c779c3). | as before | none | A8 gate: every wait a request reaches is matched | round 4 |
| R2 | no | defect | this branch | Closed: accepted at 3bfa98c5d. Not touched by this diff. | as before | none | W2: detached work keeps the serialization its request had | round 5 |

### Not run

- Probe C1 (261229-143545-c8d72e) was queued behind six evidence jobs in the quest's slot when this was written.
  The finding rests on the lines it names. The job's FAIL line is the fix's fails-without.
- TSan (CI's). No TSan probe: none of the risks needed one. The cross-thread deadline arming was read, not run.
- A held read through the control socket (the design lens's N18).
- Session: a subagent of the lead, not titled `xapiand · reviewer request-deadline correctness`.

## Re-check (the C1 fix, Xapiand:399258f93)

Commit: 399258f93
Verdict: APPROVE
Date: 2026-12-29

Scope: `git diff 157341a98 399258f93 -- src tests docs` (one code commit, 399258f93), against C1, C2 and the
journal's class "a read that ended by its bound reported as an empty or absent answer". The jobs ran at
51bd621a8, which is 399258f93 plus the journal (`git diff 399258f93 51bd621a8 -- src tests docs CMakeLists.txt`
is empty).

### Evidence I relied on

- 261229-153208-163e40, `paths_deadline`: exit 0. Its fails-without is 261229-153231-498ee2 (paths-empty,
  a6daa3e45, which re-engages `found` in `Group::paths`): exit 8, `FAIL paths_deadline: node 1 answered a list of
  0 paths for an unread root`.
- 261229-153213-21f6ec, `join_record_unread`: exit 0. Its fails-without is 261229-153239-5a78c0 (join-no-ca,
  07dc92da3, which restores `r ? r->signer() : nullptr`): exit 8, `FAIL join_record_unread`.
- 261229-153318-da9494, my C1 probe at the fix: exit 0. Control reads 1 path at nodes 1 and 2. Held, it reads
  nothing at both nodes in 301 ms. At 157341a98 the same probe failed.
- The gate (261229-153255-32a8a5), the census (261229-153313-84280d) and the cluster check (261229-153322-d5d823)
  all exit 0.

### What I checked myself

Read only. I submitted no new probe: the probe and the two mutants above settle the run-time questions.

1. C1 is closed. Every caller turns nullopt into no answer:
   - `RootRecords::paths` falls back to an empty `optional` when not leading (membership_root.cc:1617).
   - `Group::paths` returns `found` unengaged when unread (:910-925).
   - `ShardMap::answer` sends `done(nullopt, false)` (shard_map.cc:266-276).
   - At the leader, `lookup_from` asks again because `again_after(paths)` is true, and ends nullopt at `until`
     (:383-397, :302). A served RPC fails `unavailable` (:503-506), and the asker asks again until its bound.
   - `ShardMap::paths` and `index_paths` pass nullopt through (:727-733, :770-781). So does `ServerMap`'s
     `at_node` fallback (server.cc:777).
   - The three named callers act on it. The pattern source throws `not_available` "try again shortly"
     (search_views.cc:3235-3240). `move_schemas` throws, so the port stays closed (server.cc:666-668). The
     start's registration returns false (pool.cc:2164-2167).
   - No other production caller exists. `git grep` finds `RootRecords::paths` called only from shard_map.cc.
     `ShardMap::paths` is called only from server.cc:666. `index_paths` is called only from search_views.cc and
     pool.cc. The rest are tests and mocks.
2. The site table is complete for root reads.
   - `applied_until` has exactly four users: `index_at` (:859), `paths` (:910), `tombstones` (:939) and
     `cluster_record` (:1011). Each now returns unknown or nullopt when unread.
   - Every `run(` fallback (:1580-1791) is a no-answer value: unknown, nullopt, false, or "unavailable".
   - The other bounded reads are also outside the class:
     - The snapshot `read` sets leader 0 (not ready) when the read is ended (:771-773).
     - The repair loop's `applied(..., stopping())` returns on nullopt and decides nothing (:1212-1223).
     - The shard-group reads (`read_caught_up`, `caught_up`, shard_group.cc:807, :1118) throw. They never answer
       empty.
   - The other `cluster_record` users keep nullopt apart from a read record: `Joins::list` (joins.cc:245),
     node.cc:360, :609, :623 and :661. They were checked in the last round and are unchanged.
3. Removing `ShardMapView::indexes` is safe. `git grep` at 399258f93 finds no `.indexes(`, `->indexes(` or
   `ShardMapView::indexes` in src, tests or docs, and no Lua file mentions it. `test_feed_cache_root_keys.cc`'s
   `indexes` is an unrelated local helper. Old journals mention it only as history. The build would have failed on
   any surviving `override`. test_shard_map's `test_restart` reads `map.paths` in its place. The docs no longer
   mention it (distributed-search.md, shard-groups.md).
4. C2 is closed.
   - `Joins::issue` answers "the root leader did not read its cluster record in time" for an unread record and
     never reaches `found()` (joins.cc:101-104). The join-no-ca mutant fails the test.
   - `Joins::mint` calls `found()` only when the record was read (joins.cc:210-213). This half has no test (C7).
5. C3 is closed. The W1 paragraph now cites consensus driver_waiters.h (request-deadline.md:379-380).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | no | defect | this branch | Closed. An unread `paths` read is nullopt from `Group::paths` through `ShardMap::answer`, `lookup_from`, `ShardMap::paths` and `index_paths`. Its three callers answer 503, throw with the port closed, or skip the registration. | paths_deadline 261229-153208-163e40, fails without 261229-153231-498ee2; probe 261229-153318-da9494; membership_root.cc:910-925, :1617; shard_map.cc:266-276 | landed in 399258f93 | an unread root answers as an answer | round 9 (194a29c88) |
| C2 | no | nit | this branch | Closed. A join with an unread cluster record is refused as unread and founds nothing. Mint founds only on a read record. | join_record_unread 261229-153213-21f6ec, fails without 261229-153239-5a78c0; joins.cc:101-104, :210-213 | landed in 399258f93 | an unread root answers as an answer | |
| C3 | no | nit | this branch | Closed. The citation now names driver_waiters.h. | docs/mechanisms/request-deadline.md:379-380 | landed in 399258f93 | | |
| C4 | no | gap | this branch | As before: only Xapiand's suite and CI run the consensus 1f288fc pairing. | CMakeLists.txt:753 | none beyond A7's CI | | |
| C5 | no | nit | main | As before: `relay` asks with a fixed `now() + 10s` (joins.cc:151). The journal lists it as a hunt row. | joins.cc:151 | Pass `until` to `relay`. | fixed bound on a request path | |
| C6 | no | gap | this branch | The paths-empty mutant reverts only `Group::paths`. `ShardMap::answer`'s new nullopt branch has no mutant of its own. `paths_deadline` at node 1 reaches it through `lookup_until`, then `lookup_from` (leads), then `answer`, so a `value_or({})` there would fail the same check. I read this path; I did not run it. | shard_map.cc:266-276, :353-366, :383-397 | Optional: a second mutant of the answer branch. | an unread root answers as an answer | |
| C7 | no | nit | this branch | `Joins::mint`'s "found only when read" has no test. Calling `found()` on an unread record was harmless: `prepare_cluster` writes a CA only when none is held. | joins.cc:210-213 | none needed | an unread root answers as an answer | |
| R1 | no | gap | this branch | Closed: accepted at 3bfa98c5d. The gate and census at the fix have 0 failures. | 261229-153255-32a8a5, 261229-153313-84280d | none | A8 gate: every wait a request reaches is matched | round 4 |
| R2 | no | defect | this branch | Closed: accepted at 3bfa98c5d. This diff does not touch it. | as before | none | W2: detached work keeps the serialization its request had | round 5 |

### Not run

- No new probe. C6's path was read, not mutated.
- TSan and CI (A7, which was running at b689e4e30d63 when I wrote this) are CI's.
- Session: a subagent of the lead, not titled `xapiand · reviewer request-deadline correctness`.
