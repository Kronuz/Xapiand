# replica-missing-prefix: journal

State: waiting on jobs (evidence round at 51531b4ae; ids follow) 270101-161025-d2defd 270101-161032-1b3164
Quest: .campaign/xapiand/quests/replica-missing-prefix.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 (D248, option 2), merged master at cbcd15561. 43ac8e138: the test switch and the A2 test.
  src/cluster/groups.cc: XAPIAND_INSTALL_FETCH_DELAY_MS (test builds only, XAPIAND_CLUSTER_TEST_SWITCHES) holds every
  install fetch until the process has run that long. tests/test_replica_prefix.py: node3 stops, 4 writes with
  commit=true and a POST :commit cut the leader's log, node3 restarts with a 40 s hold; read=prefix at node3 must 404
  (the control: the replica is empty), then GET and HEAD of each write and :count at node3, concurrently, must answer
  the write within 8 s + 4 s; with node1 and node2 SIGSTOPped a GET must answer 503 within the same bound.
- 51531b4ae: the default read takes the barrier. search_views.cc: query_field_maker's QUERY_FIELD_VOLATILE sets
  `primary` (the barrier) by default, read=prefix and ?volatile=false clear it; read_flags() is DB_OPEN plus
  DB_LINEARIZABLE unless prefix, at get, HEAD (now parses read=), metadata, index GET (retrieve_database), info,
  dump (document and database), search, count. Each in-place view's first read goes through first_read(), which
  returns a NotLeader refusal; read_at_leader() routes it to the leader (routed_elsewhere with to_leader: Node::route
  with read=false, route_write's leader path) or rethrows it for a relayed read (HttpRelay's not_leader makes its
  router follow). relay_shard: a part refused at a holder goes to the leader once. search_host.cc PoolShards: a part
  whose barrier raises NotLeader answers "not held", so the asker moves on to the next replica.
- Until the shard side (Blocked on) raises NotLeader at half the bound, a replica awaiting its install waits the
  whole bound in ShardEndpoint::caught_up (pool.cc:445) and answers 503 errc::not_available: bounded, never 404. So
  the A2 test fails at 51531b4ae by design (503 instead of 200); the probe at the head shows it.

## Next

1. Read the jobs: 270101-161025-d2defd (fails-without at 43ac8e138) must fail at the 404 checks (not at the control, the commit or the
   start); probe 270101-161032-1b3164 at the head must show 503s within the bound and no 404.
2. When the lead widens the set (Blocked on): the shard side's half-bound refusal, the ctest registration, then the
   A2 plain run, A3 (stop_quorum 20x loaded), A6 docs, A5 measurement, A4 pin bump after snapshot-begin-resend.

## Blocked on

Lead: widen the file set when deposed-turn-held lands. Exactly what the shard side needs (planned diff):
- src/database/pool.cc ShardEndpoint::caught_up (:445) and pool.h (:360): a read barrier's variant
  (engine_for_read's, not take_turn's ack=none catch-up at :432, which keeps the whole bound). At a replica that does
  not lead (`co_await leadership(*group_)`, term 0), its expiry is half of what remains of the bound
  (`now + (bound.deadline() - now) / 2`); at that expiry it raises `NotLeader(leader, "The shard's replica here has
  not caught up with its group by half the request's bound")`, the leader its driver knows (0 for none). At the leader,
  or with no group, the whole bound and today's errc::not_available 503.
