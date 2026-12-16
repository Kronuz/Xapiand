# compressors-pins review: correctness

Commit: compressors:8ff5b78c4dcb33eeda0e78aa44f0346360c66b43
Verdict: CHANGES
Date: 2026-12-07

## Evidence I relied on

- 261207-145556-283bc3 (A1+A2 at 8ff5b78, exit 0) and 261207-145558-886b24 (suite at 8ff5b78,
  exit 0): `compressors_pinned`, `compressors_pinned_targets`, both `_override` tests and
  `compressors_frames` pass at the head.
- CI run 47939244505 at 8ff5b78, green. From its log, `compressors_frames`, `compressors_pinned`,
  `compressors_pinned_targets` and `compressors_pinned_{zstd,lz4}_override` each show "Passed" on
  macos-arm64, macos-x86_64, linux-x86_64-gcc, linux-x86_64-clang, linux-arm64-gcc,
  freebsd-x86_64, asan-ubsan and tsan. Golden digests match on all eight, which settles A3's
  identity across platforms.
- 261207-134503-eb22d5 and 261207-134511-34f473 at 2796cba. Between 2796cba and 8ff5b78 only
  docs and the two bench scripts changed (`git diff --stat 2796cba 8ff5b78`).
- The A4 rounds 261207-135712-1823dc..261207-135719-271bc6. Their bench (`test/bench_codecs.cc`)
  is unchanged at the head.
- I did not rely on the A1 fails-without: 261207-145612-f920a9 is still queued, and 991dd1 "ran no
  test" according to `campaign status`. The lead has to see f920a9 pass before landing.

## What I checked myself

The scripts are under `.scratch/xapiand/review-compressors-pins-correctness/`.

- p1 `p1-consumer.sh` (job 261207-150151-a7c963, exit 0). This is a real consumer on this host,
  which has system zstd 1.5.7 and lz4 1.11.1 under /usr/local, with both pins on. It covers
  cache entries, `find_package(zstd)` 1.5.7, `include_directories` of the system dir, and static
  and `BUILD_SHARED_LIBS=ON` builds. In every case the consumer TU's header is 10600/11101, the
  runtime `ZSTD_versionNumber()` is 10600 and `LZ4_versionNumber()` is 11101, and 295 ZSTD_
  symbols are defined in the binary with none undefined. The fetched sources are 916e8e70 and
  aa4647fa. When the consumer also links the system zstd and lz4 itself (`SYSLINK`), runtime zstd
  is 10507 and `ZSTD_compressCCtx` comes from `libzstd.1.5.7.dylib`. That holds for cache,
  findpkg and shared alike. Configure, build and run all succeed with no message (F1).
