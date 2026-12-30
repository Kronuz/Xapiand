# footprint-residue: C-wiki's footprint back in e5864abe0's range

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status footprint-residue`.

## Outcome

Xapiand's C-wiki peak physical footprint (D243's metric) is back in or below e5864abe0's range,
with indexing-allocations' speed kept. After footprint-regression's Builder fix the rest is
medium-zone dirty pages (46.7-57.1 MiB against e5864abe0's 23.9-33.6): about 19 MiB from the
msgpack c3a7b36 pin, fixed in msgpack-map-pool-footprint and pinned here, and about 6 MiB from
S3's Region (`src/database/handler.{h,cc}`), whose 64 KiB blocks of pending documents stay dirty
after they are freed (`docs/perf/footprint-regression.md`).

## Acceptance criteria

- A1 The Region keeps no freed block's pages dirty past a stated bound (returned to the allocator,
  reused, or sized so malloc's small zone takes them), with a test of that bound and a mutant
  restoring the old blocks that it fails on: a job tagged `--for A1` and its fails-without.
- A2 C-wiki's peak physical footprint, with msgpack-map-pool-footprint's commit pinned and A1's
  fix, within or below e5864abe0's range; a strict A/B on macOS (e5864abe0, master, the fix) with
  every range stated, and Linux's cgroup `memory.peak` beside it in a VM: jobs tagged `--for A2`.
- A3 docs/s and the query mix's p50 and p99 at the fix no worse than master beyond noise
  (speed-floor's driver): a job tagged `--for A3`.
- A4 [ci] CI green at the landed commit.

## Contracts

Consumes msgpack-map-pool-footprint's landed commit (a pin bump in `CMakeLists.txt`). No format or
API change.

## Decisions

- Lead, 2026-12-30: footprint-regression lands the Builder fix (its A2 amended to that share) and
  this quest carries the rest; D243 is the metric.

## May land early

None.

## Tasks

None: one performance contributor.
