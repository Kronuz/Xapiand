# master-rows-after-jrw: journal

State: waiting on jobs 261130-102425-4244bc and CI runs 46478103011 (arm64), 46478108666 (FreeBSD), 46477474848 (CI) at 146d5ad91; later heads are journal-only and need no dispatch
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

1. Read arm64/FreeBSD at 146d5ad91: stored_stream.sh now prints par3's 503 body and the node log. If par3
   fails there, the body names the cause; fix it in the mechanism with a test that fails without it.
2. par3 so far: it failed once locally, in job 261130-093535-a5899f at d4ffe0b5f, before the instrumentation.
   That run came under the job queue's load, right after stall_load's t1 and t8. It did not recur in
   18 other runs: 48c0d8 (3 runs at head), 66fca4 (t8 then stored, 2 runs at head), 12 ASan runs three at once,
   and the earlier ASan, concurrent and full-flush probes. par1, par2 and par3 all land in shard 5, beside
   `under` (local shard map), so three 20 MiB uploads share one 16 MiB log.
   Candidate, unproven: an upload's chunks never checkpoint at half the bound, and a LogFull proposer's 17
   retries after its one checkpoint run back to back while the other two refill the log. A patch makes pinned
   proposers checkpoint at half (after `caught_up`), with a 4-upload test:
   .scratch/xapiand/master-rows-after-jrw/par3-pressure-candidate.patch in the home checkout. Its test passed
   3 of 3 with and without the change, so it proves nothing yet; it is parked until a 503 body names the
   cause.
3. When the jobs and both runs are green: State ready for review.

## Blocked on

Nothing. The lead's answers: stored_stream.sh joined the file set (now prints a failing par PUT's body and the
node log's last 60 lines); arm64/FreeBSD dispatched at 13608d700 (46477230695, 46477236758); the lifecycle
tables go to the quest's durability review, not a separate design round.

## Invariants for the durability review

1. Freshness (docs/mechanisms/journal-durability.md, "A read's refresh"): whenever a read finds the shard clean,
   the published view holds every apply counted before it looked, so every acknowledged apply (`quorum` answers
   after `applied_by_group` counts it). A refresh raises the published count only after `index->refresh()`
   returns, to the count it read before starting, and never lowers it; a failed refresh changes nothing.
2. Freed volume (the table under "The application"): a file an abort or an earlier term's open command retires
   is deleted at the next checkpoint, which `ShardApplication::freed` now schedules (marks the shard modified,
   bumps its commit position, touches the autocommit); a checkpoint that ran while the mark moved keeps it, so
   the following one covers it. No acknowledged write changes: an abort carries none.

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

1. t1_census on macOS also fails its census check (`unnamed 3 != reactors 16`): the darwin branch of
   gate7c_rows.sh's check expects unnamed loop threads, and loops are named now. macOS only; CI runs Linux and
   FreeBSD, so left alone.
2. The race test that drove PUT/GET pairs against refreshing threads never reproduced the 404 in-process (3+3
   runs pass fixed and mutant), so the mechanism's test is a unit test of `Freshness`'s values at each event,
   and the rows (a5899f vs 068009) carry the end-to-end check.
