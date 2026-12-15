State: waiting on jobs at strata:0bb64589, pushed: gate 261215-145025-da2699, targeted 261215-145025-07b737, assert-on 261215-145025-66fdf1, verify 261215-145026-c1be16, TSan 261215-145028-73cebd + 261215-145042-4c9a2c, mutants kick-two-hops 261215-145051-b170b6, spawn-two-hops 261215-145049-8215cb, kick-spawns 261215-145045-5e814c, 56 reruns, A5 261215-145748-d684c8..145759-e2db36 (Next -16)
Quest: .campaign/xapiand/quests/strata-parallel-ingest.md (the lead's; never edit it)

## Doing

Phase 1 (strata:e79f2888): freeze (newest list, freeze number, ids and identities), build (a
function of the buffer and its plan), install (segs_ in id order, deferred deletes, pending
renames); rule 1, rule 2, the install's key scan removed. `test/ingest_identity.cc` and
`test/digest_vs_ref.py ... PROGRAM` compare file bytes per commit with main.

Phase 2 (strata:d556ffd5): `executor::open_for(work_kind)` (R1's distinct name), a flush-class
build group per index, `run_build` static over a `build_env` (never touches the index), the
state word with claim, `await_build` (synchronous callers: claim or `atomic::wait`, R2),
`rotate()`/`drain_builds()` behind `group_access` (freeze only when the active buffer was due,
rule 4's stall at 2L claiming queued builds, `wait` only for a worker's), the group's
`step::build_wait` parking with a count read before the rotate (no lost wakeup), a checkpoint
draining builds before its capture, a failed build's stall and retry with its ids.
Tests: `test/parallel_ingest_test.cc` (identity under held/reordered builds vs the inline run, byte
for byte per commit; memory_bound; build_enospc); mutants `test/parallel_ingest_mutants.py`.

## Next

-16. Round 14, regressions (2026-12-15, contributor takeover at strata:d068446c).
   - Failures at ef5509e5 (gate 026069, verify 8e68d5, assert-on dfc02c, targeted de5bb8):
     group_voters seeds 3/25/49/51 "settles by an install", group_refound points seed 2 "both ends
     are reached", group_repair crash dry run "settles by the reinstall". Reproduced locally at
     d068446c (Release, quiet light).
   - Bisect: 9304143b is the only code commit in 06f90d83..ef5509e5 (946eb7fc bench, ef5509e5
     ctest), so I split it. L2 is not the cause: reverting only kick()'s post_call (L2 kept) passes
     all three (voters 802 acknowledged, 901 applied, 715 stalled steps, 124 checkpoints).
   - Root cause (L1's kick): `chore_.post_call(&start_drain)` then start_drain's `task::spawn`
     posted the drain again: two hops where a spawn on the chore's thread takes one, so every drain
     started a turn late and every simulated schedule shifted. Repair's dry run: healed() is
     vacuous while the rebooting replica is not yet open, so the reinstall must land inside
     settle(); one turn late it settled first (damaged 1, marked 1, installs 0; a second
     healed() then installs once). Not a durability defect; the tests' seed coverage caught it.
   - Fix strata:0bb64589: `strata::spawn_from_any` (executor.hh) spawns through a scheduler whose
     post is strata::wake (one hop, roots linked); kick() uses it, start_drain gone. The three
     tests pass with the pre-round-13 schedule's exact counts. L2 (seals_.clear(), a missing seal
     is ended) unchanged. No test expectation changed.
   - Missing test: nothing checked that a same-thread start keeps a spawn's place. Added
     spawn_from_any_test (order A,T,B inside a run and between runs; another thread's start runs
     on the driver; roots linked); mutants spawn-two-hops (killed: order A,B,T) and kick-two-hops
     (group_voters_test: the four seeds fail).
   - Round 13 evidence read: A5 rows all exit 0 (VM C-wiki 269f70: 80 rows, log_full 0, no error
     lines; "failed" in the brief is "ran other code"); C-logs/C-wiki/VM rows 80 each, per_group 2
     40, 10k 72, profile 4. TSan 7f5892 and the lead's dee0bf exit 0, no reports.
   - Local at 0bb64589 (Release, quiet light): group_voters, group_refound, group_repair,
     group_build_wait(+inline), group_footprint, flush_memory, apply_atomic, parallel_ingest,
     parallel_ingest_crash, catalog_post_lifetime, spawn_from_any: 16/16 pass. Mutants
     spawn-two-hops and kick-two-hops killed.
   - Evidence at strata:0bb64589 (pushed), reruns of round 13's (criteria kept), 120 min each:
     gate 261215-145025-da2699, targeted 261215-145025-07b737, assert-on 261215-145025-66fdf1,
     verify build-test 261215-145026-c1be16, TSan 261215-145028-73cebd, prospect integration
     261215-145029-93070c, refound 1-17 261215-145029-0b9d81; refound 18-33 261215-145725-424665,
     prospect cases 261215-145723-451bc8, prospect TSan 261215-145724-851a4b. New: TSan
     spawn_from_any + build_wait inline 261215-145042-4c9a2c (A4); --fails-without
     kick-two-hops 261215-145051-b170b6 (A3), spawn-two-hops 261215-145049-8215cb (A2),
     kick-spawns 261215-145045-5e814c (A4, its line changed). Round 13's 54 mutants and refound's
     reclaim-unordered, queue-unordered rerun at 0bb64589 (--commit):
     261215-145536-092489 261215-145537-c1f43e 261215-145538-8813fb 261215-145540-bff6f2
     261215-145541-bb2fb2 261215-145542-e0d152 261215-145543-54b9a4 261215-145544-442905
     261215-145545-e53d1c 261215-145546-d1463b 261215-145547-fddc29 261215-145549-be0d09
     261215-145550-428be2 261215-145551-4eee17 261215-145552-c99cfb 261215-145554-0d7387
     261215-145555-034e25 261215-145556-67606d 261215-145557-621185 261215-145558-25fb7b
     261215-145605-d1ba44 261215-145606-84dd06 261215-145607-e4a462 261215-145608-26cbae
     261215-145610-81253a 261215-145611-f19baa 261215-145612-e99f11 261215-145613-fd0af4
     261215-145615-7c5c1e 261215-145616-5c5392 261215-145617-e660c6 261215-145618-1169e8
     261215-145619-6ea12d 261215-145620-756f8a 261215-145622-42ade3 261215-145623-2b8969
     261215-145624-b2266c 261215-145625-ed6dc4 261215-145626-21c3c8 261215-145628-2ab0d5
     261215-145629-d55657 261215-145630-41189f 261215-145631-6846c8 261215-145632-05d4d5
     261215-145634-e2d606 261215-145635-ded36b 261215-145636-2e9fda 261215-145637-f75cef
     261215-145639-45f4d4 261215-145640-2d43ba 261215-145641-296a40 261215-145642-0c8beb
     261215-145644-6bbfbe 261215-145646-de6ed8 261215-145647-5bde38 261215-145648-aa8275
   - A5 rerun (kick is on the ingest path): build 261215-145748-d684c8, macOS C-logs
     261215-145750-b8e6f6, C-wiki 261215-145751-f129ac, per_group 2 261215-145752-8722ac, 10k
     261215-145754-bd8c0c, profile 261215-145755-a864f0, VM build 261215-145757-d92ebe, VM C-logs
     261215-145758-656de2, VM C-wiki 261215-145759-e2db36. Exclusive rows keep their 10-minute
     cap (the tool refuses 120 for exclusive), light ones their own bounds (one chained call).
   - Not rerun: the brief's older superseded rows (071518-b04ab8, 180001-4c9f30, 180002-a4caef,
     222254-58b58d, 085612-759f5d/a1a447, 093913-a15ffc, 093918-3b7772): later reruns above
     carry the same checks.
   - Next: read every job; any failure or survivor is round 15. Then the A5 table
     (test/group/ingest_bench_summary.py per row) in docs/perf/parallel-ingest.md.

-15. Round 13 (2026-12-15, contributor takeover at strata:06f90d83): L1-L4, DU11-DU16.
   - L1 (cross-thread wake): `strata::wake(sched, h)` in executor.hh: task's `post_call` (resume
     hop) where the scheduler has it, else `post` (a scheduler without post_call takes post from
     any thread; a heavy reference keeps its lane). Sites reached from a worker thread, swept:
     group.hh `build_done` (the seal waiter's wake), `kick()` (now `chore_.post_call(&start_drain)`,
     `running_` keeps the group alive until the drain), catalog_pin.hh `deliver` (an open's
     delivery on a pool thread). Every other `post(` in group.hh runs on the chore or the loop
     (chore->caller), index_flush/index_merge/index_storage post to executors (thread-safe).
     Outside the file set: group/install.hh:265 window_awaiter's fetch callback (`home.post` from a
     fetch's thread) is the same class: the lead's.
   - Tests: `group_build_wait_test inline MODE` (loop and chore inline_schedulers the test thread
     drives, builds on a worker thread); `catalog_post_lifetime_test` gains an inline-scheduler
     delivery from a pool thread. Mutants (TSan build): wake-posts (inline checkpoint),
     kick-spawns (inline after-park), deliver-posts (catalog_post_lifetime_test).
   - L2=DU11: `install()` does `seals_.clear()`; `seal_void` = no seal pending at e;
     `seal_state::voided` and commit_sealed's branch removed; item 2 no longer calls commit_sealed
     for an ended seal. Tests: `parallel_ingest_crash_test install-orphan` (index: probes 480f0a +
     5a8eb2 merged, control with item 2 run), `group_install_bundle_test seal-damage` (damage
     during the wait, item 2 refused replica_damaged, repair, seals 0, a forced posted merge
     publishes at the next checkpoint). Mutants install-leaves-seal (crash install-orphan),
     install-leaves-seal-group (seal-damage). Table's damage cells and the D209 paragraph fixed.
   - L3: mutant drop-no-notify (group_install_bundle_test seal).
   - L4: `main_seg_files` renamed `writer_seg_files` (files created on the writer's thread, not
     claims; comment says so); summ.py committed as test/group/ingest_bench_summary.py.
   - DU12: the redundant `voided` flag is gone (L2). DU13, DU15, DU16: confirmations, no change;
     DU16's one exception (damage) is DU11's fix. DU14: a cut while a worker's build writes
     during the install's copies leaves orphans below the copies' ids only; no case added (note).
   - Commits strata:9304143b (L1, L2, tests, mutants, docs), 946eb7fc (bench name, summary
     script), ef5509e5 (ctest: group_install_bundle_seal-damage, group_build_wait_inline).
   - Local (quiet light): Release: crash install-orphan (seals 0, merges pending 0 both runs, the
     later merge live), crash install-seal (waiting 18 cuts, built 24), group_build_wait_test
     inline (all 8 modes), install_bundle seal and seal-damage (3 seeds: item 2 refused with 1 seal
     pending, image at 10, 1 merge after the repair, 0 pending after the next checkpoint 34),
     catalog_post_lifetime: pass. Mutants killed: install-leaves-seal (seals 1, merges pending 6,
     later merge not live), install-leaves-seal-group (1 seal pending, 1 of 1 merge pending),
     drop-no-notify (the waiting checkpoint never answers). TSan (RelWithDebInfo, build-tsan):
     inline all modes, checkpoint, catalog_post_lifetime, seal-damage: 0 reports; wake-posts,
     kick-spawns, deliver-posts each killed by 1 TSan report.
   - A5 pre-check: B at ef5509e5's sources (946eb7fc's code), 24 runs at 200k C-logs, 1 and 4
     workers, light: 0 stalls, 0 crashes (before: 2 stalls + 1 SIGBUS in 24, fbf757). Light,
     indicative only: docs/s median 166k (1w) / 163k (4w), workers 49% busy, cp_p99 median 83 / 90
     ms, writer-built segment files 7.5 of 36.
   - Evidence at strata:ef5509e5 (pushed): targeted A2 261215-115824-de5bb8; TSan A4
     261215-115829-7f5892; verify build-test 261215-115722-8e68d5; reruns: gate 261215-115716-026069,
     assert-on 261215-115715-dfc02c, prospect 261215-115716-395792, refound 1-17 261215-115717-32bbf9.
     New mutants (--fails-without): wake-posts 261215-115834-ea58c8, kick-spawns
     261215-115839-fb4f20, deliver-posts 261215-115843-cd6a2f (A4, TSan build, slot
     xapiand-spi-mtsan); install-leaves-seal 261215-115849-8cb2ac, install-leaves-seal-group
     261215-115854-11adef (A3); drop-no-notify 261215-115859-7b513e (A2). Earlier mutants rerun at
     ef5509e5 (`campaign job rerun --commit`, criteria kept): item2-commits-void
     261215-115540-01bf86; 261215-115636-524659 261215-115636-186516 261215-115637-6edfeb 261215-115637-879da4 261215-115638-453740 261215-115638-b9dfb7 261215-115639-a39a98 261215-115639-a0da85 261215-115640-d42014 261215-115640-7f8b3b 261215-115641-08a2fa 261215-115641-c2d7d4 261215-115642-63ea96 261215-115643-43dfd4 261215-115643-58e099 261215-115644-638d2a 261215-115644-9ee284 261215-115645-63dac4 261215-115646-fdbe3d 261215-115646-96bf29 261215-115647-77fc14 261215-115647-1e3982 261215-115648-c6f5f1 261215-115648-72bdf0 261215-115649-de782c 261215-115649-6e1079 261215-115650-eff0b8 261215-115651-ac6479 261215-115651-42e727 261215-115652-714a4d 261215-115652-34c73f 261215-115653-2c0797 261215-115653-8f8fc8 261215-115654-a83185 261215-115655-d0812b 261215-115655-54861f 261215-115656-8ac750 261215-115656-215650 261215-115657-1c2ce9 261215-115657-0c5c16 261215-115658-15b2b9 261215-115659-dc8daf 261215-115659-3708df 261215-115700-4caa49 261215-115700-933af5 261215-115701-0ab9f2 261215-115701-dd2973 261215-115702-083776.
   - A5 at ef5509e5 (OUT ~/.scratch/xapiand/strata-parallel-ingest-a5/r13, slot xapiand-spi-a5,
     chained): build 261215-115915-213209 (light; refs prospect e512c5d, main 4fdfaa23); exclusive
     macOS C-logs 261215-115917-0fc788, C-wiki 261215-115919-8fa41c, 2 builds per index
     261215-115921-41b129, 10k diagnostic 261215-115923-9efe97, profile 261215-115926-ffcbbd; VM
     (port 18782) build 261215-115928-e2cb91, C-logs 261215-115930-683e02, C-wiki
     261215-115932-269f70. Next: `test/group/ingest_bench_summary.py LOG` per row, fill
     docs/perf/parallel-ingest.md's A5 table (B/A, workers busy, cp p50/p99, writer seg files),
     push once, State ready for review.
   - For the lead (never cancel jobs): 15 jobs I submitted first with `$Q` unsplit (zsh) carry
     no quest and a junk command; they fail at once and count for nothing: 261215-115450-af3c02,
     115452-7613b0, 115503-78dcdc, 115505-f9be0a, 115507-c4328e, 115509-5d84ec, 115512-a1e099,
     115514-90bba2, 115740-d5bb0b, 115742-0e06f7, 115744-01d229, 115746-379486, 115748-9698b4,
     115749-c39782, 115751-dbe057, 115753-7aa0a3, 115754-62b14c. The round-12 A5 rows still queued
     at 06f90d83 (567af1, c12f46, cd5279, 1990f6, d74e6d, 225b66, aa2d5f) run the stalling binary
     in the same slot ahead of the r13 chain: cancelling them saves up to 10 exclusive minutes each.

