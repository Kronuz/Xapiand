# root-write-not-leader: journal

State: blocked on lead: the fix needs membership_root.cc/.h (cert-renewal holds them); ruling asked under Blocked on; probe 261223-034253-0b1247 queued (A1 test at the unfixed code)
Quest: .campaign/xapiand/quests/root-write-not-leader.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Plan (2026-12-23). Neither fix of N1 stays in shard_map.cc:
  1. `serve`/the leader branch answering not_leader "when its replica does not lead": shard_map's
     only role signal is `leads()` = `RootRecords::leader()`, the copy (`snapshot_.leader`), which is
     exactly what lags. The replica's role is reachable only by `RootRecords::replica()`, blocking and
     "from a thread that is no loop" (membership_root.h:197), never on the home loop. A pre-check
     would also race (deposed between the check and the submit): it narrows the window, never closes it.
  2. "Not proposed" apart from unknown: the distinction exists below and is lost in membership_root.cc.
     consensus refuses a propose NotLeader only before placing it (core.h:1249 at consensus:bc89f1a);
     strata's writer turns NotLeader at its read or its propose into `deposed` -> `forward`, and NotReady
     or Busy into `unavailable`, both "nothing placed" (group/submit.hh at strata:be39b21b).
     membership_root's forward answers `next_step::unavailable` with no reply, and `submit`
     (membership_root.cc:702-714) folds it into `Outcome::failed` beside an unapplied reply and other
     rejections. Then replace_attributes answers unknown (:852-861), and create_index nullopt (:765),
     which shard_map's `reply` turns into a record-less answer, not nullopt: no retry predicate in
     shard_map can see it.
  - Retrying every unknown write in shard_map closes A1 and breaks A2: a placed entry whose leader is
    deposed may still commit; the stamped retry then answers conflict for its own apply, a create the
    record it already made. Not a double apply, but a wrong outcome, which A2 forbids.
- A1's test drafted: `root_write_handoff` (tests/cluster/test_cluster_node.cc, ctest
  cluster_server_root_write_handoff): root_read_handoff's fixture, one replacer of h at the stamp it
  read (applied must name its attributes past the stamp's version, h's group) and one creator of fresh
  paths (its own one-shard record), no unknown, no other. Uncompiled locally (no .deps here); a probe job
  at this unfixed commit builds it and should reproduce N1.

## Next

1. Lead rules on Blocked on; then the fix, A2's test, mutants, A3 probe, TSan, verify.

## Blocked on

Lead: the fix needs membership_root.cc and membership_root.h (cert-renewal holds them).
- Option R (recommended): `submit` returns a new `Outcome::unplaced` when the writer answers
  `next_step::unavailable` with no reply (deposed or unready before placing); everything past a placement
  stays `failed` (unknown). `AttributesAnswer::Outcome` gains `unplaced` (membership_root.h:124), answered
  without the after-read; create_index reports unplaced apart from nullopt (its `done` takes the record
  and a `proposed` flag, or a small answer struct). shard_map.cc: `answer` passes unplaced on, `serve`
  answers it `Status::not_leader` (hint: the remote leader), the leader branch retries it by `again`.
  No wire or format change. About 30 lines in membership_root.*, the rest in my file set.
- Option P: a non-blocking role flag on RootRecords (set on the group loop at a role change) and a
  pre-check in serve and the leader branch. Also membership_root.h, and racy: not recommended.
- Sequencing: R after cert-renewal lands (or the lead adds membership_root.* to this quest's file set
  with cert-renewal's owner's yes). Until then I hold; the A1 test and its reproduction probe stand.
- A2's test under R: 3-voter root, both followers stopped, a replace at the leader is placed and never
  commits: it answers unknown; followers restarted before its deadline, it is not asked again (the
  coordinator's `asked()` unchanged, the record at h's stamp or past it by that one entry, never a
  conflict). Mutant: `failed` mapped to `unplaced`.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

Probes (no criterion): 261223-034253-0b1247, root_write_handoff x5 at ada5fea38 (unfixed): builds the
test and should fail (reproduces N1); a pass means the test misses the window and needs widening.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- root_write_handoff runs one writer of h, so any conflict is a failure (a retry after its own apply would
  show as one); creates go on a second thread to put more asks in the lag window.
