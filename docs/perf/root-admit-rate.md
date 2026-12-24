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

Runs: quiet strict, macOS arm64, Release, `xapiand_cluster_bench_root_admit_rate DIR 1000 10000 100000`.

- Before: refs/bench/root-pin-index/before-renewal, Xapiand:dd6246a57 (master's membership_root at
  Xapiand:08f878c6b, scan lookups and master's refresh rule, with this bench).
- After: the quest head (index lookups, refresh only after a write).

## Results

Pending: the strict jobs named in .campaign/xapiand/journal/root-pin-index.md (A3). Each row gets
p50 in microseconds and 1 / p50.

| N | before `prepare_admit` | before refresh | before renewal | after `prepare_admit` | after refresh | after renewal |
|---|---|---|---|---|---|---|
| 1k | | | | | | |
| 10k | | | | | | |
| 100k | | | | | | |

A local smoke run (quiet light, a loaded host, not a measurement) at N = 1k showed the refresh at
about 6.8 ms (6.8 us a record) and a renewal at the fixed rule at about 10 us. Master's scan
lookup at 1k was 363 us (job 261223-213635-0a6916): if the strict runs agree, the refresh, not the
lookup, dominated a renewal before the fix.
