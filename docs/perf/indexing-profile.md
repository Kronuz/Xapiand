# Indexing profile: where S's bulk indexing time goes

> Status: CURRENT (2026-12-08). A profile of master's code with no product change, made for the speed-floor
> quest after the lead asked why S trails Quickwit on bulk indexing. The engine-alone row is still pending (job
> 261208-182859-7ff98d).

## Answer

S's bulk indexing is limited by the CPU each document costs in Xapiand's layer, not by waiting and not mainly by
the commit S makes at the end of every request.

1. **The per-request commit is not the architectural cost.** Committing at the end of every request
   (src/server/search_views.cc:1804, then src/engine/strata/shard.cc:324-340 and strata's `commit()`) takes
   5.2% of busy CPU on C-logs and 13.7% on C-wiki, counting the segment build at commit and the syncs. With 10
   times fewer commits (4 clients sending 10,000-document requests), S is not faster: 0.87x the throughput on
   C-logs and 0.95x on C-wiki.
2. **Xapiand's layer takes most of the CPU:** 72% of busy samples on C-logs and 57% on C-wiki. Of that,
   `Schema::index` alone takes 45% and 33%. strata takes 19% and 30% (applying writes, building segments at
   commit, merging, syncing).
3. **The whole run is CPU-bound and pays 0.15 to 0.23 CPU-s per 1,000 documents.** S keeps 3.3 cores busy on
   C-logs and 2.1 on C-wiki, and every client always has a request in flight. In November, Quickwit paid
   0.0091 CPU-s per 1,000 C-logs documents, on another host. S's strata share alone, about 0.028 CPU-s per
   1,000 C-logs documents, is three times that whole figure.
4. **One shard's write path is serial and close to saturated.** The prepare that runs inside the shard's turn,
   the journal group's apply (thread JC) and the commit fill an estimated 76-80% of the run. That explains why
   more clients do not help: 1 client 17.0k docs/s, 4 clients 22.4k, 16 clients 21.6k on C-logs.

## What ran

- **S**: the dry run's Release build of master's `src/` (`build-S`, from Xapiand:8ee236019; master has not
  changed `src/` since). Intel Core i9-9980HK (8 cores, 16 threads), macOS 15.8.1, APFS, shared with other
  agents' light jobs.
- **Load**: the closing harness's `load_index` (Xapiand:ec4e6d937), the same as the speed floor's T1 and T2 rows.
  The corpus goes into a fresh S (`--processors 4 --shards 1`) as `RESTORE` NDJSON bulks of `CLIENTSxBATCH`
  (4x1000 is the harness's shape). Time runs from the first request until a match-all count reaches every
  document. Corpora: C-logs, the first 200,000 lines (27 MB); C-wiki, the first 50,000 articles (55 MB).
- **Driver**: `harness/closing_profile.py`. Each run records the wall time to searchable and the server's CPU
  over that time (task info). It also records every thread's CPU and run state every 10 ms (libproc) and each
  bulk request's latency. `split` sorts a macOS `sample` call graph (1 ms) into stages; the first match in
  `STAGES` wins.
- **Counts**: `harness/bench/count_interpose.c`, inserted with `DYLD_INSERT_LIBRARIES`, counts every
  `malloc`-family call, every `fsync`, `F_FULLFSYNC` and `F_BARRIERFSYNC`, and every write. The host has no
  password-free root, so dtruss and fs_usage were not usable. The interposer slows S down by about 2x, so its
  counts are trustworthy but its timings are not.
- **Jobs**: strict rows for C-logs 261208-161730-90bca5 and C-wiki 261208-161733-f10a3d: three plain 4x1000
  runs, then 4x10000, 1x1000 and 16x1000, then a `sample` run at 4x1000. Light counts for C-logs
  261208-161736-b05273 and C-wiki 261208-161739-213a7d. Smoke 261208-161727-fb167e. Outputs are in
  `.scratch/xapiand/speed-floor/indexing-profile/` in the home checkout.

## CPU or waiting

Medians of the three plain 4x1000 runs (all three in brackets):

| | C-logs 200k | C-wiki 50k |
|---|---|---|
| Wall to searchable | 8.94 s (8.85-9.25) | 5.44 s (5.40-5.56) |
| Documents a second | 22,365 (21,618-22,609) | 9,191 (8,994-9,258) |
| CPU-s per 1,000 documents | 0.150 (0.149-0.152) | 0.232 (0.230-0.233) |
| Cores used (CPU / wall) | 3.34 | 2.13 |
| Requests in flight (4 clients) | 3.9 | 3.6 |
| Request latency p50 / p90 | 173 / 191 ms | 402 / 452 ms |

Changing only the request shape:

| Shape | C-logs docs/s, CPU-s/1k | C-wiki docs/s, CPU-s/1k |
|---|---|---|
| 4 x 1,000 (harness) | 22,365, 0.150 | 9,191, 0.232 |
| 4 x 10,000 (10x fewer commits) | 19,311, 0.169 | 8,688, 0.245 |
| 1 x 1,000 | 16,978, 0.148 | 7,945, 0.239 |
| 16 x 1,000 | 21,648, 0.163 | 9,521, 0.242 |

These are single strict runs per shape. The three 4x1000 runs spread by about 4%, so only the 1-client row and
the 10x-commit loss on C-logs are outside that noise.

**Per thread** (run 1, CPU over the load): no thread is saturated. On C-logs, the journal group's chore thread
`JC00` is the busiest at 3.66 CPU-s, 40% of wall and running 41% of samples. The 16 work-pool threads `W00-W15`
total 23.7 CPU-s, 13-24% each. The four reactors take 0.65 CPU-s each, and the journal loop `JL` 0.35. On
C-wiki, `JC01` reaches 54% of wall, and the workers total 7.8 CPU-s. S uses 16 workers under `--processors 4`,
because the work pool counts hardware threads.

## Stage split

Shares of busy `sample` samples (stacks not ending in a wait) from the sampled 4x1000 runs: 22,598 on C-logs,
9,013 on C-wiki. CPU-s per 1,000 documents is that share times the plain runs' median. Stages are listed in the
order the assignment names them.

| Stage | C-logs share | C-logs CPU-s/1k | C-wiki share | C-wiki CPU-s/1k |
|---|---|---|---|---|
| HTTP receive and the reactors | 7.0% | 0.011 | 10.3% | 0.024 |
| NDJSON decode to MsgPack (`Request::append`) | 1.6% | 0.002 | 3.6% | 0.008 |
| Schema: field mapping and data-object build (`Schema::index`, excluding the next two) | 30.0% | 0.045 | 11.5% | 0.027 |
| Schema: per-field `specification_t` copies | 4.7% | 0.007 | 1.9% | 0.004 |
| Term generation (`GenerateTerms`, `add_term`) | 10.5% | 0.016 | 19.3% | 0.045 |
| Stored data: zstd per document | 3.5% | 0.005 | 5.9% | 0.014 |
| Write encoding for the log (`finalise_write`, `Shard::prepare`) | 5.8% | 0.009 | 5.4% | 0.013 |
| Freeing request objects (MsgPack trees, batches) | 8.3% | 0.012 | 5.0% | 0.012 |
| Other `DocIndexer` (`document_id_of`, `Data::flush`, MsgPack maps) | 7.2% | 0.011 | 4.4% | 0.010 |
| Hand-off to strata: the group applies logged writes (JC) | 7.0% | 0.011 | 9.7% | 0.023 |
| strata commit: segment build at each request's commit (JC) | 4.4% | 0.007 | 12.6% | 0.029 |
| strata background merge | 6.5% | 0.010 | 6.4% | 0.015 |
| Syncs (`fsync`, `F_BARRIERFSYNC`) | 0.8% | 0.001 | 1.1% | 0.003 |
| Other | 2.6% | 0.004 | 3.0% | 0.007 |
| **Xapiand's layer (decode to log encoding)** | **71.6%** | **0.107** | **57.0%** | **0.132** |
| **strata (apply, commit, merge, sync)** | **18.7%** | **0.028** | **29.8%** | **0.069** |

Allocator time (`malloc`, `free`, `madvise`) is counted inside the stage that called it. On C-logs it adds up to
about 11% of busy samples: `nanov2_malloc` 12.1% and `_nanov2_free` 11.1% inclusive, with `madvise` at 4.0%.
About a quarter of the reactors' time is `reactor::LagProbe` re-arming its timer every 1 ms while busy, which is
1.8% of all busy samples on C-logs.

## Syncs

The interposer counted these from the first request until searchable:

| | C-logs (200 requests) | C-wiki (50 requests) |
|---|---|---|
| Syncs | 1,173: 1,119 `fsync`, 54 `F_BARRIERFSYNC` | 452: 435 `fsync`, 17 `F_BARRIERFSYNC` |
| Per 1,000 documents, which is also per request | 5.87 | 9.04 |
| Time inside syncs, summed over threads | 0.36 s | 0.18 s |
| `F_FULLFSYNC` | 0 | 0 |
| Bytes written per document | 1,854 (13.7x the input line) | 5,316 (4.8x the input) |

Syncs come in bursts, with a median gap of 0.6-0.7 ms between them. That is one commit's file and directory
syncs, about every 50-100 ms. Concurrent requests' commits join one commit in flight
(`ShardEndpoint::commit`, src/database/shard.cc:444-470). Syncs cost less than 1.2% of busy samples.

## Allocation

| | C-logs | C-wiki |
|---|---|---|
| Allocations per document | 466 | 505 |
| Bytes allocated per document | 359,576 (about 2,600x the 135-byte line) | 391,808 (about 360x the article) |

Allocation sites are **not attributed**. The interposer took the frame-pointer range from
`_dyld_get_image_header(0)`, which under `DYLD_INSERT_LIBRARIES` on macOS 15 is the inserted library and not
`xapiand`. Every allocation therefore landed on the interposer's own `malloc` (`image 0x104214000`, site
`+0x5ce`). The totals are valid. Zstd's contexts are thread-local and reused (compressors' `compression_context`),
so they are not the cause. The suspects, from the profile, are the `msgpack::zone` objects a MsgPack decode makes
(`std::make_shared<msgpack::v1::zone>`, 2.6% inclusive, in the decode, `Data::parse` and the data object) and the
data-object maps (`MsgPack::_init_map`, `__hash_table<string_view, pair<MsgPack, MsgPack>>`).

