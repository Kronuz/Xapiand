# indexing-restructure: journal

State: waiting on jobs 261214-005848-d0014c 261214-005848-679be0 261214-005849-24a288 261214-005849-ff35f1 261214-005902-58aa9f 261214-005903-740ea2
Quest: .campaign/xapiand/quests/indexing-restructure.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign status` reads State
and the first step under Next. State is one of: working, waiting on jobs <ids>, ready for review, fixing <findings>,
blocked on <who>: <what>.

## Doing

Phase 1, S2. Committed: the identity harness, the edges golden (Xapiand:06384ca26, from 261209-052138-049332,
two runs equal), step 1 (Xapiand:5a56d8657: the field plan for root scalar fields), step 1c (Xapiand:db98b58b0: the
stored object packed once), step 1b (Xapiand:6c8c405fe: coverage decided on the raw keys).

Steps 1c and 1b's benches (243ca5, 9a58ec) read a 20-25% prepare regression on logs and 0 for Schema::index. Cause:
plan_walk packed each stored value with `pk.pack(MsgPack)`, and Kronuz/msgpack's `pack<MsgPack>` adaptor does
`o << v` on the same type, which resolves back to itself; the packed map falls short and `MsgPack::unserialize`
throws on every planned document. The harness's timer skipped throws (0), and a throw costs more than nothing
(the "regression"). Neither 1c's packing nor 1b's raw-key decision was ever measured. Fixed:
- Harness (Xapiand:b157a9202): the timer counts a throw; the bench line prints errors and plan-walk documents; the
  bench fails when the arms' error counts differ. tests/test_indexing_restructure_arms.sh builds the test at named
  commits with the head's harness (Xapiand:554bbae40: a patch that changes nothing fails).
- Packing (Xapiand:c7df11189): `pk.pack(msgpack::object(value))`, the value's shallow msgpack::object.
Confirmed by the old-commit probes: 261209-053155-9fb77b (1c) logs 199,999 errors and plan walk 0, wiki 49,999 and
0; 261209-053151-72c889 (step 1) corpora identical, plan walk 199,999 and 49,999, only the placeholder edges check
failed (1 of 16).

Step 1d (Xapiand:549b98e37): flat document values (`doc_values`, a reused vector of (slot, bytes), sorted and
deduplicated by `emit_values`), in place of `map_values`' unordered_map of std::set. Mutant `values-unsorted`.
The profile script (Xapiand:ef4522391) samples the bench per corpus; its first job (c24424) was cancelled as
superseded, resubmitted on step 1d's binary.

## Next

Session 2 (2026-12-14) read the session-1 jobs:
- Identity: 261209-063845-0ef8e6 (1b + packing fix, Xapiand:554bbae40) and 261209-064727-d92707 (1d) pass, 19
  checks; plan walk 199,999 of 200,000 C-logs and 49,999 of 50,000 C-wiki documents, 0 errors.
- Mutant values-unsorted 261209-064730-111ca9: `FAIL ../tests/test_indexing_restructure.cc:419`, edges chunk 18
  differs (C-logs and C-wiki do not see it: their values are already in order).
- A/Bs 1 vs 1c (aa35cf), 1c vs 1b (e9e764), base vs 1b (bc452d) never ran (exit 125, slot moved): rerun as
  261214-005849-24a288 and friends below, with the arms rebuilt (261214-005848-d0014c).
- 1b vs 1d 261209-064739-c755e6: logs prepare B/A 0.968, Schema::index 0.952; wiki 0.994 / 0.985; but its own A/A
  was 1.071 / 1.055 (A's round 3 an outlier). Rerun at 5 rounds: 261214-005902-58aa9f.
- Profile 261209-064741-b77cf5 failed: sample(1) in the background with -mayDie wrote no call graph. Script fixed
  (Xapiand:c6cd22d88: foreground, fixed seconds); rerun 261214-005903-740ea2 (output in the home's
  .scratch/xapiand/indexing-restructure/profile-r3/).

1. Read 261214-005848-679be0 (1 vs 1c), 261214-005849-24a288 (1c vs 1b), 261214-005849-ff35f1 (base vs 1b),
   261214-005902-58aa9f (1b vs 1d, 5 rounds). Revert a step whose B/A is not below the A/A band; write the rows.
2. Read the profile 261214-005903-740ea2 and pick step 1e by it (candidates: precomputed term field names and a
   per-plan-field FieldRef cache in `index_item`, or `GenerateTerms` setup per field, S2t).
3. Report to the lead: Kronuz/msgpack's `pack<MsgPack>` adaptor recursion (fixed at msgpack:32385e1, not landed).
4. Then evidence at the head: identity (`--for A2`), mutants `uncompleted`, `wrong-prefix`, `values-unsorted`
   (`--fails-without`). Then steps 2-7.

## Blocked on

Nothing. Owner decisions O1 and O2 do not block phase 1.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/indexing-pipeline.md [artifact]; allocation sites from job 261209-044306-ed4241 (light, passed), listed in docs/perf/indexing-restructure.md; stage costs from docs/perf/indexing-profile.md (Xapiand:dd7f6662e) |
| A2 | pending (session 2): A/Bs 261214-005848-679be0 (1 vs 1c), 261214-005849-24a288 (1c vs 1b), 261214-005849-ff35f1 (base vs 1b) on arms 261214-005848-d0014c; 261214-005902-58aa9f (1b vs 1d, 5 rounds); profile 261214-005903-740ea2. Session 1: identity at head 1b+fix 261209-063845-0ef8e6 and at step 1d 261209-064727-d92707; mutant values-unsorted 261209-064730-111ca9; A/Bs (CPU-s/1k, prepare and Schema::index) on arms 261209-063851-62e1b6 and 261209-064732-de27d7: step 1 vs 1c 261209-063909-aa35cf, 1c vs 1b 261209-063910-e9e764, base vs 1b 261209-063912-bc452d, 1b vs 1d 261209-064739-c755e6; profile 261209-064741-b77cf5; old-commit probes 261209-053151-72c889 (step 1: corpora identical), 261209-053155-9fb77b (1c: every planned document threw), 261209-053159-765e3b (queued). Void (every planned document threw): 261209-053157-243ca5, 261209-053201-9a58ec. Step 1: 261209-053152-a431fb (logs prepare 0.765, wiki 0.914; A/A 261209-052840-7dbc28) |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |
| A6 | <no evidence yet> |

Jobs examined: 261209-044306-ed4241 (mine, passed: allocation sites, C-logs 465/doc and C-wiki 505/doc, matching
the profile's 466 and 505). speed-floor's engine-alone job 261208-182859-7ff98d failed to build (prospect_engine.cc
against completion's new `PosixIO` constructor), so the profile's engine-alone row is still missing; the design
does not depend on it.

Pending or done for phase 1: 261209-051231-bdc732 (done: C-logs and C-wiki goldens at the base, two runs equal;
its edges ran over zero documents, fixed by embedding the fixture), 261209-052138-049332 (base record and bench A
binary, at Xapiand:6b89126fb).

## Result

Design: docs/design/indexing-pipeline.md. Nine encodes or copies per document today (E1-E9), three of them in the
shard's turn and two on the serial JC. Six mechanisms: S1 decode into a batch zone, S2 the field plan, S3 a stored
record packed once and compressed by strata's block codec, S4 one encode outside the turn, S5 the turn only
orders, S6 JC applies from entry views. Estimated CPU per document: C-logs 0.150 to ~0.068 CPU-s/1k, C-wiki 0.232
to ~0.155. After that, JC (41%/54% busy today) is the cap, so closing the 3-4x gap to Quickwit needs S6 and O2.

## Rulings I made

- The fast path takes a document whole or not at all: any reserved key, a field not in the plan, or a namespace,
  partial-path, foreign, geo or script field sends the whole document down today's code. Identity by construction.
- Phase 1 keeps `Schema::index`'s signature; its data object becomes one unpacked `MsgPack` over the packed bytes.
- Allocation sites were counted at light level: the interposer distorts timing, not counts. The interposer fix (take
  the `MH_EXECUTE` image) lives in the job's scratch copy; harness/ is not in this file set.
