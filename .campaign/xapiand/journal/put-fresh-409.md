# put-fresh-409: journal

State: blocked on blob-read-at-catchup (it holds harness/async_allowlist.tsv): the round at b0e7a2744 passed (A2 bb1cd0, A3 f94d6a, relay bc4c20, A4 TSan 6db2b3) and the delta re-review is accepted at ba1c1992b, but CI's async_check fails on two unclassified test-switch sleeps (search_views.cc:1135 routed_write_left, :1152 relayed_write_delay). When blob-read lands, the lead adds the allowlist to the set with two rows, merges master and reruns.
Quest: .campaign/xapiand/quests/put-fresh-409.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Fix committed, Xapiand:5430031d9 (src only; test_route.cc's two lines left out, so xapiand_cluster_test_route does
  not build at this head; not pushed). Local, with test_route.cc's change applied: cluster_route_* 16/16 passed;
  test_relay_deadline_http 34 ok. TSan repro shape (run.sh, 3 concurrent three-node runs, 8 hogs, 2 rounds each):
  0 of 5184 PUTs answered 504, every PUT 2xx (before: 32 of 2592). request_deadline_waits: 4 FAIL at this head,
  all doc rows (Result has them; 0 failures with them applied to a copy); census and selftest passed.

## Next

1. The round's jobs (State); then, after root-close-answers-pending lands, the doc passages under Result. Done this round:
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

- lead: master's tests/cluster/test_cluster_parity_parts.cc (not in this quest's file set) calls
  `http_relay->serve(relay, body)` at lines 237 and 277; this quest's `HttpRelay::serve` takes the call's deadline
  (`serve(Relayed, std::string body, rpc::Clock::time_point deadline)`, http_relay.h:62), so target
  xapiand_cluster_test_parity_parts fails to compile ("too few arguments"). The fix is one argument per call, a
  deadline well ahead (e.g. `rpc::Clock::now() + cluster::request_budget`). Options: 1. extend the file set with
  tests/cluster/test_cluster_parity_parts.cc and I fix it (recommended); 2. the lead edits it at the merge.
  Everything else in `cmake --build build -- -k 0` built.

msg-1648 answered: the lead added tests/cluster/test_route.cc; FakeGroup's parameter is Xapiand:f010e5830.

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
| A2 | 261231-052218-1b9478 test_put_fresh_http at head; 261231-052224-2e6bb2 fails-without at mutant/put-fresh-409-r2 (Xapiand:a5dce4a5e: every fix reverted, tests and switches kept); the relay's: 261231-052241-06358c test_relay_deadline_http at head, 261231-052246-9bcd87 fails-without at the mutant (local: 34 ok at the fix, 13 FAIL at the mutant: 504, stored after) |
| A3 | 261231-052229-6ff041 test_put_fresh_node at head; 261231-052235-2e47fa fails-without at the mutant; no count raised, no bound widened (SCHEMA_RETRIES removed, the write's own deadline; reply_allowance is the lead's ruled constant) |
| A4 | 261231-052300-8b00bc TSan 25x of test_put_fresh_{http,node}, test_relay_deadline_http, restore_batch, indexing_restructure_{apply,counted,turn}; local repro shape 0 of 5184 PUTs 504 (before 32 of 2592) |
| A5 | CI on the pushed branch at f010e5830+; request_deadline_waits waits on the docs (Blocked on) |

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

Docs changed: docs/design/shard-group-host/schema-record.md (the refused row), docs/perf/x7-loop-stalls.md (the
RESTORE accept). Applied at the master merge (root-close's edits to both notes were elsewhere, no overlap):

- request-deadline.md: "Shared settings loads and saves" section replaced (settings_saves flight and the
  save-turns rule; the table's rows); "When the deadline starts" intro (`deadline_of`, a relayed request's is its
  relay's); the relayed-stream bullet replaced by the relayed request's deadline bullet
  (`relayed_deadline`, `reply_allowance`, `serve_forward_write`); the test_relay_deadline_http.py paragraph after
  the Tests paragraph; the two test-switch rows in the wait table (XAPIAND_ROUTED_WRITE_LEFT,
  XAPIAND_RELAYED_WRITE_DELAY); the `settings_saves.join(` row and the `settings_own.join(` row reworded.
- shard-groups.md: the "never its own timeout" sentence (the forward's share less `reply_allowance`), the in-place
  serve sentence (by the request's own deadline), the `bound_of(request)` row, and the `LocalWrites` sentence.
- Checked against the merged code: `deadline_of` returns `relayed_deadline` first (search_views.cc:169),
  `LocalWrites` is documented as run by the request's own or the forward's less `reply_allowance`
  (write_route.h:120). Root-close's rows (node.cc drains, manager.cc) touch none of these passages.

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

