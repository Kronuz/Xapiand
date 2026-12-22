# one-zstd: journal

State: waiting on the owner (lead, 2026-12-21): every gate met at f9bdb51c4 (master merged) but CI 50906451260's ASan unit job, red twice only on test_index_delete's power-cut flake, which also fails under ASan on root-close-deadline (50921659942) and indexing-restructure (50015689754): quest asan-delete-flakes. Landing with --no-ci was denied by the permission system; it waits for the owner's yes (or for asan-delete-flakes).
Quest: .campaign/xapiand/quests/one-zstd.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-17 prerequisite check, at Xapiand:f3bc39df9 (branch base master dbe31b459):
  - Xapiand's CMakeLists.txt:453 declares compressors itself at compressors:53a5d46, before strata, so
    that pin governs the build (FetchContent: first declaration wins).
  - Xapiand's strata pin (CMakeLists.txt:764) is strata:85c64fb; it pins compressors:5c54128. strata's
    origin/main tip (strata:898efbf2) still pins compressors:5c54128.
  - compressors:5c54128 and compressors:53a5d46 both precede the pins: neither has 60161fd (honor pins),
    6adb7f5 (zstd 1.6.0 / LZ4 1.11.1), edf675b (startup version check) nor 4de3c20 (install nothing).
    compressors origin/main tip is 4de3c20.
  - Prerequisite fails; no code changed. Stopped per the assignment.

## Next

1. When the jobs pass: fill the Evidence rows from `campaign brief`; the lead dispatches bottles.yml (A3).
2. Later quests (not this one): strata pin past leave rows (needs membership_root.cc's
   create/delete_namespace adoption, after one-delete); consensus 008482d (needs journal past a2f10bf:
   `kronuz::journal::Unsupported`, `Format`, `judge`) with cert-renewal. Each moves its pin; this quest's
   zstd/lz4 drop stands on strata 85c64fb because strata 85c64fb already forces COMPRESSORS_*_PINNED ON.

## Blocked on

Nothing for this quest. Answers: msg-1 and msg-2 are superseded by msg-3; msg-3 done: the lead's ruling keeps strata 85c64fb and
consensus f6bc278; only :453 moved to compressors 4de3c20. Probe of the first plan (strata faf9d1ba),
`ninja -k 0`: two errors, both src/cluster/membership_root.cc:724 and :740 (create_namespace needs a
command_bound; delete_namespace needs drop_memberships and a command_bound: strata leave rows). Consensus
008482d failed on journal API (above). With the ruling's pins the probe (cmake -G Ninja, RelWithDebInfo,
ASSERTS on) builds xapiand and xapiand_codec_versions with no error, links no libzstd/liblz4, and reports
zstd 1.6.0 and LZ4 1.11.1 (harness/one_zstd_check.sh, local, scratch build).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | job 261221-142011-0d86c5 (build xapiand + xapiand_codec_versions, cmake --install, harness/one_zstd_check.sh: no libzstd/liblz4 in otool -L/ldd, zstd 1.6.0 and LZ4 1.11.1, no zstd/lz4 file in the install) at 4bdd2a596633 |
| A2 | job 261221-150415-8ccdfe (suite) at 4bdd2a596633 |
| A3 | CI run 50906451260 at 116cffaa4 (merge of master; journal-only commits since); bottles.yml dispatch publish=false, ref=116cffaa4, run 50915470813: success, all three bottles built (macos-15-intel, macos-15, macos-26) and merged locally, nothing published |
| A4 | contrib/homebrew/xapiand.rb at a9ee01905: no `depends_on "zstd"` (the line is deleted; `grep zstd` is empty) |

Files outside the brief's set, needed by the outcome: CMakeLists.txt, tests/codec_versions.cc,
harness/one_zstd_check.sh, tests (LZ4_OBJ removal), cmake/generate_third_party_notices.py (zstd entry),
site/.../architecture/dependencies.md. Not run: pins_check.py (fails on master's pins already: A1 fst,
termdict, automata; A2 line 742; A3 on many).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
