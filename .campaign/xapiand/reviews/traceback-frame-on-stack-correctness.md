# traceback-frame-on-stack review: correctness

Commit: traceback:8a6646358631 (8a66463586315cebb38c9d4507aab7976dd56255)
Verdict: APPROVE
Date: 2027-01-01

## Evidence I relied on

None terminal yet. At review time every evidence job of the round was still queued:
270101-201746-72b164 (macOS Release ctest), 270101-201749-2e9fbb (mincore mutant traceback:b785721,
fails-without A1), 270101-201752-14f6b1 (registrant mutant traceback:619f2cc, fails-without A2),
270101-201808-256444 (ASan+UBSan), 270101-201811-d1398a (TSan, D251 options). CI run 53234849832 at
traceback:8a66463 was also still queued. `campaign status` holds the landing on all of them, so this
verdict covers the code and the tests' design. A failing evidence job reopens the review.

## What I checked myself

I read the code of `git log main..8a66463` (traceback.cc, test/hooks_test.cc, ARCHITECTURE.md), the
two mutant diffs and the production crash (crash-run-55.txt: traceback.cc:764, EXC_BAD_ACCESS at
0xffffffff00000008, frame = 0xffffffff00000000).

1. Async-signal safety. The only additions to the handler are `pthread_self`, the acquire load of
   the slot's pthread, two relaxed loads of lock-free `std::atomic<uintptr_t>`, and
   `frame_on_stack`, which is pure arithmetic (traceback.cc:680-693, :801-806). The handler no longer
   calls `sysconf` or `mincore`. `errno_guard` is unchanged, and the errno test now runs on macOS
   too. All OS calls (`pthread_getattr_np`, which on glibc's main thread does fopen/malloc;
   `pthread_attr_get_np`; `pthread_get_stack*_np`) run in `register_thread`, in normal context
   (traceback.cc:1116).
2. Bounds per platform.
   - macOS: `pthread_get_stackaddr_np` returns the top, so the range is [top-size, top)
     (traceback.cc:699-702).
   - Linux and FreeBSD: `pthread_attr_getstack` returns the low address (traceback.cc:717-722).
     glibc's non-main stacksize excludes the guard, so the range never covers the guard page. For
     the main thread the range comes from rlimit.
   - Registered by another thread: `thread_stack(pthread)` uses the named thread, not the caller
     (traceback.cc:1116), and the registrant mutant pins that choice.
   - Unknown bounds {0,0}: `addr >= 0 && 0 >= 16` is false, so nothing is read.
3. Slot reuse while a dump is in flight. `deregister_thread` runs only on its own thread. It clears
   pthread before name (traceback.cc:1169-1171), and `claim_slot` writes the bounds only after its
   name CAS, so only while pthread is 0, then publishes them with the release store of pthread. A
   handler on thread T that reads pthread == T therefore gets the bounds from T's own claim:
   - Signal during T's own deregister: it reads T or 0.
   - Signal after the slot passed to U: it reads U (or 0), never T.
   I found no interleaving in which T pairs with another thread's bounds.
4. The check. The lower bound is raised to the handler's own frame whenever that frame lies in the
   bounds, so every accepted record lies between the handler and the top: live, mapped stack.
   - A frame below the handler is rejected.
   - A record that straddles the top is rejected by `addr <= high - 16`.
   - An interrupted frame on a sigaltstack lies outside the bounds and is rejected.
   - Grows-up mirrors the same logic.
   - The arm64 Linux walk checks every `next` with the same function before reading it
     (traceback.cc:821).
5. Tests.
   - test_junk_frame_interrupted: 0xffffffff00000000 is published in rbp/x29 before `spinning`, and
     the thread spins until 100 ms after the dump. A handler that runs at any point in that window
     sees the junk frame, so the mutant cannot pass by timing short of a delivery delay over 100 ms.
   - test_registered_by_another_thread: deterministic, because the worker waits on a flag.
   - The mutants change only the check (b785721) and the registrant's pthread (619f2cc), so a failure
     at either can only come from the property it names.

Probes I submitted, still queued at review time (scripts in
`.scratch/xapiand/review-traceback-frame-on-stack-correctness/`):

- 270101-202316-0ee0cb `mutant_fault.sh build-rev 10` at traceback:b785721: the hooks test crashes
  10 of 10 runs, and under lldb the fault is EXC_BAD_ACCESS at 0xffffffff00000008 in
  `collect_callstack_sig_handler` (risk 4, "the same fault as production").
- 270101-202319-210a8b `fix_repeat.sh build-rev 50` at traceback:8a66463: 50 consecutive passes
  (risk 4, "not timing-flaky").

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | this branch | test_junk_frame_interrupted asserts only the thread's name, and `dump_callstacks` prints every live slot's name whether or not its handler ran ("(no snapshot)", traceback.cc:942-944). At the fix, the test would pass if SIGUSR2 never reached the handler. The mincore mutant's crash is what shows that the handler runs in this test. | test/hooks_test.cc:338-341; traceback.cc:942 | Optional: after the 100 ms sleep, also check that the slot recorded frames (a second dump shows a traceback under "hooks-junk-spin", or a seam reads callstack_frames > 0). | junk-frame test strength | "" |
| N2 | no | gap | main | A slot whose thread exited without deregistering (easiest when another thread registered it) keeps that thread's pthread and bounds. A new thread that reuses the pthread_t value matches the stale slot and is checked against the old bounds. This is the registry's existing staleness: `pthread_kill` on a dead pthread_t is already undefined. It is not made worse here in practice, because glibc and libpthread reuse a pthread_t together with its cached stack. Hunt candidate. | traceback.cc:801-806, :1162-1171 | none here | registry slot lifetime | "" |
| N3 | no | nit | this branch | When the handler runs off the thread's stack, the whole [low, high) range counts. For the Linux main thread, low comes from rlimit and can lie in the unmapped or guard-gap region below the grown [stack] VMA, so a junk frame there could still fault. This needs SIGUSR2 on a sigaltstack, and neither Xapiand nor the library calls `sigaltstack` or sets SA_ONSTACK (grep of src/ and traceback.cc). The contributor recorded this as a ruling. Option: read nothing when `here` lies outside the bounds; that gives up trimming on altstack handlers. | traceback.cc:684-690 | owner's call; keeping the ruling is fine | frame check bounds | "" |

## Not run

- Linux x86_64/arm64, FreeBSD and the sanitizer rows: CI's and the queued evidence jobs'. I did not
  reproduce them.
- My two probes above (270101-202316-0ee0cb, 270101-202319-210a8b) were still queued when I wrote
  this. If either fails, it is a blocking finding for the next round.
- The macOS main thread whose stack runs deeper than `pthread_get_stacksize_np` reports: I checked
  by reading only. It loses trimming and never reads outside the bounds.
- Session note: I ran as a subagent, not a titled session.
