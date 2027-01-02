# parity-parts-segfault: journal

State: evidence round at bb7c66850
Quest: .campaign/xapiand/quests/parity-parts-segfault.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2027-01-01 diagnosis: get a backtrace. /cores is root-owned (not writable), so cores are out; the loop runs the
  binary under `lldb --batch` (SIGUSR2/SIGPIPE passed, not stopped: the test installs main()'s SIGUSR2 handler) and
  stops at the first non-zero exit, saving `crash-run-N.txt` (bt, frame variable, registers, disassembly, bt all) in
  JOB_OUT. Script: ~/.scratch/xapiand/parity-parts-segfault/loop.sh (MODE lldb|plain, BUILD, MAX), checked on a
  probe that segfaults (EXC_BAD_ACCESS frame #0 named at file:line). Host is x86_64.
  - 270101-175252-10e16d: Release+ASSERTS with -g (build-ppseg-rel), up to 90 runs under lldb.
  - 270101-175303-7131c9: ASan+UBSan RelWithDebInfo (build-ppseg-asan), up to 50 plain runs, halt_on_error.
- What the crashing run says (job 270101-164220-a54aba run 17): stderr printed `ok test_a_stale_ask_or_relay_is_refused`
  (printed after case 1's RunningNode destructor), stdout is a pipe (buffered, lost at the crash), so the fault is
  between case 1's teardown end and case 2's `ok`: case 2's node start, its body, its teardown, or a thread left by
  case 1's node.
- 2027-01-01 placed (A1). Two causes, one per platform, both at the same moment: case 2's node start, whose
  XapiandManager::setup_node_task (src/manager.cc:1297) calls traceback::callstacks_snapshot(), which sends SIGUSR2
  to every thread in traceback's registry.
  1. macOS (lldb job 270101-175252-10e16d a2, crash-run-55.txt, run 55 of 90): thread JC00 in OpenSSL's
     _ecp_nistz256_mul_montx (rbp = 0xffffffff00000000, scratch) under consensus key_pin; the handler read
     frame->return_address at traceback.cc:764 (traceback:5783f16), EXC_BAD_ACCESS at 0xffffffff00000008. Library
     code (traceback), fixed by traceback:0c803a2/8a66463 (quest traceback-frame-on-stack).
  2. Linux (CI run 53191050178 attempt 1, job 164716262759, x86_64 ubuntu-26.04, RelWithDebInfo+ASSERTS): same
     stderr (`ok test_a_stale_ask_or_relay_is_refused`, SEGFAULT at 5.16 s), no backtrace in the log. The x86_64
     Linux walk's mincore() refuses an unmapped frame, so the macOS fault does not apply. Cause named from the code:
     the node's own std::threads JC<n> (src/cluster/groups.cc:86), JL<n> (:128), JB (:136), CW (src/cluster/node.cc:445)
     and CS (src/cluster/control.cc:215) name themselves with workpool's set_thread_name, which registers them with
     traceback (src/xapiand_workpool_trace.h:50), and never deregister (only workpool's Thread::_runner does, through
     teardown_thread). After case 1's node joins them, their slots keep their pthread_t; case 2's snapshot
     pthread_kill()s each. glibc's pthread_kill locks the gone thread's descriptor (pd->exit_lock, at the top of its
     stack); a joined thread's stack past glibc's 40 MiB stack cache is unmapped or reused, so the lock faults (or
     writes into whatever mapping took the range). macOS's pthread_kill answers ESRCH from its thread list, which is
     why macOS never crashes this way. Faulting code: the registry (traceback's contract: a thread deregisters before
     it exits) and its five callers in src/; test code is not involved. To be confirmed with a Linux backtrace: VM
     probe below.
  - Since when: the snapshot at every node start is old; the stale slots came with the std::threads that name
    themselves (JC/JL/JB with cluster::Groups, CW with cluster::Node, CS with ControlSocket); the test is the first to
    start two nodes in one process after them (`git log -S set_thread_name -- src/cluster` names the commits).
- 2027-01-01 Hold (msg-1): tests/cluster/test_shard_map.cc:1133-1135 (at a311ce0): the posted lambda captured `this`
  and read `gate.get_future()` after `held.set_value()` woke the poster, who may release and destroy the Hold first
  (CI job 164779651965: heap-use-after-free at :1135, freed by ~Hold :1128). Test code. Fixed: the lambda takes
  `g = gate.get_future().share()` before posting; a `then` hook at the held moment makes it deterministic:
  view_hit_no_post now releases and destroys a Hold whose loop is paused at that moment, then resumes it.
- Round 1 (bb7c66850): the Hold fix and its hook; the exited-thread case in cluster_parity_parts
  (`test_an_exited_thread_is_not_signaled`: a thread that calls set_thread_name and is joined must not be named by
  a later dump_callstacks()). It fails at this commit by design until traceback deregisters (Blocked on).
  Prototype of that fix, scratch only: ~/.scratch/xapiand/parity-parts-segfault/traceback-exit (traceback:8a66463 +
  the diff under Blocked on); jobs build with -DFETCHCONTENT_SOURCE_DIR_TRACEBACK pointing at it.
  Mutant: refs/heads/mutant/parity-parts-segfault/hold (2836316bc), Hold's lambda reading `gate` through `this`.

## Next

1. Read round 1's jobs (Evidence); the Linux VM probe confirms or refutes the stale-slot cause with a gdb backtrace.
2. After the lead rules on the traceback fix (Blocked on) and bumps the pin: rerun A3 at the bumped commit, no override.

## Blocked on

1. lead: the Linux cause's fix is outside the file set (traceback library + Xapiand's pin). Options:
   a. (recommended) traceback: a thread that registers itself is deregistered at its exit, by a thread_local guard
      armed in register_thread() when pthread == pthread_self(); fixes every self-registering thread in one place
      (the five src/ sites and any later one). Diff (traceback.cc, after claim_slot's anonymous namespace):
      ```
      +struct deregister_at_exit {
      +	bool armed = false;
      +	~deregister_at_exit() { if (armed) { deregister_thread(); } }
      +};
       ...
       	const auto stack = thread_stack(pthread);
      +	if (pthread_equal(pthread, pthread_self())) {
      +		thread_local deregister_at_exit at_exit;
      +		at_exit.armed = true;
      +	}
      ```
      plus traceback.h's register_thread comment: "A thread that registers itself is deregistered when it exits;
      one registered by another must call deregister_thread() before it exits." and a hooks_test case.
   b. Xapiand: each of the five std::thread bodies (groups.cc:86/:128/:136, node.cc:445, control.cc:215) ends with
      traceback::deregister_thread(), or an RAII guard; five sites to keep in step, later ones can forget.
   c. workpool: set_thread_name arms the guard (workpool's registration owns its release); same shape as (a), one
      library further from the registry.
2. lead: Xapiand's pin bump (CMakeLists.txt:525, held by deposed-turn-held), once traceback lands (a):
   ```
   -FetchContent_Declare(traceback GIT_REPOSITORY https://github.com/Kronuz/traceback.git GIT_TAG 5783f169bea4e26ece8bb72674075cf252438ef3 SOURCE_SUBDIR do-not-configure)
   +FetchContent_Declare(traceback GIT_REPOSITORY https://github.com/Kronuz/traceback.git GIT_TAG <traceback commit with (a)> SOURCE_SUBDIR do-not-configure)
   ```
   (8a66463 alone fixes the macOS cause only; this quest's test fails until (a) is in the pin.)

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | pending: diagnosis jobs 270101-175252-10e16d (lldb), 270101-175303-7131c9 (ASan+UBSan) |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

Examined: 270101-164220-a54aba (lead's hunt at Xapiand:778746fd7: 16 passes, run 17 SEGFAULT at 4.07 s).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
