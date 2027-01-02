# traceback-frame-on-stack: journal

State: waiting on jobs (evidence round at 8a66463; ids follow) 270101-201746-72b164 270101-201749-2e9fbb 270101-201752-14f6b1 270101-201808-256444 270101-201811-d1398a
Quest: .campaign/xapiand/quests/traceback-frame-on-stack.md (the lead's; never edit it)
Code: traceback worktree /Users/kronuz/code/Kronuz/traceback-wt/xapiand/traceback-frame-on-stack,
branch quest/xapiand/traceback-frame-on-stack.

## Doing

- Round 1 code at traceback:8a66463 (fix traceback:0c803a2, test order traceback:8a66463).
  register_thread() records the registered thread's [low, high) stack in its slot
  (pthread_get_stackaddr_np/stacksize_np; pthread_getattr_np; pthread_attr_get_np, then
  pthread_attr_getstack); claim_slot() stores them before the pthread release; the handler loads
  pthread with acquire, then reads a frame record only if frame_on_stack(): aligned, both words in
  [max(low, handler's frame), high) (grows-up: [low, min(high, handler's frame))). mincore gone.
  The arm64-Linux record walk uses the same check for each next record.
- Tests (test/hooks_test.cc): test_junk_frame_interrupted (a thread in global asm with rsp-based
  CFI loads 0xffffffff00000000 into rbp/x29 and spins; dump_callstacks names it);
  test_junk_frame_register now on macOS too (hand-built ucontext) with 0xffffffff00000000 added;
  test_registered_by_another_thread (seam test::stack_bounds: the registered worker's frame is in
  its bounds, the registrant's is not).
- Mutants (local branches in the traceback repo, not pushed):
  mutant/traceback-frame-on-stack-mincore traceback:b785721 (frame_on_stack = base's
  handler-frame + mincore check): locally crashes in test_junk_frame_interrupted with
  EXC_BAD_ACCESS at 0xffffffff00000008, the production fault, same line.
  mutant/traceback-frame-on-stack-registrant traceback:619f2cc (bounds of pthread_self()):
  locally fails CHECK low <= theirs && theirs < high.
- Local iteration (quiet light, macOS x86_64 RelWithDebInfo): ctest 3/3 pass; hooks test 20x
  pass.

## Next

1. When the jobs and CI (pushed at traceback:8a66463) end: fill Evidence, then "ready for review"
   (correctness review). Tell Detent's and strata's leads the landed commit (quest Contracts).

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 270101-201746-72b164 (macOS Release ctest), 270101-201808-256444 (ASan), 270101-201811-d1398a (TSan); fails without: 270101-201749-2e9fbb (mincore mutant traceback:b785721) |
| A2 | 270101-201746-72b164, 270101-201808-256444, 270101-201811-d1398a; Linux + ASan/TSan: CI at traceback:8a66463; fails without: 270101-201752-14f6b1 (registrant mutant traceback:619f2cc) |
| A3 | ARCHITECTURE.md "Which frames the handler reads" at traceback:0c803a2 |
| A4 | CI at the landed commit |

## Result

Pending the round's jobs. How it works: traceback ARCHITECTURE.md "Which frames the handler
reads"; CHANGELOG.md 2027-01-01.

## Rulings I made

- Lower bound is the handler's own frame when it lies in the registered bounds, else the stack's
  low end: a handler on a sigaltstack (host's SA_ONSTACK; the library installs none) still checks
  against the thread's stack. A thread interrupted while itself on an altstack gets no trimmed
  frame (its frame is outside the bounds): no read, no fault.
- Unknown bounds (platform without an API, or the call fails) record {0, 0}: the handler reads no
  frame, so x86 dumps keep the untrimmed backtrace() and arm64 Linux records none.
- macOS main thread: pthread_get_stacksize_np's answer is taken as is; a main-thread stack deeper
  than it reports loses trimming, never reads outside.
- Test seam test::stack_bounds (TRACEBACK_TEST_SEAMS only, like between_loads) checks A2's
  bounds by value, rather than inferring them from symbol names in a dump.
- The interrupted-thread test runs before the direct-call junk test, so each fails on its own at
  the mincore mutant (macOS mincore also calls 0x7ffffffff000 mapped).
