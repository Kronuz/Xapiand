# root-refresh-incremental: The root leader applies only the records a command changed, so joins at 100k nodes are not O(N)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status root-refresh-incremental`.

## Outcome

A join, or any root command that writes, costs the root leader time in the records it changed,
not in every node record. Today `RootRecords::refresh` rebuilds from every record (`collect`, and
repair's `nodes_of`, src/cluster/membership_root.cc:743, :1125, :1627) on the apply chore: about
575 ms at 100k records (job 261224-004334-7b3c3e), so about 2 joins a second, and 100k nodes
rejoining after a restart take about 16 h. Outside the first release (D229).

## Acceptance criteria

- A1 A seeded model test: after any sequence of root commands, the incremental state equals a
  full rebuild from the records (every index the refresh maintains); a mutant that skips one
  command's write set fails it.
- A2 A join's refresh at N = 1k, 10k and 100k, on macOS and a Linux VM, flat within 2x from 1k to
  100k, in `docs/perf/root-admit-rate.md` with before and after at named commits.
- A3 The full suite (build-test, ASSERTS=ON) and TSan on the root tests pass at the landed code.

## Contracts

None.

## Decisions

- Lead, 2026-12-24: from hunt.md (the root leader's refresh row); the commands' own write sets name
  the records to apply.

## May land early

The A1 model test against the current full rebuild.

## Tasks

None: one contributor.
