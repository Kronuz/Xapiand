# put-fresh-409: journal

State: blocked on lead: msg-1648, tests/cluster/test_route.cc into the file set (Blocked on); the fix is committed, its evidence round waits
Quest: .campaign/xapiand/quests/put-fresh-409.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Lead's rulings (2026-12-31, below) applied: Xapiand:d46456d04 settings saves by index + the two docs;
  Xapiand:897230f1d tests/test_put_fresh_node.cc, one case per offer site (update_schema, write_schema, PUT
  prepare, RESTORE accept) over a refusing fake of the root's records: 25 refusals land (above the old 10),
  refused until the deadline is busy, 503 with Retry-After over HTTP (local: 26 checks ok, 19 s).
  request-deadline.md's replacement is under Result. Mutant ref mutant/put-fresh-409 (Xapiand:41db58c2a):
  head with handler.cc and index_resolver_lru.{cc,h} at master, the tests kept.
- A4's 504s diagnosed on a marker TSan build (.scratch/put-fresh-409): a relayed write's serving node keeps its
  own 8 s while the relayer's forward has its share; "Cause of A4's 504s" and Blocked on. No code changed.
- Option (a), the lead's ruling: `cluster::reply_allowance` (250 ms, src/cluster/write_route.h); LocalWrites::serve
  and serve_stream take the deadline they run by: route_write's in-place serve and relay_shard's pass the request's,
  serve_forward_write the call's less the allowance, and refuses `unavailable` ("busy: the forward's deadline leaves
  no time to serve it") at arrival or at the body's end when less is left. HttpRelay marks its http::Request with
  that deadline (`RelayMark`, its deleter's type tells it from other user data); `deadline_of` of a relayed request
  is it (`relayed_deadline`). Test switches XAPIAND_ROUTED_WRITE_LEFT / XAPIAND_RELAYED_WRITE_DELAY (own commit,
  Xapiand:682e46166) and tests/test_relay_deadline_http.py (Xapiand:950651f3a): local, fix 34 checks ok; mutant (the
  deadline files at master, switches kept) 13 FAIL: 504 in 4.01 s with the document stored after, 504 in 7.96 s
  for the late forward. tests/cluster/test_route.cc's FakeGroup needs the new parameter: msg-1648, Blocked on.
- Fix committed, Xapiand:5430031d9 (src only; test_route.cc's two lines left out, so xapiand_cluster_test_route does
  not build at this head; not pushed). Local, with test_route.cc's change applied: cluster_route_* 16/16 passed;
  test_relay_deadline_http 34 ok. TSan repro shape (run.sh, 3 concurrent three-node runs, 8 hogs, 2 rounds each):
  0 of 5184 PUTs answered 504, every PUT 2xx (before: 32 of 2592). request_deadline_waits: 4 FAIL at this head,
  all doc rows (Result has them; 0 failures with them applied to a copy); census and selftest passed.

## Next

1. Once tests/cluster/test_route.cc is in the set: commit the FakeGroup parameter (the diff under Blocked on), then
   the evidence round at that head: A2 (test_put_fresh_http), A3 (test_put_fresh_node), the relay test, each with
   fails-without at a new mutant (handler.cc, index_resolver_lru.{cc,h}, write_route.{h,cc}, http_relay.{h,cc},
   tests/cluster/test_route.cc at master; search_views.cc at Xapiand:682e46166, the switches without the fix);
   A4 TSan 25x of 35fba4's command plus test_relay_deadline_http; inputs src/**,CMakeLists.txt,cmake/**,tests/**.

## Cause (A1)

The 409 carries the index settings' conflict: the node-local `.xapiand/indexes` document of the index, never the
client's document or the schema.

1. src/manager.cc:1795-1801 `follow_record_impl`: a write at a node whose local settings are not saved (every node
   but the creator, and every node after a load: load_settings leaves `saved` false) resolves the settings
   writable with the record's shards; src/index_resolver_lru.cc:801-812 runs each request's save as its own flight
   (`settings_own`, `++own_`). Concurrent first writes at a node run N saves of the same documents.
2. Each save writes at UNKNOWN_REVISION (index_resolver_lru.cc:210 and :258, versions of new placements):
   DatabaseHandler::update (src/database/handler.cc:844-921) reads, merges and writes at the version it read, and
   retries a conflict CONFLICT_RETRIES (10) times (:918-919). N-1 rival saves of identical content can make one
   lose 10 times: its version_conflict, with the settings document's version (12, 13), leaves follow_record_impl
   (no retry of its own) and write_document_view answers the client's fresh PUT 409.

Why a count is wrong: the rival is not the client's write and its content is the same; each conflict means another
save already landed what this one wanted. The answer to a lost save is to re-read and re-decide (nothing left to
save), not to try the same blind merge again a fixed number of times while N savers race.

A second effect of the same shape (tests/test_put_fresh_http.py, every document a new field): the schema's offer
in prepare (handler.cc:551-561) loses to concurrent offers of other fields and gives up after SCHEMA_RETRIES (10):
500 "Cannot update schema while preparing: Too many retries" for 1 of 160 PUTs on one node, 22 of 160 on three.

## Cause of A4's 504s

261231-011520-35fba4 (TSan, ctest -j4 beside other jobs): 1-4 of 144 PUTs per index answered 504 "shard rpc:
timed_out", each document stored. Local repro on a marker TSan build (.scratch/put-fresh-409, markers.patch, reverted):
3 concurrent runs of the three-node case beside 8 hogs, 32 of 2592 PUTs answered 504; one run on a quiet host, 0 of
2592 in 3 rounds (longest forward 1.7 s, prepare up to 1.66 s with 14 refusals).

The two bounds disagree:

1. The relayer's forward ends at its share of the request's 8 s (src/cluster/write_route.cc:309, `share(deadline,
   possible)`, max_attempts 2): 4 s for a first forward, 2.9-3.2 s for one after a not_leader. Past it the call fails
   timed_out and the relayer answers 504 (sent, so unknown outcome).
2. The serving node never sees that deadline: serve_forward_write (write_route.cc:377-440) ignores
   `call->deadline()`, and HttpRelay::run (src/server/http_relay.cc:158-181) builds a new Request, so
   `bound_of` gives it 8 s from its own arrival (search_views.cc:164-175). This quest's schema offers retry to that
   deadline (handler.cc prepare, update_schema, write_schema, DocIndexer::take).

At the 32 504s: the forward ended at its share (median 3.99 s, min 2.94 s); at the serving node the prepare's offers
took median 4.35 s (max 5.45 s, 4-14 refusals) with median 3.64 s (min 2.54 s) left on its own deadline; every write
was stored and the serving node answered 202/204 a median 0.78 s (0.05-1.53 s) after the relayer had answered 504.
So the inner retry outlives the RPC that answers the client: the class "a relayed write's serving node waits no
longer than its relayer waits for it", whose sites are every wait under the serving node's bound (the schema offers,
take_turn's turn_deadline, the settings joins, the shard map reads, ack=none's caught_up). Before this quest the
offers stopped at 10 refusals with a 500, so the mismatch was hidden here, not absent.

