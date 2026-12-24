# indexing-allocations: journal

State: waiting on jobs 261224-103126-be824e 261224-103128-49d2ec 261224-074128-b8d65d 261224-103356-b9a1cb 261224-075320-33a0c8 261224-075321-832763
Quest: .campaign/xapiand/quests/indexing-allocations.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Re-check 4 CHANGES (B8, N17-N19); lead's ruling 2026-12-24 (fix (a), no allowance). Revision 4: D3.3's rule "the
  apply never writes to a pended document; every change is an argument of `serialize_into`", carried by the
  `PreparedWrite` (+`record`, `id_slot`; pre-prepare changes via `WriteArgs`), with a site table: the reviewer's 12
  plus 4 from the sweep (handler.cc:2199, :2220 serial path; shard.cc:1234; stamp_version from strata :873, :930).
  Sweep: grep every engine::Document/StrataDocument mutator in src/database/, src/engine/ at cefb15630, trace each to
  `apply_range`'s slice writes (shard.cc:1557/:1570/:1692) or the serial `apply` (handler.cc:3148). `DB_SLOT_SHARDS`
  becomes a placement argument. Group-less write applies from its log form on the heap (shard_group.cc:375's path).
  N17 measured `error_bytes` via one `Admitted::fail`; N18 move assignment adopts the source's resource; N19 Debug
  key assert in `pend`. S3 seal runs: new id (1 and 2 shards), 2-shard keys, stored blob, slice replace, group-less;
  mutant at :3324.

- S2 (strong, high), design accepted at Xapiand:7d4eb2b6c; master merged (Xapiand:6c49dc4dd). Counted test:
  tests/test_indexing_restructure_counted.cc (libmalloc's logger hook, every malloc/calloc/realloc as count_interpose
  counts; prepare cell = `prepare_plain` on this thread, take cell = `DocIndexer::index` with every write pending, all
  threads; a scripted-prepare cell for L2). `prepare_plain` moved out of handler.cc's anonymous namespace (handler.h) so
  the cell counts the real prepare. msg-1405, msg-1407 to the lead: the file set names src/database/schema/schema.h
  (map_values is in src/database/schema.h) and S2 needs src/multivalue/generate_terms.h (doc_field).
- Parent counts (Xapiand:750694f19, local run under quiet light): prepare 130.62 / 103.91, take 132.85 / 107.16 per
  C-logs document / C-wiki article. Bounds per the rule: prepare 103.32 / 85.31, take 103.55 / 86.56. Scripted cell:
  50 of 50 scripts ran, 49 resumed on another thread (sync_wait resumes on its own thread, so the cell spawns on a
  two-thread ping-pong scheduler). Job 261224-070349-c3eca3 queued at Xapiand:750694f19 (`--fails-without --force`:
  the lead asked for it at the first commit; the tool holds `--for` jobs until State is ready for review).

- Finding (build-test 261224-074434-2dc1e3 at Xapiand:d5764bedb, ASSERTS=ON): test_indexing_restructure_counted aborts
  at src/lua/processor.cc:931 `assert(owner == std::this_thread::get_id())` (its "scripted:" line is lost with the
  abort's stdout buffer; the log shows only the assert). Root cause: the test's driver, not production (question 2).
  - The hop: Processor::operator() passes :890, then a light scope moves to the heavy lane at :896
    (`schedule_on{task::current().with_heavy(true)}`); PingPong (the test's scheduler) has no `post_heavy`, so the
    hop falls back to `post`, which queues on the other thread; `run` then completes there and :931 fires. The
    owner rule is master's (src/lua/processor.cc:865/:890/:931, Xapiand:ad3f375b9 and 309df5cf1, 2026-11-16; src/lua
    unchanged on this branch), and the cache is thread_local (processor.cc:567).
  - Production never resumes a prepare elsewhere: a Reactor is one io_context on one thread (reactor's
    docs/mechanisms/sessions-and-schedulers.md, "Scheduler ownership"); sessions spawn on `reactor.scheduler()`;
    a heavy hop posts to the same asio_scheduler's demoted queue (.deps/task-src/task_asio.hh:86-88); reads hop to
    the group owner and back `home` (shard_group.cc:870/:888, shard_group.h:300/:306); Debug's `counted()` returns to
    the loop (host_asio.h:221/:233). In `take`, scripted objects take `prepare_inline` on the loop (handler.cc:3090,
    :3693, :3740); chores run only `prepare_plain` (handler.cc:2994-3004, `sync_wait`, no script, no suspension).
    The PingPong pattern is new on this branch (Xapiand:750694f19), so no master job applies.
  - Fix (test only, Xapiand: tests/test_indexing_restructure_counted.cc): `test_scripted_prepares_interleave_on_one_loop`
    runs 50 scripted prepares on one io_context + asio_scheduler + AsioHost (bound like a reactor), each with its own
    DatabaseHandler as a request has; checks all ran their script, all started and ended on the loop's thread, and
    more than one was in flight (they suspended and interleaved, the case L2's guards catch). The design's S2 row now
    names that test. Endpoints resolve off the loop (`endpoints_of` sync_waits; the blocking guard fired on the
    loop). Local, ASSERTS=ON RelWithDebInfo build-asserts under quiet light: "scripted: 50 of 50 prepares ran their
    script, 50 on the loop's thread throughout, 50 in flight at most", OK 8 checks (Xapiand:fad1a76b1).

- S3 (strong, high), at Xapiand:dd0311d16. Built in S3's set (document.{h,cc}, strata/document.{h,cc}, S2's):
  D3.1 (`engine::Document` and `StrataDocument` over a `std::pmr` resource: allocator-aware `Field`, `NativePtr` with
  a resource deleter, the exact copy `Document(const Document&, resource)`, the move assignment that adopts the
  source, `moved_from()`), D3.2's `values_` (a flat vector sorted by slot), the thread builder (index.cc: a
  `BuilderLease` over a thread pool resource, released past 1 MiB; the copy-out at `co_return` into the resource
  `Schema::index`'s caller names), the `Region` (handler.h/.cc: 64 KiB blocks, a chore's `Lease`, tails handed back,
  live and peak stats), and L1 in the indexer: `_region` before `_pending` (N12), the rotation in apply_pending
  (also with nothing pending once the region took bytes), the round reading `_region` at its start (L1.2), stragglers
  dropped after each `accept` (L1.3), the growth charged in `pend_range`, `pend`'s one rule (every pended object:
  `sizeof(Admitted)`, its term, a zone chunk per body and per changed schema; `held_bytes()` off the region), Debug
  checks at the swap (no live document of the region outside `_pending`) and in `pend` (current region or heap).
