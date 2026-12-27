# cert-ca-replace review: architecture

Commit: Xapiand:da623a20e (with master at Xapiand:18100397e)
Verdict: rule F4 closed with no new mechanism: cause 1 by the settle clause (Xapiand:514dbff43), cause 2 as master's (log-full-turn, Xapiand:48b4bec4e); keep N16, so a `rotate_aborted` call still fails A1, and state the drain_by abort as a failure row only for calls outliving drain_by; merge master and rerun rotate-stall plus the no-rotation control, which decide it
Date: 2026-12-25

A fresh agent on the strongest model writes this when a converge item opens again after a decision.
It reads the whole history: the quest file, every review round, the journal, the rulings and their
design checks. The lead's next `campaign converge` cites this file's commit.

Read: the quest file and every Lead note, all rounds of `cert-ca-replace-design.md`, the previous
architecture review (Xapiand:fb5395db7), the journal at Xapiand:da623a20e, the branch's 40
commits, and log-full-turn's quest, journal and landed diff (Xapiand:aa8ff4f52..48b4bec4e) with
master's `src/database/shard_group.cc`, `shard.cc` and `src/cluster/write_route.cc`.

Ran one probe three times, the journal's no-rotation control (`nostall.py`: 4 nodes, `/stall/` with 1 shard at
2 copies, two 64 MiB streams paced over 12 s each from a node holding no copy into the leader, no
CA replacement). It used log-full-turn's own build (`Xapiand-wt/xapiand/log-full-turn/build`,
RelWithDebInfo, ASSERTS on, built 2026-12-25 01:09 with the owed-checkpoint code; it predates
c5d168cba, the chore-cache lock fix, which this control does not reach). Script and logs:
`.scratch/xapiand/review-cert-ca-replace-architecture/` (`run-nostall.sh`, `nostall.py`,
`nostall-lft*.log`). No job: the merged head does not exist yet, and building it is the lead's
next step.

## 1. The blocking rows

The last rounds' blocking rows, one line per round, counted by cause:

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| 1, design (Xapiand:d0d04c164, CHANGES) | 0 | 0 | 4 (D1 to D4) | 2 (D5, D6) | 0 |
| 2, re-check (Xapiand:8203997c6, CHANGES) | 2 (D7, D8) | 0 | 0 | 0 | 0 |
| 3, converge round (Xapiand:bc2f7d31d, APPROVE) | 0 | 0 | 0 | 0 | 0 |
| 4, F2 the cut cell (Xapiand:c058c0b9a, CHANGES) | 0 | 1 (D9) | 0 | 0 | 0 |
| 5, F4 the narrowing write (Xapiand:6620153dc, CHANGES) | 3 (D10, D11, D13) | 1 (D12) | 0 | 0 | 0 |
| 6, the driver's settle clause (Xapiand:514dbff43, probe rotate-stall, no review) | 0: `unverified` 0 at every node across each settle, three local runs | 0 | 0 | 0 | 1 (F4 cause 2, unattributed then) |
| 7, attribution (Xapiand:211152cb9, probes, no review) | 0 | 0 | 1 (unit `cut`'s stale timer expiry, `Renewal::wait`, fixed with mutant `stale-expiry`) | 0 | 1 (F4 cause 2: a replica that does not lead never checkpointed; log-full-turn's A1 reproduced it with no CA code) |
| this review's control (log-full-turn's build, no rotation) | 0 | 0 | 0 | 0 | 1 (request-deadline's A9: the first stream's 503 "The root's record of 'stall' is not available", see section 3) |

The driver's clause, the previous architecture review's design, added no row: cause 1 closed on its
first run. Everything since is master's. F4 cause 2 was a master bug from its first sighting
(rounds 4 to 7): it reproduced with no rotation and needs two copies, not a CA.

## 2. The invariant the current shape cannot hold

The shape holds "a rotation never aborts a call that ends within `drain_by`". It cannot hold "a
rotation never aborts a call that ends within its own deadline", and nothing in this quest needs it
to.

