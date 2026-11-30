# strata-applied-term review: durability

Commit: strata:2ef1b921630a0e7e53dd6672712879ff085dcc57 (reviewed range strata:f5645094..2ef1b921)
Verdict: APPROVE
Date: 2026-11-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

None yet: every contributor job at this commit (build-test 261130-115408-20e841, value tests
261130-115423-bf62d3, the ten mutants 261130-115427-44370c to 261130-115503-032340) was still
queued or running when I finished. A1 and A2 stand on those jobs and CI; this verdict covers the
durability questions, which my own run below answers. My local run also passed the contributor's
`applied_term_cases` ("applied term: ok"), which is not a substitute for their job.

Fixtures: `test/fixtures/manifest_log/pre-term/*` are byte-identical to the f5645094 fixtures
(compared blob ids, all ten), so the 0x8000'0008 read is checked against real old bytes rather
than bytes the new encoder wrote.

## What I checked myself

Probe: `.scratch/xapiand/review-strata-applied-term-durability/run_probe.sh` (+ `probe.inc`), which
patches a checkout's test/index_test.cc with `review_probes()` and runs `index_test review`. I
submitted it as job 261130-121111-698c0c, then cancelled it because it was queued behind the
quest's 11 serialized jobs. I ran the same script locally under `quiet light review-applied-term`
on a `git archive` export of 2ef1b921
(`~/.scratch/xapiand/review-applied-term/run-local.sh`, log `probe.log` there), and it passed:

- P1, crash coverage: the contributor's 240-seed crash loop reaches both pairs on both paths:
  append first=48 second=72, rollover first=66 second=54. Every open is one pair whole.
- P2, rollover drops the edit that last carried the term: term 5 written once, 200 same-term
  commits until the log rolls (commit 201); the new log's snapshot holds term 5 with 0 edits;
  reopen gives ((201,1), 5).
- P3, open at an older generation (fallback): head is that generation's pair ((1,1), 2); a later
  entry at term 3 commits, and reopen after the forced rollover gives ((2,1), 3).
- P4, checkpoint() and release() carry the pair: ((2,1), 4) after an empty transaction between
  them, through a reopen.
- P5, a pre-term log opens at term 0; two termed commits roll it to 0x8000'0009 and reopen at
  ((3,1), 7).

Read, against the risks named:

1. Same edit on every path. `target_scalars` (index_commit.hh:76-85) reads `cur_.applied` and
   `cur_.applied_term` together; `commit_files` is the only writer, and every caller reaches it:
   commit, flush (inside commit), merge publish, checkpoint, release, install
   (index_checkpoint.hh:98) and the fallback open (index_open.hh:380). `edit_now` diffs against `m_`,
   which `files::apply` keeps equal to the replayed head (index_commit.hh:126-134, 327). A
   rollover snapshot (`state_now`) writes all 15 scalars, and `commit_empty` copies `m_` whole. One
   framed record therefore holds both values or neither.
   `cur_.applied` moves without the term only in `replay_log`'s `drop_run` (index_turns.hh:158) and
   `join`'s reference parameter (index.hh:495, 517). Both are logged-index paths, which keep term 0
   (note N1).
2. A1b on this branch: no non-test caller passes a term. The group here still calls the
   two-argument apply (group.hh:905). On strata-journal-behind, `apply_entry` passes `e.index`
   with `e.term`, and `capture_work` writes at `applied_` with `applied_term_`. The two are
   assigned together in `apply_entry` and from one bundle in `adopt`/`adopt_damaged`, so `at` and
   `term` come from one entry. Install reads its pair from one source generation
   (`read_generation`).
3. Lower term throws before any change (index_apply.hh:12, before `flush_point`). Install bypasses
   the check, so an older or lower-term generation still installs. Committed entries are never
   truncated, so a group's apply never meets a lower term at a new position. In the consumer,
   `write`'s catch retries the throw and fences on the third.
   An old reader refuses 0x8000'0009 (`unsupported_index`; recover has no fallback past the newest
   log). A new binary never appends to a 0x8000'0008 log (`lr.version != files::version` owes the
   rollover, index_open.hh:362; P5).
   Term 0 is never mistaken for a real term at the gate. `retains_suffix` compares terms exactly
   (consensus:deb12f7b include/consensus/core.h:330), and `valid_entry` refuses any entry of term 0
   (core.h:664), so (P, 0) with P > 0 is always refused and only (0, 0) matches an empty base.
4. Install replaces the position and the term together. It can move both back (the test's
   (12,7) to (9,4)), but no path gives an already-applied position a different term without
   also replacing the content.

## Findings

| ID | Blocking | Kind | file:line | Finding | Probe | Fix |
|---|---|---|---|---|---|---|
| N1 | no | nit | include/strata/core/index_apply.hh:12, index_turns.hh:158 | "A logged index writes 0" is a convention, not a check. An explicit-position apply with a term on a logged index would record it, then `drop_run` moves the position without it and the reopen's two-argument replay throws. No caller does this. | read | Optionally refuse `term != 0` when `logged_`. |
| N2 | no | nit | include/strata/core/index_apply.hh:12 | Two positions of one log index ({i,1}, {i,2}) are accepted with different terms, which a Raft entry cannot have. Groups use count 1 only. | read | Optionally refuse a term change within one index. |
| N3 | no | gap | strata-journal-behind group.hh:1272-1276 | An index at P > 0 with term 0 (a pre-term log, or one written by the two-argument apply) is always refused at the gate, which is safe. The message it shows is "another history; replace this member". Formats stay open until release, so no deployed index meets this. A clearer message is the consumer's call. | read | Owner's or the consumer's choice: keep it, or name "term unknown" in the refusal. |
| N4 | no | nit | test/index_test.cc (crash loop) | The crash loop does not assert that it reaches both pairs. It does reach them (P1), but nothing keeps it that way. | P1 | Optionally CHECK that both outcomes occur on each path. |

