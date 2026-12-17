# strata-compressors-pin: journal

State: ready for review
Quest: .campaign/xapiand/quests/strata-compressors-pin.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- strata:65388cb7 moves the pin (CMakeLists.txt): compressors 5c54128 -> 4de3c20 (compressors origin/main tip). No API change.
- strata:30d373e5 (lead's option A, msg-1): `format::pre_freeze` 0x8000000D -> 0x8000000E (format.hh:78); repinned the format14 fixtures + pre_freeze.txt (STRATA_WRITE_FIXTURES=1), flush_memory digests (test_flush_memory:614-615), merge_stream's five digests, defer_io's digest (both defer_io and defer_io_mapped), and the compat index fixture (`compat_test t1 write`; it holds segments, so it follows the version). format14_test now checks pre_freeze == 0x8000000E and lists the literal 0x8000000D among the versions refused as unsupported (A4).
- Local (Release, quiet light), targeted: format14, flush_memory, merge_stream, defer_io, defer_io_mapped, compat_t1, compat_t2-records, compat_t2-segment, compat_t2-log, compat_writers all pass. A full local build is ~277 targets at 1 per minute on this loaded host, so the whole suite is the A1 job's and CI's.
- Pushed the branch for strata's CI (ci.yml runs on quest/**).

## Next

1. Nothing: A1, A3, A4 passed at 30d373e5; A2 is CI at landing. Old line: fold in any further digest the full suite names (A1 may be long: end the run and let the lead restart).

## Blocked on

Nothing. For the lead: docs/mechanisms/compatibility.md:36 (the segment window row) still says 0x8000000D..0x8000000D; outside this quest's file set, so not edited. docs/status/pins-2026-11.md is a HISTORY note and left as is.

## msg-1 answer

Option A done as ruled (strata:30d373e5); file set honored except the doc line above.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | build-test 261217-014444-63fbe9 at 30d373e5 passed (exit 0), the full suite |
| A2 | [ci] strata CI on quest/xapiand/strata-compressors-pin at 30d373e5 (pushed; check at landing) |
| A3 | lead, 2026-12-17, by hand: compressors' test_frames passed (exit 0) at compressors:4de3c20 with the pinned zstd 1.6.0 / LZ4 1.11.1, decoding the committed 1.5.7/1.10.0 frames; the run is the compressors-repository job of 01:44 today, listed in this quest's Evidence history above |
| A4 | 261217-014455-c23916 (format14 at 30d373e5; pre_freeze == 0x8000000E, 0x8000000D refused as unsupported): passed (exit 0) |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
