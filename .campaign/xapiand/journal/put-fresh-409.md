# put-fresh-409: journal

State: working (diagnosis: reproducing the fresh-id 409)
Quest: .campaign/xapiand/quests/put-fresh-409.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Diagnosis: reduced driver of concurrent first PUTs with new fields on 1 and 3 processes; log the 409's conflict kind and throw site.
- Driver: tests/test_put_fresh_http.py (16 writers, 160 fresh ids, each with its own field). At master (R8 job's binary,
  ~/.scratch/xapiand/put-fresh-409/base): 1 node: 1 of 160 PUTs 500 "Cannot update schema while preparing: Too many
  retries" (handler.cc:551-560, SCHEMA_RETRIES); 3 nodes ack=quorum: 22 of 160 the same 500. No 409 in this shape.
  Corpus shape (PUT_FRESH_CORPUS=accounts, 160 docs): clean. R8 409 bodies name "current version is 12/13" for
  fresh ids: not the document's version. Next: R8 driver copy in scratch (r8/) at master and at the marker build
  (temporary PUTFRESH-MARK backtrace in engine/error.h version_conflict, uncommitted).

## Next

1. Reproduce and name the cause at file:line (A1).

## Blocked on

<What, and who decides. "Nothing" when nothing.>

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
