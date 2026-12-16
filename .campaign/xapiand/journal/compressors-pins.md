# compressors-pins: journal

State: ready for review
Quest: .campaign/xapiand/quests/compressors-pins.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Nothing: ready for review. Lead confirms F1 by the jobs and lands.

## Next

1. Lead: `campaign accept compressors-pins correctness --confirm F1=...`, land.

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

At compressors:edf675b (head f753731 adds only docs/pins.md):

| Criterion | Evidence |
|---|---|
| A1 | 261207-155852-e7a817 (suite), 261207-155842-7de8cc (linked-copy tests); fails without: 261207-155845-906392 (startup checks removed, mutant 9755b494: `FAIL runs zstd 10507` / `FAIL runs lz4 11000`), 261207-155849-b54008 (CMake fix reverted, mutant 0573c59a: all four pinned tests fail for the cause) |
| A2 | 261207-155852-e7a817 (compressors_frames and compressors_pinned decode test/frames) |
| A3 | `ci:macos-arm64`, `ci:macos-x86_64`, `ci:linux-x86_64-gcc`, `ci:linux-x86_64-clang`, `ci:linux-arm64-gcc`, `ci:freebsd-x86_64`, `ci:linux-asan-ubsan`, `ci:linux-tsan` (run 47949491539 at edf675b, green; golden matched on every job). Changed bytes: zstd none at any level; LZ4 6/14 (stream and block of records16k, records4k, text4k), listed in `docs/pins.md`. |
| A4 | 261207-155904-88897a, 261207-155907-9ea169, 261207-155911-eecb77, 261207-155914-6e8ab4, 261207-155918-8776dd (five interleaved strict rounds at edf675b); table in `docs/pins.md` |
| A5 | [artifact] `LICENSE`: third-party notices name Zstandard v1.6.0 (916e8e70b333) and LZ4 v1.11.1 (aa4647fad575) with their licenses. |

Fixes: F1 → 261207-155842-7de8cc (test), 261207-155845-906392 (fails without). N1 in test_frames.cc
(same jobs); N3 documented in docs/API.md; N2: the edf675b rounds run the committed driver.

Other jobs: bootstrap writers 261207-124857-0015df, 261207-125832-63ca56 failed by design. Earlier
rounds at 2796cba (135712-1823dc .. 135719-271bc6) and single runs (facc47, 659ee0, cdcdcf,
97970e) superseded by the edf675b rounds. Cancelled by me: 154610..154636 ($JOB_REF_OLD
unexpanded) and 154659..154725 (before the F1 code change). Earlier fails-withouts 125419-fb2865,
134507-991dd1 superseded (fixture Not Run). Early-landing increment `--upto 6dd92b4`: 0c7131,
fb2865, 0de483, CI 47916824887.

## Result

compressors:f753731. The pins hold against a consumer's cache entries, found package, own targets,
include path and FetchContent overrides, and a program that links another copy ahead of them
stops at startup naming both versions (A1, F1); old frames decode (A2); zstd 1.6.0 writes the
same bytes as 1.5.7 at every level, LZ4 1.11.1 changes 6 of 14 fixed-input frames (A3); ratio:
zstd identical, LZ4 +0.2% on 4 KiB corpus blocks; speed: no row outside this host's spread in five
interleaved rounds, and the single-run 30% LZ4 block compression loss does not reproduce (A4).
docs/pins.md, docs/API.md.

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
