# msgpack-map-pool-footprint: A map's pool keeps no dirty pages past its document

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status msgpack-map-pool-footprint`.

## Outcome

msgpack's per-map pools (`Pool`, `_init_map`, from msgpack-map-pool) stop accumulating
medium-zone malloc pages after a document is done, at no loss of map build or lookup speed.
Xapiand's pin of msgpack c3a7b36 (Xapiand:43078e009) adds about 19 MiB of peak physical footprint
on C-wiki: the per-map pools grow from 5.9 to 11.7 MiB live and leave medium-zone pages dirty
(footprint-regression, A/B 261229-212325-174a7e; `docs/perf/footprint-regression.md`). The fix is
in msgpack, where the mechanism lives; Xapiand only moves its pin (footprint-residue).

## Acceptance criteria

- A1 A test that a map's pool, after its document is destroyed, holds at most a stated number of
  bytes (the bound named and justified in the test), with a mutant restoring the old growth that
  the test fails on: a job tagged `--for A1` and its fails-without.
- A2 msgpack's map build and lookup benchmarks no worse than at c3a7b36 beyond noise, before and
  after at named commits under a strict hold: a job tagged `--for A2`.
- A3 The suite: a job tagged `--for A3`.
- A4 [ci] msgpack's CI green on every platform at the landed commit.

## Contracts

msgpack's public API and encoding are unchanged. footprint-residue pins the landed commit into
Xapiand and measures C-wiki.

## Decisions

- Lead, 2026-12-30: the cause is fixed in msgpack, not worked around in Xapiand (one
  implementation per mechanism).

## May land early

None.

## Tasks

None: one performance contributor.
