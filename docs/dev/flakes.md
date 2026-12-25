# Flakes on a loaded host: causes and fixes

The cluster process tests (tests/cluster/test_cluster_process.py, test_cluster_parity.py) start real nodes
and check what they log and answer. On a shared host at load ~50 on 16 CPUs, or a CI runner under a
sanitizer, each row below failed some gate runs and passed on rerun. Each section names the cause, the
evidence that names it, and the fix. A bound in a test names its mechanism or is replaced by a wait that
does not depend on load.

A case runs alone or in rounds beside busy processes:

```sh
python3 tests/cluster/test_cluster_process.py build/bin/xapiand CASE [ROUNDS [HOGS]]
python3 tests/cluster/test_cluster_parity.py build/bin/xapiand CASE [ROUNDS [HOGS]]
```

ROUNDS runs the case that many times in a row, stopping at the first failure; HOGS starts that many busy
processes beside it. A fix's proof is 20 rounds under load as one job.

## A port the test picks is taken before its node binds it (leader_restart, paused)

`free_port()` bound port 0 and closed the socket, so it handed out a port from the kernel's ephemeral
range. Until the node binds it, any bind to port 0 or any outgoing connect on the host may take the same
port. Two CI runs show it:

- `cluster_process_leader_restart` "node6 joins" (CI 49977371659 attempt 1): node6 started without
  `--cluster-port`, its cluster listener bound port 0 and got 45695, the HTTP port the test had picked
  for it: `The HTTP port 127.0.0.1:45695 cannot be bound: Address already in use`, exit 69. The later
  checks ("five voters", "the original was admitted once") fail from that.
- `cluster_process_paused` under ASan+UBSan "node2 joins" (CI 49949176704 attempt 1): `the cluster port
  127.0.0.1:36575: bind: Address already in use`; with node2 gone the 5-shard create times out at its
  founders (503) and 3 of 5 shards place.

Fix: `free_port()` picks a random port below the ephemeral range's first port (Linux
`net.ipv4.ip_local_port_range`, macOS and FreeBSD `net.inet.ip.portrange.first`), checks it binds, and
never hands one out twice in a process. No port-0 bind or connect takes a port from there.

A port handed out once per process is not enough when several harness processes share the host (ctest -j, the
20-round jobs beside a gate): `cluster_process_name_recovery` in gate 261217-065318-8f1959, run beside three such
jobs, wiped its founder, which rejoined as node 5 on its old cluster port and exited on `the cluster port
127.0.0.1:20933: bind: Address already in use` (log line 1341). The port was free for the ~60 s the founder was down,
and another harness process's `free_port` handed it out. So `free_port` also reserves each port it hands out
against every other harness process on the host: `reserve(port)` locks the byte at offset `port` of
`/tmp/xapiand-test-ports.lock` (a POSIX record lock, `fcntl.lockf`), held until the process ends, and a port another
process holds is skipped. The file is the system temp directory's, not `$TMPDIR`'s: the ports are the host's. It is
created mode 0666, so a harness running as `nobody` under root (FreeBSD CI, tests/spawn_user.py) locks it too. The
case `free_ports` shows it: two processes each take 300 ports of the same 1000 at once and share none; a third
reserves none of the first's while it lives and all of them once it ended. With `reserve` answering yes always
(the mutant), the second shares about 90 of the first's ports (96 in one run) and the third reserves all 300.

tests/test_query_dsl_date_http.py takes its port from the same `free_port`. The same `bind(("127.0.0.1", 0))`
picker lives in tests/test_index_delete_http.py and tests/test_index_delete_gate_bench.py, outside this quest's
files.

## A follower answers a document its delete removed (multishard)

`cluster_process_multishard` "ms_copies: node2 answers d2 404 after its delete (200 {"x":2,...})" (CI
49977371659 rerun): node2 deleted d2 (204), then one GET of d2 at node2 answered the document, while node1
and node3 answered 404.

