# strata-parallel-ingest review: design

Commit: strata:326f2c6100e5
Verdict: CHANGES
Date: 2026-12-09

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Subject: `docs/design/parallel-ingest.md` and `docs/perf/parallel-ingest.md` at strata:326f2c61
(quest/xapiand/strata-parallel-ingest), through the design lens with the lead's durability
questions. The choice of (c) holds on the evidence. Six blocking findings are text fixes to the
mechanism (one design round): D1 and D2 change what the edit at P_b contains, D3 and D4 change
what the cap and the memory bound are. Each names the case its A2, A3 or A4 test must carry.

## Evidence I relied on

- No job evidence exists at this commit (A1 is an artifact; A2-A5 are not started). I judged the
  design against the code it cites at strata:4fdfaa23 (the branch's base, unchanged under it),
  Xapiand:d338f90e6, workpool's `work_pool.hh` and the indexing profile at Xapiand:dd7f6662e.
- The profile's `sample` call graphs, `.scratch/xapiand/speed-floor/indexing-profile/{logs,wiki}/sample.txt`
  in the home checkout, for Q1.

## What I checked myself

- **Q1 arithmetic**, against the perf note's sample table: JC 0.018 CPU-s/1k on C-logs matches
  JC00's 3.66 CPU-s over 200k documents; the build shares give 0.0063 and 0.0271, and the caps
  55k to 85k and 19k to 40k follow. The transaction build sums (16.9 + 10.4 + 21.4 = 48.7%,
  5.2 + 14.7 + 13.4 = 33.3%) and the 75%/70% remainders are right.
- **Q1 frames**, `.scratch/xapiand/review-strata-parallel-ingest-design/build_frames.sh` (no
  job; it reads the profile): of the "segment build" stage, `tuple_buffer::flush` is 866 of 927
  samples on C-logs and 1,053 of 1,061 on C-wiki. The work that stays on JC under (c) (freeze,
  `newest`, install) is at most 7% and 1% of the stage, so counting the whole stage as leaving
  JC is fair.
- **Q2-Q5** by reading: the seal against every field `commit_files`, `edit_now`, `state_now` and
  the durable block read or write (index_commit.hh:183-241); rule 1 against `freeze` and
  `apply_pending` (index_flush.hh:83-110); rule 4 against `needs_flush` and `flush_due`
  (index_buffer.hh:97-104, index_apply.hh:39); the executor binding Xapiand uses
  (Xapiand src/database/pool.cc:754, strata work_pool_executor.hh:1-32, workpool
  work_pool.hh:245-253, :893-897, Xapiand src/engine/sync.cc:48-66, src/database/shard_group.h:218-220);
  the group's checkpoint path and the rule table (group.hh:1192-1330, group-close.md:141-264).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| D1 | yes | defect | **The seal copies too little, so the edit at P_b can carry state from entries above P_b (Q2).** The seal copies scalars, change-list lengths, live figures and the sealed segment list. But the edit and the durable step read more, live. (1) A segment the edit adds is written with its live deleted bitmap (`entry_of`). A post-seal delete reaches a sealed, unbuilt segment at its install in item 2 (rule 1 renames it there), before the complete. The edit at P_b then deletes a document an entry above P_b superseded. After a crash, replay of that entry finds no live copy: Xapiand's `replace_key` stamp (via `find_key`) and strata's version and verdict then differ from serial apply, and so can a conditional write's verdict across replicas. (2) Metadata goes in by value from `meta_`, not by list length. A rollover inside a complete (`state_now`) writes the live `meta_`, `fields_` and every segment's bitmap. (3) `commit_files` drops fully dead segments by the live `dead` count, and `figures_now` fences when the count disagrees with `dead`. (4) The durable step resets `unsynced` on every segment, including ones installed after the seal whose files this edit never synced, so a later edit names an unsynced file. It also clears `deleted_since_`, `meta_since_` and `applied_since_commit_` whole. | index_commit.hh:119, :151-158, :174-177, :186, :70, :226-240; group-side: Xapiand shard_group.cc:375-381 | Add a seal table to the design: every field the complete and its durable step read or write, with its sealed form. That means bitmaps cloned copy-on-write at the seal (shared-reader D3), a sealed segment's deletes from buffers frozen at or before P folded in at its install and later ones kept out, `meta_` values, the `fields_` length, attributes, dead counts and the synced-file set. The durable step resets only that prefix. Tests: an A2 case where a post-seal rotate deletes from and sets metadata on sealed segments, plus a rollover forced inside a complete; an A3 crash after that edit, checked against serial replay; a mutant per sealed field. |
| D2 | yes | defect | **Rule 1 has no answer when the superseding buffer freezes before the buffer it supersedes installs (Q2: deletes and updates against a frozen, unbuilt buffer).** "The delete reaches the segment's deleted set at the superseding buffer's freeze", but at that freeze no segment exists yet. Today `apply_pending` fences on a pending delete that names no segment, then clears the list. This case is ordinary: a rotate under the docs cap or `map_bytes >= share/4`, any rotate while the earlier build waits on the executor (D4), or a seal in the window. The lifecycle table's "frozen, building x freeze" cell says "-". If the delete applies late or is lost, a search after the superseding install sees both copies. | index_flush.hh:93-110 (:99 fence, :108 clear); index_buffer.hh:99; design :149-156, :178-184 | State where such a delete lives after its own buffer's freeze: kept on that buffer, renamed at the named buffer's install, and applied there, before the superseding buffer installs (install order makes that hold). State how the seal counts it (D1). Test: an A2 case with B1's build held, B2 frozen by the docs cap and replacing B1's keys, a commit and a search between the two installs. Mutant: apply at B2's freeze. |
| D3 | yes | defect | **Rule 4's threshold contradicts its bound and serializes byte-bound ingest (Q3).** A byte-driven freeze happens once the active buffer alone has reached `buffer_limit()`, so the frozen bytes just after it are already at or above the limit. "Waits ... until they are at or below it" then waits for the buffer just frozen. Bulk loads (large RESTOREs, 4x10000, Detent's bulk ingest) run serial plus a hand-off, and the "twice the buffer share" is never reached. At the limit, the wait also stalls every group on that JC thread (D4). Separately, builds charge working memory past capacity, as merges do, so the node can overshoot by the number of concurrent builds times one build's working memory, which the design never states. | index_buffer.hh:97-104; index_apply.hh:39; index.hh:766-769; design :162-166 | State the bound as Lucene's stall (active plus frozen at most twice the limit, or frozen bytes excluding the newest buffer at most the limit), with the byte-bound arithmetic. State the node overshoot bound. Test (A4, by value): with one build held, the next byte-driven freeze proceeds; with two held, it waits; the peak stays within the stated bound. |
| D4 | yes | gap | **The builds' executor binding and JC's waits are unspecified, and Xapiand's binding changes the cap (Q1, Q3).** Xapiand passes `work_pool_executor(pool, 1)`: merge-class work, behind queries, `per_group` 1, so one item of an index at a time. If builds share the index's merge group, they run one at a time behind its merges. That lane then needs 0.0063 + 0.010 CPU-s/1k on C-logs (61k docs/s) and 0.0271 + 0.015 on C-wiki (24k docs/s), using the profile's merge row, not 85k/40k. C-wiki's build alone (0.0271) caps at 37k, below the projected 40k. After Xapiand's S6 the lane is the cap on both corpora. Waits are the other half. A `WorkGroup::wait` off a worker calls `block_guard`, and Xapiand's guard counts a violation and aborts in Debug on a task scheduler's thread. JC is a `task::blocking_scheduler` thread, not an engine `BlockingScheduler`. Rule 4, the one-item pin and release form and `refresh()` all wait on JC. Today the group's hot path never waits on the executor. | Xapiand src/database/pool.cc:754, src/engine/sync.cc:48-66, src/database/shard_group.h:218-220; strata work_pool_executor.hh:1-32; workpool work_pool.hh:245-253 (a flush class exists), :893-897; index_flush.hh:13, index_commit.hh:19; profile stage table (merge 0.010 / 0.015) | Name the builds' group (their own or the merges'), class (workpool's flush class), per-index concurrency and rate limiting (`rate`, index.hh:772). Say how JC waits without blocking: a chore item that stalls until the build notifier resumes it, or `on_idle`. Then redo the cap table with the build lane and merges beside JC's figure. Test: a Xapiand-binding case with a long merge held: a checkpoint completes within a bound and `blocking_violations()` stays 0. |
| D5 | yes | gap | **"No host API change" leaves out behavior hosts can observe (Q5).** On a group's index, `refresh()` and `commit()`, including the catalog's commit hook (merge output, shutdown, bound close, replace), now wait for builds in flight on the executor, from whatever thread the host calls them. A commit's latency now includes executor queueing. A build's ENOSPC surfaces at its install, as a `no_space` stall on a later entry or chore item, not at the freeze that caused it. Signatures are unchanged, but Detent consumes these. | catalog_transitions.hh:432-437; design :248-260; quest row (Detent's yes) | Add these to "What a host can observe", with D4's answers, and send the list to Detent's lead before phase 2. |
| D6 | yes | gap | **The "failed" build state has no exit.** Today an ENOSPC flush keeps the buffer, and the retry takes a new segment id ("never reused, even after a failure"). With ids allocated at the freeze in freeze order, a retried build either reuses its id, which breaks that rule and needs a reason, or takes a new id larger than the ids of later frozen buffers. The freeze-order install then puts `segs_` out of id order, which `commit_files` fences. The table also does not say which entry's verdict carries the stall, or what happens to a seal whose build failed. | index_flush.hh:179, :232; index_commit.hh:192-194; design :183 | Give "failed" its transitions: the retry with the same id once the partial file's removal is durable (`write_unsynced`'s path, index_flush.hh:49-54), the verdict and its entry, and the seal's outcome. Test: ENOSPC on B1's build with B2 frozen behind it and a seal pending; when space returns, ids are in order and the result is identical to serial. |
| N1 | no | nit | Q1: C-wiki's JC from the per-thread figure (54% of 5.44 s over 50k documents) is 0.059 CPU-s/1k, against the note's 0.052, so today's cap is about 17k, not 19k. | profile "Per thread"; perf note :48 | Cite which figure the cap uses. |
| N2 | no | gap | Q4: rejecting (b) is right, since strata's inversion is 3.3-12% and (b)'s build parallelism is (c)'s. The (a) column undercounts, though: entries carrying their inverted form would also remove JC's `Document::unserialize` (10.4% / 14.7%), and (a) composes with (c). What remains after (c) is 75% / 70% Xapiand's transaction build. Part of it is state-independent (decode), and part reads the index (`find_key` restamp, `fields()`). | perf note :32-34; Xapiand shard_group.cc:337-427 | Record the follow-up as Xapiand's quest (decode once). If JC still caps after that, consider an additive, state-independent prepare hook on the application concept (Detent's yes), outside this quest. |
| N3 | no | nit | "Immutable from then" is not quite true: JC lazily builds a frozen buffer's docid map (`find_docid_in` -> `build_docids`) while its build may read the buffer. | index_buffer.hh:124-135 | List which buffer members each side touches, for A4's TSan case. |
| N4 | no | nit | The storage reservation `reserved_` and the permit's settle are per index, reset after a flush. With several frozen buffers they need a split per buffer. | index_flush.hh:126-128 | State it. |
| N5 | no | nit | Say that `pin_wanted` is read at item 1 and that item 2 never pins: a flight that starts in the window waits for the next checkpoint's one-item form. | group.hh:1291-1300; design :234-238 | One sentence. |
| N6 | no | nit | A5's 1/2/4/8 cores scale a group only if D4 allows more than one build per index; with `per_group` 1 a group tops out at two threads. | Xapiand pool.cc:754 | Tie A5's rows to D4's binding. |

Answers to the lead's questions, in short:

- **Q1:** The shares are read correctly and the build stage moves almost whole. The projected cap
  holds for JC alone, but with Xapiand's executor the build lane caps first (D4, N1).
- **Q2:** With the order of the sealed commit kept, the rule table's rows hold: `commit_at`
  before the complete, `settle(I)` after it, and releases and pins in the one-item form. A crash
  between seal, builds and edit leaves orphans and recovers from the last durable edit, as today.
  What the edit itself contains is wrong in D1 and D2, and that defeats "recovers the same index"
  and "no vanish or double".
- **Q3:** Install order is right (Lucene's tickets). Close waits for builds. The memory bound as
  written is not load-bearing (D3), and the wait at the limit is unspecified (D4).
- **Q4:** Rejecting (b) is right; the next lever is Xapiand's (N2).
- **Q5:** No signature changes, but host-visible behavior does change (D5).

## Not run

- No jobs: nothing is built yet, and the findings are text against cited code. I did not run the
  Xapiand Debug build to confirm the `block_guard` abort from JC. D4 rests on the cited guard and
  JC's scheduler type; its fix's test settles it.
- I did not verify the Lucene and Tantivy line citations, or Detent's actual executor and
  `buffer_share` settings.
- Session: launched as a subagent of the lead, not its own titled session.

## Re-check (Commit: strata:5e3e950d7529)

Commit: strata:5e3e950d7529
Verdict: APPROVE
Date: 2026-12-09

Scope: D1-D6 at the sections the revision names, plus whether the executor hook is additive for
hosts. One text round (5e3e950d over 326f2c61), `docs/design/parallel-ingest.md` lines cited below.

**Is the executor hook additive?** For behavior, yes: strata calls it through `executor&`, and
the default forwards to `open()`. Detent defines no executor subclass. Hosts that do (Xapiand
tests/test_pool.cc:365 `GatedExecutor`, and nine strata tests) override only `open()`. A virtual
overload added to the base makes each of those hide it, which `-Woverloaded-virtual` reports.
Xapiand's Clang build enables that flag (CMakeLists.txt:1425) without `-Werror`, so this is a
warning, not a break; strata and Detent use neither flag. Probe job 261209-054114-1156c0 (script
`.scratch/xapiand/review-strata-parallel-ingest-design/overload_probe.sh`) compiles the model
under each flag set. It was queued behind an exclusive hold when I wrote this. Its expected
result is a warning only under `-Woverloaded-virtual` and an error only with `-Werror`; if it
shows anything else, R1 needs another look.

### Re-check findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| D1 | no | defect | Closed. All 17 rows match what `commit_files`, `figures_now`, `edit_now`, `state_now` and the durable step read or write (index_commit.hh:10, :34-43, :47-70, :76-99, :119-120, :129-177, :186-240). The other `entry_of` inputs are immutable after the build: `values_generation` is set only at open (index_open.hh:439). Deleted bits use the view's share (index_publish.hh:65-72), a frozen segment's sealed bits are its bits after the deferred deletes tagged at or below `e_P`, and `deleted_since_` entries carry their freeze tag. That takes exactly the deletes the serial commit at P_b holds. A rollover writes from the sealed form, and the durable step resets only what the seal took. A failed bare complete puts the taken lists back. `post_seal_writes`, `crash_after_sealed_edit` and one mutant per field are in the proof plan. | the seal table, :229-261; rule 5, :212-216 | Done; `post_seal_writes`, `crash_after_sealed_edit` and the per-field mutants prove it. |
| D2 | no | defect | Closed. A delete naming an uninstalled frozen buffer goes onto that buffer's deferred list, tagged, and applies at its install before the superseding buffer installs (rule 3). That replaces the fence at index_flush.hh:99. Rule 7's premise checks out: today `publish_point` publishes only with every buffer empty (index_publish.hh:58). Publishing the seal's cut with its sealed bits keeps exactly one copy visible. `supersede_frozen` covers all four triggers, and the mutants cover both the apply-at-freeze and the drop variants. | rule 1, :166-183; rule 7, :220-227; lifecycle, :343-349 | Done; `supersede_frozen` and its mutants prove it. |
| D3 | no | defect | Closed. Stall at frozen plus active at or above 2L before an apply, L under pressure. In byte-driven ingest F1 builds while F2 fills, and JC waits only at F1 + F2 = 2L. The bound is 2L + T per index. The node overshoot is stated as (G + W) x 0.26 x (L + T), against G x 0.26 x (L + T) today. | rule 4, :191-211 | Done; A4's bound test by value proves it. |
| D4 | no | gap | Closed. Builds get their own group per index through `open(work_kind::flush)`, run flush class without `rate`, and the cap table is redone with the lane (C-wiki is about 38k with JC's claims, C-logs is JC-bound at 85k). JC never calls `WorkGroup::wait`. It claims queued builds by CAS and runs them, or returns `step::build_wait`, parks, and is kicked by the finishing build under `mu_`, with the count re-read before parking, so no wakeup is lost. Synchronous callers wait on the build word and never reach `block_guard`. | "Build jobs and waits", :263-315; perf note | Done; A4/A5 prove it. |
| D5 | no | gap | Closed. Seven items: executor use, memory, commit and checkpoint latency, bare `refresh`/`commit`, ENOSPC at the install, searchers seeing the cut, close and fence. They cover what I raised. The lead sends the list to Detent before phase 2. | "What a host can observe", :430-452 | Done; the lead sends the list to Detent before phase 2. |
| D6 | no | gap | Closed. The partial files are removed durably before the build reports failed (or the replica fences). Under ENOSPC the install's chore item stalls, `resume()` re-queues the build with its freeze-time id, the later buffers install after it so `segs_` stays in id order, and a pending seal waits behind the stall. The never-reused rule is restated by its reason: no live file of that name. Any other error fences. | "A failed build", :317-339; lifecycle row "failed" | Done; the A3 ENOSPC case proves it. |
| R1 | no | nit | `open(work_kind)` as an overload of a pure virtual `open()` triggers `-Woverloaded-virtual` in every host executor that overrides only `open()` (Xapiand's `GatedExecutor`, strata's test executors). | executor.hh:41-46; Xapiand CMakeLists.txt:1425, tests/test_pool.cc:365; probe 261209-054114-1156c0 | A distinct name (`open_for(work_kind)`), or `using executor::open;` in each subclass. |
| R2 | no | nit | A bare `refresh()`/`commit()` waiting on the build word with `std::atomic::wait` blocks the caller's thread without going through `block_guard`, so Xapiand's guard never counts it. The wait is bounded by one running build's remainder, which is less CPU time on that thread than today's inline flush, but it is a blocking wait the guard cannot see. | design :307-310, :441-442 | Say so in item 4, or call the host's guard before the word wait. |
| R3 | no | nit | Under ENOSPC a group's checkpoint now waits behind the stalled install until `resume()`. Today the same failure inside `sync_and_commit` fences the checkpoint (group.hh:1213-1216, :1246-1248). This is a better behavior, but it is a change. | design :323-331 | Name it in item 5 for Detent. |

Not run: the probe's result, which was still queued when I wrote this (see above). No other jobs: the revision is text.

## Converge ruling check (D206)

Commit: strata:a3c0505c (branch quest/xapiand/strata-parallel-ingest; design text at that head)
Verdict: CHANGES. Option (b) is consistent with the durability model and is the right shape; the
design text needs two revisions before round 12's code (DR1, DR2). No jobs: every answer below
comes from `file:line` at the head; scratch copy of group.hh in Xapiand home
`.scratch/xapiand/review-strata-parallel-ingest-design/`.

**1. Durability model.** (b) changes the group's scheduling, not the index's data model; the
design already says "Between the two items JC applies entries above P_b" (design :412), and the
index side holds it:
- Checkpoint-cut: item 1 captures b at P_b (group.hh:1209-1223) and seals (group.hh:1250);
  item 2 syncs b.files and commits at P_b (group.hh:1368-1375). Later applies touch neither.
- `seals_`: one group seal pending at most, since checkpoints hold `checkpoints_` (group.hh:429,
  :446, :2159). A later buffer's install snapshots the seal before deletes tagged above it
  (index_flush.hh:410-420); `commit_sealed` refuses before the seal's buffers install
  (index_commit.hh:100), drops a seal a bare commit covered (rule 5, :106-110) and reinserts it on a
  failed write (:114-115). Rule 7's guard (index_commit.hh:35-39) and rule 6's held merges
  (index_merge.hh:255) cover readers. Index-level tests already run this window with rotates
  inside it: post_seal_writes, seal_enospc, merge_between_seal_and_complete
  (parallel_ingest_test.cc:531, :566, :888).
- The lease, freeze all or nothing, build_owned until install: unchanged. A worker build ending
  before its install is already the steady state under rule 4.
What is new is group-level: the window spans a whole build, so states only the index tests reach
become reachable through the chore (DR1).

**2. Bounds.** Seals in flight: one, by the serializer. JC waiting forever: under (b) JC never waits
at item 2. It waits only at rule 4 and in the one-item form, each for one running build. A failed
build bumps `finished` like a built one (index_flush.hh:244-253), so the trigger must be "the
seal's builds ended", not "landed", for ENOSPC to stall at once. Liveness of a build no worker has
started rests on the executor contract (executor.hh:31-37: a group's work runs until the group
ends). The build group ends only in `end_builds` (index_flush.hh:350-353), under the close, which
holds the serializer. Rule 4 bounds buffer memory in the window (the seal's buffer counts in
`frozen_bytes_`). It does not bound three things: the consensus log's lag (applies now continue
while publication waits one build, so LogFull comes sooner; A5 round 2 already met it), the sealed
bits' copy-on-write copies, and merges that rule 6 holds back. The last two are small and limited
to one window (N2). The log lag is host-observable (DR2).

**3. Class sweep: sites where JC claims a build.**
1. Item 2: `complete_work` → `settle_seal` → `settle_builds(false, e)`'s claim loop
   (group.hh:1279; index_flush.hh:697-700, :336-340). The A5 site; (b) removes it.
2. The one-item form: `checkpoint_work` → `drain_builds` → `settle_builds(true)` (group.hh:1262;
   index_flush.hh:284-287). It claims every frozen buffer, not just the seal's. D199 needs it (no
   apply between commit and release), and pins and releases are rare. Keep it and list it in the table.
3. Rule 4: `flush_owed` → `rotate` → `settle_builds(false)` under `over_stall` (group.hh:1036-1039;
   index_flush.hh:332-343). The design's stall. It now fires inside the window (N1).
4. Resume's retry: `settle_builds` runs a reported failed build on JC (index_flush.hh:314-322), per D6.
5. Synchronous callers: `flush()` → `await_build`'s claim (index_flush.hh:155-163, :209-224):
   bare `refresh()`/`commit()`, including the catalog's bare commit if a host runs it on JC.
Not sites: `drop_builds` claims only to cancel (index_flush.hh:356-368); `seal()` only posts
(index_commit.hh:78-81).

**4. Simpler shapes.** (a) has the same throughput as today. JC parks for the build's wall time
instead of running it. At A5's cadence the seal's buffer is the only build (journal: "the buffer
never rotates between checkpoints"), so (a) frees JC's CPU but not its time: B ≈ A. Checkpointing
less often is no fix either: the 10k diagnostic stayed at 0% busy. The simplest form of (b) needs
no "leave the front" reordering and no new step kind. `checkpoint_held` awaits the seal's builds'
end off the queue: the build notifier, with `note_builds`' no-lost-wakeup read. Then it queues item 2
at the back, as today. Item 2 then finds its builds ended, installs them and commits; its claim loop
is left as a guard that never claims. The notifier
(`build_done`, group.hh:908-913) gets the one job the design already gives it ("installs run as
chore items, queued by the build notifier", design :405-406; today it only unparks: N3).

### Findings

| ID | Blocking | Kind | Class | Regression | Finding | Evidence | Fix |
|---|---|---|---|---|---|---|---|
| DR1 | yes | gap | JC claims worker work (D206) | no | No lifecycle table covers item 2 off the queue. Every chore item is reachable today by fence, close and damage: `push`/`drop` abort queued items (group.hh:870-896), and `refuse_damaged` pops non-install items. An item 2 waiting outside the queue is not reachable that way. If a fence or damage strands it, `checkpoint_held` never resumes, keeps `checkpoints_`, and the close, which takes the serializer (group.hh:429, :446), hangs. The window also reaches states that group-level cuts never hit when only ~16 in-flight entries overlapped. | group.hh:870-896, :921-990, :2024, :1315-1320, :429-452; journal A5 round 2 | Before code, a table of item 2's states (seal's builds queued / running / ended built / ended failed / installed with commit owed / commit failed and reinserted / covered by a bare commit / done). Its events: entry applied (a delete or update naming the seal's frozen buffer, a delete on a sealed installed segment), a freeze above e, a later buffer built and installed before the sealed commit, rule 4 claiming the seal's or a later build, bare refresh or commit, merge finish, pin wanted or release owed, resume, fence, damage, close, crash at each. Each cell names its fails-without test: group-level identity per commit against serial, refound cuts inside the long window, and fence, damage and close with item 2 pending (must answer, never hang). |
| DR2 | yes | gap | JC claims worker work (D206) | no | (b) withdraws two promises in "Waits" (design :295-301): an idle JC claims queued builds (work-conserving), and a commit's latency never includes executor queueing. A request's commit waits for its checkpoint (Xapiand shard.cc:471-484), so under a busy pool it now waits behind flush-class queueing. Publication waits one build while applies continue, so the consensus log's lag grows. D5 item 3 ("Commit and checkpoint latency", design :448) still states the old behavior. | design :295-317, :448; executor.hh:31-37; index_flush.hh:244-253, :350-353 | Rewrite "Waits" in one place. Item 2 never claims. JC claims only at rule 4, in the one-item form, at resume's retry, and for synchronous callers. Liveness rests on the executor contract (executor.hh:35-37), and the build group ends only under the close's serializer. The trigger fires on any build end, failed included. Update D5 item 3 with the new latency bound (flush-class queueing: workpool runs flush ahead of merges until `merge_age`) and the log lag (one seal build of applies), and tell Detent as for D5. The A5 rerun reports checkpoint latency p50/p99 B vs A and `log_full`. Whether commit latency may include queueing is the owner's call: (i) accept it (recommended, measured in A5); (ii) item 2 claims only when JC idles past a grace period, which can bring back the A5 effect and must be measured. |
| N1 | no | note | JC claims worker work | no | Rule 4's claim loop takes the first queued buffer in freeze order, possibly newer than a worker's running one (index_flush.hh:337). At `per_group` 1 that is real parallelism, not theft. Under (b) it fires inside the window for the first time in practice. | index_flush.hh:332-343 | A5 rerun counts rule-4 claims on JC. |
| N2 | no | note | - | no | Memory outside rule 4 in the window: copy-on-write copies of the sealed segments' deleted bits (one pending seal), and finished merges that rule 6 holds back (index_merge.hh:255), for one build. | index_flush.hh:410-420; index_merge.hh:255 | One line in D5 item 2. |
| N3 | no | note | - | no | The design says the build notifier queues installs as chore items (design :405-406). The code only unparks (`build_done`, group.hh:908-913), and installs happen at `rotate`/`settle_builds`. (b) should make that notifier the one trigger, for installs and item 2 alike. | group.hh:908-913; index_flush.hh:256-265 | Fix text or code together with DR2. |
| N4 | no | note | JC claims worker work | no | The one-item form drains every frozen buffer on JC (sweep site 2). D199 needs it. | group.hh:1262 | List it in DR1's table; no change. |

## Converge ruling re-check

Commit: strata:86a2abe8ef91 (branch quest/xapiand/strata-parallel-ingest). This head already
carries an earlier round-12 shape: item 2 keeps the chore's front in `seal_wait` and ranges pass
it (group.hh:654, :993-1007, :1309-1314, :2193; mechanisms/parallel-ingest.md "Item 2's
lifecycle"). The ruling replaces that shape. I judged the ruling as a plan against the
mechanisms at this head. No jobs.
Verdict: CHANGES. The ruling closes DR2. It closes DR1 except for one state and one event that
its lifecycle table must have before code (RR1, RR2).

**DR2: closed as a plan.** The plan does five things:
1. It restates Waits and D5 items 2-3 in one place.
2. It names the JC claim sites (the five-site sweep).
3. It fires the trigger on failures too.
4. It lists the four bounds: queueing, log lag, bits copies and held merges.
5. It takes D207's default on latency, and the A5 rerun measures it.
N3 is folded in ("build_done is the one trigger for installs").

**DR1: the table's states and events, checked against the off-queue wait.** The ruling lists
fence, damage and close. Each one reaches a waiting item 2 for these reasons:
- Workers keep building after a fence or damage, so the wait ends within one build.
- Item 2 is then queued, and `push` drops it with `group_fenced` (group.hh:884-899), or
  `refuse_damaged` takes it.
- Close takes `checkpoints_` (group.hh:446). It waits behind the held checkpoint and never
  preempts it.
- The build group ends only in `end_builds` under that serializer (index_flush.hh:350-353).

Two items are missing:

- **RR1: woken while the seal's builds are still running.** The plan says "waits for the build
  notifier, then queues item 2". That leaves the wait's condition and its readers undefined:
  - Off the chore, the only signal at this head is `builds_finished`. It is one counter for
    every buffer, bumped once per posted task, including a task whose claim failed
    (index_flush.hh:247-251).
  - Which builds are "the seal's" lives in JC's `frozen_` (settle_seal, index_flush.hh:699-702),
    and JC mutates it during the window.
  - So a later buffer's build ends first, through rule 4's freeze or `freeze_owed` with
    `per_group` > 1, and wakes the wait. Item 2 then runs while the seal's build still runs.
  - "Item 2 never claims" leaves `settle_seal` answering `wait`. At this head, `wait` maps to
    `seal_wait`, which holds the front (the shape the ruling replaces), or to `build_wait`, which
    parks the whole chore (A5's stall in another form).
  - The converse also holds. A seal build that JC ran (a rule-4 claim, or a synchronous caller)
    fires no notifier until its worker's no-op task runs, so "fired on every build end" is false
    at this head.

  The fix comes before code. Item 1 hands `checkpoint_held` the seal's `build_job` handles, taken
  on the chore. The off-queue wait reads their atomic states in a loop on the notifier, keeping
  the no-lost-wakeup read, and queues item 2 only when none is queued or running. The other
  option: item 2 answers "wait again", and `checkpoint_held` re-waits off the queue. Either way,
  the notifier fires from `run_build`'s end wherever the build runs, or the plan states the
  no-op task's queueing as the bound. The table gains three things:
  - A state, "woken, the seal's builds not all ended".
  - Two events, "a later buffer's build ends first" and "the seal's build ends on JC".
  - A fails-without test for each: a held executor that finishes a later build before the seal's
    build.

- **RR2: the caller cancels during the off-queue wait.** `checkpoint(token)` and
  `checkpoint_held(token)` take a `cancel_token` (group.hh:428, :1351). Today it reaches only
  `driver().checkpoint`, and `on_chore_step` ignores it. If the new wait honors the token,
  `checkpoints_` is released with a seal pending. That breaks "one group seal pending at most"
  (group.hh:429; index `seals_`), and the next item 1 seals over it. The plan has to state that
  the wait is not cancellable, or that a cancel only detaches the caller while item 2 still runs
  under the serializer. The table needs the cell and a test.

Every other DR1 cell carries over from the D206 check: builds that end built or failed,
installed with the commit owed, the commit failed and reinserted, covered by a bare commit,
applies and freezes above e, rule 4 claims, pin or release (the one-item form waits behind the
serializer), merge finish, resume's retry (item 2 reaches it through `settle_builds`, index_flush.hh:313-322;
list it as JC's retry site, not an item-2 claim), and a crash at each.

### Findings

| ID | Blocking | Kind | Class | Regression | Finding | Evidence | Fix |
|---|---|---|---|---|---|---|---|
| RR1 | yes | gap | JC claims worker work (D206) | no | The off-queue wait has no defined "the seal's builds ended" that can be read off the chore. The counter is shared by all buffers and bumped per posted task. A later build's end wakes it early. Item 2, which never claims, then has only the front-holding `seal_wait` or the chore-parking `build_wait`. A seal build that JC ran fires no notifier until its worker's no-op task runs. | index_flush.hh:247-251, :699-702; group.hh:931, :993-1007 | Item 1 hands over the seal's `build_job` handles. The wait loops on their atomic states, with the notifier as the wake and the no-lost-wakeup read; or item 2 answers "re-wait". Fire from `run_build`'s end, or state the bound. Add the table state "woken, seal not ended" and the events "later build ends first" and "seal build ends on JC", each with a fails-without test (a held executor that finishes a later build first). |
| RR2 | yes | gap | JC claims worker work (D206) | no | The cancel token is missing from the event list. If the new wait honors `checkpoint_held`'s token, the serializer is released with a seal pending, and the next item 1 seals over it. | group.hh:428-430, :1351-1356; index_commit.hh seals_ | State that the wait ignores the token, or that a cancel detaches only the caller. Add the table cell and a test. |
| RN1 | no | note | - | no | This head's round-12 shape has to be removed in round 12, not kept beside the new one: `seal_wait`, `sealing_`, `work::range` passing the front, the old "Item 2's lifecycle" table, and mutants seal-claims and seal-blocks, which need new targets. | group.hh:654, :667, :1001-1007, :2193; mechanisms/parallel-ingest.md:96-125 | Rewrite the table for the off-queue shape. |
| RN2 | no | note | - | no | Install items queued by the notifier race item 2's push from another thread. Either order is safe only if both are idempotent: item 2 installs the seal's built buffers itself (`install_ready`), and a late install item finds nothing. | index_flush.hh:256-265 | One sentence in the design, and one test with each order. |
| RN3 | no | note | - | no | After the wait, item 2 also queues behind the chore's queued ranges. That part is unchanged from today, and consensus's in-flight bound limits it. | group.hh:1356 | Waits states it next to D207's executor queueing. |

## Converge ruling third check

Commit: strata:86a2abe8ef91 (branch quest/xapiand/strata-parallel-ingest; the ruling is a plan for round 12, whose code is not written yet).
Verdict: APPROVE. The re-ruling (state.json converge ruling text) closes RR1, RR2 and RN1-RN3:
- RR1: the wait loops on the seal's own `build_job` states. Item 1 takes those handles on the chore, and the wait never reads `builds_finished`. The notifier fires from `run_build`'s end, so a seal build that JC ran (any of the four JC claim sites) wakes it. The table adds the state "woken, seal not ended" and the events "a later build ends first" and "a seal build ends on JC".
- RR2: a cancel detaches only the caller. The serializer stays held until the seal commits, so at most one seal is ever pending. Cancel is in the table with a test.
- RN1: the earlier round-12 shape is removed, not kept beside the new one. RN2: install items and item 2's push are idempotent in either order, with a test per order. RN3: Waits states that item 2 also queues behind the chore's ranges.

One case the ruling does not name is safe. `drop_builds` fails a queued seal build without running `run_build`, so the notifier never fires for it. It runs only under close's serializer (index_flush.hh:350-368, group.hh:446), after any waiting checkpoint has finished, so no wait can be stranded on it. The round-12 correctness and durability re-checks should confirm this in code.

### Findings

| ID | Blocking | Kind | Class | Regression | Finding | Evidence | Fix |
|---|---|---|---|---|---|---|---|
| RT1 | no | note | JC claims worker work (D206) | no | A build that `drop_builds` fails never goes through `run_build`, so no notifier fires for it. Only close reaches it, under the serializer, after the waiting checkpoint is done. | index_flush.hh:357-368; group.hh:446 | One table cell ("dropped at close: unreachable while a wait is pending"), checked in round 12's durability re-check. |
