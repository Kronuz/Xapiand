# root-pin-index: journal

State: waiting on jobs 261223-231953-52bf7a 261223-232216-08db89 261223-232251-155f6f 261223-232255-ad7e90 261223-232300-0f841b 261223-232305-9025fa 261223-232311-324185 261223-232317-ca6091 261223-232321-c56231
Quest: .campaign/xapiand/quests/root-pin-index.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Index landed on the branch at Xapiand:08b2e1126 (membership_root.*, test, bench, mechanism doc);
  strata pin Xapiand:6ba1ecb3a; lent tests/cluster/CMakeLists.txt at Xapiand:848c9b4c5 and
  Xapiand:a05d5aae2. Mutants: refs/mutants/root-pin-index/{record,admit,retired,erase}
  (.scratch/root-pin-index/mutants.py makes them on HEAD).
- Local (quiet light, macOS, Release): `commands` OK; `model` seeds 1, 2, 3 x 10k commands OK,
  about 2,500 applied each (786 admissions, 820 records, 449 removals, 123 retirements, 333
  leaves for seed 2), about 1,000 aliases, 41 s each.

## Next

1. docs/perf/root-admit-rate.md from 261223-231953-52bf7a (before) and 261223-232216-08db89
   (after): p50 at N = 1k, 10k, 100k, uncommitted and committed, 1/p50; A3's bars (100k p50 at
   most 2x the 1k p50; 1/p50 at 100k at least 1,110 a second). Linux VM not run (none free was
   checked; budget): the lead decides whether A3 needs it.

## Blocked on

The lead, for landing (nothing blocks review):
1. strata branch quest/xapiand/root-pin-index (strata:b3c20365, pushed; root alias family,
   records test and corpus seeds) must land on strata main; then repin CMakeLists.txt to it
   (Xapiand:6ba1ecb3a pins the branch commit, outside this quest's file set).
2. tests/cluster/CMakeLists.txt (lent to stop-registry-task): Xapiand:848c9b4c5 (bench target)
   and Xapiand:a05d5aae2 (test target), to carry.
3. Ruling to confirm: a record whose new pin or name another node holds is refused (see Rulings).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261223-232251-155f6f (`commands`, at Xapiand:0b711d1cd) |
| A2 | 261223-232255-ad7e90 (`model`, seed 20261223, 10k commands); mutants, each --fails-without at its commit: record 261223-232300-0f841b, admit 261223-232305-9025fa, retired 261223-232311-324185, erase 261223-232317-ca6091 |
| A3 | before (scan, bench at Xapiand:08f878c6b): 261223-231953-52bf7a; after (index, Xapiand:a05d5aae2): 261223-232216-08db89; both strict macOS, pending |
| A4 | [artifact] docs/mechanisms/root-pin-index.md |
| A5 | 261223-232321-c56231 (check build-test at Xapiand:0b711d1cd) |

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
