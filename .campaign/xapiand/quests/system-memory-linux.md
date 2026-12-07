# system-memory-linux: system's memory metrics are right on Linux and in containers

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status system-memory-linux`.

## Outcome

`system`'s memory functions answer the memory the process can actually use, on Linux as on macOS
and FreeBSD. Today `get_current_ram()` returns (0, 0) on Linux (memory_stats.cc:73-93, Apple only).
`get_total_ram()` reads `sysinfo().totalram` without `mem_unit` (memory_stats.cc:153) and ignores
cgroup limits, so a container sized at 2 GiB on a 64 GiB host reports 64 GiB. Xapiand sizes its
open-index pool from that number (D89). After this quest, total RAM is the smaller of physical
memory and the cgroup limit (v2 `memory.max`, v1 `memory.limit_in_bytes`; "max" or an absent
file means no limit). Current use is measured on Linux too. Found by the D187 platform audit
(Xapiand `.scratch/xapiand/platform-audit/libraries.md`, system section).

## Acceptance criteria

- A1 Total RAM honors `mem_unit` and the cgroup limit: unit tests feed the parser fixture files
  (cgroup v2 with a number, v2 "max", v1 with a number, v1's no-limit sentinel, no cgroup at all)
  and check the exact values; a mutant that ignores the limit fails one.
- A2 `get_current_ram()` returns a used and free pair on Linux (from `/proc/meminfo`:
  MemTotal - MemAvailable used, MemAvailable free), tested with a fixture file; and positive
  values on the running platform: the suite check.
- A3 [ci] system's CI is green on every platform it runs.
- A4 [manual] Each Xapiand memory metric that reads these functions is named for what it measures, on every
  platform: the contributor lists each metric with its source per platform in the journal, and any
  metric whose meaning differs by platform (for example `xapiand_total_virtual_memory_used`) goes to
  the lead as a finding. Metric names are Xapiand's, outside this quest's files.

## Contracts

`get_total_ram()` and `get_current_ram()` keep their signatures; only the values change on Linux.

## Decisions

- Lead (2026-12-01): a correctness fix, pinned in Xapiand when it lands (D187); the pin rides
  cluster's next pin move, since cluster holds Xapiand's CMakeLists.txt.

## May land early

None.

## Tasks

- T1 The parsers, the Linux paths and the tests (memory_stats.*, test/**; implementation,
  economical, medium).
