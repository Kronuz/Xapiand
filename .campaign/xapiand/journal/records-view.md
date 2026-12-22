# records-view: journal

State: ready for review
Quest: .campaign/xapiand/quests/records-view.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-21 A1: wrote docs/design/records-view.md from the code at Xapiand:ac882fcf5 (shard_map.*, membership_root.*,
  node.cc, server.cc, manager.cc, schemas_lru.cc; consensus f6bc278, strata 85c64fb). D1-D10, lifecycle table, Q1-Q2.

## Next

1. Lead: launch the design review (lens `design`) of docs/design/records-view.md.
2. After acceptance and root-close-deadline's landing: the generation-cache `erase` quest (Q2), then build D1-D10.

## Blocked on

Lead: Q2 of the design. The build needs files outside the planned set: `CMakeLists.txt` (generation-cache pin) and
`tests/cluster/test_cluster_node.cc` (`view_lead_gain`, `view_install`), plus a generation-cache library quest for
`erase(key)`. Recommendation: the library quest first, then widen this set by those two files.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `docs/design/records-view.md`; awaits the design review |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The view's guarantee is per node (applied here, or heard by keepalive), not linearizable; `read` stays the root
  read (D7). The role clear is this node's own role change only (D6), observed at the 250 ms refresh, not strata's
  dropped `RoleChanged` (strata group.hh:87).
- On the closed node a request's root reads are `pass_gates`' only: `ClusterSchemas::read` answers local there
  (manager.cc:158). The wiki's "twice a request" holds on an open node.