## Not run

The contributor's jobs (build-test, value tests, ten mutants) had no result while I reviewed, and
I did not rerun the mutants. CI on any platform. No sanitizer build. No group-level (journal-behind)
test with this core: the consumer quest owns that. I ran no crash model beyond P1's 240 seeds and
P2-P5, all on faultfs on macOS arm64.

This review ran as a subagent, not a session titled `xapiand · reviewer strata-applied-term
durability`.

## Re-check

Commit: strata:988343021861 (reviewed diff strata:2ef1b921..98834302: N1 and N2)
Verdict: APPROVE
Date: 2026-11-30

### Evidence I relied on

At this commit, build-test 261130-123012-8a6c50 passed, the 12 mutants were all killed
(logged-term-accepted 581d20 and same-index-other-term efd5ac among them), and my P1-P5 rerun
81a13d passed. I did not rerun any of them.

### What I checked myself

Probes are in `.scratch/xapiand/review-strata-applied-term-durability-recheck/`. Each script
patches `test/test_reopen_damaged.cc` and builds it under ASan+UBSan.

- Job 261130-135803-55eb7f (`run_probe.sh`) passed with 0 failures and no sanitizer report.
  - R2, a correct log is never refused:
    - A fresh index (applied {0,0}, term 0) takes `capture_work`'s empty transaction at {0,1}
      term 0, then entry {1,1} at term 1.
    - A re-apply at {1,1} term 1 is `skipped`, does not throw, and leaves the value unchanged.
    - A fresh index's first entry at {1,1} term 5 is accepted.
    - After an install at ({9,1}, 4), {9,1}/4 is skipped and {10,1}/4 is accepted.
  - Log index 0 never meets refusal 2 with a nonzero term. Consensus's first entry is
    `base_index_ + 1`, so entry 0 never exists (consensus:deb12f7 include/consensus/core.h:219,
    334, 658). `valid_entry` refuses term 0. In the consumer, the group's indexes are not logged
    (no `log`/`logged` in strata-journal-behind's include/strata/group/), and it applies only at
    count 1 (group.hh:949, 1134), so `at.index == applied.index` with `at > applied` cannot occur
    there.
  - R3, each refusal changes nothing, with and without `defer_io`. The three refusals throw:
    {5,2}/7 (another term), {}/7 (no position) and {6,1}/5 (lower term). Head, keys and
    `uncommitted()` are unchanged afterward. Another thread's apply then succeeds, so the lease was
    released. Commit and reopen give ({6,1}, 6) without the refused key.
  - Read: both refusals sit after `writer_scope` and `live()`, before `turn_guard`, `flush_point`,
    the fence and the logged-path assert (index_apply.hh:17-22). `writer_scope`'s destructor only
    releases the lease, plus `check_in` when not deferred, as on any return. `replay_log` and
    `replay_one` call the two-argument apply (index_turns.hh:201), so a logged replay passes
    term 0 and never meets either refusal while the term stays 0.
- R1, in the same job: install a termed generation into a logged index. The install is accepted,
  and the logged index then holds term 3 (N5).
- R4: a process death after that install, with turn-log batches past the installed position.
  - Job 261130-143429-9c8f57 (`run_probe_r4.sh`, this commit) fails at reopen with "the turn log's
    group holds another index's checkpoint".
  - Job 261130-144259-a1df2d (`run_probe_r4_base.sh`, the pre-quest base strata:f5645094, no term
    argument) fails the same way.
  - The term refusal is never reached. Root cause: install adopts the source's UUID and position
    into a logged index (index_checkpoint.hh:85-89), which predates this quest. The R4 jobs are its
    fails-without evidence (N5).
- Tests check values. The new cases check the head pair and that the refused key is absent after
  each throw. The {5,2}/6 accept reopens at ({5,2}, 6). The logged case checks `head_of` against
  the pre-throw pair. The crash loop now asserts that each write path reaches both pairs (closes
  N4). The two new mutants are killed.

### Findings

| ID | Blocking | Kind | file:line | Finding | Probe | Fix |
|---|---|---|---|---|---|---|
| N5 | no | pre-existing | include/strata/core/index_checkpoint.hh:85-89; docs/mechanisms/applied-term.md:19-21 | `install()` into a logged index adopts the source's UUID, position and term. A process death before the next commit then fails the reopen ("another index's checkpoint"), and turn-log batches at or below the installed position would be skipped. At this commit, the logged index also holds term 3 and its position moves back from {9,1} to {4,1} on the next logged apply. That falsifies the new doc line "a logged index records term 0 ... never meets a recorded one". The base strata:f5645094 fails the same way, so this quest did not introduce it, and no caller installs into a logged index. | R1 55eb7f; R4 9c8f57, base a1df2d | Lead's routing (a hunt or another quest): refuse `install()` on a logged index (or define it), with R4 as its fails-without test. Then the doc line is true as written. |
| N6 | no | nit | test/index_applied_term_mutants.py | No mutant drops the standalone clause (`at == files::position{}`). The standalone case's `CHECK(throws(...))` should kill one, but no run shows it. | read | Optionally add the mutant. |

N1, N2 and N4 are closed by this diff. N3 stands as written.

### Not run

No CI, no TSan (no concurrency question arose; R3's second thread only checks that the lease was
released), and no group-level run with this core. I did not rerun the mutants or the suite.

This re-check ran as a subagent, not a session titled `xapiand · reviewer strata-applied-term
durability`.
