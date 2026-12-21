# indexing-restructure: journal

State: waiting on jobs: CI 50855952491 at 68ceabce3 (queued on GitHub runners)
Quest: .campaign/xapiand/quests/indexing-restructure.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign status` reads State
and the first step under Next. State is one of: working, waiting on jobs <ids>, ready for review, fixing <findings>,
blocked on <who>: <what>.

## Doing

Session 12 (2026-12-21, D220 round closed; resumed after the quota stop of 2026-12-17):
- The round's jobs read. Identity 261217-100515-7aef03 timed out (exit 124) at the 30-minute build deadline; its
  rerun 261217-103703-abdb21 (with --build) passed at 5c2da09bad49. The five exit-1 jobs are `--fails-without`
  mutants, each killed as it must, read in its log: field-order dcdb4c (FAIL test_indexing_restructure.cc:490
  `differ == 0u`), root-spc-unfed fe8fbe (:490), memo-stored-raw 00087e (:490), wrong-prefix 7dfd78 (:490),
  uncompleted 5efbeb (:455 `general_unchanged == 0u`). Build-test 83d00e passed, 240/240 at ec25eba7a.
- CI 50121848465 at ec25eba7a: all six rows green (build+unit+smoke, ASan+UBSan unit, TSan unit, TSan, ASan+UBSan,
  functional E2E).
- Master merged (Xapiand:68ceabce3, clean; flake-hunt's tests/docs and campaign files only, no file of this
  quest's), pushed; CI 50855952491 queued at 68ceabce3. `campaign brief` counts identity abdb21 and build-test
  83d00e at the merged head (the merge touches none of their files).
- A1's allocation-sites job rerun at the head: 261221-111721-ec2d8a (it measures speed-floor's build-S, the base
  the design's counts describe): passed, C-logs 465.3 and C-wiki 505.3 allocations per document, equal to the
  design's 465 and 505.

Session 11 (2026-12-17, D220's one round, converge architecture second section at Xapiand:d9f843625):
- Master merged first (Xapiand:c5fdc3894, clean).
- K1 fix Xapiand:ba64e041e: `all` is StrataDocument::serialize() up to term order inside a field (fields in arrival
  order with name, kind, term count; each field's terms sorted by bytes) plus the bytes of the schema the document
  writes; `terms` per field in arrival order. Proof text restated: docs/design/indexing-pipeline.md (Proof per
  phase, Identity) and docs/mechanisms/indexing-pipeline.md (Proof). Mutants added: `field-order` (the memo's
  document declares its fields reversed, stored record rebuilt in order) and `root-spc-unfed` (e2: the root's
  specification unfed instead of the plan's).
- Local, under quiet light, against the head's own record (two runs equal, .scratch/xapiand/indexing-restructure/k1/head):
  field-order killed (edges 43/67, logs 200/200, wiki 50/50 chunks differ; the stored-record column equal in every
  printed line; log k1/mut-field-order.log); root-spc-unfed killed (every document then writes the schema: logs
  200000 schema changes; only `all` differs, through the new schema-bytes digest; log k1/mut-root-spc.log).
- Arms r11 261217-092043-d8062d (base 6b89126fb with this harness, planned 0: the base walk), goldens r11
  261217-092053-4042d9 (two runs agree), at ba64e041e: byte-equal to the head's own record; committed Xapiand:860619679.
- Evidence at Xapiand:ec25eba7a (pushed): identity 261217-100515-7aef03; `--fails-without` field-order
  261217-100519-dcdb4c, root-spc-unfed 261217-100523-fe8fbe, memo-stored-raw 261217-100527-00087e, wrong-prefix
  261217-100533-7dfd78, uncompleted 261217-100538-5efbeb; build-test 261217-100550-83d00e; CI on the pushed SHA.
- K2 (note): the identity test does not pin the journal line's bytes: within-field term order reaches `serialize`
  (document.cc:440-470), the log and the replicas' command bytes (command.h:88). S4 (one encode) needs its own check;
  stated in the design's proof text.

Session 10 (2026-12-17, J1): Linux identity red at edge 59 was GenerateTerms::geo's unordered_set order (libc++
vs libstdc++), not the memo (diagnostic Xapiand:32eb8c0a4, CI 50037384958; dumps .scratch/xapiand/indexing-restructure/j1/).
Harness made order-independent (Xapiand:b260c493b), goldens r10 at the base (844e74), identity 0b85dd, mutant 1c3a24,
CI 50070791130 green. H4 and H6 left open (see Next 3).

Session 9 (2026-12-16): e1 (stored_form, Xapiand:3ec543447) and e2 (root_spc, Xapiand:5d6b0355d) kept by their
A/Bs; e2 vs base 0.439 / 0.719 (28ee0c), at the bound; H1 edge 68 and mutant memo-under-root-key (Xapiand:9b198ca5a),
survived by F-FC (60e61d), moved to feed-cache-root-keys. Rows in docs/perf/indexing-restructure.md.

## Next

1. Wait for CI 50855952491 at 68ceabce3 (green on every row, as 50121848465 was at ec25eba7a); then the lead's design re-check of K1 and
   `campaign accept ... --confirm` per "Confirming jobs" below.
2. Open nits for the lead: H4 (one emission list when FieldPlan replaces the feed cache), H6 (harness plan-walk
   code, removed when the lead retires that arm). H2 is feed-cache-root-keys'.

## Confirming jobs (blocking findings)

The suite job for every finding is build-test 261217-100550-83d00e (240/240 at ec25eba7a, counted at 68ceabce3).
- Design K1 (field order): field-order 261217-100519-dcdb4c (killed, :490), identity 261217-103703-abdb21 on goldens
  r11 261217-092053-4042d9.
- Design J1 (Linux identity): identity abdb21; CI 50121848465 green on every Linux row (and 50855952491 at the head).
- Design D1-D6, R1, G1: text and the architecture ruling (design re-checks closed D3 and G1; R1 by the lead's
  `--confirm R1=`): suite 83d00e. H1 moved to feed-cache-root-keys (60e61d survived by F-FC).
- Correctness F1 (O1 reverted, DUMP keeps `_version`) and F4 (moot with O1 reverted): suite 83d00e
  (test_restore_stream passes).
- Correctness F2 (`BUILD_TESTS=ON`, `--no-tests=error`): suite 83d00e ran 240 tests.
- Correctness F3 (shard record version): replicas-record-only 261216-215410-358bfa (FAIL replicas.cc:59; its file
  is unchanged since 11fdece9d); the replicas test passes in 83d00e.
- Correctness F5 (stored forms): memo-stored-raw 261217-100527-00087e (non-canonical uuids, non-ISO dates, C-logs
  epochs), uncompleted 261217-100538-5efbeb, wrong-prefix 261217-100533-7dfd78; repeat-stored-key retired as
  unreachable (Rulings, a0ab10c91).

## Blocked on

- Lead: A3-A6 and A2's C-wiki half are split to their phases' quests by the ruling of 2026-12-16, but the quest
  file still lists them, so `campaign` counts them without evidence. The quest file needs that split (or a partial
  landing of phase 1) before it can land. Items 1 and 3 of D203 wait for cluster's landing (msg-1).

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
| A1 | docs/design/indexing-pipeline.md [artifact]; design lens: reviews/indexing-restructure-design.md (K1 its last blocking finding, fixed this round); allocation sites 261221-111721-ec2d8a (rerun of 261209-044306-ed4241 at 68ceabce3, passed: 465.3 / 505.3 per document), listed in docs/perf/indexing-restructure.md; stage costs from docs/perf/indexing-profile.md (Xapiand:dd7f6662e); suite 261217-100550-83d00e |
| A2 | Identity 261217-103703-abdb21 (passed at 5c2da09bad49, goldens r11 261217-092053-4042d9 on arms 261217-092043-d8062d); build-test 261217-100550-83d00e (240/240); fails without: field-order 261217-100519-dcdb4c, root-spc-unfed 261217-100523-fe8fbe, memo-stored-raw 261217-100527-00087e, wrong-prefix 261217-100533-7dfd78, uncompleted 261217-100538-5efbeb; at unchanged code since 11fdece9d: float-as-integer 261216-215405-7be331, replicas-record-only 261216-215410-358bfa, loop-serial 261216-215416-602516; CI 50121848465 (ec25eba7a, 6/6 green), 50855952491 (68ceabce3). CPU per 1k documents, Schema::index, e2 vs base 0.439 C-logs / 0.719 C-wiki (261217-003416-28ee0c, docs/perf/indexing-restructure.md): C-logs meets the half; C-wiki's half is phase 3's (lead ruling 2026-12-16). Earlier rounds' jobs: git history of this file. |
| A3 | Split to its phase's quest (lead ruling 2026-12-16); no evidence in this quest |
| A4 | Split to its phase's quest (lead ruling 2026-12-16); no evidence in this quest |
| A5 | Split to its phase's quest (lead ruling 2026-12-16); no evidence in this quest |
| A6 | Split to its phase's quest (lead ruling 2026-12-16); no evidence in this quest |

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