- src/database/shard.cc:1675 Shard::engine_for_read: calls that read variant with DB_LINEARIZABLE.
- src/database/shard_group.cc:1200 caught_up: unchanged (it takes the token; the expiry is pool.cc's).
- tests/cluster/CMakeLists.txt: register `replica_prefix` (python3 tests/test_replica_prefix.py $<TARGET_FILE:xapiand>,
  TIMEOUT 300, SKIP_RETURN_CODE 77) beside stop_quorum; the file set has tests/test_replica_prefix* but not the
  registration.
- Optional, my recommendation no: src/database/utils.h rename `query_field_t::primary` to `barrier` (it now means the
  read takes the barrier); the views are its only users.
Lead, a question (decision): read=linearizable now names the same read as the default (the barrier, with the
forward once the shard side lands). The quest says "read=linearizable today's leader read": today it is the same
follower barrier at a holder (only info routed it to the leader). Options: 1. one read, linearizable a synonym of
the default (what 51531b4ae does: same guarantee, a refusal forwards instead of a 503); 2. linearizable keeps the
whole bound with no forward (needs a tri-state in utils.h). Recommendation: 1.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `.campaign/xapiand/journal/replica-missing-prefix.md`, "A1: the cause" below |
| A2 | pending: 270101-161025-d2defd (fails-without at 43ac8e138, the switch and test before the barrier); the plain run waits the shard side |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |
| A6 | <no evidence yet> |
| A7 | <CI at the landed commit> |

Jobs examined for A1 (failed by design, a repro and a probe): repro 270101-104111-2733e9 (round 5 of 18 FAILED,
missing [0, 1]); probe 270101-112801-fbaf61 (the 404s before each install; it replaces 270101-110219-fcd31f, the same
probe forced once more); probe 270101-125452-b417a8 (C2: round 22 FAILED, the lost Begin's 60 s).

### A1: the cause

No gap, no skipped entry: node3's replica held nothing of `kept` until its install, and served the reads anyway.

- What node3 held: after the failed round its kept/strata/seg-1.sx is byte-identical to node1's (cmp) and holds
  d0-d19; it arrived by install (manifest-2; node1 and node2 hold manifest-1), written 10:54:32, while node3's
  third life was Ready at 10:53:31.24. node3 never applied a command of kept from the log in any of its three
  lives ("at most 0 bytes" at each close): it stopped before the writes reached it, and later only installed.
- When: node3's restart beside node1 (its third life; in passing rounds the install lands in the second or the
  third life within 1.1 s). The reads of d0 and d1 took 30 s each (`landed` retries until 2xx) and met an empty
  replica; the install came ~61 s after Ready (C2), so d2-d19 read after it.
- C1, the wrong answer: a default (prefix) read at a holder is served in place from whatever the replica applied,
  an empty replica awaiting its install included. src/cluster/node.cc:909-911 (`read && holds` -> in place),
  src/server/search_views.cc:2614-2618 (DB_OPEN, no DB_LINEARIZABLE unless read=linearizable), :2623-2627
  (docid 0 -> write_document_not_found, 404). The probe shows it in passing rounds: 4 of 9 rounds' first read of
  d0 at node3 answered 404 and turned 200 0.03-1.1 s later at the install's rename.
- C2, the window's length: the install to the restarted node3 came ~60 s late in the failing rounds (consensus
  Timing::snapshot_timeout 60000, include/consensus/types.h:116): probe 270101-125452-b417a8 placed it, a Begin
  lost in the transport and never resent (Doing, the probe's entry); not the fetch lane (fetches took 0-1 ms).
- Ruled out: a log gap or an entry applied past one (the segment is the leader's bytes; install moves it whole,
  group-install.md); the hunt row's candidate F2 (the root copy a known pin's admission leaves stale): the replica
  was empty, whatever the root named; a read served from another state than the replica's (the 404s end exactly
  at the install's rename).

The class (one line): a replica answers a read from its applied state without knowing it has caught up with
its group's commit. Its sites, each with its verdict:

| Site | Verdict |
|---|---|
| GET /i/id, retrieve_document_view (search_views.cc:2593, :2614) | in the class: the failure |
| HEAD /i/id, document_exists_view (:973) | in the class: 404 for an acknowledged write |
| index GET (schema, settings), retrieve_metadata_view :1578, retrieve_database_view :1910, routed by the first shard | in the class: a behind holder answers an older schema or settings |
| info_view :1722 (one shard, and fan_view's parts with read=true), dump_document_view :2150, dump_database_view :2191, check_database_view :2543 | in the class: counts, dumps and checks from a behind replica |
| search and count: replica_order asks this node first when it holds the shard (distributed-search.md:26; search_host.cc:489 PoolShards opens DB_OPEN) | in the class: acknowledged documents missing from hits and counts |
| writes' prepares and written reads (written_key, RESTORE slices) at the leader, after its ready point | not in the class: the ready point reads at the leader's barrier (journal-durability.md "The ready point per term") |
| read=linearizable / volatile reads (DB_LINEARIZABLE, shard.cc:1674 caught_up) | not in the class: the follower barrier, bounded by cancel only (no 503 bound: folds into the fix) |
| a reopen's replay (readable() false): stored blobs wait (shard_group.cc:1221) | not in the class for documents: strata's head is at or past them; blobs already wait |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Round 1: the forward reuses Node::route's leader path (read=false, route_write, which follows a not_leader to the
  leader it names); no node.cc change: an entry taking the refusal's leader as a hint would need src/cluster/server.h
  (the server's seam), outside the set, and route_write's first target is the hinted leader or the record's first.
- A metadata write opens DB_OPEN | DB_WRITABLE with no barrier: it is served at the leader past its ready point.
  DB_WRITABLE no longer rides on reads (it gated only writes and schema writes). check_database_view is unchanged: a
  check of the replica here.
- The A2 test runs directly in jobs (python3 tests/test_replica_prefix.py build/bin/xapiand): its ctest registration
  is tests/cluster/CMakeLists.txt, outside the set (Blocked on).

- msg-1 answered: C2 only in this session; C1's files untouched until the owner rules.
- Probe instrumentation lives on a local off-branch commit (probe/replica-missing-prefix-transfers, fa49e5135, a child
  of a8ff14c0d), run with `--commit`: the quest branch carries no probe code.

- Probes run from scratch scripts outside the checkout (probe.py wraps tcp.http_get and lists kept's files every
  20 ms; keep_failed.py keeps only the failing round's root): no test change for a probe.
- 270101-112801-fbaf61 is the same probe forced once more, since 270101-110219-fcd31f passed 18 of 18 (it passed 18 of
  18 too and kept no passing round's logs).
- No groups.cc change for C2: the probe shows the lost frame below Groups; the wake-drop draft stays a scratch patch.
