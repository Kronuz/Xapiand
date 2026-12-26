# indexing-allocations: journal

State: blocked on lead: build-test 261225-192742-128511's known flake (Blocked on); every other job of the 2-shard seal round passed at Xapiand:70923f3aa
Quest: .campaign/xapiand/quests/indexing-allocations.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Converge round (the lead's 2026-12-25 converge ruling; reviews/indexing-allocations-architecture.md sections 2-4):
  merged origin/master at Xapiand:765d7ca33 (campaign files only). CI: harness/async_allowlist.tsv classifies the
  Region's four lock sections (one row, count 4) and :5's lock_shard count is 24 (Xapiand:bf29849bd; async_check
  --strict locally: 0 unclassified). D3.3's guard (Xapiand:a9e1c7603): each pended document sealed beside
  region->seal() in Debug; engine::Document's field/clear and StrataDocument's add_term, add_posting, set_key,
  add_value, set_data, clear, stamp, unserialize_from assert it. Mutants on it: guard-finalise-on-doc
  (Xapiand:8bce09e6b, b9ed5cc08's write-back) and guard-b2-placed-record (Xapiand:81064e577, `stage_blobs` setting
  the placed record on the document), refs/heads/mutant/indexing-allocations/. The A3 proof as a pass/fail test,
  tests/test_indexing_restructure_a3.py (Xapiand:0dff4cd42). S7 is out of the quest (hunt row): not started.

- Converge round, the surviving guard mutant (a1e606): root-caused (Rulings), no seal change. Merged origin/master at
  Xapiand:6fad13df5 (docs/dev/explore and campaign files; no src, tests, CMake or harness file since 122c88325). New
  mutant guard-finalise-in-encode (Xapiand:ba61647a3, refs/heads/mutant/indexing-allocations/: the slice's encode chore
  writes finalise's record back, src/database/shard.cc:1845). Docs: design D3.3's finalise row names both sites, L1.5
  item 5 the document seal, S3's row the two finalise mutants; perf doc, "A3's proof at the head".

- Converge round, the second survival (95e2b5): case 1, no seal test reached `finish`'s finalise. Probe
  261225-192308-5c045d (Xapiand:81609770a, new checks in seal_run: shards placed, serial writes) printed
  "region_seal_two: 1 shards placed of 2 ... 0 on the serial path": every 2-shard seal run (two_shards and the
  blob run's second) indexed into one shard. Cause: seal_run passed `number_of_shards` at the top of the create's
  request (tests/test_indexing_restructure_region.cc:603-605), and the resolver reads a request body's `_settings`
  only (src/index_resolver_lru.cc:529-543 `request_settings`, called at :617 and :633), so the index got the node's
  `--shards 1`. Identical 8791 counts: the same stream on the same one-shard path. Fix (Xapiand:70923f3aa): the
  settings under `_settings`; seal_run checks `endpoints_of(index).size() == shards` and
  `stats.serial_after_join == (shards > 1 ? issued ids : 0)` (Xapiand:81609770a), so a run that misses its path
  fails. Sweep (class: "a seal run reaches the path its shard count names"): the only resolve in tests passing
  settings is :142's; the blob seal's 2-shard run had the same miss and is fixed by the same line. Trace of the
  2-shard path once placed: apply_range splits at each new numeric id (handler.cc:3612-3624) -> apply_serial (:3337)
  -> apply (:3318) -> DatabaseHandler::replace_document_term (:2188, `new_id_shard`) -> Shard::replace_document_term
  (shard.cc:2165) -> do_replace_term (:1311, `deferred` null, so `args.finalise` set at :1342; `issue_id` sets
  `args.record` raw at :473-500) -> write_document (:1228) -> strata Shard::prepare (strata/shard.cc:1189) ->
  prepare_write's replace_key (:999) -> `finish` (:648-656), where finalise_write returns a record for a raw main
  locator (shard.cc:297-334): the mutant's line runs on the sealed native. Mutants rebuilt on the head:
  guard-finalise-on-doc-3 (Xapiand:0d0456579), guard-finalise-in-encode-2 (Xapiand:66d9a1ec6).

## Next

1. The lead's call on build-test's flake (Blocked on); with build-test passed: State "ready for review at <head>".

## Blocked on

- Lead: build-test 261225-192742-128511 at Xapiand:4e1eeffb5 failed only cluster_parity_delete_down with
  FileNotFoundError on node3/x5, the symptom hunt.md:790 records on main (2026-12-25, duplicate-boot-clock 887dc7).
  This round changes only tests/test_indexing_restructure_region.cc. Options: (a) `campaign verify
  indexing-allocations --force` at the head (recommended: one rerun, the flake is about 4 in the logs since 12-14);
  (b) a job at main's commit to show it there first. I queued neither.

## Decisions

- Lead, 2026-12-24 (design check c2479a501): S3 is not closed and none of its rows moves to a later stage. Finish
  it: B2 (take `region` before `objs`, with a fails-without ASan test of a Chores seam that throws before running
  `fn` with writes pending, at a mutant keeping the old order and at the fix); the regions' peak test, its bound
  counting the D3.3 interim's uncharged record copies from `finalise_write` and `place_stored` (N24), stated in the
  design's interim paragraph too; the charge's identity at each swap and the count cell (the round-3 ruling's own
  test); N17's `Admitted::fail` charging `error_bytes`; the move's no-allocation count. S5's Steps row takes the
  strata DocField/DocValue 6.0, A3's C-logs margin depending on it (N22).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A3 | not yet: A3's counting job runs at the landed head (design, "Proof of A3": three loads, the median, peak RSS beside master's). At Xapiand:1c0fcfde9 (S5's names and values; journal e50349d85), all pending: 261225-040128-d6d43e (counted test at the S5 bound, 65.06 / 66.19 and 53.23 / 54.43; local 64.08 / 65.21 and 52.22 / 53.42), 261225-040145-8e12ca (the same `--fails-without` at the mutant mutant/indexing-allocations/s5-pmr, Xapiand:105cd8622: S5's four sources and its resource test reverted, the bound kept), 261225-040146-a49f2d (test_engine_document's `test_names_and_values_in_the_resource`, engine_fields, engine_strata, memory_floor, turn), 261225-040128-fa85dc (identity harness, both corpora), 261225-040128-a8343a (region test, Release), 261225-040129-266392 (counted and region, ASSERTS=ON), 261225-040129-91cce0 (region test under ASan), 261225-040130-85f0ff (Debug: scripted prepares with scratch guards), 261225-040155-99625d (server count by layer, counts_all.sh), 261225-040157-385157 (build-test, `campaign verify`). TSan: S5's piece adds no concurrency (strings inside one document's resource). S3's mutants at refs/scratch/indexing-allocations/ (8b42aa, 5cbe16, 457731, c84b78) and S2's (33a0c8) hold: S5 changes none of the code they revert |
| A3, S5a (strata b0d2321f, prospect 0113374; D4's Xapiand half; Xapiand:661c87eb5) | passed: 261225-123659-fe4341 (refill: 12 allocations at the first entry, 0 over the 63 after; log form equals fill; Release), 261225-123703-6d3260 (mutant s5-jc-copy, Xapiand:2fc4711af: FAIL, 15.6 per document), 261225-123705-3e875c (ASan clean), 261225-123709-52dbb6 (mutant s5-moving-positions, Xapiand:326daa0ec: ASan heap-use-after-free), 261225-123723-3c1ccd (turn, log-full-turn, journal replay, group digests, identity harness: logs and wiki inputs unchanged). Measurement 261225-123724-0d4eba against 261225-044832-8d1ff0: logs 174.25 to 95.83 allocations per document, wiki 336.63 to 124.95 (docs/perf/indexing-allocations.md, "S5: the pin bump") |
| A3, S5b (D3.3, L1.5's seal, N20, N21; Xapiand:096faf984) | pending: 261225-132951-6c81eb (Release: engine, group, turn, replay tests, counted prepare/take at the bound, identity harness), 261225-132953-2b69da (Release region tests: no growth after a swap, peak at 2 x generation), 261225-132955-b481d2 (Debug, the seal's assert), 261225-132957-cc4939 (ASan), 261225-133007-18204b (`--fails-without` at mutant/indexing-allocations/s5b-shards-slot, Xapiand:272de93b6: the shards slot written on the pended document), 261225-133013-5b47bc (`--fails-without` at s5b-finalise-on-doc, Xapiand:b9ed5cc08: finalise's record set on the document, Debug), verify build-test 261225-133029-456278. Measurement 261225-133022-518999 (counts by layer, beside 261225-123724-0d4eba). Probes 261225-124903-84c92f (full Debug build: 641 of 643 targets, the one error mine), 261225-132645-b873a3 (seal runs pass: 120 issued ids each, growth 0) |
| A3, fix round (B1 part one: msgpack c3a7b36; B2: test_seal_stored_blobs; Xapiand:9d6194fcc) | passed, all 8 (count 561b50: logs 47.72, wiki 94.44 per document): probe 261225-135216-eb299e (full Release test build at the pin, keep going; the blob and one-shard seal runs). Each waits on the probe (`--after`): 261225-135425-be1e6c (Release region tests, the blob seal on 1 and 2 shards included), 261225-135430-24eace (`--fails-without` at mutant b2-blobs-heap, Xapiand:35ab8c11a: test_seal_stored_blobs must FAIL its count of blob documents pended in the region), 261225-135455-34f2bf (Debug: the seal's assert, region tests, engine_strata, group_prepare, apply), 261225-135457-8a8fa7 (ASan: apply over the log form, engine_strata, group_prepare, region tests), 261225-135500-6a1b2c (Release: engine, group, turn, replay tests with their digests, the counted prepare/take cells, the identity harness), verify build-test 261225-135511-e77bbc. Measurement 261225-135502-561b50 (counts_all.sh, as 261225-123724-0d4eba ran it; beside it and the base 261223-114700-822810). The S5b row's jobs still queued run at Xapiand:59d2f6a69, before the merge and the pin: their results no longer count at the head |
| A3, S6 pin bump (prospect 00012a9; Xapiand:7e7eb1639) | pending: probe 261225-155755-e9435e (passed: the slot's .deps at prospect 00012a9). After it: 261225-155815-d29f39 (Release: engine, group, turn, replay tests with their digests, the counted cells, the identity harness; 6a1b2c's command), 261225-155817-565371 (ASan: 8a8fa7's command), verify build-test 261225-155912-2dbf0e. Measurement 261225-155811-b99835 (counts_all.sh as 561b50, $JOB_REF_CH at Xapiand:ec4e6d937; out counts-s6) |
| A3, converge round (Xapiand:122c88325: the A3 proof, the Debug seal guard, the allowlist) | passed: 261225-163659-fa7a05 (the A3 proof: logs median 47.56, bar 59.0; wiki 83.57, bar 91.1; RSS within master's plus the bound; docs/perf/indexing-allocations.md), 261225-163825-10dfbf (its `--fails-without` at mutant a3-without-pins, Xapiand:803808752: FAIL, 90.77 / 125.18), both after 261225-163639-7d35bd; 261225-163724-fa9cde (Debug: the seal runs with the guard, engine_strata, group_prepare, apply), 261225-163737-fe8a45 (`--fails-without` at guard-b2-placed-record, Xapiand:81064e577: aborted), 261225-163740-2577bf (ASan), 261225-163744-bdf40a (Release tests, digests, counted cells, identity harness), verify build-test 261225-163747-6f7dc1. Survived, not evidence: 261225-163730-a1e606 (guard-finalise-on-doc under test_seal_one_shard, whose slice path never reaches the mutant's line; Rulings). Cancelled by the tool, not me: 261225-163703-94d80e |
| A3, the guard's finalise mutants (head Xapiand:6fad13df5, code as 122c88325) | pending: 261225-191201-95e2b5 (`--fails-without` at guard-finalise-on-doc, Xapiand:8bce09e6b, under test_seal_two_shards: the serial path's `finish`; Debug must abort), 261225-191204-f4fbf0 (`--fails-without` at guard-finalise-in-encode, Xapiand:ba61647a3, under test_seal_one_shard: the slice's encode chore; Debug must abort) |
| A3, the seal runs on their shard counts (Xapiand:70923f3aa) | passed: 261225-192720-532263 (`--fails-without` at guard-finalise-on-doc-3, Xapiand:0d0456579, under test_seal_two_shards, now on two shards: aborted, exit 134, `writable()` at set_data), 261225-192725-310a2a (`--fails-without` at guard-finalise-in-encode-2, Xapiand:66d9a1ec6, under test_seal_one_shard: aborted, exit 134). 261225-192730-254f0e (Debug guard run, fa9cde's command: region_seal_two and region_seal_blobs_two "2 shards placed of 2 ... 120 on the serial path", 60017 checks), 261225-192733-a8587a (ASan, 2577bf's: the same lines, clean), verify build-test 261225-192742-128511 (6f7dc1's): failed, 295 of 296, cluster_parity_delete_down alone (FileNotFoundError on node3/x5), hunt.md:790's flake on main, nothing in this quest's change (a region test's settings). Probe 261225-192308-5c045d (failed as it should: "1 shards placed of 2, 0 on the serial path"). Superseded, not evidence: 261225-191201-95e2b5 (survived: one shard), mutant guard-finalise-on-doc-2 (Xapiand:8667b5c22, before the settings fix, never run) |
| S1 design, B1 (msgpack:4da816d; design at Xapiand:e77070809) | landed as msgpack-map-pool (msgpack:c3a7b36); its row's jobs: 261224-194342-a548d2, 261224-194344-8604d6, 261224-194345-453015, 261224-194346-bec0e6, 261224-162908-08eab6 |
Probes at Xapiand:f26cd00ee (the ruled count's commit): 261224-115641-14e836 (counted, Release), 261224-115642-3f6a4a, 261224-115644-b49fc9 (superseded by the rows above; not cancelled, the lead's rule).

Other jobs: 261225-134643-85da6f (probe at Xapiand:43078e009) was cancelled by the tool when the head moved to the
test commit; I ran no cancel. S2's (2dc1e3, f350c0, 66af43, c3eca3, 940a1b, b9a1cb) are explained in
indexing-allocations-history.md; 261224-120238-0007e8 (build-test at Xapiand:c359e8ba6) failed to compile
tests/test_engine_document.cc:199, fixed at Xapiand:de12a2285. Probes: 261224-071315-38c367 (server count at the
parent: 250.53 / 394.97), 261224-075321-832763 (server count at S2). ASan+UBSan and TSan: CI on the pushed head.

## Result

Design step: docs/design/indexing-allocations.md, revision 3 (Limits' class table and one charging rule; revision 1:
D1-D5, L1-L5, Limits, steps S0-S6 at 282.0 / 418.0,
233.0 / 377.9, 202.7 / 356.2, 146.3 / 303.5, unchanged, 77.3 / 171.9, 54.6 / 82.8 per C-logs document / C-wiki
article; the remainder; Decisions; Revision 1); no code.

## Rulings I made

- Converge, the second survival: ruling (a) of the first survival named the right site but rested on a 2-shard run
  that never had two shards; corrected by Xapiand:70923f3aa, the guard unchanged (it aborts at set_data once the
  path runs: f4fbf0's "Assertion failed: (writable()), function set_data, document.cc, line 516"). msg-2 (the
  full-build caller list): its probe 84c92f is in the S5b row; nothing more to do.

- Converge, the surviving mutant guard-finalise-on-doc (job 261225-163730-a1e606): the job's run never executes the
  mutant's line; the seal is right. Not the lead's suspicion: take seals the region and each pended document
  (handler.cc:3649-3656) before `apply_range` runs (:3664), so every apply write follows the seal. `finish`
  (strata/shard.cc:651-656) runs finalise only when `args.finalise` is set. On the group's slice path (restore_slice's
  prepare, src/database/shard.cc:1789, `deferred` set) `do_replace_term` leaves it unset (:1341-1346) and the encode
  chore finalises into `prepared.record` (:1842-1846). test_seal_one_shard sends every pended write through the slice
  (one shard: new numeric ids placed {0, 1, floor} and replaces by `shard_did`, handler.cc:3466-3473), so the mutant
  is dead code there (8791 checks, no abort). Ruled (a) with no seal change: the write-back is a D3.3 violation on a
  pended document wherever it runs, and the guard asserts it on every path that reaches it. Not (b): `finish` runs
  after the swap, never before `pend`; the inline path's documents (`prepare_inline`, handler.cc:3962) are not
  pended, so D3.3 does not cover them. Evidence: the same mutant under test_seal_two_shards, whose new numeric ids
  take the serial path (`apply_serial`, :3620; `replace_document_term`, no `deferred`, finalise in `finish`), must
  abort; the slice's site gets its own mutant, guard-finalise-in-encode, under test_seal_one_shard.
- Converge: no rerun of the Debug guard run, ASan, the Release tests or the suite (fa9cde, 2577bf, bdf40a, 6f7dc1):
  the head's code is 122c88325's (`git diff 122c88325 HEAD -- src tests CMakeLists.txt harness` is empty).

- Converge, the A3 fails-without: the tool refuses a fails-without at 59d2f6a69 itself (the script is not there; job
  94d80e cancelled, "its test changed"), so the mutant is the head with 59d2f6a69's CMakeLists.txt (msgpack 1e9aaaf,
  prospect 0113374; `git diff 59d2f6a69 mutant -- CMakeLists.txt` is empty). Its Release server differs from
  59d2f6a69's by master's merges and the B2 test only.

- Converge, the A3 proof: per corpus each load is closing_profile's (a plain server, then one under count_interpose),
  so three loads give three counts and three uninstrumented RSS peaks; master gets three plain loads. RSS is sampled
  with ps every 0.2 s (rss_load.sh's way): /usr/bin/time is a SIP binary, so DYLD_INSERT_LIBRARIES would not reach the
  counted server through it. The bound's R is four times the largest 1,000-document request (logs 136,545 bytes, wiki
  1,426,365), one open indexer per sender: 70 MiB on C-logs, 109 MiB on C-wiki. The regions' peak row stays the region
  tests' (the server does not expose region stats). The merges' row is sites_all.py's "merge (background)" layer.
- Converge, the guard: move assignment is not asserted (containers move pended documents; a move carries the seal with
  the native), and copies start unsealed (`clone_into`, `logged`).

- Fix round, B2's mutant: the regression D3.3 forbids at this site (`stage_blobs` setting the placed record on the
  pended document) cannot grow a region: the placed record is shorter than the staged one (the blob's bytes leave
  it), so the string's assign keeps its capacity. The test's growth check stays (any write that allocates), and the
  mutant is the blob skipping the region: objects with `_data` prepared on the heap, which the test's count of blob
  documents pended in the region (at each swap, more than half the writes) fails.
- Fix round: the blob seal test runs on one shard and on two, every object (replaces too) with a stored blob of 13 to
  312 bytes; it reads each back through `dump_document` (the volume read) and its record's locator (placed, volume
  >= 1, no bytes left).
- Revision 4: the group-less write applies from its log form (not a heap copy): one apply input for both paths; it
  runs only on pools without the server's groups (manager.cc:551), so A3's load never takes it.
- Revision 4: `DB_SLOT_SHARDS` leaves the document (a placement argument), since its only reader is shard.cc:1216 and
  finalise clears it; the version-slot clears (:1189, :1234) go, since the stamp writes the slot.
- Revision 4: N18 by a move assignment that destroys and move-constructs in place (covers :3415 too), not by
  constructing `SliceWrite` in place only.

- Revision 3: the term stays a `std::string` in the `Admitted` (charged by `pend` on both paths, today's charge)
  rather than moving into the region: no tuple type change, and the region path keeps :3509's charge.
- Revision 3: `changed` (a schema the prepare left) and a failed object's exception get charges: a zone chunk, and
  a fixed `ERROR_HELD` of 1 KiB; revision 4 replaces it with the measured `error_bytes` (N17).
- Revision 3: apply-time document changes go into the command's log form, not the region (seal at swap). F1's final
  version patch (S0) is not checked against this; S3 verifies it at indexing-throughput's landed code.

- The layer table uses job 261223-142415-3b03b8 (every site) beside the base run 261223-114700-822810 (top 60);
  merges are counted in A3 as written, raised as Q3.
- Revision 1: S0 is counted by its attributable rows (finalise_write's tree and record rows, leadership: -24.3 / -20.5),
  not by F1's own -28 / -22, so no later step counts them again. A step's counted bound is the parent head's measured
  count minus the step's rows less one per document, written by the step's first commit (N3, N4).
- Revision 1: the prepared document is built in thread scratch and copied once (pmr's allocator-extended copy) into
  the region, so the region holds no growth garbage and `pend`'s charge keeps master's meaning (B1, N6).
- Revision 1: C-logs lands at about 55 against 59.0, a thin margin; reserves named (asio post 4.6, take's frames 3.8,
  merge_plan hash 3.3).
