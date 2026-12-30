# linearizable-get-rejected: journal

State: waiting on jobs 261230-051020-bbdc01 261230-051023-1fe096 261230-051038-afd571 261230-051040-eada46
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

## Next

1. Jobs: A1 (a1_reason.sh at fee31f6cc), A2 (test_job.sh at head), A2 fails-without (mutant_job.sh: the fix
   reverted by perl in the job, then the test), A3 (f1_repro.sh at head). Scripts in
   ~/.scratch/xapiand/linearizable-get-rejected/.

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
| A1 | 261230-051020-bbdc01 (a1_reason.sh at fee31f6cc, pending); cause at src/database/shard_group.cc:1112 (caught_up rethrew consensus::rejected) -> src/server/http_utils.h:146 (500); reason NotLeader |
| A2 | 261230-051023-1fe096 (test at b98d8b213, pending); fails-without 261230-051038-afd571 (mutant, pending) |
| A3 | 261230-051040-eada46 (F1 repro at b98d8b213, pending) |
| A4 | CI's, at the landed commit |

Examined: 261230-044202-d38543 (probe at fee31f6cc, exit 1 by design: its script fails on any 500; 660 linearizable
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
- R2 refusal_kind (shared with propose_entry) counts LeaderMustTransfer as passing, per the quest's list; at the pin
  no proposal or read is refused with it, so writes change in name only. reject_reason names every reason.
- R3 Class: a consensus refusal of a group call reaching HTTP unmapped. Sites checked: read_caught_up and caught_up
  (fixed), propose_entry (mapped already), propose_aborts (swallowed by design), the root's read/applied
  (membership_root.cc:761, 825: any exception -> no leader / nullopt).
