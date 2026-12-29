# speed-floor: journal

State: dry run 2 done, standing written (docs/perf/speed-floor.md); parked for the gate run at the release candidate
Quest: .campaign/xapiand/quests/speed-floor.md (the lead's; never edit it)

## Doing

Dry run 2 (2026-12-29, lead's assignment): S = this branch at the merged head (origin/master 1aeb91c06 merged at
Xapiand:8f491e031, driver Xapiand:b0df74f65) against X = v1.0.0-alpha.11 (build-X, Dec 8, unchanged), closing
harness pinned at Xapiand:ec4e6d937 (`--ref CH`). One strict round per corpus; not gate numbers.
Driver (Xapiand:b0df74f65): D243 peak memory, macOS `ri_lifetime_max_phys_footprint` (proc_pid_rusage V4) of the
server's process group at the end of the load, Linux the server's own cgroup `memory.peak` (default
`--launch-prefix 'systemd-run --user --scope --quiet'`, untested here: Linux is the gate's); peak RSS beside it
(macOS sampled 250 ms, Linux VmHWM). Each arm's run is asserted a row (all docs searchable, memory source, non-zero
readings, one server process). p50/p99 margin 1.0 (D235). Iteration under `quiet light` on the Dec 8 binaries
(logs, runs 0): X 113.5 MiB footprint / 328.7 RSS, S 149.7 / 459.7 (matches Dec 8's `footprint` 149.5).
Jobs: build 261229-125845-a503ce (done; S sha256 fd64630077e3, x86_64, prints 1.0.0-alpha.10; X dc1447f74b0b) ->
smoke 261229-125856-a5ea5d (done, light; kept wiki 146 of 160, stop True as on Dec 8; logs 230 of 230). Smoke's
footprint (light, not a result): wiki S 180.2 vs X 137.7 MiB, logs S 175.0 vs X 101.1; RSS S 405/409 vs X 493/303.
First rounds 261229-125858-f5610a / -125859-c451dd failed in 3 s on my submit (zsh did not split `set -- $c`,
`--limit` empty); resubmitted as strict rounds logs 261229-143741-feff4a, wiki 261229-143742-15a766.
Out: `<scratch>/smoke2`, `<scratch>/dry2`.

Stale items closed: 261208-182859-7ff98d (engine alone) dropped, no A1-A3 row reads it (they compare whole
servers); the count_interpose image fix not done, it decides nothing here (the footprint suspect was placed by A/B).

### Indexing profile (done, 2026-12-08)

docs/perf/indexing-profile.md: per-request commit 5.2% (logs) / 13.7% (wiki) of busy CPU; Xapiand's layer 72% / 57%
(Schema::index 45% / 33%); a shard's serial chain ~76-80% occupied. Jobs: 261208-161730-90bca5, -161733-f10a3d,
-161736-b05273, -161739-213a7d, -161727-fb167e.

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

1. Gate run at the release candidate: this driver, macOS and a local Linux VM (first Linux smoke asserts
   `memory_source` cgroup), five rounds per corpus, `exclusive` for C-wiki phrase and C-logs footprint.

## Hunt candidates (product fixes, outside this quest's files)

1. C-wiki peak footprint 1.25x X (dry run 2): +27 MiB after Xapiand:e5864abe0 (probe 0517e3); bisect between
   indexing-allocations S2-S5 (generation regions, document resource, strata b0d2321f / prospect 0113374 pins) and
   log-full-turn's checkpoint owing. Same range: C-wiki index bytes +14% and docs/s 1.15x.
2. S7's 8 MiB pressure point (~30 MiB per written shard, docs/perf/indexing-restructure.md): the named fix is a
   strata indexing budget that releases the write buffer without a device flush.
3. C-wiki phrase p50 1.34-1.36x X in one strict round (X read faster than in any earlier round): per-request
   medium-zone `madvise` on the request body's 64 KiB rapidjson chunk and the response MsgPack body
   (docs/perf/query-floor-wiki.md p8). Confirm at the gate's exclusive rounds first.

## Blocked on

Nothing.

## Evidence

Dry runs only; no criterion is proved by them (the gate run is at the release candidate). Dry run 2 (2026-12-29,
docs/perf/speed-floor.md "Standing at master"): rounds 261229-143741-feff4a (logs), 261229-143742-15a766 (wiki),
smoke 261229-125856-a5ea5d, build 261229-125845-a503ce. Probe 261229-152617-0517e3 (build 261229-152551-8e845b): C-wiki peak footprint, master 175.2 MiB vs
indexing-throughput's landing e5864abe0 148.2 (3 rounds each, disjoint).

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> (dry run 2: 4.64x / 4.24x X) |
| A2 | <no evidence yet> (dry run 2: mix meets; C-wiki phrase p50 1.34-1.36) |
| A3 | <no evidence yet> (dry run 2: footprint 1.25 wiki, 1.03 logs; bytes 0.585 / 0.759) |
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
- Dry run 2: X is dry run 1's alpha.11 binary (same sha256 dc1447f74b0b); S rebuilt at the merged head. One strict
  round per corpus as assigned; memory read in light jobs where it is the only axis (the A/B probe).
- D243 window: the footprint is the lifetime maximum at the point every document is searchable (the harness's
  Sampler.finish), matching Linux's cgroup `memory.peak` read at the same point; RSS is reported, not judged.
- The A/B's arms are both S (`--arms S` into separate outputs), so neither runs with X's `--solo` wrapper.
