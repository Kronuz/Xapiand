# indexing-restructure: journal

State: stopped by the lead for the architecture ruling (reviews/indexing-restructure-architecture.md, Xapiand:20b46feb6); step 2 parked at Xapiand:bbe0a32d9 (branch park/indexing-restructure/step2). Master merged at Xapiand:8cb22311f.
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

Session 7 (2026-12-16, steps 2-7 per the G1 ruling, stopped by the lead mid-step 2):
- Merged master (Xapiand:8cb22311f, no conflicts).
- Step 2 draft on park/indexing-restructure/step2 (Xapiand:bbe0a32d9), never on the quest branch: FieldPlan tree at
  any depth, a step list (keys, map/array headers, items with array position), the erase rule for objects no
  stored field writes into; edges 37-67 for steps 2-6's shapes; mutants nested-erase-kept, array-items-unindexed.
  Local only (no jobs): corpora identical, plan walk 199,999 / 49,999; edges golden recorded at the head with the
  plan disabled (docs 1-36 equal the base golden); the plan-walk edges check still differs on some of docs 37-67
  (not root-caused; the plan took 2 3 6 20 25 27 32-40 44 46 47 59 67). Harness fix there: recording fails when it
  cannot write (it passed silently).
- Finding for the ruling: deleting today's walk leaves no code that writes the schema from a document; the
  architecture review reached the same conclusion.

