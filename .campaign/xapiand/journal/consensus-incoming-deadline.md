# consensus-incoming-deadline: journal

State: waiting on CI run 52126054323 (Kronuz/consensus) at consensus:b6a9f50 (main merged); its linux-tsan failed only rotate_stream-both, pre-existing on main (Detent hunt row), rerun by the lead; A1 jobs done
Quest: .campaign/xapiand/quests/consensus-incoming-deadline.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Code at consensus:5a6c7e8: Incoming::deadline (rpc.h), computed before accept, c.deadline set from it; lane-only case checks 1 s and 10 s calls against the 2 s cap. Mutants (scratch, off-branch): raw timeout_ms consensus:77045847, now() consensus:f4cfec81.

## Next

1. When CI run 52114204693 is green (macos-arm64, linux-asan-ubsan), cite ci:macos-arm64 and ci:linux-asan-ubsan for A2 and CI for A3. main moved (peers.h etc.): merge it with git if the lead asks.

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
| A1 | 261227-071610-e492b4 (lane-only at 5a6c7e8); fails-without: 261227-071613-dc0056 (raw timeout_ms mutant), 261227-071615-4fa200 (now() mutant) |
| A2 | `ci:macos-arm64`, `ci:linux-asan-ubsan` (run 52126054323 at consensus:b6a9f50, green; its first linux-tsan attempt failed only rotate_stream-both, pre-existing on main, Detent's hunt row, and passed on rerun) |
| A3 | CI run 52126054323 at b6a9f50, green |

## Result

rpc::Incoming gains `Clock::time_point deadline` (rpc.h): the served call's timeout_ms capped by max_call_deadline, anchored at receipt, before any `late` extension. Lane::called computes it before the accept callback and sets c.timeout/c.deadline from the same value. No wire change. Test: lane-only case (rpc_host_test.cc). A1 jobs: 261227-071610-e492b4 passes; fails at the raw-timeout mutant (261227-071613-dc0056: the 10 s call gets 10000 ms, not 2000) and at the now() mutant (261227-071615-4fa200: 0 ms). CI pending.

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- A1 asks for a fake clock; rpc_host_test.cc runs the host on the real clock (the fake-clock lane tests are rpc_test.cc, outside this quest's file set). The test bounds the deadline instead: [start + span - 0.5 s, handler's clock + span]; the raw-timeout mutant fails the 10 s call's upper bound, the now() mutant fails the lower bound.
- No new ctest case (CMakeLists.txt is outside the file set): the check runs inside the existing lane-only case, whose host 2 sets max_call_deadline = 2 s.
