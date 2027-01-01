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

