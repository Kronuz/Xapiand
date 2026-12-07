# traceback-name-race review: correctness

Commit: traceback:c6a9178
Verdict: CHANGES
Date: 2026-12-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The code's ordering is correct; the blocking finding is the test. A2 names a mutant that relaxes
the name store, and the shipped test does not catch that mutant.

## Evidence I relied on

- 261201-162546-9bb71b (suite at traceback:c6a9178): A1.
- 261201-162549-e739cd (TSan `traceback_hooks_test` at traceback:c6a9178, no report) and
  261201-162553-7f913a (mutant traceback:1bc0199, claim CAS and pthread store both relaxed:
  4 races). Accepted for what they show: the both-relaxed mutant is caught. They say nothing
  about single relaxations, which my probes cover.
- A3 (CI 46778844064) was still running and I did not check it.

## What I checked myself

Probes live in `/Users/kronuz/code/Kronuz/traceback-wt/xapiand/traceback-name-race/.scratch/xapiand/review-traceback-name-race-correctness/`.
`probe.sh VARIANT` builds the head under TSan with `mutate.py` and runs both tests:
1. `mutate.py` adds a test hook between `dump_callstacks()`'s pthread load and its name load,
   then applies one mutant.
2. `probe_aba.cc` uses that hook to force the ABA: the same thread deregisters and re-registers
   under a fresh buffer between the two loads. Its handshake uses relaxed atomics only.
3. The shipped `traceback_hooks_test` runs 5 times.

| Job | Variant | Forced ABA (probe_aba) | Shipped churn test |
|---|---|---|---|
| 261201-163526-c690dd | head, unmutated | 3/3 clean, dump shows the new buffer | 5/5 clean |
| 261201-163532-cff16b | claim CAS `acq_rel` -> `acquire` (name store loses release) | 3/3 TSan race, probe_aba.cc:75 vs :37 | 5/5 clean (missed) |
| 261201-163539-23b1bc | dump name load `acquire` -> `relaxed` | 3/3 TSan race | 5/5 clean (missed) |
| 261201-163545-706c6b | pthread publish `release` -> `relaxed` | 3/3 clean | 5/5 clean |

Read and answered by reasoning, not by run:
1. Ordering of every field the dumper reads.
2. Slot exclusivity and leaks.
3. The null-name change.
4. Cost.

Answers to the named risks:

1. **Ordering.** At the head every path is ordered.
   - Fresh claim: the buffer write and the CAS come before the pthread release at
     traceback.cc:982, and the dump acquires pthread at :822. So the dump sees the name.
   - Re-registration (ABA): the claim CAS is `acq_rel` (traceback.cc:975-976) and the dump loads
     the name with acquire (:826). This pair alone orders the new owner's buffer. The base probe
     shows it holds.
   - Free/reclaim order: deregister releases the null name last (:1053), and the claim's CAS
     acquires it. So a new owner's pthread store follows the old owner's `pthread = 0` in
     modification order, and a slot cannot end up named but with a zero pthread.
   - errnum, snapshot and callstack frames: all atomics, each with a release count and an acquire
     count. The journal's table is right about them.
   - A claimed slot with a stale or null pthread is skipped (pthread 0). A live pthread is always
     paired with a non-null name or `?`.
   - Mixing two owners is possible: see N1. It is pre-existing and race-free.
2. **Slot ownership.**
   - Exclusive: the only way into a slot is a CAS from a null name, and deregister clears the
     name only after the pthread.
   - The extender path's double claim, which the old code had, is closed: :1024-1030 retries.
   - No slot leaks on a valid path. The one exception is `register_thread(0, name)`: see N3.
   - A null name now means "free slot". Registering with a null name stores `"?"`. Nothing reads
     the name except the dump, which printed `?` for null before, so output is unchanged (N4).
3. **Cost.** Nothing new on a hot path. The signal handler and the throw hooks are unchanged.
   - The dump's two loads become acquire: a plain `mov` on x86-64, `ldar` on arm64, and only on
     the dump path.
   - `register_thread`'s extend path adds one CAS.
   - `deregister_thread` adds one release store.
   - Registration is not a hot path.