A GET of one document is a prefix read (docs/design/cluster-release.md D4, `read=prefix` by default): at a
node holding a replica it is served in place, and at a node holding none (node2 holds no ms_copies shard) it
goes where a write goes first (`first_target`, src/cluster/write_route.cc:220): the hinted leader if it is
up and reachable, else the first replica up (`pickable`, :211, reads membership's liveness). Under load
members flap `up -> suspect` (every node log of these runs shows it), so the hinted leader is skipped and the
read lands at a follower that has not applied the delete yet. Every other read in the case waits for its
value (`reads_value`, 10 s); the delete's check read once.

Fix: the 404 is awaited as every read in the case is (10 s, 250 ms apart), and the message lists the answers
seen, so a stale read and a lost delete read differently. A `read=linearizable` GET would ask the leader, but
a GET at a holder is served in place before the read level is looked at (`Node::route`,
src/cluster/node.cc:583), so it is no check here.

## A delete outlives the request's budget at the solo reference (parity delete)

`cluster_parity_delete` "d5: solo deletes it too" (gate 261216-202058-dd9362): solo's log has
`unhandled exception in DELETE /d5/: The delete of index 'd5' began and did not finish by the request's
deadline: it finishes on its own, and a retry finds it deleted`. That is the 504 of
docs/mechanisms/index-delete.md ("The delete's outcome"): once the first replica's drop begins the rest runs
detached, and the request waits for it only to its deadline, `request_budget` (8 s,
src/cluster/deadline.h:42). A 5-shard drop on a host at load 50 took longer. The check sent one DELETE and
wanted 204, and its label hid which call failed.

Fix: `delete()` (tests/cluster/test_cluster_parity.py) sends the DELETE again on a 504 (the drop began; the
retry waits at the index's gate for it and answers 404, or 204 for what a failed finish left) and on a 503
(nothing dropped), and `deleted()` accepts 204, or 404 after a 504. The PUT and the DELETE report their own
statuses. The case's own DELETE at node2 goes through the same pair, since its 8 s budget is the same.

`cluster_parity_delete_down` "x5: solo deletes it too" (deferred-red-cluster's gate 261217-024644-b1bd44) is the
same 504 (`unhandled exception in DELETE /x5/: The delete of index 'x5' began and did not finish by the request's
deadline`) through the same `deleted_answer`, which the fix covers.

## A stop that outlives the test's 30 s, and a diagnosis that raised (cold_lagging)

`cluster_process_cold_lagging` (gate rerun 261216-221419-630c9b, host load ~50): every check passed; then the
final `node.stop()` of node3 waited its 30 s after SIGTERM, `hung()` ran `sample` for the stacks, and
`sample` itself did not end within its 60 s `timeout`: the `TimeoutExpired` it raised escaped
`threads_of`, `stop` and the case, so the case died with a traceback, no node log printed and the process
not killed. The case does not check its final stops' codes, so the failure was the diagnosis's.

Fix: `threads_of` answers "`sample` did not end in 60 s" on that timeout, so `stop` goes on to kill the node
and the case to its checks and logs.

What holds a stop that long is the product's: a root replica's close waits for a learner's install flight's
answer (`RootRecords::close`, src/cluster/membership_root.cc:1408, "a checkpoint refused behind a learner's
install flight waits for that flight's answer"), whose timeout is 60 s
(docs/mechanisms/cluster-membership.md:103), while the stop's budget is 35 s (`default_shutdown_write_bound`,
src/manager.cc:401: `DB_TIMEOUT` 30 s plus a 5 s reserve). `cluster_process_three` shows it (gate
261216-203900-70a250): node1, the root leader, logs `root install under way to node 4` at 21:00:28, SIGTERM
at 21:00:30 and `Stop 1` at 21:00:58, 28 s into the test's 30 s, with node 4 still running. The cases stop
nodes one after another, so a root leader can also be stopped right after a learner it installs to, whose
answer never comes. cold_lagging's run lost its node logs to the traceback, so which wait held node3 there is
not proven; four loaded rounds of the case did not repeat it. The fix (the close's wait ends with the stop's
budget, or a flight to a node that stops is abandoned) is outside this quest's files: see the journal's
Blocked on.

## A new numeric id depends on when a shard's buffer flushes (test_loop_yield, diagnosed only)

`test_new_numeric_ids_match_their_serial_model` (tests/test_loop_yield.cc:855; jobs 261216-154547-6fe7f8,
261216-151423-94da64 at :858, 261202-163410-50222b): one RESTORE of 40 objects into a 5-shard index of
numeric ids, every fourth without an id, gives the id-less objects other ids than the same RESTORE on the
serial path. In 261216-154547-6fe7f8 only object 39 differs: `{"_id":140}` against `{"_id":142}`. Both are the
first id above 139, the batch's highest explicit id, in their shard's bucket (`id_shard`: `(id - 1) % 5`):
140 is shard 4's, 142 shard 1's. So the floor was the same in both runs and the shard chosen differed.

The shard is the least used (`least_used_shard`, src/database/handler.cc:2114-2138, the strict `>` keeps the
lowest-numbered shard on a tie), by `written_load`'s count (src/database/shard.cc:1254), which is the engine's
`written_count` (src/engine/strata/shard.cc:1392): the segments' live documents plus `buffered_count()`, the
documents buffered since the last flush. A document written again while still buffered is buffered twice
until the flush folds the two, so a shard's count after such a write depends on whether its buffer flushed
in between, which the load decides. The test's own comment names this for one object per request; the run
shows it inside one RESTORE too, where the parallel path writes a sub-run's objects in chores and a retried
or deferred write (logged as "writes deferred" and "failed with the slice" under load) writes its document
again. Which write was doubled in this run is not proven: the log keeps no per-shard counts. A count of
`least_used_shard`'s answers per call (shard, the five counts, flushed or not) in a loaded run names it.

A lone write has the same dependence: a POST without an id picks its shard by the same count. The id it gets
is above every shard's counter (`floor`, handler.cc:2218), so it never takes an id already written; a later
explicit `_id` equal to it replaces it, as any write by id does, in the serial model as well. The fix belongs
to doc_indexer and the engine's count (one count that a buffered rewrite does not inflate, or a choice that
does not read it), in files indexing-restructure holds.

## The root leader's identity and a down measured by the test's clock (three)

`cluster_process_three` failed "the root leader is known (node 2)" and "the root leader logs node 3 down 2545
ms after its kill" in one run (gate 261216-203900-70a250, load ~50; CI TSan 49977371659 attempt 1: the same
pair, 2230 ms).

The leader check took two looks that must agree: `at_leader(nodes, "list")` had to answer 0, and a second
scan had to find a refusal naming the leader. `at_leader` retries only while the answer names another leader
or no leader; it returns the first other answer, and the case never printed it. Here the second scan found
node 2 named, so the first answer was another refusal. The node logs show a root in motion: node1 restarted
at 21:00:21 and was admitted at :23, node 2 ran an install to node 4 from :25, and members logged each other
(and themselves) `up -> suspect -> down` from :20 on. The `token list` route at a leader answers 503 `the
root group did not list its tokens` when the root's read fails (src/cluster/server.cc, the GET route), which
fits a leader mid-change; the run kept no stderr to prove which refusal it was.

Fix: the leader is the node whose `token list` answers 0 (`root_leader`, retried for 15 s), the one look the
rest of the file already uses.

The down check measured `time.monotonic()` from the kill to the moment the test, polling every 20 ms, read the
line in a log file, so it counted the leader's judgment, its log thread's write and the test's own wakeups.
The mechanism bounds only the first: a node silent for `down_after` (3) keepalive intervals of 500 ms
(src/cluster/membership_liveness.h:49-50) is judged down at the leader's next sweep, every 250 ms
(src/cluster/membership_node.h:114). Its last keepalive reaches the leader at most one interval before the
kill, so the line falls between 1.0 s and 1.75 s after it.

Fix: nodes log with microsecond stamps (`--log microseconds`), a line's stamp is taken when it is logged, and
the check compares the down line's stamp with the wall clock at the kill against `DOWN_WITHIN` = 3 x 500 ms +
250 ms. In 16 rounds (8 beside 4 busy processes at load ~9, 8 at load 31-57 from other jobs) the stamps fell
1088-1539 ms after the kill and the test read them 3-51 ms later; neither failure recurred.

## A root change empties a cache in the window that counts root asks (schema_record)

`cluster_process_schema_record` "writes adding no field ask the root nothing" counts `xapiand_cluster_root_asks_total`
across three writes, one per node, and wants no change. It failed with one to three asks from node2: in
parity-rows' gate 261216-150603-4152de as `26 -> 29; asks {'node2': 3}; drops {'node2': {'lead': 1, 'floor': 2}}`,
in 261216-152750-e897b9 and cluster r91 copy 2 (261215-050913-4b67cb) with one ask and no whole drop.

A node's placement cache follows the root's changes (`ShardMap::changed`, src/cluster/shard_map.cc:128):
it empties wholly when the root's leader moves (`lead`) or the paths cannot be followed (`floor`), and forgets
a path the root rewrote. Under load the root's leader moves (each node log of those runs shows members
flapping `up -> suspect -> down`), and the first gate's drops name it. The next write at that node asks the
root once: the count is right, and the check's premise (no root change in the window) is not. The other two
runs' change was a per-path one, which no counter shows.