## The harness: S's arm against Quickwit's

From `systems.py`, `loadtest.py` and `closing/*.json|yaml` at Xapiand:ec4e6d937:

| | S (and X) | Q |
|---|---|---|
| Request | `RESTORE /<index>/` NDJSON, 4 senders of 1,000 documents | `POST /api/v1/<index>/ingest?commit=auto`, the same senders and batches |
| Commit | every request commits on its way out (search_views.cc:1804); the last one also asks `?commit`, then `POST /:commit` | none until `commit_timeout_secs` = 60 s or a full split; the last request sends `commit=force` and waits until everything is searchable |
| Searchable | a match-all count reaches every document | the same |
| CPU limit | `--processors 4`: 4 reactors and 16 work-pool threads | `indexer.cpu_capacity` = 4000m |
| Schema | typed fields; integers and dates also get accuracy terms; the data object is stored as MsgPack, zstd per document; each write goes through the journal group's log and into strata | `text` with positions, `raw` keywords and fast numeric and date fields; documents in Quickwit's doc store |

Verdict: the race is fair. Both arms are timed to every document searchable, on the same corpora, senders and
batches. S does more work per request: a durable commit and a segment each time, against Q's single split. This
profile shows that extra work is a small share, though: 5-14% of CPU, and 10x fewer commits do not raise
throughput. So the gap does not come from the harness's semantics. Elasticsearch's arm sets `refresh_interval:
-1` while loading, which is closer to Q than to S. One unfairness runs the other way: Linux's cgroup CPU counts
Q's settle (5 s of quiet merges) but not S's, because S reports no segment count and so does not wait.