- S3 counted, local (quiet light, Release, sites): prepare 70.04 / 54.33, take 71.18 / 55.53 against the bound by the
  S2 rule (parent less S3's row as the cells hold it, to about 1, plus 1): 66.01 / 55.09, 67.27 / 56.41. C-wiki passes;
  C-logs misses by 4.0 / 3.9: `DocField::name` and `DocValue::bytes` stay `std::string` (6.0 per C-logs document,
  2.1 per article), because strata/shard.cc's `fill` and strata/values.h build `std::string`s from them, outside the
  set. Per-site table: docs/perf/indexing-allocations.md, "S3". Bound written by the rule, not moved.

## Next

1. S2: build-test 261224-103128-49d2ec and the counted test 261224-103126-be824e at Xapiand:ae23878c6; rerun the Debug
   cell (a3cc1f, queued at Xapiand:f7c1f3c81, still has the ping-pong cell, so it aborts at processor.cc:931) at the
   head; then review.

## Blocked on

Lead, two rulings S3 needs (stopped per the assignment: the bound is not met by what the set allows):

1. C-logs' counted bound (66.01 / 67.27; measured 70.04 / 71.18). Options: (a) add src/engine/strata/values.h and
   src/engine/strata/shard.cc's `fill` (:714-725) to S3's set for compile adaptations only: `DocField::name` and
   `DocValue::bytes` become `std::pmr::string`, `fill` declares from `std::string(name)`, values.h copies
   `std::string(bytes)` (S5 rewrites both lines to views anyway); projected 64.1 / 65.2, both corpora under the bound;
   (b) keep them `std::string` until S5 and rule S3's C-logs bound at the measured count plus one (71.0 / 72.2), S5's
   row taking the 6.0. Recommend (a): three lines, no mechanism in them, and the bound holds by S3's mechanism.
2. D3.3 (the apply never writes a pended document), L1.5's seal and the seal test: their sites are in
   src/database/shard.cc (held by log-full-turn), src/engine/shard.h, src/engine/strata/shard.cc and
   src/database/shard_group.cc, none in S3's set. Until then the apply's writes (the shards slot, finalise's record,
   the issued key and id slot, the version stamp) allocate in the rotated region under its lock: memory-safe (it is
   released after `objs.clear()`), uncharged, a few small strings per document. Options: (a) move D3.3, the seal and
   its test (and N20, N21) to S5, after log-full-turn; (b) widen S3's set once log-full-turn lands. Recommend (a):
   S5 owns those files and the apply's input already changes there (D4).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A3 | not yet: A3's counting job runs at the landed head (design, "Proof of A3"). S2's step evidence at the ruled bound: 261224-103126-be824e (counted test at the bound, Xapiand:ae23878c6, pending; rerun of 261224-074418-f7383b, which ran Xapiand:d5764bedb), 261224-075320-33a0c8 (the same fails with S2's code reverted, `--fails-without` at the mutant Xapiand:1f22ca709: the head with the eight S2 sources at Xapiand:750694f19, the test kept; ref refs/scratch/indexing-allocations/s2-mutant, pending), 261224-103128-49d2ec (build-test at Xapiand:ae23878c6, pending), 261224-074128-b8d65d (identity harness, queued at Xapiand:f7c1f3c81; its test and the code under it are unchanged since), 261224-103356-b9a1cb (rerun of a3cc1f at the head) (Debug: scripted prepare resumed elsewhere with scratch guards, take cell with N19's assert; queued at Xapiand:f7c1f3c81, the counted test's Debug run checks no bound) |