Fix: the window of three writes is taken up to `WINDOWS` (3) times, and the check passes when one window asks
nothing; its message lists every window's asks and drops. A cache that never answered would ask in every
window. In 16 rounds of the case (8 beside 2 busy processes at load ~9, 8 at load 31-57 from other jobs) the
first window asked nothing each time; the failure did not recur, so the per-path change of the other two runs
is not named.

## A revoke refused while the root is busy (three)

`cluster_process_three` failed "the second token is revoked" in round 17 of 20 of its A3 job
(261217-011447-05e87b, 4 busy processes beside it), and so "revoked: exits None naming `revoked`": the joiner
with that token was admitted. The check printed neither exit code nor stderr, so the refusal is not known. The
node logs show the root under strain at the revoke (01:45:53): node1 logs itself `up -> suspect -> down` at
01:45:53.57, and node2's restart right after is refused as a duplicate boot for 1.5 s.

`at_leader` returns the first answer that neither names another leader nor finds none. A revoke at the leader
can still be refused: `Joins::revoke` answers false when the node no longer leads (src/cluster/joins.cc:227),
and the root's commit can fail (`submit` answers `failed`, src/cluster/membership_root.cc:671); the DELETE
route answers both as 404 `no token N` (src/cluster/server.cc:448), a refusal that names the wrong cause.

