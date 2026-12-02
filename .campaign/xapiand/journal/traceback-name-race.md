# traceback-name-race: journal

State: ready for review
Quest: .campaign/xapiand/quests/traceback-name-race.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 code done at traceback:c6a9178 (quest/xapiand/traceback-name-race). Mutant commit
traceback:1bc0199 on local branch mutant/traceback-name-race-relaxed (claim CAS and pthread
publish relaxed).

## Next

1. Correctness review (lead launches it); CI run 46778844064 on the pushed head is A3.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261201-162546-9bb71b |
| A2 | 261201-162549-e739cd; fails without: 261201-162553-7f913a |
| A3 | CI run 46778844064 at traceback:c6a9178 (queued at handoff) |

A2 at the head: 2215 dumps checked 8437 churn names, no TSan report. Mutant at traceback:1bc0199:
exit 134, 4 TSan races (main's read of a churn name buffer vs churn_worker's write).

Local iteration (not evidence), macOS x86-64 AppleClang TSan, build-tsan: fix clean (2598 dumps,
7650 churn names checked, 0 warnings); mutant reported 4 races (buffer write in churn_worker vs
the dump-side read); original code ee5debb reported the plain `name` race at traceback.cc:825 vs
:1001. A first test version formatted names with snprintf and deadlocked under TSan on macOS
(locale lock vs SIGUSR2); the test writes names by hand now.

## Result

`ThreadInfo::name` is `std::atomic<const char*>` and is the slot's claim: a null name marks a free
slot; `claim_slot()` takes it by a CAS (acq_rel) on the name, zeroes the counts relaxed, and
publishes `pthread` with release. `dump_callstacks()` loads `pthread` and `name` with acquire, so
a dump that sees a live pthread sees its name (or `?` if a concurrent deregister cleared it).
`deregister_thread()` clears counts, then `pthread` (release), then `name` (release), which frees
the slot. Test: `test_name_churn` in test/hooks_test.cc. CHANGELOG 2026-12-01.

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
- The mutant makes both publishing operations relaxed (the claim CAS and the pthread store):
  either one alone still orders the name for the dump (acquire on both loads), so relaxing one is
  not a bug.
