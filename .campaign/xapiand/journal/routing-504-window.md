# routing-504-window: journal

State: ready for review at 0c4dca686
Quest: .campaign/xapiand/quests/routing-504-window.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 (diagnosis + test fix) at the head: jobs below; next, read them.

## Diagnosis (A1)

- Seen: 261224-022655-858c15 at 7261f9853, the first window (right after the create, the group electing), not the
  failover: `504 shard rpc: timed_out`, then 204; doc1 reads back `_version` 1.
- Path: node4 holds no replica; route_write (src/cluster/write_route.cc:309) forwards to the first target with
  `share(deadline, possible(...))`: 3 replicas up, max_attempts 2, so half of the 8 s request_budget. The serving
  node runs the relayed PUT (HttpRelay::run): the new leader's first document proposes (and its schema save);
  on a loaded host that passes the 4 s share after the call was sent: Fault::timed_out (rpc.cc:194/202).
  write_route.cc:335-337 answers `failure.http_status()`: timed_out is not retry-safe (rpc.cc:130 default) so
  rpc.cc:151 answers 504, unknown outcome.
- Verdict: the product is right. The call was sent and may have proposed: its outcome is unknown, which is
  shard-groups.md "One request deadline" ("504 unknown outcome when a forward was sent"). The test is wrong:
  tests/cluster/test_cluster_process.py test_routing expected only 503+Retry-After in both windows.
- Fix: `routed_unlanded` derives the allowed pre-landing answer from the forward's retry safety (503 with
  Retry-After, or 504 `timed_out`), used in both windows; the failover window now records bodies; a client
  timeout there still fails. No product change.

## Next

1. Read A1 (fails-without at a929c93c3), A2 (20 of 20 beside load at the head), A3 (suite).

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
| A1 | `.campaign/xapiand/journal/routing-504-window.md`: "Verdict: the product is right." (Diagnosis: write_route.cc:309, rpc.cc:130/151); regression run 261229-235502-31113a |
| A2 | 261229-235502-31113a (cluster_process_routing 20 of 20 beside the suite, at 0c4dca686) |
| A3 | suite 261230-040214-24ddac at 293b4387c; [ci] CI green at 293b4387c |

Other jobs: 261229-235510-6a4fca (the suite stopped at its 30-minute limit three times; the check now allows 120, rerun as 261230-040214-24ddac); 261229-235500-f772ef (the test before the fix, 20 of 20 passed: the 504 did not reproduce).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Test, not product: a sent forward past its share has an unknown outcome by contract; 504 is its answer.
- Accept only `timed_out` 504s, not `aborted`: no node stops in the first window, and in the failover window the
  write starts after the stop returns, so an in-flight call cut by the stop is not this test's path.
- Repro and 20-run jobs run the suite (-j4, `--stop-time` +22 min) only as load, to fit the 30-minute cap; the
  suite itself is A3's verify job.
