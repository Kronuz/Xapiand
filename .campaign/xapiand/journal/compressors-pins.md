# compressors-pins: journal

State: waiting on jobs 261207-145556-283bc3 261207-145558-886b24 261207-145612-f920a9
Quest: .campaign/xapiand/quests/compressors-pins.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

All rounds code-complete at compressors:8ff5b78 (pushed). Waiting on final A1/A2 jobs, suite,
the round-2 fails-without (each pinned test run alone), and CI at 8ff5b78.

## Next

1. When 283bc3, 886b24, f920a9 pass and CI is green at 8ff5b78: paste `campaign brief`'s table,
   add the CI run id to A3, set State ready for review. The lead launches the correctness review.

## Blocked on

Lead (outside the file set, recommendations):
- compressor_lz4.h/.cc call LZ4_resetStream, deprecated in LZ4 1.11 (warnings in every consumer
  TU; Homebrew's system lz4 is already 1.11 so main warns today). Fix: LZ4_initStream(s,
  sizeof(*s)), same behavior. Needs compressor_lz4.{h,cc} in a file set.
- AGENTS.md still names v1.10.0/v1.5.7 and CHANGELOG.md has no entry for the pin move; both are
  outside the file set.
- For one-zstd: Xapiand FetchContent_Declare(lz4 v1.8.1, SOURCE_SUBDIR do-not-configure) after
  compressors and builds lz4/lib/*.c into LZ4_OBJ. With COMPRESSORS_LZ4_PINNED on, compressors'
  declaration wins (first one), so Xapiand's lz4_SOURCE_DIR becomes 1.11.1 and LZ4_OBJ duplicates
  lz4_static's symbols; if Xapiand's declaration ever comes first, compressors now stops the
  configure (pinned 1.11.1, found 1.8.1). Xapiand's include_directories(ZSTD_INCLUDE_DIR) also
  puts the system zstd.h ahead for Xapiand's own TUs.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261207-145556-283bc3 (A1+A2 at 8ff5b78, queued); fails-without 261207-145612-f920a9 at mutant 02968cba (refs/mutants/compressors-pins-a1-r2, fix reverted at the new pins; queued). Earlier at 2796cba: 261207-134503-eb22d5 passed; 261207-134507-991dd1 log: cache config "found system zstd (.../decoy/libzstd.a)", links 'lz4::lz4;zstd::libzstd'; both overrides miss the pin error; targets alone links 'lz4::lz4;zstd::libzstd' (the tool rejects it for the fixture's Not Run line, hence f920a9). Suite 261207-145558-886b24 (queued); 261207-134511-34f473 passed at 2796cba. |
| A2 | 261207-145556-283bc3 (queued): compressors_frames (system zstd 1.5.7, lz4 1.11 decode test/frames) and compressors_pinned (new pins decode them, then golden); same passed at 2796cba (eb22d5) and on CI run 47926499699 (all platforms incl. Linux). |
| A3 | CI run 47926499699 green at 2796cba: compressors_pinned and compressors_pinned_targets passed (golden.txt matched) on macos-arm64, macos-x86_64, linux-x86_64-gcc, linux-x86_64-clang, linux-arm64-gcc, freebsd-x86_64, asan-ubsan, tsan. Changed bytes: zstd none at any level; LZ4 6/14 (stream and block of records16k, records4k, text4k), list in docs/pins.md. CI at 8ff5b78 pending. |
| A4 | Five interleaved strict A/B rounds (one job each, old and new back to back, order alternating): 261207-135712-1823dc, 135713-1dd0ee, 135715-8dfb3f, 135717-9e97b3, 135719-271bc6; table in docs/pins.md. Single runs examined: facc47 (old), 659ee0 (new), cdcdcf (old), 97970e (new). |
| A5 | [artifact] LICENSE third-party notices name Zstandard v1.6.0 (916e8e70b333) and LZ4 v1.11.1 (aa4647fad575) with their licenses (compressors:6adb7f5). |

Other jobs: 261207-124857-0015df and 261207-125832-63ca56 failed by design (bootstrap writers).
Lead's A4 message (old against new single runs inconclusive): answered by the five rounds above.

## Result

compressors:8ff5b78. The pins hold against a consumer's cache entries, found package, own
targets, include path and FetchContent overrides (A1); old frames decode (A2); zstd 1.6.0 writes
the same bytes as 1.5.7 at every level, LZ4 1.11.1 changes 6 of 14 fixed-input frames (A3);
on strata's shapes (8 MiB corpus, 5 interleaved rounds) LZ4 4 KiB block decompression is 19.5%
faster (outside noise), compression +15.8% (inside noise; the single-run 30% loss did not
reproduce), ratio +0.2%; zstd ratios identical, speeds within noise except level 20
decompression -15.6% (A4). docs/pins.md, docs/API.md. Early-landing increment: --upto 6dd92b4
(A1 at the old pins; jobs 0c7131, fb2865, 0de483, CI 47916824887 green).

## Rulings I made

- zstd v1.6.0 is an annotated tag: f51e6be603b4 (the quest's id) is the tag object; the commit it
  names is 916e8e70b33317d469a41ee837e47317807815c8 (`git ls-remote`: `v1.6.0^{}`; ZSTD_VERSION
  1.6.0, "updated changelog for v1.6.0", 2026-11-23). The pin is that commit. LZ4 v1.11.1 is a
  lightweight tag: aa4647fa is the commit (LZ4_VERSION 1.11.1, 2026-11-09).
- Class swept for A1 (a consumer's earlier state wins over the pin): pre-set ZSTD_/LZ4_ cache
  entries, a found package (zstd_FOUND), pre-defined zstd::libzstd / lz4::lz4 targets, a directory
  include path with another copy's headers, an earlier FetchContent declaration or
  FETCHCONTENT_SOURCE_DIR override. compressors now links the fetched static targets by name,
  puts their headers first (BEFORE PRIVATE), and checks the fetched header's version (pinned:
  FATAL_ERROR). Tests: compressors_pinned (cache + include path), compressors_pinned_targets
  (zstd_FOUND + targets + include path), compressors_pinned_{zstd,lz4}_override.
- Deflate is out of A2/A3: zlib is not pinned (system), so its bytes may differ by platform.
- The zstd levels covered are every level 1..22 plus -131072 (ZSTD_minCLevel), -5, -1; level 0
  is level 3. LZ4: acceleration 1 (the only one compressors exposes), stream and raw block.
- The bench lives in test/bench_codecs.cc: bench/ is outside the quest's file set.
