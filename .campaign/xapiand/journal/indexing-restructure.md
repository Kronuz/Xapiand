# indexing-restructure: journal

State: waiting on jobs 261216-215354-ff06c0 261216-215356-ccd828 261216-215359-8f8fb1 261216-215401-83d155 261216-215405-7be331 261216-215410-358bfa 261216-215413-543f1d 261216-215416-602516 261216-215419-c152c6 261216-215423-d45b78 261216-215426-d59387 261216-215433-348bf5
Quest: .campaign/xapiand/quests/indexing-restructure.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign status` reads State
and the first step under Next. State is one of: working, waiting on jobs <ids>, ready for review, fixing <findings>,
blocked on <who>: <what>.

## Doing

Session 8 (2026-12-16, architecture ruling: one walk, the plan as its per-field memo):
- The fold at Xapiand:ce3e13430: `plan_covers`, `plan_walk`, `PlannedField`, `planned_`, `stored_differs` and the
  packer deleted; `Schema::index_memo` (plan.cc) is asked by `index_new_object` before it copies the
  specification. Memo on per document when no schema is written and every root key became a field (no processed
  root reserved key); per field at the snapshot's root with a `FieldPlan` and a plain scalar. `WalkCounts` counts
  memo fields taken and missed; the harness counts documents taken whole (every root field by the memo).
- From park/indexing-restructure/step2 (Xapiand:bbe0a32d9): edges 37-65 and 67, and the recording fix
  (`REQUIRE(out.good())` after close). Edge 66 (a root `_script`) is dropped: its stored key order follows the Lua
  table's per-run hash order, so two runs of one binary differ (local probe, .scratch/.../fold/rec vs rec2).
- Local (quiet light, build/): corpora identical to the committed goldens, coverage 199,999 / 49,999 documents
  taken whole, memo fields 1,399,993 / 249,995 (7 and 5 per document), no general walk without a change. Edges
  1-36 equal the committed base golden; 37-65 equal park's golden except 61 (terms digest). The memo is innocent
  of 61: the fold with the memo disabled gives the same 61. The base golden job decides it.
- Mutants: uncompleted, wrong-prefix, float-as-integer stand; uuid-stored-raw and date-stored-raw went with the
  packer; new memo-stored-raw. The review's "memo after a root reserved key" mutant is equivalent (finding F-FC).
- Finding F-FC (master, the feed cache): `feed_subproperties` replays a field's whole cached specification
  (walk.h:226-235), so a root reserved key that changes an inherited flag (`_store`, `_index`, `_weight`, ...)
  applies to a field only when the snapshot had not cached it yet, and then poisons the cache for every later
  document. Probe, fold with the memo off (= base's walk), edges + `{"_id": 68, "_store": false, "name", "age",
  "body"}` + plain 69: 68 stores name and age (cached) but not body (fed fresh), and 69 loses body. With the memo
  on, build_plan caches every root field under the plain root first, so 68 and 69 store all three. Identity with the
  base cannot hold for such documents (base is order-dependent), so 68 and 69 are not in the fixture. For the same
  reason the memo's root-key condition cannot be killed while the cache replays whole specifications.
- Docs: design S2 "One walk" bullet and phase row 1 rewritten (closes G1); mechanism note rewritten.

## Next

1. Read so far (all at Xapiand:11fdece9d): identity 261216-215354-ff06c0 passed (19 checks; edges 66, coverage
   199,999 / 49,999, memo fields 1,399,993 / 249,995); uncompleted killed (FAIL :408/:409), wrong-prefix killed
   (edges chunks differ, FAIL :408), shards-unchecked killed (SIGFPE), float-as-integer and replicas-record-only exit 1.
   Still to read: mutants (`--fails-without`) uncompleted
   261216-215356-ccd828, wrong-prefix 261216-215359-8f8fb1, memo-stored-raw 261216-215401-83d155, float-as-integer
   261216-215405-7be331, replicas-record-only 261216-215410-358bfa, shards-unchecked 261216-215413-543f1d,
   loop-serial 261216-215416-602516; replicas 261216-215419-c152c6, shards 261216-215423-d45b78, keys
   261216-215426-d59387; suite 261216-215433-348bf5 (test_loop_yield.cc:858 flake: rerun once). Then push.
2. Done: profile 261216-215427-afe0b3 read into docs/perf: C-logs' gap is the stored tree (insert, _init_map,
   stored_value's copy; ~1/3 of Schema::index) and the root work (~1/5).
3. The decision is the lead's (Blocked on): no optimizing past the fold before it.

## Blocked on

- Lead, the A/B decision: the fold's `Schema::index` is 1.559x the plan walk's on C-logs and 1.192x on C-wiki
  (A/A 0.967 / 1.028; 261216-193036-dc3895), 0.536 / 0.800 of the base (261216-193039-e40fad). Bound 0.47 / 0.82:
  C-wiki inside, C-logs 14% over and A2's half on C-logs missed (0.536 > 0.5). A considerable gap on C-logs; the
  review's options go to the owner: the fold anyway (then make it cheaper: root work per document), a whole-document
  path frozen at root plain scalars (D6 (b)), or the rewrite. Rows in docs/perf/indexing-restructure.md.
- Lead: F-FC (the feed cache ignores a document's root reserved keys for fields it cached, and leaks them into
  later documents when it did not). Options: (a) the feed cache keys on the parent's specification being the
  snapshot's own (no processed reserved key), so a document's root keys apply to every field and never leak; a
  visible fix (documents with root `_store`/`_index`/... change), its own quest with a test; (b) leave it, root
  reserved keys stay order-dependent. Recommend (a), outside this quest's identity contract. The memo needs
  nothing either way.
Nothing else now. Items 1 and 3 of D203 wait for cluster's landing (msg-1); the quest lands after cluster.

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
| A2 | Session 8 at Xapiand:11fdece9d (pending): identity 261216-215354-ff06c0; mutants (`--fails-without`) uncompleted 261216-215356-ccd828, wrong-prefix 261216-215359-8f8fb1, memo-stored-raw 261216-215401-83d155, float-as-integer 261216-215405-7be331, replicas-record-only 261216-215410-358bfa, shards-unchecked 261216-215413-543f1d, loop-serial 261216-215416-602516; replicas 261216-215419-c152c6, shards 261216-215423-d45b78, keys 261216-215426-d59387; suite 261216-215433-348bf5; profile 261216-215427-afe0b3. Read: arms r8 261216-193024-64d5d5, goldens r8 261216-193034-5d3fe4 (equal twice; logs, wiki equal the committed), A/B fold vs plan 261216-193036-dc3895 (Schema::index 1.559 / 1.192), A/A 261216-193037-b8a841, base vs fold 261216-193039-e40fad (0.536 / 0.800). At Xapiand:5b5bebe5f (session 6): identity 261214-225153-020e35; mutants (`--fails-without`) uncompleted 261214-225156-f501ff, wrong-prefix 261214-225159-88cace, float-as-integer 261214-225201-809109, uuid-stored-raw 261214-225204-a67c26, date-stored-raw 261214-225207-afdb3b, replicas-record-only 261214-225209-7843b6, shards-unchecked 261214-225212-a76467, loop-serial 261214-225214-d80a38; suite (BUILD_TESTS=ON, `--no-tests=error`) 261214-225217-8dfdf3; replicas test 261214-225329-285f7c, shards test 261214-225331-a66ebb, keys test 261214-225334-4bb22f. At Xapiand:4a28d19ef: replicas test 261214-201325-f67dd8, shards test 261214-201326-65d12b, keys test 261214-201234-6da965, suite 261214-201327-96c242 (104 of 104). Earlier: at Xapiand:a0ab10c91: identity 261214-201231-ccf158, keys test 261214-201234-6da965 (repeat-stored-key removed: its check was unreachable). At Xapiand:664df4978 (session 5): identity 261214-184349-f6899c; mutants (`--fails-without`) uncompleted 261214-184351-9f2576, wrong-prefix 261214-184353-867188, float-as-integer 261214-184355-eece3a, repeat-stored-key 261214-184357-5178fc, uuid-stored-raw 261214-184359-bc54ed, date-stored-raw 261214-184401-1a858e, replicas-record-only 261214-184403-287802, shards-unchecked 261214-184405-74551c; replicas test 261214-201325-f67dd8, shards test 261214-201326-65d12b; suite (BUILD_TESTS=ON, `--no-tests=error`, F2) 261214-201327-96c242. Failed to build at Xapiand:4713d8de9: 261214-175911-69e21d to 261214-175932-bdcd25. Read for F7: walk diff 261214-154911-091d47 (151 documents agree), ASan+UBSan 261214-154912-2ba014 (the zero-shard division, fixed). Superseded by the O1 revert: at Xapiand:e51139226: identity 261214-153851-73f2c6; mutants (`--fails-without`) uncompleted 261214-153853-1e721f, wrong-prefix 261214-153854-40a637, float-as-integer 261214-153855-0e8542, version-stored-general 261214-153857-1e0291, version-stored-plan 261214-153858-6df6ae; suite build-test 261214-153859-7ecf89. Read (session 4, probes): O1 record test 261214-142425-a350c8, arms r6 261214-142427-8389bb, goldens under O1 261214-142437-493a24, A/Bs 261214-142439-e45b1f (base vs 1g) and 261214-142441-21d51b (1g vs O1). Session 4 read: step 1g identity 261214-130310-5a2db0, arms r5 261214-130318-67d4c4, A/B 261214-130328-c49036 (kept), profile 261214-130335-3296ec. Session 3 read: step 1f A/B 261214-112339-e4d3da (reverted), arms r4 261214-112338-921f03, profile 261214-112340-ba70d9; mutants 261214-112334-879cfc (table-unfilled), 261214-112336-9d1f6c (float-as-integer), killed; step 1f identity 261214-083215-85082d and field table test 261214-083216-0be3b8; 1e identity 261214-071332-90ef1b, arms r3 261214-071340-241734, A/B 261214-071349-71964c (kept), profile 261214-071352-ec7247. Read in session 3: A/Bs 261214-005848-679be0, 261214-005849-24a288, 261214-005849-ff35f1 (rows written); 1e identity 261214-013516-17271e (passed); superseded: 261214-071338-9c8182 (mutant at the old copy), 261214-013522-5f0bcd (arms build failed), 261214-013530-30b24e and 261214-013531-a21b07 (skipped). Session 2: step 1e identity 261214-013516-17271e, mutant float-as-integer 261214-071338-9c8182, A/B 1b vs 1e 261214-013530-30b24e on arms 261214-013522-5f0bcd, profile 261214-013531-a21b07; 1d reverted by 261214-005902-58aa9f; A/Bs 261214-005848-679be0 (1 vs 1c), 261214-005849-24a288 (1c vs 1b), 261214-005849-ff35f1 (base vs 1b) on arms 261214-005848-d0014c; 261214-005902-58aa9f (1b vs 1d, 5 rounds); profile 261214-005903-740ea2. Session 1: identity at head 1b+fix 261209-063845-0ef8e6 and at step 1d 261209-064727-d92707; mutant values-unsorted 261209-064730-111ca9; A/Bs (CPU-s/1k, prepare and Schema::index) on arms 261209-063851-62e1b6 and 261209-064732-de27d7: step 1 vs 1c 261209-063909-aa35cf, 1c vs 1b 261209-063910-e9e764, base vs 1b 261209-063912-bc452d, 1b vs 1d 261209-064739-c755e6; profile 261209-064741-b77cf5; old-commit probes 261209-053151-72c889 (step 1: corpora identical), 261209-053155-9fb77b (1c: every planned document threw), 261209-053159-765e3b (queued). Void (every planned document threw): 261209-053157-243ca5, 261209-053201-9a58ec. Step 1: 261209-053152-a431fb (logs prepare 0.765, wiki 0.914; A/A 261209-052840-7dbc28) |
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
