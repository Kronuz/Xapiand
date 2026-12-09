# speed-floor: journal

State: waiting on job 261208-182859-7ff98d (engine alone, the profile's last row); profile written in docs/perf/indexing-profile.md
Quest: .campaign/xapiand/quests/speed-floor.md (the lead's; never edit it)

## Doing

Indexing profile (lead's row 2026-12-08: why S's bulk indexing trails Quickwit; measurements only, no product
code). Tools: `harness/closing_profile.py` (load through the closing harness's `load_index`, per-thread CPU and run
state by libproc every 10 ms, request latencies, `sample` run, `split` of a sample by stage),
`harness/bench/count_interpose.c` (allocations by site, every data sync with time and site, write bytes),
`harness/bench/engine_only.sh` (prospect_engine from S's deps on the same C-wiki documents). Output:
`<scratch>/indexing-profile/`. Result goes to `docs/perf/indexing-profile.md`.
Done: strict rows logs 261208-161730-90bca5, wiki 261208-161733-f10a3d; counts 261208-161736-b05273,
261208-161739-213a7d; smoke 2 261208-161727-fb167e. Engine build 261208-161342-479f5a failed configuring:
compressors (COMPRESSORS_ZSTD_PINNED) fetches zstd, which FETCHCONTENT_FULLY_DISCONNECTED skips, so
`zstd::libzstd` was missing (engine/configure.log); the job hid it by sending configure output to a file. Resubmitted
as one --fresh job, build under --build with S's system zstd (-DZSTD_LIBRARY/-DZSTD_INCLUDE_DIR, as Xapiand's top
level sets) and the run strict: 261208-182859-7ff98d.
Result: the per-request commit is 5.2% (logs) / 13.7% (wiki) of busy CPU with its syncs, and 10x fewer commits
(4x10000) gives 0.87x / 0.95x the throughput: not the cap. Xapiand's layer is 72% / 57% of busy CPU
(Schema::index 45% / 33%); a shard's serial chain (turn-held prepare + JC apply + commit) is ~76-80% occupied.
Allocation sites unattributed (interposer took image 0, the dylib itself, on macOS 15): fix in Next.
Next: (1) count_interpose: find the MH_EXECUTE image instead of image 0, rerun the two count jobs for sites;
(2) fill "The engine alone" from 7ff98d; (3) direct turn-occupancy timestamps for the serial chain.
Code read so far: every RESTORE ends in `DocIndexer::commit()` (src/server/search_views.cc:1798), which runs strata
`refresh()` and `commit()` per request (src/engine/strata/shard.cc:324-340): a segment and a durable commit per
1,000-document request.

### Dry run (done)

Dry run on macOS (lead's step, not the gate): S = this branch's code (master f43317ee5 plus campaign
commits) against X = v1.0.0-alpha.11 (Xapiand:cfc2a5b80), through the closing harness pinned at
Xapiand:ec4e6d937 (`--ref CH`), driven by `harness/closing_floor.py`. Scratch:
`~/code/Kronuz/Xapiand/.scratch/xapiand/speed-floor/` (build-S, build-X, data, smoke, dry).

Jobs: X build 261208-130549-06e894 (done, 1.0.0-alpha.11); S build 261208-130551-f9771e (done);
prepare 261208-130552-edc7fa (done: C-wiki 50,000 docs / 160 queries, C-logs 200,000 / 230).
Smoke 1 261208-130600-1a134e failed: every sort query answered 500 on X ("STR is not iterable":
alpha.11 takes only `{"field": {"_order": "desc"}}`), so D8 stopped; its strict rounds were skipped.
Fixed in the driver (Xapiand:7aee6b6ba). Smoke 2 261208-135912-4582dc failed on D8: 14 of 40 C-wiki
phrase queries count more on X than on S (S 1 vs X 12 for "interest only"; grep of the sample: 1
document; "bmw engines" S 0, X 2, grep 0; "binghamton new york" S 5, X 7, grep 5), so S is the
literal phrase and X over-matches. The check now writes the agreed set (`<corpus>.kept.jsonl`) and
the rounds time it (Xapiand:bef4e246d); its strict rounds were skipped. Smoke 3
261208-140512-f4f34e passed (kept: C-wiki 146 of 160, C-logs 230 of 230; logs order diffs are
meaningless, its ids are generated per system); strict rounds, one per
job: logs r1-r5 853da0 8ad9e7 7c9acd dde687 e9d382; wiki r1-r5 9cfbc6 00593d 14e236 35ef41 2fde53.

Smoke 2's wiki numbers (light, runs 1; not a result): S 3,483 docs/s vs X 230 (15x); peak RSS S
543 MiB vs X 438; disk S 182 MiB vs X 359; S faster on every text class at p50.

Smoke 1's logs numbers (light, shared host, runs 2; not a result): S 4,053 docs/s vs X 1,560;
peak RSS S 425 MiB vs X 334; disk S 212 MiB vs X 277; S slower on most query classes, and S's
per-class p99 sits near 125-135 ms even where p50 is 5 ms (client floor p99 5.8 ms vs X 0.7):
a periodic stall to look at under strict.

Profiles queued after the rounds: RSS composition (vmmap every 2 s, both arms, C-logs)
261208-140948-58613f; S `sample` on C-logs term/range queries 261208-140950-c97d4a; S `sample` on
C-wiki phrase/and queries 261208-140953-33b651 (out: `<scratch>/profile`).

## Next

1. Lead: decide the memory metric for A3 on macOS (RSS counts freed-but-resident malloc pages for both
   arms; physical footprint or Linux cgroup `memory.peak` measure the axis without it).
2. Performance work before the gate (not this quest's file set): the count path's per-match scoring and
   range decode, S's transient load-time footprint, the per-request unpacker buffer (suspects in
   docs/perf/speed-floor.md).
3. Gate run at the release candidate: same driver, macOS and a Linux VM, `exclusive` where a range
   straddles.

## Blocked on

Nothing.

## Evidence

Dry run only; no criterion is proved by it (the gate run is at the release candidate, after cluster).

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |

## Result

docs/perf/speed-floor.md (Xapiand:8ee236019 = master's src/ against v1.0.0-alpha.11 cfc2a5b80, macOS,
C-wiki 50k and C-logs 200k, five strict rounds each). Indexing 3.79x (wiki) and 2.75x (logs) X: meets.
Index bytes 0.51 and 0.75 of X: meets. Peak RSS 1.37x and 1.26x X: misses. Query mix p50 0.76 and 0.80,
p99 0.68 and 0.82 (straddle); classes missing in every round: C-logs range/term_range counts (1.11-1.63x
slower), term_range search p50 1.63x; C-wiki and p50 0.93-1.06, phrase/search p99 1.05. Suspects with
sample counts: src/engine/strata/search.cc:714-715 (count scores every match, 28% of scan samples),
src/multivalue/range.cc:397-418 (value-list decode per candidate, 52%), per-request unpacker free
(src/server/search_views.h:166, 20% of busy samples on sub-ms queries), S's load-time peak footprint
149.5 MB vs X 79.9 MB (site not yet attributed). D8: S matches literal phrases, X over-matches 14 of 40.

Jobs examined that failed: smoke 1 261208-130600-1a134e (X 500 on sort bodies), smoke 2
261208-135912-4582dc (D8 stop on phrases); their strict rounds were skipped (130605-c7949f to
130614-092576, 135914-563d91 to 135936-73ac5d).

## Messages

- msg-1 (lead: A3's metric ruled, dry run accepted, gate after the release candidate): taken; nothing to change in
  the dry run's files. The gate run waits as ruled; this session is the indexing profile the lead added.

## Rulings I made

- Indexing profile: S is master's code (src/ unchanged from Xapiand:8ee236019, whose Release build the dry run
  made, so the jobs reuse `build-S`). Machine work is jobs only: strict for timings and `sample`, light for counts.
- No root on this host (sudo asks a password), so syncs are counted by an interposed `fsync`/`fcntl`
  (DYLD_INSERT_LIBRARIES), not dtruss or fs_usage; the same library counts allocations by call site (Instruments'
  xctrace is not installed).

- The closing harness is not on master (it is on `quest/xapiand/closing-benchmark`, Xapiand:ec4e6d937,
  blocked until after the release). Rather than copy `systems.py`, `loadtest.py` and `harness/closing/`
  (outside this quest's file set), the jobs check it out pinned with `--ref CH=ec4e6d937` and the
  driver (`harness/closing_floor.py`, in the file set) calls its tools. If the gate run wants the
  harness on master, that is the closing-benchmark quest's landing, the lead's call.
- X runs with `--solo` through a wrapper (single node, no discovery or replication ports), since S
  is single-node and the host runs other Xapiand instances; the harness passes the same options
  otherwise (`--processors 4 --shards 1`, 4 bulk clients of 1,000 documents).
- D198's "p50 and p99 on the query mix": `loadtest.py` reports p50/p99 per query class and command
  (not over the whole mix), so the table gives every class and the geometric mean of the per-class
  S/X ratios as the mix figure; each class's verdict is shown, a class that misses is a miss.
- Peak RSS is `loadtest.py`'s: the process group's RSS sampled every 250 ms over the load to
  searchable (no cgroup on macOS). Index bytes: `du`-style allocated bytes after the load settles.
- No `exclusive` run: classes that miss in every strict round and the RSS miss decide the dry run;
  an exclusive interval would only move the straddling mix figures.
- The D8 check records its stop flag instead of failing the job and the rounds time the agreed set:
  the phrase disagreement is X over-matching, and the dry run's purpose is S's standing.
- Slice: C-wiki first 50,000 articles (T1, text queries T4a), C-logs first 200,000 lines (T2, range,
  sort and aggregation queries T4b); 5 rounds, odd rounds S first.
