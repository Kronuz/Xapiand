# msgpack-map-pool-footprint: journal

State: ready at msgpack:6893226
Quest: .campaign/xapiand/quests/msgpack-map-pool-footprint.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Mechanism (measured, MSL job 261229-224449-abafa4 re-read with ~/.scratch/xapiand/msgpack-map-pool-footprint/hist.py):
  at C-wiki's peak every live `_init_map` allocation is one 5,632-byte first chunk (2,113 pools; 2,257 in r2),
  the 8-key minimum, for maps of about 5.3 keys (main at 908c7f7bc: 10,640 keys in about 2,000 maps, 21,280
  control blocks of 240 B, 10,640 nodes of 96 B, 6.0 MiB). No chained chunk is live. On this host malloc's small
  zone takes requests up to 32 KiB (`zone.c` probe), so these chunks are small-zone; the medium growth is not
  placed yet: probe job 261229-235456-59fd31 (malloc requests over 32 KiB by caller, DYLD interposer
  `medlog.dylib`) queued.
- Fix at msgpack:9da6dbd (pushed): the pool follows the map's capacity (first chunk for max(capacity, size) keys, no 8-key floor;
  one chunk per capacity growth, for the keys it adds and the new bucket array; an unforeseen request gets a
  chunk of its own and the bump keeps its room). A1 test `pool_bound_after_document` in test/alloc_test.cc.

## Next

1. Lead: review; footprint-residue pins msgpack:6893226 and measures C-wiki.

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261230-030106-35063c (msgpack_alloc at 6893226); fails-without 261230-013418-1af90e (floor-8-r2 mutant: "FAIL: the pool of a document of 1 keys holds 4992 bytes, over 908") |
| A2 | 261230-030110-69e1dc (exclusive, c3a7b36 vs 6893226, 15 rounds); also 261230-013439-7f393b (same library code at 16e67a8) |
| A3 | 261230-030113-b8e914 (suite at 6893226, 18 of 18) |
| A4 | CI run 52716966697 green at 6893226 (every platform) |

Round two at 16e67a8: A1 261230-013416-75e22f passed, suite 261230-013421-9e14f1 passed; CI failed on Linux
(libstdc++ leaves a capacity step its room: 9 puts took 3 chunks, the test asked exactly 4), fixed in 91e97c4.
Examined at 9da6dbd (superseded by the test reorder in 16e67a8): A1 261230-011145-0e5d77 passed; mutant
261230-011150-2d5dbd failed, but at the puts' chunk count, not the bound (hence 16e67a8 runs the bound first);
suite 261230-011209-4d7dc9 passed (18 of 18); strict full bench 261230-011205-83c3e6 and focused 261230-013022-9b1b2c:
per-round ratios spread 0.75-1.27 on every row, unchanged rows included (write, hash), so strict was too noisy
here; medians: med build 1.016, lookup3 med 0.903, large 0.868, wide 0.979, small 1.124 (lookups do no
allocation and the same probes: code layout or noise; the exclusive job decides). 261230-012932-ddcf32 failed to
start (slot's build dir incomplete); rerun --fresh.

## Result

msgpack:6893226 (branch quest/xapiand/msgpack-map-pool-footprint, pushed): a map's pool follows its capacity.
The first chunk is sized for the map's capacity (k keys for a decoded map, still one allocation), each capacity
growth adds its keys and bucket array to the next chunk, made only when the room runs out; no 8-key floor.
- Held per decoded map (malloc sizes, macOS): 1 key 5,120 -> 800 B; 5 keys 5,120 -> 3,584; 8 keys unchanged;
  C-wiki's live pools (2,113 x 5,632 B = 11.3 MiB at peak, main 6.0 MiB for the same ~5.3-key maps) should fall
  to about main's bytes plus a header each; footprint-residue measures it.
- The pools never request medium-zone blocks on C-wiki (probe 261229-235456-59fd31): the pin's medium-zone
  growth is not the pools' block size and stays footprint-residue's to place.
- A2: no difference resolvable on this host. Exclusive, 15 rounds each, head/base medians: med build 1.037 and
  0.843; lookup3 rows 0.83-1.20 in both directions across the two runs with per-round ratios 0.78-1.27 on every
  row; lookups do the same probes and no allocation. Put-built maps take more chunks (1,000 puts: 7 -> 15
  allocations with libc++); if a reviewer reads build as a loss, the lever is an 8-key floor for maps created
  while being built (capacity above size), which leaves decoded documents exact.
- Docs: msgpack docs/mechanisms/map-pool.md, ARCHITECTURE.md, CHANGELOG.md (2026-12-30).

## Rulings I made

- No 8-key floor even for maps built by puts: their first chunk follows MSGPACK_MAP_INIT_SIZE (4) and grows in
  the entries' 1.5 steps; costs allocations on put-built maps (A2's build row decides).
- `MSGPACK_POOL_MIN_KEYS` removed: a bake-off knob, unused by Xapiand (grep of src/, CMake).
- A1's bound uses a 1,024-key map's measured per-key cost, not sizeof(Body) (private), and subtracts what a
  kept part holds of its document outside the pool (zone object, the root's control block via the weak parent).

- msgpack:9da6dbd: decoded maps, bytes held by malloc (macOS) at c3a7b36 -> 9da6dbd: 1 key 5,120 -> 800; 5 keys
  5,120 -> 3,584; 8 keys 5,120 -> 5,120; 16 keys 10,240 -> 10,240 (probe `sizes.cc`, `mk.sh` in the scratch dir).
  Puts into a new map: 1,000 puts 9 -> 17 allocations, 691 -> 781 KB held (capacity steps of 1.5).
- Mutant branch mutant/msgpack-map-pool-footprint/floor-8 (msgpack:39c97bd, pushed): the first chunk for max(8,
  capacity) keys.
- A2 script: ~/.scratch/xapiand/msgpack-map-pool-footprint/ab.sh + ab_sum.py (both commits built with the same
  flags against deps/ copied from a configured build).
- Probe 261229-235456-59fd31 (malloc requests over 32 KiB by caller stack, C-wiki 50,000, one load per arm;
  dumps in ~/.scratch/xapiand/msgpack-map-pool-footprint/med/): 908c7f7bc 67,254 requests / 5,747 MiB, 43078e009
  67,302 / 5,741 MiB; msgpack frames 8,105 / 542 MiB against 8,177 / 545 MiB; no `_init_map` or `Pool` frame in
  either. The pools never ask for a medium-zone block on C-wiki (every live pool was a 5,632-byte small-zone
  first chunk), so the pin's medium-zone dirty growth is not the pools' block size: the pools' share is their
  5.7 MiB of live small-zone bytes, which this fix removes; the medium residue is footprint-residue's to place.
