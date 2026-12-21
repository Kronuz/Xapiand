# query-floor-wiki: journal

State: working (change 1 measuring: e1, p3; A2 probes t1, p2)
Quest: .campaign/xapiand/quests/query-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Setup: scratch `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor-wiki` : bin/ holds S-444ba0a3d
  (fix 2), S-b8ba49455 (the bump) and X, copied from query-floor's scratch; q/ holds C-wiki's term+and (80) and phrase
  (26) subsets of `wiki.kept.jsonl`. `profwiki.sh OUT QUERIES ROLE BIN [RUNS]` loads C-wiki 50k and samples the server
  25 s over RUNS passes (speed-floor's driver Xapiand:37f4fec42, harness Xapiand:ec4e6d937, refs SF and CH, port 18997);
  `profpair.sh OUTDIR QUERIES NAME=ROLE:BIN ...` runs several arms in one job.
- Master's src/, CMakeLists.txt and cmake/ equal the bump's (Xapiand:b8ba49455; master differs in tests only), so the
  bump binary is current master's code.
- The bump arm holds more than the pins: Xapiand:3ecd513b2 merged master (src: `_boost`, sort `icase`, id ranges in
  search_views.cc, cluster naming; url_parser def41f8 -> fcf2dc3) beside prospect eef601d -> 4e676ab, termdict
  d7f5954 -> 3f13708, automata a289a07.
- p1 (261221-130004-163c61, strict, done): A1 located. The bump's +0.065 ms per request is 70% `madvise` from
  libmalloc's medium frees (401 -> 2,217 samples of 7,239 -> 9,821 busy), the rest mostly page faults at the next
  touch (stored frame decode's string growth); prospect's own search_task grew +148 samples (6%). Medium frees per
  request: Request's msgpack unpacker (64 KiB, only read by a msgpack RESTORE) and Shard::get's whole-frame decode
  per hit (strata stored(ordinal), a fresh frame per call). docs/perf/query-floor-wiki.md "A1".
- Change 1 (Xapiand:5d251519e, then Xapiand:4daea9e84): the Request's unpacker is made at its first use
  (body_unpacker()). 5d251519e made it where dispatch picks STREAM_MSGPACK, which test_restore_stream bypasses (it sets
  the mode itself); 4daea9e84 moved it to first use. e1 measures 5d251519e's binary: for searches its request path is
  4daea9e84's (the two differ only on the msgpack RESTORE path).
- Superseded, cancelled by the tool (never by me): "query-floor-wiki's head moved to 5d251519e1e7" took t1
  261221-130315-9b47d6; "moved to 4daea9e84364" took t1 261221-131036-a863f2, build 261221-131046-34859a, e1 rounds
  261221-131047-a3a2ef .. -131051-b8e364 and p3 261221-131058-e6f175 (all queued at the older code commit).
- Queued at Xapiand:6372bdf99 (src = 4daea9e84): build master f1fcdfa2a 261221-131019-28d2e0 -> build change 1
  261221-131317-b7a3cb -> e1 rounds 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07, -131321-21ff16,
  -131323-cc2e9e -> p3 261221-131324-05532a; beside, no build: t1 261221-131325-da7c4a, p2 261221-130148-dbb100.
  Rule kept from here: no code commit while a probe or round of the quest is queued.
- t1 (done): S's server time is 0.80-0.86x X on and/phrase, 0.22x on term; client minus server is 0.23-0.27 ms on
  every arm and class; the bump's p99 tail is outside Response-Time (term/count client p99 0.485 -> 1.076, server
  0.150 -> 0.151): the ~Request madvise delays the next request. docs "A2".
- p2 (done): agg path is AggregationMatchSpy::see (62% of busy); per-document bucket key formatting (std::format of
  a long double in HistogramAggregation, src/aggregations/bucket_numeric.h:201) ~23%; ValuesHandler::values ~18%.
- Prepared, uncommitted (commit only after e1's chain has run, so nothing queued is superseded): change 2 in
  src/engine/strata/doc_view.cc, SegmentDocView::data() decodes into a thread_local stored_frame (cleared each read,
  released past 1 MiB).

## Next

1. e1: compare.py ab/e1 base new wiki; p3: madvise gone? Then change 2: reuse the stored frame buffer in
   SegmentDocView::data() (or a strata quest for stored(ordinal)).
2. t1: per class server (Response-Time) vs client time, S vs X (A2). p2: agg profile (A2b).
3. Identity: test_restore_stream, _fuzz, _batch at 4daea9e84 as a job.

## Blocked on

- Answered (lead, 13:13, "stop cancelling jobs"): I ran no `campaign job cancel`; the tool cancelled them itself when
  my code commits moved the quest's head past the commit they were queued at (each job's state note: "query-floor-wiki's
  head moved to 5d251519e1e7" / "... to 4daea9e84364"). Every measurement now chains after its build with --after.
- Answered (lead, correction): noted. The worker cancels queued jobs at a commit the branch moved past that no
  Evidence row cites and nothing asks for; timing jobs now go at the commit I keep, cited in Evidence before the
  branch moves.
- For the lead: the file set (docs/perf/query-floor-wiki.md) needs src/server/search_views.{h,cc} (change 1, the
  measured site) and likely src/engine/strata/doc_view.cc (change 2).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | profile p1 261221-130004-163c61; docs/perf/query-floor-wiki.md "A1"; pending: e1 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07, -131321-21ff16, -131323-cc2e9e; p3 261221-131324-05532a; builds 261221-131019-28d2e0, 261221-131317-b7a3cb |
| A2 | probe t1 261221-131325-da7c4a and profile p1; docs/perf/query-floor-wiki.md "A2" |
| A2b | profile p2 261221-130148-dbb100 (strict rounds to come) |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
