# indexing-restructure: journal

State: working: U1 fixed (8ba5164f9); base goldens r15 queued (261221-162102-4132d5, 261221-162103-6b2a26), then the evidence round
Quest: .campaign/xapiand/quests/indexing-restructure.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign status` reads State
and the first step under Next. State is one of: working, waiting on jobs <ids>, ready for review, fixing <findings>,
blocked on <who>: <what>.

## Doing

Session 13 (2026-12-21, the memo's accept set, architecture review third opening, Xapiand:74cbd983f; no src change):
- probe2 ported (tests/test_indexing_restructure_probe.inc, `test_probe`): its 9 schemas' documents less R1's four
  (typed 180, 189; fc-warm 2, 3); N1's document was not in probe2's last version. Plus the far sides: root-ignore,
  root-namespace, root-script, field-script, field-namespace(-flat, -untyped), field-untyped, uuid-field.
- Screened locally, every conjunct dropped in turn against edges + probe (.scratch/.../accept/screen*.out). Killed:
  memo-below-root (typed 170, 171, 199), scalar-any, plan-reserved-names, plan-unconcrete-completed. Survived: the
  rest; rows 4 and 21 carried, the others equivalent (table below and docs/mechanisms/indexing-pipeline.md).
- r12 base arm failed at its restore (base d067cf4a6 tracks no harness file); arms script fixed; r13 queued.

## Next

1. Lead rules U1 (Blocked on). Then: fix with a mutant and the uuid-field probe as its test, and queue the
   round's evidence once: identity (`--for A2`), `--fails-without` for memo-below-root (G1), scalar-any,
   null-unstored, plan-reserved-names, plan-unconcrete-completed and U1's mutant, one `--equivalent` job for the
   24 equivalent rows, `campaign verify indexing-restructure --for A1`. Goldens are committed (6f573f195).
2. Open nits for the lead: H4, H6. H2 is feed-cache-root-keys'.

## Accept set (architecture review, third opening): one end per conjunct

Mutants in tests/test_indexing_restructure_mutants.sh; reasons in docs/mechanisms/indexing-pipeline.md.
| # | Mutant | End | Job |
|---|---|---|---|
| 1 | entry-written | equivalent (no Schema reaches index written) | EQ |
| 2 | usable-ignored | equivalent (covers 9-13 on these inputs) | EQ |
| 3 | memo-after-root-write | equivalent (implied by 1, 4) | EQ |
| 4 | memo-under-root-key | carried: F-FC, feed-cache-root-keys | 261217-005924-60e61d (survived) |
| 5 | memo-before-skips | equivalent (no planned field is skipped: probe root-ignore) | EQ |
| 6 | guard-written (N2) | equivalent | EQ |
| 7 | memo-below-root (G1) | killed: probe typed 170, 171, 199 | FW-G1 |
| 8 | scalar-any | killed: edges, probe typed | FW-SA |
| 9-13 | usable-unconcrete, -unrecursed, -namespace, -any-type, -scripted | equivalent | EQ |
| 14 | plan-reserved-names | killed: every planned document | FW-RN |
| 15 | plan-dotted-names | equivalent (no dotted schema key) | EQ |
| 16 | plan-unfound | equivalent (iterates the root's keys) | EQ |
| 17 | plan-unconcrete-completed | killed: edges, probe field-untyped | FW-UC |
| 18-20 | plannable-unconcrete, -incomplete, -empty-type | equivalent (implied by 17, :138) | EQ |
| 21 | plannable-object | carried: N1's hunt row | survived in the local screen |
| 22-24 | plannable-foreign-type, -foreign-slot, -endpoint | equivalent (no foreign root field in process) | EQ |
| 25-26 | plannable-namespace, -partial-paths | equivalent (probe field-namespace-flat) | EQ |
| 27 | plannable-inside-namespace | equivalent (implied by 11) | EQ |
| 28 | plannable-uuid-field | equivalent (probe uuid-field) | EQ |
| 29 | plannable-scripted | equivalent (only the root's script runs) | EQ |
| 30 | plan-written-kept | equivalent (implied by 17) | EQ |
Also null-unstored (ruling item 4): FW-NU. Counts: killed 4, equivalent 24, carried 2.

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

Nothing.

## U1 (head regression found by the base probe golden; fixed by the lead's option (b), msg-2)

Base golden (goldens r14b 261221-152925-d6ee23 on arms 261221-152255-df7de5, two runs equal; edges/logs/wiki equal
the committed ones) differed from the head on uuid-field documents 2 and 3 (terms). build_plan fed every valid root
key, `<uuid_field>` included, through feed_subproperties without the walk's detect_dynamic, so that node's feed
cache held a specification with no uuid path; later uuid-named fields indexed under `<uuid_field>.`. Memo on or
off: same terms (local dump). (Probe 261221-155002-5310a6 failed on a missing XAPIAND_IR_CORPORA: shows nothing.)
Fix: feed_subproperties(..., cached=false) for the plan: it neither reads nor fills the cache (walk.h, schema.h,
plan.cc). Class: the plan build caches a fed specification the walk would not. Sites: `<uuid_field>` (probe
uuid-field, mutant plan-feed-cached); the plan's fill before a document's root keys are processed (F-FC A1b's plan
half, below); the plan's cache reads (gone with the fill: it reads nothing). Tests: the probe at the head equals the
base golden; `--fails-without` plan-feed-cached.
Fix commit 8ba5164f9. Local: head equals the base probe golden on uuid-field; plan-feed-cached fails uuid-field 2, 3.
Side effect, ruled under R1: fed fresh, the plan stops masking F-FC on edge 68 (`_store: false` after name/age:
head stores nothing, base stored both) and fc-cold 3 (plain after `_store: false`: head stores k, i, base stored
nothing). The head is right on both (feed-cache-root-keys A1), the base has F-FC, so both left the inputs as R1's
four did; row 4 stays carried (with edge 68 kept, memo-under-root-key would match the base's F-FC).
F-FC A1b: this removes the plan build's half (the plan no longer fills the cache for every root field before the
first document's root keys are processed). The walk's half stays feed-cache-root-keys': a document whose root keys
change the specification still fills, or replays, the cache under that specification.

## Messages

- msg-2 (lead, U1 option (b)): done as written; see U1 above. Evidence round at the fix's head below.

- Lead (2026-12-21, slot moved on goldens r14): my local runs use the worktree's own `build` (BUILD default),
  never the job slot (~/.scratch/campaign/jobs/slots/xapiand-indexing-restructure, ASSERTS on, LTO off). The
  runner log names the goldens job itself as the writer ("stamped at none by outside-261221-152303-bd0249").
  Resubmitted as goldens r14b 261221-152925-d6ee23 without a chain: it reads the arms job's binary from
  bin/r14/base, not the slot; passed. r13's abort was the root-script corpus (find_docid_term asserts with no
  shard), not N1: the corpus is dropped (892c3dd6f); N1's documents are not in the harness.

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
| A3-A6 | Split to indexing-throughput (lead, 2026-12-21); no evidence in this quest |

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
- Accept-set round: goldens at the merge base d067cf4a6 (the reviewer's differential base; edges, logs and wiki
  equal r11's at 6b89126fb). fc-cold stays in the probe (equal in both arms; its golden pins F-FC's `record {}`,
  which feed-cache-root-keys re-records). Scripts in the probe drop `_id` so Lua's table order cannot reorder the
  record. A foreign root field cannot be made in process, so rows 22-24 rest on their run and that reason.