-14. Round 12, D209 (2026-12-15, contributor takeover at strata:e7ba2206; msg-2).
   - Mechanism: `install()` (index_checkpoint.hh) marks every pending seal void after its
     `clear_buffer()` (drop_builds fails the queued builds and fires the notifier), dropping the
     seal's share of the replaced segments; `commit_sealed` of a void seal writes nothing.
     Item 2 (group.hh complete_work) checks `group_access::seal_void` first: drops the seal,
     `made.voided`, no sync, no commit, no publication; `checkpoint_held` answers
     `{0, published_}` (the image's position). The activation never takes `checkpoints_`.
   - Docs: mechanisms "Item 2's lifecycle" gains the image-install column (waiting, woken, queued
     ahead/behind, running, done) and its paragraph; design "An image install supersedes a pending
     seal" bullet.
   - Tests: `group_install_bundle_test seal` (world, 3 voters, STRATA_GROUP_BUILDS=1; the
     replica's seal builds held on its executor via `held_builds_executor::hold`; isolated, the
     others checkpoint past it; healed, it installs; seeds 77, 3, 11 pass locally: image at 11,
     next checkpoint 13); `parallel_ingest_crash_test install-seal` (waiting and built, a cut at
     each mutation from the install through the next commit). Mutant item2-commits-void
     (group_install_bundle_test seal).
   - Bench: ingest_bench.cc prints cp_p50_ms/cp_p99_ms (periodic checkpoints, call to answer),
     seg_files and main_seg_files (segment creates on the main thread: B's rule-4 and drain
     claims; A's every build) through a counting IO; summ.py (scratch) has the columns. Compiles
     against A (main 4fdfaa23) and B headers.
   - Commits strata:d6226463 (D209: code, docs, tests, mutant), 06f90d83 (bench metrics).
   - Local (quiet light, Release): group_install_bundle_test seal passes (3 seeds); crash
     install-seal: waiting 18 cut points (before the seal 18, image 12, after next commit 6),
     built 24 (30, 12, 6); mutant item2-commits-void killed (consensus rejects the stale bundle's
     publication, reason 6, in every seed).
   - Evidence at strata:06f90d83 (pushed): targeted A2 261215-093913-a15ffc (adds
     group_install_bundle_*, crash install-seal); TSan A4 261215-093918-3b7772 (adds
     group_install_bundle_test seal); item2-commits-void --fails-without A2 261215-093924-9435a4;
     verify build-test 261215-094451-92ea19; reruns: gate 261215-094221-17c7b4, prospect
     integration 261215-094219-80b1f8, refound 261215-094220-e16337, assert-on 261215-094220-2bbb15.
   - Earlier rounds' mutants and round 12's four: `campaign job rerun` refuses fails-without jobs
     ("name that code with --commit"), so each was submitted fresh at 06f90d83, same command with
     its own configure, --fails-without --for its criterion, slots xapiand-spi-m{A,B,C,D}
     (assert: -massert, prospect: -mprospect), 45 min each:
     sealed-bits-live=261215-094624-55f2ec sealed-dead-live=261215-094629-0ebe89 
     sealed-meta-live=261215-094634-420068 meta-since-dropped-early=261215-094639-578252 
     deletes-untagged=261215-094646-48082e sealed-fields-live=261215-094651-3c1eea 
     sealed-scalars-live=261215-094657-b6cd4d deleted-since-cleared=261215-094702-95c7de 
     meta-since-cleared=261215-094708-8f4ec5 applied-since-reset=261215-094713-366241 
     stale-seal-written=261215-094718-809273 install-seal-late=261215-094723-48ad35 
     install-meta-unlisted=261215-094728-99a9b0 sealed-bits-live=261215-094624-55f2ec 
     sealed-dead-live=261215-094629-0ebe89 sealed-meta-live=261215-094634-420068 
     sealed-bits-live=261215-094624-55f2ec sealed-dead-live=261215-094629-0ebe89 
     sealed-meta-live=261215-094634-420068 meta-since-dropped-early=261215-094639-578252 
     deletes-untagged=261215-094646-48082e sealed-fields-live=261215-094651-3c1eea 
     sealed-scalars-live=261215-094657-b6cd4d deleted-since-cleared=261215-094702-95c7de 
     meta-since-cleared=261215-094708-8f4ec5 applied-since-reset=261215-094713-366241 
     stale-seal-written=261215-094718-809273 install-seal-late=261215-094723-48ad35 
     install-meta-unlisted=261215-094728-99a9b0 install-unreserved=261215-094943-92ef43 
     landings-partial=261215-094949-800fb8 freeze-unreserved=261215-094956-a812fc 
     seals-off-lease=261215-095002-8def2b reclaim-unordered=261215-095009-15826d 
     queue-unordered=261215-095016-c3feb5 unsynced-reset-all=261215-095023-c41606 
     sealed-files-unordered=261215-095029-bc4453 open-scan-off=261215-095035-7cdb09 
     rule1-off=261215-095040-272525 deferred-dropped=261215-095046-b035a6 
     deferred-at-freeze=261215-095052-1d5b17 rule2-off=261215-095058-ecc629 
     freeze-always=261215-095103-5a2b5c stall-at-=261215-095109-015256 
     stall-off=261215-095114-43a5cc retry-new-id=261215-095120-6d3aac 
     failure-ignored=261215-095126-681671 reservation-kept=261215-095131-dbc28d 
     close-refuses-workers=261215-095135-4cd2ad jc-waits-group=261215-095140-9b9ff3 
     install-on-completion=261215-095144-635dae rule1-off=261215-095040-272525 
     deferred-dropped=261215-095046-b035a6 deferred-at-freeze=261215-095052-1d5b17 
     rule2-off=261215-095058-ecc629 freeze-always=261215-095103-5a2b5c 
     stall-at-=261215-095109-015256 stall-off=261215-095114-43a5cc 
     retry-new-id=261215-095120-6d3aac leftover-kept=261215-095224-59dc34 
     notifier-kept=261215-095228-6cb741 failure-ignored=261215-095126-681671 
     reservation-kept=261215-095131-dbc28d build-self-wait=261215-095239-42dd36 
     close-refuses-workers=261215-095135-4cd2ad jc-waits-group=261215-095140-9b9ff3 
     install-on-completion=261215-095144-635dae rule7-live-view=261215-095251-5b953f 
     rule1-off=261215-095040-272525 deferred-dropped=261215-095046-b035a6 
     deferred-at-freeze=261215-095052-1d5b17 rule2-off=261215-095058-ecc629 
     freeze-always=261215-095103-5a2b5c stall-at-=261215-095109-015256 
     stall-off=261215-095114-43a5cc retry-new-id=261215-095120-6d3aac 
     leftover-kept=261215-095224-59dc34 notifier-kept=261215-095228-6cb741 
     failure-ignored=261215-095126-681671 reservation-kept=261215-095131-dbc28d 
     build-self-wait=261215-095239-42dd36 close-refuses-workers=261215-095135-4cd2ad 
     jc-waits-group=261215-095140-9b9ff3 install-on-completion=261215-095144-635dae 
     kick-lost=261215-095411-a37a5d park-no-reread=261215-095416-8c35ca 
     rule6-gate-off=261215-095420-f1b9f0 drop-keeps-claim=261215-095425-82cc85 
     build-owned-off=261215-095429-d735d9 -=261215-095432-56149c -=261215-095436-1f1175 
     -=261215-095440-911594 -=261215-095444-68382d
   - A5 at strata:06f90d83 (rerun, exclusive macOS; VM port 18782): C-logs 261215-094938-4fe5ba,
     C-wiki 261215-094939-567af1, C-wiki per_group 2 261215-094939-c12f46, 10k diagnostic
     261215-094940-cd5279, profile 261215-094940-1990f6; VM build 261215-094941-d74e6d, C-logs
     261215-094942-225b66, C-wiki 261215-094942-aa2d5f. Submitted before the targeted run ended
     (it passed locally) so A5 runs once; a failing evidence job means a new head and a rerun.
   - Landed results: at e7ba2206 targeted a1a447, TSan 759f5d, prospect 789368, assert-on
     4462f0, verify dfab93 passed; mutants item2-claims 13f739, wait-any-build 58dfc8,
     wait-cancels ba792b killed; db049f (notifier-in-task) cancelled; gate 0dee30 cancelled
     (superseded by 17c7b4). At 06f90d83: item2-commits-void 9435a4 killed.
   - Next precise: when the A5 rows end, `python3 ~/.scratch/xapiand/strata-parallel-ingest-a5/summ.py
     <each row's job out>` (columns: B/A at 1/2/4/8, A/A spread, busy, cp p50/p99, log_full,
     main seg files / all), then docs/perf/parallel-ingest.md's A5 table; read every mutant and
     evidence job; any survivor or failure is the next round.
-13. Round 12 restarted (2026-12-15, the approved converge ruling: D206/D207, design checks DR1-DR2,
   RR1-RR2, RN1-RN3, RT1). strata:86a2abe8's shape removed (seal_wait, sealing_, running_item_,
   work::range, settle_builds' claim flag, its table, mutants seal-claims/seal-blocks).
   - Mechanism: item 1 takes the seal's build_job handles (group_access::seal_builds); off the chore
     checkpoint_held waits in seal_built (seal_awaiter: states read under mu_, build_done wakes it;
     a later build's end re-waits), then queues item 2 at the back; its settle_seal claim loop finds
     none queued. The notifier (build_signal::ended) fires at run_build's end wherever it runs and in
     drop_builds for each queued build it fails. The wait takes no token.
   - Docs: mechanisms/parallel-ingest.md "Item 2's lifecycle" (states waiting / woken seal not ended /
     queued / running / done x later build first, seal build ends on a worker, on JC, fails, applies,
     cancel, fence, damage, close, drop_builds, power cut; each cell's test); design "Waits" and D5
     items 2-3 rewritten per D207; installs text fixed (N3: notifier only unparks/wakes).
   - Tests: group_build_wait modes checkpoint, close, later-first (2 workers), seal-on-jc (paused
     worker, rule 4 on JC), cancel, fence; crash past-seal on the handles. Mutants item2-claims,
     wait-any-build, wait-cancels, notifier-in-task.
   - Commits strata:6048ba50 (table, Waits, D5), 0928fa8b (mechanism, tests), e7ba2206 (no executor:
     no handles; group_footprint and group_lone_voter hung at close without it).
   - Local (quiet light, Release): group_build_wait 8 modes pass; crash_past_seal 21 cut points
     (before 22, at 18, after 2); parallel_ingest, flush_memory, apply_atomic, group_footprint,
     group_lone_voter (195 events, 2202 second crashes) pass; mutants item2-claims, wait-any-build,
     wait-cancels, notifier-in-task killed.
   - msg-1: done as ruled (D206 option b in the D207 shape above).
   - Evidence at e7ba2206: gate build-test 0dee30 (A1-A4 suite), targeted df87a9->a1a447, TSan
     (parallel_ingest, flush_memory, group_build_wait all 8 modes) 759f5d, prospect integration
     789368, refound mutants 2bed1b (A3), assert-on 4462f0; mutants --fails-without A2:
     item2-claims 13f739, wait-any-build 58dfc8, wait-cancels ba792b, notifier-in-task db049f;
     verify build-test dfab93.
   - A5 rerun (same bench and jobs, base strata main 4fdfaa23): macOS exclusive C-logs b561c5,
     C-wiki cdac9b, C-wiki per_group 2 5b1370, 10k diagnostic bc843d, profile f99ec4; VM (port
     18782) build 73e016, C-logs 072cd3, C-wiki 5e513c. Next: summ.py per row (B/A 1/2/4/8, A/A
     spread, worker busy %, checkpoint p50/p99, log_full, rule-4 claims), docs/perf A5 table.
     Bench gap (checked): ingest_bench.cc's row line has log_full, busy shares and idle passes, but
     no checkpoint latency and no JC build count. Next precise: in test/group/ingest_bench.cc time
     each g.checkpoint() call (steady_clock around the co_await; print cp_p50_ms/cp_p99_ms on the
     row line) and count "seg-" creates on the main thread through an IO wrapper (rule-4 claims:
     the lone voter has no pins or releases, and item 2 never claims); add both columns to
     ~/.scratch/xapiand/strata-parallel-ingest-a5/summ.py; commit; `campaign job rerun` the eight
     A5 ids above (it replaces queued ones); then docs/perf/parallel-ingest.md's A5 table.
   - Next also: the earlier rounds' mutant evidence (A2-A4 ids `campaign brief` lists as "the code
     its mutation reverts, or its test, changed (test/parallel_ingest_mutants.py)") reruns at
     e7ba2206 with `campaign job rerun ID...` (queue was 39 deep at 09:10; not yet submitted).
   - Detent told: msg to detent (msg-1282 for the lead) on commit latency, log lag, cancel.
   - Rulings I made: (1) N3 by text: installs stay at rotate / item 2 / flush(); the notifier only
     unparks and wakes; install-order evidence is crash past-seal (a range's rotate installs first)
     and checkpoint (item 2 installs). (2) drop_builds fires the notifier for each queued build it
     fails: an image install's clear_buffer (index_checkpoint.hh:79) runs drop_builds on the chore
     while a checkpoint may wait, which RT1 did not name; without it the wait strands. (3) No
     executor: no handles, item 2 runs the builds (serial path).
   - Open for the lead (durability lens): an image activation (activate_image -> adopt ->
     install_checkpoint) does not hold checkpoints_ and leaves seals_ pending; item 2 queued after it
     would commit_sealed a pre-install seal over the installed state. The window existed before (b)
     between item 1 and item 2's push; (b) widens it to a build. Recommendation: install_checkpoint
     drops pending seals and item 2 answers "superseded" (no commit) when its seal is gone; or the
     activation takes the serializer. Not built: it changes the install contract.
   - Damage cell: no group test of its own (same queue path as fence).
-12. Round 12 (2026-12-15, D206 option b). Lifecycle table first: strata
   docs/mechanisms/parallel-ingest.md "Item 2's lifecycle" (states queued / running / seal_wait /
   committing x a build ends / a range applies / a call or notice / next checkpoint / close / the
   seal's build fails / fence or damage / power cut; durability: the seal's cut at P_b, build_owned
   until install, freeze all or nothing, the lease; bounds: rule 4 at 2L, consensus LogFull, JC
   never waits on item 2). Mechanism: complete_work calls settle_seal(ix, e, false) (no claim
   with an executor); a wait answers step::seal_wait; drain() keeps the item at the front
   (sealing_, sealing_seen_ = the count read before the settle) and runs the range behind it
   (work::range) until the count moves; calls and notices wait behind it. fence_local keeps the
   running item (running_item_, which may be the second), not the front; queue removal by item.
   Class sweep (JC running a build a worker was meant to take): rotate rule 4 (kept: memory
   bound), drain_builds one-item form (kept: nothing passes D199), flush()/await_build (kept:
   synchronous callers), settle_builds' retry after resume (kept: once), drop_builds (claims to
   fail, runs none), freeze/seal (post only). Test executor (group_catalog_borrow.hh): held builds
   run as their own task on the chore scheduler (the test's worker), not only by the writer.
   Tests: group_build_wait checkpoint (8 writes apply past item 2 while its seal's build waits
   queued behind a blocked one; 0 segments built off the worker) and close (close while the
   build blocks; reopen holds every key at its last version); parallel_ingest_crash past-seal
   (cut at every mutation from the workers' builds through the sealed and next commit); mutants
   seal-claims, seal-blocks.
   - strata:86a2abe8. Local (quiet light, Release): group_build_wait 4 modes pass (checkpoint:
     8 writes past item 2, 0 segments off the worker; close: 116 of 116 keys at their last
     version after the reopen); crash_past_seal 21 cut points (before 22, at 18, after 2);
     parallel_ingest pass; lone voter builds sample (stride 40) ok; refound builds 63 cases ok;
     mutants seal-claims and seal-blocks killed.
   - Queued at 86a2abe8 (pushed; CI on push): A5 r12 macOS C-logs be72d0, C-wiki 4274cb
     (exclusive, out dir ~/.scratch/xapiand/strata-parallel-ingest-a5/mac12); VM build 738694,
     VM C-logs d59a7a, VM C-wiki 388c9c; TSan probe 412be4 (parallel_ingest, flush_memory,
     group_build_wait 4 modes); targeted probe 77e517 (round 11's df87a9 command).
   - `campaign job rerun` of round 11's evidence batch (d20868 gate, df87a9, b2e59f, a8f6cb,
     07d192, 291f10) refused: "converge strata-parallel-ingest: its ruling waits for a design-lens
     APPROVE". Next once ruled: rerun those six with --for as before, `--fails-without` mutants
     seal-claims and seal-blocks (`python3 test/parallel_ingest_mutants.py build NAME`, A2),
     `campaign verify strata-parallel-ingest`; then the A5 table in docs/perf/parallel-ingest.md
     (summ.py per row: B/A at 1/2/4/8, A/A spread, worker busy %).

-11. A5 round 2 (2026-12-15, contributor A5), strata:08cfb269.
   - Rejection root-caused (local, quiet light): consensus LogFull (reason 3) refused a proposal on
     A (strata main) at 6,900 acked documents, from 10k documents up; B passed at every size. Traced
     checkpoints: main's publishes ~32 entries after its start (its commit builds the segment
     inline), the branch's 16-30; the bench's 64-entry log (60 usable) is under 10 (cadence) + 16
     (in flight) + ~32 (lag). Not a product defect: LogFull is consensus's answer to a full log, and
     a host checkpoints and proposes again (Xapiand shard_group.h propose_entry). Bench misuse fixed
     in 08cfb269: LogFull ranges re-proposed after the next checkpoint (row field log_full counts
     them), reasons named, 1,024 entries / 1 MiB between checkpoints.
   - Smoke finding settled locally (light, indicative only): at 3,000 docs C-wiki never rotated a
     buffer; at 20k-50k B's workers build (C-wiki 50k 4 workers: workers 1.05 CPU-s, JC 1.67 vs A
     2.35 CPU-s). Builds do run off JC. But JC idles 25-35% (idle passes) while the build lane is
     19-46% busy: the checkpoint's drain_builds (claim, then wait) serializes the lane at every
     checkpoint. Light numbers: C-logs 200k 4w A 155k B 143k; C-wiki 50k 1w A 17.8k B 20.6k, 4w
     A 21.2k B 20.0k; at 10k cadence C-wiki 4w A 22.1k B 24.1k. Exclusive rows decide.
   - Queued: macOS C-logs c29b04, C-wiki 458828, C-wiki per_group 2 b662e5, 10k diagnostic
     92c845, profile e9a8d7; VM build f2ebcd, VM C-logs d471f7, VM C-wiki dc8341.
   - JC's wait located (light probe, instrumented copy ~/.scratch/xapiand/strata-parallel-ingest-a5/dbg/
     bench-b, uncommitted: counts idle passes while a checkpoint is in flight): 100% of B's idle
     passes fall inside a checkpoint (C-wiki 4w: 35,393 of 35,393 at 1k cadence, 21,649 of 21,649
     at 10k; C-logs 2,210 of 2,210). Rotations (rule 4) never stall JC; the checkpoint's item 2
     (complete_work -> settle_seal: claim queued builds onto JC, park at the chore's front on a
     running one) holds every later apply until the seal's build ends, so the seal's build is on
     JC's critical path and only the ~16 in-flight entries overlap it. That is the next limit to
     name in the doc: builds leave JC's CPU (B's JC CPU 1.47-1.67 s vs A 2.25-2.35 s on C-wiki 50k)
     but not JC's wall time at a checkpoint. Fix direction (outside this quest's A5): item 2 not
     blocking applies (commit the seal when its build lands, applies continuing), or checkpoints
     less often than the buffer rotates.
   - Exclusive macOS rows (strata:08cfb269, all exit 0, log_full=0 everywhere): B/A 0.96-1.05 at
     1/2/4/8 workers on C-logs and C-wiki, inside the A/A spread (median 3-10%); B workers 0-9%
     busy; C-wiki 10k cadence 0% busy; per_group 2 0-3%. Profile wiki-b: 970 of JC's 1,650 samples
     run_build under complete_work -> settle_builds; W00-W03 idle. Item 2 follows item 1 at once
     (entries in flight already applied) and claims the just-posted build. Doc section at
     strata:a3c0505c (docs/perf/parallel-ingest.md "A5"), pushed.
   Next: `python3 ~/.scratch/xapiand/strata-parallel-ingest-a5/summ.py LOG` per row; bucket the
   profiles (prof/{logs,wiki}-{a,b}.txt) for JC's wait; write docs/perf/parallel-ingest.md's A5
   section; push; State by outcome (no win on C-logs = state it, name the next limit).
-10. A5 (2026-12-15, contributor A5). Bench test/group/ingest_bench.cc + ingest_bench.sh (test/**, the
   file set; the design named bench/group_ingest.cc, outside it): lone-voter strata::group on
   prospect's search layout, inline loop+chore on the main thread, builds/merges on a WorkPool
   (reserve 0), in-memory faultfs, checkpoint every 1,000 acked docs. A = strata main 4fdfaa23,
   B = the branch, one prospect (e512c5d) and one dep set; ABAB rounds. Smoke 261215-061123-120c84
   (light). Next: exclusive rows per corpus on macOS (each job <= 10 min); Linux in the
   document-gate VM (port 18782, Xapiand's, stopped; task-named dir ~/spi-a5 in it), else the
   gap stated. Then docs/perf/parallel-ingest.md's A5 table, evidence, push, "ready to land".
   Smoke finding (3,000 docs, too small to judge): on C-wiki B's workers did no work (0.000 s):
   with a checkpoint every 1,000 documents the buffer never rotates between checkpoints, and the
   checkpoint's drain claims its queued build on JC (claim, then wait), so B ran as A. The 10k
   diagnostic (127ff6) tests that; the per-thread profile (ed540d) splits JC.
   Resume: `python3 ~/.scratch/xapiand/strata-parallel-ingest-a5/summ.py LOG` on each row's log
   (`campaign job show ID` names it) gives the table (medians, B/A per pair, A/A spread, busy
   shares); profiles in ~/.scratch/xapiand/strata-parallel-ingest-a5/prof/{logs,wiki}-{a,b}.txt,
   bucket them with ~/.scratch/xapiand/strata-parallel-ingest/buckets.py (main thread; workers
   W00..). If L0 fails, the VM build ran without network or raced the profile's re-extract of
   OUT/src-b: resubmit L0-L2 at the head. Write the A5 section (macOS and Linux tables, A/A,
   speedup vs main, next limit), commit, cite ids in Evidence, push, State "ready to land".
-9. Round 11 (2026-12-15, new contributor), strata:1f727499. CI 49478745457 at strata:3e1fd3c2 failed
   every row (assert-on builds; the campaign's Release jobs compile owner.hh's assert out).
   - Cause 1 (16 of 17 tests, all owner_break): reproduced in an assert-on build (build-assert,
     Debug -O1) under lldb: group_lone_voter_test aborts in ~basic_index -> member destruction of
     `seals_` -> sealed_segment -> deleted_bits::drop on a shared word -> owner_only(), on the main
     thread after the destructor body's lease_scope ended (index_open.hh:63-80). seals_ is the
     branch's; its sealed segments hold shares of the live bits, which are owner-only. Not a worker:
     the work moves under the lease. Fix: close() and ~basic_index clear seals_ under the lease,
     before segs_ (index_open.hh). Mutant seals-off-lease (assert-on build only).
   - Cause 2 (apply_atomic, `reserved_ == 0 && frozen_reserved_ == 0` in flush): instrumented
     (not committed): freeze() threw at `frozen_.push_back` after moving the reservation into the
     job; the retry froze the same buffer with a zero reservation and the lost one stayed in
     frozen_reserved_. Fix: freeze() all or nothing (job, frozen_ capacity, newest, ids/identities
     capacity, drain first; freeze number, ids, bytes and reservation after); apply_pending reserves
     deleted_since_ and pushes after the bit is set. Test: apply_atomic's retry checks no
     reservation is held (fails in Release too). Mutant freeze-unreserved.
   - Sweep, every owner_only() site (owner.hh owner_only/owner_break callers: deleted_bits::share,
     deleted_bits::drop when shared, ~open_segment) reached from a worker on the branch's paths:
     1. run_build's catch `j.out.clear()` on a worker, and unwinding in streamed_segment (`seg`)
        and `j.out.push_back` (a throw after the record is made) -> ~open_segment -> owner_only:
        reachable on a worker on an allocation or read failure, counted in Release too (the pool's
        off_owner_scope). The state is not owner-only: only the build holds its records until the
        install. Fix: open_segment::build_owned, set in streamed_segment, cleared in install_built's
        no-throw part; ~open_segment checks the lease unless set (index.hh, index_flush.hh). Test:
        apply_atomic's worker sweep (a held build run on a std::thread under off_owner_scope, an
        allocation failing at each of 112 points; off_owner_changes() unchanged). Mutant
        build-owned-off (killed at N=79..81).
     2. The build closure's captured buffer and job released on the worker: out is empty (moved at
        install, cleared by drop_builds on the owner) or build_owned; buffer holds no owner-only
        state (views already drop buffers on reader threads). No change.
     3. flush_documents / flush_active: fresh segment bits (share count 1, drop unchecked); no
        share() taken. discard_outputs: IO only. The notifier: the group's mu. No change.
     4. install_built's share() calls, drop_builds, settle_builds' retry, clear_attempt: on the
        owner under writer_scope / the close's lease. No change.
   - A3: refound_mutants.py names close-flush-early's case `checkpoint-cut 16` (DU6 re-check).
   - RC2: parallel_ingest_mutants.py `open-scan-off` (the reviewer's mutant) runs
     `parallel_ingest_crash_test enospc` (TESTS entries may carry arguments now).
   - Local, assert-on build at the fix: 45 tests pass (group_crash_lone_voter*, group_voters,
     group_refound_*, group_catalog_*, apply_atomic, parallel_ingest, parallel_ingest_crash,
     group_build_wait, simulation_group_*); mutants seals-off-lease, freeze-unreserved,
     build-owned-off, open-scan-off killed.
   - Files: include/strata/core/index_open.hh, include/strata/core/index_flush.hh,
     include/strata/core/index.hh, test/apply_atomic_test.cc, test/parallel_ingest_mutants.py,
     test/group/refound_mutants.py, docs/mechanisms/parallel-ingest.md.
   - Batch at strata:1f727499 (ids 261215-): gate 045328-d20868 (A3); targeted 045330-df87a9 (A2);
     TSan 045332-b2e59f (A4); prospect integration 045334-a8f6cb (A3, prospect e512c5d vs main
     4fdfaa23); refound half 1-17 under STRATA_GROUP_BUILDS=1 045335-07d192 (A3); assert-on
     (Debug -O1) 045337-291f10 (A2, A4); mutants --fails-without: freeze-unreserved 045343-3cbf62
     (A2), build-owned-off 045345-845ed9 (A4), open-scan-off 045348-e59c87 (A3), seals-off-lease
     045350-5425f1 (A2, after the assert-on job). Pushed; strata CI run 49544637803.
   - Next: read the batch and CI 49544637803; then the lead's re-check of the round.

-8. Round 10 finished (2026-12-14, contributor 2 of round 10): the three helpers' uncommitted work
   reviewed, completed and committed at strata:3e1fd3c2 (e8353cc9 the work, 3e1fd3c2 the state table) (helpers' worktrees removed).
   - C1 (strata:e8353cc9): `test/group/build_wait_test.cc` (`group_build_wait`), a lone voter whose
     builds run on one worker thread; the worker's first build blocks in its segment's create
     (gated IO), so `rotate()` answers wait and the chore parks. Cases: after-park (the build ends
     once parked: only build_done's kick resumes it), before-park (the build ends and its notifier
     runs between the item's build_wait answer and the park, via the STRATA_GROUP_TEST_HOOKS hook
     in group.hh: only the park's count re-read keeps it from parking for good), checkpoint (item 2's
     settle_seal waits on the blocked build, parks, completes once it ends). Each checks every write
     accepted and every key's last write at its version, by value. Local: 22/22/2 writes, 1 build
     wait each. Mutants kick-lost, park-no-reread (group_build_wait_test). In the TSan job.
   - C2 (strata:e8353cc9): `threaded_sealed` in parallel_ingest_test (kv, 3 pool workers): seals at
     random entries completed 0-5 entries later on the writer while workers build; a reader thread
     reads published views (every value read was written for its key); each sealed commit and plain
     commit holds the serial commit's files (subset: the reader's views keep older files); reports
     builds beside an apply (local: 273/292/293 worker builds, 178-211 beside an apply, 13-17
     sealed commits per seed). In the TSan job. Inverting build: `test/prospect_parallel_ingest.cc`
     (built by `test/prospect_parallel_ingest.sh PROSPECT OUT [tsan]` against prospect's search
     layout at the newer pins, as prospect_integration.sh): `threaded` with seals and a reader thread
     on the published views (no key twice, every value written), each commit vs the inline run.
     The library builds at prospect@3e7e1e6c with the newer pins (prospect_engine and prospect's own
     tests do not: item 9), so these run now. Its TSan run is a job.
   - C3 (strata:e8353cc9): rule 7, `supersede_frozen` in prospect_parallel_ingest.cc (B1 frozen, the
     seal, B2 replacing B1's keys held by a worker; the sealed commit's published view holds each key
     once with B1's value; after B2's install once with B2's). Rule 6, `merge_between_seal_and_complete`
     in parallel_ingest_test: a merge started after the seal finishes inside the window; its output is
     not live in the window, is live at the seal's finish, and the sealed and next commits equal a twin
     whose merge finishes after the complete (the merge's own unnamed files aside); the window runs the host's check_in after each entry (the chore that would publish it). The helpers' first
     version compared against the serial run and its sources died whole under random deletes, so the
     merge was discarded on both sides (its check passed vacuously): the window now adds new keys only,
     and the test checks the output id is live. Mutants rule6-gate-off (parallel_ingest_test) and
     rule7-live-view (prospect_parallel_ingest, BUILD_DIR the script's OUT).
   - DU1, DU2 (strata:e8353cc9): `test/parallel_ingest_crash_test.cc` (`parallel_ingest_crash`, one case
     by name or all): post_seal_unsynced (the reviewer's probe: a post-seal buffer installed before
     item 2, the sealed commit, the next commit, a cut losing every unsynced byte; 4 seeds),
     crash_after_sealed_edit (post_seal_writes' sequence cut at each of 21 mutations of the complete,
     the next commit and the close, coin and lose-unsynced crashes; reopens 18 before the seal, 22
     at it, 2 after the next commit), build_enospc_crash (seal_enospc's sequence: the failed build's
     removal, its retry, the sealed commit and the next commit cut at each of 26 mutations; 32 empty,
     17 at the seal, 3 after). Each reopen reads one durable state of the serial run by value, then a
     commit after it reopens with its own document. Mutants unsynced-reset-all, sealed-files-unordered,
     (parallel_ingest_crash_test). The helper's retry-removal-unsynced and failure-removal-unsynced
     survive every cut here and are dropped (Rulings).
   - C5, found by DU2's test, fixed (strata:e8353cc9, 3e1fd3c2 the state table): close() over frozen buffers whose builds never
     ran deadlocked. end_merges -> end_builds -> drop_builds claims each queued build (queued ->
     running) and leaves it running; close's clear_buffer then calls drop_builds again, whose claim
     fails and which waits for `running` forever. Any close with a queued build (a host's close
     without a checkpoint, a fenced index's close) hung. Introduced (drop_builds is the branch's).
     Fix: a build drop_builds claims ends `failed` (index_closed error) and notifies. Test:
     `close_with_queued_builds` (two queued builds, close returns within 30 s, the reopen reads the
     last commit by value). Mutant drop-keeps-claim (hangs; the test exits 3).
   - DU6: head probe 261214-192249-cdc300 (strata:0d74c262): close-flush-early survives `crash plain`
     serially and on the builds path alike; close-cut 16 and checkpoint-cut 16 kill it on both
     ("the close flushes each device 0 times: journal 1, index 0"). So it is not the builds path.
     Main's probe 261214-192251-0a2332 (4fdfaa23) is still queued at priority -1 (cancel and resubmit
     at 1 refused by the permission classifier). If it survives there too, it is pre-existing: hunt
     row for the lead, "refound close-flush-early survives its own case `crash plain` on strata main
     4fdfaa23 and on the parallel-ingest branch, serial and builds alike; close-cut 16 and
     checkpoint-cut 16 kill it; fix: name close-cut 16 as its case in refound_mutants.py, or give
     crash plain a write in flight during the close's checkpoints". If main kills it, the branch's
     two-item checkpoint moved the write out of the close serially too, and the case moves to close-cut 16.
     The refound half 1-17 at the head fails on it until then (expected, named here).
   - Item 8: main proof 261214-203109-de6641 passed (group_voters and simulation_group_faults_5 at
     main 4fdfaa23), so both failures in gate 2fe8c1 were the branch's; fixed at strata:755da92d.
   - Item 9 (prospect integration, A3's row): prospect-pins-forward landed at prospect:e512c5d (the
     lead, msg in this session); the batch runs prospect_integration.sh at prospect main e512c5d vs
     strata main 4fdfaa23 and this branch (newer-of pins: prospect's now pins strata main's or newer).
     The prospect_parallel_ingest cases stay at prospect@3e7e1e6c, where they were run locally.
   - Local, under quiet light at the head: group_build_wait, parallel_ingest_crash (3 cases),
     parallel_ingest, apply_atomic, flush_memory pass; prospect_parallel_ingest passes after the
     plain commit's compare became a subset (the reader's views keep files); mutants drop-keeps-claim, kick-lost,
     park-no-reread, rule6-gate-off, rule7-live-view, unsynced-reset-all, sealed-files-unordered
     killed; the full build of every target was stopped at
     30 of 269 under load 40 (the gate builds them; only group.hh's test hook and drop_builds changed).
   - Batch at strata:3e1fd3c2 (one call, ids 261214-): gate build-test 222254-58b58d (A3); targeted
     222256-a9e4c3 (A2: the new crash and build-wait tests, apply_atomic, builds cases, identity vs
     main); TSan 222259-d98388 (A4: parallel_ingest incl. threaded_sealed, flush_memory,
     group_build_wait); prospect integration 222302-7fe79e (A3, prospect main e512c5d); prospect
     cases 222306-039e81 (A2: supersede_frozen, threaded on the inverting layout); prospect TSan
     222309-5a9679 (A4); rule7-live-view 222312-37745f (A4, after 039e81); refound halves under
     STRATA_GROUP_BUILDS=1 222316-c9bd5c (1-17, fails on close-flush-early until DU6 settles) and
     222321-1574f9 (18-33) (A3); 37 mutants --fails-without after the targeted: A2 sealed-bits-live
     222325-51a302, sealed-dead-live 222330-c5da76, sealed-meta-live 222334-60da14,
     meta-since-dropped-early 222339-1ca0d2, deletes-untagged 222344-ad7388, sealed-fields-live
     222349-4c5217, sealed-scalars-live 222354-1dce67, deleted-since-cleared 222359-ba0a73,
     meta-since-cleared 222405-09c7a6, applied-since-reset 222410-56195c, stale-seal-written
     222415-bf4790, install-seal-late 222421-8f6c6c, install-meta-unlisted 222429-8e97b0,
     install-unreserved 222437-6ae57a, landings-partial 222453-8e5f1e; A3 unsynced-reset-all
     222500-c53d10, sealed-files-unordered 222507-cef715; A4 rule1-off 222515-ad29be,
     deferred-dropped 222522-4d8a53, deferred-at-freeze 222529-3d216b, rule2-off 222536-5a368c,
     freeze-always 222542-51cc56, stall-at-L 222549-da433d, stall-off 222556-39eeb1, retry-new-id
     222604-66fa80, leftover-kept 222611-8e6d3a, notifier-kept 222617-51c2b6, failure-ignored
     222624-771e0d, reservation-kept 222630-c70705, build-self-wait 222636-87ff84,
     close-refuses-workers 222642-b35b57, jc-waits-group 222656-d5ddad, install-on-completion
     222702-4c3128, kick-lost 222709-e49e13, park-no-reread 222716-f69aa3, rule6-gate-off
     222723-aa3751, drop-keeps-claim 222730-6bf964. Pending from before: DU6 main probe
     261214-192251-0a2332.
   - Next: read the batch; DU6 from 0a2332 (hunt row or close-cut case, see DU6 above); then
     `campaign accept` each lens with its findings' jobs.
   - Class closure, each finding: the class, every site searched, the test per site.
     - C1, the chore's park and wake on a build's end. Park: one code path in group.hh's drain loop
       (the count re-read under mu_) for every item that answers build_wait. Sites that answer it,
       each with note_builds() read before its rotation call (checked by reading): the apply's
       flush_owed rotate (group.hh:1038) -> after-park, before-park; item 2's settle_seal (:1278)
       -> checkpoint; the one-item form's drain_builds (:1261) -> by reading only (it needs a pinned
       flight or an owed release; the park and wake code it reaches is the same). Wake: build_done
       clears the park and kicks (kick-lost), and a kick that finds the chore running is covered by
       the re-read (park-no-reread). All three cases under TSan.
     - C2, threads touching index state while builds run: kv builds without seals (threaded, TSan
       since round 6), kv builds with seals and a reader thread (threaded_sealed, TSan), the
       inverting build with seals and a reader thread (prospect_parallel_ingest threaded, TSan job),
       the group's park (group_build_wait, TSan).
     - C3, publications between a seal and its complete: publish_merges' non-waiting callers
       (index_apply.hh run_chores, index_flush.hh refresh, index_commit.hh commit :19, the finish :47, a stale seal :108) pass the
       rule 6 gate -> merge_between_seal_and_complete (the host's check_in after each entry, rule6-gate-off);
       the waiting callers (merge, force_merge, force_merge_deletes, wait_merges) cannot run between a group's seal and
       complete (the chore holds the writer; a bare commit seals and completes at once); the seal's
       finish publishes the cut for inverting layouts -> supersede_frozen (rule7-live-view); a stale
       seal publishes merges only (index_commit.hh:108) -> post_seal_writes' stale case.
     - DU1, the seal table's per-segment fields reset at the durable step: unsynced
       (post_seal_unsynced, unsynced-reset-all); deletes_dirty (N5, non-blocking: no mutant yet);
       attributes and pins unreachable between a group's seal and complete (correctness N5).
     - DU2, crash points on the new path: the sealed commit and the next (crash_after_sealed_edit),
       a post-seal install before item 2 (post_seal_unsynced), a failed build's removal, retry,
       sealed commit and next commit (build_enospc_crash), the rollover (roll-cut, round 9), close
       with queued builds (close_with_queued_builds, C5).
     - C5, a claimed build must reach built or failed: start_build's posted work (claim -> run),
       await_build (claim -> run, or wait on running), settle_builds (claim -> run; the reported
       retry sets running -> run), drop_builds (claim -> failed, now; wait on running). run_build is
       noexcept and ends built or failed. Tests: identity and memory_bound (the first three),
       close_with_queued_builds (drop), flush_memory's close-refuses-workers (drop's wait).

-7. Round 10 (2026-12-14, new contributor), both reviews CHANGES at strata:0d74c262.
   - C4 fixed, strata:c44b906b: install_built all or nothing. Every allocation first (segment bits
     aside, seal shares, deleted_since_/segs_/seal segs reserved, renamed pending keys into a new
     set, ledger nodes allocated, then file_ledger::adopt splices them), then no-throw steps only.
     Chose the root fix, not a fence: the reservation covers every allocation. landing() builds its
     cache aside (a partial cache was a second bug of the same class). build_job::out holds
     shared_ptr (the unique_ptr->shared_ptr move into segs_ allocated a control block).
     Test: apply_atomic "commit installing held builds" and "... under a pending seal" (the
     reviewer's probe as durable_case; 568 and 575 allocation points, every one retried to the twin
     or fenced). Mutants install-unreserved, landings-partial: both killed locally (apply_atomic).
   - C-N1 fixed, strata:adfec3bd: item 8 in "What a host can observe".
   - In flight (forks in scratch worktrees ~/.scratch/xapiand/strata-parallel-ingest/wt-*, local
     branches r10-*, cherry-picked here when done): C1 (wt-c1), C2+C3 (wt-c23), DU1+DU2 (wt-du),
     gate failures (wt-gate).
   - DU6: the reviewer's probes b1b09a/cc422f never ran the mutant (their script redirects into
     build/ before refound_mutants.py configures it: "build/cfe.out: No such file"). Mine, fixed
     (~/.scratch/xapiand/strata-parallel-ingest/du6/close_flush_early.sh): 261214-192249-cdc300 at
     strata:0d74c262, 261214-192251-0a2332 at main 4fdfaa23, serial and builds each.
   - Item 9 (prospect): at prospect@3e7e1e6c's own pins nothing builds against any modern strata:
     its completion d8b538c6 lacks IO::flush_device, which strata's journal pin 811d0cec (main's
     and the branch's, the branch changes no pin) calls; locally 13 targets fail, all on that
     (195 errors). Probe job 261214-193137-0ed1c0 (prospect_engine at own pins vs main 4fdfaa23 and
     vs the branch). With the newer-of pins, directory_test.cc fails on journal's PosixIO (also
     strata's pin, prospect does not pin journal): against main too, which never built it (the main
     arm built prospect_engine only). Fix: both arms built alike (every target, -k 0, and ctest);
     only failures against the branch alone fail the run; common ones are listed as prospect's.
     Probe 0ed1c0 result: prospect_engine fails at own pins against main 4fdfaa23 and against the
     branch alike (completion d8b538c, journal 811d0ce: "no member named 'flush_device'"). Local run
     at the newer pins: prospect_engine itself fails too (tools/prospect_engine.cc:602, journal's
     PosixIO constructor), so no pin choice builds prospect@3e7e1e6c against strata main.
     strata:a8256404: both arms built alike, branch-only failures fail; no prospect_engine on
     either arm fails with that named. Blocked on (lead): prospect must move to strata main's pins
     before the integration can compare churn and dump.
   - Item 8, gate 2fe8c1, both caused by the branch, deterministic, not product defects
     (strata:755da92d, from r10-gate 8b8d9546; local runs: main 10/10 twice, fixed branch 10/10 twice):
     group_voters: the sealed checkpoint is two chore items, and which seeds leave a replica behind
     depends on that count (the test's own comment). Ungated 3-voter seeds 1-80 install at main
     {3 8 24 25 27 29 45 46 49 51 55 59 60 61 64 69 71 74}, at the branch {3 8 12 16 18 24 25 27 46
     49 51 55 59 60 61 64 69 73}: 45 dropped out. Seed 25 replaces it (installs on both).
     simulation_group_faults_5: schedule drift, no fewer writes (data-device mutations over 8 runs
     1558 main vs 1564 branch at 5 voters); a cut armed at pick(40) mutations landed in its down
     window once in 14 at main (marginal), none at the branch. Armed within the next five
     mutations: 7-8 cuts per row at main, 5-7 at the branch. Risk: sim_mutants.py cases may lean on
     the old arming; the batch runs them. Proof: 261214-203109-de6641 (group_voters and simulation_group_faults_5 at
     main 4fdfaa23, expected to pass) and round 9's gate 2fe8c1 (fail at the branch); the gate at the head.
   - Round 9 half 2 261214-180002-9c2eb3 at 0d74c262: all 16 killed. Round 9's queued mutant jobs
     are superseded by c44b906b; `campaign job cancel` was refused by the permission classifier.
   - Head strata:755da92d (c44b906b C4, adfec3bd C-N1, a8256404 prospect script, 755da92d item 8).
     Pending: DU6 probes cdc300, 0a2332; item 8 main proof de6641. The three forks were still
     building/running when I stopped; their commits land on r10-c1, r10-c23, r10-du in
     ~/.scratch/xapiand/strata-parallel-ingest/wt-{c1,c23,du} (read `git log 0d74c262..r10-X`;
     their briefs: C1 group build_wait case with kick-lost/park-no-reread mutants and TSan lines;
     C2 threaded seals + reader thread + inverting build under TSan, C3 supersede_frozen, rule 6
     case, rule6-gate-off/rule7-live-view; DU1 probe_unsynced + unsynced-reset-all, DU2
     crash_after_sealed_edit and build_enospc cuts). Remove the four wt-* worktrees after picking.
   - Next, in order: (1) each fork's commits on r10-c1, r10-c23, r10-du, r10-gate (scratch
     worktrees above) cherry-picked here (`git -C <wt> cherry-pick <hash>`; parallel_ingest_mutants.py
     and CMakeLists.txt may conflict: keep every entry); (2) one local build of every target under
     quiet light; (3) DU6 from cdc300/0a2332: survives serially at main -> hunt row for the lead;
     only on builds -> a builds-path refound case placing the in-flight write before the close's
     seal; (4) the batch in one call at the head: `campaign verify strata-parallel-ingest` (gate);
     prospect_integration.sh (refs prospect@3e7e1e6c, main@4fdfaa23, slot xapiand-spi-prospect);
     targeted as 4c9f30 plus apply_atomic, the new group/crash targets (slot xapiand-spi3); TSan
     (--build as a4caef plus the C1 and C2 targets, slot xapiand-spi-tsan); refound halves 1-17 and
     18-33 under STRATA_GROUP_BUILDS=1 (slots xapiand-spi, xapiand-spi2); every parallel_ingest
     mutant --fails-without --after the targeted (slot xapiand-spi3); a probe of apply_atomic's new
     cases over 0d74c262's include/ (must crash); (5) State "ready for review", push.

-6. Round 9 (2026-12-14, new contributor), lead's three items on round 8:
   - Round 8's seven non-zero mutants are kills for the right reason (logs read): sealed-scalars-live
     972078, meta-since-cleared eb3a8e, applied-since-reset 58c2c3, install-seal-late 646b1a: identity
     names the manifest byte (+ post_seal_writes, seal_enospc for applied-since); deleted-since-cleared
     cdb287 and stale-seal-written 2ec4ce: the commit's own checks fence ("a segment's deletes are not
     in the change list", "next segment id lowered"); install-meta-unlisted 8da41a: install_metadata.
     972078 and eb3a8e also hang after their identity FAILs (the kill is the FAIL; the hang follows).
   - Gate 6d0a7a (shared_read_test: no type `snapshot`): introduced here. Phase 3's seal capture
     `basic_index::snapshot(std::uint64_t)` hid the public `snapshot` class (shared reader D8). Product
     fix: renamed seal_state_at(e), strata:6bca446f. Class: other new members named like an existing
     public type: none (checked the branch's added members against index.hh's types).
   - prospect 956464 (fielddict.hh:502 seek(from, visit)): neither side changed an API. prospect pins
     termdict e3f6f548 ahead of strata's d7f5954a for cursor::seek(from, visit); round 7's script
     (strata:8e6c386c) handed every strata pin to prospect, lowering termdict. Fix strata:d4eade3b: the
     newer pin of each shared dependency (strata's unless prospect pins a descendant; divergence fails).
     Checked on 956464's clones: termdict prospect newer, completion and task strata newer.
   - Refound survivors: probe 261214-173003-cd99ea at strata:d5d49828 (local probe/spi-roll-trace,
     never pushed; scratch worktree ~/.scratch/xapiand/strata-parallel-ingest/probe-wt): trace of the
     rolling retiring commit's queue/order/remove, roll-cut 32 without and under each mutant (serial).
     Reading so far: an edit's sync_data orders itself (barrier on macOS plain, durable elsewhere), so
     on an edit both points are redundant; a rollover's head is a rename after the last point, made
     durable only by sync_dir (plain fsync on macOS: nothing), and finish_commit's retain + reclaim
     follow with no point between: the reclaim's point is the only order there. faultfs can express
     it only by the coin (end 2: rename lost, removal kept); `additions` keeps the reverse.
   - Probe cd99ea result: trace of the rolling retiring commit: `roll manifest-5`, then retain queues
     manifest-1 and seg-2.sx with head ordered 0, order_reclaim, remove both (mid-cut: an edit, then
     queue, order, remove). roll-cut 32 serial: passes unmutated (6816 cases); both mutants killed,
     "missing file: seg-2.sx" / "no manifest log" at two disks, end 2 (both by the coin), seeds 9, 10, 16.
     Conclusion: neither mutant is equivalent. The ordering is needed after a rollover: the crash state
     is the new head's rename lost (plain macOS directory fsync orders nothing) with the dropped
     segment's or old log's removal kept, so the open finds the old log naming a removed segment, or
     no log. After an edit it is redundant (sync_data is a barrier on plain macOS, durable elsewhere),
     which is why mid-cut could not kill them. faultfs expresses the state only through the name coin
     (no pick keeps removals and drops additions; `additions` is the reverse), hence 32 seeds.
     strata:0d74c262: roll-cut (default 32 seeds) committed, ctest group_refound_roll-cut and
     group_refound_builds_roll-cut, both mutants' case `roll-cut 32`.
   - Round 9 batch at strata:0d74c262 (one call): gate build-test 261214-175957-2fe8c1; prospect
     261214-180001-db14f7 (A3); targeted 261214-180001-4c9f30 (A2, now incl. roll-cut on both paths);
     TSan 261214-180002-a4caef (A4); refound halves (=1) 261214-180002-b75dfb (1-17),
     261214-180002-9c2eb3 (18-33) (A3, every mutant expected killed); serial --fails-without (A3)
     reclaim-unordered 261214-180004-efd580, queue-unordered 261214-180006-1fb135; 29 mutants
     --fails-without --after 4c9f30 (the rename touched their files), A2: sealed-bits-live 180029-13630f,
     sealed-dead-live 180030-4970da, sealed-meta-live 180032-80905b, meta-since-dropped-early 180033-384ef0,
     deletes-untagged 180035-8bb225, sealed-fields-live 180036-1dc407, sealed-scalars-live 180038-8e412e,
     deleted-since-cleared 180039-bc038e, meta-since-cleared 180041-af320b, applied-since-reset
     180042-763936, stale-seal-written 180044-1aeb4a, install-seal-late 180045-64aedf,
     install-meta-unlisted 180047-19a36c; A4: rule1-off 180048-fa2c4f, deferred-dropped 180050-41322b,
     deferred-at-freeze 180052-a62a69, rule2-off 180053-a7f525, freeze-always 180055-994ecf, stall-at-L
     180057-92b37a, stall-off 180058-651e34, retry-new-id 180100-8f003a, leftover-kept 180103-c9d1df,
     notifier-kept 180105-f4f675, failure-ignored 180107-960168, reservation-kept 180109-1981ad,
     build-self-wait 180112-d94e48, close-refuses-workers 180114-e69b0a, jc-waits-group 180117-7ba7be,
     install-on-completion 180121-4fbfdf (all ids 261214-).
     Next: read them; a builds-path survivor of the two reclaim mutants means 32 seeds miss its draw there.
   - For the lead (outside the file set): docs/mechanisms/group-close.md row 16's test column names
     `mid-cut`, `release-cut`; the killing case is `roll-cut`. Hunt row text in the final message.

-5. Round 7 result 261214-133507-6304e6 at strata:0301e8a9: 13 of 15 pass (group_footprint too);
   parallel_ingest identity fails (first failure per run is always "a bare commit over a seal",
   later ones follow) and apply_atomic's install sweep fails at every N shown (1-31, then the
   CHECK cap). strata:a80fab51 makes both tests name the difference (file, byte, manifest
   generation and fields; the retry's digests). Probe 261214-143854-645c54 at strata:a80fab51
   (explain output plus seal prints) pending: root cause from it, then the fixes, a test and a
   mutant for the install, then the batch below (Next -4).
   - apply_atomic install, root cause (by reading; the probe's digests confirm): not a failed
     attempt's leftover. The seal shares meta_ only when meta_since_ names a key, else the
     rollover writes m_.metadata; install() set meta_ to the source's and cleared meta_since_, so
     its rollover wrote the old head's metadata. The twin itself was wrong (live digest != its
     reopen), so every N failed. Fix strata:208bb6d3: install lists every key that differs from
     the head. Test parallel_ingest_test install_metadata; mutant install-meta-unlisted. Class
     (a sealed field replaced wholesale outside its change list): install's metadata is the only
     one (fields: whole table in state_now and the rollover is forced; segments: fresh ids, read
     by dead counts; pins: drop_pins_ sealed; attributes untouched as on main; open() and the
     apply rollback keep meta_since_ consistent).
   - Identity, root cause (by reading; probe 645c54 cancelled, the targeted run's explain output
     replaces it): every run's first failure is "a bare commit over a seal". A seal freezes the
     active buffer at its entry; the bare commit covering it writes the only edit; the serial run
     committed only at the bare commit, so its segments did not split at the seal's entry. Not a
     product bug: the test's serial model. strata:705d774a: at a covered seal the serial run
     refreshes (flush, no edit), the serial path's form of the same history; every commit still
     compared byte for byte (design proof plan says so). strata:a80fab51 explains a difference
     (file, byte, manifest generation and fields); strata:b6d40b4d stops a run at its first
     difference, since the CHECK cap (30) ended the test inside identity and the cases after it
     (post_seal_writes, build_enospc, seal_enospc, threaded, xapiand_binding...) never ran in 6304e6.
   - Round 8 batch at strata:705d774a (one call): targeted 261214-145746-f893a3 (A2, slot
     xapiand-spi3); gate build-test 261214-145829-6d0a7a; refound halves under
     STRATA_GROUP_BUILDS=1 261214-145802-a57c29 (1-17), 261214-145805-802bf4 (18-33) (A3,
     reclaim-unordered and queue-unordered expected to survive: see the hunt row below);
     prospect 261214-145809-956464 (A3); TSan 261214-145815-97cf5f (A4); 29 mutants
     --fails-without --after 261214-145746-f893a3, A2: sealed-bits-live 261214-145923-342ac9, sealed-dead-live 261214-145926-fc5aa3,
     sealed-meta-live 261214-145929-7447ea, meta-since-dropped-early 261214-145932-bbd6e6, deletes-untagged 261214-145935-31a596,
     sealed-fields-live 261214-145939-68e4a6, sealed-scalars-live 261214-145942-972078, deleted-since-cleared 261214-145945-cdb287,
     meta-since-cleared 261214-145948-eb3a8e, applied-since-reset 261214-145953-58c2c3, stale-seal-written 261214-145957-2ec4ce,
     install-seal-late 261214-150000-646b1a, install-meta-unlisted 261214-150003-8da41a; A4: rule1-off 261214-145833-9036fb,
     deferred-dropped 261214-145836-8870b0, deferred-at-freeze 261214-145839-33f044, rule2-off 261214-145842-ba2721, freeze-always 261214-145845-f75e06,
     stall-at-L 261214-145848-17fefe, stall-off 261214-145851-ec3382, retry-new-id 261214-145855-b0b864, leftover-kept 261214-145858-792127,
     notifier-kept 261214-145901-e6af4b, failure-ignored 261214-145904-187bbc, reservation-kept 261214-145907-42bb17, build-self-wait
     261214-145910-6ab403, close-refuses-workers 261214-145913-9c4f60, jc-waits-group 261214-145916-4033f4, install-on-completion 261214-145920-76f2bc
     Next: read f893a3. If identity still differs, its explain lines name the file and field.
   - Refound hunt row (Detent msg-1012): the manifest edit's sync is File::sync_data, which
     faultlab models as an ordering point on macOS plain (F_BARRIERFSYNC) and as persisting
     everywhere else, so no cut keeps a removal and loses the edit that dropped it: both mutants
     look equivalent at mid-cut. But a rollover's new head is a rename made durable by
     sync_dir, a plain macOS fsync that orders nothing: there only order_reclaim's point orders
     the head ahead of the dropped segment's removal. New case `roll-cut [N]` (refound_test.cc:
     mid_cut with the retiring commit forced to roll over via index_test_access; ctest
     group_refound_roll-cut and group_refound_builds_roll-cut in CMakeLists.txt). Uncommitted
     in the worktree (a code commit would void round 8's evidence at strata:705d774a); the same
     change is local branch probe/spi-roll-cut strata:d3694ab6 (never pushed). Probe
     261214-150210-1b066a at it: roll-cut 4 passes on both paths, and under each mutant fails?
     Probe f827fa (edit synced by File::sync) cancelled, superseded. If killed: commit the case on
     the quest branch after round 8's jobs end, point both mutants' case at `roll-cut 4` in
     refound_mutants.py, and queue --fails-without per mutant and path (4 jobs).

-4. Round 7 (new contributor, 2026-12-14), strata:8e6c386c. Lead's results at phases 1-2 and fixes:
   - Gate 261214-090955-dc1af1 at strata:75fb1900: apply_atomic (commit alloc N=21, 85-114: the
     retry's create hit EEXIST) and group_footprint (closed group 2180 B > 2128) failed.
     apply_atomic root cause: since phase 1 the freeze takes the ids and a rerun reuses them; base
     took `next_segment++` per flush attempt, so a leftover never mattered. Only flush_*'s ENOSPC
     path removed files; a create that fails may leave its name (N=21) and failures after the
     writes (streamed_segment, j.files) left the files (N=85-114). Fix strata:5e83a6fb:
     discard_outputs() (segment and spill names of the job's ids) best effort in run_build's catch
     and, durably, before each rerun (clear_attempt: await_build's and settle_builds' resume).
     Class = reruns of a failed build: both transitions tested by value (parallel_ingest_test
     build_leftover for the writer's rerun, build_enospc leaves a name at the stall); mutant
     leftover-kept. group_footprint: the group's `built_` handle kept the index's build_signal past
     close_index; fix strata:2cef753c (tear_down clears and drops it after chore_idle); mutant
     notifier-kept (group_footprint_test).
   - Phase 3 compile (261214-092735-3b1fb4): `sealed_segment` used in entry_of's declaration before
     its definition; forward-declared (strata:5e83a6fb). The kv_test/operation errors were cascades.
   - prospect 261214-091027-7a36c5: prospect@3e7e1e6c pins completion d8b538c6, older than strata's
     journal needs (no IO::flush_device). Pre-existing (prospect's pins lag strata main's); the
     script now hands strata's fetched deps to prospect (FETCHCONTENT_SOURCE_DIR_*), strata:8e6c386c.
   - refound half 1 3a6ee6: reclaim-unordered, queue-unordered survive mid-cut 4 under builds.
     Pre-existing: both survive mid-cut 4 at main 4fdfaa23 on the serial path too (probe
     261214-130735-4f5726: "656 cases: ok ... passes (survives)" for each). For the lead to
     forward to Detent's refound suite; not this quest's.
   - parallel_ingest_mutants.py applied a file's second edit on the original text (sealed-fields-live
     lost its first edit); fixed in strata:5e83a6fb.
   - post_seal_writes (D1) added, strata:27c471c1; seal_enospc (D6 through item 2: stall, retry
     keeps ids, leftover removed, sealed commit = serial) added after it. 8c097a and 27afe1
     cancelled unstarted, superseded by 73eaf6.
   - Not done here: a rule 7 reader case needs an inverting layout, which strata's tests lack
     (prospect has it: prospect_integration). crash_after_sealed_edit: covered only as far as
     group_crash_lone_voter_builds crashes between items 1 and 2; a named case is still owed.
   - 73eaf6 (strata:9c8f8f1a): one compile error left, undo_step::prev_dirty dropped by phase 3
     though segment_dirty restores it (and its positional init fed the bool into prev_tag);
     restored, strata:7aa4af4b. Mechanism note updated, strata:0301e8a9.
   Next: read 6304e6 (queued 30+ min under a strict bench). If green: commit State "ready for
   review" at the head, then in one call: `campaign verify strata-parallel-ingest` (gate);
   refound halves with --env STRATA_GROUP_BUILDS=1, own slot xapiand-spi (cmds as 3a6ee6/d916bd;
   reclaim-unordered/queue-unordered are pre-existing survivors, expect them); prospect
   (cmd and refs as 7a36c5, own slot xapiand-spi-prospect); TSan (--build as 5f5d5c, own slot
   xapiand-spi-tsan); every `test/parallel_ingest_mutants.py build --list` mutant as
   --fails-without, slot xapiand-spi3, --after 6304e6: seal-table ones (sealed-*, meta-since-*,
   deletes-untagged, deleted-since-cleared, applied-since-reset, stale-seal-written,
   install-seal-late) --for A2, the rest --for A4 (leftover-kept, notifier-kept new). Then
   State "waiting on jobs ...". Still owed in phase 3: crash_after_sealed_edit by name; a rule 7
   reader case (needs an inverting layout); then A5. then one call: gate (`campaign verify`), refound halves (=1),
   prospect, TSan, mutants at the head.

-3. Next, in order (strata:5ba7c342 pushed):
   a. Read 261214-092735-3b1fb4 (first compile of phase 3: expect compile errors; -k 0 lists
      them all). Fix, commit, cite the new job in Evidence before committing past a pending one.
   b. Once green at the head: TSan (--build as 261214-071520-5f5d5c's, slot xapiand-spi3, --after
      the targeted job); every mutant of test/parallel_ingest_mutants.py --list as
      `--fails-without --for A2` (seal-table ones) or A4, slot xapiand-spi3, --after the targeted job;
      refound_mutants.py with STRATA_GROUP_BUILDS=1 at the head (as 261214-091015-3a6ee6/d916bd);
      ctest group_crash_lone_voter and group_crash_lone_voter_builds (A3, new in CMakeLists);
      prospect_integration.sh at the head; then `campaign verify`.
   Head strata:3d8bb227 (mutant anchors for freeze-always and jc-waits-group follow the seal
   bound). Pre-existing, the lead's: test/manifest_log_mutants.py's INDEX names index.hh, but its
   anchors live in index_commit.hh since the split, so those mutants print DOES NOT APPLY (not
   checked on main by a job yet).
   c. Still to write for phase 3: crash_after_sealed_edit (A3); build_enospc through the group's two
      items (the stall between them, resume, the seal completing after the retry); a rule 7 case
      on an inverting layout (only inverting layouts publish the cut; kv is live_reads, so the
      identity test cannot see it); a forced rollover inside a sealed complete.
   d. A5 (bench/group_ingest.cc per the design's proof plan, C-logs and C-wiki, strict beside
      A/A) into docs/perf/parallel-ingest.md. Then State "ready for review" (correctness, design,
      durability; for correctness: rotate() deliberately does not publish).
-2. Phase 3 round 1 committed (strata:5b25e2da code; mutants, mechanism note, lone-voter-builds
   ctest after). seal()/commit_sealed() in index_commit.hh over a `seal_state` (snapshot of the
   seal table); tags on deleted_since_ (freeze number) and meta_since_ (freezes_+1); installs hand
   sealed segments to pending seals (index_flush.hh take()); rule 5 by `edits_`; rule 6 gate in
   publish_merges; rule 7 `build_cut_view`. Group: item 1 capture+seal, item 2 complete_work ->
   sync_and_commit(b, sealed); one-item form when pin_wanted or release_owed. Identity test seals
   at random entries (completed 0-5 entries later, or covered by a bare commit). New mutants
   (parallel_ingest_mutants.py): sealed-bits-live, sealed-dead-live, sealed-meta-live,
   meta-since-dropped-early, deletes-untagged, sealed-fields-live, sealed-scalars-live, deleted-since-cleared,
   meta-since-cleared, applied-since-reset, stale-seal-written, install-seal-late. Still to do:
   post_seal_writes for fields, attributes and a forced rollover; crash_after_sealed_edit;
   build_enospc through the group; rule 7 reader case (supersede_frozen); refound mutants and
   group_crash_lone_voter_builds on the new path; A5.
-1. Round 6 (strata:75fb1900) proven: targeted 261214-071518-b04ab8, TSan 261214-071520-5f5d5c, 14
   mutants killed (build-self-wait by its hang; its script returned 124, which reads as a job
   timeout: the hang now exits 3). Pending at strata:75fb1900 (phases 1-2, the lead's order):
   gate 261214-090955-dc1af1; refound_mutants.py with STRATA_GROUP_BUILDS=1, every mutant, in two
   halves 261214-091015-3a6ee6 (1-17) and 261214-091017-d916bd (18-33); prospect_integration.sh
   vs strata main 261214-091027-7a36c5. Then phase 3 (seal table, rule 5, post_seal_writes), A5.
0. Round 6 at strata:75fb1900. Round 5 (261214-024031-418d3d): no hang; six of seven passed
   (memory_bound and write_buffer included); flush_memory failed at :536 because the check raced
   the probe (`entered` bumps before the worker's close() probe counts `refused`). The test now
   waits on a flag set after the probe. Round 5's TSan and mutants were skipped. Jobs:
   targeted 261214-071518-b04ab8; TSan 261214-071520-5f5d5c; --fails-without (A4): rule1-off
   261214-071522-5e8441, deferred-dropped 261214-071525-e78d3d, deferred-at-freeze
   261214-071528-2a54f8, rule2-off 261214-071530-2c5074, freeze-always 261214-071533-6fe203,
   stall-at-L 261214-071536-666c46, stall-off 261214-071539-a13eb8, retry-new-id
   261214-071541-075ecb, failure-ignored 261214-071545-0b3a89, reservation-kept
   261214-071548-5f547b, build-self-wait 261214-071552-23330f, close-refuses-workers
   261214-071555-cb2700, jc-waits-group 261214-071559-2adf85, install-on-completion
   261214-071602-0d6009 (a survivor means rule 3 needs its reason or a test). Gate
   261214-024137-6d158c ran at strata:7f44a505; rerun `campaign verify` at the new head once
   the targeted run passes.
1. Round 5 at strata:7f44a505 (round 4, 261214-005404-8ec652 at strata:6df6acc9, hit its deadline:
   group_refound, group_refound_builds_rule-table, digest_streams, ingest_identity passed;
   parallel_ingest, write_buffer failed; flush_memory hung). Fixed:
   - flush_memory hang: `lifetime_rule_in_the_flush` probes `clear_buffer()` from inside the
     build; `clear_buffer()` called `drop_builds()` first, which waits on the running build, its
     own. Class (a call from inside a build that waits for builds or changes what they read):
     `close()`, `clear_buffer()`, `flush()` (refresh, commit), `rotate()`, `drain_builds()`,
     `install_built()`: each refuses on a thread `build_mark` marks (the build's and its runs').
     Same class, writer side: `close()` refused a worker's pinned buffer at its top; it now waits
     (`end_merges`). Tests: flush_memory `lifetime_rule_in_the_flush` (hangs without),
     `close_awaits_a_worker_build` (new); mutants build-self-wait, close-refuses-workers.
   - memory_bound: not rule 4. T was taken as 600 payload bytes; the lane charges an opened chunk
     whole (4 KiB past the first, = L at this share): peak 11984 = 2L + 3792. The test checks
     rule 4 itself (every accepted apply starts below 2L), T measured per apply, T at most one
     chunk + 2 KiB, peak < 2L + T. Design rule 4 now defines T in accounted bytes. The bound
     stands.
   - write_buffer WB-16 (lines 380/385/414): expected the install's key scan, which rule 1
     replaces: pending 2 / 3 after the apply, renamed at install (dead 0), applied at the next
     freeze (dead 2 / 3 after refresh).
   - rotate() vs refresh(): stated in the design ("The group's driver") and mechanism note.
2. Jobs at strata:7f44a505: 261214-024031-418d3d targeted (six targets, ctest --timeout 120, identity
   vs strata:4fdfaa23); 261214-024042-8d38cc TSan (parallel_ingest_test incl. `threaded`,
   flush_memory_test); --fails-without, A4: rule1-off 261214-024054-ca1dfd, deferred-dropped
   261214-024057-4be6df, deferred-at-freeze 261214-024100-f1a206, rule2-off 261214-024102-2a4254,
   freeze-always 261214-024105-81cc5d, stall-at-L 261214-024108-ce2717, stall-off
   261214-024111-797d5c, retry-new-id 261214-024114-c8dd49, failure-ignored 261214-024117-38a057,
   reservation-kept 261214-024120-2ae435, build-self-wait 261214-024123-4e2240,
   close-refuses-workers 261214-024126-5b08e1; build-test gate 261214-024137-6d158c.
3. After green: refound_mutants.py under STRATA_GROUP_BUILDS=1 for the mutants the six
   builds cases kill (rule-table: one-device-unbarriered, one-device-flushed, full-flushed;
   held-cut: held-moves-head; checkpoint-cut 16: two-devices-unflushed; release-cut:
   release-moves-head, install-unflushed, activation-unflushed, activation-unordered);
   prospect_integration.sh vs main (the inverting path).
4. Drafted, uncommitted in the strata worktree (test/parallel_ingest_mutants.py; commit once the
   12 mutant jobs end, since it names their script): jc-waits-group (`build_group_->wait()` in
   `settle_builds(all)`, killed by xapiand_binding's guard count) and install-on-completion
   (rule 3; may survive, since installs sort `segs_` by id: a survivor means rule 3 needs its
   reason or a test). Still to write: build installs as their own chore
   items (today at the next flush point or checkpoint); A3's crash cases.
5. prospect: its tuple buffer's flush must be safe beside reads of the frozen buffer
   (`drain_for_flush` at the freeze); TSan in prospect.

## Blocked on

Nothing. The image-install question (Next -13) is ruled by D209 and built (Next -14); the
converge ruling and A5's defect were ruled by D206/D207.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | strata `docs/design/parallel-ingest.md` and `docs/perf/parallel-ingest.md` at strata:5e3e950d (branch quest/xapiand/strata-parallel-ingest); design lens CHANGES at strata:326f2c61, D1-D6 fixed in text, re-check pending |
| A2 | round 13 at strata:ef5509e5: targeted 261215-115824-de5bb8; assert-on 261215-115715-dfc02c; fails without: drop-no-notify 261215-115859-7b513e, item2-commits-void 261215-115540-01bf86, and the A2 reruns listed in Next -15. Earlier rounds: Next -14 and before |
| A3 | round 13 at strata:ef5509e5: gate 261215-115716-026069; prospect integration 261215-115716-395792; refound 1-17 261215-115717-32bbf9; fails without: install-leaves-seal 261215-115849-8cb2ac, install-leaves-seal-group 261215-115854-11adef, and the A3 reruns in Next -15. Earlier rounds: Next -14 and before |
| A4 | round 13 at strata:ef5509e5: TSan 261215-115829-7f5892; fails without (TSan): wake-posts 261215-115834-ea58c8, kick-spawns 261215-115839-fb4f20, deliver-posts 261215-115843-cd6a2f, and the A4 reruns in Next -15. Earlier rounds: Next -14 and before |
| A5 | round 13 at strata:ef5509e5 (pending): build 261215-115915-213209; macOS C-logs 261215-115917-0fc788, C-wiki 261215-115919-8fa41c, 2 builds per index 261215-115921-41b129, 10k diagnostic 261215-115923-9efe97, profile 261215-115926-ffcbbd; Linux VM build 261215-115928-e2cb91, C-logs 261215-115930-683e02, C-wiki 261215-115932-269f70. Local light pre-check: 24 B runs, 0 stalls (Next -15). Earlier: Next -11 |

No jobs run. The JC split comes from the indexing profile's existing `sample` outputs
(Xapiand home `.scratch/xapiand/speed-floor/indexing-profile/{logs,wiki}/sample.txt`), bucketed
by innermost stage frame; the method and table are in `docs/perf/parallel-ingest.md`. The script
is scratch at `~/.scratch/xapiand/strata-parallel-ingest/buckets.py`.

Lead's note (Detent's constraints, quest file's msg-787 line): both addressed in the design.
1. Rule table: "The group's driver" keeps every row's calls and order; releases and pins run in
   the one-item checkpoint so no entry applies between a commit and its release; A3's plan runs
   `refound_mutants.py` and `group_refound_test`'s rule-table, checkpoint-cut, close-cut,
   running-cut, release-cut and held-cut on the new path.
2. Host API: no change to strata::group; basic_index gains group-facing members only; three
   observable effects named for Detent (builds on `options.background`, up to 2x the buffer share
   per index while builds run, close waits for builds).

Design review findings, each fix and the case that will prove it (no jobs: design text):

| Finding | Fix in the design | Proof case |
|---|---|---|
| D1 | "The seal table": every field with its sealed form; view-style shares; change lists tagged by freeze number; durable step drops only what the seal took | A2 `post_seal_writes`, A3 `crash_after_sealed_edit`, a mutant per sealed field |
| D2 | Rule 1: deletes naming an unbuilt frozen buffer defer onto it, apply at its install; rule 7 (views are cuts) | A2 `supersede_frozen` (docs cap, map bytes, rotate, seal); mutants: apply at freeze, drop |
| D3 | Rule 4: Lucene's stall at 2L (L under pressure); node overshoot `(G + W) x 0.26 x (L + T)` | A4 `memory_bound`; mutants: stall at L, stall off |
| D4 | Own flush-class build group per index (`executor::open(work_kind)`); claim, then wait on the build's word; JC parks its chore item (`step::build_wait`) | A4 `xapiand_binding`; Xapiand Debug `blocking_violations()` 0; mutant: `WorkGroup::wait` |
| D5 | "What a host can observe", seven items, for Detent before phase 2 | the lead's message |
| D6 | "A failed build": durable removal, retry with the freeze-time id, group stall, seal waits | A3 `build_enospc`; mutant: a new id fences |

N1-N6 folded in (per-thread C-wiki figure beside the stage table's in both docs; (a)'s decode and
composition; buffer members per side; per-buffer reservation; `pin_wanted` at item 1; A5's rows
tied to the build lane's width with a `per_group` 2 row).

## Result

Design: (c) freeze, build, install, with a sealed commit. Measured basis (JC busy samples):
segment build 35.1% / 52.2% (C-logs / C-wiki), strata inversion 3.3% / 3.3% (at most 12.0% /
9.8% with stage 1), Xapiand's transaction build 48.7% / 33.3%. JC's cap 55k -> 85k docs/s on
C-logs, 19k -> 40k on C-wiki (arithmetic on the profile; A5 measures). Next JC limit after it:
Xapiand's transaction build (75% / 70% of what remains), Xapiand's to fix.

## Rulings I made

- Round 14: the fix keeps one hop (spawn_from_any) rather than detecting the chore's thread:
  inline_scheduler declares no runs_here, and one hop is what a spawn costs on any thread.
  spawn_from_any lives in executor.hh beside wake, the one cross-thread entry.
- Round 13: one wake for every off-thread resume, `strata::wake` (executor.hh): post_call where
  the scheduler has it, else post; a heavy reference keeps its lane through post (asio's heavy
  post hops to the loop). Scope swept: wakes reached from a worker thread (build_done, kick,
  catalog deliver). The chore->caller posts in group.hh stay `post`: inline loop and chore are
  driven by one thread, and Xapiand's chores are blocking/asio schedulers whose post is
  thread-safe. install.hh's window_awaiter (fetch callbacks) is the same class outside my file
  set: the lead's.
- Round 13: L2 by the reviewers' first option (erase at the install; a missing seal is ended),
  so one path ends a seal with no item 2. commit_sealed keeps only rule 5's stale drop.
- Round 13: the group damage test lives in group_install_bundle_test (seal-damage), beside the
  image-install case it extends; the healthy voters checkpoint first so the repair has a bundle
  past the damaged replica's base.
- D209: `install()` voids every pending seal, not only those at or below the image: every seal
  the group holds is at or below an image consensus installs (it installs only past the
  replica's applied index), and the install replaces the content each seal describes.
- D209, found while building: index-level, rule 5 already kept the stale seal from writing (the
  install's commit moves `edits_`); the defect was the group's: item 2 synced the pre-install
  file set and published its older bundle. The void flag makes it explicit and drops the seal's
  share of the old segments at the install. So `crash install-seal` holds without the group fix;
  the fails-without evidence is `group_install_bundle_test seal` and mutant item2-commits-void.
- D209 rows running and done: behavior unchanged (the install queues behind item 2 on the chore,
  or finds no seal); no new test of their own. Queued-ahead shares waiting's code (item 2's check
  at its run); its index side is `crash install-seal built`.
- msg-2: done as ruled (Next -14).

- Round 12: item 2 never claims with an executor, not even when nothing is queued behind it:
  JC idles only with no work; a claim then would make a range arriving next wait one build
  (the defect, sampled). Latency of the checkpoint is the flush lane's. Without an executor it
  claims (the serial path).
- Round 12: the group tests' held executor runs each build as a chore-scheduler task (the
  test's worker) instead of never: with item 2 never claiming, held builds would hang every
  checkpoint. Rule 4 claims in those runs become rarer; build_wait and the index tests keep them.
- Round 12: past-seal crash coverage is index-level (parallel_ingest_crash past-seal: the cut
  model over the workers' builds, installs and both commits); the group crash run (lone voter
  builds) passes through the new path without forcing a seal_wait.

- A5 bench (2026-12-15): a LogFull refusal is re-proposed after the next checkpoint, as Xapiand's
  propose_entry does, and the log holds 1,024 entries / 1 MiB between checkpoints (Xapiand: 65,536).
  The checkpoint cadence stays 1,000 acknowledged documents; the 10k row is the diagnostic.
- Phase 3: rule 5 is decided by a count of durable edits (`edits_`), not P_H >= P_b: a commit at
  the same position after a merge still writes, and any edit written after a seal was sealed
  after it (a bare commit seals and completes at once; group seals complete in order).
- Phase 3: nothing is moved out of the live change lists at a seal; entries carry tags, so a
  complete that throws before its edit is durable restores nothing (the design's "puts what the
  seal took back" holds trivially). Metadata keys carry their last change's tag; the edit compares
  every changed key's sealed value with the head's (a first draft filtered by tag and lost keys
  changed before and after a seal; fixed at strata:5ba7c342).
- Phase 3: a seal always takes a freeze number of its own, even with an empty active buffer, so
  changes after it tag above it. Seals live in the index (`seals_`), the group holds the number:
  sealed segments are released on the writer.
- Phase 3: live_reads layouts publish the live state at the finish (their views hold the buffers,
  so the live state is a cut); inverting layouts publish the seal's cut (`build_cut_view`).
- Phase 3: item 2 goes through `sync_and_commit(b, sealed)`, one commit site, so the refound
  mutants on `commit_at` and the device settle (close-unbarriered, close-index-unflushed) cover
  both forms.

- N4 implemented in phase 2 (strata:2d392d71): each build job carries its buffer's storage
  reservation, released at its install; without it a group that rotates between checkpoints
  holds every reservation until the next commit (the group tests run with a storage budget).
  Test: parallel_ingest_test `storage_reservation`; mutant `reservation-kept`.
- The group notifier's handle is a shared_ptr the group keeps (strata:2d392d71): a group whose
  index closed first (borrowed::close_index) clears it without touching the index.
- The group tests take the new path under STRATA_GROUP_BUILDS=1 (strata:d6fb6b4f): a held-builds
  executor (writer claims every build) and a 2 KiB buffer share; ctest runs rule-table, held-cut,
  checkpoint-cut, close-cut, running-cut and release-cut that way.
- `rotate()` publishes no view and schedules no merge, unlike the `refresh()` it replaces (round 5,
  design "The group's driver"): a publish there is no cut (rule 7), a merge publish could fall
  between a seal and its complete (rule 6); merges start at each checkpoint's `commit()`, at most
  one checkpoint interval later, unseen by searchers until then. For the correctness review.
- Calls from inside a build refuse (`build_mark`, a thread-local keyed by the index's build
  signal, which moves with the index) rather than detect self-waits at each wait.
- memory_bound's T is measured, not assumed: the design's T is the transaction's accounted bytes.

- Builds get their own executor group per index, flush class, `per_group` wide (one under
  Xapiand), not the merges' group: by arithmetic the shared lane would cap at 61k / 24k, below JC.
  A second build per index waits for A5's `per_group` 2 row.
- One wait shape for every waiter: claim queued builds, then wait on the build's word (JC by
  parking its chore item, synchronous callers on the atomic). No special lane per mode.
- A retried build reuses its freeze-time id once the partial file's removal is durable: "never
  reused" relaxes to "never reused while a file of that name may exist", the rule's reason.
- Rule 7 added (views are cuts): the finish publishes the seal's cut, since `publish_point`
  publishes only with empty buffers and a live publish could hide a superseded copy's successor.
- C-wiki's per-thread figures apply the stage shares to 0.059 (JC 35k, build lane 32k, group
  34k); both docs show them beside the stage table's (N1); A5 settles which holds.

- Chose (c) over (b): (b) moves at most 12% of JC beyond (c) at the cost of N buffers, N segments
  per freeze and cross-buffer deletes; over (a): inversion proper is 3.3% of JC.
- Byte identity is claimed with merges held still and no budget pressure; under pressure freeze
  points may differ (documents and deletes still identical). Stated in the design.
- Pins and waiting releases keep today's one-item checkpoint (same seal, build, complete, awaited
  in place), so D199's "a release never moves the head" holds without new rules.
- The complete (syncs, edit) stays on the chore in this quest; moving it off is a follow-up only if
  A5 names its latency.
- Xapiand's turn held across the checkpoint wait and its double decode are named as Xapiand's,
  not strata changes.
- Round 10: refound's close-flush-early keeps its case `crash plain` until DU6's main probe
  (261214-192251-0a2332) says whether its survival there is pre-existing; close-cut 16 and
  checkpoint-cut 16 kill it on both paths at strata:0d74c262 (261214-192249-cdc300).
- Round 10: the helper's retry-removal-unsynced (no directory sync between a failed build's removal
  and its retry) and failure-removal-unsynced (none before the stall reports) survive every cut of
  build_enospc_crash and are dropped as unobservable by a power cut: the removed names are named by
  no head, the open takes next_segment above every file on disk, and the edit that names the
  rebuilt segment orders its file and the directory first. The syncs stay for the space
  ("A failed build": the partial files' space returns once their removal is durable), which
  faultfs does not model. For the durability lens.
- Round 10: the build-wait test hook (`strata::group::before_park`, under STRATA_GROUP_TEST_HOOKS)
  lives in group.hh and compiles only into group_build_wait_test: the only way to land a build's
  end between an item's build_wait answer and its park.
- Round 10: rule 7's case and the inverting TSan run use prospect's search layout (no strata layout
  inverts); prospect's library builds at prospect@3e7e1e6c with the newer pins, so they run now,
  apart from item 9's prospect_engine and prospect tests.
- Round 11: a build's segment records are not owner state until their install (build_owned),
  rather than moving every drop to the owner: a throw inside streamed_segment unwinds its local
  on the worker, which no hand-off can catch. The check stays on every other record.
- Round 11: the assert-on evidence is its own job (Debug -O1, build-assert), not a change to the
  Release gate's command.
- Session not titled by me (subagent of the lead's session).
