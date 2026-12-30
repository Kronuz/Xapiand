# linearizable-get-rejected: journal

State: waiting on jobs 261230-090158-e7602b 261230-090201-d3bc52 261230-090203-8a2358 (evidence round at 073a115f5)
Quest: .campaign/xapiand/quests/linearizable-get-rejected.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Cause (A1, by reading): a read=linearizable get runs Shard::engine_for_read (src/database/shard.cc:1627) ->
  ShardEndpoint::caught_up (src/database/pool.cc:445) -> caught_up(ShardGroup&) (src/database/shard_group.cc:1112),
  which caught only consensus::closed and rethrew consensus::rejected raw; catch_http_errors
  (src/server/http_utils.h:146, std::exception) answers it 500 "consensus call rejected". read_caught_up (the ready
  point's) mapped NotLeader/NotReady only. At the consensus pin (1f288fc) a read is refused only Busy, NotLeader,
  NotReady or DuplicateRequest (core_reads.h). Which one F1 hit: probe job 261230-044202-d38543 at fee31f6cc (the
  reason named in the error, status unchanged): F1's repro, 660 of 2447 linearizable gets 500, first at 5.5 s
  before the first fault at 8.1 s, at all three nodes; every logged refusal "refused the read: not the leader"
  (NotLeader; no other reason). The job exits 1 by design (its script fails on any 500).
- Fix (b98d8b213): read_refusal(reason, leader) in shard_group.cc/.h, the one mapping both barriers
  use: NotLeader/NotReady -> NotLeader (busy, 503, relayed as not_leader); Busy/LogFull/LeaderMustTransfer -> busy
  (503; every 503 gets Retry-After, search_views.cc:4352); the rest errc::internal naming the reason.
- Test: tests/test_linearizable_rejected.cc (each reason through read_refusal and catch_http_errors; both barriers
  at a replica of a 3-voter group whose peers never answer -> NotLeader 503). Both TUs compiled locally; the test's
  first run is its A2 job (lead: builds over ~5 min go as jobs).

- Round 2. A2's head build (261230-051023-1fe096) failed in the job's slot, its error hidden by test_job.sh's
  `ninja | tail -3`; both TUs (shard_group.cc, the test) compile at the head (-fsyntax-only), CI built and passed
  test_linearizable_rejected at cc757f0b6 and the mutant built in the same slot after: no compile error in the code.
  test_job.sh now logs the build, prints its error lines and exits 1 on a failed build or a missing binary.
- CI at cc757f0b6 failed test_pool's test_only_a_passing_refusal_is_busy (tests/test_pool.cc:4036): R2's
  refusal_kind change made a proposal's LeaderMustTransfer busy. Reverted (e2b1c8d7d): refusal_kind is master's;
  read_refusal answers LeaderMustTransfer busy itself (R2 replaced). Mutant script's third edit follows it.
  CI's other failure, cluster_server_root_write_handoff (test_cluster_node.cc:2321), fails on master too (CI run
  52748894896 at Xapiand:04454d449): pre-existing.
- A3's one 500 (261230-051040-eada46): GET /gate_blobs/b1 read=prefix at node1, launch 2 (after its kill9), 20.47 s:
  "A stored blob's record ends before its locator's size" (errc::corrupt, read_stored, src/database/shard_group.cc:200,
  from ShardEndpoint::storage_read_blocking, src/database/shard.cc:1538). Transient: the same read at node1 answered
  200 76 ms later and every later one. Another mechanism (blob volume bytes vs the index's locator at a replica
  catching up), not a consensus refusal: under Blocked on. f1_repro.sh now judges linearizable gets only and prints
  every 500 and the request errors the nodes logged.
- Merged master (681130b6e).

## Next

1. Jobs at 681130b6e: A2 (test_job.sh), A2 fails-without (mutant_job.sh), A3 (f1_repro.sh, judging linearizable
   gets). A1 stays at fee31f6cc (the commit that names the reason with the status unchanged; at the head the reason
   answers 503): the lead's call whether that row stands or is waived. Scripts in
   ~/.scratch/xapiand/linearizable-get-rejected/.

## Blocked on

- Lead: A3's prefix 500 is another mechanism. A read=prefix GET of a blob at a replica just restarted after kill9
  answered 500 "A stored blob's record ends before its locator's size" (src/database/shard_group.cc:200, errc::corrupt,
  via src/database/shard.cc:1538 storage_read_blocking): the replica's index named a volume record its vol file did
  not hold yet, and 76 ms later it did. Either the index view is published before the file set's write of the same
  entry reaches the volume, or catch-up installs them in that order. Options: (a) a new quest on blob visibility at a
  replica (index view vs file-set write order, D16); (b) a stopgap mapping a short record to a 503 (hides a real
  corruption as retryable: not recommended). Recommend (a). The A3 script judges linearizable gets, as A3 states;
  "zero 500s" holds only once (a) lands, so A3's row needs the lead's ruling on that clause.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261230-051020-bbdc01 (a1_reason.sh at fee31f6cc, passed: every refusal NotLeader); cause at src/database/shard_group.cc:1112 (caught_up rethrew consensus::rejected) -> src/server/http_utils.h:146 (500) |
| A2 | 261230-090158-e7602b (test at 073a115f5, pending); fails-without 261230-090201-d3bc52 (mutant at 073a115f5, pending) |
| A3 | 261230-090203-8a2358 (F1 repro at 073a115f5, linearizable gets judged, pending); the prefix 500 clause: Blocked on |
| A4 | CI's, at the landed commit |

Examined: 261230-051023-1fe096 (A2 round 1, failed: slot build error hidden by the script's pipe, script fixed),
261230-051038-afd571 (round 1 mutant, failed as required; superseded: the test and the code it reverts changed),
261230-051040-eada46 (A3 round 1, exit 1 on one prefix 500, written up under Blocked on), 261230-044202-d38543 (probe at fee31f6cc, exit 1 by design: its script fails on any 500; 660 linearizable
500s, all "not the leader").

Messages: msg (lead, F1 located, one mapping for both barriers): done, read_refusal is the one place (R1).
msg (lead, no long bare quiet light holds): stopped my full Debug build by its PID; tests now build in jobs only.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R1 One mapping (read_refusal) for both read barriers (lead msg: one place). NotReady at a read is NotLeader,
  as read_caught_up already answered: the relay's not_leader retry then answers 503 with Retry-After.
- R2 (replaced in round 2) refusal_kind stays master's (test_pool pins a proposal's LeaderMustTransfer as internal);
  read_refusal maps a read's LeaderMustTransfer to busy itself, per the quest's list. reject_reason names every reason.
- R3 Class: a consensus refusal of a group call reaching HTTP unmapped. Sites checked: read_caught_up and caught_up
  (fixed), propose_entry (mapped already), propose_aborts (swallowed by design), the root's read/applied
  (membership_root.cc:761, 825: any exception -> no leader / nullopt).
