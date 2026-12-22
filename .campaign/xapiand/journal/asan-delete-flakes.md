# asan-delete-flakes: journal

State: ready for review (correctness APPROVE at dbb87fa12, accepted); A3's fix moved to quest name-recovery-window
Quest: .campaign/xapiand/quests/asan-delete-flakes.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 (2026-12-21). Power-cut flake root-caused (test model) and fixed at Xapiand:114e24f71; name_recovery
  diagnosed (test model, file held by root-close-deadline): exact edit under Blocked on. Mutant
  `mutant/asan-delete-flakes-settle` (head with the settle removed, gate kept). Probe
  ~/.scratch/xapiand/asan-delete-flakes/root_window_probe.py shows the root's two-voter window.

## Next

1. Lead: apply the Blocked-on edit (or widen the file set), then run A3's 10 rounds with it; CI for A4; a correctness review.

## Blocked on

- None: the lead moved A3's one-line fix to quest name-recovery-window (after root-close-deadline).

Earlier:

- lead (root-close-deadline holds tests/cluster/test_cluster_process.py): A3's fix, one line in
  `test_name_recovery` (tests/cluster/test_cluster_process.py:1165), before `wipe(three, id3)`:

  ```python
          check(root_grown([one, two, three], 3, 120.0), "the root grows to three voters before a member dies")
  ```

  Cause: the root grows 1 -> 3 voters one promotion at a time (strata `placement/repair.hh` step 2,
  "promote a learner ... else add one"), so it holds {node1, first joiner} while the second learner
  installs (slow under ASan, B45). The test kills node3 right after it joins; when node3 is that
  first joiner (id 2 in run 50916740996), one voter of two is left: no root leader answers. The
  down line comes only from a root leader's liveness table (membership_node.h:248), which a leader
  without quorum keeps only until it steps down (the probe saw it logged here, CI did not), the
  wiped node3 is never refused (admission needs the leader) and `node remove 2` answers "no root
  leader answers": the four FAILs, then the 180 s ctest timeout. Rare: it needs node3 to join first
  (the first learner is the up node in no member with the fewest groups, ties to the lower id,
  repair.hh:323-328) and the kill inside the window. The second wipe already waits for
  `root_grown(..., 3, ...)` (line 1172); the edit makes the first one symmetric. Recommendation: the
  lead folds it into root-close-deadline, or lets this quest's file set take that file for one line.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261221-233013-9a79ea (lead: the 50 rounds rerun at the merged head, tagged A1,A2); 261221-221456-1e464f passed (0 of 50 rounds failed beside 4 busy processes, at f601f3555); 261221-225854-d99909 fails-without held (mutant 8f000906bc3c: 3 of 3 rounds failed, FAIL test_index_delete.cc:1749-1750 at create cuts 0-9, each "listed: 2a:pending") |
| A2 | 261221-233013-9a79ea (passing run tagged A2) and 261221-225854-d99909 (fails-without); cause: tests/test_index_delete.cc check_listed (was :1699 at master) read the list right after a found whose promote (pending -> live) src/database/pool.cc:1454 posts unwaited on `replica_work_` (DatabasePool::listed_live, called at src/database/shard.cc:378); test model, not product: the `pending` entry carries the marker's bytes, which a start writes again (L3, L4). Mutant: 261221-225854-d99909 (held): the failure line now prints group 0x2a (42) `pending`, the cause named, at every create cut that founds anew (0-9; CI's 0, 1, 2, 4, 5, 9 among them). |
| A3 | diagnosed (Blocked on); 261221-221519-0e48ba passed (10 rounds beside 4 busy processes, about 24 s each, at the head without the held edit: the window is rare here); cause shown by probe 261221-225900-662ccc (passed: window voters {node1, node2}, node2 killed, no root leader answers; three voters, one does; its first run 261221-221521-41fade: window voters {node1, node2}, node2 killed, no root leader answers; with three voters one does) |
| A4 | CI on push |

Other jobs: 261221-233011-dad5d6 (build-test at the merged head); 261221-221521-41fade is waived at landing (its own too-strict check). 261221-221109-5fbbce (the ASan+UBSan build, passed in 32 min); 261221-221502-f2c54c and
261221-221506-6383a5 did not run (exit 125: the slot's build stamped at another commit), resubmitted
with `--build` as 261221-225854-d99909 and 261221-225858-2fc544 (probe: master's test, 50 rounds,
the flake's rate here: 25 of 50 rounds failed at master's bd2c3a9f7, each "create, cut at 6", against
0 of 50 at the head under the same load). 261221-221521-41fade failed on the probe's own expectation: inside the window
the leader still logged "node 2 suspect -> down" (a leader without quorum sweeps until it steps down),
but no root leader answered `token list`; the probe now checks only the leader (261221-225900-662ccc).

## Result

Power-cut flake: master fails 25 of 50 rounds under ASan + 4 busy processes here (261221-225858-2fc544),
the head 0 of 50 (261221-221456-1e464f); the mutant fails 3 of 3 at every create cut 0-9 with the entry
`pending` (261221-225854-d99909). name_recovery: cause shown by 261221-225900-662ccc, fix held (Blocked on). Change: tests/test_index_delete.cc only (`PoolTestAccess::settle_list_work`,
`ListGate`, check_listed settles first; its failure line lists each entry's state).

## Messages

- Coordinator (2026-12-21, refused 261221-221502-f2c54c and 261221-221506-6383a5; asked for separate
  slots -mut and -base with cold builds): before it arrived both were resubmitted in this slot with
  `--build 'ninja -C build-asan <target>'`, the form the refusal names ("a --build ... ending
  `ninja -C D` ... in the slot"); an incremental rebuild of one TU instead of two 32-minute cold
  builds. The mutant ran and held (261221-225854-d99909); 261221-225858-2fc544 (base probe) and
  261221-225900-662ccc queue the same way. Nothing chains after the fails-without job. If the lead
  still wants separate slots, say so and I resubmit there.
- Same message, 41fade: it confirms A3's cause (window voters {node1, node2}, node2 killed: no root
  leader answers `token list`; with three voters, one does) and refutes one sub-claim (that no down
  line is logged: a quorum-less leader logged it here). Exit 1 was the probe's own expectation on the
  down line; 662ccc checks only the leader.

## Rulings I made

- R1 Test model, not product. The CI signature (marker live; `listed` and `settled` both false, at
  create cuts 0, 1, 2, 4, 5, 9; never at a drop cut) is exactly an entry still `pending`: only the
  create loop founds anew in the checked Server, and only a found posts a promote. No durability gap:
  promote is unwaited by design (replica_list.h `promote`, L3) and a start settles a `pending` entry.
- R2 The fix waits for the list work (`strata::executor::group::wait`), not a poll with a bound: the
  promote is the only posted work a found adds, so a wait is exact. The gate (a posted item blocking
  until check_listed releases it) forces the losing interleaving every create cut, so the mutant
  fails deterministically instead of only under load.
- R3 Class: "a test reads a replica-list state that a posted, unwaited step changes". Sites in
  tests/: check_listed's create caller (fixed, gated); its drop caller (reads after a start only:
  start puts synchronously, settle is a no-op); test_index_delete.cc:436, :520 (after a start, sync);
  :665 `live_within` (a wake opens on another executor, then promotes: polled with a 10 s bound,
  left as is); test_index_delete_node.cc:608 (reads an entry an earlier start put). No other site.