Fix: the revoke is resent every 0.5 s for up to 15 s while refused (`revoke_at_leader`), which is safe since
`revoke_token` (src/cluster/tokens.cc:188) answers true for a token revoked already; the check prints every
answer, and the list it takes the id from is checked too. The 404 for a failed commit is the product's:
see the journal's Blocked on.

## A write refused at its record read before what the test checks (restore_deadline, restore_twice, placement)

A write first reads its index's root record in `pass_gates` (src/server/search_views.cc:2969), by half the
request's budget; no answer refuses it with 503 `The root did not answer the record of index ...: the write waits
for it`, before any create or save. A root follower answers that read from its placement cache
(`ShardMap::stamped`, src/cluster/shard_map.cc:496) and asks the root's leader only on a miss. Three failures
are this refusal:

- `cluster_process_restore_deadline` (full suite 261217-015447-d04711) and `cluster_process_restore_twice`
  (query-floor's gate 261217-051018-8f59b7): "the RESTORE reached the schema save, which waits for the root",
  503 with that message after 3.6 s and 0.5 s, where the save would answer at the budget. `leaderless_save`
  warmed the holder's record with one PUT, 1.5 s after the schema change (the keepalive naming it makes the
  holder forget the path), then stopped the other nodes. Under load the keepalives run seconds late: every node
  logs itself `up -> suspect -> down` before the RESTORE. A root change heard after the warm, a late keepalive
  naming the path or a leader moved (`ShardMap::changed`), empties the cache; with no root leader the RESTORE's
  record read then misses and is refused before the save the check is about.
- `cluster_process_placement` "implicit: the defaults placed ... shards []" (deferred-red-cluster's gate
  261217-015716-840f8b): `PUT /implicit/doc` answered that 503 at the moment node1 logged itself `up -> suspect`
  (its keepalives unanswered), and the test took a 503 with Retry-After as the create's answer, so nothing was
  placed.

Fix: `leaderless_save` warms the record until a PUT with no schema asks the root nothing
(`xapiand_cluster_root_asks_total` unchanged), stops the other nodes, and once the holder sees no root leader
checks the same way that its cache still holds the record; a stop whose cache was emptied resumes the nodes
and stops again, at most `STOPS` (3) times, each stop listed in the check. No keepalive answer reaches the
holder after the others stop, so the cache the check sees is the one the method meets. schema_deadline shares
the helper. placement's three PUTs and routing's create go through `landed` (sent again on each 503's
Retry-After, 30 s) and want 2xx.

Open (CI at 7a913d750, Linux TSan, run 50080723785): `cluster_process_restore_twice` failed the check above in all
three stops: before each stop a PUT with no schema landed with 0 root asks, and after it, with no root leader, the same
PUT answered 503 `The root did not answer the record` after 3.5 s with 0 asks. The holder logged itself `up -> suspect
-> down` 0.3 s before the PUT. Something empties the cache, or makes the record read skip it, once the isolated holder
is down, before the probe; on macOS (20 rounds beside 4 busy processes, 261217-065257-7f6e85) the probe runs first.
Each stop now lists the holder's whole cache drops by reason (`xapiand_cluster_cache_drops_total`), which names a
`ShardMap::changed` drop if that is the cause.

## A blob PUT at a fresh index meets a 503 (parity blob)

`cluster_parity_blob` under TSan (CI 50080723785): the first 20 MiB PUT to the 5-shard `blobs`, at node1 right after
the create, answered 503 with an empty body; the other five PUTs landed, and only that document read back 404. A
fresh index's group still electing answers a write 503 with Retry-After (R-P1), the class of placement's and routing's
creates above. Fix: `put_blob` sends the PUT again after each 503 for up to 30 s, 1 s apart (the node's Retry-After),
and the check names how many 503s it met.

## A first write meets the open-deadline 503, and other loaded-suite races (date tests, single, parity, admission)

The cluster tests that failed only inside a loaded suite (docs/dev/explore/loaded-suite-flakes.md) split by cause.
A node's first open of an index has a long tail under load: one open took 8 s and answered 503 `The index '...'
did not open by the request's deadline` with `Retry-After: 1` (src/database/pool.cc, src/server/search_views.cc),
and the open went on, so the next PUT landed in 1.6 s.

