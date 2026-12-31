# put-fresh-409: journal

State: working (cause named; implementing the fix)
Quest: .campaign/xapiand/quests/put-fresh-409.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Diagnosis: reduced driver of concurrent first PUTs with new fields on 1 and 3 processes; log the 409's conflict kind and throw site.
- Driver: tests/test_put_fresh_http.py (16 writers, 160 fresh ids, each with its own field). At master (R8 job's binary,
  ~/.scratch/xapiand/put-fresh-409/base): 1 node: 1 of 160 PUTs 500 "Cannot update schema while preparing: Too many
  retries" (handler.cc:551-560, SCHEMA_RETRIES); 3 nodes ack=quorum: 22 of 160 the same 500. No 409 in this shape.
  Corpus shape (PUT_FRESH_CORPUS=accounts, 160 docs): clean. R8 409 bodies name "current version is 12/13" for
  fresh ids: not the document's version. Next: R8 driver copy in scratch (r8/) at master and at the marker build
  (temporary PUTFRESH-MARK backtrace in engine/error.h version_conflict, uncommitted).
- R8 driver reproduced locally at master (scratch copy r8/, out-base: 409 x1 at ack=none, x2 at quorum, "current
  version is 14/15"). Marker build (r8/out-mark, node.log): index()'s conflict catch never fires; the 409 is
  "follow rows_ingest_none_t2 threw Version mismatch: the current version is 13" (x2, and 12 x1). Per index, 18
  requests ran a save of the node-local settings ("save ... version=UNKNOWN modified=1"), the settings document's
  versions climbing 1..16. Cause recorded under A1 below.

## Next

1. Reproduce and name the cause at file:line (A1).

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

<What, and who decides. "Nothing" when nothing.>

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
