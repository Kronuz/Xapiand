# compressors-pins: journal

State: waiting on jobs 261207-155842-7de8cc 261207-155845-906392 261207-155849-b54008 261207-155852-e7a817 261207-155904-88897a 261207-155907-9ea169 261207-155911-eecb77 261207-155914-6e8ab4 261207-155918-8776dd
Quest: .campaign/xapiand/quests/compressors-pins.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Correctness review CHANGES (F1 blocking, N1): fixed at compressors:edf675b (pushed).
- F1 (class: a program links another copy of a pinned codec ahead of compressors; members zstd
  and lz4): compressor_zstd.cc / compressor_lz4.cc check once at startup, under the pin, that
  ZSTD_versionNumber() == ZSTD_VERSION_NUMBER (LZ4 the same) and abort naming both. Tests
  compressors_pinned_linked_zstd and _linked_lz4 (test/pinned linked-* modes: the pinned sources
  as a shared library, version function renamed away, other_version.c reports 10507 / 11000),
  each expecting the startup error; test_frames prints `FAIL runs <codec> N, not the pinned M`
  when nothing stops it. Job 261207-155842-7de8cc; fails-without 261207-155845-906392 at mutant
  9755b494 (refs/mutants/compressors-pins-f1, checks removed).
- N1: check_fixtures requires both named fixture files and a frame of every input per codec.
- N3: docs/API.md says the consumer-side include rule and that no check covers it.
- A1 fails-without at edf675b: 261207-155849-b54008 at mutant 0573c59a
  (refs/mutants/compressors-pins-a1-r3). Suite 261207-155852-e7a817.
- A4: five rounds at edf675b, chained after 7de8cc (155904-88897a .. 155918-8776dd), committed
  driver, --inputs.

## Next

1. When the jobs pass: re-summarize A4 from the edf675b rounds (test/bench_codecs_summary.py),
   update docs/pins.md if the numbers moved (docs only), update the Evidence rows, set State ready
   for review. msg: lead's F1 ruling and A4 "queue once" answered here.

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
| A1 | 261207-145556-283bc3, 261207-145558-886b24 passed at 8ff5b78; fails without: 261207-145612-f920a9 at mutant 02968cba (refs/mutants/compressors-pins-a1-r2): all four fail for the cause (cache: "found system zstd (.../decoy/libzstd.a)", links 'lz4::lz4;zstd::libzstd'; targets alone: links 'lz4::lz4;zstd::libzstd'; both overrides miss the pin error). |
| A2 | 261207-145556-283bc3, 261207-145558-886b24 passed at 8ff5b78 (compressors_frames: system zstd 1.5.7 / lz4 1.11 decode test/frames; compressors_pinned: the new pins decode them); Linux on `ci:linux-x86_64-gcc`, `ci:linux-arm64-gcc`. |
| A3 | `ci:macos-arm64`, `ci:macos-x86_64`, `ci:linux-x86_64-gcc`, `ci:linux-x86_64-clang`, `ci:linux-arm64-gcc`, `ci:freebsd-x86_64`, `ci:linux-asan-ubsan`, `ci:linux-tsan` (run 47939244505 at 8ff5b78; at 2796cba, run 47926499699, their logs show compressors_pinned and _targets passed, golden matched). Changed bytes: zstd none at any level; LZ4 6/14 (stream and block of records16k, records4k, text4k), listed in `docs/pins.md`. |
| A4 | Rerun at 8ff5b78 with --inputs: 261207-154659-64fd73, 154707-aea17c, 154715-5f3d3d, 154720-afee81, 154725-21e505 (queued). Results in `docs/pins.md` are from the same five-round protocol at 2796cba: 261207-135712-1823dc, 135713-1dd0ee, 135715-8dfb3f, 135717-9e97b3, 135719-271bc6. Single runs examined: facc47, 659ee0, cdcdcf, 97970e. |
| A5 | [artifact] `LICENSE`: third-party notices name Zstandard v1.6.0 (916e8e70b333) and LZ4 v1.11.1 (aa4647fad575) with their licenses. |

Other jobs: 261207-124857-0015df and 261207-125832-63ca56 failed by design (bootstrap writers). 261207-154610-382b46 .. 154636-9e1560 cancelled by me: their command passed $JOB_REF_OLD unexpanded; resubmitted under sh -c.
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

- Lead's F1 ruling put compressor_zstd.cc and compressor_lz4.cc in scope (outside the listed
  file set); only the startup checks were added there. The check is a static initializer, so it
  runs once per program that links the codec's object file.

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
