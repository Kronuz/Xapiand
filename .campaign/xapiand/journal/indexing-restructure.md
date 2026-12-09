# indexing-restructure: journal

State: design ready for re-review
Quest: .campaign/xapiand/quests/indexing-restructure.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign status` reads State
and the first step under Next. State is one of: working, waiting on jobs <ids>, ready for review, fixing <findings>,
blocked on <who>: <what>.

## Doing

Design revised for the design review (CHANGES, reviews/indexing-restructure-design.md); waiting for re-review.
No A2 code until it passes.

Review findings, by id:
- D1: the plan builder completes each typed field once, read-only (S2); coverage asserted per corpus, with a
  mutant (Proof).
- D2: S2t breaks term generation down from the profile's samples. Phase 1 meets A2 on C-logs; C-wiki misses by
  share even with phase 3's `intern`/`field_of` and analysis-bulk-append (it meets by CPU). Stated as at risk,
  for the lead to re-scope.
- D3: S5 now has a lifecycle table. Placement stays in order and only the wait is pipelined. `applied_` and
  `modified` advance at the verdict. The next holder's wait is conditional and on `applied_at(placed_)`. The
  strata group changes are named, and the tests listed.
- D4: a throughput model with the serial chain (turn plus JC), the CPU and docs/s per phase, and JC including
  the segment build and block codec. The way past JC points at strata-parallel-ingest; it is not designed here.
- D5: S4 split: the non-turn half in phase 3, A4 and the turn half in phase 4.
- D6: ruled (a). One walk, in seven named steps, ending with today's walk deleted and golden bytes.
- N1: block codec counted on JC; "no dictionary" corrected; log bytes measured. N2: dependency stated in S3 and
  O1. N3: the layer row is labeled with one scope, and the profile's "Other" row (the 0.007) added. N5:
  dump/export named in O1.
- N4: a hunt item for the lead, outside this quest; nothing changed.

## Next

1. After the re-review passes: phase 1 in src/database/schema/** and src/multivalue/generate_terms.*. First the
   turn-occupancy measurement (the profile's Next 3) and the identity test with its coverage report, then
   `IndexPlan`/`IndexScratch`, then S2's steps 1-2.
2. Lead: open msgpack-zone-decode (Kronuz/msgpack) and analysis-bulk-append (Kronuz/analysis). Re-scope A2 on
   C-wiki (S2t).

## Blocked on

Lead: the design re-review; A2's C-wiki scope (S2t). Owner decisions O1 and O2 do not block phase 1.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/indexing-pipeline.md [artifact]; allocation sites from job 261209-044306-ed4241 (light, passed), listed in docs/perf/indexing-restructure.md; stage costs from docs/perf/indexing-profile.md (Xapiand:dd7f6662e) |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |
| A6 | <no evidence yet> |

Jobs examined: 261209-044306-ed4241 (mine, passed: allocation sites, C-logs 465/doc and C-wiki 505/doc, matching
the profile's 466 and 505). speed-floor's engine-alone job 261208-182859-7ff98d failed to build (prospect_engine.cc
against completion's new `PosixIO` constructor), so the profile's engine-alone row is still missing; the design
does not depend on it.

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