Session 6 (2026-12-14, contributor taking over at Xapiand:4a28d19ef):
- CI 49461200987 failed test_loop_yield.cc:742 `chores < on_loop / 5` under ASan and TSan (0.20). Measured
  locally (Release, 16 cores, 5 children, restore case alone, scratch loopyield/): merge base dce2688f0 on loop
  539,745 and 539,835, chores 58,566 and 58,601 (0.109); head on loop 339,834, chores 58,576 (0.172); head with
  seams.serial chores 197,072. CI at the head (ASan/TSan, 1 child): on loop ~357k, chores ~72k. So chores is
  unchanged and on loop fell 37% (the field plan's prepare): the ratio's denominator is what this quest shrinks.
  Restated (Xapiand:4ee9b4e56) as a per-object bound on the loop in chores mode: < 60 blocks (29 at 5 children,
  36 at 1, 98 with every write on the loop, 170 with the prepares too). Mutant `loop-serial` (handler.h
  seams.serial defaults true) must fail it. Built and ran locally: passes, 29.3 per object.
- tests/test_loop_yield.cc and the mutant's handler.h are outside the file set: lead, add tests/test_loop_yield.cc
  (the lead's assignment named this fix).
- Queued at Xapiand:5b5bebe5f (State commit): identity, the eight mutants, the suite; replicas, shards and keys
  tests at Xapiand:d339ac9fb (their 4a28d19ef jobs ran other code). Pushed Xapiand:441e32eff, CI 49483134336.
1. Read the jobs and CI 49483134336; a failure is root-caused before anything is resubmitted. The lead lands phase 1
   with `land --upto` once the file set holds tests/test_loop_yield.cc.

Session 5 (2026-12-14, correctness review CHANGES at Xapiand:50042cf22, lead ruling: O1 split out of phase 1):
- F1: O1 reverted (Xapiand:4584e4bdd, a revert of e6471ddd0 and 30d089ef0; goldens back to a7a2f2803^'s). src and
  tests equal step 1g's (6b16d1dbc). The record test (tests/test_indexing_restructure_version.cc) and mutants
  `version-stored-general`, `version-stored-plan` stay at Xapiand:e6471ddd0 for the O1 step (revert this revert
  there), with item 1, F4 and the live-node test.
- F3 (Xapiand:4d5338ea7): `settings_version` (index_resolver_lru.cc) is the one reader of a settings record's
  version, for load_settings and load_replicas: `_version`, else DB_SLOT_VERSION, else an inconsistency. Test
  tests/test_indexing_restructure_replicas.cc; mutant `replicas-record-only` (the old record-only read).
- F5 (Xapiand:580e32888): six edge documents (31-36) type pu (uuid), pd (date), pt (datetime), pk (keyword), then
  repeat them plan-eligible with non-canonical uuids, non-ISO dates and epochs, and repeated stored keys. Mutants
  `repeat-stored-key`, `uuid-stored-raw`, `date-stored-raw`. The edges golden needs re-recording at the base.
- F6, N2 (Xapiand:80ad1b4de): the `plan && mut_schema` fallback removed for an assert (unreachable: see Rulings);
  arms and bench scratch in the build and binary directories.
- Jobs: arms r7 (base, head harness) 261214-161621-b1c133, then goldens r7 261214-161633-d2ca89 into
  .scratch/xapiand/indexing-restructure/golden-r7; probe identity at head 261214-161637-4583c6 (expected to fail
  on the edges golden; read its plan walk count); probe replicas test 261214-161648-4d5e60.
- Lead (session 5): do step 1 as soon as goldens r7 lands, in one call, then push. When this session ended, every
  job (arms, goldens, both probes, the reviewer's F7 probes) was still queued. Step 1 and the push wait for the
  golden: the edges run in ctest, so a push now turns CI red on the stale golden.
- Read: goldens r7 261214-161633-d2ca89 (two runs equal; logs and wiki equal the committed goldens), arms r7
  261214-161621-b1c133 passed, replicas probe 261214-161648-4d5e60 passed, identity probe 261214-161637-4583c6
  failed only on the stale edges input digest (as expected; plan walk 8 on the edges, 3 before; 199,999 / 49,999).
  Edges golden committed (Xapiand:b330e51ee).
- F7 (lead): walk diff 261214-154911-091d47 agrees on all 151 documents. UBSan 261214-154912-2ba014: division by
  zero at index.cc `seq % n_shards` for an id-less uuid/text/keyword document with no endpoints (pre-existing on
  master). Fixed (Xapiand:674f87e58): `placement_shards` refuses zero shards. Class: every place a new id picks a
  shard, the uuid branch and the text/keyword branch, both `seq` and least-used paths; one test checks each
  (tests/test_indexing_restructure_shards.cc), mutant `shards-unchecked`.
- The 12 A2 jobs at Xapiand:4713d8de9 failed to build: index.cc's free `placement_shards` read DatabaseHandler's
  private `endpoints`. Fixed (Xapiand:7aeae94c7): a lambda in Schema::index (Schema is a friend). Built locally
  under quiet light: shards test 4 checks, replicas test 8, pass. Resubmitted the same 12 jobs.
- Lead: 10 of 11 finished A2 jobs passed; mutant repeat-stored-key 261214-184357-5178fc survived. Cause: the
  check is unreachable. MsgPack's fill keeps a repeated key once (first position, last value), and iteration reads
  keys through at(), which fills first; edges 35 and 36 took the plan walk with the check in place (plan walk 8 =
  3 + documents 32-36). Base and head agree on them (identity). Removed the check and its mutant
  (Xapiand:bc6275d62); tests/test_indexing_restructure_keys.cc pins the MsgPack property.
  Built locally: keys 14 checks, edges identity 6, plan walk 8. A fresh, unfilled map with a repeat makes both
  walks throw the same out_of_range (each captures end() before the fill): same behavior, not this quest's.
1. When the goldens agree (done): copy golden-r7/a's edges golden into tests/ (logs and wiki must equal the committed
   ones), commit, State "ready for review", then in one go: identity `--for A2` (slot xapiand-ir), mutants
   uncompleted, wrong-prefix, float-as-integer, repeat-stored-key, uuid-stored-raw, date-stored-raw,
   replicas-record-only (`--for A2 --fails-without`, own slots xapiand-ir-m-NAME), replicas test `--for A2` (slot
   xapiand-ir-replicas), suite `--for A2` with BUILD_TESTS=ON and `--no-tests=error` (F2; slot
   xapiand-indexing-restructure, 120 min). Push the branch.
2. F7: read 091d47 (walk diff) and 2ba014 (ASan+UBSan); a diff or a report is root-caused and fixed.

Session 3 (2026-12-14, contributor taking over):
- Merged master (Xapiand:24a9a2ff0, site/ and campaign files only).
- Reruns read: 1 vs 1c 261214-005848-679be0 (logs prepare 0.888, wiki 0.957; A/A 1.020-1.035), 1c vs 1b
  261214-005849-24a288 (0.955 inside a 0.923 A/A, wiki 0.918 below 0.955), base vs 1b 261214-005849-ff35f1
  (0.658 / 0.812; Schema::index 0.559 / 0.760). All kept; rows written in docs/perf/indexing-restructure.md.
- 1e identity 261214-013516-17271e passed (57 checks; coverage 199,999 / 49,999). Mutant 261214-071338-9c8182
  failed only the pinning test (exact_unchanged vs Serialize::exact), not the identity: the corpora and edges hold
  no integral float in an integer field. Arms 261214-013522-5f0bcd failed: the head's harness named
  `exact_unchanged`, which arm 1b lacks; A/B 30b24e and profile a21b07 skipped.
- Fixed (Xapiand:d3ace2029): `exact_unchanged` lives in src/serialize_exact.h (inline), and Serialize::exact and
  exact_number take their identity cases from it: one implementation. The pinning test is gone, so the harness
  builds at every arm. Mutant float-as-integer now patches serialize_exact.h and runs test_node's D92 table
  (`test_exact_reads_a_value_as_its_type`: 12.0 as integer gives 12; 1.5 is refused).

- 1e read: identity at head 261214-071332-90ef1b passed (19 checks, coverage 199,999 / 49,999); A/B
  261214-071349-71964c (5 rounds, arms 261214-071340-241734): Schema::index 0.685 C-logs, 0.928 C-wiki, prepare
  0.784 / 0.963, A/A 1.04 / 1.01. **Kept**; row written (Xapiand:70d131c34). Profile 261214-071352-ec7247
  (profile-r4/): MsgPack 10.9% / 2.5% of Schema::index, `engine::Document::field` 11.3% / 1.8%, engine document
  terms and values 29.7% / 41.7%.
- The lead moved src/engine/document.{h,cc} into this file set (from memory-floor, which waits on this step).
- Step 1f (Xapiand:4bda3e434): `engine::Document::reserve_fields` sizes the field vector and name table once; the
  plan keeps the most fields a planned document declared (`IndexPlan::doc_fields`, relaxed atomic max) and
  Schema::index reserves that many before the plan walk. A reserved table takes every field, below the linear limit
  too. Test tests/test_indexing_restructure_fields.cc (own target, so the arms harness is unchanged); mutant
  `table-unfilled`.

- Step 1f read: identity 261214-083215-85082d and field table test 261214-083216-0be3b8 passed. Mutants killed
  as plain probes: table-unfilled 261214-083217-08084e (145 FAIL lines, test_indexing_restructure_fields.cc:48/51),
  float-as-integer 261214-071338-9c8182 (FAIL at test_node.cc:3597 and :3647). 08084e's exit 1 skipped the arms,
  A/B and profile chained after it (cc6f26, 41de60, 8ef186).
- Resubmitted: mutants with `--for A2 --fails-without` (261214-112334-879cfc table-unfilled, 261214-112336-9d1f6c
  float-as-integer); arms r4 261214-112338-921f03 with nothing before it; A/B 261214-112339-e4d3da and profile
  261214-112340-ba70d9 only after the arms.

- Step 1f **reverted** (A/B 261214-112339-e4d3da, 5 rounds: C-logs prepare 1.052, Schema::index 1.025 against
  A/A 0.993 / 0.996; C-wiki 1.018 / 1.000 inside 0.953 / 0.952). The name-table fix goes too: a table exists below
  16 fields only after reserve_fields, so it fixes nothing reachable at 1e. Mutants 261214-112334-879cfc
  (table-unfilled, moot with the revert) and 261214-112336-9d1f6c (float-as-integer) killed. Profile
  261214-112340-ba70d9: `Document::field` 6.5% of Schema::index at 1f (11.3% at 1e), a quarter of it hashing every
  name; the rest is the lookup by name per term. No cheaper cause named: precomputed FieldRefs per plan field
  would be a larger step, not taken now.

1. Never chain a bench after a mutant: a kill exits 1 and skips what follows.
- Step 1g (Xapiand:b61e1d3a5): profile-r4 shows stored_datetime's cost is not a second parse (DatetimeParser
  2.9% of it) but a copy: `value.is_map() ? Cast::cast(value) : value` yields a MsgPack prvalue, so every stored
  date copied its value (71% of stored_datetime, ~2.8% of Schema::index on C-logs). Now parsed in place. Bytes
  unchanged by construction; the identity test is its proof. (Corrected in session 5: dropping date from
  `stored_differs` changes stored bytes; mutant `date-stored-raw`.)
- Step 1g **kept** (Xapiand:6b16d1dbc): identity 261214-130310-5a2db0 passed; A/B 261214-130328-c49036 (5 rounds,
  arms r5 261214-130318-67d4c4) C-logs Schema::index 0.950, prepare 0.960 against A/A 1.025 / 1.029; C-wiki 0.992 /
  0.989 inside 0.954 / 0.956. Profile 261214-130335-3296ec: stored_datetime 272 to 78 samples, the MsgPack copy and
  release (71% of it) gone.
- Session 4 (2026-12-14), D203 O1 schema side (Xapiand:e6471ddd0, 30d089ef0): both walks still walk `_version` for
  its schema and terms; the record never stores it (general walk into a discarded object; plan walk no longer
  records it). Harness erases `_version` from older code's records outside the bench, so goldens are re-recorded at
  the base under O1 (261214-142437-493a24). Record test tests/test_indexing_restructure_version.cc (run by
  `test_indexing_restructure.sh check`); mutants `version-stored-general`, `version-stored-plan`.
- Session 4 read: O1 record probe 261214-142425-a350c8 passed (9 checks); arms r6 261214-142427-8389bb built base,
  step1g, o1; goldens 261214-142437-493a24 agree twice, committed (Xapiand:a7a2f2803): terms digests unchanged, only
  stored records differ. Cumulative base vs 1g 261214-142439-e45b1f: Schema::index 0.375 / 0.705, prepare 0.513 /
  0.783. O1 261214-142441-21d51b: 1.001 / 0.989 inside A/A 1.017 / 1.029, no measurable Schema::index gain
  (recorded; its gain is E5/E8, phase 4). Rows written.
2. Read the A2 evidence at the head: identity 261214-153851-73f2c6, mutants 261214-153853-1e721f,
   261214-153854-40a637, 261214-153855-0e8542, 261214-153857-1e0291, 261214-153858-6df6ae, build-test
   261214-153859-7ecf89. Then the correctness review; then steps 2-7 (D6 (a)).
3. When cluster lands and the lead widens the set (msg-1): O1's dump and export (`_dump_document` injects `_version` last), O2
   (`refresh=false` on RESTORE skips the closing commit), one live-node test tests/test_indexing_restructure_http.py
   (written: tests/test_indexing_restructure_live.py, renamed to _http.py then), a mutant each. O1's schema side and
   item 1 land together.
4. Evidence at the head: identity (`--for A2`), mutants uncompleted, wrong-prefix, float-as-integer,
   version-stored-general, version-stored-plan (`--for A2 --fails-without`), `campaign verify`. Design review: only
   R1 blocks (last round); its text fix is at indexing-pipeline.md:274 and :313, its seam test is phase 4's (lead
   ruling), so no job can confirm it before phase 4 (Blocked on). Then steps 2-7 (D6 (a)).
5. Report to the lead: Kronuz/msgpack's `pack<MsgPack>` recursion (fixed at msgpack:32385e1, not landed).

## Blocked on

Nothing now. Items 1 and 3 of D203 wait for cluster's landing (msg-1); the quest lands after cluster.

## Messages

- msg-1 (lead, D203 file set, option (a)): done what can be done before cluster lands. Items 1 (dumps and exports
  inject `_version` last) and 3 (`refresh=false` on RESTORE) stay in this quest for when handler.* and
  search_views.cc come to it; item 2 is phase 4's S3. Their live-node test is written,
  tests/test_indexing_restructure_live.py: a read and a dump of a document naming `_version` first and of one naming
  none, both at version 1 and after a second RESTORE at version 2, `_version` last; RESTORE without the parameter
  searchable on its answer; with `refresh=false` none searchable on its answer, then all by the autocommit with no
  commit asked; an unknown refresh level 400. It sits outside ctest's `test_*_http.py` glob until the code lands, so
  the suite stays green. R1: left to the lead's `--confirm R1=` at landing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/indexing-pipeline.md [artifact]; allocation sites from job 261209-044306-ed4241 (light, passed), listed in docs/perf/indexing-restructure.md; stage costs from docs/perf/indexing-profile.md (Xapiand:dd7f6662e) |
| A2 | At Xapiand:5b5bebe5f (session 6): identity 261214-225153-020e35; mutants (`--fails-without`) uncompleted 261214-225156-f501ff, wrong-prefix 261214-225159-88cace, float-as-integer 261214-225201-809109, uuid-stored-raw 261214-225204-a67c26, date-stored-raw 261214-225207-afdb3b, replicas-record-only 261214-225209-7843b6, shards-unchecked 261214-225212-a76467, loop-serial 261214-225214-d80a38; suite (BUILD_TESTS=ON, `--no-tests=error`) 261214-225217-8dfdf3; replicas test 261214-225329-285f7c, shards test 261214-225331-a66ebb, keys test 261214-225334-4bb22f. At Xapiand:4a28d19ef: replicas test 261214-201325-f67dd8, shards test 261214-201326-65d12b, keys test 261214-201234-6da965, suite 261214-201327-96c242 (104 of 104). Earlier: at Xapiand:a0ab10c91: identity 261214-201231-ccf158, keys test 261214-201234-6da965 (repeat-stored-key removed: its check was unreachable). At Xapiand:664df4978 (session 5): identity 261214-184349-f6899c; mutants (`--fails-without`) uncompleted 261214-184351-9f2576, wrong-prefix 261214-184353-867188, float-as-integer 261214-184355-eece3a, repeat-stored-key 261214-184357-5178fc, uuid-stored-raw 261214-184359-bc54ed, date-stored-raw 261214-184401-1a858e, replicas-record-only 261214-184403-287802, shards-unchecked 261214-184405-74551c; replicas test 261214-201325-f67dd8, shards test 261214-201326-65d12b; suite (BUILD_TESTS=ON, `--no-tests=error`, F2) 261214-201327-96c242. Failed to build at Xapiand:4713d8de9: 261214-175911-69e21d to 261214-175932-bdcd25. Read for F7: walk diff 261214-154911-091d47 (151 documents agree), ASan+UBSan 261214-154912-2ba014 (the zero-shard division, fixed). Superseded by the O1 revert: at Xapiand:e51139226: identity 261214-153851-73f2c6; mutants (`--fails-without`) uncompleted 261214-153853-1e721f, wrong-prefix 261214-153854-40a637, float-as-integer 261214-153855-0e8542, version-stored-general 261214-153857-1e0291, version-stored-plan 261214-153858-6df6ae; suite build-test 261214-153859-7ecf89. Read (session 4, probes): O1 record test 261214-142425-a350c8, arms r6 261214-142427-8389bb, goldens under O1 261214-142437-493a24, A/Bs 261214-142439-e45b1f (base vs 1g) and 261214-142441-21d51b (1g vs O1). Session 4 read: step 1g identity 261214-130310-5a2db0, arms r5 261214-130318-67d4c4, A/B 261214-130328-c49036 (kept), profile 261214-130335-3296ec. Session 3 read: step 1f A/B 261214-112339-e4d3da (reverted), arms r4 261214-112338-921f03, profile 261214-112340-ba70d9; mutants 261214-112334-879cfc (table-unfilled), 261214-112336-9d1f6c (float-as-integer), killed; step 1f identity 261214-083215-85082d and field table test 261214-083216-0be3b8; 1e identity 261214-071332-90ef1b, arms r3 261214-071340-241734, A/B 261214-071349-71964c (kept), profile 261214-071352-ec7247. Read in session 3: A/Bs 261214-005848-679be0, 261214-005849-24a288, 261214-005849-ff35f1 (rows written); 1e identity 261214-013516-17271e (passed); superseded: 261214-071338-9c8182 (mutant at the old copy), 261214-013522-5f0bcd (arms build failed), 261214-013530-30b24e and 261214-013531-a21b07 (skipped). Session 2: step 1e identity 261214-013516-17271e, mutant float-as-integer 261214-071338-9c8182, A/B 1b vs 1e 261214-013530-30b24e on arms 261214-013522-5f0bcd, profile 261214-013531-a21b07; 1d reverted by 261214-005902-58aa9f; A/Bs 261214-005848-679be0 (1 vs 1c), 261214-005849-24a288 (1c vs 1b), 261214-005849-ff35f1 (base vs 1b) on arms 261214-005848-d0014c; 261214-005902-58aa9f (1b vs 1d, 5 rounds); profile 261214-005903-740ea2. Session 1: identity at head 1b+fix 261209-063845-0ef8e6 and at step 1d 261209-064727-d92707; mutant values-unsorted 261209-064730-111ca9; A/Bs (CPU-s/1k, prepare and Schema::index) on arms 261209-063851-62e1b6 and 261209-064732-de27d7: step 1 vs 1c 261209-063909-aa35cf, 1c vs 1b 261209-063910-e9e764, base vs 1b 261209-063912-bc452d, 1b vs 1d 261209-064739-c755e6; profile 261209-064741-b77cf5; old-commit probes 261209-053151-72c889 (step 1: corpora identical), 261209-053155-9fb77b (1c: every planned document threw), 261209-053159-765e3b (queued). Void (every planned document threw): 261209-053157-243ca5, 261209-053201-9a58ec. Step 1: 261209-053152-a431fb (logs prepare 0.765, wiki 0.914; A/A 261209-052840-7dbc28) |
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

- F3's fix is in src/index_resolver_lru.{cc,h}; the lead added src/index_resolver_lru.* to the file set (session 5).
  Both settings loads now read the slot each time (one value read on a cache miss) and take the record's
  `_version` first; a record with neither now throws in load_replicas too, as load_settings already did.
- F6: the fallback is unreachable. A plan needs `_id` in the plan with a concrete type (plannable), and plan->spc_id
  is get_data_id() on the same snapshot, so id_type is never empty and neither id switch writes the schema.

- The fast path takes a document whole or not at all: any reserved key, a field not in the plan, or a namespace,
  partial-path, foreign, geo or script field sends the whole document down today's code. Identity by construction.
- Phase 1 keeps `Schema::index`'s signature; its data object becomes one unpacked `MsgPack` over the packed bytes.
- Allocation sites were counted at light level: the interposer distorts timing, not counts. The interposer fix (take
  the `MH_EXECUTE` image) lives in the job's scratch copy; harness/ is not in this file set.
- 1d reverted on its 5-round A/B (C-wiki loss), per the rule that a step not beating its predecessor goes.
- `exact_unchanged` is Serialize::exact's own identity check (src/serialize_exact.h, after the lead widened the
  file set): exact returns the value when it holds, so the two cannot drift; test_node's D92 table proves it.
- 1c and 1b kept on their reruns: 1c below its band on both corpora, 1b below on C-wiki and inside on C-logs.
- 1e kept on its 5-round A/B (both corpora below their A/A bands).
- Step 1f's reserve hint lives in the plan, not a thread-local: explicit, and it holds in production, where
  documents outlive the prepare. It only grows; a planned document's field count varies little.
- 1f reverted on its A/B, the name-table fix with it (reachable only through reserve_fields).
- 1g kept on its 5-round A/B (C-logs below its band, C-wiki inside).
- O1: `_version` is still walked (its schema entry and any terms or values stay byte-identical); only the record
  drops it. The plan still requires `_version` in the schema, so a planned document never changes it.
- The live-node test's `refresh=false` rule: answered before searchable, then visible through the autocommit
  (the restore indexer opens with autocommit disabled today, so item 3 must schedule it), as the design's O2 states.
- The identity goldens become the base's records with `_version` erased (MsgPack erase keeps key order), recorded
  at the base with the head harness; the record test, not the identity test, proves O1 itself.