The rule: a check whose request a client would send again on a 503 with Retry-After goes through `resent`
(tests/cluster/test_cluster_process.py, beside `landed`). It resends once, after sleeping that Retry-After, and
names the resend in the check's message. A second 503, or a 503 without Retry-After, is the answer, and the check
fails on it. `landed` keeps its loop for groups still electing (R-P1). `resent` serves:

- test_query_dsl_date_http's first PUTs, into `dsl` and `gl`
- test_serialize_validation_date_http's PUTs, which found `dates`
- test_index_delete_http's PUT that founds `live` anew after its DELETE
- cluster_process_single's loopback token requests, whose `DELETE /:cluster/tokens/1` founds the index

A check that asserts a 503 itself sends once. So do the parity DELETE cases, delete_leader_down, _writers,
_removed and _twice: their 503 `The root did not answer the delete` comes before the 8 s budget and is a product
defect, N1. A root write's non-answer is not asked again (`serve`, src/cluster/shard_map.cc:415; membership_root.cc
does not tell "not proposed" from unknown). A resend there would mask N1, so the case fails until N1's own quest
fixes it. `resend` (the case) checks the rule against a local stub, with no node:

```sh
python3 tests/cluster/test_cluster_process.py build/bin/xapiand resend
```

The other classes:

- `holders()` (tests/cluster/test_cluster_parity.py) lists a directory while node3 drops it (delete_down,
  `FileNotFoundError` from `iterdir()`): a directory dropped while listed reads as gone. The harness's other
  listings are safe: `shard_markers` globs, and `read_marker` catches `OSError`.
- admission's hot copy: the refusal is measured from the copy's own line stamps, its `admitting at the root
  leader` line to its `refused: duplicate` line, against `duplicate_retry` (2.5 s, src/cluster/membership_node.h),
  0.5 s for the seed's dial and the two answers, and two wakes of the host's measured slack. The test's clock and
  polling, at 4.48 s for a 3 s bound, no longer count.
- delete_leader_down's placement wait: `create`'s check names `placed_as`'s reason, so a failure says whether it
  is time or shape.
- schema_deadline and restore_deadline: a whole cache drop at the holder during the measured call
  (`xapiand_cluster_cache_drops_total` moved) means the save never met the cached record. That stop is unheld, and
  the case takes another of its `STOPS`, each listed in the check.

## The T10 flood row's p99, once over its derived limit (arm64 t10_lua)

arm64 run 51197208722 at Xapiand:19bb39afc failed `t10_lua` on one check: the light GET p99 beside 16 flooding
clients was 35.1 ms (n=546, p50 8.18 ms, max 300 ms), against a limit of 33.5 ms. The limit is three times the median
of nine flood calls timed alone (11.2 ms; `harness/lua_bounds.py:551-556`, `docs/dev/t10-flood-limit.md`). The row's
other checks passed. The row passed in the next six master runs that reached it, 51216585271, 51247084592,
51298894851, 51358162826, 51577923898 and 51612011836, at the same product code. The cause is runner noise at a
1.6 ms margin. A slower heavy lane would exceed the limit in every run. Recorded, with no harness change
(docs/dev/platform-rows-red.md).

## Routed elsewhere

- test_index_delete_http's foreign-schema writers racing a DELETE (hunt row of 2026-12-16): one-delete's D10,
  `ShardMap::place` refusing a tombstoned record (503), with `test_a_foreign_save_into_a_tombstoned_index_is_refused`
  on its branch (quest/xapiand/one-delete journal, step 2a). Its suite runs the race once it lands.
- test_loop_yield :855 and :859 (hunt row 15) and test_index_delete_http's foreign-schema race ("did not open by the
  request's deadline", the D208 deadline), both in gate 261217-065318-8f1959 under heavy load: known load flakes in
  files outside this quest (indexing-restructure's, one-delete's), recorded, not fixed here.
- The heap-use-after-free at exit in `task::detail::transfer` (TSan, `atexit(cleanup_manager)` running control
  coroutines after the main thread's TLS destructors): clean-close's, sent as its msg-10.
