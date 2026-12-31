# put-fresh-409: journal

State: working: A4's TSan run 261231-011520-35fba4 failed on 504s; diagnosing which bound fires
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

## Next

1. A4 failed (261231-011520-35fba4): test_put_fresh_http under TSan, 1-4 of 144 PUTs per index answered 504
   "shard rpc: timed_out" (fresh_none0/2, fresh_quorum1/2), every document read back. Find which bound fires
   (marker TSan build in .scratch/put-fresh-409), then fix or rule; one evidence round.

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

## Blocked on

Nothing. Both items answered by the lead (2026-12-31, under Rulings): option (a), and the schema offers accepted.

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
| A4 | 261231-011520-35fba4 TSan, 25 rounds of test_put_fresh_{http,node}, test_restore_batch, test_indexing_restructure_{apply,counted,turn} |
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

## Rulings I made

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

