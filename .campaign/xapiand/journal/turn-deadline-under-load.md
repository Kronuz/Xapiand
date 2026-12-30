# turn-deadline-under-load: journal

State: blocked on lead: the A2 fix's files (src/database/handler.{h,cc}, shard.{h,cc}) and the row's busy ruling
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

1. Lead: rule the Blocked-on items. With the files: cherry-pick probe 159511fba (fix) and b1c8c39ce (test) to the
   quest branch, sweep the class sites below, evidence round, push for A3.

## Blocked on

1. Files (lead): the A2 fix is in src/database/handler.cc and handler.h (DocIndexer::commit calls the commit;
   held by active footprint-residue) and src/database/shard.cc and shard.h (Shard::finish_write's busy fallback;
   held by planned blob-read-at-catchup). Nothing in pool.{h,cc} is on the path: turn_deadline is right, its caller
   answers wrong. Draft: probe branch 159511fba, +40 lines (Shard::commit_writes, DatabaseHandler::commit_writes,
   DocIndexer::commit calls it). Recommendation: add the four files to this quest's set (handler.cc: one new method
   beside DatabaseHandler::commit and one call changed, coordinate with footprint-residue).
2. Decision (lead): the row's failures. Truthful busy 503s remain under the 8 s budget on arm64 ASan: CI run
   52748894864 had 11 search busy 503s and 1 put, 1 replace busy 503 before the SIGTERM; no answer fix removes
   them. 65b5cd846 counts a busy 503 (write or search) as no failure, and checks a busy write as not applied
   (stricter than the quest's "unacknowledged"). Recommendation: accept, per D-request-deadline (busy is the honest
   answer under load). Other path: keep searches strict and find why a turn is held over 8 s on arm64 ASan
   (2,460 docs in 300 s there vs 140,003 on macOS ASan): a performance quest.
3. Class (one line): once a request's write applied, no later wait's busy or not_available becomes its answer.
   Sites: Shard::finish_write's commit (handled; its autocommit fallback no-op under DB_DISABLE_AUTOCOMMIT: fixed by
   the draft), DocIndexer::commit (RESTORE ?commit and refresh: the defect, fixed by the draft), Shard::finish_write's
   fresh() for refresh=true (take_turn busy after the apply: a 503 for an applied write, not fixed) and its
   caught_up() for ack=none plus refresh (not_available after the write was logged, not fixed). Recommendation: the
   same rule at both (the write stands; a read refreshes a dirty shard first, Q-F27 (a)); a ruling on the answer
   (200 vs 504) is the lead's: it is user-visible.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | probe 261230-140247-693afb (log: differ_writes), explained under "A1" above; CI run 52748894864 t7_asan.log |
| A2 | pending the Blocked-on rulings; draft test 261230-145056-696129 passes at the draft fix (probe branch) |
| A3 | not run: needs the fix on the quest branch |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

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