## Blocked on

- msg-1648: tests/cluster/test_route.cc (outside the set): its FakeGroup overrides LocalWrites::serve and
  serve_stream, which now take the deadline they run by; the edit is the parameter only (two lines, compile only).
  Options: (a) recommended, add tests/cluster/test_route.cc to the set; (b) carry the deadline in rpc::Relayed as a
  member never encoded, leaving the interface as it is (a wire struct holding a local value: not recommended).
  The diff, in FakeGroup (tests/cluster/test_route.cc:98 and :139):
  `serve(rpc::Relayed request, std::string body, rpc::Clock::time_point) override` and
  `serve_stream(rpc::Relayed request, std::shared_ptr<cluster::StreamedBody> body, rpc::Clock::time_point) override`.
- For the lead, not blocking: request_deadline_waits fails at this head (and at the last round's) until
  request-deadline.md takes the table rows under Result: if CI runs it, A5 waits on root-close's hold too.

Earlier, answered by the lead's rulings below: A4's 504s (option (a) ruled), the file set and the schema offers.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `.campaign/xapiand/journal/put-fresh-409.md` "Cause (A1)", from the R8 driver's local repro with markers (r8/out-mark) |
| A2 | 261231-011437-31600f test_put_fresh_http at head; 261231-011450-4343ef fails-without at mutant/put-fresh-409 (Xapiand:41db58c2a); local: master run6 76 x 409, fix run5 ok |
| A3 | 261231-011443-745852 test_put_fresh_node at head (25 refusals land, above the old count of 10; refused until the deadline: busy, 503 + Retry-After); 261231-011456-2849ac fails-without at the mutant; no count raised, no bound widened (the diff: SCHEMA_RETRIES removed, the write's own deadline) |
| A4 | <pending the lead's ruling (Blocked on); 261231-011520-35fba4 failed: 504s, cause above> |
| A5 | CI on the pushed branch at 80060515c+ |

Findings for the lead:
- F1: a schema-change storm (every concurrent write a new field) makes each change a serial root-record write and
  each loser re-index; at 48 writers 31 of 144 PUTs answered 504 at the relay (run4). A batching of concurrent
  offers per index would cut both; not this quest.
- F2: load_settings leaves loaded settings `saved` false, so every node's first writable resolve after a load
  re-saves identical settings (now one save per index, the rest join). Harmless now; a cleanup.
- F3: DatabaseHandler::update/patch at UNKNOWN_REVISION (handler.cc:806-839, :858-921) still retry a read-merge-
  write CONFLICT_RETRIES times: 11+ concurrent updates of one id can answer 409. Same class, not a PUT of a new
  id; left for the lead.

## Result

Pending the round's jobs. Docs changed: docs/design/shard-group-host/schema-record.md (the refused
row), docs/perf/x7-loop-stalls.md (the RESTORE accept). For the lead to apply: docs/mechanisms/request-deadline.md
lines 111-145 (held by root-close-answers-pending), replaced by the text between the markers (the rest of the
section, from "What is watched", stays as it is):

<!-- request-deadline.md:111-145 replacement begins -->
## Shared settings loads and saves (A8 W2, D208's shape)

D208: shared work is `unrequested`; each requester waits under its own token. An index's settings
are read and saved by work detached from every request (`SingleFlight::join`, src/single_flight.h):
the first requester posts the work to the pool's control loop and every requester, that one
included, waits for it by its own bound (`bounded` in index_resolver_lru.cc: a token at the bound's
deadline on the requester's host). Past its bound a requester answers 503 with Retry-After (`busy`);
the work goes on to its end and publishes into the cache. Three flights take this shape:

- `settings_loads`, keyed by the index: a first use's read, shared by every use that misses the cache
  meanwhile (D11's one read).
- `settings_saves`, keyed by the index: a save (`save_and_publish`: `save_settings` with its
  `save_shards`, then the cache). Saves of one index take turns: a requester joins the save in flight,
  then puts its own settings over the ones that save stored and saves again only if they change them.
  Concurrent first writes of a new index so make one save, not one each: their saves never race in
  the settings document's read-merge-write (put-fresh-409: that race's conflict escaped as a 409).
- `settings_own`, keyed by a number per flight: a request's own reload (after a version conflict). A
  reload is per request, so no other request joins it.

A requester answered 503 may still see its save land: the save runs to its end, stores the settings
in the cache (unless an invalidation ran after the request's read), and a retry finds them saved.
A token ends only its own requester's wait, never the shared work.

A save holds the index's gate for its own life (`save_gate`: an `enter`, taken by the requester before
it joins or posts the save and passed into the save's frame), as the request's own write held it before
the save was detached. So a delete waits for a save already in flight, by its own bound (G1, busy past
it), and runs after it: a request answered 503 never leaves a save that lands after a delete of its
index. The requester holds the path's write gate already, so its `enter` is taken at once; a caller
holding none waits only while a delete holds the path.

SingleFlight has two shapes. `join` (above) detaches the work because a settings read or save is no one
request's: a requester that leaves by its bound must not end it. `run` keeps the work inline under its
first caller's bound because its loads (schemas_lru's schema reads, `leaves`) take that caller's gates
and handler, which a detached frame would outlive; a joiner there still leaves by its own token.

| State \ event | a requester arrives | the work ends (value or error) | a requester's bound or token ends | the pool stops |
|---|---|---|---|---|
| none | `settings_loads`: the probe's cached value as the work's, else flying(1), the work posted detached (`unrequested`); `settings_saves`, `settings_own`: flying(1) | (none) | (none) | (none) |
| flying(k) | `settings_loads`, `settings_saves`: joins, flying(k+1) (a joined save's requester then saves its own settings over it if they differ) | the value published to the cache first, then every waiter wakes with it or its error; the flight is erased: none | that requester leaves with 503 (past its deadline) or cancelled: flying(k-1); the work goes on, and at 0 it still ends and publishes | the work's frame ends (run, or destroyed unrun): its `Lead`, the work's parameter, ends the flight as abandoned and every waiter runs it again, inline once no loop takes it |
<!-- request-deadline.md:111-145 replacement ends -->

The relay's deadline (the lead's ruling on A4's 504s). For the lead to apply with root-close-answers-pending's
hold: each passage below replaces the lines its markers name, or adds after them where they say so.

<!-- request-deadline.md:9-10 replacement begins -->
`deadline_of(request)` (src/server/search_views.cc) is `max(Request::begins, Request::received) +
request_budget`, and a relayed request's is its relay's (below). `received` is set when the request's body is complete:
<!-- request-deadline.md:9-10 replacement ends -->

<!-- request-deadline.md:31-32 replacement begins -->
- A relayed request's serving node builds its own Request when the relay arrives and runs it by the relay's
  deadline (`relayed_deadline`, src/server/http_relay.h), never a fresh budget: at a peer, the forward's call
  deadline less `reply_allowance` (250 ms, src/cluster/write_route.h: the reply's serialization and one hop back);
  in process, the relayer's own. Every wait at the serving node so ends before its relayer stops waiting, and its
  answer, 2xx or 503 busy, reaches the relayer within the forward's share. A forward that arrives, or whose body
  ends, with less than the allowance left is refused busy (`unavailable`) before it runs (`serve_forward_write`).
<!-- request-deadline.md:31-32 replacement ends -->

<!-- request-deadline.md, added after line 41 begins -->
tests/test_relay_deadline_http.py: three nodes, one shard at three copies; a relayed write whose serving node waits
past its forward's share (XAPIAND_RELAYED_WRITE_DELAY) answers 2xx with the document stored, or 503 busy inside the
share with it absent, never 504; a forward routed 100 ms before its deadline (XAPIAND_ROUTED_WRITE_LEFT) is refused
busy at once, its document absent.
<!-- request-deadline.md, added after line 41 ends -->

<!-- shard-groups.md:260 replacement begins -->
never its own timeout: a forward's serving node runs the write by the forward's call deadline less `reply_allowance`
(250 ms), so its answer reaches the relayer inside the forward's share, and one that arrives with less left is refused
busy, unrun. A bulk's parts each take the budget from their own start: each is a document's write arriving
<!-- shard-groups.md:260 replacement ends -->

<!-- shard-groups.md:263-264 replacement begins -->
The in-place serve at a leader (no forward) runs by the request's own deadline, as a forward's serving node runs by
its call's; a cut-off leader is bounded by CheckQuorum stepping it down within `election_max`.
<!-- shard-groups.md:263-264 replacement ends -->

<!-- shard-groups.md:271 replacement begins -->
| `bound_of(request)` | the request's deadline: `request_budget` from its arrival, or a relayed request's relay's (`relayed_deadline`: its forward's call deadline less `reply_allowance` at a peer, the relayer's own in process) | an HTTP view; a relayed request at its serving node (it is one request, never a fresh budget) |
<!-- shard-groups.md:271 replacement ends -->

<!-- shard-groups.md:363-364 replacement begins -->
`LocalWrites` is `HttpRelay` (src/server/http_relay.*): it rebuilds the relayed request as an
`http::Request` marked relayed in its user data, with the deadline it runs by, and runs `SearchService::handle` on an HTTP reactor (the
<!-- shard-groups.md:363-364 replacement ends -->

The wait gate's table (tests/test_request_deadline_waits.py reads it; at this head it fails on these four lines,
three of the settings saves (last round) and two of the test switches; with the rows below applied to a copy of
the note it reports 227 matches, 171 rows, 0 failures):

<!-- request-deadline.md, added after line 197 begins -->
| src/server/search_views.cc | `engine::sleep_for(wait)` | a test's switch (XAPIAND_ROUTED_WRITE_LEFT) | no wait unset: a test's delay, to a given time before the request's deadline |
| src/server/search_views.cc | `engine::sleep_for(until - now)` | a test's switch (XAPIAND_RELAYED_WRITE_DELAY) | no wait unset: a test's delay, to the request's deadline at most (busy past it) |
<!-- request-deadline.md, added after line 197 ends -->

<!-- request-deadline.md:332 replacement begins -->
| src/index_resolver_lru.cc | `settings_saves.join(` | the shared settings save, by index (W2) | detached `unrequested` work; each requester its own bound, as a token. A save holds the index's gate to its end |
| src/index_resolver_lru.cc | `settings_own.join(` | a request's own settings reload (W2) | detached `unrequested` work; the requester its bound, as a token |
<!-- request-deadline.md:332 replacement ends -->

## Rulings I made

- Option (a)'s shape: the in-process serves (route_write's own target, relay_shard's serve here) run by the relayer's
  own deadline, no allowance (no hop); `deadline_of` of a relayed request is its relay's alone, not the earlier of it
  and a fresh budget, so no relayed request has a deadline of its own. A forward refused for want of time answers
  `unavailable`, which the relayer answers 503 Retry-After 1 s and which forgets the leader hint: the next write at
  that node costs at most one redirect.
- The relay's tests drive timing with two env switches in search_views.cc (as XAPIAND_PART_VIEW_DELAY does), matched
  by a document id prefix, so the warm-up writes and other ids are untouched; they sit in their own commit so the
  mutant keeps them.

- A4's "handler's write tests": test_restore_batch and test_indexing_restructure_{apply,counted,turn} (DocIndexer's
  RESTORE and apply paths), with both new tests; the other restructure tests (crash, keys, region, replicas,
  shards) exercise placement and crash recovery, not the offers or the settings saves.

- The 409's fix is at the settings save, not at follow_record_impl (src/manager.cc, outside the set): every
  writable resolve's save takes turns by index, so every caller is covered, not only the follow.
- The schema offers' fix is in this quest (pending the lead's ruling above): A2's "every write stored" with a
  growing schema fails without it.

Lead, 2026-12-31 (answers the Blocked on items):
1. Option (a): src/index_resolver_lru.h, docs/design/shard-group-host/schema-record.md and docs/perf/x7-loop-stalls.md
   are in the set. docs/mechanisms/request-deadline.md is held by root-close-answers-pending (active): write the
   replacement for its lines 111-145 under "Result" here; the lead applies it once root-close lands, or adds the file
   to this set then, whichever comes first.
2. Accepted: a refused schema offer is made again until the write's own deadline, then 503 busy, in one helper for
   update_schema, write_schema and the RESTORE accept. Each refusal is another writer's saved change, so the writers
   progress (lock-free), and the deadline is the request's own (D16), matching turn-deadline's busy answer. Add a
   test that a refused offer past the deadline answers 503 busy (not 500), and keep A3's "no larger count" check.

Lead, 2026-12-31 (A4's 504s): option (a). A forwarded write runs to the deadline of the call that carries it,
never a fresh one: the serving node takes the relay call's deadline (`call->deadline()`) minus a reply allowance,
and HttpRelay::run's Request carries it into `bound_of`; the same for search_views' forwards. Reply allowance: one
named constant, 250 ms (the reply's serialization and one intra-cluster hop, far above a LAN round trip; the same
order as Stop 1's graces); a forward arriving with less than the allowance left answers 503 busy at once. Past its
deadline the serving node answers 503 busy, as D16 and turn-deadline do; the client never sees 504 for a write the
cluster still applies at that node. The set now holds src/cluster/write_route.{h,cc}, src/server/http_relay.{h,cc},
src/server/search_views.{h,cc} and tests/test_relay_deadline*. shard-groups.md and request-deadline.md are held by
root-close-answers-pending: write their replacement passages under Result, the lead applies them. Tests: a
forwarded write whose serving node outlives the forward's share fails without the fix (504, then a stored
document) and with it answers 2xx or 503 inside the share; and A4's TSan run passes.

