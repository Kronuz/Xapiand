# delete-unknown-reread: journal

State: waiting on jobs 261226-030118-81aed2 261226-030123-1ea58f 261226-030128-7ca4d4 261226-030134-d35391 261226-030139-81a4c1 261226-030145-f2523c 261226-030151-02d82f 261226-030157-0c6f54 261226-030203-f4c737 261226-030209-23bc07 261226-030220-f31e6d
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

## Next

1. Read the jobs at Xapiand:c275cb274 when they end; fill Evidence; State "ready for review at <head>".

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
  delete took effect. A1 says "a re-send at the stamp it read otherwise"; this narrows it for that one case, lead to
  confirm. Same group at a newer version, no tombstone: sent at the new stamp (the first did not apply: a tombstone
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
