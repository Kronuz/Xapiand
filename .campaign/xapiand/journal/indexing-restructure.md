# indexing-restructure: journal

State: waiting on jobs 261209-052138-049332 261209-052651-84ad59 261209-052825-3d71ed 261209-052840-7dbc28 261209-052845-af4ef5 261209-052849-20bc50 261209-053113-38fecf 261209-053115-4a40b4
Quest: .campaign/xapiand/quests/indexing-restructure.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign status` reads State
and the first step under Next. State is one of: working, waiting on jobs <ids>, ready for review, fixing <findings>,
blocked on <who>: <what>.

## Doing

Phase 1, S2. Committed: the identity harness (tests/test_indexing_restructure.cc, .sh, _mutants.sh, _bench.sh,
the embedded edge fixture and goldens; C-logs and C-wiki goldens from the base), step 1 (Xapiand:5a56d8657: the
field plan for root scalar fields, `_id`, `_version`; shared `index_item(spc)` and `stored_value`; coverage
counters), step 1c (Xapiand:db98b58b0: the stored object packed once) and step 1b (Xapiand:6c8c405fe: coverage
decided on the raw keys; no root feed, `default_spc` copy or `Fields` for a covered document). How it works:
docs/mechanisms/indexing-pipeline.md.

## Next

1. 261209-052138-049332 (base, Xapiand:6b89126fb): commit its edges golden
   (.scratch/xapiand/indexing-restructure/golden-base2/a/test_indexing_restructure_edges.golden.inc, after `diff`
   with b/) as tests/test_indexing_restructure_edges.golden.inc; it also leaves bin/base for the bench.
2. Probes 261209-052651-84ad59 (step 1) and 261209-052825-3d71ed (1c): corpora identity and coverage; the edges
   fail on the placeholder golden until 1 lands. Fix what differs.
3. Benches (strict): A/A 261209-052840-7dbc28; A/B step 1 261209-052845-af4ef5; A/B 1c 261209-052849-20bc50; A/B
   1b 261209-053115-4a40b4 (probe 261209-053113-38fecf). Write the rows in
   docs/perf/indexing-restructure.md.
4. Then evidence at the head: identity (`campaign job submit --for A2`), mutants `uncompleted` and `wrong-prefix`
   (`--fails-without`, tests/test_indexing_restructure_mutants.sh).
5. Next mechanisms: values flat (a sorted vector in place of `map_values`' sets), precomputed term prefixes
   (`field_name` per term in `index_item`), `GenerateTerms` setup per field (S2t). Then steps 2-7.

## Blocked on

Nothing. Owner decisions O1 and O2 do not block phase 1.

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