1. **Cause 2 ends at its mechanism on master.** The stall was a turn held across a wait on a peer
   that could not answer: `checkpoint` awaited `read_applied` for `on_checkpoint` under the shard's
   turn, and the follower's read probe rode on appends that its full log refused, since a replica
   that does not lead never checkpointed. log-full-turn removes both halves:
   - `src/database/shard_group.cc:882-885`: `on_checkpoint` runs on the group's chore, under the
     caller's turn, with no `read_applied`. No peer is awaited under the turn.
   - `src/database/shard_group.cc:463-465` and `:929-942` (`ShardApplication::advance` to
     `LogMeasure::counted`), with `owes()` at `shard_group.h:253` and the owed autocommit at
     `shard.cc:625-633`: every replica counts what it applies and owes a checkpoint past half the
     bound, at any role. The follower's log no longer fills, so the probe is acknowledged.

   The LogFull path (`shard_group.cc:1059`, `:1075`) still takes the turn through
   `checkpoint_in_turn` (`shard.cc:994-998`), but what it then awaits is local (strata's publication,
   then the chore), and the leader's cut does not wait for a lagging follower, which is installed
   from the bundle (`docs/mechanisms/shard-checkpoint.md:127-128`). StreamedBody's pause
   (`write_route.cc:71-78`, resumed at `:115-117`) was the consequence: the view stops reading only while the propose
   does not resume. The stall is not moved, it is gone; the control shows it (section 3).
2. **The drain bound is a constant, but the calls it bounds are not.** A streamed forward's deadline
   grows one second per MiB (`write_route.cc:540`), and `drain_by` is 30 s
   (`cert_renewal.h:76`). A healthy stream sent slower than its size over 30 s is aborted by every
   rotation on its link, at the rotating end, counted in `rotate_aborted`. The note already has the
   row (`docs/mechanisms/ca-replace.md:272`). rotate-stall's stream (64 MiB in 12 s, released after
   the first MiB) sits inside the bound by construction, so the test cannot see this.
3. **No finite `drain_by` closes item 2 under break-before-make.** A longer drain holds the calls
   queued for the redial (keepalives, pings, forwards) for as long, which is the f4c2 run's other
   symptom: the root judged the sender down. Only make-before-break, the consensus follow-up of D7,
   holds both. That is the trade D7 ruled, with N16's trigger to reopen it.

So the lead's proposed invariant is right as a liveness bound and wrong as an acceptance rule.
"drain_by bounds any such call, and the settle never counts that link as progress" is what the
clause at `ca_replace.cc:60-71` (branch) holds: settle waits 35 s past the last first sight of `signed = G`,
and a drain ends or aborts within 30 s plus a handshake. But "by design (504 aborted at the rotating
end)" must not become a pass. N16 makes any `rotate_aborted` call fail A1, and A1's outcome says
writes between nodes are never refused during the replacement. A 504 in rotate-stall is a failure
to attribute, not the bound working.

## 3. The design that ends it

No deletion and no new mechanism. The loop is over once the ruling says what each cause was.

**Rule.**

1. F4's class is "a call that cannot end, held on a draining link". The drain's abort at `drain_by`
   is its liveness bound, and the settle clause at Xapiand:514dbff43 keeps the narrow behind it.
   That closes cause 1, with its fails-without at mutant `settle-on-reports` (Xapiand:0b747b4f0,
   the mutant, not the fix; the proposed ruling cites the mutant as the fix).
2. Cause 2 was master's, a replica that does not lead never checkpointing. It is closed by
   log-full-turn at Xapiand:48b4bec4e, `shard_group.cc:882-885` and `:929-942`.
3. N16 stands unchanged: rotate-stall fails on any refused, 5xx or `rotate_aborted` call. A call
   that outlives `drain_by` is the failure row at `ca-replace.md:272`, which names the cause (a
   stream slower than its size over 30 s, deadline 1 s/MiB) and is accepted under break-before-make.
   Whether that row stays as is or opens make-before-break before the first release is the owner's
   call. It narrows nothing that exists today, since only a CA replacement rotates.

**The control.** At log-full-turn's build, with no rotation:

- Run 1 (`nostall-lft.log`): stream 1 answered 503 "The root's record of 'stall' is not available"
  at 12.0 s. Stream 2 landed, 204 in 12.0 s, which is 64 MiB through a 2-copy shard, four times the
  16 MiB bound. Stream 1's 503 is request-deadline's A9 (log-full-turn's Decision of 2026-12-24 and
  `test_replica_checkpoint.py:299-303`): a record notice after the last read makes the post-body
  read ask the root under a deadline that counts the upload. It is not the turn: the 503 text is the
  record's, not "its turn did not come", and the stream took the pace, not 62 to 72 s.
- Runs 2 and 3 (`nostall-lft2.log`, `nostall-lft3.log`), with a write at both ends before each
  stream, as log-full-turn's test does: all four streams landed, 204 in 12.4, 12.4, 12.2 and
  12.7 s, which is the 12 s pace. 256 MiB went through the 2-copy shard with no stall.

At the branch's base the same control failed both streams (journal: 504 `timed_out` after 72 s,
then 503 "its turn did not come in time" at 62.3 s).

