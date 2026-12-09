# strata-close-mode review: correctness

Commit: strata:37ccc949027362f068ce19e6e2e4bdb6c4ce44d6 (37ccc949; first reviewed at faa121c9)
Verdict: APPROVE
Date: 2026-12-07

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Scope: strata:06a61d67 (pins), strata:04e9d330 (the mode on every close path), strata:faa121c9
(test and doc). The re-found pin prefix (strata:a851295b, strata:86a6fd0a) is not reviewed here.
A4 (CI at faa121c9) was still running when this review was written; it is the lead's gate.

## Evidence I relied on

- 261207-013043-b7b976 (passed, faa121c9): group_close_mode_test, all cases. Its log shows each
  mode by value: default and now commit, deferred stages, for close() and close_blocking() on the
  created, checkpointed and dirty shapes; failed open's teardown and witness close the same; the
  witness's refused open leaves the table open in both modes; a clean deferred close is 0/0/0/0.
- 261207-013046-aa84d4 (fails without, held): with `close(id_, mode|teardown)` turned into
  `close(id_)` in group.hh and witness.hh, modes fails 10 checks, one per path: close(deferred) and
  close_blocking(deferred) on each of the three shapes, commit_closes, the failed open's deferred
  teardown, and the witness's deferred close. So every path that can reach the Store has a
  fails-without check.
- 261207-013049-0894a8 (passed, faa121c9): the full suite, 150 of 150 tests. That covers the
  behavior the consensus pin changes for callers that name no mode.

## What I checked myself

