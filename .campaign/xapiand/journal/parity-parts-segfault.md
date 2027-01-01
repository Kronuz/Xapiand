# parity-parts-segfault: journal

State: waiting on jobs (diagnosis) 270101-175252-10e16d 270101-175303-7131c9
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

## Next

1. Read the jobs' JOB_OUT crash-run-N.txt (`campaign job show <id>` / the job's out dir); name the faulting frame at
   file:line, test or src/, for A1; if neither crashed, raise MAX or narrow to cases 1-2 (argv filter does substring
   match, so run `test_a_stale` then `test_a_held` order is fixed by main: run the whole binary).
2. Since when: `git log` of the faulting code; a loop at the commit before it if it is recent.
3. If the cause is in src/: write files + planned diff under Blocked on and stop (lead widens the set).

## Blocked on

Nothing.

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
