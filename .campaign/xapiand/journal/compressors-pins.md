# compressors-pins: journal

State: waiting on jobs 261207-125414-0c7131 261207-125419-fb2865 261207-125429-0de483 261207-125438-facc47
Quest: .campaign/xapiand/quests/compressors-pins.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 (A1 at the old pins, may land early) is code-complete at compressors:6dd92b4: CMake
fix, test/pinned consumer tests, test/frames fixtures and golden (written by bootstrap job
261207-124857-0015df at the old pins, deduplicated). Mutant for fails-without:
refs/mutants/compressors-pins-a1 = 94b5329d (CMakeLists.txt's dependency and link sections as on
53a5d46, the tests kept).

## Next

1. Round 1 evidence: A1 test job, A1 fails-without at the mutant, `campaign verify --for A1`,
   push the branch for CI; A4 old-pin bench (strict) at 6dd92b4 on
   ~/.scratch/xapiand/compressors-pins/corpus-20000.json (sha256 6b2ba61f...), 8 MiB.
2. Round 2: bump pins (zstd commit 916e8e70, LZ4 aa4647fa), regenerate golden.txt, notices (A5),
   A2/A3 suite + CI, A4 new-pin bench, docs/pins.md with the changed-bytes list and numbers.

## Blocked on

Nothing.

## Evidence

Round 1 (A1 at the old pins), the early-landing increment `--upto 6dd92b43a29e`:

| Criterion | Evidence |
|---|---|
| A1 | 261207-125414-0c7131 passed at compressors:6dd92b4 (`ctest -R ^compressors_pinned`: cache, targets, zstd/lz4 overrides); fails-without 261207-125419-fb2865 at mutant 94b5329d (refs/mutants/compressors-pins-a1): cache config "found system zstd (.../decoy/libzstd.a)", links 'lz4::lz4;zstd::libzstd'; both override checks miss the pin error; targets Not Run (fixture). Suite 261207-125429-0de483 passed at 6dd92b4; CI run 47916824887 green at 6dd92b4 (all 9 jobs; macOS x86_64 log shows compressors_pinned* passed, so the old pins' golden bytes match there too). |

Other jobs: 261207-124857-0015df failed by design (bootstrap: no fixtures yet; it wrote them).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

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
