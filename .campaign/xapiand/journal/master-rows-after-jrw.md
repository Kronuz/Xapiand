# master-rows-after-jrw: journal

State: working
Quest: .campaign/xapiand/quests/master-rows-after-jrw.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Reproducing locally (build/ in the worktree, RelWithDebInfo+ASSERTS). Hypotheses from the CI logs (arm64 run
45647399186 with its rows artifact, FreeBSD run 45647399275):
1. t1_census, t8_overload_heavy: light "other" errors (17 and 2 on arm64, 42 on FreeBSD; t8's 748 503s are the
   held cap's and allowed). Suspect a read-your-write miss on the light "pair" (PUT then GET -> 404): jrw made
   `Core::refresh`/`Core::commit` clear `dirty` before `index->refresh()` (was after), so `ShardEndpoint::fresh`,
   which checks `dirty()` without the turn, reads the old view while another holder's refresh is in flight.
2. t2_stored_asan par3: PUT 503 (both platforms); cause unknown, needs the server log (uploads at ack none hold
   no turn; LogFull retries or the turn timeout).
3. t2_stored_asan "client that left mid-upload: volumes 6 -> 7" (arm64 only): an abort retires the upload's
   volume, but the file is unlinked only when a checkpoint's bundle omits it, and nothing schedules one.

## Next

1. Repro each with stall_load / stored_stream.sh on the local build; read first_errors.

## Blocked on

Nothing. Note: arm64.yml and freebsd.yml push-trigger on master only; both have workflow_dispatch, so a run on
the quest branch is `gh workflow run arm64.yml --ref quest/xapiand/master-rows-after-jrw` (lead to confirm).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When ready for review: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
