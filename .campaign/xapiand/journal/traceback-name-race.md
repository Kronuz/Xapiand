# traceback-name-race: journal

State: fixing the Linux non-sanitizer traceback_hooks hang (CI 46782675819); diagnostic at traceback:66d0bba
Quest: .campaign/xapiand/quests/traceback-name-race.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

CI run 46782675819 at traceback:aec9dc2: `traceback_hooks` hangs on every Linux non-sanitizer row
(x86_64 gcc, arm64 gcc, x86_64 clang); Linux TSan/ASan and macOS pass; main (traceback:ee5debb)
is green. Those rows alone build TRACEBACK_THROW_HOOKS (malloc/free/__cxa_throw interposition)
and run test_throw_hooks; they also deliver SIGUSR2 for real (TSan defers it to safe points).

Reasoned so far: no unbounded loop in the branch's code (register_thread's retry is bounded by
the cap; dump loops are bounded); churn workers never hold a lock or malloc when signalled, and
only main dumps. Not yet located.

Diagnostic pushed as traceback:66d0bba (temporary, test/hooks_test.cc only): phase markers on
stderr, and a 45 s watchdog that prints the phase, the churn progress, every thread's /proc
stat/wchan/syscall, a gdb or eu-stack backtrace if the runner has one, and in-process stacks
via SIGPROF, then exits 3, so ctest --output-on-failure shows it.

## Next

1. Read the CI log of the run at traceback:66d0bba: the phase (dumper, churn, junk or throw)
   and the blocked threads' stacks name the cause. Expected: phase churn or throw, with a
   thread parked in a futex (wchan futex_wait_queue) under the SIGUSR2 handler or the
   interposed allocator.
2. Fix the cause with a test that hangs or fails without it; revert the diagnostic; push once.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261201-165250-fa945c |
| A2 | 261201-165252-ea606f; fails without: 261201-162553-7f913a, 261201-165256-67ed4e, 261201-165300-d21743, 261201-165304-a532e4 |
| A3 | CI at traceback:aec9dc2 (running at handoff) |

Round 2 at traceback:aec9dc2: 261201-165252-ea606f ran the reuse test (both cases) and the churn
test (1953 dumps, 7384 names) under TSan with no report: F1 confirmed. Mutants:
261201-165256-67ed4e (CAS acquire) and 261201-165300-d21743 (name load relaxed) 1 TSan race each,
exit 134; 261201-165304-a532e4 (no reload) CHECK failed, reuse_test.cc:169.

Round 1 (traceback:c6a9178, superseded): A1 261201-162546-9bb71b, A2 261201-162549-e739cd,
both-relaxed mutant 261201-162553-7f913a (TSan reported). The reviewer's probes
261201-163532-cff16b (CAS acq_rel -> acquire) and 261201-163539-23b1bc (name load relaxed)
failed as intended: the forced ABA caught both, the churn test missed both (F1).

Local iteration (not evidence), round 2, macOS x86-64 TSan: head clean on reuse and churn tests;
reuse test at cas-acquire and name-load-relaxed: 1 TSan race each, exit 134; at no-reload: the
recycle case shows the newcomer's name 'n' over the old owner's slot, CHECK fails.

## Messages

- Lead's round-2 message (review F1, ruling fix, N1): done in traceback:aec9dc2; see Result and
  Rulings. N2 and N3 left to the lead as asked.

## Result

`ThreadInfo::name` is `std::atomic<const char*>` and is the slot's claim: a null name marks a free
slot; `claim_slot()` takes it by a CAS (acq_rel) on the name, zeroes the counts relaxed, and
publishes `pthread` with release. `dump_callstacks()` loads `pthread` and `name` with acquire,
reads the slot's fields, then reloads `pthread` (relaxed) and leaves the slot out if the owner
changed or the name is null (N1). `deregister_thread()` clears counts, then `pthread` (release),
then `name` (release), which frees the slot.

Tests: `test_name_churn` in test/hooks_test.cc (free-running churn, value checks);
test/reuse_test.cc (F1) forces the reuse through `traceback::test::between_loads`, a hook between
the dump's pthread and name loads compiled only with TRACEBACK_TEST_SEAMS, which CMakeLists.txt
defines for the test library `traceback_hooks` alone: case 1, the same thread re-registers under
a fresh buffer (TSan proves the CAS-release/name-acquire pair); case 2, another thread claims the
freed slot (the dump must leave it out). CHANGELOG 2026-12-01.

## Fields the dumper reads from another thread's slot (the class)

| Field | Writer | Reader (dump_callstacks) | Ordering |
|---|---|---|---|
| pthread | claim_slot (release), deregister (release) | acquire (was relaxed) | publishes name and zeroed counts |
| name | claim_slot CAS acq_rel, deregister release | acquire (was plain) | fixed: was a plain field |
| errnum | claim_slot relaxed (published by pthread), dumpers' pthread_kill result release, deregister release | acquire | atomic; dumpers race benignly on it |
| snapshot_frames / snapshot[] | callstacks_snapshot: relaxed elements, release count | acquire count, relaxed elements | ordered; a concurrent snapshot can mix rounds (atomics, no race) |
| callstack_frames / callstack[] | signal handler on the owner: relaxed elements, release count | acquire count, relaxed elements | ordered |
| req | handler release | seq_cst load | ordered |

callstacks_snapshot() and the broadcast loops load `pthread` relaxed; they read only atomics
with their own acquire and never the name, so they stay as they are.

## Rulings I made

- Name-as-claim instead of "atomic name stored after the CAS": the old reuse path published the
  pthread by CAS and wrote the name after, so a dump could see a live slot without its name; the
  outcome asks for the store to happen before the publication. Claiming by the name's CAS lets the
  pthread release store be the single publication.
- Same class, fixed here: a reuser scanning [0, high) could CAS-claim the slot an extender had
  just reserved by fetch_add (pthread still 0) and both owned it. Both paths now claim through
  claim_slot(); an extender that loses its fresh slot scans again.
- A null name registers as "?", the string the dump already printed for it (the claim needs a
  non-null name). traceback.h's API is unchanged.
- Corrected (review F1): relaxing one of the two publishing operations is a bug. A same-thread
  re-registration between the dump's pthread load and name load leaves the pthread value
  unchanged, so only the claim CAS's release paired with the name load's acquire orders the new
  buffer; the pthread acquire (from the earlier registration) does not. The earlier ruling that
  either one alone orders the name was wrong, and so was the comment at the name load; both are
  fixed. Three mutants now: CAS acq_rel -> acquire, name load -> relaxed (TSan), no reload (value
  check).
- The claim's count stores stay relaxed: a release there would let a dump's frame-count acquire
  order the buffer in TSan's model and hide the single-CAS mutant, while the C++ model would still
  allow the race. The pthread release publishes them.
- N1's reload is relaxed: a name the next owner claimed, or a null one, is read with acquire and
  happens after the old owner's `pthread = 0`, so the reload sees the change; an acquire reload
  would again sync with the newcomer's pthread store and hide the CAS mutant from TSan. Residual:
  a dump that reads only the next owner's relaxed zero counts with the old name prints the old
  name with no frames; nothing else mixes.
- Outside the file set: CMakeLists.txt gains TRACEBACK_TEST_SEAMS on `traceback_hooks` and the
  `traceback_reuse` test (5 lines). The lead's instruction ("a macro the test target defines")
  needs it; the lead widens the file set or rules otherwise.
