# dump-cli-hang: journal

State: waiting on jobs 261230-205517-473e79 261230-205521-d93d64 261230-205524-fd0438 (evidence round at b7f2c8583)
Quest: .campaign/xapiand/quests/dump-cli-hang.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Reproduced at master (3fe6fc51e, Debug): a node indexes 5 docs, stops; `--dump dumped` idles at 0% CPU, file
  empty. `sample` of every thread: main in `engine::sync_wait` (main.cc:743, `resolve_index_endpoints`, BlockingScheduler
  cv wait), 16 W + 16 T workers parked, LOG/JL/JB idle; nothing runs. Saved: ~/.scratch/xapiand/dump-cli-hang/sample-master.txt.
- Markers (temporary, reverted) in index_resolver_lru.cc: `resolve dumped` -> `settings load join` -> `post_detached -> 1`,
  never `load_settings`. Same for an absent index, in an existing and in a fresh data directory (master hangs on all three;
  the suite's absent dump in tests/test_clean_close_exit.py is the same hang, and passes at the fix with exit 70).
- Fix b7f2c8583: main.cc `make_command_manager()` clears the pool's control after `XapiandManager::make()` for --dump
  and --restore; tests/test_dump_cli_http.py (A2). Local: 16 ok, 0 FAIL at the fix; 3 FAIL (hung) at master's main.cc.

## Next

1. Jobs: A2 at b7f2c8583, A2 --fails-without at mutant 00c2cfde8 (branch mutant/dump-cli-hang: HEAD with main.cc at
   master), test_clean_close_exit at the head (no --for); CI on the pushed branch (A4).
2. All pass: State "ready for review".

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
| A1 | Cause: the pool's control loop is the manager's control host, set in its constructor (src/manager.cc:545), and a command (--dump, --restore) never runs that loop: it drives its tasks with `engine::sync_wait` (src/main.cc:743, :885, :914). The resolve's settings load is a detached flight (src/index_resolver_lru.cc:779, `settings_loads.join(..., post_detached, ...)`), posted by `DatabasePool::post_detached` (src/database/pool.cc:2139) to that host, so `SingleFlight::join` (src/single_flight.h:221) never runs it inline and its await never ends. Introduced by 0bec7a579 (request-deadline, settings work detached). Stack: ~/.scratch/xapiand/dump-cli-hang/sample-master.txt (main at main.cc:743 in sync_wait, every worker parked). |
| A2 | 261230-205517-473e79 (the test at the head, pending); 261230-205521-d93d64 (--fails-without at mutant 00c2cfde8, main.cc at master, pending). Probe: 261230-205524-fd0438 (test_clean_close_exit at the head, its absent dump) |
| A3 | b7f2c8583 adds no wait bound or retry: the command clears the control, so the flight runs inline under its own sync_wait; the test's 30 s bound is the test's only. |
| A4 | CI on the pushed branch (pending) |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The fix lives in main.cc (the file set): a command declares it runs no control loop, the state the shutdown
  reaches with `set_control(nullptr)` (manager.cc:1618). The alternative, setting the control when `run_loop()`
  starts instead of in the constructor, is in manager.cc and would also change a server's pre-loop posts; not taken.
- The absent index's answer is kept as the suite's clean-close test sees it at the fix: exit 70 (EX_SOFTWARE),
  "No such database: absent/.__1", an empty file. At master it hangs, so "current" is the answer before the hang.
- Seen, not changed: a hung command ignores SIGTERM (no signal loop runs; only SIGKILL ends it), and `--out` opens
  without O_TRUNC (a shorter dump over a longer file keeps the old tail). Both outside A1-A4; for the lead.
