# turn-deadline-under-load: journal

State: ready for review at b8d8c2ead (correctness accepted; 860da5 and 395ca7 passed there: t7 failures 0, differ_ids 0; tight probe 63a5b2: failures 0, differ_ids 0, four truthful busy 503s)
Quest: .campaign/xapiand/quests/turn-deadline-under-load.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1: rows-logs of run 52748894864 (t7_asan.log) carry no per-write detail: model 2460 docs, dump 3110 (650 more =
  13 restores of 50), 29 restore 503s, 11 search 503s, 1 put and 1 replace 503 ("its turn did not come in time");
  one restore 503 says "the commit it joined did not end in time". Code: RESTORE ?commit sets DB_DISABLE_AUTOCOMMIT
  (search_views.cc:2337), applies its items, then DocIndexer::commit (handler.cc:4141) -> Shard::commit, whose busy
  propagates: the whole restore answers 503 with its items applied (journaled). Shard::finish_write already rules
  the opposite for single writes (busy commit: the write stands, autocommit commits it).
- harness d958a86ba: per-write answers (writes.ndjson) and `differ` (each differing id's last write, answer, applied).
- probe 261230-125446-06ca21 (t7 as CI runs it, local macOS ASan): passes, model == dump over 140,003 docs, 0
  failures; no busy answer before the SIGTERM. macOS writes ~57x what arm64 CI's 3 vCPUs do (2,460 docs): no repro.
  (261230-092357-b02ba3 timed out building; 261230-124212-1d7240's final commit outran the 120 s client timeout,
  fixed in the harness: final reads wait 10 min, final_secs 114 s.)
- probe 261230-132149-c347de: probe-only branch probe/turn-deadline-under-load-tight (dc222eea2, never lands,
  worktree Xapiand-wt/xapiand/turn-deadline-under-load.probe) reads the turn timeout from
  XAPIAND_PROBE_TURN_TIMEOUT=0.3; t7 300 s, SIGTERM at 150 s. Reproduces: model 75,941, dump 76,167.
- probe 261230-140247-693afb (same, differing ids grouped by write; harness ee0770f5a via probe merge 4704b639a): 396 ids differ, all in 8
  RESTOREs answered 503 "its turn did not come in time", every differing id applied (A1's answer below).
- harness 65b5cd846 (quest branch): a RESTORE's items taken one by one, a busy 503 is not a failure and the model
  takes nothing from it (so a busy write that applied still makes the dump differ). Other 5xx stay failures.
- Draft fix on the probe branch, outside my file set (159511fba): Shard::commit_writes holds finish_write's busy
  fallback and schedules the autocommit regardless of the write's flags (RESTORE ?commit sets
  DB_DISABLE_AUTOCOMMIT, so finish_write's schedule_autocommit would be a no-op); DocIndexer::commit uses it through
  a new DatabaseHandler::commit_writes. Draft test tests/test_turn_deadline.cc (b1c8c39ce): DocIndexer RESTORE
  ?commit applies 20 docs, HoldTurn, turn timeout 0.1 s, commit() must not throw and the autocommit must commit them.
  261230-145056-696129: passes at the draft fix (ASan). Queued: mutant 261230-154755-d551ab (fix reverted,
  738be9866), pre-fix tight t7 with per-item accounting 261230-154739-1d97fa, draft-fix tight t7 261230-154743-ae59fd
  (261230-144851-51bd7d and 261230-144748-61aaff build every test since 696129 turned BUILD_TESTS on; the second
  timed out building, invalid).

- A2 on the quest branch (4f9374319), the lead's Blocked-on rulings applied: one predicate `deferred` (shard.cc,
  busy or not_available) for every step after a logged write; Shard::commit_writes (busy/not_available commit:
  autocommit scheduled whatever the flags, `schedule_autocommit(shard, asked)`); finish_write's refresh steps
  (caught_up, fresh) in one try under it; DatabaseHandler::commit(bool writes) (no copied loop): DocIndexer::commit
  passes true, the explicit commit view keeps false (busy is truthful there: it applied nothing).
  tests/test_turn_deadline.cc, one test per site: RESTORE ?commit busy (draft's), RESTORE ?commit past its deadline,
  commit=true write under DB_DISABLE_AUTOCOMMIT with a busy commit, refresh=true with a busy refresh (two holders,
  FIFO turn), ack=none plus refresh with a late apply (ShardApplication::applied hook holds the group's apply).
  Iteration 261230-160032-34fcc8 failed to compile (schedule_autocommit's forward declaration overloaded it;
  engine::Error has description(), not what()): fixed in 6ad36c3e3; 261230-160958-3bfe61 passes (ASan+UBSan).
- Evidence round at 6ad36c3e3 (journal head 4059d0429): mutants as refs mutant/turn-deadline-under-load/{restore-commit
  bcfb4fe54 (DocIndexer::commit as an explicit commit), refresh cc917c3f3 (refresh steps' deferral removed),
  commit-flags 99d273935 (busy commit's autocommit obeys DB_DISABLE_AUTOCOMMIT)}; probe branch
  probe/turn-deadline-under-load-tight-fix 52bca41b3 = quest head + dc222eea2 (never lands).
- Superseded by this round, for the lead to cancel (I may not): 261230-144851-51bd7d, 261230-154743-ae59fd (draft
  fix's tight t7), 261230-154755-d551ab (draft mutant). 261230-154739-1d97fa (pre-fix tight t7) still informs A1.

### A1: the writes that differ (probe 261230-140247-693afb)

All 396 differing ids belong to RESTOREs answered 503; every one applied (the dump holds what it wrote). PUT,
replace and DELETE busy 503s (24, 5, 5) and RESTOREs whose items all answered 503 never differ: not applied.
1. 5 RESTORE ?commit answered a whole-request 503 "its turn did not come in time" with no items, 50 of 50 applied
   (t=64, 73, 89, 128 s; plus 1 "the commit it joined did not end in time" at 182 s): DocIndexer::commit's
   Shard::commit timed out after the items applied. Wrong answer: the server's defect.
2. 5 RESTOREs (2 of them ?commit) answered 503 with items {49 ok, 1 503}: 49 applied, as the items say. Truthful;
   the harness counted the request all-or-nothing. Harness defect, fixed in 65b5cd846.
CI run 52748894864 fits: dump 650 more than the model = 13 x 50, and its first restore 503 is the joined-commit one.

## Next

1. When the round's jobs pass: State "ready for review"; read the tight probe 261230-163912-63a5b2 (zero differing
   ids expected) and CI's arm64 t7_asan row on the pushed branch.

## Blocked on

1. Files (lead): src/database/shard.cc is blob-read-at-catchup's; this branch edits it (finish_write near :2105-2175,
   their hunk is the read path near :1538). The lead adds shard.cc to whichever quest lands second.
2. Docs (lead): docs/mechanisms/request-deadline.md should state the rule (a logged write's later waits never become
   its answer); it is outside the set. Recommendation: add it to the set, one paragraph.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | `.campaign/xapiand/journal/turn-deadline-under-load.md`: "### A1: the writes that differ (probe 261230-140247-693afb)" |
| A2 | test_turn_deadline 261230-184621-860da5 (at the reviewed head); fails-without 261230-163900-65e559 (restore-commit), 261230-163903-a825d0 (refresh), 261230-163906-937107 (commit-flags) |
| A3 | t7 as CI runs it 261230-184622-395ca7 (at the reviewed head; 00c789 had zero differing writes at 4059d0429); tight-timeout probe 261230-163912-63a5b2; arm64 t7_asan after landing is the lead's post-landing check |
| A4 | [ci] CI on the pushed branch, then at the landed commit |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- One predicate for the class: `deferred` (shard.cc) takes busy and not_available at every step after a logged
  write, commit included (a commit's not_available: its group closed, or take_turn's ack=none barrier timed out;
  the write is logged either way). Sites checked: finish_write's caught_up and fresh (one try: past the deadline the
  later step would also time out), its commit and DocIndexer::commit (both Shard::commit_writes), the slice child's
  catch in DocIndexer (fails a write only when finish_write throws, so it inherits the rule), and
  DatabaseHandler::commit(true)'s pin (a resident index; checked by the past-deadline RESTORE test). The explicit
  commit view keeps commit(): it applied nothing, so busy is truthful there.
- The refresh=true test orders two holders on the FIFO turn by 200 ms sleeps; the ack=none test holds the group's
  apply in ShardApplication::applied (called before the applied position advances).

- Harness instrumentation (d958a86ba, 76b546d25, ee0770f5a): writes.ndjson, differ, differ_writes,
  final_secs; final reads wait 10 min (a restarted macOS ASan node took 114 s to commit and dump).
- A probe-only branch tightens the turn timeout through an env read (never lands); the 8 s budget is untouched.

- Lead (2026-12-30), Blocked on 1: handler.{h,cc} and shard.h are in the set (footprint-residue narrowed to its real
  diff). src/database/shard.cc stays blob-read-at-catchup's until one of the two lands; write the draft's shard.cc
  change on this branch, and the lead adds shard.cc to whichever quest lands second (landing checks the set).
- Lead, Blocked on 2: 65b5cd846 accepted. A busy 503 is truthful only for a request that applied nothing; the
  harness checks a 503 write as not applied, and busy search 503s are no failure (a read applies nothing).
- Lead, Blocked on 3: one rule for the class. Once a request's write applied (journaled), no later wait's busy or
  not_available becomes its answer: fresh() for refresh=true and caught_up() for ack=none plus refresh answer
  200 with the deferred step logged, as finish_write's busy commit already does, because a read refreshes a dirty
  shard first (Q-F27 (a)) and the journal holds the write. A test per site, failing without the fix.
