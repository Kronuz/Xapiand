# prospect-pins-forward: journal

State: waiting on jobs 261214-213338-980e0f
Quest: .campaign/xapiand/quests/prospect-pins-forward.md (the lead's; never edit it)

## Doing

Code at prospect:e512c5d (pushed). Local build clean; first local ctest 58/60, the two failures
(format13, fixtures) fixed and re-run green by target; the whole-suite job is the A1 evidence.

## Next

1. Read build-test job 261214-213338-980e0f (A1) and CI (A3) when they finish.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261214-213338-980e0f |
| A2 | manual: the lead read the diff of prospect:e512c5d (2026-12-14): every PosixIO site takes FlushMode::full, which is the always-full sync the journal gave before the mode became the caller's; no test deleted or weakened; the two re-pinned fixtures follow strata's pre_freeze 9 |
| A3 | ci |

## Result

Pins (CMakeLists.txt): strata 4fdfaa23 (main), completion 92897966 (main), journal 496f8bea
(new override; strata's own pin is 811d0cec), faultlab b3f13880 (main; its faultfs models
`IO::flush_device`), task 53a6799a and termdict 3f137080 (overrides, now main).

API changes and call sites, each with the same meaning:

1. `PosixIO(dir, PosixIOOptions{flush_mode, follow_root_symlink, allow_shared_directory}, mode)`:
   the flush mode is required, the options precede the artifact mode. Sites: test/directory_test.cc
   (all `PosixIO x(dir)` -> `(dir, full_flush)`; `(dir, 0600, {a, b})` -> `(dir, {FlushMode::full, a, b})`;
   `admit_all`), tools/prospect_engine.cc (`host_io` and 9 constructions), tools/keybench.cc:23.
   All use `FlushMode::full`: the old call had no mode, and journal's changelog names full as
   what it promised before; these tests check directory trust, not sync cost.
2. `IO::flush_device()` is a new pure virtual on completion's IO. The three forwarding wrappers
   (`flaky_io` in test/index_test.cc, `gate_io` in test/background_merge_test.cc, `wrapper_io` in
   test/directory_test.cc) forward it to `inner_`, as they do `sync_directory`.
3. strata's `known_index_attribute` now accepts tag 1 (`turn_group`). test/format13_test.cc:693's
   "an index attribute this binary lacks" used tag 1; it uses tag 3 (required, unknown), as
   the install loop below it already does. Same check, same verdict (`unsupported`).
4. strata `files::pre_freeze` 8 -> 9. test/fixtures/manifest-log.bin re-pinned with
   PROSPECT_WRITE_FIXTURES (249 bytes, was 247); test/fixtures/pre_freeze.txt records the bump
   (`files 80000009`); the `.sx` fixtures are unchanged (C17's own mechanism).

No regression found in strata, completion or journal: each break is a documented API or format change.

## Rulings I made

1. FlushMode::full everywhere (see 1). plain would also compile; full is the stronger of the two.
2. tools/prospect_engine.cc and tools/keybench.cc are outside the quest's file set but fail to
   compile at the new pins; the quest names prospect_engine as a break. Lead: widen the file set
   or accept.
3. The faultlab pin is bumped beyond the brief: faultlab:b64102f's `io` cannot compile against
   completion's `flush_device`; b3f13880 is main and pins completion 92897966.
