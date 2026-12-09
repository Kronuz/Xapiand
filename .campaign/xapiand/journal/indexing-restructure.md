# indexing-restructure: journal

State: waiting on jobs 261209-063845-0ef8e6 261209-063851-62e1b6 261209-063909-aa35cf 261209-063910-e9e764 261209-063912-bc452d 261209-064727-d92707 261209-064730-111ca9 261209-064732-de27d7 261209-064739-c755e6 261209-064741-b77cf5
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

1. Read 261209-063845-0ef8e6 (head 1b+fix identity) and 261209-064727-d92707 (step 1d identity), and the mutant
   261209-064730-111ca9 (values-unsorted must FAIL).
2. Read the A/Bs on arms r2 (261209-063851-62e1b6: base, step1, step1c = db98b58b0 + the packing fix, head =
   554bbae40; 261209-064732-de27d7: step1d): step 1 vs 1c 261209-063909-aa35cf, 1c vs head (1b)
   261209-063910-e9e764, base vs head 261209-063912-bc452d, head vs 1d 261209-064739-c755e6. A step whose B/A is
   not below the A/A band is reverted. Write the rows in docs/perf/indexing-restructure.md, the void 1c/1b rows
   stated.
3. Read the profile 261209-064741-b77cf5 (step 1d; output in the home's .scratch/xapiand/indexing-restructure/
   profile-r2/) and pick step 1e by it: precomputed term field names and a per-document FieldRef cache per plan
   field (`field_name` and `doc.field` per term in `index_item`), or `GenerateTerms` setup per field (S2t).
4. Report to the lead: Kronuz/msgpack's `pack<MsgPack>` adaptor recurses into itself (`o << v` on the same type), a
   library bug outside this file set (hunt row).
5. Then evidence at the head: identity (`--for A2`), mutants `uncompleted`, `wrong-prefix`, `values-unsorted`
   (`--fails-without`). Then steps 2-7.

## Blocked on

Nothing. Owner decisions O1 and O2 do not block phase 1.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/indexing-pipeline.md [artifact]; allocation sites from job 261209-044306-ed4241 (light, passed), listed in docs/perf/indexing-restructure.md; stage costs from docs/perf/indexing-profile.md (Xapiand:dd7f6662e) |
| A2 | pending: identity at head 1b+fix 261209-063845-0ef8e6 and at step 1d 261209-064727-d92707; mutant values-unsorted 261209-064730-111ca9; A/Bs (CPU-s/1k, prepare and Schema::index) on arms 261209-063851-62e1b6 and 261209-064732-de27d7: step 1 vs 1c 261209-063909-aa35cf, 1c vs 1b 261209-063910-e9e764, base vs 1b 261209-063912-bc452d, 1b vs 1d 261209-064739-c755e6; profile 261209-064741-b77cf5; old-commit probes 261209-053151-72c889 (step 1: corpora identical), 261209-053155-9fb77b (1c: every planned document threw), 261209-053159-765e3b (queued). Void (every planned document threw): 261209-053157-243ca5, 261209-053201-9a58ec. Step 1: 261209-053152-a431fb (logs prepare 0.765, wiki 0.914; A/A 261209-052840-7dbc28) |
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