Other jobs: 261224-074434-2dc1e3 (build-test at Xapiand:d5764bedb) failed only in the scripted cell's test-driver
assert (finding under Doing), fixed at Xapiand:fad1a76b1. 261224-103356-b9a1cb (rerun of a3cc1f at the head) runs the old cell under Debug and will
abort the same way; it needs a rerun at the head (not cancelled: the lead's rule). 261224-074422-f350c0 (fails-without submitted at the head, so it ran S2's code and passed: proves
nothing; replaced by 33a0c8 at the mutant, lead's msg). 261224-074124-66af43 (server count at S2) failed before
counting: submitted without `--ref CH=...`, so counts_all.sh:14 stopped on `JOB_REF_CH: unbound variable`;
resubmitted with it as 261224-075321-832763. 261224-070349-c3eca3 (counted test at the design-row bound failed at its parent, as it must; superseded
by the ruled bound), 261224-074133-940a1b (build-test at Xapiand:f7c1f3c81, superseded). Probes:
261224-071315-38c367 (server count at the parent: 250.53 / 394.97, done), 261224-075321-832763 (server count at S2,
pending). ASan+UBSan and TSan (Debug, asserts on, ctest): CI on the pushed head.
Local
iteration (not evidence): harness check OK 109 checks at S2; counted S2 107.32 / 90.08 prepare, 108.47 / 91.29 take.

## Result

Design step: docs/design/indexing-allocations.md, revision 3 (Limits' class table and one charging rule; revision 1:
D1-D5, L1-L5, Limits, steps S0-S6 at 282.0 / 418.0,
233.0 / 377.9, 202.7 / 356.2, 146.3 / 303.5, unchanged, 77.3 / 171.9, 54.6 / 82.8 per C-logs document / C-wiki
article; the remainder; Decisions; Revision 1); no code.

## Rulings I made

- Lead's ruling (2026-12-24, option (a)): S2's counted bound is the parent's count less S2's rows as each cell holds
  them, plus one per document: prepare 108.30 / 91.04, take 109.53 / 92.29. The record row's out-of-cell 4 and the id
  row's last copy are S3's (hand-off in docs/perf/indexing-allocations.md, "S3: what S2 hands it"); the server count
  at S2 stands beside the design's 201.7 / 355.2.
- S2: `map_values` becomes `SlotValues` (schema.h), a member of the Schema like the map it replaces: one walk uses a
  Schema at a time and nothing in it crosses a suspension, so it keeps its capacity per Schema with no guard. Sorted
  and deduplicated per slot at `take`, the order and bytes `std::set` gave (identity harness proves it).
- S2: the scripted cell drives prepares the way a reactor does (one loop thread), not on a two-thread ping-pong
  scheduler: production never moves a prepare between threads, and the Processor's owner rule (master) forbids it.
- S2: the record scratch (data.cc) is one thread_local pair (packed object, record) behind `ScratchLease`, whose Debug
  asserts are L2's guard (not taken twice; released on the taking thread); capacities above 1 MiB are dropped.
- S2: `finish_prepared` no longer mutates `data`: `Data::record_with(object)` writes the record `set_obj(o, false)` then
  `flush()` would, straight from scratch, copied once into the document.
- S2: `Locator::serialize()` (one caller) becomes `serialize_into(out)`; the locator lists are an inline vector of 2.
- S2: `_pending_terms` is `PendingKeys`, views of the native document's key (stable: `native_` is a unique_ptr held by
  the pending Admitted until `apply_pending`'s swap clears the set) or of `NEW_NUMERIC_KEY`; N19's assert in `pend`.
- S2: `doc_field` names a field under 128 bytes on the stack.

- Revision 4: the group-less write applies from its log form (not a heap copy): one apply input for both paths; it
  runs only on pools without the server's groups (manager.cc:551), so A3's load never takes it.
- Revision 4: `DB_SLOT_SHARDS` leaves the document (a placement argument), since its only reader is shard.cc:1216 and
  finalise clears it; the version-slot clears (:1189, :1234) go, since the stamp writes the slot.
- Revision 4: N18 by a move assignment that destroys and move-constructs in place (covers :3415 too), not by
  constructing `SliceWrite` in place only.

- Revision 3: the term stays a `std::string` in the `Admitted` (charged by `pend` on both paths, today's charge)
  rather than moving into the region: no tuple type change, and the region path keeps :3509's charge.
- Revision 3: `changed` (a schema the prepare left) and a failed object's exception get charges: a zone chunk, and
  a fixed `ERROR_HELD` of 1 KiB; revision 4 replaces it with the measured `error_bytes` (N17).
- Revision 3: apply-time document changes go into the command's log form, not the region (seal at swap). F1's final
  version patch (S0) is not checked against this; S3 verifies it at indexing-throughput's landed code.

- The layer table uses job 261223-142415-3b03b8 (every site) beside the base run 261223-114700-822810 (top 60);
  merges are counted in A3 as written, raised as Q3.
- Revision 1: S0 is counted by its attributable rows (finalise_write's tree and record rows, leadership: -24.3 / -20.5),
  not by F1's own -28 / -22, so no later step counts them again. A step's counted bound is the parent head's measured
  count minus the step's rows less one per document, written by the step's first commit (N3, N4).
- Revision 1: the prepared document is built in thread scratch and copied once (pmr's allocator-extended copy) into
  the region, so the region holds no growth garbage and `pend`'s charge keeps master's meaning (B1, N6).
- Revision 1: C-logs lands at about 55 against 59.0, a thin margin; reserves named (asio post 4.6, take's frames 3.8,
  merge_plan hash 3.3).
