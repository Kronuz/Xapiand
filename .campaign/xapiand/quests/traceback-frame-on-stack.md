# traceback-frame-on-stack: The SIGUSR2 stack walk reads only frames on the interrupted thread's stack

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status traceback-frame-on-stack`.

## Outcome

Xapiand collects every registered thread's call stack with SIGUSR2 on each logged error (main.cc:154, :323), and
`collect_callstack_sig_handler` (traceback.cc at traceback:5783f16, :764) reads `frame->return_address` from the
interrupted thread's frame-pointer register. Code that uses that register as a scratch register (OpenSSL's x86_64
assembly, `_ecp_nistz256_mul_montx`, inside `i2d_PUBKEY` from consensus's `key_pin`) leaves a garbage frame
(`0xffffffff00000000`), and on macOS `mincore` answers 0 for it, so `frame_is_mapped` passes and the handler faults
at `frame+8`: Xapiand's cluster_parity_parts crashed so in 1 of 55 macOS Release runs (job 270101-175252-10e16d,
crash-run-55.txt: thread Xapiand:JC00, EXC_BAD_ACCESS address 0xffffffff00000008). Any macOS server that logs an
error while a thread is in that assembly crashes the same way. After this quest the handler reads a frame only
inside the interrupted thread's own stack, bounds recorded when the thread registers (pthread_get_stackaddr_np and
pthread_get_stacksize_np on macOS, pthread_getattr_np on Linux, FreeBSD's pthread_attr_get_np), one check on every
platform, no syscall in the handler; `mincore` goes if the bounds make it redundant.

## Acceptance criteria

- A1 A test interrupts a registered thread whose frame-pointer register holds a non-stack value (a test function in
  inline assembly that loads such a value into rbp/x29 and spins, or the equivalent) and collects its stack: the
  handler does not fault and the dump names the thread; it fails without the fix on macOS (a job with the crash at
  the base or a mutant).
- A2 The existing tests pass on macOS and Linux, and under ASan and TSan where the suite runs them (macOS TSan with
  D251's options); a thread registered by another thread (register_thread(pthread, name) from a different thread)
  gets its own stack's bounds.
- A3 [artifact] ARCHITECTURE.md (or docs/) states the rule: which frames the handler reads and why the bounds come
  from registration.
- A4 [ci] CI green at the landed commit (its CI runs macOS and Linux).

## Contracts

traceback's public API is unchanged (register_thread, deregister_thread, dump_callstacks, callstacks_snapshot).
Xapiand's pin moves in parity-parts-segfault. Detent and strata link traceback too: tell their leads the commit.

## Decisions

- Lead, 2027-01-01 (D247): release-breaking (a server crash on macOS on any logged error at the wrong moment).
- Lead: parity-parts-segfault keeps A1 for the Linux CI crash (run 53191050178), whose cause may differ: Linux's
  `mincore` refuses an unmapped range.

## May land early

Nothing.

## Tasks

One contributor (implementation; strong tier, high effort).
