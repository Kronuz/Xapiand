# msgpack-map-pool: msgpack maps take their index from one pool per map, buckets grow-only, scalars without a zone

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status msgpack-map-pool`.

## Outcome

A Kronuz/msgpack map takes its index (control block, nodes, bucket array) from one pool per map,
whose buckets only grow while the map lives (D2.1), with msgpack's owning-references-only shape kept
(owner decision D227): table entries own their key and value, `_parent` stays weak, `_zone` stays
shared, the pool owns only its chunks, and a part moved out of a map holds a pool count so nothing a
user holds dangles. A scalar no longer allocates a zone (D2.3, new beyond the candidate). Xapiand's
pin moves to the landed commit. The design is indexing-allocations' D2 in Xapiand's
docs/design/indexing-allocations.md, accepted at Xapiand:a73d39d18 (design check B1 confirmed by
261224-194344-8604d6); the start is the bake-off candidate msgpack:4da816d (branch
quest/xapiand/msgpack-map-blocks-b-grow-only, from d742bf3).

## Acceptance criteria

- A1 Counts: a map's first search allocates one pool chunk and a scalar none; msgpack's alloc_test
  counts fail at main and pass at the head (tagged `--fails-without` at main).
- A2 Parts kept past their map under ASan pass, and fail at the mutant where `Pool::release()`
  destroys the pool regardless of `_live` (`--fails-without`).
- A3 Allocations equal frees across the suite's counted cases, failing at the mutant that never
  gives the hold back; a value refilled with maps of alternating sizes keeps no allocation over 1,000
  cycles, failing at d742bf3 (the stranded bucket arrays, design check B1).
- A4 Parts released on another thread pass under TSan; a nested map modified after its search and a
  scalar-born value assigned a map keep their values (checked by value, not count).
- A5 Xapiand's counted load at the new pin (indexing-allocations' counts harness, C-logs and C-wiki)
  stays at or under 136.4 / 305.5 allocations per document with D2.3 lowering the scalar zones, and
  the msgpack suite, fuzz targets and benchmarks build and pass; docs (ARCHITECTURE.md, a mechanism
  note under docs/) state the ownership table and the grow-only rule.

## Contracts

Provides msgpack:map-pool: the map's memory layout changes, the public API (`MsgPack&` into a map,
iteration, copies, moves) does not. Consumers: Xapiand (pinned), Detent if it uses msgpack (tell its
lead before landing).

## Decisions

- Lead, 2026-12-24: the candidate's bake-off probes (test/bakeoff/) do not land; the alloc_test cases
  do. D2.3 is new work; if it threatens the pool's landing it may split.

## May land early

None: the map's layout is the review's subject.

## Tasks

- T1 Productionize 4da816d (no bakeoff/), add D2.3 and the six tests (implementation, strong tier, high).
