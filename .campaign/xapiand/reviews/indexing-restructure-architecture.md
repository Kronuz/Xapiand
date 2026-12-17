# indexing-restructure review: architecture

Commit: Xapiand:7943cc6da303065d3aae8ddd38baaa0bdbd733bf
Verdict: rule the other unification: today's walk stays the only walk and reads the plan as its per-field memo; delete `plan_covers`, `plan_walk` and S2 steps 2-7; split A3-A6; the rounds so far are process-caused
Date: 2026-12-16

A fresh agent on the strongest model writes this when a converge item opens again after a decision.
It reads the whole history: the quest file, every review round, the journal, the rulings and their
design checks. The lead's next `campaign converge` cites this file's commit.

Read: the quest file with its Decisions and Lead entries, the three design rounds and the correctness round, the
journal, docs/design/indexing-pipeline.md, docs/mechanisms/indexing-pipeline.md and docs/perf/indexing-restructure.md
at Xapiand:7943cc6da, the schema code at that commit, `campaign status`, the quest's job records and logs, and the
branch log. The branch head is Xapiand:8cb22311f, a master merge on top. The worktree holds an uncommitted S2 step 2
(plan.cc +356/-144); I read its mechanism note and headers only to see where step 2 goes. No build and no job.

## 1. The blocking rows

