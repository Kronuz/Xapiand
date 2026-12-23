# root-write-not-leader: journal

State: working: option R built (Xapiand:8e650d6f8); probe 261223-035122-fbfd85 checks it before the evidence round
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

1. Once fbfd85 passes: A1 plain job + --fails-without at m1; A2 job (see Doing); A3 20-run probe; TSan; verify; push.

## Blocked on

Nothing. membership_root.* is outside the file set until cert-renewal lands (msg-1): the lead adds it, then I
merge master.

## Decisions

- msg-1 (lead, 2026-12-23): Option R ruled. Answer: built at Xapiand:8e650d6f8. The membership_root edit
  is `submit` (an `apart` flag answering `unplaced`; other callers keep `failed`) and the answer types
  (`AttributesAnswer::Outcome::unplaced`, `CreateAnswer`), nothing near cert-renewal's `cold_issue`.
  shard_map.cc serves unplaced as `not_leader` and retries it at the coordinator; docs/mechanisms/
  shard-groups.md says how.
- Option P (a role pre-check) was not built.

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

Probes (no criterion):
- 261223-034253-0b1247 at ada5fea38 (unfixed): N1 reproduced, 5 of 5 runs FAIL at
  test_cluster_node.cc:2279 (unknown == 0), 2-64 unknowns per run.
- 261223-035122-fbfd85 at 8e650d6f8 (fix): root_write_handoff x5, root_read_handoff, view_write_answer,
  shard_map attributes. Pending.
- Mutant refs: refs/mutants/root-write-not-leader/m1-ignore-unplaced (f9e85fa63: the shard map neither
  retries nor serves unplaced, for A1) and m2-placed-as-unplaced (b990d70e7: every unapplied write,
  proposed or not, answers unplaced, for A2).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- root_write_handoff runs one writer of h, so any conflict is a failure (a retry after its own apply would
  show as one); creates go on a second thread to put more asks in the lag window.
