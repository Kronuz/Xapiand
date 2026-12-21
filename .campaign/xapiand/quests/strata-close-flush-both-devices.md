# strata-close-flush-both-devices: strata: a plain close that checkpoints flushes both devices

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-close-flush-both-devices`.

## Outcome

A plain `group::close` that checkpoints a new artifact leaves the index device and the journal device at the same checkpoint across a power cut of either or both. Today it flushes neither, so a two-disk cut leaves them a checkpoint apart (Detent's finding: `close-cut 16` at journal 8ffd0ea, 7 FAIL, job 261207-181256-760a42; 30 FAIL at strata main 518a209, job 261207-233339-dc5dd0). Release classification (D196): a durability bug in what the release writes, so release.

## Acceptance criteria

- A1 `close-cut` over both devices passes with zero failures at the landed code, seeds 1-16, plain and full: a job tagged `--for A1`.
- A2 The fix fails without it: the same `close-cut` job at the fix reverted shows failed cases in its log.
- A3 A mutant that drops either device's flush is killed by A1's test.
- A4 The close's cost: device flushes per close before and after, on APFS and ext4, in docs/mechanisms/group-close.md, labelled as in strata-refound-build's A5.
- A5 [ci] CI green at the landed commit.

## Contracts

No API or format change. Consumes the journal's flush contract (sync-mode.md).

## Decisions

Lead (2026-12-08): one flush per device per checkpointing close, ordered so the index never names a journal checkpoint the journal device lost. Starts after strata-refound-build lands (it shares group.hh).

## May land early

The `close-cut` test alone.

## Tasks

One contributor: implementation, strong tier, high effort.
