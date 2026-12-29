# strata-close-join-now review: correctness

Commit: strata:8f3090dfe603a14ebedc4e4e61064913e664826c
Verdict: APPROVE
Date: 2026-12-16

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Lens: correctness. The quest's diff is strata:0bb64589..f7b035b4 (group.hh,
group_close_mode_test.cc, docs/mechanisms/group-close.md). The later commits are merges of main,
and none of them touches these files. The durability review (APPROVE) covers crash safety,
TSan and ASan. I did not redo that work.

## Evidence I relied on

- 261215-200649-362d83: every group_close_mode case at f7b035b4. Its log shows both `joined`
  rows `committed` and all four `busy` variants returning after 1 ms of virtual time.
  261215-200723-24355b is the same under TSan. 261215-200725-5f8b6f is the suite. The ctest case
  `group_close_mode_modes` runs both new cases.
- Fails-without: 200656 and 200659 (the pre-fix header), plus the mutants flag, join, rethrow,
  done, wake and catch. I read `~/.scratch/xapiand/strata-close-join-now/mutant.sh`. Each mutant
  removes exactly one step and runs that step's case, so every step of both mechanisms has a test
  that fails without it.
- CI run 49772402464 at the head strata:8f3090df: green on every row (TSan, ASan+UBSan, FreeBSD,
  macOS arm64 and x86_64, Linux gcc, clang and arm64).
- The durability probes in 261215-230214-25bb64:
  - rp1: a close(now) after the Store closed deferred returns `staged`;
  - rp2 and rp3: Busy, then a power cut or the flight ending mid-close;
  - rp4: thread races under ASan.

## What I checked myself

Probe job 261216-040611-9ad77f at 8f3090df: exit 0, `group_close_mode review: ok`. The script is
`.scratch/xapiand/review-strata-close-join-now-correctness/probe.sh`, with `probes.inc` beside
it. It uses busy's world: a learner's flight held Sending, and writes past its bundle.

- cp1, a close(deferred) alone under Busy: returns after 1 ms of virtual time with no error. The
  mode passed to Driver::close is `deferred`. Status is `stored` (released), and nothing is staged
  for commit_closes. The leader reopens and every digest equals the replay.
- cp2, the flag path under Busy: close(deferred), then close(now) before the first's first step.
  Both return with no error. The row closes once, in `now`. The group is released with nothing
  staged. Digests are equal.
- cp3, the join path under Busy: close(now) started from close_row_hook as the deferred close
  passes `deferred`. Both return with no error. The group is released with nothing staged.
  Digests are equal.
- An earlier run, 261216-040539-32a739, failed only on my own wrong assertion: it expected cp3's
  modes to contain `now`, but a join does not pass through close_row. Its values match the
  rerun's. It is superseded.

### Code reading

**Callers of close:**

- Strata's only production caller is refound.hh:82, with `close()` in mode now. After a Busy
  close, refound reads status `!= closed` or no `closed_record()` and throws `refound_refused`
  ("reopen it, which replays ..."). That is a clean refusal, nothing is written, and the caller can
  retry.
- Xapiand calls `close_blocking()` in mode now from two places:
  - `close_group` (shard.cc:374) passes `closed_record()` to `ShardGroups::closed`, which erases
    the entry on nullopt (shard_group.cc:714-721). So a Busy close leaves no stale record.
  - `refuse_opened_group` swallows every error.
- No caller passes `Close::deferred` today, so no production caller can read a staged return.
- `closed_record_` is assigned only at group.hh:477, so a Busy close leaves it nullopt. The group
  is single-use (`opening_`), so `close_now_` never needs a reset.

**Busy cannot escape close():**

- The only Busy source is `checkpoint_held`, and close catches it at group.hh:478-479.
- Consensus `Driver::closing()` (pinned f6bc2785, driver.h:497-520) has no Busy path. While
  stopping it fails with `task::cancelled`, which is unchanged.
- `~group` does not close.

So shutdown and destructor paths can neither leak nor hang on Busy. `checkpoint()` could already
answer Busy before this change, after a flight released nothing. Its callers are:

- `pinning_checkpoint`, which swallows every error;
- Xapiand's `checkpoint(ShardGroup&)`, which runs only on lone voters (`lone_voter_options`), so
  no flight and no Busy.

A host checkpoint that queues behind the close gets `closed`. It cannot spin, because the close
holds the serializer.

**Ordering of the flag and the join.** `close_now_` is stored before join_now hops to the loop,
and close_row reads and marks in one synchronous step on the loop. Either close_row sees the flag,
or join_now runs after it and finds `row_closing_`. No interleaving loses the upgrade. A third
close(now) after a join sees `row_mode_ == now` and waits for the teardown.

### Answers

1. **Q1: close(now) answers per the Contract in every state the risk named.**
   - Idle: the existing `modes` and `created` cases.
   - A deferred close in flight before its Store closes: `joined` rows 1 and 2, by value and after
     a kill -9, plus mutants flag and join.
   - After the Store closed deferred: staged (rp1), as the Contract says.
   - A leader mid-flight answering Busy: `busy`, cp1-cp3 and rp2. No record, the group released,
     the reopen replays.

   No caller misreads either answer (see Callers of close).
2. **Q2:** Busy is not reachable from close() at all, so no shutdown or destructor path can meet
   it (see "Busy cannot escape close()").
3. **Q3:** the tests check values.
   - `joined` reads the table record (`committed`) before and after a kill -9 with no
     commit_closes().
   - `busy` reads the return within 1 s of virtual time, with no error. It also reads the waiting
     checkpoint's refusal reason (`Busy`), that the table holds no `closed` record, and that every
     digest equals the replay after the reopen.

   Two checks are weaker than they could be: N2 and N3.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| N1 | no | gap | The doc table's failed-open row ("`teardown`, or `now` as above", group-close.md:30) and Ruling 3 claim a close(now) upgrades a failed open's teardown. No test reaches it, and the failed open's teardown does not hold `checkpoints_`. A joining close(now) can therefore get the serializer before `leave()` and drop its `joined` error at group.hh:463-466, because only a torn-down group rethrows it. This is the same window as durability N4. | group.hh:365-375, 451-466 | Hunt list, with durability N4: a test racing close(now) with a failed open. | joined closes take now | "" |
| N2 | no | nit | `busy` checks `status != closed`, not `== stored` (released). cp1-cp3 read `stored` with nothing staged. | group_close_mode_test.cc busy; probe 261216-040611-9ad77f | Optional: assert `stored` and `!staged_close`. | a closing group never waits on a peer | "" |
| N3 | no | nit | `joined` checks the reopen by count (`documents(id).size() == 1`), not by the document's value. | group_close_mode_test.cc joined | Optional: compare the document. | joined closes take now | "" |
| N4 | no | nit | Two doc nits in "Joined closes". "(with the first's error, if its own join failed)": the second close returns its join's Driver::close error, never the first close's checkpoint or fence error. The third row says "not reachable by a test's order", but rp1 reached it with a probe hook. | group.hh:463-466; group-close.md Joined closes | Reword. | joined closes take now | "" |
| N5 | no | gap | The Contract says "No other caller changes". A host `checkpoint()` already waiting on a flight now answers Busy when a close begins (Ruling 2). The quest's A4 and the lead's decision require this, and every current caller tolerates Busy. Still, it is a visible change to `checkpoint()`. | group.hh:1458, 1815; Ruling 2 | Lead: note it in the Contract, or accept it as A4's. | a closing group never waits on a peer | "" |

Durability N2 (a Busy close returns normally, with no record) and N3 (a learner's own stage still
waits on its source at the teardown) stand as that review wrote them. I add nothing to them.

## Not run

- No probe of close(now) racing a failed open (N1); no production host closes during an open
  today.
- No threads in cp1-cp3: the world is single-threaded. rp4 covers the off-loop hop.
- No run of Xapiand against this head. Its caller is read only.
- Session: a subagent of the lead, not a session of its own, so it has no title.