## The engine alone

Pending: job 261208-182859-7ff98d. It builds `prospect_engine` from S's dependency sources and runs
`harness/bench/engine_only.sh` on the same C-wiki documents in two modes. `index` commits once at the end, on one
inversion thread and then on four. `churn` commits after every 1,000 documents, S's cadence. The first job,
261208-161342-479f5a, failed configuring: compressors pins zstd, which the disconnected FetchContent could not
fetch, so `zstd::libzstd` was missing. The new job passes S's system zstd, as Xapiand's top level does. The
engine-to-end gap goes here as one number: S's 0.232 CPU-s per 1,000 C-wiki documents over the engine's.

## Architectural findings, ranked by share

Shares are C-logs / C-wiki busy samples. The fixes are proposals only; what to fix is the owner's call.

1. **The document build in `Schema::index` (45% / 33%).** Field mapping, the stored data object built as a tree
   of MsgPack maps, a copy of `specification_t` for each field of each document, and term generation:
   src/database/schema/index.cc:89 (`Schema::index`); index.cc:545-600 (`index_new_object`, whose
   `auto spc_start = specification` copy is at index.cc:560); src/database/schema/value.cc:74
   (`index_item_value`) and value.cc:649 (`store_item`). The fix at the mechanism: compile the schema once per
   round into a flat field plan (each field's resolved specification and term generators). Each document then
   becomes one loop over its fields that sends terms straight into the strata document and writes the stored
   bytes from the input, with no MsgPack data object and no specification copies.
2. **MsgPack trees made and freed per document (about 17% / 13%).** Freeing them takes 8.3% / 5.0%,
   `DocIndexer` bookkeeping (`document_id_of`, `Data::flush`) 7.2% / 4.4%, and the NDJSON decode 1.6% / 3.6%.
   On top of that come 466-505 allocations and 360-392 KB allocated per document. The fix: decode a request into
   one arena (a zone per batch, freed at once in the existing chore, src/database/handler.cc:3469) and look
   fields up in it in place.
3. **The serial write path of a shard (an estimated 76-80% occupancy; it caps the gain from more clients).**
   `Shard::restore_slice` takes the shard's turn (src/database/shard.cc:1182-1184) and keeps it through the
   prepare chores, the proposal and its landing. The group's chore thread (JC) then applies each logged write to
   strata's write buffer and runs the commit's segment build. The fix: hold the turn only to order the entries.
   Move the turn-time prepare (`finalise_write`, src/database/shard.cc:98-115) into the parallel prepare chores
   of `DocIndexer::take` (handler.cc:3356-3390), so the turn and JC see only encoded entries.
4. **Stored data encoded twice (9.3% / 11.3%).** `finalise_write` (src/database/shard.cc:98-115) parses the data
   that the prepare just built, sets the version, then serializes and zstd-compresses it again for every
   document (`Data::set_obj` and `compress_record`, src/database/data.cc:142-146). The fix: give the version a
   fixed position in the data header so it is patched in place, and compress once.
5. **A commit per request (5.2% / 13.7% with syncs; 4.4% / 12.6% without).** `restore_database_view` always
   commits on exit (src/server/search_views.cc:1804), and strata's `commit()` flushes a segment each time, so
   200 segments on C-logs and 50 on C-wiki, and merges (6.5% / 6.4%) follow. Throughput does not rise with 10x
   fewer commits, so this is not the cap today. Once items 1-4 are fixed, it would be: in strata, it is C-wiki's
   largest stage (12.6%). The fix: a bulk `RESTORE` makes its writes durable through the log at the request's
   ack level and leaves visibility to the group's refresh and the debounced autocommit (`schedule_autocommit`,
   shard.cc:1414). The final `?commit` and `/:commit` still give the harness its searchable point.
6. **The reactors' lag probe (about 1.8% / 2.7%).** `reactor::LagProbe` re-arms a 1 ms timer on every reactor
   while busy (reactor's reactor_lag.h:105). The fix: sample lag at a coarser interval under load.

Syncs are not a finding: 5.9-9.0 per request, all `fsync` or `F_BARRIERFSYNC`, with 0.2-0.4 s total in syncs, at
most 1.1% of busy samples.

## Next

1. Fix the interposer's image lookup by taking the `MH_EXECUTE` image from `_dyld_image_count()` rather than
   image 0, then rerun the two count jobs for the allocation table by site.
2. Fill "The engine alone" from job 261208-182859-7ff98d: engine CPU-s per 1,000 documents in bulk and in churn,
   and S over the engine.
3. Measure the serial chain's occupancy directly (timestamps of turn taken and released per slice) instead of
   estimating it from samples.
