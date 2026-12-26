# delete-unknown-reread: journal

State: waiting on jobs 261226-032356-fdb510 261226-030209-23bc07
Quest: .campaign/xapiand/quests/delete-unknown-reread.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- T1 code at Xapiand:4a190fb03 (the rule at the three sites, the seam, five node cases), docs at Xapiand:a77af7e59.
  Probe 261226-004401-fbfbae (targeted build): the five new cases pass (tombstone sends [0] committed, [0,1] lost;
  every send lost: [0,1] then 503 outcome-unknown; 300 ms bound: [0], not sent again; ack [0,1] lost, [0] committed
  with the leave answering true; schema [0] committed, [0,1] lost), and N22, R6 pass. 261226-001053-8ab512 timed out
  in a fresh slot's full build (no result).
- Fix round 1 (review delete-unknown-reread-correctness, CHANGES at Xapiand:c275cb274), code at Xapiand:c8248ffad
  (master merged at Xapiand:8361983db). F3 by the lead's ruling: after any tombstone send (unknown or conflict) a
  tombstone, no record or a record of another group answers 204 (`sends != 0`; the unknown read's text too). Step
  points `tombstoning` (before each tombstone send) and `unknown` (after one answered unknown). New node cases:
  test_an_unknown_tombstone_reads_the_delete_made (F1 a, b), test_a_tombstone_that_conflicted_reads_the_delete_made
  (F3: tombstone, absent, anew), test_an_unknown_ack_is_sent_once_more (F2); the deadline case now holds the reactor
  at the second `tombstoning`, after its read, so only the guard stops send 1 (the third gap the review names, closed
  whatever 261226-030209-23bc07 shows). Faults' hold dropped (unused). The F3 case also checks it took the conflict
  branch (no `unknown` step), Xapiand:6cde0e7ca. Probe 261226-031846-1e5c32 was cancelled by the head's move; probe
  261226-032356-fdb510 waits behind 56 queued jobs, so the round's evidence waits for it: `--for` jobs
  need State "ready for review", which stays unset until the code has passed a run.

## Next

1. Probe 261226-032356-fdb510 (the new and related node cases at Xapiand:6cde0e7ca, the round's code) must pass first;
   if it fails, fix and probe again. Once it passes: commit State "ready for review", then run
   ~/.scratch/xapiand/delete-unknown-reread/submit.sh (the round's 16 evidence jobs: node and parity cases at the head,
   each mutant's case `--fails-without`) and `campaign verify delete-unknown-reread --for A5`; set State "waiting on
   jobs <ids>"; push the branch and the mutant refs. The mutants were remade at Xapiand:1bcda77a2 (journal-only past
   the code); remake them with mutants.py only if the code changes.
2. Read 261226-030209-23bc07 (the old deadline mutant at its old case) when it ends; whatever it shows, the reworked
   deadline case and its new mutant decide A3's guard.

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
| A1 | 261226-030123-1ea58f (parity delete cases x6, committed), 261226-030128-7ca4d4 (x6, lost), 261226-030118-81aed2 (node cases); fails without: 261226-030134-d35391, 261226-030139-81a4c1 (parity at mutant/tombstone), 261226-030145-f2523c (node case at mutant/tombstone): pending |
| A2 | 261226-030118-81aed2 (ack and schema cases); fails without: 261226-030151-02d82f (mutant/ack), 261226-030157-0c6f54 (mutant/schema): pending |
| A3 | 261226-030118-81aed2 (sends counted [0] / [0,1], none late; every send lost: [0,1]; 300 ms bound: [0]); fails without: 261226-030203-f4c737 (mutant/once-more), 261226-030209-23bc07 (mutant/deadline): pending |
| A4 | [artifact] docs/mechanisms/index-delete.md (unknown row; "A root write answered unknown"), docs/design/one-delete.md (Ownership row), docs/dev/explore/loaded-suite-flakes.md (item 5, the table row, the H1 paragraph) at Xapiand:a77af7e59 |
| A5 | 261226-030220-f31e6d (build-test): pending |

Mutants: refs/heads/mutant/delete-unknown-reread/{tombstone,ack,schema,once-more,deadline}, each the head
Xapiand:c275cb274 with one fix undone (made by ~/.scratch/xapiand/delete-unknown-reread/mutants.py, plumbing only).
Examined: probe 261226-001053-8ab512 (timed out in the fresh slot's full build, no result); probe
261226-004401-fbfbae (passed).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R1 The delete's re-read that finds a record of another group (erased and made anew since the unknown send, which
  only a delete does) answers 204 and sends nothing: a re-send there would delete an index created after this
  delete took effect. A1 says "a re-send at the stamp it read otherwise"; this narrows it for that one case.
  Confirmed by the lead (fix round 1 assignment, 2026-12-26). Same group at a newer version, no tombstone: sent at the new stamp (the first did not apply: a tombstone
  stays one until erased).
- R2 "At most once more" counts unknown answers: after a second unknown the read decides (tombstone, no record or
  another group: 204) or the delete answers 503 outcome-unknown. A conflict answer stays the existing conflict loop
  (16 attempts, the deadline).
- R3 The seam is `index_delete::fault` (index_delete.h, beside `step`), asked per send with the write's name, path,
  send number and deadline; `send_root_write` holds the one deadline guard (no send after the first at or past the
  deadline). Unset by a test it defaults to XAPIAND_ROOT_WRITE_FAULT (committed|lost: each tombstone's first send), the
  switch the parity cases run under; the explorer's probe also limited it to multi-node indexes, dropped here.
- R4 The leave after an unknown ack re-runs its drop when the tombstone still names this node: the drop is idempotent
  (a restart's resume runs it the same way).
- R5 F3's rule covers R1's branch too: after any tombstone send, a conflict included, a record of another group answers
  204 and sends nothing (`sends != 0 && group != sent`). The class is one: a conflict may be this write's own commit
  (membership_root.cc:953-962), so a re-send at a new group can delete an index made after this delete took effect,
  as after an unknown answer; the lead's racing-deletes decision allows the 204. The unknown read's text after a
  conflict says the outcome is unknown, not "nothing is deleted", for the same reason. Mutant raced-anew undoes it
  alone, so the lead can drop it by reverting one condition.
- R6 Two test step points in `run`, beside `absent` and `committed`: `tombstoning` before each tombstone send (a
  racing write between the read and the send, and the deadline case's hold after the read) and `unknown` after an
  unknown answer (an erase or a create before the re-read). Unset in production, `at` returns at once.

## Findings (review delete-unknown-reread-correctness)

- F1 fixed: `unknown` step point; test_an_unknown_tombstone_reads_the_delete_made: (a) the leave erases the record
  while the DELETE waits after its unknown answer: 204, sends [0]; (b) the record also made anew: 204, sends [0], the
  new document served. Mutants absent (`co_return false`) and anew (R1 branch removed).
- F2 fixed: test_an_unknown_ack_is_sent_once_more: ack every send lost: the DELETE's leave sends [0,1] (204, logged),
  a holder's leave sends [0,1] again and raises "did not answer the leave's ack", the tombstone stays. Mutant
  ack-twice (the leave's `unknowns == 2` raise removed).
- F3 fixed by the lead's ruling (and R5): `sends != 0` at the absent, tombstone and made-anew branches.
  test_a_tombstone_that_conflicted_reads_the_delete_made reaches it with a node case: the DELETE waits at
  `tombstoning`, a racing DELETE tombstones the index (its leave failing, so a tombstone; or erasing; or erasing and
  a write re-creating it), then the first send conflicts and the re-read answers 204, sends [0,0]. Mutants
  raced-absent, raced-tombstone, raced-anew (each site back to `unknowns != 0`). The root's own conflict-for-commit
  answer (membership_root.cc:953) is unchanged: a wire meaning, the owner's.
- F4 follow-up, not fixed: the leave's "not named, others named" branch needs a two-node case; it changes only a
  relayed DELETE's status. Hunt candidate for the lead.
- F5 no change: harmless as the review says (the record holds the wanted bytes; the conflict path re-merges).
- F6 fixed: `run`'s header names a record made anew, and the conflict (index_delete.h).
- F7 follow-up, not fixed: the test-only races on `fault` and `step` are the existing `step` pattern; out of scope.
- Deadline gap (the review's Not run): the case now holds the reactor at the second `tombstoning` until past a 2 s
  bound, after its read answered, so the guard alone stops send 1; mutant deadline sends [0,1].
