# traceback-thread-exit: A registered thread leaves traceback's registry when it exits, never signaled after

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status traceback-thread-exit`.

## Outcome

A thread registered with `traceback::register_thread` stays in the registry after it exits unless it calls
`deregister_thread()`. `dump_callstacks()`/`callstacks_snapshot()` then `pthread_kill(SIGUSR2)` its dead pthread_t:
undefined behavior; on Linux glibc locks the freed descriptor and faults (Xapiand's cluster_parity_parts Linux CI
segfault, CI job 164716262759; Xapiand registers five std::threads through set_thread_name and never deregisters:
src/cluster/groups.cc:86/:128/:136, node.cc:445, control.cc:215; a node start snapshots at manager.cc:1297). macOS
answers ESRCH. After this quest a thread that registers itself leaves the registry when it exits (a thread_local
guard), and a dump never signals a thread that has exited or is exiting: the exit and a dump in flight synchronize
(the exiting thread's slot is cleared and any dump that loaded its pthread_t finishes with it before the thread's
descriptor can be freed). A pthread_t reused by a later thread gets its own slot and bounds (the correctness review
N2 of traceback-frame-on-stack).

## Acceptance criteria

- A1 A test registers threads that exit without deregister_thread, concurrently with dumps and snapshots in a loop
  (threads exiting while a dump signals them), on Linux and macOS, under ASan and TSan: no fault, no report, no
  signal to an exited thread (the dump names only live threads); fails without the fix on Linux (CI, or a mutant).
- A2 A thread that calls deregister_thread() itself, then exits, still works; a thread registered by another thread
  (register_thread(pthread, name)) keeps today's contract, stated in traceback.h (who must deregister it).
- A3 A reused pthread_t after an exit gets fresh bounds (the new thread's stack), tested.
- A4 [artifact] ARCHITECTURE.md states the lifetime rule: when a slot is freed, and why a dump cannot signal a freed
  thread.
- A5 [ci] CI green (macOS and Linux).

## Contracts

traceback's public API is unchanged. Xapiand's pin moves in parity-parts-segfault. Detent and strata link traceback
too: tell Detent's lead the commit.

## Decisions

- Lead, 2027-01-01 (D247): release-breaking (a server segfault on Linux at node start after a thread exits).
- Lead: the fix is the library's, one mechanism for every user; Xapiand's callers do not add deregister calls.

## May land early

Nothing.

## Tasks

One contributor (implementation; strong tier, high effort). Prototype from parity-parts-segfault:
~/.scratch/xapiand/parity-parts-segfault/traceback-exit (a starting point, not evidence).
