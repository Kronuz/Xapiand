# The root leader's renewal rate

Every renewal and join costs the root leader one `prepare_admit` (src/cluster/membership_root.cc),
one at a time. After an admission, `RootRecords::admit` may refresh its copy on the apply chore:
`collect` reads every node record, and at the leader the repair pass that follows runs
`sp::nodes_of` over every record. A renewal at the leader is `prepare_admit` plus that refresh when
it runs, so 1 / (its p50) bounds the renewal rate. The design's floor is 111 renewals a second at
N = 100k (docs/design/ca-replace.md, "Renewal rate at the root leader", item 2); quest
root-pin-index's bar is 10x that, 1,110 a second, with the 100k p50 at most 2x the 1k p50.

## Method

`tests/cluster/test_root_admit_rate.cc` builds a root placement index of N node records on disk
(PosixIO, as the root's), shaped as the root writes them, then times, for a random member's pin:

- `prepare_admit` alone, uncommitted (after the applies) and committed;
- the refresh alone: `collect` and `nodes_of` over the committed view;
- a whole renewal: `prepare_admit`, then the refresh when the commit's rule runs one.

The renewal line mirrors each commit's rule in `RootRecords::admit`: master refreshes after every
admission naming a node, so every renewal pays the refresh; after the fix it refreshes only after an
admission that applied a write, so a renewal pays none. `test_root_pin_index renewals` checks the
fixed rule on a live root: 100 renewals run 0 node-record scans, a join runs 2 (one `collect`, one
`nodes_of`), and an always-refresh mutant runs 158 scans for the same renewals.

Runs: `quiet strict`, one job per N, Release, `-DASSERTS=OFF -DLTO=OFF`, on the dev host (macOS
x86_64, Intel Core i9-9980HK, 8 cores / 16 threads, 32 GiB). Command per job, the N last:
`build/bin/xapiand_cluster_bench_root_admit_rate build/root_admit_rate N`
(`campaign job rerun JOB` runs it again at the quest's head).

- Before: refs/bench/root-pin-index/before-renewal, Xapiand:dd6246a57 (master's membership_root at
  Xapiand:08f878c6b, scan lookups and master's refresh rule, with this bench; strata be39b21b, master's pin).
- After: the quest branch (index lookups, refresh only after a write; strata main 153f0d02), measured at
  Xapiand:bbf9243ce, whose membership_root.cc is the head's.

## Results

p50 in microseconds, committed view, and 1 / p50 a second. Jobs: before 261224-004325-d9d362,
261224-004331-e50d03, 261224-004337-d5bc4a; after 261224-004321-f90c82, 261224-004328-b590b9,
261224-004334-7b3c3e.

| N | before `prepare_admit` | before refresh | before renewal | after `prepare_admit` | after refresh | after renewal |
|---|---|---|---|---|---|---|
| 1k | 407 (2,457/s) | 5,851 | 5,851 (171/s) | 6.7 (149,790/s) | 4,637 | 6.1 (162,866/s) |
| 10k | 4,234 (236/s) | 49,343 | 53,523 (19/s) | 8.5 (117,220/s) | 55,535 | 6.4 (155,642/s) |
| 100k | 42,158 (24/s) | 559,760 | 595,979 (2/s) | 20.0 (50,010/s) | 575,439 | 10.5 (95,247/s) |

A renewal at the leader is about 950x faster at 1k, 8,300x at 10k and 57,000x at 100k. At 100k it
clears the 111/s floor 858x and the quest's 1,110/s bar 86x; its 100k p50 is 1.7x the 1k p50
(bar: at most 2x). Before the fix the refresh, not the lookup, dominated a renewal: master fell
under the floor near N = 1.7k.

The refresh stays linear in node records (4.6 us a record at 1k, 5.8 at 100k) and now runs only
after an admission that wrote: a join, a rename, a retire, a new key. At 100k that is about 2 joins
a second, so 100k nodes rejoining after a restart take about 16 hours. A refresh that applies only
the records a command changed is the fix; it is a separate change (hunt list, 2026-12-24).
