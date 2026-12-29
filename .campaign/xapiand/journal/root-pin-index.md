# root-pin-index: journal

State: waiting on jobs 261224-072106-976f1c 261224-072106-75c378 261224-072107-27183b 261224-072107-ce2fa4 261224-072152-d8a0ea 261224-072153-9087a1 261224-072154-faa48b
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

- 2026-12-24, fix round 1 (correctness review F1, under the lead's refresh ruling) at Xapiand:4713dacfb:
  - F1 (class: no O(N) per renewal; sites: every RootRecords call whose done refreshes after a command
    that may write nothing: admit (fixed); record, found, the departures and create/replace/drop refresh
    after their own writes, and none runs per renewal; admit_boot's refresh stays, a boot is no renewal):
    Group::admit returns the admission and whether its command applied; RootRecords::admit refreshes only
    then. Replica::scans counts each read's collect and each repair pass's nodes_of.
    `test_root_pin_index DIR renewals`: a live root (lone voter, every other node down so repair plans
    nothing, periodic refresh 1 h), 20 joins, then 100 renewals: 0 scans; one join: 2. Local: OK; the
    always-refresh mutant (refs/mutants/root-pin-index/refresh) FAILs "100 renewals ran 158 node-record
    scans, not 0".
  - A3: the bench times the refresh (collect + nodes_of) and a whole renewal (prepare_admit, then the
    refresh when the commit's rule runs one); `collect` declared in membership_root.h for it. Before:
    side commit Xapiand:dd6246a57 (refs/bench/root-pin-index/before-renewal: Xapiand:08f878c6b, master's
    membership_root, master's rule) with the same bench minus the alias writes. Local smoke (light, loaded
    host): refresh at N 1k about 6.8 ms, a renewal at the fixed rule about 10 us.
  - Mechanism note "Lookups": which scans a renewal (none) and a join (collect, nodes_of) run.
    docs/perf/root-admit-rate.md: method, commits, table pending the strict jobs.
  - Strata repinned to quest/xapiand/root-pin-aliases strata:153f0d02 (its fix round 1).
  - Mutants regenerated on Xapiand:4713dacfb (mutants.py): record, admit, retired, erase; plus refresh.

## Next

1. When the reruns (Evidence) end: read each against the review's confirm map; if A3's after/before
   numbers differ from docs/perf/root-admit-rate.md's table (bbf9243ce round), update the table.
   Linux VM not run: the lead decides whether A3 needs it.

## Hunt rows for the lead (review F2, Introduced main; add to hunt.md)

| Target | Evidence | Start in | Repo | Status |
|---|---|---|---|---|
| The root leader's refresh after an admission that wrote is O(N) in node records: `RootRecords::refresh` runs `collect` over every record and repair's `nodes_of`, both on the apply chore. At N = 100k a refresh is about 575 ms (261224-004334-7b3c3e: 4.6 us a record at 1k, 5.8 at 100k), so about 2 joins a second and 100k nodes rejoining after a restart take about 16 h (main has the same refresh, main:1561). Apply only the records a command changed (the commands' own write sets name them) instead of rereading all | review F2, docs/perf/root-admit-rate.md | src/cluster/membership_root.cc `refresh`, `collect`, repair's `nodes_of` (:743, :1125, :1627) | Xapiand | open |
| End-to-end renewal at 100k on Linux and arm64: A3 ran on macOS x86_64 only (prepare_admit 20 us, a renewal 10.5 us at 100k after; 595,979 us before); the 111/s design floor is cleared 858x there, but the refresh a join pays (above) was never timed on a Linux VM or arm64 | review F2, quest root-pin-index A3 | tests/cluster/test_root_admit_rate.cc on a Linux VM and arm64 | Xapiand | open, folds into cert-ca-replace's measurement |

## Blocked on

The lead, for landing (nothing blocks review):
1. root-pin-aliases (strata:153f0d02) must land on strata main; then repin CMakeLists.txt to main
   (Xapiand:4713dacfb pins the quest branch's head, outside this quest's file set).
2. tests/cluster/CMakeLists.txt (lent to stop-registry-task): Xapiand:848c9b4c5 (bench target)
   and Xapiand:a05d5aae2 (test target), to carry.
3. Ruling confirmed by the lead (quest Decisions, 2026-12-23).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | at Xapiand:a8167c800 (code of df4379144, strata main 153f0d02): `commands` 261224-072106-75c378; `renewals` (0 scans per renewal, 2 per join) 261224-072107-27183b; refresh mutant (every renewal refreshes, refs/mutants/root-pin-index/refresh) --fails-without 261224-004311-158769 (holds: the code it reverts is unchanged) |
| A2 | `model` seed 20261223, 10k commands, 261224-072107-ce2fa4; mutants, each --fails-without, all hold at the head (membership_root.cc unchanged since 4713dacfb): record 261224-004255-254427, admit 261224-004300-1b42c4, retired 261224-004304-f6aac8, erase 261224-004308-ce95ca |
| A3 | strict macOS x86_64, one job per N (1k, 10k, 100k): after at a8167c800 261224-072152-d8a0ea, 261224-072153-9087a1, 261224-072154-faa48b (the same jobs ran at bbf9243ce: 261224-004321-f90c82, 261224-004328-b590b9, 261224-004334-7b3c3e, the table's numbers); before (Xapiand:dd6246a57, master's code and rule, strata be39b21b) 261224-004325-d9d362, 261224-004331-e50d03, 261224-004337-d5bc4a (reused: same code); table in docs/perf/root-admit-rate.md, to refresh from the after reruns |
| A4 | [artifact] docs/mechanisms/root-pin-index.md |
| A5 | check build-test 261224-072106-976f1c (at a8167c800; was 261224-004232-0c4cbb at bbf9243ce) |

Finding to job (for `campaign accept --confirm`): F1 = renewals 261224-072107-27183b (passes) with the
refresh mutant 261224-004311-158769 (fails without the fix); F2 = hunt rows above (A3 jobs measure the
end-to-end renewal at 100k); F3, F4, F5, F6 are non-blocking and need no job. A2's four mutants and
the model confirm the review's reading that each alias write is caught.

Round 0 jobs (155f6f, ad7e90, 0f841b, 9025fa, 324185, ca6091, c56231, 08db89) were at Xapiand:0b711d1cd and
the old mutants, superseded by this round; 261223-231953-52bf7a (prepare_admit alone at 08f878c6b) was
still running at this round's start.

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
- F1's scan count lives on Replica (the existing test-trace answer), not a new accessor.
- The bench mirrors each commit's refresh rule by hand (it cannot call RootRecords::admit without a live
  root of 100k records); the renewals test ties the fixed rule to the production path.