The last rounds' blocking rows, one line per round, counted by cause:

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| design 1, Xapiand:326fc13bb (12-09), design text only | 0 | 0 | 6: D1-D5 in the text, D6 the second walk with no end state | 0 | 0 |
| design 2, Xapiand:91f4dd0d3 (12-09), design text only | 1: R1, a row of D3's new lifecycle table | 0 | 0 | 0 | 0 |
| correctness 1, Xapiand:50042cf22 (12-14), the code | 0 | 0 | 3: F1, F3, F4, one class (readers of the record's `_version` under D203 O1) | 2: F2 (the gate check built no tests), F5 (no mutant for 1b, 1c, 1g) | 0 blocking (F7's UBSan division, index.cc `seq % n_shards`, is master's) |
| design 3, Xapiand:7943cc6da (12-16), after the ruling | 1: G1, by the ruling's words "land phase 1" | the same row: D6's class, one walk | 0 | 0 | 0 |

The 13 blocking rows by the lead's causes:

| Cause | Rows | Count |
|---|---|---|
| Design text, before any code | D1, D2, D3, D4, D5, R1 | 6 |
| Scope, one class: one indexing walk on master | D6, G1 | 2 |
| Real code defects, one class: O1's readers of `_version` | F1, F3, F4 | 3 |
| Harness | F2 | 1 |
| Proof gap | F5 | 1 |
| Merge breaks | none as a review row (two evidence rounds, below) | 0 |
| A defect in the plan walk (bytes that differ from the general walk's) | none | 0 |

The three code defects came from D203 O1's schema side entering phase 1 without its files (handler.*); the O1 revert
(Xapiand:4584e4bdd) removed F1 and F4, and F3's fallback stays (Xapiand:4d5338ea7). The reviewer's differential
(261214-154911-091d47) agrees on all 151 documents, 137 of them through the plan walk.

The evidence rounds, which are what opened the item (the tool counted 9 before the ruling; I identify these by job):

| # | Head | What failed | Cause |
|---|---|---|---|
| 1 | Xapiand:e51139226 | gate check passed with zero tests (261214-153859-7ecf89) | harness (F2) |
| 2 | Xapiand:4713d8de9 | 12 jobs: index.cc:85 reads DatabaseHandler's private `endpoints` (261214-175911-69e21d) | introduced by F7's fix, queued unbuilt |
| 3 | Xapiand:664df4978 | mutant repeat-stored-key survived (261214-184357-5178fc) | proof gap: a mutant of an unreachable check, deleted at Xapiand:bc6275d62 |
| 4 | Xapiand:4a28d19ef | local jobs green; CI 49461200987 fails test_loop_yield.cc:742 under ASan and TSan | a ratio bound whose denominator this quest shrinks, restated at Xapiand:4ee9b4e56 |
| 5 | Xapiand:5b5bebe5f | identity and 4 mutants: `XAPIAND_IR_CORPORA` unset (261214-225153-020e35) | harness |
| 6 | Xapiand:5b5bebe5f | identity reads "plan walk 0": a mutant's binary in the shared slot (261214-235707-bc0570) | harness, fixed at Xapiand:6d985c867 |
| 7 | Xapiand:6d985c867 | identity finds no binary in a fresh slot (261215-015900-5ad124) | harness |
| 8 | Xapiand:6d985c867 | nothing (261215-040051-4e8892) | - |
| 9 | Xapiand:a1bb5ee6f | test_indexing_restructure.cc:195 does not build on cluster's DatabaseHandler (261216-135307-08dea7) | merge break |
| 10 | Xapiand:980d1c02e | test_indexing_restructure_shards.cc:43, the same break's second site (261216-150126-264ff8) | merge break |
| 11 | Xapiand:7943cc6da | suite fails test_loop_yield.cc:858 once (261216-151423-94da64); rerun passes (261216-173715-9e1817) | already on main, hunt row 15 |

Eleven rounds: 4 harness, 2 merge breaks, 1 fix that did not compile, 1 proof gap, 1 stale test bound, 1 flake on
main, 1 clean. None changed what the walk emits.

## 2. The invariant the current shape cannot hold

None in the code at Xapiand:7943cc6da: the loop is process-caused. The one row that repeats is the one-walk rule
itself (D6, then G1), and each ruling has moved it instead of ending it; the ruling of 2026-12-16 moves it once more,
to a step 7 whose end state the design does not hold.

How the row moved:

1. D6 (12-09) was ruled (a): the plan walk becomes the only walk, the old one "deleted at the end of phase 1 or 2".
   The break became a pending deletion.
2. The converge ruling (12-15) said "land phase 1" for what is S2 step 1: `Schema::index` picks per document
   (index.cc:114-120) and runs `plan_walk` or `index_fields` (index.cc:389-396), while the design says the old walk
   "is never kept beside the plan walk" (indexing-pipeline.md:166-167). That is G1. The ruling's scope was wrong, not
   the code.
3. The ruling of 12-16 ("lands only whole") moves the row to step 7.

Why step 7 does not end it:

- **The walk step 7 deletes is the only code that writes the schema from a document.** `add_field` runs at
  index.cc:481-510 and :562-567, `validate_required_data(get_mutable_properties(...))` at :661, :771, :872 and :913,
  `dispatch_write_properties` at :133. A round accepts the document that changes the schema with that same pass's
  output (handler.cc:3528, :3554). The design says a plan miss "updates the schema, rebuilds the plan and walks the
  document again" (indexing-pipeline.md:153-155) and names no code for it, while the plan is read-only by
  construction (plan.cc:177-181). After step 7 either a second traversal stays to infer the schema, or the plan walk
  writes it: two walks again, or today's walk under a new name.
- **Kinds 3-6 cannot be planned per snapshot.** Reserved keys and casts rewrite the specification per document as
  the walk descends (`dispatch_process_properties`, index.cc:139, :443, :532, :548); namespaces and uuid fields
  derive their names per document (`detect_dynamic`, walk.h:362; index.cc:430-445). "Plan node kinds" for them
  (indexing-pipeline.md:155-162) are the same helper calls moved from one loop to another. Both orders end at the same
  shape: one loop, a per-field memo, and those helpers. Steps 2-7 reach it by growing a second loop to full coverage
  and then deleting the first.
- **Each added kind is proved across two implementations by samples.** The general walk's stored object is emergent:
  inserts, then a collapse of `{_value: x}` and an erase of what stayed undefined, at index.cc:668-676, :689-697,
  :711-719 and :729-737. The plan walk packs it (plan.cc:257-290). Both corpora are flat (the plan walk takes 199,999
  of 200,000 and 49,999 of 50,000 documents at step 1, identity 261216-151345-2008c7), so steps 2-6 rest on 36 edge
  documents. This class already cost a round at step 1, where the accept set is only root plain scalars
  (plan.cc:45-58, :62-76, :226-243): F5, F6 and the surviving mutant 5178fc are all "an accept-set site with no
  killing input". The uncommitted step 2 already copies three of the general walk's erasure rules into a step list
  with skips. Every kind adds sites of that class.
- **Steps 2-7 buy nothing measured.** Step 1 covers both corpora, and what A2 still lacks on C-wiki is term
  generation (docs/perf/indexing-restructure.md:59-60). Meanwhile nothing lands: the branch is 85 commits ahead since
  12-09, memory-floor and format-freeze wait on it, and master's merges break its tests (rounds 9 and 10).

## 3. The design that ends it

The lead's position is right about what must not land: two walks, and step 1 as built is two (G1 stands). It is not
the path to one walk. Unify the other way, deletion first: **today's walk is the one walk, and the plan is its
per-field memo.** The existing walk already holds every invariant the second one has to re-derive: schema writes,
reserved keys, namespaces, and the stored object's shape.

Delete:

- `plan_covers` and `plan_walk` (plan.cc:206-290), the whole-document gate and the second traversal, with
  `PlannedField`, `planned_` (schema.h:586-593), `stored_differs` and the packer (plan.cc:79-93), and the `plan`
  branches of `Schema::index` (index.cc:114-123, :389-391 and the `!plan` guards between).
- S2's steps 2-7 and "today's walk deleted" from the design (indexing-pipeline.md:153-167, :366, :384-385).

Keep: `IndexPlan`, `FieldPlan` and `build_plan` (plan.cc:98-190), `index_item` taking its specification
(schema.h:756), `exact_unchanged`, steps 1e and 1g, the harness, the goldens, the arms script.

Change, in the one walk: `index_new_object` (index.cc:585) asks the plan before it copies the specification
(index.cc:600). When the parent's specification is the plan's, untouched by this document's reserved keys, and the
field has a `FieldPlan` and a plain scalar value, it stores through the walk's own `store_item` and emits under the
field's `emit` specifications. Anything else takes the code below it, unchanged. Eligibility is per field, so a
document with one array still gets the memo on its other fields, and there is no kind to port. The feed cache
(`FedSpecification`, walk.h:209-236) is then a second memo of the same thing; `FieldPlan` replaces it in the increment
that gives objects their nodes.

What it costs: step 1c (the stored object packed once) and part of 1b (the decision on raw keys) are whole-document
gains. From the step rows (docs/perf/indexing-restructure.md:22-23, :29), losing both entirely puts `Schema::index` at no
worse than 0.375 / (0.867 x 0.927) = 0.47 of the base on C-logs (0.375 today) and 0.705 / (0.954 x 0.903) = 0.82 on
C-wiki (0.705 today). That is a bound from rows, not a measurement; C-logs still meets A2's half inside it. Packing
once is not lost: it returns as the one walk's stored sink in phase 4, when `Schema::index` hands bytes on
(indexing-pipeline.md:168-170).

The tests that prove it:

- The identity test against the committed goldens, unchanged; its coverage assertion
  (tests/test_indexing_restructure.cc:387-388) counts memo hits per field instead of documents.
- Mutants `uncompleted`, `wrong-prefix` and `float-as-integer` stand. `uuid-stored-raw` and `date-stored-raw` go with
  the code they mutate. One new mutant for the fold's only new invariant, "a memo entry is used only under the
  specification it was built from": the memo used after a root reserved key changed the specification, failing an
  edge document that has one.
- The correctness reviewer's differential, base against the folded head
  (.scratch/xapiand/review-indexing-restructure-correctness/probe.cc, diff_walks.sh).
- One A/B on the existing bench, five rounds with its A/A: Xapiand:7943cc6da against the folded head.

The A/B decides, by the owner's own rule (make the unified shape cheaper first, then bring the gap with numbers).
Inside the band, or small with A2 still met on C-logs: the fold is phase 1 and lands. A considerable gap: the owner
chooses with those numbers between the fold anyway, a permanent whole-document path with its accept set frozen at root
plain scalars (D6's option (b)), and the rewrite.

If the lead keeps "whole" regardless, three things come first: the design names the code that writes the schema after
step 7; a differential test in the suite runs both walks over every document of the schema tests while both exist,
since after step 7 the goldens are the only oracle; and evidence is queued once, at step 7, or the item opens a third
time at the sixth step.

## 4. What lands now and what splits

Lands now, at the current code: nothing from src. Under the one-walk rule step 1 does not land as built, and the
branch's other fixes sit behind its commits. That includes the refusal of zero shards (Xapiand:674f87e58,
Xapiand:7aeae94c7), which fixes an undefined division master still has.

The next increment, and the only one this quest needs for phase 1: the fold on top of Xapiand:7943cc6da, with the
identity test, the three mutants and the new one, the differential, the A/B, and one design-lens re-check of the
ruling's code. The design's S2 "One walk" bullet and the phase table's row 1 are rewritten in the same commit, which
closes G1. The uncommitted step 2 stops before it is committed: its plan tree is what the later increment uses, and its
`plan_cover` step list is the second loop growing.

Splits:

- **A3, A4, A5 and A6** go to their phases' quest (`campaign converge --split`): one encode and allocations
  (document.*, data.*), the parallel turn (handler, pool, shard, now that cluster has landed), and the final table.
  They have no evidence, other file sets and other contributors; in this quest they hold the counter and the file set.
- **A2's C-wiki half** goes with phase 3: the design gives it to `intern`/`field_of` and analysis-bulk-append
  (indexing-pipeline.md:192-196). Phase 1 proves A2 on C-logs.
- **D203 O1's dump, export, Lua and patch sides (F1, F4) and O2** go with the quest that holds handler.*, as the
  lead already ruled in session 5.
- **Object and array nodes in the memo** are later increments of the one walk, each landable alone, taken when a
  corpus that has them shows the cost. Neither corpus does today.

## 5. Process causes

| Cause | Evidence | The change that stops it |
|---|---|---|
| The gate check built no tests and passed | 261214-153859-7ecf89 (F2) | Done by D215 (Xapiand:6f0ca08f3): `-DBUILD_TESTS=ON`, `--no-tests=error` |
| Evidence jobs needed an environment variable and a build some other job had left in the slot | 020e35 (no corpora), 5ad124 (no binary) | One self-contained command per evidence kind (`build && check`, the corpora path in the script or the quest's check), submitted as written every time |
| A mutant job stamped the slot the identity job then read | bc0570, "plan walk 0" | Fixed for this script (Xapiand:6d985c867); the class is every restore-by-copy mutant script: mutants never share a slot with a job that builds from it |
| A fix was queued as 12 evidence jobs before it had been compiled | 69e21d to bdcd25 at Xapiand:4713d8de9 | Build the touched targets under `quiet light` in the worktree, then queue once |
| The evidence budget counts harness reruns as rounds | 9 rounds, none a fix to the walk, opened the item on a quest with no open finding | For campaign-v3 to triage: a round whose only commits are under tests/*.sh or the check does not count; cost so far, two rulings, a design re-check and this review |
| The converge ruling named a unit the design defines otherwise | "land phase 1" for S2 step 1, against indexing-pipeline.md:166-167 and D6 (a); G1 | A ruling that lands something names the commit and the design's own unit, read against the phase table first |
| A master merge broke the quest's own test targets, found one site per evidence round | 08dea7, then 264ff8 | After a merge, build every target of the quest's test files locally before queuing; the root is a branch 85 commits and a week ahead, which the fold ends |
| An owner decision entered the quest without its files | D203 O1's schema side without handler.*: F1, F3, F4, the only code defects | A decision folded into a quest comes with its file set, or waits for it |
| A proof-gap finding asked for a mutant of code it called "likely" unreachable | F5's repeated key, then 5178fc survived | A proof-gap row names the input that kills the mutant, or it is a question, not a blocking row |
| A flake on main fails the suite at the head and stays listed as failed evidence | 94da64 (hunt row 15) beside its passing rerun 9e1817 | The lead waives it citing the hunt row, or the tool takes the rerun at the same code |
| The quest is five phases, three file sets and two other repositories under one counter | "0 of 6 criteria with evidence" after a week | The split in section 4 |

Not shown: the folded walk's CPU (section 3's figures are a bound from the step rows); the tool's exact count of
nine rounds (I map eleven by job). This session is a subagent with no title of its own.
