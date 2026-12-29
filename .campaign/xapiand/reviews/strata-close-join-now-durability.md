# strata-close-join-now review: durability

Commit: strata:f7b035b4e65af86704d05a27b8777880c34d0e6e
Verdict: APPROVE
Date: 2026-12-15

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Lens: durability, concurrency included. Diff reviewed: strata:0bb64589...f7b035b4 (group.hh,
group_close_mode_test.cc, docs/mechanisms/group-close.md).

## Evidence I relied on

- 261215-200649-362d83: every group_close_mode case at f7b035b4, including `joined` (both rows
  committed, and after a kill -9 with no commit_closes()) and `busy` (four variants, close(now)
  returns after 1 ms virtual). 261215-200723-24355b: the same under TSan.
- 261215-200725-5f8b6f: the suite.
- Fails-without: 261215-200656 (prefix, joined), 200659 (prefix, busy), 200701 (flag), 200704
  (join), 200706 (rethrow), 200709 (done), 200711 (wake), 200714 (catch). Each mutant removes one
  step (`mutant.sh` in the contributor's scratch), so each step of both mechanisms has a test that
  fails without it.
- I did not check CI 49715647082. The lead says it is red only on main's flakes
  (group_build_wait_inline, parallel_ingest), which strata-main-flakes carries.

## What I checked myself

All probes ran in one job, 261215-230214-25bb64 (exit 0, `group_close_mode review: ok`). It made
one ASan+UBSan build at f7b035b4, with a probe-only `after_row_hook` added after `close_row` in
`close()`. The scripts are `.scratch/xapiand/review-strata-close-join-now-durability/probe.sh` and
`probes.inc` in the home checkout.

- rp1 (Q1, third arrival; Q2): a close(now) that starts after the deferred close's Driver::close
  returned, in two cases. The first starts before the first close's teardown, through the hook.
  The table is already `staged` at that point. The second starts after the first close returned.
  Both close(now) calls return without error, with the record `staged`. After a kill -9 with no
  commit_closes(), the table holds the group `open`. The reopen serves the write and closes now.
- rp2 (Q3): busy's setup with a power cut instead of a clean stop, seeds 1 to 4, both variants.
  close(now) returns at once and the table is not closed (released). Every node settles unfenced
  and every digest equals the replay. The reopened leader applies 12, against 11 at the close,
  with 0 installs, so it recovered from its own log and not from a peer's image.
- rp3 (Q3): the learner's pin fetch answered from round 0, 1, 2, 3, 5 or 8 after close(now)
  starts, seeds 1 and 2. The close returns in 1 round every time, with no error. The flight then
  completes against the closed leader, the leader reopens, and every digest equals the replay.
- rp4 (Q4): 300 iterations under ASan. Each runs a deferred close on the loop and a close(now)
  started on a third thread (the hop into `join_now`), in either order, with a random 0-400 µs
  delay. The results: 300 committed, 0 staged, 0 errors, no hang, no ASan or UBSan report. The
  group always leaves the table, and after a kill -9 every reopen serves the write.
- By reading the code:
  - No lost wake. `close()` stores `closing_` and then takes `mu_` in `wake_publication`
    (group.hh:452-453). `release_awaiter::await_suspend` rechecks `done()`, which includes
    `closing_`, under the same `mu_` before it parks.
  - `row_closing_` and `row_mode_` are touched only on the loop: `close_row` runs after
    `schedule_on` (group.hh:373, 484) and `join_now` hops first (group.hh:831).
  - A join that meets a row Driver::close already finished gets success at once (consensus
    pinned f6bc2785, driver.h:510). No double close follows: the second close sees `torn_down()`
    (group.hh:464).

Answers to the four questions:

1. The record is committed, by value and after a kill -9, for a now that arrives before the row's
   close (flag, `joined` row 1) and for one that arrives during it (join, `joined` row 2). For a
   now that arrives after the deferred close's Store closed, the record stays staged (rp1). That
   case is ruled in N1.
2. Ruling: acceptable, and not F1. F1 lost the upgrade for the whole time the first close was in
   flight, including its checkpoints, when an upgrade is still possible. What remains is only the
   time after the Store closed deferred. Consensus behaves the same there:
   - a join after `close_store` takes the Store's mode (consensus lazy-noop.md:127-131);
   - a Driver::close of a group already gone returns success at once (driver.h:510).

   The journal has no per-group commit of a staged record. No write is lost (rp1). F1's own
   option 2 named this window.
3. A Busy close loses nothing and reorders nothing. The group is released, its log kept, and the
   reopen replays it in full on its own after a power cut (rp2). Busy cannot repeat forever:
   - the close's own retry rethrows at once (group.hh:1458; mutant `rethrow`);
   - a host checkpoint answers Busy and then waits on the serializer;
   - `pinning_checkpoint` starts nothing once `closing_` is set.

   The flight completing at any round of the close changes nothing (rp3).
4. No lost wake, no double close and no use after free were found (rp4 under ASan, and the code
   reading above).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| N1 | no | gap | A close(now) that arrives after a deferred close of the group closed its Store returns success with the record staged. This holds before the first close tears down and after it returns. After a kill -9 the table holds the group open, and the log keeps the write. The quest's Contract says "committed, whether or not another close of the group is in flight", with no condition. group.hh:448-450 and group-close.md (Joined closes, third row) say "before the Store closes". | probe 261215-230214-25bb64 rp1; group.hh:451-466, 831-835 | Lead: make the Contract say what was built ("before the Store closes", as consensus's rule does). Owner's option, not blocking: return a distinct answer when a close(now) finds the record staged, or keep today's behavior. | joined closes take now | "" |
| N2 | no | nit | A close(now) refused Busy returns normally with no table record: the group is released, not closed. The caller cannot tell this from a committed close. The data is safe: after a power cut the reopen replays its own log (rp2). Hosts whose batching assumes "now means a record" should read group-close.md "A closing group never waits on a peer". | probe rp2; group.hh:478-479 | Not blocking: the owner can choose to surface the release to the caller, or keep it. | a closing group never waits on a peer | "" |
| N3 | no | gap | Site (c) from the journal is open. A learner's install stage in flight makes the teardown's `chore_idle` wait for the source's fetch, so a closing learner can still wait on a peer until the fetch deadline. A4's text (the checkpoint's Busy) is met, but the lead's decision ("a stop never waits on a peer") is not met for learners. | journal "Left open, for the lead"; group.hh:857-858 | Lead: carry it in a quest (stage cancel on close), or rule it bounded. | a closing group never waits on a peer | "" |
| N4 | no | nit | A failed open's teardown (group.hh:365-375) does not hold `checkpoints_`. A close(now) racing it can pass `torn_down()` and run `close_row` and `leave()` a second time. The pre-fix close had the same body, and ruling 3 leaves it untested. I did not probe it. | group.hh:365-375, 463-466 | Hunt list, if a host can close during an open. | one teardown per group | "" |
| N5 | no | nit | rp3's window is narrow: the close returns within one world round, so the flight completes during the close only at round 0. | probe rp3 | none | | "" |

## Not run

- No TSan run of my own. rp4 ran under ASan, because I suspected no race: the fields the new code
  shares across threads are atomics or are touched only on the loop. The contributor's TSan job
  covers the deterministic rows.
- No probe of close(now) racing a failed open (N4), or of a learner closing during its stage
  (N3).
- The window inside consensus itself (Store closed, Driver still waiting on IO): read from
  consensus, not probed. rp1 probes the strata side of the same window.
- CI 49715647082 is the lead's to check.
