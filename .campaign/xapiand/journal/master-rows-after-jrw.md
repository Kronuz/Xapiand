# master-rows-after-jrw: journal

State: working
Quest: .campaign/xapiand/quests/master-rows-after-jrw.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Causes, reproduced locally on macOS (RelWithDebInfo+ASSERTS at master, `harness/gate7c_rows.sh` rows):
1. t1_census, t8_overload_heavy (light "other" errors): every one is `pair: HTTP 404`, a GET right after its own
   acknowledged PUT (local: 20 in t1, 11 in t8). Introduced by journal-replaces-wal: it moved `Core::refresh` and
   `Core::commit` to clear `dirty` before `index->refresh()` (so a group apply landing meanwhile is not lost), and
   `ShardEndpoint::fresh` checks `dirty()` with no turn, so a read finding it clean while another holder's
   refresh is in flight reads the old view. Fix: `applied`/`published` counters in `Core`
   (docs/mechanisms/journal-durability.md "A read's refresh"); with it, both rows have 0 other errors locally.
2. t2_stored_asan "client that left mid-upload: volumes N -> N+1" (local Release too): introduced by
   journal-replaces-wal. The abort retires the upload's volume, unlinked only when a checkpoint's bundle omits it,
   and nothing owes one (no write, `modified` false). Fix: `ShardApplication::freed` on the chore bumps the
   endpoint's `applied_`/`modified` and touches the autocommit (doc table under "The application").
3. t2_stored_asan "par3: PUT answered 503": not reproduced in Release locally; ASan build in progress for the
   server log (stored_stream.sh deletes it; the 503 body is not printed).

## Next

1. Evidence jobs: the two new tests fixed (A1) and at their mutants (`--fails-without`); `campaign verify`.
2. par3 503 (t2_stored_asan): not reproduced on macOS (ASan, 3 runs; 4 concurrent x2; full flushes). The
   503 body and node log are deleted by stored_stream.sh (outside the file set). Leading hypothesis: on slow
   syncs (CI's ASan VMs) an upload's chunks meet LogFull while placed entries are not yet applied, the one
   checkpoint at attempt 0 cuts only what applied, and the 17 later attempts retry at once and exhaust.
3. Push; dispatch arm64/FreeBSD on the branch.

## Blocked on

Design check of both lifecycle tables (docs/mechanisms/journal-durability.md: "A read's refresh" and the freed
table under "The application"). The code was written first as the cause experiment (the counters removed the 404s).
arm64.yml and freebsd.yml push-trigger on master only; both have workflow_dispatch, so a run on the quest
branch is `gh workflow run arm64.yml --ref quest/xapiand/master-rows-after-jrw` (lead to confirm).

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
