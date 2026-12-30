# root-close-answers-pending: journal

State: working: fix round 1 (F1, N1-N4 of the correctness review)
Quest: .campaign/xapiand/quests/root-close-answers-pending.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 code done at Xapiand:12859fef2 (from Xapiand:0c0eea2bf and 202a45581, re-done on master after
  request-deadline). Evidence queued (below).

## Next

1. Wait for the jobs below; fold in the correctness review.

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
| A1 | 261230-010225-94014e (close-join passes at the head); 261230-010228-435208 (close-join at mutant Xapiand:9a22aa524, fix reverted: must fail) |
| A2 | 261230-010225-94014e (close-run, close-record pass); 261230-010230-4e4f81 (close-run at the mutant), 261230-010233-03b6f6 (close-record at the mutant); the join hook's kind is A1's close-join |
| A3 | 261230-010225-94014e (unbind-bound passes); 261230-010235-b2d2f8 (unbind-bound at the mutant) |
| A4 | 261230-010309-0fdd5c (seed-rejoin x100 at the head); 261230-010311-07a688 (x60, master's test with the 500 ms mutant Xapiand:b72dca61f: must fail) |
| A5 | [ci] CI on the pushed branch; build-test 261230-010627-71257d; TSan 25x of the teardown suites 261230-010625-b4daf7 (a --long probe: the tool refuses --for on a --long job and on a [ci] criterion) |
| A6 | `docs/mechanisms/node-teardown.md` |

Mutant branches (local, not pushed): mutant/root-close-answers-pending/fix-reverted (Xapiand:9a22aa524: master's
membership_root.* and Node::quiesce/unbind bodies, the deadline kept and ignored), and
mutant/root-close-answers-pending/save-reload-500ms (Xapiand:b72dca61f: master plus a 500 ms sleep before the
renewal's reload post, as Xapiand:7b494a997).

Local iteration (quiet light, not evidence): at Xapiand:c334b93bf close-run and close-record answered 1 before
the work ended, fallback 1; close-join's stop 1548 ms; unbind-bound answered false in 500 ms.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

1. Ported Xapiand:0c0eea2bf's root fix as is (pending_ fallbacks answered in close's home step; record() through
   run()). The class: a RootRecords call whose answer was guarded by `alive_`; its sites were `run` and `record`,
   the only two with a caller's `done` (join/drop/refresh/repair have none; `replica()` answers by promise).
2. Beyond the prototype: each wait on a loop (`on_loop` in node.cc) waits for its answer only until the deadline;
   the prototype checked the deadline only between polls, so a held loop hung `unbind(deadline)` in `r.get()`.
   quiesce's stop step uses it too. unbind-bound holds loop 0 (the cluster port's accepts and the join hook run
   there) with a step that does not end, while an accepted connection's Links task awaits its first byte.
3. unbind answers false, not true, while a quiesce that did not end left the node running (Xapiand:12859fef2).
4. The manager's unbind bound is `cluster::unrequested.deadline()` (30 s), one of WaitBound's makers, not a new
   `now + 10 s`: no request waits on the drain and the stop's deadline may be spent. Past it, a warning and the
   abandoned `_Exit(EX_TEMPFAIL)`. The seeds' drain shares quiesce's deadline (one bound per call).
5. `~Node` waits with no deadline (a holder shows as a hung test, not a crash). A root close left at its deadline
   before its home step (`changing_`) answers nothing: the node is left and the process exits, as documented.
6. A3's "process leaves through the abandoned path" is the manager line above, read not tested: a process test is
   outside this quest's file set.
7. Docs: node-teardown.md is the note; shard-groups.md and cluster-membership.md (the prototype's b5c33769e) are
   outside the file set and left for the lead.
