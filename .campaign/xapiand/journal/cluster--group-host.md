# cluster--group-host: journal

State: ready for review
Quest: .campaign/xapiand/quests/cluster.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Nothing: the design (B40) is written, `docs/design/shard-group-host.md`.

## Next

1. The design review B40 asks for (durability and design lenses); then fold findings by id.
2. Building follows the doc's "First steps" after review and the answers to Q1-Q6.

## Blocked on

Answers, each with a default in the doc's "Open questions":

- Owner: Q1 TLS required (B35 (c); default yes), Q2 the one host's flush mode (D177; default
  plain, `--full-flush-ordering` for full).
- Lead: Q3 drop order reversed, group first (B35 (a); default yes), Q4 registration becomes
  reconciliation (B35 (d); default yes), Q5 `src/database/shard.*` and `command.*` join the file set,
  Q6 step 3's speed gate (RESTORE wall time, single-write p50/p99).

## Evidence

| Criterion | Evidence |
|---|---|
| [artifact] B40 design | `docs/design/shard-group-host.md` |
| ordering model (probe, no criterion) | 261201-215522-de084a, done exit 0: marker before row, drop in the group before the record, tombstone before the directory all hold; each reversed order caught |

Examined: 261201-215147-10e567 (done exit 0) ran the model's first version, whose part C lacked
the removal case; superseded by 261201-215522-de084a. The model is
`.scratch/xapiand/group-host/model.py` in this worktree (not committed, per the assignment).

## Result

`docs/design/shard-group-host.md` (Xapiand quest/xapiand/cluster--group-host): one journal host,
`cluster::Groups`, owned by the manager, for the root and every shard group; D1-D8, the lifecycle
and crash tables, migration (refuse `.xapiand/journal` with exit 65; the re-found is not reused),
interfaces, limits with three silent failures, tests T1-T8 with mutants, Q1-Q6, five first steps.
Nothing built; no measurement yet (step 3 measures).

## Rulings I made

- The root moves to group id 2^64 - 1 rather than strata's counter starting at 2 (D2).
- The marker is 51 bytes beside `strata/`, not inside it, so a tombstone outlives the files (D3).
- Log bounds stay 16 MiB / 65,536 entries, not cluster-release D12's 64 MiB: a separate measured
  change (D4).
- Chores: 2 for shard groups plus 1 for the root (Limits).
- Removal comes by the repair binding's `leave` call, never from the record at start: the record can
  name an uncommitted membership, and consensus asks the host to leave on the committed one
  (consensus DRIVER.md:284-289) (D5, D8).
- The doc is 2.2k words counting its tables (1.6k of prose): the assignment's required sections
  (lifecycle, crash points, interfaces, limits, tests) are tables.