**The tests that decide it**, at the merged head (master merged, the `tests/cluster/CMakeLists.txt`
conflict resolved):

1. rotate-stall twice, gated as N16 says: both generations' streams land, `rotate_aborted` 0,
   `unverified` 0 across each settle, 0 refused in the load. The in-window p99 goes in the perf note
   for N16's trigger.
2. The no-rotation control once, beside it, from the quest's own test file (the control belongs in
   `test_ca_replace.py` as a case, not in scratch).
3. Mutant `settle-on-reports` fails rotate-stall with `unverified` above 0. That is the
   fails-without for cause 1, which until now was shown only by the unit `driver` rows and local
   runs.

A 503 from the record (A9) in rotate-stall is master's and attributed as such. Re-cache before the
stream, as log-full-turn's test does, with a comment naming A9, rather than wait for
request-deadline. Any other failure goes to the design review with its no-rotation control run the
same day, not to an instance fix.

## 4. What lands now and what splits

Lands now, on the quest's branch, in order:

1. Merge master: log-full-turn and the consensus pin by indexing-allocations, which the quest's
   Decision of 2026-12-25 puts first. CMakeLists.txt then leaves the file set.
2. rotate-stall with the A9 re-cache and the no-rotation case, then the section 3 runs. In the
   same commit, correct `docs/mechanisms/ca-replace.md:273`. Its row says a rotation's Control close
   deposes the node's groups ("consensus reports a graceful Control close as a node gone"), but the
   pin at Xapiand:4ad153c22 (consensus 2aa14c6) ended that. Rewrite the row from the rerun's
   `not_leader` count, which should be 0.
3. The evidence round already listed in the journal's Next 2 to 4: A1 `live`, `live-file`,
   `rotate-stall`; A2 `blip`, `down-during`, `down-before`, `late-save`; A3's crash, partition,
   quorum-loss and cold cases with `--for`; every built mutant with `--fails-without`; the three
   driver mutants not yet built.
4. Then the correctness review, which has not run, and green CI. CI at the head is red today.

Splits, or does not open:

- **The database side is done.** log-full-turn landed. Nothing of `src/database/` enters this
  quest's set.
- **A3's crash matrix stays.** Its cases are built (K1 to K6, crash-save, the partitions,
  quorum-loss-trusting, the cold cases). Several have passed locally, and splitting them would ship
  a CA replacement with no proof that a crash never leaves a node trusting neither CA, which is the
  quest's safety claim. Split A3 by `--split` only if one of its cases then fails on a cause
  outside the file set.
- **Make-before-break: not opened.** N16's trigger is unmet (in-window p99 0.030 s and 0.007 s).
  The slow-stream row of section 2 is the owner's to weigh for it.
- **request-deadline's A9 is master's.** The quest neither waits for it nor fixes it. Note that this
  quest's file set holds request-deadline (`campaign status`). Landing cert-ca-replace releases it.
- consensus-drain-feed: closed, refuted, as the quest Decision says. Its five stream cases stay in
  consensus as regression coverage.

## 5. Process causes

| Cause | Where it shows | The change that stops it |
|---|---|---|
| A failing probe went to fixes and rulings before a control without the quest's mechanism | rotate-stall failed from round 4. The no-rotation control, which showed in one run that no CA was involved, came in round 7, after consensus-drain-feed was opened on a premise it then refuted | when a probe fails, its first follow-up is the same load with the quest's mechanism switched off. A failure that reproduces is "Already on main", and goes to a hunt row or a quest that day |
| The test crossed another mechanism's limit without saying so | a 64 MiB stream into a 2-copy shard is four times the 16 MiB log bound, so rotate-stall tested replica checkpointing as much as rotation | a load that crosses a limit owned elsewhere names that limit in its docstring and carries its control case from the start |
| Attribution stopped at the edge of the file set | the journal named `read_applied` under the turn and two fix candidates, both to release the turn. log-full-turn showed the waiting side was the follower, and that releasing the turn was not the fix | when the trail leaves the file set, the contributor stops at the last proven `file:line` and the lead opens the owner's quest, as happened here. The journal's candidates are marked unproven, not recommended |
| A proposed ruling turned a failing check into expected behavior | "drain_by bounds any such call by design (504 aborted at the rotating end)" reads as if a `rotate_aborted` call passes, against N16 | a ruling that changes what a gate accepts quotes the gate it changes, and is the owner's call when it narrows a criterion |
| The ruling cited a mutant as the fix | "settle-on-reports 0b747b4f0" is the mutant; the clause is Xapiand:514dbff43 | rulings cite the fix commit and its fails-without commit by name |
