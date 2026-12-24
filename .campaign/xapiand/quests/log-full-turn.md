# log-full-turn: Every replica of a replicated shard checkpoints, so its log stays bounded and writes never stall

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status log-full-turn`.

## Outcome

Every replica of a replicated shard keeps its log bounded, so a shard with two or more copies
takes writes without end. Today a replica that does not lead never checkpoints: only `modified`
triggers commit_group (src/database/shard.cc:770-776) and a follower's applies never set it
(:585-591), so after about 16 MiB applied its log is full, it refuses every append (`base=0`),
the leader's quorum read probe rides on the refused appends and is never acknowledged
(consensus core.h:1276, :1701, :1784, :2072), `read_applied` (src/database/shard_group.cc:881)
never returns, and the shard's turn is held: the next write gets 503 "its turn did not come in
time". Found by cert-ca-replace (F4 cause 2) and attributed by this quest's A1 (journal, logs in
.scratch/xapiand/log-full-turn/): a 40 MiB stream lands with 1 copy and stalls at 22.2 MiB with 2;
192 KiB documents written in turn at quorum stall the same way, with no upload and no LogFull.

## Acceptance criteria

- A1 The stall is reproduced at the base by a cluster test with two copies of one shard: writes
  past twice the log bound stall there (503 or a deadline), and the test fails instead of hanging
  (`--fails-without` at the base); the journal holds the attribution with file:line and log lines.
- A2 The same test passes at the fix: every acknowledged write reads back at both copies, the
  next write is served in its turn, and each replica's log stays under its bound; a mutant that
  never checkpoints a replica that does not lead fails it.
- A3 [artifact] `docs/mechanisms/shard-checkpoint.md` holds the lifecycle table first: when a
  replica that does not lead owes a checkpoint (the bytes and entries it counts, the threshold),
  what a checkpoint cuts on a follower against what the leader may still need to send it, a
  leadership change mid-checkpoint, a restart, a lagging follower, and why `on_checkpoint`'s
  refresh stays under the turn; and every `co_await` under a shard's turn with why it cannot
  need the turn.
- A4 The full suite (build-test, ASSERTS=ON) and TSan on the touched tests pass at the landed code.

## Contracts

None changed: checkpoint and turn semantics stay as documented. cert-ca-replace's rotate-stall
(its stream gate) waits on this landing and is rerun after it.

## Decisions

- Lead, 2026-12-24 (after A1): the fix is option 1, a replica that does not lead counts what it applies and owes a checkpoint past half the bound; the lifecycle table (A3) is design-checked before code. Releasing the turn is rejected (it does not end the stall and on_checkpoint's refresh must run under it).
- Lead, 2026-12-24: a Xapiand database fix, not a cert-ca-replace change; consensus-drain-feed's
  premise is refuted (its five stream cases land as regression coverage, the rest is dropped).
- If the fix needs a change in strata, prospect or consensus (a follower's cut, the probe's
  acknowledgement), the journal names it and the contributor stops for the lead.

## May land early

The A1 test, behind no switch: tests only.

## Tasks

None: one contributor.
