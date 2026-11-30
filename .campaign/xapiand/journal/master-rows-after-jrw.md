# master-rows-after-jrw: journal

State: waiting on jobs 261130-093515-8eeee4 261130-093517-9b021e 261130-093518-ec9c52 261130-093535-a5899f 261130-093538-068009 261130-093637-35a056 and arm64/FreeBSD runs; the branch head (harness and code as of d75040e7e) needs a fresh arm64+FreeBSD dispatch (runs 46477230695, 46477236758 are at 13608d700)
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

1. Read the jobs: tests at the fix (8eeee4), mutants `fresh-cleared-at-start` (9b021e) and `freed-not-wired`
   (ec9c52) under refs/mutants/master-rows-after-jrw/ (--fails-without), the t1/t8 stall_load and stored_stream
   probes at the fix (a5899f) and at master (068009, --fails-without), build-test (35a056).
2. par3 (t2_stored_asan "PUT answered 503"): not reproduced on macOS: ASan build, 3 sequential runs, 4
   concurrent runs twice, 2 runs with --full-flush-ordering, and the Release build once; every par PUT answered 2xx.
   The row's CI result decides; stored_stream.sh now prints the 503 body and node log if it recurs.
   Hypotheses, unproven: a fresh shard's first upload proposes before its lone voter is ready (NotReady or
   NotLeader answer 503 at once, and an upload's chunks do not retry), or LogFull attempts exhausted while
   placed entries wait on slow syncs. Needs the 503 body from CI (see Blocked on).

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