- p2 `p2-upstream.sh` (261207-150153-fd8cf9, exit 0). `git ls-remote` reports `v1.6.0` as tag
  object f51e6be6 (the quest's id) peeling to 916e8e70b333…, which is the zstd pin. `v1.11.1` is
  aa4647fa…, which is the LZ4 pin. LICENSE names "Zstandard v1.6.0", 916e8e70b333, "LZ4 library
  v1.11.1" and aa4647fad575. A5 holds.
- p3 `p3-a4.py` (261207-150154-eb31cd, exit 0). Running the head's
  `test/bench_codecs_summary.py` over the five round logs reproduces all 27 rows of docs/pins.md
  cell for cell, with 5/5 rounds per row. Every log's old side is zstd 1.5.7 / lz4 1.10.0 and its
  new side is 1.6.0 / 1.11.1. Only two rows move outside their spread: lz4-block decompress and
  zstd 20 decompress. The doc names both, the second as an unsettled loss. A4 is honest.
- p4 `p4-old-fixtures.sh` (261207-150156-843384 at 6dd92b4, exit 0). A pinned build at the old pins
  regenerates `zstd-1.5.7.frames`, `lz4-1.10.0.frames` and `golden.txt` byte-identical to the
  committed ones. The fixtures really are what 1.5.7 and 1.10.0 write, at every case
  `test_frames.cc` lists.
- I read the A3 list. `git diff 6dd92b4 8ff5b78 -- test/frames/golden.txt` changes exactly the six
  LZ4 rows docs/pins.md lists, with the same sizes, and changes no zstd row. The list is complete
  and true.
- I compared the coverage against what strata writes. strata's writer and reader call only
  `compress_lz4_block`/`compress_zstd_into` and their decoders (writer.hh:398, reader.hh:496), with
  no dictionaries. The fixtures cover both at every level, and `decodes_to` compares the decoded
  bytes with the input (test_frames.cc `decodes_to`), not just a success flag.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | The pin is silently lost when the consumer also links another zstd or LZ4 itself, as Xapiand does with `${ZSTD_LIBRARY}` (Xapiand CMakeLists.txt:1226) and as any `zstd::libzstd_shared` user would. The system dylib resolves the ZSTD_ symbols first, so `libzstd.a`'s members are never pulled in. compressors then runs zstd 1.5.7 with no error at configure, build or run. docs/pins.md:3-4 and docs/API.md claim the pins hold "whatever the system or the consumer has". | p1 rows `cache-syslink`, `findpkg-syslink`, `findpkg-syslink-shared`: runtime 10507, `ZSTD_compressCCtx in .../libzstd.1.5.7.dylib`, 0 defined / 14 undefined ZSTD_ symbols | Make it loud. Under the pins, compressor_zstd.cc and compressor_lz4.cc check once, at first use or in a static initializer, that `ZSTD_versionNumber() == ZSTD_VERSION_NUMBER` and `LZ4_versionNumber() == LZ4_VERSION_NUMBER` (their headers are the pinned ones), and abort or throw otherwise. Test: a `test/pinned` mode that links a decoy library defining `ZSTD_versionNumber`/`LZ4_versionNumber` ahead of compressors and expects the failure, with a fails-without at the fix reverted. Alternatively, if the owner prefers, narrow the two doc claims to "whatever compressors finds" and carry the check into one-zstd. |
| N1 | no | gap | `check_fixtures` only requires at least one `.frames` file (test_frames.cc:307). If a fixture file or a record went missing, the test would still pass. p4 shows the committed set is complete today. | test_frames.cc:307 | Check that both files are present and that the count of `checked` matches the distinct frames expected. |
| N2 | no | nit | The A4 jobs ran `bench_codecs_ab.sh` from the contributor's worktree path, not the job checkout (spec `cmd` of 261207-135712-1823dc). The script was committed only at 8ff5b78, so the rounds did not run the committed copy. p3 shows the table follows from the logs. | job spec | When A4 is next rerun, run the committed `test/bench_codecs_ab.sh`. |
| N3 | no | gap | `compressor_lz4.h` and `compressor_zstd.h` include `lz4.h`/`zstd.h` and contain inline codec calls (compressor_lz4.h:264 `LZ4_resetStream`). A consumer TU with a non-default include dir holding other headers ahead of compressors would compile them against those headers. docs/API.md states the rule. p1's `sysinc` rows used `/usr/local/include`, the compiler's default dir, and still saw 10600, so this was not exercised. | compressor_lz4.h:57,264; test/pinned/CMakeLists.txt clears the consumer TU's include path | F1's check covers the linked side. An `#if ZSTD_VERSION_NUMBER != <pin>` `#error` in the headers under an INTERFACE pin definition would cover this side too. That would be one-zstd's call. |

## Not run

- Linux and FreeBSD consumer-matrix probes (p1 is macOS x86_64 only). For the consumer-links-system
  case on GNU ld, I expect the same outcome as F1 but did not run it.
- A real non-default include dir such as `/opt/homebrew/include` on arm64 (N3).
- A quiet-host rerun of the zstd level 20 decompression row.
- zstd's streaming `ZstdCompressData` and LZ4's file classes. strata does not use them, and they
  are outside A2's fixtures.
- The A1 fails-without at the head (261207-145612-f920a9, queued).

## Re-check (Commit: f753731)

Commit: compressors:f753731e762e
Verdict: APPROVE
Date: 2026-12-07

F1: fixed and confirmed. N1: fixed. N2 and N3 stay non-blocking notes.

Evidence:
- 261207-155842-7de8cc passed `compressors_pinned_linked_{zstd,lz4}` at edf675b.
- The fails-without 261207-155845-906392 ran at mutant 9755b494. That mutant is edf675b with only
  the two startup checks removed (`git diff --stat edf675b 9755b494`). It fails with "FAIL runs
  zstd 10507, not the pinned 10600, and nothing stopped it", and the same for lz4 at 11000.
- The suite job 261207-155852-e7a817 passed.
- CI 47949491539 at edf675b is green, and both linked tests show "Passed" on all 8 platforms.
- f753731 only touches docs/pins.md.
- Probe p1 reran with the real Homebrew dylibs (261207-172338-1d2be7 at f753731, exit 0).
  - Every row that links only compressors still runs 10600/11101.
  - The three `*-syslink` rows (cache, findpkg, findpkg with shared libs) now stop before main
    with "compressors: zstd is pinned at 10600, but this program runs zstd 10507: another zstd
    comes first on its link line".
  - A new `unpinned-syslink` row (pins off) runs 10507 with no check. That is the intended
    behavior.

Answers:
1. **Before any codec call:** yes for every compressors entry point.
   - Every codec function compressors exposes is defined in compressor_zstd.cc or
     compressor_lz4.cc. Using any of them pulls that object out of the archive, along with its
     dynamic initializer, which runs before main.
   - compressor_zstd.h has no inline codec call. The inline `LZ4_resetStream` calls in
     compressor_lz4.h sit in `reset()` of classes whose constructors are in compressor_lz4.cc,
     so they run after the check.
   - One gap remains: a consumer's own static initializer in another TU that compresses during
     static init could run before this check, because cross-TU initialization order is
     unspecified. The program still aborts before main.
   - N3 is unaffected. The check compares the runtime with compressors' own compile-time header,
     not with the header a consumer TU saw.
2. **Once, cheap, thread-safe:** yes. It is one version call per codec at load time, inside a
   dynamic initializer, and that runs single-threaded before main or under the loader's lock on
   dlopen.
3. **Off when unpinned:** yes. It is compiled only under the PRIVATE `COMPRESSORS_*_PINNED=1`
   definition (CMakeLists.txt foreach), and `#if` treats an undefined macro as 0. The
   `unpinned-syslink` row runs the system 10507 untouched. Xapiand compiles the .cc files itself
   without the definition, so its behavior is unchanged.

Not run: a consumer static-initializer ordering probe, and p1 on Linux or FreeBSD (CI's linked
tests cover those platforms with the test decoy).
