# traceback-name-race: journal

State: waiting on jobs 261201-182203-18ce3a 261201-182205-b1a21d
Quest: .campaign/xapiand/quests/traceback-name-race.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 3 (Linux CI hang) fixed at traceback:ba46496. Cause, from the diagnostic run 46792173997
at traceback:66d0bba (all three Linux release rows: phase churn, 1.15 M dumps in 45 s, a
churner 7 to 49 rounds short, its thread in nanosleep with wchan hrtimer_nanosleep): the test,
not the library. The dumper signals every registered thread about every 40 us; a nanosleep
interrupted more often than its timer slack (50 us) restarts with the slack added to what remains
(the kernel reports the remaining time to the hard expiry), so a registered churner's 50 us
sleep_for never ends and the dump loop waits on it forever. Sanitizer rows dump slower than the
slack, and macOS has no such restart, so only the Linux release rows hung. Fix: churners hold each
registration by yielding until a steady_clock deadline; the dump loop aborts after 60 s, printing
each churner's progress, so a stall fails instead of hanging. The diagnostic watchdog is dropped.
Proof: the failing runs 46782675819 (aec9dc2) and 46792173997 (66d0bba) are the before; CI at
traceback:ba46496 is the after (Linux only; it does not reproduce on macOS).

Then CI 46792654860 at traceback:ba46496: the three Linux release rows passed (the hang is gone);
linux-tsan failed with "signal handler spoils errno" in collect_callstack_sig_handler: the
handler's mincore() probe (ENOMEM on an unmapped frame) or backtrace() can change errno, and
the churn workers, no longer in nanosleep, now take the signal outside a blocking call. A library
defect present on main (the handler never kept errno), exposed by the test change; fixed at
traceback:1335cbe (save errno on entry, restore on return). Test: the Linux junk-frame test sets
errno before each direct handler call and checks it after (its unmapped frame makes mincore()
fail). Linux only: CI is the proof. Seen in passing, not investigated: on macOS a direct handler
call with an unmapped frame register segfaulted, so frame_is_mapped() may not guard unmapped
frames there (the junk test is Linux-only); the lead's to file.

## Next

1. Read A1 261201-182203-18ce3a and A2 261201-182205-b1a21d at traceback:1335cbe, and its CI (A3).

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
- Fixed in scope: the handler's errno (above), same class as the dump's async-signal safety;
  recorded here because it was present on main.
- Outside the file set: CMakeLists.txt gains TRACEBACK_TEST_SEAMS on `traceback_hooks` and the
  `traceback_reuse` test (5 lines). The lead's instruction ("a macro the test target defines")
  needs it; the lead widens the file set or rules otherwise.
