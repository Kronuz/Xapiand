# numeric-id-collision review: correctness

Commit: Xapiand:d90472240738
Verdict: CHANGES
Date: 2026-12-22

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- 261222-174852-8f8bf5 (code of the head, at 2f412b684): the A2 test passes with values on all four
  paths (new id 3 on 1 shard, 7 on 5 shards, total n + 2, the id-less object's GET n = -1); the
  lone-write test (3, 7); the serial model; test_node's ids (POST after PUT 2 is 3 on every shard
  count), spread, and stride (10, 11, 12 in shards 0, 1, 2; 13 in shard 0 after the reopen).
- 261222-174900-4bf1b2 (fails-without, mutant Xapiand:3ad1e741f, handler.{cc,h} at e086b6bba):
  12 of 36 checks FAIL at test_loop_yield.cc:890 (the id), :893 (total) and :895 (the GET), all four
  paths. The test pins the collision with values.
- 261222-174934-e2693a, 261222-174939-9963a8 (10 + 10 rounds beside 8 busy), 261222-174918-45eb52
  (TSan, halt_on_error, 0 reports), 261222-174953-669190 (build-test): all exit 0.

## What I checked myself

- Probe 261222-175832-f7a2ca, `.scratch/xapiand/review-numeric-id-collision-correctness/edges.sh`
  (runs the head's xapiand server over HTTP; 1 shard takes the parallel slot path, 5 shards the
  serial path; index seeded with `_id` 1):
  - E1, floor at the limit: `{"n":-1}` then `_id` 2^63-1: the id-less item answers 400 "No numeric
    id is left to issue", the explicit document is stored, total 2, server alive. Clean.
  - E2, floor one below: the id-less object gets 2^63-1, the explicit 2^63-2 kept, total 3. Range
    and type hold at the edge, no overflow (`new_id_shard`'s loop and `next_auto_id` stop at
    MAX_NUMERIC_ID; `numeric_id` and the counters never exceed it).
  - E3, `{"n":-1}` then `{"_id":2,"_op_type":"update","m":2}`: both items `_id` 2, total 2, GET 2 is
    `{"n":-1,"m":2}`: the update merged into the new document (see N1).
  - E4, `{"n":-1}` then `{"_id":2,"_schema":{},"n":2}`: both items `_id` 2, total 2 (3 expected),
    GET 2 is `{"n":2}`: the id-less document is lost, the RESTORE answers 200. F1.
- Placement (question 2): ids were always issued in a bucket the issuing shard owns (`next_auto_id`),
  so every existing numeric id already sits in `id_shard`'s shard; `new_id_shard` picks exactly the
  shard `next_auto_id` then issues in. GET, DELETE, the DocIndexer's placement passes and the cluster
  router (`document_shard`, `restore_routed`) all map an id by `id_shard`, unchanged. Nothing on disk
  depended on least-used placement; no id moves.
- Cluster: a routed RESTORE part holds every object of its shard in input order (`restore_routed`),
  and a routed new id is issued only in that shard's buckets, so the suffix max over the part covers
  every id it can collide with.
- Concurrency, other requests: a new id is issued in its shard's turn above that shard's counter;
  two new ids from different shards differ by bucket; a concurrent explicit write of the same id
  serializes in that shard's turn (request order, as any PUT). Replicas apply the issued key, which
  the command carries with its `id_high` write (shard.cc:895-898); recovery restores the counter
  from the commit and the log (shard.cc:173-182, :332-334). Unchanged by this branch.
- Deferred writes of `apply_shards` (missed or failed placement) apply before the range's next new
  id (handler.cc:3409-3413), so the counters include them.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | A new id still takes an explicit id later in its own RESTORE when that object reads the stored document (`_schema`, `_script`, any `_op_type` but `index`): `take_one` writes the pending objects before it prepares such an object (handler.cc:3684: an empty `merge_key`, or a pending new id, flushes `_pending`; script-schema runs write one by one with no floor at :3642-3646), so the new id's `id_floor` never sees its `_id`, and its replace drops the new document. Two objects suffice, far from the pending bound. The quest's outcome is not met, and docs/mechanisms/document-ids-and-versions.md (this branch) says only "an explicit id in a later window, past the pending bound, is not seen". | Probe 261222-175832-f7a2ca E4 (1 and 5 shards): total 2 for 3 objects, GET 2 answers the explicit object | Raise the floor of the pending new ids with the numeric id of the object that forces the flush before `apply_pending` (its raw `_id` through `get_prefixed_term_id`, as `merge_key` reads it), or the lead rules this split outside option 1 and the doc and hunt row 739 name every window boundary. Test: E4 as a test_loop_yield case (1 and 5 shards, parallel and serial): total n + 2 and the id-less object's GET n = -1; it fails at this head | new numeric id above every later explicit id the indexer holds | "" |
| N1 | no | gap | main | An update (`update`, `merge`, `patch`) of the id a pending new id takes merges into that new document (E3), and test_loop_yield.cc:1170-1183 pins it on purpose (the serial model). It is user-visible behavior, so it is the owner's call: keep it (serial semantics for updates, documented as such beside F1's rule), or let F1's floor include the update's key too (then :1170-1183 changes). | Probe E3; test_loop_yield.cc:1170-1183 | Owner's call; whichever is kept, document it in document-ids-and-versions.md | new numeric id above every later explicit id the indexer holds | "" |
| N2 | no | nit | this branch | An id-less object before an explicit `_id` 2^63-1 in its RESTORE now fails (400 "No numeric id is left to issue"), where before it got the next id; the index can issue no new id after that write either way. Option: skip only the held explicit ids (a set) instead of going above their max, which also keeps ids dense after a sparse large id; or keep it. Owner's call. | Probe E1 | None required | id range | "" |
| N3 | no | nit | this branch | Stale `least_used_shard` references: docs/design/one-id.md:41-42 and docs/mechanisms/shard-groups.md:362. | `git grep least_used` at the head | Reword to `new_id_shard` / bucket placement | docs | "" |
| N4 | no | gap | this branch | No test covers `new_id_shard` skipping an inactive shard (handler.cc:2138-2142): a mutant that ignores `active[]` passes the suite. | handler.cc:2138 | A test with one shard inactive, if the harness can make one | placement | "" |
| N5 | no | nit | main | New ids of UUID and keyword id types still pick the least used shard by `doc_count` (src/database/schema/index.cc:172-200): a second placement for new ids. Outside this quest; hunt candidate. | index.cc:178 | Hunt row | one placement per id | "" |
| N6 | no | nit | this branch | `new_id_shard` reads `written_load`, whose doccount (a segments' live count plus the buffer) is now discarded, once per shard per new id; the journal's R4 follow-up. | handler.cc:2133 | Counter-only read in src/database/shard.* | cost | "" |

## Not run

- CI at the head (A4): still running when written.
- The script-schema one-by-one path (handler.cc:3642-3646) was not probed: Lua scripting may be off
  in this build; F1's fix should cover it or the doc should name it.
- Concurrent RESTOREs into one index, an inactive shard during a new id, and a leader change between
  placement and write were reasoned from code, not run.
