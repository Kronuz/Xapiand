# indexing-restructure: journal

State: blocked on lead: converge (design re-check at Xapiand:25c7dce20, K1; `campaign brief`: 3 design rounds since the 2026-12-16 ruling, the last CHANGES, new rounds refused)
Quest: .campaign/xapiand/quests/indexing-restructure.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign status` reads State
and the first step under Next. State is one of: working, waiting on jobs <ids>, ready for review, fixing <findings>,
blocked on <who>: <what>.

## Doing

Session 11 (2026-12-17, K1/K2 from the design re-check at Xapiand:25c7dce20, Xapiand:c46aeb88c): `campaign brief`
shows the converge item (3 design rounds since the 2026-12-16 ruling, the last CHANGES, new rounds refused), so no
round runs and no code moved; the head stays c16bab608. Read the cause and planned the fix; it waits for the lead's
`campaign converge indexing-restructure --ruling ...` (or split/extend).
- K1 confirmed by reading: StrataDocument::field_of appends a new field at first term (document.cc:331-353), fill
  declares unknown fields in that order (shard.cc:709-728), strata numbers them in declaration order. The harness
  sorts fields by name in `all` (test_indexing_restructure.cc:213) and keys `terms` by (field name, bytes) (:197),
  so a field permutation passes. The j1 dumps show the field sequence equal on both platforms; only the 37 trixel
  terms inside one field differ.
- K2 (note, no change): the identity test does not pin the journal line's bytes: within-field term order reaches
  `serialize` (document.cc:440-470), the log and the replicas' command bytes (command.h:88). A later phase claiming
  identical journal bytes (S4, one encode) needs its own check.

Session 10 (2026-12-17, J1): Linux identity red at edge 59 was GenerateTerms::geo's unordered_set order (libc++
vs libstdc++), not the memo (diagnostic Xapiand:32eb8c0a4, CI 50037384958; dumps .scratch/xapiand/indexing-restructure/j1/).
Harness made order-independent (Xapiand:b260c493b), goldens r10 at the base (844e74), identity 0b85dd, mutant 1c3a24,
CI 50070791130 green. H4 and H6 left open (see Next 3).

Session 9 (2026-12-16): e1 (stored_form, Xapiand:3ec543447) and e2 (root_spc, Xapiand:5d6b0355d) kept by their
A/Bs; e2 vs base 0.439 / 0.719 (28ee0c), at the bound; H1 edge 68 and mutant memo-under-root-key (Xapiand:9b198ca5a),
survived by F-FC (60e61d), moved to feed-cache-root-keys. Rows in docs/perf/indexing-restructure.md.

## Next

1. After the lead's converge ruling, K1 in one round (all in tests/test_indexing_restructure*):
   a. digest(): group terms by field index (native.fields() is arrival order), sort each field's terms by bytes;
      `terms` hashes per field in arrival order (name, then its sorted terms); `all` hashes version, key, key wdf,
      data, values, then per field in arrival order name, kind, term count and its sorted terms. Fix the comments
      at :24-26 and :141-143 (fields in arrival order, terms sorted within a field).
   b. Mutant `field-order` in tests/test_indexing_restructure_mutants.sh, on index.cc's root
      `index_fields(properties, doc, data_ptr, fields); memo_ = nullptr;`: with memo_ set, index a reversed copy of
      `fields`, then rebuild data_ptr's map in `fields` order (leftover keys appended), so the stored record is
      unchanged and only the engine document's field order moves. Its FAIL lines must show the 4th column (stored
      record) equal to the golden and `all`/`terms` differing.
   c. Iterate under `quiet light` (build, record locally, check, mutant), then commit, State "ready for review".
   d. Jobs: arms r11 `sh tests/test_indexing_restructure_arms.sh <scratch>/bin/r11 'base=6b89126fb:tests/test_indexing_restructure.cc:s/placement_{.*};/placement_;/'`
      (as da2144); goldens r11 recorded twice, equal (as 844e74), committed; then `--for A2` identity
      (`sh tests/test_indexing_restructure.sh check`, as 0b85dd), mutants memo-stored-raw (as 1c3a24) and
      field-order with `--fails-without`.
   e. Push; read CI at the pushed full SHA (poll >= 240 s keyed on .status); Linux must stay green (edge 59).
2. Merge master (26 files changed since the branch) with `git -C <wt> merge master` when the lead says.
3. Open nits named for the lead: H4 (one emission list when FieldPlan replaces the feed cache), H6 (harness
   plan-walk code, removed when the lead retires that arm). H2 is feed-cache-root-keys'.

## Blocked on

- Lead: converge. `campaign brief` (session 11): 3 design review rounds since the 2026-12-16 ruling, the last
  CHANGES (K1), new rounds refused. Options: (a) `--ruling` that K1 is the harness's own class ("identity digests
  cover what the index reads"; sites: field order, term order within a field, values, key, data) and Next 1 runs
  as one round, recommended: the code under test is unchanged since Xapiand:0b8a45b5e and K1 is a test gap;
  (b) `--extend 1` with a plan decision. I run Next 1 once the brief shows no converge item.
- Items 1 and 3 of D203 wait for cluster's landing (msg-1); the quest lands after cluster.

## Messages

- J1 (design re-check at Xapiand:0b8a45b5e, by the lead's assignment): cause (1), platform order, not the memo
  and not libm. Linux CI 50037384958: the memo and the walk with the memo forced off give byte-equal documents;
  the 48 terms equal macOS's up to arrival order (GenerateTerms::geo's unordered_set). Fixed in the harness
  (order-independent digests, b260c493b), goldens recorded again at the base (844e74, equal to the head's).
  Identity 0b85dd, mutant 1c3a24, CI 50070791130 green on every row. Diagnostic removed.

- H1 (design re-check, Xapiand:6462d18b6): mutant memo-under-root-key and edge 68 (root `_store: false` over name
  and age, both fed by earlier edges so the base is deterministic) at Xapiand:9b198ca5a; golden from the base in
  goldens r9 261216-233619-892cca (golden Xapiand:adbbf1df9). Local probe: the mutant survives, edges byte-equal,
  because the feed cache replays name and age whole whatever the root keys (F-FC). Job 261217-005924-60e61d at the head: survived, as
  the probe showed; per lead ruling 2 the mutant moves to feed-cache-root-keys' A1. H3 and H5 done (5d6b0355d, 151c18f01); H6 waits
  for the A/B decision.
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
| A2 | Session 10 (J1) at Xapiand:25c7dce20: identity 261217-060310-0b85dd (passed, 19 checks), mutant memo-stored-raw 261217-060314-1c3a24 (FAIL :485), goldens r10 261217-054502-844e74 on arms r10 261217-054502-da2144, CI 50070791130 (all rows green); diagnostic CI 50037384958 (memo on = off on Linux; terms equal across platforms up to order). Session 9 at Xapiand:38db7142f: identity 261217-005916-76ca72 (passed), mutant memo-stored-raw 261217-005930-6ded37 (FAIL :443), build-test 261217-005935-ade0dc (239/239); H1 record, survived (F-FC, not A2 evidence) 261217-005924-60e61d. Session 9 measurements: arms r9 261216-230521-0eb9e3, goldens r9 261216-230817-aa70d9, A/Bs 261216-230847-79cce3 261216-230849-ded80f 261216-230855-e27afe, A/A 261216-230851-3c2245, profile 261216-230820-3e8393; memo root-key mutant: equivalent by F-FC reading, moved to feed-cache-root-keys (lead ruling 2), job to follow at the edge-68 golden. Session 8 at Xapiand:11fdece9d, read: identity 261216-215354-ff06c0 passed; mutants (`--fails-without`), each with its FAIL line: uncompleted 261216-215356-ccd828 (:408), wrong-prefix 261216-215359-8f8fb1 (:443), memo-stored-raw 261216-215401-83d155 (:443), float-as-integer 261216-215405-7be331 (test_node.cc:4193), replicas-record-only 261216-215410-358bfa (replicas.cc:59), shards-unchecked 261216-215413-543f1d (SIGFPE), loop-serial 261216-215416-602516 (test_loop_yield.cc:745); replicas 261216-215419-c152c6, shards 261216-215423-d45b78, keys 261216-215426-d59387 passed; suite 261216-215433-348bf5 failed: test_loop_yield.cc:858 (the known flake) and cluster_process_schema_record "writes adding no field ask the root nothing", which fails the same way on other branches (parity-rows 261216-150603-4152de, deferred-red-cluster 261216-152750-e897b9, cluster 261215-050913-4b67cb): pre-existing, the lead's; profile 261216-215427-afe0b3. Read: arms r8 261216-193024-64d5d5, goldens r8 261216-193034-5d3fe4 (equal twice; logs, wiki equal the committed), A/B fold vs plan 261216-193036-dc3895 (Schema::index 1.559 / 1.192), A/A 261216-193037-b8a841, base vs fold 261216-193039-e40fad (0.536 / 0.800). At Xapiand:5b5bebe5f (session 6): identity 261214-225153-020e35; mutants (`--fails-without`) uncompleted 261214-225156-f501ff, wrong-prefix 261214-225159-88cace, float-as-integer 261214-225201-809109, uuid-stored-raw 261214-225204-a67c26, date-stored-raw 261214-225207-afdb3b, replicas-record-only 261214-225209-7843b6, shards-unchecked 261214-225212-a76467, loop-serial 261214-225214-d80a38; suite (BUILD_TESTS=ON, `--no-tests=error`) 261214-225217-8dfdf3; replicas test 261214-225329-285f7c, shards test 261214-225331-a66ebb, keys test 261214-225334-4bb22f. At Xapiand:4a28d19ef: replicas test 261214-201325-f67dd8, shards test 261214-201326-65d12b, keys test 261214-201234-6da965, suite 261214-201327-96c242 (104 of 104). Earlier: at Xapiand:a0ab10c91: identity 261214-201231-ccf158, keys test 261214-201234-6da965 (repeat-stored-key removed: its check was unreachable). At Xapiand:664df4978 (session 5): identity 261214-184349-f6899c; mutants (`--fails-without`) uncompleted 261214-184351-9f2576, wrong-prefix 261214-184353-867188, float-as-integer 261214-184355-eece3a, repeat-stored-key 261214-184357-5178fc, uuid-stored-raw 261214-184359-bc54ed, date-stored-raw 261214-184401-1a858e, replicas-record-only 261214-184403-287802, shards-unchecked 261214-184405-74551c; replicas test 261214-201325-f67dd8, shards test 261214-201326-65d12b; suite (BUILD_TESTS=ON, `--no-tests=error`, F2) 261214-201327-96c242. Failed to build at Xapiand:4713d8de9: 261214-175911-69e21d to 261214-175932-bdcd25. Read for F7: walk diff 261214-154911-091d47 (151 documents agree), ASan+UBSan 261214-154912-2ba014 (the zero-shard division, fixed). Superseded by the O1 revert: at Xapiand:e51139226: identity 261214-153851-73f2c6; mutants (`--fails-without`) uncompleted 261214-153853-1e721f, wrong-prefix 261214-153854-40a637, float-as-integer 261214-153855-0e8542, version-stored-general 261214-153857-1e0291, version-stored-plan 261214-153858-6df6ae; suite build-test 261214-153859-7ecf89. Read (session 4, probes): O1 record test 261214-142425-a350c8, arms r6 261214-142427-8389bb, goldens under O1 261214-142437-493a24, A/Bs 261214-142439-e45b1f (base vs 1g) and 261214-142441-21d51b (1g vs O1). Session 4 read: step 1g identity 261214-130310-5a2db0, arms r5 261214-130318-67d4c4, A/B 261214-130328-c49036 (kept), profile 261214-130335-3296ec. Session 3 read: step 1f A/B 261214-112339-e4d3da (reverted), arms r4 261214-112338-921f03, profile 261214-112340-ba70d9; mutants 261214-112334-879cfc (table-unfilled), 261214-112336-9d1f6c (float-as-integer), killed; step 1f identity 261214-083215-85082d and field table test 261214-083216-0be3b8; 1e identity 261214-071332-90ef1b, arms r3 261214-071340-241734, A/B 261214-071349-71964c (kept), profile 261214-071352-ec7247. Read in session 3: A/Bs 261214-005848-679be0, 261214-005849-24a288, 261214-005849-ff35f1 (rows written); 1e identity 261214-013516-17271e (passed); superseded: 261214-071338-9c8182 (mutant at the old copy), 261214-013522-5f0bcd (arms build failed), 261214-013530-30b24e and 261214-013531-a21b07 (skipped). Session 2: step 1e identity 261214-013516-17271e, mutant float-as-integer 261214-071338-9c8182, A/B 1b vs 1e 261214-013530-30b24e on arms 261214-013522-5f0bcd, profile 261214-013531-a21b07; 1d reverted by 261214-005902-58aa9f; A/Bs 261214-005848-679be0 (1 vs 1c), 261214-005849-24a288 (1c vs 1b), 261214-005849-ff35f1 (base vs 1b) on arms 261214-005848-d0014c; 261214-005902-58aa9f (1b vs 1d, 5 rounds); profile 261214-005903-740ea2. Session 1: identity at head 1b+fix 261209-063845-0ef8e6 and at step 1d 261209-064727-d92707; mutant values-unsorted 261209-064730-111ca9; A/Bs (CPU-s/1k, prepare and Schema::index) on arms 261209-063851-62e1b6 and 261209-064732-de27d7: step 1 vs 1c 261209-063909-aa35cf, 1c vs 1b 261209-063910-e9e764, base vs 1b 261209-063912-bc452d, 1b vs 1d 261209-064739-c755e6; profile 261209-064741-b77cf5; old-commit probes 261209-053151-72c889 (step 1: corpora identical), 261209-053155-9fb77b (1c: every planned document threw), 261209-053159-765e3b (queued). Void (every planned document threw): 261209-053157-243ca5, 261209-053201-9a58ec. Step 1: 261209-053152-a431fb (logs prepare 0.765, wiki 0.914; A/A 261209-052840-7dbc28) |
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
- e1 and e2 kept by the step rule (below their A/A bands on C-logs); experiments stopped at the bound (lead ruling 1).
- The memo's root-key mutant is equivalent while the feed cache replays whole specifications (F-FC); recorded, not
  killed here (lead ruling 2).
- The live-node test's `refresh=false` rule: answered before searchable, then visible through the autocommit
  (the restore indexer opens with autocommit disabled today, so item 3 must schedule it), as the design's O2 states.
- The identity goldens become the base's records with `_version` erased (MsgPack erase keeps key order), recorded
  at the base with the head harness; the record test, not the identity test, proves O1 itself.
