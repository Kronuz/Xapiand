# one-zstd: journal

State: blocked on lead: compressors pin below compressors:4de3c20 (prerequisite)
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

1. After the lead moves the pins (see Blocked on): A1-A4 as assigned: drop find_library/find_path zstd and
   Xapiand's lz4 v1.8.1 FetchContent, link zstd::libzstd, strip zstd/lz4 from formula, Dockerfile, CI
   package lists, building/installation docs; jobs for A1 (otool -L + versions, no zstd files in the
   install) and A2; bottles.yml dispatch command for the lead.

## Blocked on

Lead: the compressors pins are below compressors:4de3c20 (msg-1049's floor).
1. strata's compressors pin (strata CMakeLists.txt:20, compressors:5c54128) must move to compressors:4de3c20
   (or later), then Xapiand's strata pin (CMakeLists.txt:764, strata:85c64fb) to that strata commit.
2. Xapiand's own compressors declaration (CMakeLists.txt:453, compressors:53a5d46) governs the build, so it
   must also move to compressors:4de3c20; otherwise the strata move changes nothing in Xapiand.
Recommendation: lead moves (1) on strata; this quest moves (2) in the same commit that drops the system
zstd find and the lz4 v1.8.1 FetchContent, since edf675b's startup check fails on any leftover second
copy, so the pin and the drop must land together. Say "move 453 in one-zstd" and I proceed.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
