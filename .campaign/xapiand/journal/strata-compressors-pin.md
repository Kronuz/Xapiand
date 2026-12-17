# strata-compressors-pin: journal

State: blocked on lead: pin move changes written bytes; needs pre-freeze bump and fixture repin (outside CMakeLists.txt)
Quest: .campaign/xapiand/quests/strata-compressors-pin.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Moved the pin (strata:65388cb7, CMakeLists.txt:22 only): compressors 5c54128 -> 4de3c20 (compressors origin/main tip; its local `main` branch is stale at f753731, 4de3c20 is its child). No API change: strata builds unchanged.
- Local build (Ninja, Release, quiet light) at that head, targeted tests:
  - format14: FAIL at test/format14_test.cc:163 (`pinned == bytes`, two of three fixtures flushed.sx/merged.sx/merged-zstd1.sx differ); version, open_check, codec checks pass.
  - flush_memory: FAIL at test/flush_memory_test.cc:614-615 (flushed_digest 0x0eed9740f15a38e6 and 0x01a47b0381dbbf9f no longer match).
  - merge_stream, defer_io, defer_io_mapped: pass. compat_t1, compat_t2-segment, compat_writers: pass.
- Cause: zstd 1.6.0 / LZ4 1.11.1 (was 1.5.7 / 1.10.0) encode the same blocks to different bytes. Same class as strata:52ad52d4 (fusefilter move): C17 requires the pre-freeze segment version to bump (format.hh:78 0x8000000D -> 0x8000000E) and the pinned digests and fixtures to be repinned (format14 fixtures + pre_freeze.txt, flush_memory digests, likely merge_stream/defer_io digests, docs/status/pins-2026-11.md).
- Not pushed: the head would be red in CI until the repin lands. A1 job not queued (campaign verify holds until State ready for review).

## Next

1. Lead rules on Blocked on; then a contributor does the version bump + repin (STRATA_WRITE_FIXTURES=1 for format14), builds the whole suite as A1.
2. A3 evidence once repinned: the old format14 fixtures (flushed.sx etc. at 898efbf2, pre-bump) must still decode: keep a copy of the old .sx files and read them at the new pin (or the format13-style "older version refused" rule decides, see Blocked on).

## Blocked on

Lead decision (changes a format version, outside the quest's CMakeLists-only file set):
- Option A (recommended): bump format::pre_freeze 0x8000000D -> 0x8000000E (include/strata/core/format.hh:78), repin format14 fixtures + pre_freeze.txt, flush_memory digests (test/flush_memory_test.cc:614-615) and any other digest the full suite shows; widen the quest's file set to those. Same recipe as strata:52ad52d4. Formats are open until release.
- Option B: keep the old pins for strata (no move) and let one-zstd pin only Xapiand's own; but then strata and Xapiand link two zstd versions, which one-zstd exists to end.
- Note for A3: with the bump, segments at 0x8000000D are refused as unsupported (the format13 rule in format14_test.cc), so "old blocks decode at the new pin" holds at the codec level (zstd/LZ4 decoders read any older frame; compressors:6dd92b4 commits the 1.5.7/1.10.0 frames and test_frames reads them) but not as a strata segment. Say if the lead wants a codec-level job (write at 898efbf2, read at the new head) or compressors' test_frames as A3.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | none: local format14 and flush_memory fail at the new pin (see Doing) |
| A2 | CI green at 898efbf2d6a3 (pre-move; not pushed) |
| A3 | none yet |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
