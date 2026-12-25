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
  next write is served in its turn, and each copy's retained log after the run is at most half the
  bound plus the 4 MiB window (a check that fails at the base); at the test's fastest upload (40 MiB
  in 4 s) any capacity refusal at the follower ends within the request deadline with no write
  stalled; a mutant that never checkpoints a replica that does not lead fails it. A second test:
  after an ack=none RESTORE the lead moves, and the ex-leader completes an owed checkpoint with the
  other copy stopped (fails without design check D1's fix; a test switch delays the owed autocommit).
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

- Lead, 2026-12-24 (503 attribution, Xapiand:4e7957e92): the stream's 503 is master's request-deadline bug (the deadline counts the 8 s upload), now request-deadline's A9; this quest's test re-caches the record before the body until then, with a comment naming A9. A2 states its rate: refusals for capacity may happen at 40 MiB in 4 s, but end with no write stalled.
- Lead, 2026-12-24 (fix round, Xapiand:17efe9ad1): D1's site is src/database/pool.{h,cc}, which stop-registry-task holds; log-full-turn lands after it and takes pool.{h,cc} into its set then, merging master. D1's test uses a test switch that delays the owed autocommit (an environment variable, as XAPIAND_CLUSTER_CA_DRAINED_MS is for cert-ca-replace), so the ex-leader's owed checkpoint runs with the peer stopped.
- Lead, 2026-12-24 (design check 48bfa65bc, CHANGES): both calls approved (on_checkpoint runs on the group's chore under the turn, off `read_applied`; every replica counts applied bytes and entries in `advance`). D1: an owed checkpoint takes the turn without the `caught_up()` barrier (pool.cc:390-392) at a replica that does not lead; a checkpoint serves no read. D2: A2's log check is the retained-log and zero-refusal check above. D3-D6 go in the table. D7: one measure and one owed-checkpoint scheduler at every role, the leader included, unless the table shows the placement trigger measures something else; then it says what. D8 (`unapplied_` outliving a lost lead) is a hunt row.
- Lead, 2026-12-24 (after A1): the fix is option 1, a replica that does not lead counts what it applies and owes a checkpoint past half the bound; the lifecycle table (A3) is design-checked before code. Releasing the turn is rejected (it does not end the stall and on_checkpoint's refresh must run under it).
- Lead, 2026-12-24: a Xapiand database fix, not a cert-ca-replace change; consensus-drain-feed's
  premise is refuted (its five stream cases land as regression coverage, the rest is dropped).
- If the fix needs a change in strata, prospect or consensus (a follower's cut, the probe's
  acknowledgement), the journal names it and the contributor stops for the lead.

Lead, 2026-12-24 (converge): ruling: The mechanism stands: owed is cleared only by settled() at an autocommit's end and rescheduled on the debounce (C1/C2), and a checkpoint's turn skips the ack=none barrier at a non-leader (D1). Rounds 5-6 changed proof, not design: the moved case raced a forward served by the resumed ex-leader; the case now asserts the skip's notice and retries attempts that do not reach the path. A design-lens check confirms this ends the class before more evidence.; the count resets after a design-lens APPROVE reviewed after it.
- Lead, 2026-12-24 (converge check D9, Xapiand:9f361aad0): every end of the owed autocommit goes through settled(), the empty-pin end included, treated as a failed attempt (re-armed on the debounce while the group lives); no end is special-cased as "the group is closing". A refused close (catalog_transitions.hh close_refused) keeps the group, so the empty-pin end must re-arm. The class sweep is a table of every return of shard.cc autocommit and the open, each naming its settled() call. strata's resident pin answering empty on a closing slot stays as is (a hunt row).
- Lead, 2026-12-24 (D12): D1's barrier skip applies only to the checkpoint chore's turn; a user COMMIT or FLUSH at a replica that does not lead keeps master's ack=none barrier, so no user-visible behavior narrows.
- Lead, 2026-12-24 (D10): the moved case logs the skip's precondition before the skip (head and mutant both show it), and the no-d1 job's failing check must be the owed checkpoint's completion, not "none of 5 attempts".
- Lead, 2026-12-24 (round 8, design re-check D14, Xapiand:dc0445129): `owe` does nothing when the debounce's `touch` fails (after Stop 2), since the close checkpoints what applied; the committer_commit fallback goes. The measure registry never calls out while holding `measures_mtx_`: it decides under the lock and schedules after unlocking. The lifecycle table gains rows for the stop events (Stop 2's debounce stop, set_control(nullptr), Stop 3's closes). Tests: the reentrant-listing deadlock test (a thread joined with a timeout, failing at 8906de8e5) and D15's joined-flight condition (a mutant dropping shard.cc:874's check must fail).
- Lead, 2026-12-24 (N7): a FLUSH at a non-leader whose barrier is refused answering 500 and stopping at that key is a hunt row, not this quest's.
- Lead, 2026-12-24 (round 8 re-check APPROVE, Xapiand:b03002611): D17 (two owe-site changes proved by reading only), D18 (no stop-table row for an abandoned stop), N10 (the write path's own commit-now fallback, pre-existing) and N11 (a strata close_refused payload hook would retire the listing and its lock) are hunt rows, not this quest's; evidence runs at the approved head.

## May land early

The A1 test, behind no switch: tests only.

## Tasks

None: one contributor.