4. **Tests.**
   - The churn test exercises reuse: each worker re-registers 4000 times.
   - It checks values: each name printed must match the bytes of its own buffer.
   - It does not catch a single relaxation. A mutant that relaxes only the name store, or only
     the name load, is a real race (forced probe 3/3) that the churn test misses in 5 of 5 runs
     (F1). The race needs a full deregister and re-register between two adjacent loads, which
     free-running churn almost never hits.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | gap | A2 asks that a mutant making the name store relaxed be reported, and the shipped test does not report it. The submitted mutant relaxes both the claim CAS and the pthread store. Relaxing only one is still a bug: the journal's ruling that either alone orders the name is wrong. Dropping only the CAS's release (traceback.cc:975-976), or relaxing only the dump's name load (:826), races on a same-thread re-registration between the dump's pthread load (:822) and its name load. The comment at :824-825 states the same wrong reasoning: the pthread acquire does not order the name on that path. | 261201-163532-cff16b, 261201-163539-23b1bc: forced probe races 3/3, churn test clean 5/5 | Add a deterministic test that forces this interleaving, for example a test-only seam between the two loads that is kept out of traceback.h (the public API must not change), as `probe_aba.cc` does. Give it two fails-without jobs: CAS `acq_rel` -> `acquire`, and name load -> `relaxed`. Correct the journal ruling and the :824-825 comment. |
| N1 | no | defect | A different thread can recycle a slot between the dump's pthread load and its name load. The dump then prints the new owner's name over the old owner's frames, and the frame counts can mix owners too. It is race-free and was in the old code. | traceback.cc:822-841 (reasoned) | Option: reload pthread after the name and print `?` if it changed. The old owner's `pthread = 0` happens-before the new owner's name, so this detects a different-thread recycle. Or keep it as a best-effort diagnostic. |
| N2 | no | gap | Relaxing the pthread publication (:982) is invisible to TSan and to the churn test. The test accepts any earlier churn name, and a relaxed publication only risks a stale name or `?`, not a race. The journal's table says it "publishes name". That is true for freshness, but it is unproven by any test. | 261201-163545-706c6b: clean on both | None needed. Freshness would need a model checker (GenMC/herd); state it as unproven. |
| N3 | no | nit | `register_thread(0, name)` now leaks the slot for good: the name is set, pthread stays 0, and `deregister_thread` never finds it. Before, such a slot stayed reusable. `pthread_self()` never returns 0. | traceback.cc:974-983 (reasoned) | Optional: return early on a zero pthread. |
| N4 | no | nit | Null name -> `"?"` is not user-visible: the dump printed `?` for a null name before, and nothing else reads the name. Safe. | traceback.cc:1013-1015, :826-829 | None. |
| N5 | no | nit | Pre-existing and out of scope, both inherent to the registry: the name pointer's lifetime is the caller's contract (traceback.h:157-158), and the broadcast's `pthread_kill` can hit a thread that has exited since it was read (:784). | traceback.h:157, traceback.cc:784 | None here. |

## Not run

- No probe of the extend-path double claim or of slot exclusivity under contention. The
  reasoning covers them, and the churn test runs the reuse path.
- No arm64 or Linux run. CI (A3) was still running.
- No weak-memory model checker for N2.
- No Debug or asserts build.
- I did not check the CHANGELOG wording beyond the entry's claims.
- Session title: I ran as a subagent, so I have no session of my own to title.

## Re-check (Commit: traceback:aec9dc2)

Verdict: APPROVE
Scope: `git diff c6a9178..aec9dc2` (traceback.cc, CMakeLists.txt, test/reuse_test.cc,
test/hooks_test.cc, CHANGELOG.md).

Evidence relied on:
- 261201-165250-fa945c: the suite at traceback:aec9dc2.
- 261201-165252-ea606f: TSan run of the forced-reuse test and the churn test at traceback:aec9dc2.
  Both pass with no report.
- Three fails-without mutants. Each differs from traceback:aec9dc2 by exactly the one intended
  line of traceback.cc (I diffed each), and each dies for the intended reason:

| Job | Mutant commit | Mutation | How it dies |
|---|---|---|---|
| 261201-165256-67ed4e | traceback:8a1aa2c | claim CAS `acq_rel` -> `acquire` | exit 134, TSan race: same-thread case, read at reuse_test.cc:178 vs worker write :84 |
| 261201-165300-d21743 | traceback:b0e6d1e | dump name load -> `relaxed` | exit 134, the same TSan race |
| 261201-165304-a532e4 | traceback:18596ce | `same_owner = name != nullptr` (no pthread reload) | exit 134, `CHECK failed at line 169: during.empty()` |

I ran no new probe. These jobs are the forced interleavings my probes used, now in the suite.

Answers:
1. **The seam cannot reach a consumer build.**
   - `TRACEBACK_TEST_SEAMS` is a PRIVATE definition on `traceback_hooks` (CMakeLists.txt:170).
     That target exists only when traceback is the top-level project.
   - The consumer target `traceback` never gets the definition, and traceback.h does not
     mention it.
   - Xapiand's CMake does not define it.
   - The only way in is a consumer defining the macro by hand.
   - The cost inside the test library is one null check of a function pointer (traceback.cc:774-779, :832-836).
