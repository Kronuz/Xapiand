# put-fresh-409: journal history

Doing entries trimmed from the journal, oldest first.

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

- Test reshaped to race each node's first writes: per level INDEXES=3 indexes, right after each create PER_NODE=16
  writers per node released together, 3 fresh ids each, values in FIELDS=16 new fields (+16 nested). Local
  probes (quiet light, ~/.scratch/xapiand/put-fresh-409/runN/out.txt):
  - master (run6): 1 node OK; 3 nodes 409 on every index: 16, 5, 17 of 144 at quorum, 5, 21, 12 at none (76 of 864).
  - settings fix only (run7): 0 409 in 864 PUTs; 3 of 144 answered 500 "Cannot update schema while preparing:
    Too many retries" (fresh_none1), so A2 needs the schema fix too.
  - both fixes (run5): every check ok, 1 node and 3 nodes (75 checks).
  - every document its own new field, both fixes (run4): 504 "shard rpc: timed_out" for 3 and 31 of 144: 144
    serial root-record schema changes per index outrun the relay's deadline. A schema-change storm's cost, not
    this quest's; finding F1 below.

- Fix in the worktree: src/index_resolver_lru.{cc,h} (settings saves by index, uncommitted: the header is outside
  the file set; patch ~/.scratch/xapiand/put-fresh-409/settings-saves.patch) and src/database/handler.cc (schema
  offers until the write's deadline, committed).

