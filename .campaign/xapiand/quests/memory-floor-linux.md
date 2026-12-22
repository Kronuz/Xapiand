# memory-floor-linux: Linux cgroup memory.peak for memory-floor-wiki's landed bound, in a local qemu VM

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status memory-floor-linux`.

## Outcome

memory-floor-wiki's A2 on Linux: cgroup v2 `memory.peak` of S (master, with the 8 MiB bound) and X on C-wiki and C-logs, 3 rounds each, in a local qemu VM booted from a copy of an existing base image (D105: never Detent's or strata's running VMs), under a host hold.

## Acceptance criteria

- A1 [artifact] `docs/perf/memory-floor.md`: "memory.peak" a Linux table, S and X per corpus and round, with the VM's kernel, vCPUs and memory, and S no worse than X on both corpora; a miss is stated with its numbers and goes to the lead.

## Contracts

<What this quest provides or consumes (APIs, formats, protocols), stated precisely enough that a
quest depending on it can start before it lands.>

## Decisions

<Decisions made, and by whom; open questions, naming the owner or the lead.>

## May land early

<Internal code behind tests, unless the quest is a format, wire or public API. "None" when
everything waits for the review; `land --upto` refuses then.>

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