Scripts: `.scratch/xapiand/review-strata-close-mode-correctness/` (`run.sh` copies
`close_mode_probe.cc` beside the test in the job's checkout, adds a target and runs it; it reuses
the test's harness).

- Probe job 261207-014712-001cee (passed, exit 0, 0 failures, at faa121c9):
  - p1: a dirty group (two writes, a checkpoint, then three more) gets close(deferred). Then one cut
    before commit_closes: a kill -9, or a power loss (`faultfs::crash`, seeds 1 to 16). The table
    holds the group `stored`, and a new process reopens it and reads every acknowledged write, a to
    e, by value. Seventeen cuts in all, every one passed.
  - p2: close(deferred), then a reopen in the same process from `closed_record()` before
    commit_closes. The reopen withdraws the staged record (table open). One more write. commit_closes
    then commits 0 records and the group stays open. A kill -9 then a new process reads a to d. A
    close made now then a new process reads a to d too.
  - p3: close(deferred) races an in-flight quorum write, then a power loss (seeds 1 to 8). The write
    was acknowledged in every run, and the reopen reads it.
  - p4 (an observation, not asserted): a close(now) that starts while a close(deferred) of the same
    group is in flight returns with the record **staged**. In the reverse order the record is
    committed. See F1.
- Code read, every Driver close call in strata (`include/`, the only place they occur):
  - group.hh:309: a failed open's teardown passes `teardown`.
  - group.hh:402: close() passes `mode`.
  - group.hh:423-424: the blocking forms forward their mode.
  - witness.hh:59 and :67 pass the mode the same way.
  - Destruction closes nothing: `~group` (group.hh:233) and `~witness` (witness.hh:32) only detach.
  - Nothing in strata calls `Driver::leave`, which is always now.
  - In consensus:ba2ab65, `close_store` is reached only from the Worker's drained close
    (worker.h:786). The Store's end releases the group without writing a record, so no path falls
    back to a default mode.
- Risk 2: consensus:ba2ab65's `close(GroupId, Close mode = Close::now)` (driver.h:493) is the
  overload the old `close(id_)` call resolved to. A Worker with no `close_mode` call keeps
  `close_deferred_ = false`. The test checks that default and now cost the same, by value
  (group_close_mode_test.cc:360-361).
- Risk 3: the doc's "writes nothing" claims are at group-close.md:16-17 and :73. The test asserts
  exact zero counts (`st->second == counts{}`, test:370). faultfs's `mutations()` counts writes,
  truncates, preallocations, syncs and namespace operations (faultfs/filesystem.h:132-133 and
  :262-264), so zero mutations is zero writes.
- Risk 4: the kill snapshot is taken after `p.close` returned and before commit_closes
  (test:537-544). In the cases with no kill, and with a kill after a close made now, the refusal
  can only come from the table's record. `closed_over_founding` finds
  `encode_closed_hard(HardState{at,1,0}, configuration)` in the manifest and `holds == false` in the
  log. The error is consensus's `decode_closed_hard` string, "stored fixed configuration does not
  match" (storage.h, RFTHARD2), checked for another configuration and for another cluster
  (test:495-500).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | no | defect | A close(now) that starts while a close(deferred) is in flight returns with the table record only staged. group.hh:379-381 promises that "Close::now commits the host's table record before the close returns". The second close waits on `checkpoints_` (group.hh:384) and returns at `torn_down()` (group.hh:385) without passing its mode. consensus upgrades joined closes to now (consensus:ba2ab65 driver.h:492, mutant `close-last-mode`), but strata never joins them. No acknowledged write is lost: p1 and p3 show the log keeps them until commit_closes. group-close.md:34-36 documents "the first close's mode" but says the second close "returns at once", when in fact it waits for the first to finish. | probe 261207-014712-001cee p4 (`OBSERVE p4, close(deferred) then close(now) racing: ... store staged`); group.hh:379-385 | Lead's or owner's call. Option 1: keep it, and make group.hh:379 and group-close.md:34 say that a close joining an in-flight close takes that close's mode. Option 2: record any now request in an atomic before `checkpoints_.lock()`, read it at group.hh:402 (`now` if any caller asked), and add a test that races close(deferred) with close(now) and expects `committed` (p4 as an assertion). That gives the same join rule as consensus, with the same window after the Store's close that consensus documents (its N1). |
| F2 | no | gap | The teardown mode of `witness::open(teardown)` (witness.hh:59) is never observable: the witness has no application recovery, so every failed open is a consensus refusal that fences the Worker first, and no record reaches the Store in either mode (test:459-473 asserts `open` for both). The mutant cannot distinguish it, and nothing reaches it today. | witness.hh:44-59; job 261207-013046-aa84d4 log (`witness, failed open, teardown now/deferred: open` in both builds) | None needed. If a witness's open ever gains a step after recovery, extend the test then. |
| F3 | no | nit | The pin moves consensus 4dedd18 to ba2ab65, so callers that name no mode do see consensus changes: a lone voter's deferred election NoOp (consensus:eca5008), and a close over a ballot or a founding record now writes a table record where the group used to be released. The strata plumbing itself changes nothing for them (risk 2). The suite at faa121c9 is the guard. | `git -C consensus log 4dedd18..ba2ab65`; suite 261207-013049-0894a8 passed 150/150 | None. The Contracts line "no caller changes behavior until it names one" holds for the mode, not for what consensus now writes. |
| F4 | no | nit | The `created` case's cut is a kill -9 (`disks::killed`, every byte kept). Power loss after a created group's close is not run. Dirty deferred closes under power loss are covered by p1 and p3. | test:162-168, :540 | Optional: a `crash(seed)` row in `created`. |

## Follow-up at 37ccc949

Verdict: APPROVE. The hand-over is race-free, and the tests assert what they asserted at faa121c9.

Scope: `git diff faa121c9 37ccc949`: CMakeLists.txt and the three group tests. The local merge of
main (7c6f95e2) is not reviewed. No probe was written: the code read below left no specific
suspicion that a run would settle.

Evidence I relied on: suite 261207-084210-915008 and test 261207-084228-4d9855 (both passed at
37ccc949, per `campaign status`), and CI run 47869705906 (headSha 37ccc949, every job green,
linux-tsan and linux-asan-ubsan included, read with `gh run view`).

What I checked:

- Pins: the CMakeLists.txt diff is journal dbd0dc4 to a2f10bf and consensus ba2ab65 to f6bc278.
  `git diff 37ccc949 main -- CMakeLists.txt` has no FetchContent line, so every pin equals main's.
  strata:73b803e1 is an ancestor of 37ccc949.
- Hand-over (group_close_mode_test.cc:127-148, lifetime_test.cc:111-132, group_catalog_test.cc:
  352-391). The driver's `run` coroutine takes the call into an inner block and converts a failure
  to a `failure` (type_index plus a std::string copy of what()) in the handler. The block ends,
  which destroys the call's task and every frame and exception it holds. Then the driver stores
  `done` with release. Main reads only `started<T>`'s `error` and `value`, which hold no exception
  object. The shared_ptr refcount that may free them on the driver is header-inlined, so TSAN
  instruments it, unlike libsupc++'s exception refcount behind the original report.
- Readers: every wait loads `done` with acquire or seq_cst before it reads `error` or `value`:
  close-mode `wait` (:162), catalog `await` (:397), `pin` (:512) and `writer` (:706), and lifetime
  `all_done` (:173) and `until`'s `x->done` (seq_cst). The pump-driven lifetime runs are on one
  thread. The exception is the message argument in F6.
- No exception is shared with main any longer. The only exception_ptr left in the three files is
  an ignored spawn-callback parameter. close_blocking's own hand-over (group.hh:751-786) already
  gives the waiter the only reference, and the test now converts it in the handler at once
  (close-mode :316).
- `caught()` runs only inside a handler: `run`, close-mode :316, and catalog :461/:473 (which
  `throw;` afterwards). A rethrow caught inside a handler does not end the outer handler, so the
  outer `throw;` still works.
- Assertions kept: the refusal messages are compared by value, as at faa121c9: close-mode :436,
  :488 and :518 (`==`), lifetime :666 and :730, and catalog :749 (`find`). faa121c9 asserted a
  type in one place only, lifetime's `is_closed`. It is now `e->type == typeid(cs::closed)`. typeid
  of the caught `const std::exception&` is the dynamic type. cs::closed is
  `struct closed : std::runtime_error` (consensus:f6bc278 driver.h:58), and no subclass exists in
  consensus or strata. So the exact match passes only for `closed` itself. It is stricter than the
  old `catch (const cs::closed&)`, and a different exception cannot pass it.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F5 | no | nit | close-mode `on_loop` rethrows a failure as `std::runtime_error(what)` and loses its type. No caller catches it by type: the test's only handlers are `run`, `caught` and close-mode :316, so a failure still fails the case with its message. | group_close_mode_test.cc:236 | None, or carry the type name in the message. |
| F6 | no | defect (pre-existing) | Four checks build their message, `what(x->error)`, as check()'s second argument. That argument is unsequenced with the `until(...)` in the first, so it can read `error` before `done` is acquired. The driver writes `error` only when a call fails, so this races only on a run that already fails. It can add a TSAN report to that failure. The same lines existed at faa121c9. | lifetime_test.cc:212, :232, :238, :283 | Optional: build the message after `until` returns. |
| F7 | no | nit | If `run` itself throws outside its try (only `caught()`'s string allocation can), `done` is never set and the error is swallowed. Threaded waits then hit their deadlines. A pump-driven lifetime wait would instead read an empty result (for example :402-403). | group_close_mode_test.cc:147 and its copies | None needed. |

## Not run

- CI (A4) at faa121c9, still running at review time.
- No sanitizer or Linux run of the probes (macOS RelWithDebInfo only).
- Power loss after a created group's close (F4).
- A crash in the middle of `commit_closes` itself (journal's staged-window rules, not this quest's).
- detent:consensus-seeds-rate-flake-2's change to contract consensus:close-mode (the journal flags
  it). The lead checks it before landing.
- Session title: this reviewer runs as a subagent, not its own titled session.