2. **N1's skip loses no live slot.** `same_owner` (traceback.cc:863) is false only when the name
   is null or the reloaded pthread differs from the one loaded first.
   - A live owner cannot have a null name: the claim CAS sets the name before the pthread is
     published, and a null registration stores `"?"`.
   - A live owner's pthread changes only through its own `deregister_thread()`, which zeroes the
     pthread first. So a skip means the owner deregistered during the read.
   - That ordering reaches the reload: a name loaded with acquire, whether null or the next
     owner's (claimed by acq_rel CAS after the old owner's null store), makes the old owner's
     `pthread = 0` visible to the reload. The comment states this correctly.
   - A thread that claims the slot mid-dump is left out of that dump. It registered after the
     broadcast and was never signalled. reuse_test.cc case 2 checks that the next dump names it.
   - A same-thread re-registration is still printed, under its new name (case 1).
3. **Each mutant dies.** See the table: both single-relaxation mutants from F1, and the N1 reload
   mutant.

Findings:

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | no | resolved | Forced-reuse test added, with fails-without jobs for both single relaxations. The comment is corrected. | 261201-165256-67ed4e, 261201-165300-d21743 | None. |
| N1 | no | resolved | Changed-owner slots are skipped. | 261201-165304-a532e4 | None. |
| R1 | no | nit | The skip is exact for the name but best-effort for the frames. The callstack/snapshot element loads are relaxed, and the reload at :863 is relaxed with no acquire fence before it, so on arm64 an element read from a new owner can still pass the check. Result: wrong addresses symbolized in a diagnostic, with no undefined behavior. | traceback.cc:842-863 (reasoned) | Option: `std::atomic_thread_fence(std::memory_order_acquire)` before the reload, or keep as is. |
| R2 | no | nit | Two complete turnovers between the loads (A, then B, then A again) pass the reload and print B's name over A. It needs two full deregister/register cycles inside the window. | traceback.cc:829-863 (reasoned) | Option: reload the name as well, or keep as is. |

N2 to N5 from the first review are unchanged and non-blocking.

Not run in the re-check:
- No arm64 or Linux run (CI, A3).
- No probe of R1 or R2.
- I did not re-read the churn test beyond its changed acceptance of `?`: hooks_test.cc:154-165
  now rejects `?`, which is right, since no churn thread registers with a null name.

## Re-check (Commit: traceback:1335cbe)

Verdict: APPROVE
Scope: `git diff aec9dc2..1335cbe` (traceback.cc, test/hooks_test.cc, CHANGELOG.md). The review
file was missing from the journal worktree, so I copied it from the home checkout before appending.

Evidence relied on:
- 261201-182203-18ce3a: the suite at traceback:1335cbe.
- 261201-182205-b1a21d: TSan run of the reuse and churn tests at traceback:1335cbe, both clean.
- The fails-without jobs from the aec9dc2 re-check still stand: 261201-165256-67ed4e,
  261201-165300-d21743 and 261201-165304-a532e4. The lines they mutate (the claim CAS, the name
  load and the pthread reload) and test/reuse_test.cc are unchanged in this diff.
- I ran no probe.

Answers:
1. **The errno guard covers every exit and adds no unsafe call.**
   - `keep_errno` is the first statement of `collect_callstack_sig_handler` (traceback.cc:696-701),
     so it saves errno before `sysconf`, `mincore` or `backtrace` can run.
   - The handler leaves only two ways: the `return` once it finds its slot, and falling off the
     end. The destructor runs on both. The handler has no `longjmp`, `abort` or `throw`.
   - Reading and writing `errno` in a signal handler is the standard pattern (POSIX); it adds no
     call beyond the thread-local errno accessor.
2. **The test change still forces what A2 needs.**
   - The forced interleavings that kill the A2 mutants are in test/reuse_test.cc, which this diff
     does not touch.
   - The churn test still frees and reclaims slots and checks each name against its buffer. Each
     registration now stays live for at least 50 µs on a deadline instead of `sleep_for`.
   - The 60 s abort fires only on a stall, and prints each churner's progress.

Findings:

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| E1 | no | gap | The errno fix's test (`CHECK(errno == EDOM)` in `test_junk_frame_register`, hooks_test.cc:234-238) runs only on Linux x86-64 and arm64. Both jobs above ran on macOS, where it is compiled out, so no job shows the test failing without the guard. Linux CI passing shows only that it holds with the guard. | hooks_test.cc:217-241 `#if defined(__linux__) && ...` | Option: cite the earlier Linux TSan report of the handler clobbering errno as the fails-without evidence, or run the test once on Linux with the guard removed. |
| E2 | no | nit | The 60 s stall abort is a wall-clock bound. On a heavily loaded runner it could fire on a slow run that was not hung. Local TSan churn runs took a few seconds. | hooks_test.cc:194-205 | Keep, or scale the bound by build type. |

Not run in this re-check:
- No Linux or arm64 run. CI was still running.
- No probe of the deadline loop's timing.
