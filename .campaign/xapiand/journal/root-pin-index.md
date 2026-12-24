# root-pin-index: journal

State: working
Quest: .campaign/xapiand/quests/root-pin-index.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Step 1 (before): prepare_admit declared in membership_root.h; cert-ca-replace's bench moved to
  tests/cluster/test_root_admit_rate.cc (its sign_renewal part dropped: master has no `cas`); its
  target in tests/cluster/CMakeLists.txt. Before measurement queued at this commit.
- Step 2 (index): strata branch quest/xapiand/root-pin-index (strata-wt/xapiand/root-pin-index):
  the alias family `A` + bytes -> node id; then Xapiand's pin/name aliases, pin bump, tests.

## Next

1. Strata alias family green; Xapiand index (after.py in .scratch), tests, mutants, after measurement.

## Blocked on

Nothing yet.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | pending |
| A2 | pending |
| A3 | before (master's scan, bench at Xapiand:08f878c6b, strict macOS): 261223-231953-52bf7a (pending) |
| A4 | [artifact] docs/mechanisms/root-pin-index.md |
| A5 | pending |

Examined: 261223-224901-fb162b failed at Xapiand:848c9b4c5 (the moved bench's license comment
unterminated, and `cluster::NodeId` is cert-ca-replace's): fixed at Xapiand:7390ecf3b and
Xapiand:08f878c6b, the after build compiling the same bench locally; 261223-230255-46acd3 cancelled
by the tool when Xapiand:08f878c6b moved the head.

Lead's message (the failed bench job): fixed as above; the before job resubmitted as
261223-231953-52bf7a after the bench compiled locally (the after state, which differs from it only
by the three alias writes).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Keys live in strata: placement owns the root's key space (decode_command refuses an unknown key
  family as unsupported, fencing the group; valid_record refuses any other key). strata gets one
  generic family, aliases (`A` + bytes -> node id), which the application writes; Xapiand defines
  its keys in it (`p` + pin, `n` + lowercase name) in membership_root.cc. Not pin/name in strata:
  strata's own tests give every node one pin (32 x 'k'), and the pin/name rules (case folding,
  a retired node's name free) are Xapiand's (M5, M6).
- Unique aliases: a record whose new pin or (unretired) name another node holds is refused
  version_conflict (before: written, leaving two nodes one name). Flagged for the lead: a node
  renamed in its config to a live node's name keeps its old record until renamed again.
- No backfill for roots written before the index: formats open until release (D30).
