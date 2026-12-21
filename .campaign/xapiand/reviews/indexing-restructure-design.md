# indexing-restructure review: design

Commit: Xapiand:326fc13bb420ee1994d9d628364fd44d36b3f711
Verdict: CHANGES
Date: 2026-12-09

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The direction is right, and the E1-E9 trace matches the code. Six text fixes are needed before
phase 1 starts. The S2 eligibility rule as written sends every field down the slow path. The
design's own C-wiki numbers miss A2. S5 leaves the lifecycle of a pipelined proposal open. The JC
cap analysis names the wrong way past it. Phase 3 cannot deliver A4 with its file set. And the
permanent second walk beside today's needs the owner's call.

## Evidence I relied on

- Job 261209-044306-ed4241 (light, passed): the allocation sites behind the "Allocation ownership"
  tables and docs/perf/indexing-restructure.md. The counts (465 and 505 per document) match the
  profile's totals (466 and 505), so I accepted the per-site table.
- docs/perf/indexing-profile.md at Xapiand:dd7f6662e: the stage shares, cores used, per-thread
  occupancy and the shape table. I re-derived every CPU-s/1k figure in the design's stage table
  from it.

## What I checked myself

No probe jobs. Every finding below comes from the cited code at the branch's `src/` (master's), from
strata 7a4284c4cdb2 and prospect eef601dce702 (Xapiand's pins), from consensus at 1c52e44, and from
arithmetic over the profile.

- **Q1, the trace.** E1/E2 (search_views.cc:3089-3092), E4 (handler.cc:321-333 `finish_prepared`),
  E5 (shard.cc:98-115: `set_obj` with the default compress, so zstd per record in the turn), E6
  (shard.cc:650, :665), E7 (strata/document.cc:440), E8 (shard_group.cc:373-415: the restamp
  re-packs and re-compresses through `set_obj`), and E9 (strata/shard.cc:697 `fill`) all match.
  Schema::index runs in `pull_round`'s parallel chores, outside the turn (handler.cc:3356-3390).
  The turn holds `do_replace_term` and each batch's proposal, awaited to the apply verdict
  (shard.cc:1182-1300).
- **Q1, the numbers.** The stage rows reproduce the profile. The bold "Xapiand's layer" row
  mixes scopes (N3). The C-logs total of about 0.068 reproduces: the rows plus "Other" 0.004. The
  C-wiki rows sum to 0.148, not the stated 0.155, and the 0.007 gap is unexplained.
- **Q2.** strata's stored blocks: `segment_policy` gives the search layout 64 KiB zstd-3 blocks
  with no dictionary (strata reader.hh:606-612; writer.hh:397-398). The blocks are built in the
  segment build at commit, on JC, and again in merges. The feed cache (walk.h:226-235, :254)
  stores the specification before `complete_specification`. `restart_specification` resets
  `flags.complete` (walk.h:169, :197). So `index_item_value` completes every field of every
  document again (value.cc:78-79, types.cc:79-128), which is where the 6 and 4
  `get_partial_paths` calls per document come from.
- **Q3.** `take_turn` waits for `caught_up` whenever `unapplied_` is set (pool.cc:371-374).
  `caught_up` is `read_applied` (shard_group.cc:938-955), whose read index is the leader's
  `durable_.commit_index` at admission (consensus core.h:1210; driver.h:490-495). `commit()`
  joins and skips by `applied_` counts (shard.cc:455-480). `propose_entry`'s LogFull path runs a
  checkpoint and proposes again, and its pressure checkpoint runs "before the turn passes on"
  (shard_group.cc:890-930). On the cluster branch, `commit_blocking` schedules the group's commit
  when `modified` (quest/xapiand/cluster src/database/shard.cc:538).
- **Q4.** JC's share per 1,000 documents: today C-logs 0.011 apply + 0.007 commit, C-wiki 0.023 +
  0.029. Wall occupancy checks out against the profile's 41% and 54%.
- **Q5.** Every test file is picked up by CMake's `tests/test_*.cc` glob (CMakeLists.txt:1883), so
  the identity test needs no file outside the quest's set. The quest's file set already includes
  `src/multivalue/generate_terms.*` (master b836fe44e).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| D1 | yes | gap | **S2's eligibility rule excludes every field today.** The design sends to the slow path "fields whose `specification` is not complete" and has `FieldPlan` point to "the one the feed cache keeps". But the feed cache stores the specification before completion, and the walk resets `complete`. As written, the fast path never runs, and the plan has no completed specification (concrete type, slot, `partial_index_spcs`, accuracy prefixes) to point to. That specification is computed per document today, through `validate_required_data(get_mutable_properties(...))`, a schema-mutation path. | indexing-pipeline.md:108, :129-130; walk.h:169, :197, :226-235, :254; value.cc:78-79; types.cc:79-128; get_partial_paths 6/doc and 4/doc (indexing-restructure.md:39-41, :111-113) | Say that the plan builder completes each typed field once, read-only, and stores that specification. A field whose type the schema does not fix yet is the slow path's. The identity test reports the fast path's coverage per corpus and asserts it (for example, every document after the first schema round). A mutant that leaves `complete` unset must fail that assertion. |
| D2 | yes | gap | **The design's own C-wiki target misses A2.** A2 asks that Schema::index with its terms fall by at least half on both corpora. The table's C-wiki rows for mapping, copies and terms go from 0.076 to 0.042 CPU-s/1k, a 45% fall. As a share after phase 1 (total about 0.198), they go from 32.7% to about 21%, a 35% fall. C-logs passes (45.2% to about 19%). Term generation is C-wiki's largest stage (19.3%), and the design cuts it by only 20% and does not break it down (tokenizer, stemmer, `add_posting` interning, positions). | indexing-pipeline.md:47-49, :138-140; quest A2 | Break term generation down from the profile's samples. Either add the mechanism that halves C-wiki (a reused generator with its token stream, and interning into the thread's arena once per term), or state A2 as at risk on C-wiki for the lead to re-scope. Don't claim it. |
| D3 | yes | defect | **S5 leaves a pipelined proposal's lifecycle open, and two of its invariants are wrong as written.** (a) With several entries in flight, a refusal of entry k (LogFull, which checkpoints and proposes again; Busy; superseded; closed) can land k after k+1. A key repeated in one sub-run (`repeated_in_subrun`) then ends at its older document. (b) The design lets a commit join a flight "started after the request's writes were proposed". The code's join and skip compare `applied_`, and `modified` drives the catalog's scheduled commit. If either advances at proposal, a joined commit, or one that finds `!modified`, can miss writes not yet applied, and the RESTORE answer no longer implies its documents are covered. (c) The next holder's wait is `read_applied`, whose read index is the commit index at the call: an entry placed but not yet committed is not covered. (d) The wait is unconditional in `take_turn`. Every holder then waits for the previous holder's quorum sync and JC apply, so the turn and JC stay serial and the pipelining the cap model assumes does not happen. (e) The pressure checkpoint "before the turn passes on" has no stated place. | indexing-pipeline.md:194-215; shard.cc:455-480, :1286-1300; pool.cc:371-374; shard_group.cc:890-930, :938-955; consensus core.h:1210, :1931-1935; cluster branch shard.cc:538 | Add a lifecycle table for a slice's entries: placed, refused (each reason), retried, superseded, committed, applied, answered, and the turn passing on. Rules: a refusal fails or re-proposes every later entry of the slice, in order. `applied_` and `modified` advance at the verdict. The wait is on the placement index (`applied_at(placement.index)`), not a read index. Only holders that read the index wait (non-RESTORE writes, the `written_key` staleness check, a commit). Tests: a LogFull mid-slice with a repeated key (fails without the in-order rule), a concurrent commit flight while a slice is in flight (fails with counting at proposal), and the mutant already listed. |
| D4 | yes | gap | **The JC cap analysis names the wrong way past it, and the throughput model ignores the serial chain.** JC holds the apply and the commit's segment build. S6 trims the apply (C-logs 0.011 to 0.007, C-wiki 0.023 to 0.015) and leaves the segment build (0.007 and 0.029). O2 cuts the commit count and the merges, not the per-document segment build. So S6 and O2 buy JC about 15-25%, not a way past the cap. The model also turns CPU per document into throughput, but C-wiki uses 2.13 of 4 cores, and 16 clients are no faster than 4: the serial turn-and-JC chain bounds it. Phases 1 and 3 cut CPU in the parallel chores and should move C-wiki's docs/s little until S4/S5 shorten the turn. Each term is also hashed and interned three times (the prepare's `StrataDocument`, JC's decode, strata's inversion), where Lucene and Tantivy invert once. | indexing-pipeline.md:58-64, :235-238; profile "CPU or waiting" and "Per thread"; strata segment build at commit on JC (profile stage table) | State JC's CPU-s/1k after phases 1-4, after S6 and after O2, and the docs/s cap each implies. Measure the turn's occupancy directly (the profile's Next 3) with phase 1's baseline, and give each phase its expected docs/s. Name the strata mechanism that removes JC as the cap as a strata quest now, not "if JC still caps": the segment build off JC (freeze and swap the write buffer, as Lucene flushes beside indexing), and inversion off JC (entries carry the inverted form, or per-thread write buffers ordered by log position, Lucene's DWPT). |
| D5 | yes | gap | **Phase 3 cannot deliver A4 with its file set.** S4's turn side (E5 and E6 gone, the turn appending encoded bytes, `finalise_write`, `stage_blobs`, `restore_slice`) is in src/database/shard.cc and handler.cc (`finish_prepared`, the prepare chores). Those are cluster's files, not in phase 3's list. | indexing-pipeline.md:179-182, :278-279; shard.cc:98-115, :650-700, :1182-1300; handler.cc:321-333 | Phase 3 gets the `StrataDocument` thread arena and the single serialized buffer (part of A3). Move A4 and S4's turn side to phase 4, or list cluster's files with the start condition. |
| D6 | yes | gap | **S2 keeps a second indexing walk beside today's, with no end state.** The fast path covers what the plan proves, and today's walk stays for reserved keys, casts, namespaces, partial paths, foreign, geo, scripts and dynamic fields. Two walks must then produce identical bytes for every future schema change. That is the "new one outside, old one inside" shape the owner's one-mechanism rule refuses, unless numbers justify it. | indexing-pipeline.md:119-131 | Owner's call, with options. (a) The plan walk becomes the only walk. A plan miss (new field) updates the schema, rebuilds the plan and walks again, as rounds do today (handler.cc:3398-3444). Each slow-path feature becomes a plan node kind in named steps, each under the identity test, and the old walk is deleted. (b) Keep both, as a recorded owner decision with before and after numbers and the identity test kept in the suite forever. Recommend (a), with phase 1 as its first step. |
| N1 | no | gap | S3 moves the record's compression onto JC, the stated cap. Today's block codec runs over already compressed records. After S3 it compresses raw MsgPack at zstd-3 in the segment build on JC, and again in merges. The "0 / 0 (plus strata's block codec)" row leaves that out of JC's budget. strata's stored blocks use no dictionary (reader.hh:606-612). Log and replication bytes per document also grow, most on C-wiki. A codec over each log entry (one batch of documents) would recover that at one compression per entry. | indexing-pipeline.md:50, :146-147, :152-157 | Count the block codec in JC's row, correct "and a dictionary", and measure log bytes per document beside index bytes (A6 already lists them). |
| N2 | no | gap | S4 encodes the version before the turn. A RESTORE over existing documents then lands at a version other than the predicted one every time, so JC restamps every such write (shard_group.cc:385-413: `Data` parse, `set_obj`, zstd). Today the in-turn prepare predicts it exactly. S4's gain therefore depends on O1 (a), or on (b)'s splice, and S6's entry views need a version override. | indexing-pipeline.md:179-182, :226-233, :310-313 | State that dependency in S4 and O1, and measure a re-RESTORE of the same corpus. |
| N3 | no | nit | The bold "Xapiand's layer" row's current figures (71.6%, 0.107) exclude HTTP, like the profile's, but its targets (~0.039 and ~0.079) include HTTP (0.010 and 0.022). The C-wiki total of about 0.155 is 0.007 above the rows' 0.148. | indexing-pipeline.md:54, :58 | Label one scope, and explain the 0.007. |
| N4 | no | gap | Outside this quest, not run: an `ack=none` write's next holder waits through `read_applied`, whose read index is the commit index (consensus core.h:1210). So an entry placed but not yet committed is not covered, and pool.h:242's "whoever takes the turn next waits until the group applied it" may not hold. | pool.cc:371-374; shard_group.cc:938-955 | A hunt item for the lead: a deterministic test that delays the commit after placement. |
| N5 | no | nit | Under O1 (a), the internal readers of `_version` fall back to `DB_SLOT_VERSION` (schemas_lru.cc:135-147, index_resolver_lru.cc:328-340), so they hold. The list of visible changes should also name dump and export output (key order). | indexing-pipeline.md:310-313 | One line in O1. |

## Answers to the lead's questions

- **Q1.** The trace matches the code. The stage costs are read correctly, apart from N3. The
  C-logs CPU estimate (about 0.068) is credible if D1 is fixed. Without that fix it is zero.
  C-wiki's about 0.155 is plausible as CPU. The throughput the design draws from these figures is
  optimistic: C-wiki is bound by the serial chain, not by CPU (D4).
- **Q2.** S1 and S3 are the right mechanisms. S3 is a format cost and a JC cost, not a read-path
  cost: a read decodes one block instead of a block and a record (N1). S2 needs D1 and an end
  state (D6). S4 and S5 need D5 and D3. S6 is right but small. The bigger lever Lucene and Tantivy
  use is inverting once, off the serial path (D4).
- **Q3.** Order, durability and the commit row hold only with D3's rules. As written, the join
  condition and the next holder's wait are not sufficient, and a refusal mid-slice can reorder
  writes.
- **Q4.** Yes, JC caps, but S6 and O2 are not the way past it: together they cut JC by about
  15-25%. The serial JC, which applies, inverts and builds segments for a whole group, is the
  architectural issue. Design the segment build and the inversion off it (D4).
- **Q5.** Phase 1 can land alone in schema files with its identity test once D1 is fixed. Phase 3
  as listed cannot prove A4 (D5). Phases 4 and 5 are correctly gated.

## Not run

- No probe jobs. Every finding is from code and arithmetic at the cited lines.
- I did not check the cluster branch's handler, pool or shard beyond `commit_blocking`. S5 must be
  re-read against cluster as it lands.
- I did not measure the fast path's coverage per corpus (D1) or the turn's occupancy (D4).
- I did not read the Lucene and Tantivy citations at their commits. I relied on their known
  mechanisms.
- I did not review the Kronuz/msgpack and strata quests (S1's library side, S6).

## Re-check

Commit: Xapiand:91f4dd0d3
Verdict: CHANGES
Date: 2026-12-09

A scoped re-check of D1-D5 against docs/design/indexing-pipeline.md at Xapiand:91f4dd0d3. D6 was
ruled (a) by the lead, and D4's way past JC went to the new quest strata-parallel-ingest
(Xapiand:b666577e9). A2 on master is now CPU per document, with phase 3 and analysis-bulk-append
in its proof. D1, D2, D4 and D5 are closed. D3 is closed except one row of its new lifecycle table,
which breaks the order invariant the design states.

What I checked:

- **D1, closed** (indexing-pipeline.md:131-136, :153-156, :389-391, :395). Each `FieldPlan`
  completes its own specification once, read-only, never through `get_mutable_properties`. A
  field whose type the schema does not fix yet is a plan miss. The identity test asserts per-corpus
  coverage after the first schema round, and a mutant leaves `complete` unset. Reachable as
  written.
- **D2, closed** (:174-197, :50). S2t breaks term generation down. A spot-check over the profile's
  own samples, with script
  `.scratch/xapiand/review-indexing-restructure-design/s2t_check.py`, puts C-wiki's
  `word_scanner::word` at 35% of `GenerateTerms` inclusive samples (the design says 38%) and
  C-logs' at 7% (the design says 5%). Its `intern` and `field_of` counts also take in JC's decode,
  so they bound the design's figures from above rather than check them. The arithmetic holds:
  phase 1 alone takes C-wiki's mapping, copies and terms from 0.076 to 0.047 CPU-s/1k (-38%), and
  phase 3 plus analysis-bulk-append take them to 0.036 (-53%). That meets A2 as re-scoped.
- **D4, closed** (:65-87, :56-60, :326-327, :370). The serial chain is the in-turn prepare, the
  apply and the segment build: today 0.032 / 0.079 CPU-s/1k, 72% / 73% busy, which matches the
  profile. Phase 4's JC chain is 0.021 / 0.060 with the block codec. Each docs/s row is at or
  below the smaller of its CPU bound and its chain bound (phase 4: C-logs 45.8k and 47.6k against
  ~38k; C-wiki 24k and 16.7k against ~13k). S6 is stated as not the way past JC, and the phase
  table defers A6's 2x to strata-parallel-ingest.
- **D5, closed** (:229-247, :367-368). Phase 3 carries S4's non-turn half (part of A3). Phase 4
  carries A4 and the turn half (`prepare_plain`, `finish_prepared`, `finalise_write`,
  `stage_blobs`, `restore_slice`), with pool.* added to its files.
- **D3** (:256-313). Placement stays in order and only the wait is pipelined. The LogFull retry
  stays in the turn. Busy or closed fails the entry and every later one. `applied_` and `modified`
  advance at the verdict. The wait is conditional and on `applied_at(placed_)`, not
  `read_applied`. The commit rule and the five tests are there. The two strata needs are feasible:
  `propose` already takes a `placed` callback, and `read_applied` is built on `applied_at` (strata
  group.hh:298-317). One row is still wrong (R1).

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| R1 | yes | defect | **A superseded entry proposed again later can reorder a request's writes.** The "placed, superseded or lost" row lets those entries be "proposed again in order in the shard's next turn". Its verdict arrives after the turn has passed on, and by then the same request's next slice on that shard may already be placed, or applied. Proposing the lost entries again lands them after it, so a key repeated across the two slices ends at its older document. That breaks :299-300 ("a slice's entries in slice order, including after refusals and losses"). The row's premise, "every later entry is lost too", also fails for entries placed in a new term after the turn passed on. Today a superseded batch is failed, never proposed again (shard.cc:1300-1309). | indexing-pipeline.md:275, :299-300 | Superseded or lost entries fail (retriable), in order, as today: drop "proposed again". Or, if proposing again is wanted, a request places its next slice on a shard only after the previous slice's verdicts. Test: a seam that supersedes slice k after slice k+1 is placed, with a key repeated across them; it fails if the lost entries are proposed again. |
| R2 | no | nit | The commit rule compares `placed_`, a log index, with `applied_`, a count of writes. | :289-292 | Compare `placed_` with the group's applied index, the one `applied_at` waits on. |
| R3 | no | nit | Text predates the re-scoped A2. The design still asks the lead to re-scope A2 and marks C-wiki as at risk, and phase 3's row proves only "part of A3". Phase 2 is the library quests in the table, while S2's steps 3-7 "finish in phase 1 or 2". | :195-197, :365, :367, :166-167 | Phase 3 proves A2 on C-wiki with analysis-bulk-append. Say "phase 1" or name the step's own phase. |

Not run: no jobs. The S2t check is a read-only script over the profile's sample files. I did not
re-review D6's seven steps beyond their phasing, or strata-parallel-ingest itself.

## Re-check after the converge ruling

Commit: Xapiand:7943cc6da
Verdict: CHANGES
Date: 2026-12-16

D3 is closed: the lifecycle row now fails a superseded or lost entry and every later one, in order, and never
proposes them again. Phase 1's code touches no part of S5. The code since the ruling is harness fixes, review fixes
and signature-only merge fixes, with no mechanism the design did not cover. One gap is left, and it is a
statement, not code. What lands is S2 step 1 (root scalar fields), with today's walk kept beside the plan walk. The
design says phase 1 is all seven steps and that today's walk is never kept beside the plan walk. The lead's
question assumes the plan walk is the only implementation. It is not, yet.

Evidence I relied on (not rerun): identity 261216-151345-2008c7 at 7943cc6da, which passes 19 checks with plan
coverage of 199,999 of 200,000 C-logs and 49,999 of 50,000 C-wiki documents; gate 261216-151159-bb1cd4 and suite
261216-173715-9e1817, both 239 of 239; shards 261216-151415-62bb85 (4 checks). No probe jobs and no build.

- **Q1, D3 closed.** docs/design/indexing-pipeline.md:274 makes a superseded or lost entry fail, with every later
  entry of the slice, in order. It is never proposed again. :312-313 adds the seam test that fails if lost entries
  are proposed again. :289-292 compares `placed_` with the group's applied log index (R2). The phase-1 code
  follows the rule because it never touches it: `git diff cb28fc6cc 7943cc6da` (merged master to head) changes
  only schema.h, schema/{index,plan,value}.cc, plan.h, walk.h, index_resolver_lru.*, serialize_exact.* and tests.
  There is no change in shard.*, pool.*, handler.* or shard_group.*. Today's batch loop still fails a failed batch
  and proposes nothing again (shard.cc:1455-1481).
- **Q2, the ruling holds for the rounds it names, but not for the range named.** 91f4dd0d3 is older than every
  phase-1 code commit, so 91f4dd0d3..7943cc6da holds the whole of S2 step 1. That is the harness (6d4c2c989) and
  steps 1, 1b, 1c, 1e and 1g (1d and 1f reverted). I read that code against S2. `IndexPlan` sits in the root's
  data slot beside the feed cache (`SchemaCache` kind tag; plan.h:50, walk.h:209-231, design :127-130). Each field
  is completed once, read-only, and a completion that writes leaves no plan (plan.cc:113-190). The document is
  taken whole or not at all, decided on its raw keys (plan.cc:206-250). The emitters are shared: `index_item`
  takes the specification (schema.h:756). The stored bytes are packed once and unpacked into the returned
  `MsgPack` (plan.cc:257-290, design :164-166). All of this is in the design. The src commits after the
  correctness review (50042cf22) are its fixes: the O1 revert 4584e4bdd (F1), 4d5338ea7 `settings_version` (F3,
  named at design :410), 580e32888 and b330e51ee (F5), 80ad1b4de and bc6275d62 (F6 and the unreachable check), and
  674f87e58 and 7aeae94c7 (zero shards refused, index.cc:152-159, an error path rather than a mechanism). After
  the merge, 39501fed1 and b758a1931 change one line each, the test handlers' `cluster::unrequested`. The merge's
  only edits to quest files are cluster's: `db_handler.bound()` at index.cc:182 and :246, and `unrequested` in
  index_resolver_lru.cc. 6d985c867 is the mutant script's mtime touch.
- **Q3, nothing from phases 2-4 slipped in, but this is not all of phase 1.** No data.*, document.*, shard*,
  handler*, pool* or search_views.cc change, and O1's record change is reverted. Phase 1 as built is step 1
  restricted to root fields: design :157 says "typed scalar fields at any depth", and plan.cc:135 walks only the
  root. Today's walk is unchanged, and it takes every document the plan does not cover (index.cc:113-140, :389-396). That
  matches the mechanism note (docs/mechanisms/indexing-pipeline.md:3-4, "steps 2-7 move those kinds into the plan
  and delete it"). It does not match the design (:166-167, "All seven steps are phase 1, which ends with today's
  walk deleted; it is never kept beside the plan walk", and :366's phase row). It also does not match the quest's
  D6 (a) ruling ("deleted at the end of phase 1 or 2, never kept beside it") if this landing counts as phase 1.

| ID | Blocking | Kind | file:line | Finding | Probe |
|---|---|---|---|---|---|
| G1 | yes | gap | docs/design/indexing-pipeline.md:166-167, :366, :3-4; quest line 33 | **What lands is called phase 1, but it is S2 step 1 with two walks on master.** The design says phase 1 ends with today's walk deleted and that the walk is never kept beside the plan walk. The ruling says "land phase 1". The code keeps both walks (index.cc:113-140, :389-396, plan.cc:135 root-only). The staged migration is the design's own plan (:154-167, both walks under the identity test until step 7), and step 1 already covers 99.999% of both corpora. So landing it is sound, but the record must say what it is, or A2's acceptance records a one-walk state that does not exist. Fix: (a), recommended, make the phase table and status line say that phase 1 lands in two parts. 1a is step 1, root scalars, landing now with both walks and the identity test kept in the suite. 1b is steps 2-7 ending in the deletion, still in this quest, and the quest does not close before it. The lead's acceptance or landing note names 1a. (b) Hold the landing until step 7. This is the owner's call under the one-mechanism rule. | read: plan.cc:135, index.cc:113-140, :389-396 at 7943cc6da; identity 261216-151345-2008c7 coverage lines |
| N1 | no | nit | indexing-pipeline.md:274 | "as today (shard.cc:1300-1309)" is stale after the master merge: the batch loop is at shard.cc:1455-1481. | read |
| N2 | no | gap | jobs 261216-151423-94da64, 261216-154547-6fe7f8 | Suite 94da64 at this head failed only test_loop_yield.cc:858, `test_new_numeric_ids_match_their_serial_model`: object 39 got `_id` 140 where the serial run got 142. The same failure, same object and ids, occurred in deferred-red-cluster's 6fe7f8 at 2a926c92a. That commit has the same test_loop_yield.cc, doc_indexer.cc and schema/ as the merged master, so this quest's code was absent. It is pre-existing hunt row 15 (hunt.md:15), already updated with both jobs. The plan walk does not touch new-id placement. The rerun 173715 passed. | job logs |
| N3 | no | nit | src/index_resolver_lru.cc:274-297, :341 | `settings_version` is O1 groundwork that lands with phase 1 while O1 is split out. It is harmless: the record's `_version` is read first. It adds one slot read per `load_settings` and refuses a record that has neither version. Keep it, but name it in 1a's note. | read |

Not run: no probes and no build. I did not re-review the phase-1 code's correctness (the correctness lens's job)
or the A2 measurements. I did not review steps 2-7 or phases 3-4.

## Re-check after the architecture ruling

Commit: Xapiand:e9dc044d7
Verdict: CHANGES
Date: 2026-12-16

The fold holds the ruling. There is one walk: the memo is a step of `index_new_object`, and only the walk writes the
schema. The memo's validity condition is the right invariant and adds no staleness path of its own. G1 is closed.
One gap blocks: the ruling named a mutant for the memo's validity condition, the fold's only new invariant, and
there is none. No edge document exercises that condition.

## Evidence I relied on

- Identity 261216-215354-ff06c0, run at Xapiand:11fdece9d. Its src is the same as e9dc044d7's: `git diff ce3e13430
  e9dc044d7` changes only docs/perf. It passed 19 checks. Logs: 200,000 documents, memo fields 1,399,993, "general
  walk with no change 0". Wiki: 50,000 documents, memo fields 249,995, again 0. Edges: 66 documents, 12 taken whole
  by the memo.
- The rest of that round was still running when I read it (memo-stored-raw 83d155, loop-serial 602516, keys d59387,
  suite 348bf5). Correctness and performance are the other jobs' to settle, not this lens's.

## What I checked myself

Reading only. No build and no probe job: no claim below depends on one, and the load was 55 on 16 CPUs. I read
`git show ce3e13430` and the schema code at e9dc044d7: index.cc, plan.cc and plan.h, value.cc, types.cc, walk.h,
dispatch.h. I also read the MsgPack data slot (.deps/msgpack-src/msgpack.h:594-600, :854-858, :3470-3482), the
mutant script, the edge fixture, and both docs.

- **Q1, one walk.** `index_memo` runs only inside `index_new_object` (index.cc:589). Its only callers are the
  walk's own `index_fields` and `index_inner_object` (index.cc:847, :888), reached only from `Schema::index`
  (index.cc:383). `plan_covers`, `plan_walk`, `PlannedField`, `planned_`, `stored_differs` and the packer are gone:
  `git grep` finds none in src.
- **Q1, the plan reads only the schema.** `build_plan` walks the snapshot's root properties, never a document, once
  per snapshot. It runs only while `!mut_schema` (index.cc:133). A completion that writes leaves no plan entries
  and no mutable schema (plan.cc:158-161).
- **Q1, the memo is a cache, not a second source of truth.** A `FieldPlan` comes from the walk's own functions:
  `feed_subproperties` through the feed cache (plan.cc:129), `update_prefixes`, and `complete_specification`
  (plan.cc:136). For a concrete type, completion does not depend on the value (types.cc:83-127). The memo emits
  through the shared `index_item` (plan.cc:199) and stores through the shared `stored_value` (plan.cc:195).
  `memo_->spc_id` caches `get_data_id()` on the same snapshot (index.cc:141), and is used only while no schema is
  written.
- **Q2, the invariant.** A field's decision depends on four things, and each has a guard:
  1. The snapshot. `parent_properties` must be the snapshot's root and no schema written (plan.cc:178). The plan
     lives in the root's data slot. MsgPack's copy constructor builds a new `Body` whose `_data` starts empty, so
     a schema copy (schema.h:602) carries no plan and no feed cache: each new snapshot builds its own.
  2. The root's specification. No root key may be consumed by the dispatch (`fields.size() == object.size()`,
     index.cc:133). A reserved key the concrete dispatch does not consume becomes a field. It then misses the memo
     and the walk refuses it (index.cc:514-515), unless it is `_id` or `_version`, which have plan entries.
  3. The field's name.
  4. The value's kind (`plain_scalar`).

  Siblings restore the root's specification after each field (index.cc:620, :633). The ignored and `recurse`
  checks read the live specification before the memo (index.cc:582).
- **Q2, what can change a specification mid-document.**
  - Nested reserved keys act inside a non-root field's walk, which restores the specification afterwards. A schema
    write they make sets `mut_schema`, which turns the memo off for the fields after it.
  - The id switch's schema writes make the mutable root the walk's root (index.cc:165, :296). The pointer guard
    then fails as well.
  - A dynamic or untyped field has no `FieldPlan`. `plannable` excludes namespace, partial-path, uuid-field,
    foreign and script fields (plan.cc:41-56).
  - Arrays and maps are not plain scalars.
  - `memo_` stays set across the `co_await`s from index.cc:136 to :384. `specification` already crosses the same
    suspensions, and `Schema::index` is the walk's only entry, so the memo adds no new exposure.

  The condition is exactly the one ruled for F-FC (a), "the parent's specification is the snapshot's own", so the
  two quests agree.
- **Q3, the docs.** The design's S2 "One walk" bullet (docs/design/indexing-pipeline.md:148-158), the phase table's
  row 1 (:359) and the proof section describe the fold as built, in present tense. The mechanism note matches the
  code line by line: memo-on conditions, check order, store and null handling, lifecycle. G1 is closed by :148-158
  and :359. H5 and H6 are leftover text.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| H1 | yes | gap | this branch | **The memo's validity condition has no fails-without test.** The ruling asked for one: "the memo used after a root reserved key changed the specification, failing an edge document that has one". The mutants are `uncompleted`, `wrong-prefix`, `memo-stored-raw` and `float-as-integer`. No edge document has a root key the walk processes: the only root reserved key in the fixture is doc 25's `_op_type`. By reading, the condition may not be observable today. `build_plan` feeds every planned root field, which stores the clean specification in that field's feed cache (plan.cc:129, walk.h:256). The walk replays the cache whole, whatever the document's root keys (walk.h:229-235, F-FC). So memo-on and memo-off would then give the same bytes. | tests/test_indexing_restructure_mutants.sh:13-30; tests/test_indexing_restructure_edges.inc; index.cc:133; plan.cc:178 | Add mutant `memo-under-root-key` (index.cc:133 without `fields.size() == object.size()`) and an edge document with a root `_store: false` or `_index: "none"` over typed root fields, then run the mutant once. If the identity test kills it, it joins the list. If it survives, that job root-causes it to F-FC, and the mutant moves into feed-cache-root-keys' A1, whose document then kills it. | memo used only under the specification it was built from | fold (ce3e13430) |
| H2 | no | gap | this branch | **Building the plan widens F-FC's reach; the memo itself adds nothing.** Plan building pre-feeds every planned root field (plan.cc:129 into walk.h:256). After that, a later document's root reserved key never applies to a planned root field of that snapshot. Base applied it to the fields its cache had not yet seen. Both behaviors are wrong, and F-FC (a) fixes both. feed-cache-root-keys' A1 ("after documents that cached name and age ... either order") covers it if its fields are typed root fields. Present since S2 step 1. | plan.cc:129; walk.h:229-256 | None here. Tell the F-FC contributor that a built plan pre-feeds the cache. | F-FC | "" |
| H3 | no | nit | this branch | **Dead plan code.** `FieldPlan::spc` is written and never read. schema.h no longer uses its `struct FieldPlan;` forward declaration. | plan.h:40, plan.cc:153; schema.h:550 | Delete both. | one walk, no dead plan code | fold (ce3e13430) |
| H4 | no | nit | this branch | **The memo's producer and consumer copy small parts of the walk's leaf step.** `index_memo` copies the insert with its duplicate check, `stored_value`, and the null case (plan.cc:191-199, against index.cc:524-529, value.cc:678-695 and index.cc:646-670). `build_plan` copies the emission loop over partial specifications (plan.cc:142-151, against value.cc:83-96). These are not a second traversal, and the identity edges (nulls, dates, uuids) and the `wrong-prefix` and `memo-stored-raw` mutants hold them equal. | as cited | When `FieldPlan` replaces the feed cache, have `index_item_value` iterate the same emission list, so the loop exists once. | one implementation per mechanism | "" |
| H5 | no | nit | this branch | **The design's S2 still describes the target plan as if built.** The `IndexPlan` bullet (:128-141) describes a tree with child tables, prefixes and emitters, but the built plan is flat and root-only. The table row "Schema mapping and data object" (:49) gives "stored bytes packed once" to S2, while S2's own bullet (:159-162) moves packing to phase 4 (S3). | docs/design/indexing-pipeline.md:49, :128-141, :159-162 | In the `IndexPlan` bullet, name what phase 1 builds (completed specification, emission specifications, type, store) and what later increments add. Move "packed once" in :49 to S3. | docs match code | "" |
| H6 | no | nit | this branch | The test harness keeps code for the deleted plan walk: `HasPlanWalk`, `planned_docs`, and the "general walk" wording. It exists for the A/B arm at 7943cc6da. | tests/test_indexing_restructure.cc:111-131, :245, :256, :398-404 | Delete it once the owner decides on the A/B. | one walk, no dead plan code | "" |

Not run: no build and no probes. The mutant H1 asks for is unrun, so whether F-FC masks the condition today is my
reading, not a result. I did not review the fold's correctness beyond the design questions, the A/B numbers or the
owner's decision on the C-logs gap (docs/perf/indexing-restructure.md), phases 3-4, or the correctness lens's open
CHANGES. This session is a subagent with no title of its own.

## Re-check at 0b8a45b5e

Commit: Xapiand:0b8a45b5e
Verdict: CHANGES
Date: 2026-12-17

The code holds the ruling, and e1 and e2 are sound by reading: one walk, one schema writer, no plan-walk path
left in src. H1's move to feed-cache-root-keys is acceptable for the memo itself. One gap blocks: CI is red at this
head's code on all three Linux rows, on an identity check of a document the memo takes whole. Nothing in the
journal attributes it. I missed the same red at e9dc044d7 in the last re-check.

### Evidence I relied on

- Identity 261217-005916-76ca72, mutant memo-stored-raw 261217-005930-6ded37 (killed, FAIL :443), build-test
  261217-005935-ade0dc, and memo-under-root-key 261217-005924-60e61d (survived), all at Xapiand:38db7142f. `git
  diff 38db7142f 0b8a45b5e` touches only the journal, so they stand for this head on macOS. I did not reread the
  A/B rows; they are the performance lens's.
- CI run 50015689754 at Xapiand:c6269b088, whose src is the head's. "Build + unit + smoke", "Unit tests under
  ASan + UBSan" and "Unit tests under TSan" all fail test_indexing_restructure the same way: `edges: chunk 58
  differs: golden '59 78fc92e05cc95f22 f23fc8321d3803ec 20ba9ddc096d8af0', now '59 78193ec9080187ac
  eda16c7e9c577e57 20ba9ddc096d8af0'` (test_indexing_restructure.cc:443). Run 49992631350 at e9dc044d7 fails
  the same way. The log is saved at .scratch/xapiand/indexing-review/ci-50015689754.log.

### What I checked myself

Reading only. I ran no build and no probe: the open question needs Linux, and there is none here outside
Detent's VMs.

- **Q1, the ruling.** `git grep` finds no `plan_walk`, `plan_covers`, `PlannedField`, `planned_` or
  `stored_value` in src. The memo still runs only inside `index_new_object`. e2 adds no schema writer.
  `root_spc` is a copy that `build_plan` takes after a read-only root feed (plan.cc:108-116). `build_plan` still
  drops any `mut_schema` that a completion creates (plan.cc:159-162). The feed functions write only
  `specification` (feed.cc:74-88 and the `feed_*` bodies).
- **Q2, e1's lifetimes.** `stored_form` returns an owned `std::string`, or nothing. `emplace` and `push_back`
  build the stored entry with `msgpack::object(val, zone)`, and for a `MsgPack` that deep-copies into the data
  object's own zone (msgpack.h:1717, :3548-3553). No stored value refers to the document or to the temporary.
  For a non-string uuid, `stored_form` returns nothing, which keeps the value as given. That is what the old
  `normalize_uuid(const MsgPack&)` did (utils.cc:151-157 at e9dc044d7). The null case and the `store_item`
  branches keep the old order and forms.
- **Q2, e2's shared nil.** `Fields` holds `const MsgPack*` (schema.h:571). Nothing in schema/ casts the pointer
  to non-const. The state a `MsgPack` changes behind `const` is atomic (`_data`, `_flags`, `_lock`,
  msgpack.h:598-601), and a nil has nothing to fill. Shared snapshots already rely on concurrent const reads, so
  one static nil adds no new exposure.
- **Q2, e2's root specification.** `plan->root_spc` and the per-document feed it replaces run the same code on
  the same input. Both start from `default_spc` with `DB_SLOT_ROOT` and feed `*schema`, which is
  `get_newest_properties()` whenever `!mut_schema` (schema.h:610-612, index.cc:129-136). Documents that write
  the schema start from that equal specification and write as before. The 25 schema changes in the edges pass
  on macOS.
- **Q2, a schema that changes mid-batch.** A plan belongs to one snapshot: it lives in that root's data slot
  (plan.cc:92-101), and a schema copy gets a fresh slot. A `Schema` never swaps its snapshot. A round builds
  `own` over `round.snapshot` (handler.cc:3512), and `prepare` gets a new `Schema` on every retry
  (handler.cc:487-489). After a document writes, `mut_schema` takes the feed branch (index.cc:133-136), and the
  round's chore stops at that object (handler.cc:3527-3531). A document that throws after writing resets
  `mut_schema` (index.cc:406), so the next one returns to the same snapshot's plan. No path reuses a
  `root_spc` across snapshots.
- **Q3, H1's move.** The memo applies no root key, ever. It is turned on only when every root key became a field
  (index.cc:139), and `index_memo` returns false without `memo_` (plan.cc:179). A document with a processed
  root key takes master's walk with master's feed cache (walk.h:226-256). So the memo cannot apply a root key to
  a cached field in a way master does not already, and the surviving mutant is F-FC's to kill. The plan build is
  a separate matter (H2 below).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| J1 | yes | gap | this branch | **Identity fails on Linux at edge 59 (`"g": "CIRCLE(10 20, 1000)"`), a document the memo takes whole** (planned documents "... 53 59 66" in both the CI log and 76ca72). The stored-data hash agrees and the term and value hashes differ. The golden line was recorded at the base on macOS (Xapiand:7fa946076). Nothing shows what the base gives on Linux, so two causes remain open. (a) The geo covering is platform-dependent, so the golden is macOS-only. That is likely: the point at edge 58 agrees, and only the circle's trixel covering differs. (b) The memo diverges from the walk on Linux only. The journal does not mention the red. | CI runs 50015689754 (c6269b088) and 49992631350 (e9dc044d7): all three Linux rows; tests/test_indexing_restructure.cc:443; tests/test_indexing_restructure_edges.golden.inc:62 | Attribute it on Linux. Record the base's edges with the head harness in a CI row, or run the head on Linux with the memo forced off. If the base gives 78193ec9..., the golden is platform-bound: make the geo edges platform-neutral, or keep a per-platform line for them, and say so in the journal. If it gives 78fc92e0..., the memo diverges on Linux. That is a correctness finding with a fails-without test on the Linux row. Either way, CI must be green before acceptance. | identity goldens hold on every CI platform | fold era (golden 7fa946076) |
| H1 | no | gap | this branch | **Moved.** Edge 68 and mutant memo-under-root-key are committed (9b198ca5a). The mutant survives, as predicted, by F-FC (60e61d). The memo-side condition holds by index.cc:139 and plan.cc:179 (Q3 above). The mutant belongs to feed-cache-root-keys' A1, and its kill is that quest's. | 60e61d; index.cc:139; plan.cc:179 | None here. | memo used only under the specification it was built from | fold (ce3e13430) |
| H2 | no | gap | this branch | **Still open, and e2 widens it.** `get_plan()` now runs before `dispatch_process_properties` for every document on an unwritten schema (index.cc:129-131), not only for documents with no root key. So a snapshot's every candidate root field is pre-fed from the clean `root_spc` (plan.cc:126-129, walk.h:256) before its first document. That includes fields the plan does not take. A root reserved key such as `_store: false` then never reaches an existing root field, not even on a fresh snapshot's first document. Master applies it on a field's first touch in a snapshot and caches the poisoned specification for later documents (F-FC). Both are wrong. F-FC (a) fixes both, because it skips the cache whenever the parent's specification is not the snapshot's own. Edge 68 avoids the case on purpose (name and age were fed before it), so no golden shows the difference. | index.cc:129-139; plan.cc:126-129; walk.h:226-256 | None here. Tell feed-cache-root-keys to add a case to its A1: the first document after a schema change carries the root key over an existing typed root field. Name the exception in this quest's identity claim until F-FC lands. | F-FC | "" |
| H3 | no | nit | this branch | Closed: `FieldPlan::spc` and the stale declaration are deleted (5d6b0355d). | plan.h:37-42; schema.h:550 | | one walk, no dead plan code | "" |
| H4 | no | nit | this branch | Open. The memo still has its own copy of the leaf's insert with its duplicate check (plan.cc:191-196, against `store_item` value.cc:680-707 and index.cc:524-529). e1 changed both copies the same way. | as cited | As before: one emission list and one store step when `FieldPlan` replaces the feed cache. | one implementation per mechanism | "" |
| H5 | no | nit | this branch | Closed (151c18f01). The `IndexPlan` bullet now names what phase 1 builds, and the stage table gives "packed once" to S3. | docs/design/indexing-pipeline.md:49, :128-134 | | docs match code | "" |
| H6 | no | nit | this branch | Open, waiting on the A/B decision: `HasPlanWalk`, `planned_docs` and the "general walk" wording are still in tests/test_indexing_restructure.cc:117-135, :245, :256, :403. | as cited | Delete them once the plan-walk arm is retired. | one walk, no dead plan code | "" |
| J2 | no | note | this branch | `build_plan` is now on every document's path for a non-empty, unwritten schema. A throw there, for example a corrupt child `_weight` from `feed_*`, fails documents with root keys too, which master indexed when they never touched that field. Reachable only with a corrupt stored schema. | index.cc:129-131; plan.cc:126-139 | Optional: on a throw, keep a plan holding only `root_spc` and no fields. | | "" |
| J3 | no | note | pre-existing | The TSan row at c6269b088 also failed test_index_delete.cc:1676-1677 (`listed`, `settled`). The same failure was the only red at 279d91c57 (run 49964553968), so it is not this quest's. I found no matching hunt row, so it is the lead's to file. | CI log lines 22852-22853 | | | "" |

Not run: no build and no probes, so J1's cause is unsettled; that is why it blocks. I did not review the A/B
numbers or the bound, phases 3-4, or the correctness lens's open CHANGES. This session is a subagent with no
title of its own.

## Re-check at Xapiand:25c7dce20

Commit: Xapiand:25c7dce20
Verdict: CHANGES
Date: 2026-12-17

J1 is closed: the Linux red was the golden's platform order, not the memo, and CI is green on every row. The new
harness still proves terms, wdf, positions, values, key and data. But it sorts fields by name as well as terms, and
the index reads a document's field order: a new field takes its id in arrival order. Only the within-field term
order had to go for J1; the field order is the same on both platforms. So the harness now drops a property that A2's
"byte for byte on the index" covers, without need.

### Evidence I relied on

- `git diff 0b8a45b5e 25c7dce20 -- src` is empty; the round's only code is the harness (b260c493b) and the goldens
  (8735af6b0). `git diff d50c28fef 25c7dce20` touches only the journal, so jobs at d50c28fef stand for this head.
- Identity 261217-060310-0b85dd at d50c28fef: done, exit 0. Mutant memo-stored-raw 261217-060314-1c3a24 at
  d50c28fef: killed, `FAIL tests/test_indexing_restructure.cc:485: CHECK(differ == 0u)`. Goldens r10
  261217-054502-844e74 and arm 261217-054502-da2144 at 1263c9f0f: done, exit 0.
- CI run 50070791130, head 25c7dce20: all six jobs succeed. These are "Build + unit + smoke", "Unit tests under ASan +
  UBSan", "Unit tests under TSan", "ThreadSanitizer", "AddressSanitizer + UBSan" and "Functional E2E (docs)".
- The diagnostic dumps .scratch/xapiand/indexing-restructure/j1/{mac,linux}_terms.txt (from 32eb8c0a4, CI
  50037384958). Sorted, they are equal. Run-length over (mode, field), both platforms give the same field sequence
  in both modes: `672e47`, then `672e3c663e2e47` (37 terms), `...63...` (4), `...61...` (3), `...38...`, `...35...`,
  `...33...`. Only the order of the 37 trixel terms inside one field differs.

### What I checked myself

Reading only, plus the dumps above. I ran no build and no probe.

- **J1's attribution.** Two facts settle it. On Linux, memo on and memo off give equal bytes. Across platforms,
  only the within-field order differs. So (b) in J1, a Linux-only memo divergence, is ruled out, and (a) holds.
- **What the new digest keeps.** `StrataDocument::serialize` (document.cc:440-470) writes the format byte,
  version, key, key wdf, data, values, and per field its name, kind, term count and terms with wdf and positions.
  The new `all` (test_indexing_restructure.cc:185-236) hashes every one of these except the constant format byte.
  Positions go through `positions_into` in the old and the new digest alike (document.cc:292-306). Repeated
  positions were therefore already collapsed by the old digest, and they are collapsed in what the index receives
  (shard.cc:735). A term added twice is merged by `intern` (document.cc:217-260) before any digest sees it, in both
  arms, and the index gets the merged wdf. So neither a repeat nor a wdf difference can hide behind the sort.
- **The sort is total.** Field names are unique within a document (`field_of` matches by name, document.cc:331-353).
  Terms are unique per (field, bytes) by `intern`. So the (name, bytes) order has no ties, and its result does not
  depend on the standard library.
- **Within-field term order is not read by the index.** `fill` passes each field's terms in arrival order
  (shard.cc:731-738). prospect's builder keys every posting by (field, term) and sorts the keys before writing
  (.deps/prospect-src/include/prospect/writer.hh:169-191). The term order does reach the journal line through
  `serialize`, but it does so at the base too, from the same `GenerateTerms::geo`. A2 is about the index.
- **Field order is read by the index.** `fill` says so at shard.cc:709: "Fields and terms go in the order they
  arrived: a new field is declared in that order, once". It appends each unknown field to `t.fields` in that order
  (shard.cc:726). strata gives a new name "the next id" in declaration order
  (.deps/strata-src/include/strata/core/index.hh:75-76). The manifest log persists that table
  (manifest_log.hh:678). The old digest hashed `serialize`, whose fields are in arrival order. The new one sorts
  fields by name (test_indexing_restructure.cc:213), and its `terms` digest sorts by (field name, bytes)
  (:197). So any permutation of a document's fields leaves all three digests unchanged. Suppose the memo emitted a
  document's fields in another order than the walk. That document's new fields would get other ids, the index
  bytes would differ, and the identity test would still pass. The journal's claim that arrival order is something
  "nothing after the prepare reads" holds for terms, not for fields.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| J1 | yes | gap | this branch | **Closed.** The platform order of `GenerateTerms::geo`'s unordered set caused it. The memo is equal to the walk on Linux and on macOS, and CI 50070791130 is green on every row at the head. | dumps above; CI 50070791130; 0b85dd; 1c3a24 | | identity goldens hold on every CI platform | fold era (golden 7fa946076) |
| K1 | yes | gap | this branch | **The identity digests no longer see a document's field order, which the index reads.** New fields are declared, and take their ids, in arrival order (shard.cc:709, :726; strata index.hh:75-76). b260c493b sorts fields by name (test_indexing_restructure.cc:213), and the term digest sorts by field name (:197). J1 needed neither: the field sequence is equal on both platforms (j1 dumps). This narrows A2's "byte for byte on the index" to the index's content up to field ids. | as cited | Keep fields in arrival order in `all`, with each field's terms sorted by bytes inside it. Key the `terms` digest by the field's arrival index, or keep it by name and let `all` carry the order. Re-record the goldens at the base, then rerun identity and memo-stored-raw and get CI green. Optional: a mutant that emits a planned document's fields in another order, killed by the test. | identity digests cover what the index reads | harness (b260c493b) |
| K2 | no | note | this branch | The identity test no longer pins the journal line's bytes: the within-field term order goes into `serialize`, and from there into the log and the replicas' command bytes (command.h:88). The index does not read that order, and the base's line has the same platform order, so A2 holds. If a later phase claims identical journal bytes (S4, one encode), it needs its own check. | document.cc:440-470; writer.hh:169-191 | None now. Name it in S4's proof. | | "" |

H1-H6, J2 and J3 are unchanged. J3's test passes in this head's TSan row, which says nothing about the flake.

Not run: no build and no probes. K1 is read from the code and the dumps, not shown with a mutant. I did not rerun the
A/B or review phases 3-4. This session is a subagent with no title of its own.

## Re-check at Xapiand:9ecb60222

Commit: 9ecb60222b01
Verdict: APPROVE
Date: 2026-12-21

K1 is closed. The digest is now the architect's invariant: `StrataDocument::serialize()` up to term order inside a
field, plus the bytes of the schema a document writes. The field-order mutant kills it on all three inputs with the
stored-record column equal. The code at the head still has the ruled shape: one walk, with the plan read as its
per-field memo, and no plan walk in src. Scope: K1's closure, the architect's sweep table and the round's diff
(25c7dce20..9ecb60222). H2, H4, H6, K2 and A3-A6 are routed elsewhere and are not reopened here.

### Evidence I relied on

- Jobs at Xapiand:ec25eba7a. The mutants are field-order 261217-100519-dcdb4c, root-spc-unfed 261217-100523-fe8fbe,
  memo-stored-raw 261217-100527-00087e and wrong-prefix 261217-100533-7dfd78. Each fails at
  test_indexing_restructure.cc:490 `differ == 0u`. Mutant uncompleted 261217-100538-5efbeb fails at :455-456.
  Build-test 261217-100550-83d00e passed. Identity 261217-103703-abdb21 at Xapiand:5c2da09ba ran 19 checks, all OK.
  I read every log's tail.
- Base arm r11 261217-092043-d8062d (base 6b89126fb with this harness) and goldens r11 261217-092053-4042d9, at
  Xapiand:ba64e041e. The goldens were recorded twice and the runs agree. All three files
  (.scratch/xapiand/indexing-restructure/golden-r11/a/) are byte-equal to the goldens committed at 68ceabce3 (`cmp`).
- CI 50121848465 at Xapiand:ec25eba7a is green on all six rows, Linux edge 59 included.
- `git diff ec25eba7a 68ceabce3` touches no src file and no file in the quest's set. The merge brings only
  flake-hunt's tests/cluster/*, tests/test_query_dsl_date_http.py, docs/dev/flakes.md and campaign files. So the jobs
  and CI above stand for the head's code. `git diff 0b8a45b5e 68ceabce3` over src/database/schema*,
  src/multivalue and src/engine is empty. That is the src read at 0b8a45b5e (Q1-Q3).

### What I checked myself

Reading, plus the `cmp` above. I ran no build and no probe job: the round's own jobs answer K1.

- **The digest against the sweep table** (architecture review, second section 3). The round changes
  tests/test_indexing_restructure.cc:186-236 and :279-283:
  - Version and key are hashed. The key is folded into `all` at :270-271.
  - The stored record is the `data` column.
  - Values are hashed in slot order.
  - Fields are iterated in arrival order over `native.fields()`, each with its name, kind and term count.
  - Each field's terms are grouped by `term.field` and sorted by bytes inside the field. Their wdf and positions
    are hashed. The `terms` digest walks the fields in the same arrival order.
  - An error's text is hashed.
  - The written schema's `serialize()` bytes are folded into `all` whenever `get_modified_schema()` returns one.

  So each row's "After the round" holds. The only order the digest erases is a field's term order.
- **The mutants hit the sites they name.** In field-order, `all` and `terms` differ and `data` is equal: edges
  43/67, logs 200/200, wiki 50/50 chunks. That is exactly K1's property, which the sort at b260c493b hid. In
  root-spc-unfed, only `all` differs, with 200000 schema changes on logs. That kill goes through the new
  schema-bytes site, so that site is live. Its mechanism is coarse (every document rewrites the schema), but it is
  a kill of e2.
- **The goldens are the base's.** The arm runs base 6b89126fb with the new harness (planned 0, so it is the
  base's walk). Two recordings agree. The committed files are those bytes.
- **The proof text.** docs/design/indexing-pipeline.md:381-389 and docs/mechanisms/indexing-pipeline.md:70-77 state
  the invariant in the architect's words: the one order erased, why (prospect writer.hh:184-191), that it is
  platform-bound, and that the journal line is not pinned (K2, left to S4). The mutant list names field-order and
  root-spc-unfed.
- **The ruled design at the head.** `git grep` finds no `plan_walk`, `plan_covers`, `PlannedField` or `planned_`
  in src. The memo is chosen once per document in `Schema::index` (index.cc:113-141): `get_plan()` runs only with
  the schema unwritten, and `memo_` is set only when every root key became a field. It is read inside the one walk
  at `index_new_object` (index.cc:593), and `index_memo` declines whenever `mut_schema` is set or the properties are
  not the snapshot's (plan.cc:179). There is one walk and one schema writer, as read at 0b8a45b5e, with no src
  change since.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| K1 | no | gap | this branch | **Closed.** The digest keeps field order and sorts terms only inside a field, and it folds in the written schema's bytes. Field-order is killed with the stored record equal, the goldens are the base's (r11, recorded twice and equal), and identity passes. | tests/test_indexing_restructure.cc:186-236, :279-283; dcdb4c; fe8fbe; 4042d9; abdb21; CI 50121848465 | | identity digests cover what the index reads | harness (b260c493b) |
| L1 | no | gap | this branch | CI 50855952491 at the merged head 68ceabce3 was still queued when I read it. The merge adds no src and no quest file, and CI 50121848465 at the same src is green on all six rows. So this is not a doubt about the code. Landing still needs that run green. | `gh run list` at 68ceabce3; `git diff ec25eba7a 68ceabce3` | Confirm 50855952491 green on every row before `campaign land`. | CI green at the landed SHA | "" |

H1-H6, J2, J3 and K2 are unchanged and routed as the architect ruled.

Not run: no build and no probe job. I did not rerun identity or the mutants at the merged head, because no file
they read changed. I did not review the A/B numbers, A1's allocation job 261221-111721-ec2d8a, the correctness
lens, or phases 3-4. This session is a subagent with no title of its own.
