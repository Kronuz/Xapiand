# cluster: journal

State: ready for review (closure, D213; code frozen at Xapiand:838176f9a); round 98k evidence queued at the head (ids in Evidence, round 98k)
Quest: .campaign/xapiand/quests/cluster.md (the lead's; never edit it)

## Doing

2026-12-16 (98k, contributor: end the magic-number wait class; tests only, src/ untouched).
- Class: an until(cond, N) limit at or below its mechanism's worst case (98h retired 2 s vs 3 ticks + dial; 98j
  job 261216-050616-5cccf4 leader_none :342 1500 ms vs a retried keepalive's 2.5 s). Sites: every until in
  tests/cluster: test_node.cc 20, test_cluster_node.cc 57 (+ settled()/settle defaults, agree x3, closed_by_member
  2 s x3), test_rpc.cc 2. test_route/test_search/parity have no until wait (their `until` is Bounds::until, a WaitBound).
- Fix (Xapiand:838176f9a): `cluster_test::bounds` in hosts.h beside until: design constants (Timing interval and
  down_after, duplicate_window, sweep 250 ms, dial 1 s, root election 500 ms, probe 1 s, join idle 10 s) and one
  named bound per mechanism (exchange, retried_exchange = 3 intervals + dial, membership_change, leader_change,
  formation, root_formation, seeded_formation, root_election, root_growth, root_shrink, record_change, down, ...),
  each `kept(derived, former)`: none lowered. Raised to the derived worst case: leader_none 1500 ms -> 2.5 s and
  2 s -> 2.5 s, leaders_crossed 2 s -> 2.5 s. test_node's local `dial`/`reach` and the four `o.dial = 1s` now
  bounds::dial / bounds::membership_change.
- Measured-time assertions (class 2): test_node.cc:332 down-after-kill `1000..2000` -> bounds::down_earliest
  (1000, kept: proves no early fire) .. bounds::down_latest = (down_after+1)*interval + sweep = 2250 ms (the last
  keepalive heard up to its deadline after the kill, then the sweep); test_cluster_node.cc:1063 `<= 2s` ->
  down_latest; :1550 `>= 10s` -> bounds::join_idle. Left as they are (no design constant beyond the request's own
  budget, listed only): test_route.cc 538/548/563/581/623/648/705/731 `took < 1500ms` and 676 `< 2s` (1 s budgets),
  test_search.cc 740/748 `< 1500ms` (1 s deadline), test_rpc.cc 252-253 `250 <= ms < 2000` (300 ms deadline),
  test_cluster_parity_parts.cc 336 `< 3s`, 374 `< 12s`, test_membership.cc 271 `<= 2s` (pure table, fake clock).
- Load (tests/cluster/load_loop.sh BIN 10 4: node_* x7, server reachable, standing; 10 rounds each beside 4 busy
  loops, inside `quiet light`): before (ec369ce06 binaries) 88/90, leader_none 8/10 (both FAIL :342 1500 ms);
  after (838176f9a) 90/90. Also test_rpc 144, rpc_methods 264, route 138 checks OK.

2026-12-16 (98j, contributor: the three reds of round 98i's evidence).
- Red 1, async_check (jobs 261216-032046-479e51, 261216-032149-0f9134; also CI 49783168448's "Build + unit + smoke"):
  pool.cc [mutex] 6 > 5, pool.h [mutex] 2 > 1 = 93af71c6c's `placing_mtx_` (lock_guard in place_replica, the array in
  pool.h). Where it is held: place_replica is a plain function (no co_await), called only on WorkPool workers: the
  open's found inside the catalog's resolve hook (IndexCatalog::host::resolve, run in strata's open chore), and
  found_replica's/join_replica's IndexChores query chores. Never on a reactor thread, never across an await. But it IS
  held across the founding's I/O (held_marker's read, mkdirs, the marker's write, replicas_->put synced, the syncs) and
  groups_->holds (an on_loop round trip). So it is not "a short map operation": by the lead's rule it gets no row.
  The async per-path gate (IndexGates' shape: map + event under a short mutex, waiters co_await) fits found_replica and
  join_replica, which are coroutines, but not the open's found: strata's catalog calls resolve synchronously inside its
  open chore (strata/core/catalog.hh, outside this file set and repo), so that founder cannot park. Blocked on the
  lead (see Blocked on, 98j). No code change; async_check stays red until the ruling.
- Red 2, cluster_server_stored_closed 67.7 B > 64 (job 261216-032058-2be049). Measured, 10 runs each, under quiet light
  (.scratch/cluster/98j/results.txt): 7350522db 50.3-62.2 B (median 57.8), 0f21909e4 54.6-61.5 B
  (median 57.3). Same distribution: not 98i. Cause: the figure was the process heap's growth across keep, so every
  other thread's allocations in the window counted (the one-node cluster's loops, journal, timers); 67.7 under the
  suite's -j4 load, 84.3 once before (261202-063321-c75218). Fix Xapiand:acad79f62 (test only): the test binary
  replaces the operator-new family (test_loop_yield.cc's shape) and counts the net bytes a thread allocates while its
  flag is set; the flag is set on each group loop (posted through groups.io(l)) around keep. Exact: 40.4 B in 10 of
  10 runs; 64 kept. Mutant (local branch mutant/xapiand/cluster-r98j-stored, Xapiand:a6fb9d0db, keep reserves its
  table x4): 72.4 B, FAIL :1047, 3 of 3.
- Red 3, cluster_process_single TimeoutError at 28.49 s (job 261216-032058-2be049): the client's 5 s on
  `DELETE /:cluster/tokens/1` (test_single :438). That DELETE is a document delete, DB_CREATE_OR_OPEN (master too):
  on the branch it founds `:cluster/tokens`' 5 shards (solo log: "leads its group in term 1" x5, then 404). First DELETE
  on a fresh solo node, 6 starts each: 7350522db 0.17-0.39 s and one 2.9 s; 0f21909e4 0.18-0.37 s. Later DELETEs 2-6 ms.
  20 of 20 local runs pass at head (4 parallel, 15.4 s each; the red run took 28.5 s: a loaded host). Attribution: not
  98i; the branch's founding cost under the suite's load (the 261201 failures were other checks of the same case,
  also load). Fix Xapiand:fc12604ec (test only): the three loopback probes wait 12 s, past the server's request
  budget (8 s, deadline.h), so a slow answer reads as its status. No mutant: a bound, as 98h's. Data:
  .scratch/cluster/98j/probe2.txt, single/.

2026-12-16 (98i, contributor: two reds under D213's freeze, root-caused and fixed in code).
- Red 1, CI 49753257812 ASan unit job, test_index_delete_http "foreign-schema writers racing a DELETE" -> 500
  "create journal file: File exists" (PUT /fa7/w17, /fa7/w19). Cause: two founders of one replica at once. The DELETE
  releases its gate; the three waiting writers re-create fs7 together. Writer A's resolve places it (record created,
  found_all running found_replica, detached). Writer B's place reads the record present, `owed_` empty, so "placed" at
  once; B opens the shard and the open's found (pool.cc resolve -> found -> place_replica) runs beside A's
  found_replica's place_replica on the same path: both see no marker, both `create_exclusive(GROUP_MARKER)`; the loser
  throws EEXIST in the catalog open, which fails every pin waiting on it (500). Not create-vs-drop: the drop had ended.
  Proof: test_two_founders_of_a_replica_both_answer (test_index_delete_node.cc) holds the placement's found
  (replica_step), lets the open's found check the path (directory_ops.exists) and waits for the placement's "marker"
  step: without the fix 3/3 runs both PUTs 500 with the CI's exact text; with it 3/3 204. The http race itself did not
  reproduce locally (0 of 700 races, macOS RelWithDebInfo, up to 8 nodes in parallel).
  Attribution: this branch. place_replica, the replica list, records/place_index and found_replica are not on master
  (master's src has one create_exclusive, the delete intent's).
  Fix Xapiand:93af71c6c: place_replica checks and writes under a per-path lock (64 stripes, lexical path); the later
  founder finds the marker (Placed::again). Doc: shard-groups.md "The create's coordinator". Local: the delete node
  suite 21/21 cases (39 checks), test_index_delete_http passes.
- Red 2, job 261216-003532-fdcf0a, cluster_server_reachable :1037 x2 (nodes 2 and 3). Not the 98h class (a bound
  below the design period): 3 s is six keepalive intervals, the design's reach is two (1 s); node 3 had 6 s. A real
  miss. Traced locally (trace patch ~/.scratch/xapiand/cluster-r98i/trace.patch, not committed): 11 of 60 runs failed
  (4 in parallel; 1 of 40 untraced). node 1's stop takes ~1.2 s; its keepalive misses during the stop (marked,
  leader forgotten), its transport refuses the probe's ping (a refusal clears the mark: heard), and every later miss
  is to node 1 as contact_ with leader_ 0, which marked nothing (`missed` reported only `to == leader_`). Rounds 92/93
  filed the same 2-of-7 shape as load; it was this.
  Attribution: this branch (membership_node.cc is not on master).
  Fix Xapiand:0f21909e4: missed() reports every missed node (on_leader_asked(to, false)); only the leader is forgotten.
  routed-write.md "Reachability" table row and note. Local: reachable 0 of 60 (4 in parallel); ctest
  ^cluster_(server|node|membership|route)_ 56/56.
- Pushed at Xapiand:ae72f012b; CI 49783168448 (the lead checks it). This CI-id commit is unpushed (a second push would cancel the run).
- Mutants (local, never pushed): mutant/xapiand/cluster-r98i-founder Xapiand:d3f13366e (lock removed, test kept);
  mutant/xapiand/cluster-r98i-reach Xapiand:b71567191 (only the leader's miss marks).

2026-12-16 (98h, contributor: `cluster_node_retired` intermittent under D213's freeze).
- Failures: 261215-215001-263a2e (13 passes, then 1 fail) and 261215-184358-67c85e, both "refused everywhere in 2001 ms" with
  :299-302 failing: node 2 still linked to node 3 and at the old directory. The poller ran to exactly 2001 ms both times,
  so the process was not stalled as a whole (a SIGSTOP of 2.5 s after the removal fails at 2508 ms, not 2001).
- Mechanism (membership_node.cc): no push. The leader applies a root version above its own only on its tick
  (`tick`, every Timing::interval = 500 ms); a member learns it from its next keepalive's answer (`epoch` > version)
  and fetches the directory (deadline Options::dial, 1 s in the test), then `apply` removes the node from its pins.
  Fault-free reach: two intervals + 2 RTT = 1 s. A keepalive (deadline one interval) or fetch (deadline dial) that
  fails is retried at the next tick: one retry reaches 3 intervals + dial = 2.5 s. The test allowed 2 s.
- Measured (local, quiet light, ~/.scratch/xapiand/cluster-retired): 1560 runs, 0 failures; propagation min 485,
  p50 491, p99 500, max 997 ms (200 serial, 400 x4 parallel instrumented, 240 x4 of the slot's own binary,
  480 x16 parallel). Node 2 applies in the same ms as node 1 (its tick follows the leader's), one keepalive (k2=1)
  in 478 of 480. No record of the removed node after removal (records +0 in 480), no leader change.
  Hypotheses refuted: a removed node's keepalive re-recorded between apply and remove_node (forced with node 3 at
  10 ms keepalives and with node 1's loop held 700 ms over its tick: 0 of 20 each); a whole-process stall (above).
- Cause, as far as the evidence goes: on the job host (loaded: 67c85e ran beside cluster_process_three/single and
  rpc_methods_malformed) one exchange of the chain missed its deadline, which the mechanism retries at the next tick;
  2 s sits between the fault-free reach (1 s) and the one-retry reach (2.5 s). Not reproduced locally, so which
  exchange was late is not shown. Attribution: this branch (membership_node.cc and tests/cluster/test_node.cc are
  not on master).
- Fix (test bound, no code): Xapiand:3c707d864. `reach` = 3 * membership::Timing{}.interval + `dial` (the test's
  named Options::dial, 1 s), used by `until` in test_retired; header and docs/mechanisms/cluster-membership.md
  state the bound by its constants. Local: every test_node case passes once; retired 30/30.
- D214: Xapiand:901336757 cherry-picked as Xapiand:2775a76d9 (-gz on the ASan + UBSan matrix flags).
- Pushed at Xapiand:7350522db; CI 49753257812 (the lead checks it). This CI-id commit is unpushed (a second push would cancel the run).

2026-12-15 (98g evidence, contributor: evidence only, no code change; head Xapiand:deee049d5, journal-only over code Xapiand:b429ff365).
- Round 98g's code is the quest head (Xapiand:b429ff365, pushed: manager.cc skips the startup snapshot under TSan, test check in
  test_cluster_process.py). The lead cancelled the stale queue at 638730c34; every criterion's evidence is queued again at the head.
  Test-only commands: slot xapiand-cluster-r97, --after the build 184049-1f2adb (incremental over the slot's build-ninja), --minutes 120.
  Jobs with their own build were `job rerun` (their build is in the command); the strict C1 rows keep their cap. No bare rerun of a test-only job.
- 98g's own rows: A1 `^cluster_process` (every process case, which checks the TSan snapshot line) 184604-510acd; A1/A3 `^cluster_parity` 184345-6a1199;
  every cluster test 184547-a55837. The 98g mutant (Xapiand:a8ca1f8e1, snapshot taken under TSan) discriminates only on Linux TSan: no local job;
  CI's `Unit tests under TSan` green at the head stands in for it (cluster_process cases must pass the new check), and the mutant's own CI run
  is the lead's. Not claimed from a local run.
- Not rerun (superseded by a criterion's newer job, as in 98e): A5's build-cluster, ASan and fuzz jobs, the `build`-dir rpc runs, the older A10/A11 loops,
  parity-views script 9238d0, stale gate jobs. A2/A3/A5/A15 fails-without jobs: the old ones, valid while their reverted code is unchanged;
  the A7 T6 mutant timed out twice (45 min), rerun at --minutes 120 (184723-bc46e5).
- Gates last: `campaign verify cluster --for A1,A3,A4,A6,A15` queued the cluster check and no-walk.

2026-12-15 (98g, contributor 98g: CI 49679506812's red `cluster_process_restarted` under TSan; prepared, unpushed).
- Round 98g (prepared, unpushed). The 503 is downstream. The first FAIL is "node2 joins": node2 logged "Servers
  listening (HTTP)" at 00:34:46 and nothing after but its own "up -> suspect -> down" (00:35:14). It was not ready
  after 30 s, and 30 s after SIGTERM it had logged no "Signal received". node2 holds the founders of .__2 and .__5.
  The create's found_all therefore settles `unfounded` at the request's deadline, not at the `unrequested` 30 s:
  PUT d0's two 503s are 9 s apart inside the test's 15 s `landed` retry. The 503 is the designed answer, but a
  client retry cannot help while node2 stays wedged, so a test-only retry is no fix.
- Cause: the startup callstack snapshot under Linux TSan. manager.cc setup_node_task runs make_servers ("Servers
  listening"), housekeeping start, `traceback::callstacks_snapshot()`, Metrics, then set_ready_impl. That last step
  starts the HTTP reactors and logs "Ready to Rock".
  1. The snapshot always logs "traceback: cannot take a snapshot of callbacks" on a Linux TSan node: node3 did here,
     and so did every live node in the round 82 logs. Its own loops are time-bounded (about 1.2 s).
  2. node2 logged neither that line nor Ready, and had no HTTP reactor threads, so it never left the snapshot.
  3. The /proc dump (25ae34670's, first CI capture) shows MAIN (the main thread, the control loop that runs the
     snapshot) at 100% CPU in both samples. JB and JC01 were at 100% in both, and JL had joined them by the
     second sample. Every thread at 100% is a registered SIGUSR2 recipient. The unregistered threads (the other
     MAIN-named threads, the second JL) idled in epoll or futex.
  4. SIGTERM goes to the busy main thread, which TSan queues to an intercepted call that never comes. This refutes
     round 82's futex hypothesis: the main thread was running, not parked.
  So the main thread is inside its own SIGUSR2 handler (TSan runs it at pthread_kill's interceptor exit), and the
  busy cluster threads are inside theirs. The handler calls glibc `backtrace()` (the libgcc unwinder) on x86_64.
  The exact spinning instruction is not proven: the dump has thread states, not stacks.
- Same class as round 82's "class 1" and round 96's C2, all in this window: cold_lagging, rejoin, grown_schema,
  restarted (49317586524), parity delete_refused (49385839701), three (49622025950), and restarted here. The macOS
  TSan probes never reproduced it: 0 startup stalls in 160 starts (89bb43, 78acc2) plus x80 at 9a034d. On macOS,
  backtrace walks frame pointers, and the snapshot settles (1 "cannot take" line in 90 node logs in
  learner-stop-r83). No local Linux exists (Docker's daemon is down; Detent's VMs are off-limits), so there was no
  local repro. The normal build was not looped under load: the window is TSan-only.
- Attribution: master. Master has the same call (master:src/manager.cc:888) and the same traceback pin (5783f169).
  The branch exposes it: about 30 multi-node process cases run under Linux TSan, and the branch's cluster loops
  (JL, JB, JC*) are registered threads.
- Fix, prepared (code), Xapiand:b6135c14d on local branch `prep/xapiand/cluster-r98g` (parent 638730c34, the quest
  head; kept off the quest branch so the 77 queued jobs keep their head). manager.cc `STARTUP_SNAPSHOT` is false
  under TSan (`__SANITIZE_THREAD__`, or clang's `__has_feature(thread_sanitizer)`), so the snapshot is skipped there.
  Other builds keep it for the SIGINFO dump's busy-thread view (changelog: "INFO signal showing busy threads").
  docs/dev/testing.md gains "TSan and the startup snapshot".
- Test (same commit): test_cluster_process.py fails a case whose TSan node logs the snapshot's line. `tsan_build`
  looks for `__tsan_init` in the binary: True on build-tsan-stall, False on build. The gate was checked with clang
  -fsanitize=thread (skipped) and plain clang (taken); GCC defines `__SANITIZE_THREAD__`.
  Local, normal build (quiet light): restarted x2 and three, OK.
- Mutant: `mutant/xapiand/cluster-r98g-snapshot` (Xapiand:a8ca1f8e1, local, never pushed) takes the snapshot under
  TSan again. It discriminates only on Linux TSan, where every node logs the line. macOS TSan settles the snapshot,
  so a local `--fails-without` would pass at the mutant: not evidence.
- Jobs once pushed (the lead's batch): CI's "Unit tests under TSan" row at the fix (every cluster_process case passes
  the new check), plus a CI TSan run of the mutant branch, where cluster_process cases must FAIL on the check. Local
  jobs: rerun `cluster_process` (A1's process rows) and the parity cases at the new head. Their code changed only in
  manager.cc, so every other evidence row stays as queued.
- Not fixed (library, out of the freeze): traceback's x86_64 handler calls glibc `backtrace()` from signal context.
  aarch64 walks frame records instead. The operator's SIGUSR1/SIGINFO dump still broadcasts SIGUSR2 in every build.
  See Blocked on (98g).

2026-12-15 (98f, contributor 98f: CI 49660331595's red `cluster_process_root_close_in_flight`, under D213's freeze).
- Cause (test schedule, not the root-close path): consensus starts an install only from the peer's rejected append
  (core.h: `peer.lacks_base = peer.next <= base_index_` on the rejection; `replicate()` emits SnapshotNeeded only when
  `lacks_base || requested`). Round 96's schedule SIGSTOPped node3 at its "admitted node" line, before its root
  replica opened and answered, so no install to node3 ever began; node2's install ends in ms between node1's 250 ms
  reports. Every CI attempt (Build + unit, TSan: 3 of 3 each) shows exactly that: the stopped node up -> suspect ->
  down 1.5 s after admission, no "root install under way", node1 never signalled. The close was never exercised.
- Attribution: introduced by this branch: the test (Xapiand:e02879c09) and its round-96 schedule exist only here;
  master has no test_cluster_process.py. Local repro at Xapiand:748e70915 (quiet light, RelWithDebInfo): attempt 0
  "no install under way in 60 s", attempt 1 passed only by holding node2 (luck of the sampler).
- Fix (test only, Xapiand:22dd15ad8): node3 stopped at admission, then resumed in slices of 1 to 4 ms, each followed by
  0.3 s stopped, until node1's latest install report names node3; then the round as before (0.5 s recheck, a root
  write, SIGTERM, resume). Local: 10 of 10 runs held node3 at attempt 0 after 13-20 slices, node1 exited 0 in 1.5-1.7 s
  (.scratch/xapiand/cluster-root-close in the worktree).
- No code change, so no mutant: the fix is in the test's schedule (D213: the freeze holds elsewhere).

2026-12-15 (98e, contributor 98e: evidence-only, no code change; head Xapiand:b4b1b4fab, journal-only over code Xapiand:5aeb47510).
- Stale criteria rerun at the head. Test-only commands run in slot xapiand-cluster-r97 --after the round-97 build 141042-3479f1 (the
  slot's build is the code at the head; `job rerun` drops --after, so they are `job submit`s of the old commands); jobs with their own
  build were rerun (TSan) or resubmitted (C1 at `strict`: an `exclusive` hold lasts 30 minutes and waits for a load of 400).
- Not rerun, superseded by a criterion's newer job: A5's build-cluster, ASan and fuzz runs (2b5e4d, f98de7, 187dc4, 6ca616, 4d45de), the
  `build`-dir rpc runs (5a4591, d9be07), the older A10/A11 loops (79a9f2, 94323f, 120736 all-cluster = 141104-a84081), 9238d0 (parity-views
  script, 75 min, outside the checkout), the stale gate jobs c89859 and 40df32 (verify queues both at the head). A3 gained
  `^cluster_parity` (151951-ee3812), which no old job ran.
- A7's fails-without 525a9d (T6 mutant, Xapiand:491dac9e0) ended at its 15-minute deadline ("result is invalid"), not as a failed test:
  rerun with --minutes 45 (152445-31c81a). If it times out again, A7 has no valid mutant: the lead's.
- m5: `job rerun --commit Xapiand:63fbf82af 849218` answers "still holds at b4b1b4fab2c6" (the code its mutation reverts is unchanged):
  849218 stays evidence; m5 also queued as its own job at Xapiand:63fbf82af.
- The gates: `campaign verify cluster --for A1,A3,A4,A6,A15` queued the cluster check and no-walk (both tagged for all five).


2026-12-15 (97, contributor 97: D2 per D212, T1, A1, C2).
- D2 class (one line): an intent outlives its gate only once a drop began, and it never deletes what it does not name.
  Sites: drop_here's intent (named nothing: now each key with its live marker's group, `DatabasePool::live_group`,
  read in the chore that writes it, under the gate; a key with no live group, an open in flight, is not named and is
  dropped by the delete's own pin, keyed by none); the resume's drops (keyed by the named group, as a leave's were);
  the resume's record and settings steps (`created_again`: a named key holding another live group means the index
  was created again, so the record and settings stay and only the intent goes); begin_holding's pre-drop failures
  (any error, not only the deadline, removes a fresh intent; a resumed one stays, since an earlier run may have
  dropped part); a leave's intent (named the record's groups already; it is fresh, so a pre-drop failure removes it
  and the root's tombstone brings the leave back). Old intents (keys with no group column) decode as group 0, any,
  and resume as before: the doc says so.
- Doc: index-delete.md, the intent's groups with a per-key resume table, and the outcome lifecycle table with the
  `kept` state and the "a create at the path" and "the next start" columns.
- A1: `Finishing` is an atomic `done` plus one `task::event` (set by the finish, and by the request's deadline or
  cancel; set() is idempotent): no mutex. async_check --strict locally: unclassified 0.
- T1: test_pool's case checks `!dropping(path)` (PoolTestAccess) and reopens with DB_OPEN, records.asked == 1.
- C2: Unit TSan of CI 49646885605: cluster_process_three passed (38.27 s). Its one failure was cluster_parity_parts:
  a data race between test_a_delete_past_its_deadline_finishes_detached clearing `pool.drop_step` (main thread,
  test line 381) and the detached drop reading it on a worker (pool.cc:1522, drop_files "tombstoned") after the 504.
  A test race: the test leaves drop_step installed (a no-op once released) until teardown.
- Tests: parity_parts `test_a_kept_intent_never_deletes_a_later_write` (the probe's (b): finish fails at
  "settings", DELETE 500, intent kept, PUT doc3 2xx; the start's resume; doc3 200, index 200, doc1 404);
  index_delete_node `test_a_resumed_intent_keeps_a_later_group` (finish fails at "dropped", PUT /later/7, the
  process dies with no stop, restart: intents 0, /later/7 200, /later/ 200, /later/2 404) and
  `test_a_failure_before_the_drop_leaves_no_intent` (a throw at step "intent": 500, intents 0, doc 200, no gate).
- Local (quiet light, targets built): parity_parts OK 62 checks ("DELETE 500, intents kept 1, then PUT doc3 204";
  "GET doc3 200, GET index 200"); index_delete_node all 20 cases ok; test_index_delete OK 733; T1 "not_available
  after 1008 ms", OK.
- Mutants (.scratch/xapiand/cluster-r97/mutant.py in the home, plumbing, never pushed), on Xapiand:5aeb47510:
  m5 the first pin `unrequested` (T1) Xapiand:63fbf82af; m7 decode drops the group column, so a resume ignores the
  recorded groups (D2) Xapiand:ec6ddd424; m8 a pre-drop failure keeps the fresh intent Xapiand:9bec4fb1b.

2026-12-15 (96, contributor 96: D211's scope, D1 T1 C1 C2 root_close_in_flight E1 RT1).
- D1 (class, one line: once a delete's drop has begun, its outcome is never 503 and its finish never takes the
  request's bound). Sites: the drop's first pin (the boundary), a later key's drop_local, the record step, the
  settings deletion, the caches and the intent removal. `DatabasePool::drop_local` splits into `begin_drop` (the
  pin, by the bound; the index handed back marked dropping: decided) and `end_drop` (the deletion's own open,
  unrequested). index_delete.cc: `begin_holding` (first pin; past the deadline or on cancel the intent goes,
  nothing dropped, 503), `finish_rest` (every later step, `unrequested`, the record step included),
  `index_delete::drop_here` (public): the rest runs detached via `run_detached` with the gate's exclusive hold moved
  in; the request waits on a `Finishing` event under a `task::deadline` from its bound: past it 504 "began and did
  not finish by the request's deadline"; a failed finish answers 504 (an unanswered wait: not_available, busy,
  timeout, network, cancelled) or 500, intent kept, gate released (`failed_past_drop`). A leave stays inline (its
  ack follows its drop; G1/N1 own its bound). Doc: index-delete.md "The delete's outcome" with its lifecycle table.
- Tests: parity_parts `test_a_delete_past_its_deadline_finishes_detached` (the probe's case: drop held at "closed";
  DELETE answers 504 < 12 s; then GET index 404, no intent, GET doc 404); test_pool
  `test_a_delete_first_pin_ends_by_its_deadline_and_drops_nothing` (T1: a create's open held at the root record; 
  drop_here with a 1 s bound: not_available < 3 s, no intent, no gate entry, then the index opens, not dropping).
- Mutants (.scratch/xapiand/cluster-r96/mutant.py in the home, plumbing, never pushed): m5 begin_holding's pin with
  `unrequested` (T1), Xapiand:a153bd1a7; m6 drop_here's finish awaited inline, not detached (D1), Xapiand:c77e590da;
  both on Xapiand:de8a7cf38.
- Local (quiet light, targets built, no errors): T1 "not_available after 1004 ms with the open held", OK; D1 "504
  after 8005 ms, the drop still held", OK (9 checks); ctest test_index_delete, cluster_route_deadline,
  root_close_in_flight passed (attempt 0: node2 held, node1 exited 0 in 1.5 s).
- RT1: routing x20 261215-110023-9d4592 at Xapiand:96f2048c2: 0 of 20 runs failed.
- C1: test_route.cc's `world.stall` assignment takes `world.mutex`.
- root_close_in_flight (CI 49622025950 Build + unit log): every attempt is "no install under way in 60 s; joined
  ['2', '3']": node1 is never signalled, so this is no stop-path miss. node1 reports installs from a 250 ms refresh
  (RootRecords::take, `installs_needed()`), and a small checkpoint's install ends in milliseconds on that runner, so
  no sample sees one (TSan's slower run sees it and passes, 9.74 s). Fix (test): node3 is SIGSTOPped as soon as it
  logs "admitted node": its install cannot end while it is stopped, so node1 reports it; the rest is unchanged.
- C2 (CI 49622025950 TSan log, cluster_process_three): used1 logged "Servers listening (HTTP)" and never "Ready to
  Rock" nor "traceback: cannot take a snapshot", so setup_node_task stopped between make_servers and set_ready_impl:
  `traceback::callstacks_snapshot()` (SIGUSR2 to every thread; TSan defers async signals) or Metrics. Its SIGTERM
  then logs no "Stop 1": join() drains the control tasks (`drain_control`) to the stop's deadline, and that task never
  ends. The waiter's SIGTERM shows the same drain, 31 s from the signal to "Stop 1", consistent with a detached
  `unrequested` 30 s root wait (reconcile) after its root leader was stopped. Not proven: the hung() dump has thread
  states, no stacks. No fix this round; see Blocked on.

2026-12-15 (95b, contributor 95b-2: the part pins, the class's last sites; narrow).
- Class (one line): a request's pin waits only to its own deadline; a pin on a request or RPC path never takes
  `unrequested`. Sites, from grepping every `DatabasePool::pin`, `lock_shard` and `drop_local`:
  | Site | Bound now |
  |---|---|
  | PoolShards (search and stats parts), in process | the coordinator handler's `bound_`: `fan_out(..., WaitBound)` and `fan_out_statistics` take it instead of a time point; ServerNodes keeps it |
  | PoolShards at a peer | `rpc_entry(call)`: `SearchParts::serve(method, envelope, bound)`, made in node.cc's handler |
  | a DELETE's first `drop_local` pin (found by the sweep: it armed no deadline at all) | the DELETE's bound; past it, as a cancel: the intent goes, nothing dropped, 503. Later pins `unrequested` (the delete runs to its end once a drop began) |
  | `leave_replica`'s `drop_local` | `unrequested` (a group's leave) |
  | `.xapiand/indexes` at a DELETE, index_resolver_lru.cc's handlers | `unrequested`, justified: node-local, their open never waits on the cluster |
  | `Shard(IndexPin, ...)`'s default | `unrequested`, only tests use it (test_engine_error.cc, outside the set) |
  `drop_local` takes a required bound (tests/test_index_delete.cc's two calls pass `unrequested`). shard-groups.md's
  call-site table has the rows.
- Test: cluster_parity_parts `test_a_held_pin_answers_by_its_deadline`: a DELETE's drop held in its own open
  (`drop_step` "closed", up to 20 s, the slot `opening`); a stats ask of the index with a 1 s bound (PoolParts::serve,
  as a peer's) answers not_available "did not open by the request's deadline" < 3 s. Local (quiet light): "after
  1000 ms", OK. A create's hold (`create_step` "marker") does not hold the catalog's open: the placement places the
  replica before any pin, and an open pin then answers not_found at once.
- Mutant m4 (.scratch/xapiand/cluster-r95b/mutant.py in the home, a plumbing commit, never pushed): the PoolShards pin
  with `unrequested`, Xapiand:21103ec50 on Xapiand:42c496418.
- Not tested: the DELETE's first-pin site. A second DELETE during a held drop (local probe) answered 503 after 19045 ms:
  it waits elsewhere first (the index's delete gate, by the time), so it never reaches the pin, and no setup holds a
  DELETE's first pin alone. That 19 s wait is itself a request path past its deadline: Blocked on (95b).
- Round 95's mutants m1-m3 and r1 stay queued at their commits: none reverts code this round changes.
- Code: Xapiand:86797a23d (fix), Xapiand:42c496418 (test).

2026-12-15 (95, contributor 95b: compile fixes, D208, the round's tests).
- Compile: manager.h and schemas_lru.h include deadline.h; ServerMap::indexes takes the bound; index_delete.cc's
  nudge passes the bound as a coroutine parameter (no capture); tests updated (`cluster::unrequested` where no
  request waits; tests/cluster/bounds.h's `cluster::testing::Bounds::until(t)` where a test states a deadline: a friend
  struct no source file defines, so production code cannot make a bound with it).
- D208: `DatabasePool::pin(endpoint, flags, bound, cancel, use)`, bound required: a requested bound arms a
  `task::deadline<engine::Host>` on the pin's token (catalog.hh:557's `stop`); past it the wait answers not_available
  "did not open by the request's deadline", the open going on for the other pins. `lock_shard` takes the bound (handler
  passes `bound_`, schema/index.cc `db_handler.bound()`); `Shard` keeps it, as it keeps `cancel`, for `ready()`'s
  pin again (a missing index's, after a reopen). The BOUND-PENDING markers are gone: the two found sites say shared
  work. shard-groups.md's call-site table: the shared open, the bounded pin wait, a delete's pin.
- Tests: test_pool `test_a_create_pin_ends_by_its_deadline_while_the_open_is_held` (the root's record held 20 s; a
  create pin with a 1 s deadline answers not_available < 3 s; the same open serves the next pin once the root answers);
  cluster_route_`found_read_deadline` (a leaderless ShardMap's read_index with a placement's 1 s bound: unknown < 2 s,
  the serving node's found_replica read); cluster_process_`restore_twice` (restore_deadline with two documents adding
  two fields: both saves within the part's one deadline, < 10 s).
- Mutants (.scratch/xapiand/cluster-r95/mutate.py in the home): m1 relayed-part bound a fresh budget per wait; m2
  read_index `now + 6 s`; m3 the pin without its deadline token.
- Local (quiet light, full build, no errors): found_read_deadline "unknown after 703 ms", OK; the create pin
  "not_available after 1000 ms with the open held", OK; restore_twice "503 after 7911 ms", OK (both items 503).
- Left: search parts' pins (PoolShards) with `unrequested`: done in 95b (above).

2026-12-15 (95, contributor 95: the converge ruling, closes by type; stopped near the token budget, Next precise).
- WaitBound (src/cluster/deadline.h): constructors private; makers `bound_of(request)`, `part_of(request)` (free
  functions in search_views.cc, friends), `WaitBound::rpc_entry(const rpc::ServerCall&)` (F1: only an RPC handler holds
  a ServerCall), and `cluster::unrequested` (a reference to `WaitBound::unrequested`, the private 30 s-per-wait mode).
  `each`, `lookup_budget` and `unrequested_budget` are gone: no named self-made budget is left.
- Required bound: `IndexRecords::{record_index, read_index, drop_index}`, `place_index`, `ShardMap::lookup` and its
  callers `record`, `read`, `create`, `drop`, `tombstones`, `paths`; `Server::read`, `Server::tombstones`;
  `ReplicaCalls::found(request, bound, done)` (RPC: `rpc_entry(call)` in serve_replicas; local `node == self_`: the
  placement's bound, carried through place -> found_all -> found_here -> found_at with its one deadline);
  `DatabasePool::{found, found_replica, drop, drop_record}`; `resolve_index_endpoints` (default `unrequested`, A6),
  `follow_record`, `wide_search::resolve`, `lua::Processor::compile`, schemas_lru's six helpers; index_delete's run,
  gone, leave, nudge, drop_here, drop_holding, finish_holding (inline: `bound_of(request)`; resumed `finish`, `met`'s
  detached leave, reconcile: `unrequested`).
- RESTORE: restore_routed's id reads take one `part_of(request)` made at the batch's start; each shard's relay its
  own `part_of(request).deadline()`; the restore's DocIndexer takes `bound_of(request)` when relayed, else
  `part_of(request)` per batch (`DocIndexer::part`, set before each `index(batch)`).
- Doc: shard-groups.md "Where a wait's bound comes from": the maker table and the call-site table (E2's 30 s per wait,
  E3's DELETE inline vs resumed rows, take_turn outside the class).
- Local build at afa496a5f (quiet light, -k 0): errors left after the second commit's shard_map/indexes fixes:
  manager.h and schemas_lru.h need `#include "cluster/deadline.h"`; search_host.cc:615 ServerMap's `indexes` override
  (add the bound); index_delete.cc:649 a lambda capture of `bound`; single_flight.h:125 (from one of the above);
  tests: test_cluster_node.cc:1237, :1277 (a time point where a WaitBound is now taken), :1282 (record needs a
  bound); test_cluster_parity_placement.cc:112 (place_index's time point -> a bound); test_shard_map.cc:371-372,
  :493-494 (read/drop/create with a variable index need `cluster::unrequested`). Then rebuild under quiet light.
- Not done (Next): (1) the fixes above;
  (2) create-open's bound (Blocked on); (3) the tests: a placement whose serving-node read finds no root leader
  answers by the deadline (in-process, test_route.cc or test_cluster_node.cc, with a fake root that goes leaderless
  after the record read; fails-without: read_index on a fresh 6 s), and a relayed RESTORE part whose serving node
  waits twice (schema save, then placement or a second save) answers < 10 s (test_cluster_process.py, from
  restore_deadline; fails-without: `each` restored at search_views.cc's relayed-part bound); (4) mutants from this
  head: m1 `each` at the relay site, m2 `now + 6 s` in read_index, plus r1 rerun; (5) the evidence: build
  --minutes 120 own slot; the cases and mutants --fails-without; `^cluster_` suite; routing x20; reruns of round 94's
  set (081158-50083f, 081157-4218f0, 081159-f02751, gates last); push; CI id; State "ready for review".

2026-12-15 (94, contributor 94: the thirteenth re-check's R1, N-m, N-n and RT1; narrow).
- R1, which bound: per part, `cluster::WaitBound::each(cluster::request_budget)`, not the request's deadline. A
  RESTORE's stream outlasts any one budget (as a bulk's body does), and each of its parts already took a fresh 8 s at
  its relay (N-e). So at the receiving node:
  | Site | Bound |
  |---|---|
  | restore_routed's handler (the id lookups' schema reads, multi-shard) | `each(request_budget)`: each wait 8 s from its start, as each part's relay |
  | the restore's DocIndexer, received from a client (not relayed: a node-local or unclustered index) | `each(request_budget)` |
  | the restore's DocIndexer serving a relayed part (in place at the holder, or over the RPC) | `bound_of(request)`: the part is one request, bounded by the budget from its arrival, the 8 s its relayer gave it |
  The relay (:2148) already sends each part with `now + request_budget`; its comment now names the serving node's
  matching bound. The serving node's bound starts at its arrival, so it ends at most the transit after the relayer's
  (Relayed carries no deadline; every relayed write is bounded so). An in-place serve (`route_write`'s
  `local.serve`) has no forward deadline, so there the client waits exactly the serving handler's bound.
- N-n: `WaitBound`'s time-point constructor is explicit. Views pass `bound_of(request)` (search_views.cc, next to
  deadline_of); processor.cc:541 and schemas_lru.cc's four handlers wrap their deadline `cluster::WaitBound{deadline}`.
- N-m: follow_record(_impl) takes the resolve's deadline (manager.cc's two callers pass theirs; test_node.cc's call
  `now + request_budget`) and its `.xapiand/indexes` handler takes it. index_delete.cc's reserved records and
  index_resolver_lru.cc's three handlers keep `cluster::unrequested`, each labelled node-local (its schema never asks
  the root). shard-groups.md says so.
- Doc: shard-groups.md's WaitBound paragraph (RESTORE per part; node-local handlers; explicit) and Tests
  (restore_deadline).
- Test: cluster_process_`restore_deadline`: schema_deadline's setup (now `leaderless_save`, shared), the last call a
  RESTORE `[{"_id":"r1","late":5}]` at the holder: > 4 s (it reached the save) and < 10 s. The holder's restore
  routes the 1-shard part to itself in place, so the client's wait is the serving node's save: the serving-node leg.
- Not tested: restore_routed's id lookup (multi-shard) at a leaderless root. Its record read waits only on a cache
  miss with the shards cached, which lasts until the next keepalive naming the index (a create's version-0 entry);
  the reviewer found no deterministic setup either. Fixed by the same bound; the mutant restores both sites.
- Local (quiet light, full build at dff1d7151's code, no errors): restore_deadline "503 after 7515 ms", OK;
  schema_deadline "503 after 7513 ms", OK. Mutant r1 (both restore sites back to cluster::unrequested): restore_deadline
  "503 after 29534 ms", FAIL at the < 10 s check.
- Mutant r1 (.scratch/xapiand/cluster-r94/mutate.py in the home): mutant/xapiand/cluster-r94-r1 Xapiand:4c97479c0
  from Xapiand:dff1d7151 (local, never pushed).
- RT1: round 93's routing jobs (071900-c0d4b7, 071900-588b94) had not run at 36b1b8f69; `campaign job rerun` at this
  head replaces them, so their counts come from the reruns (Evidence). This round changes no routing code
  (write_route.cc, shard_map.cc, search.cc untouched). The window is unchanged.
- Code: Xapiand:dff1d7151. Next: the evidence (Evidence); on a routing failure, the wait that reached 8 s (RT1).

2026-12-15 (93, contributor 93: the twelfth re-check's U1-b, the class; narrow).
- Class: a callee re-creating a bound when its caller states none (DatabaseHandler::cluster_deadline()'s 30 s
  fallback for an unset `deadline`, which write_database_view forgot). Fix: the bound is a constructor argument with
  no default, `cluster::WaitBound` (src/cluster/deadline.h): a time_point (a request's deadline, implicit) or
  `cluster::unrequested` (unrequested_budget, 30 s, from each wait's start, as the old fallback measured it).
  `deadline` the member and the fallback are gone; `cluster_deadline()` is `bound_.deadline()`; DocIndexer takes a
  bound too. The compiler found every site:
  | Site | Source of time |
  |---|---|
  | search_views.cc read_document_view (:918), delete_document_view (:949), document_shard (:988), write_document_view (:1240), update_document_view (:1348) | deadline_of(request) |
  | search_views.cc :1432 metadata read, :1503 metadata write, :1589 info, :1656 index exists, :1676 + :1694 index schema/settings GET, :1807 write_database_view (U1-b), :1958 commit, :1999 dump_document, :2034 dump_database, :2391 check, :2434 count/get, :2573 search, :2744 count | deadline_of(request) (the reviewer's :1436, 1507, 1661, 1681, 1699, 1963, 2040 are here; none set a deadline before) |
  | search_views.cc :2115 restore_routed, :2248 restore's DocIndexer | cluster::unrequested: a restore stream outlasts one budget (N-e's class), unchanged |
  | handler.cc :1348 a search's other index, :3009 DocIndexer's placement, :3727 its committer | the making handler's bound |
  | handler.cc :1155 restore from the command line (DocIndexer) | cluster::unrequested |
  | lua/processor.cc :541 a script's foreign document | the compile's deadline (the handler's) |
  | schemas_lru.cc :132 load_shared, :189 save_shared, :221 read_metadata, :637 metadata save | _update's deadline (the handler's), threaded through load_metadata/load_foreign; load/save_shared's resolves take it too (N-c) |
  | manager.cc :203 schema move, :1712 follow_record's reserved records | cluster::unrequested |
  | index_delete.cc :409 reserved records (N-l) | cluster::unrequested |
  | main.cc :866 command-line dump | cluster::unrequested |
  | index_resolver_lru.cc :185, :232, :324 (.xapiand/indexes, node_local) | cluster::unrequested |
  | tests: test_node.cc (31), test_more_like_this.cc (8), test_stopword_search.cc (4), test_loop_yield.cc (1 DocIndexer) | cluster::unrequested |
- Test: cluster_process_`schema_deadline` (test_cluster_process.py): 3 nodes, three 1-shard rf-1 indexes; one whose
  holder follows the root is picked; a schema PUT there, then (past the keepalive naming it) a PUT with no schema, so
  the holder's cache holds the record and placement; the other two nodes SIGSTOPped until the holder's `GET /` marks
  no leader; a schema PUT adding a field at the holder must take > 4 s (it reached the save) and < 10 s (budget 8 s).
  Two dead ends on the way, kept for the reviewer: with the holder leading the root, pass_gates' record read asks
  itself and answers unknown at once; with a leader known but silent, the replace's one ask ends at its 2 s and an
  attributes write is never asked twice, so neither bound decides. The 30 s wait is the leaderless retry loop
  (ShardMap::again until the deadline).
- Local (quiet light, full build at f1e97a1f0's code, no errors): schema_deadline "503 after 7510 ms", OK. Mutant u1b
  (write_database_view passes cluster::unrequested): "503 after 29533 ms", FAIL at the < 10 s check.
- Mutant u1b (.scratch/xapiand/cluster-r93/mutate.py): mutant/xapiand/cluster-r93-u1b Xapiand:6a6e66092 from
  Xapiand:f1e97a1f0 (local, never pushed). Round 92's mutants finished FAILing their cases (s1w 062907-5a3b17
  test_route.cc:598/:600; u1 062909-5fd22a :619 "unknown after 5513 ms"; s1s 062910-bcc3fb test_search.cc:766); this
  round leaves write_route.cc, shard_map.cc and search.cc unchanged, so they hold and are not rerun.
- Round 92's set at 33e986040 mostly ran before the rerun: copy 2 of the suite passed (062851-467375); copy 1
  (062851-3fd9ec) failed 2 of 128: cluster_server_reachable (test_cluster_node.cc:1036, load, as in round 92 item
  4) and cluster_process_routing ("it lands 11.29s after the SIGTERM, within 10s": answers 503+retry 0.18 s, 503+retry
  8.01 s, 204; the second 503 used the whole 8 s budget while node1, the first voter, was gone). The routing case
  passed in copy 2 and in 062852-08335e. For the lead: if it recurs at this round, routing's 10 s window against an
  8 s budget plus Retry-After is the question, not U1-b.
- Code: Xapiand:f1e97a1f0. Next: the evidence (Evidence), then the lead's closure check of U1-b.

2026-12-15 (92, contributor 92: D205, the eleventh re-check's S1 and U1; narrow).
- S1 (search.cc `possible`, `round`): each node's ask takes `share(deadline, waits)`, waits the most any of its slots
  can still make: `min(2 - attempt, order.size() - at)` this round plus `min(2, order.size() - at)` for each later
  round (`later` now counts rounds: search() passes 1 to the statistics round, 0 to the search round). Under rf 1 a
  search part's ask gets everything left, a statistics part's half. Write (write_route.cc `possible`): a forward
  takes `share(deadline, n)`, n = 1 + the replicas untried() can still name after it, at most max_attempts -
  tried; the only replica's forward gets everything left.
- U1: the deadline goes schemas_lru.cc record_schema -> SchemaRecords::replace -> ClusterSchemas::replace (manager.cc)
  -> Server::replace_attributes -> ShardMap::replace_attributes -> lookup_until(deadline). No default: index_delete's
  two callers (N-b) and server.cc's move_schemas pass `now + lookup_budget` (unchanged 6 s); test doubles updated.
- ready_term oracle (test_cluster_process.py): a 504 "shard rpc: timed_out" counts as unknown, as 504 aborted; the
  stored-document checks (no id reused, no write twice, only 201s and unknowns stored) are unchanged.
- async allowlist: the shard_map.cc row names blocking's `future.wait_until(until + late_answer)` (round 91 changed it;
  job 261215-050915-c563ac failed on that one unclassified hit, its tests all passed). Local async_check: 0
  unclassified.
- Docs: distributed-search.md ("The request's deadline", Evidence), shard-groups.md ("One request deadline", Tests).
- Tests: cluster_route `rf1_share` (replicas {2}, budget 2 s, node 2's serve needs 700/1100/1500 ms: 201, one
  forward), `attributes_deadline` (no root leader, replace_attributes by t0 + 1 s: unknown within 1.5 s);
  cluster_search `rf1_share` (the reviewer's probe as a case, plus check_same with one node's result).
- Local (quiet light, full build at 3ca58ad13's code, no errors): route rf1_share "201 after 709/1109/1509 ms",
  attributes_deadline "unknown after 701 ms", search rf1_share "0 shards failed after 707/1108/1506 ms"; dead_hint,
  deadline, record_deadline, paths_deadline, lookup_deadline, search deadline, shard_map attributes pass.
- Mutants (script and local check .scratch/xapiand/cluster-r92/{mutate.py,local_mutants.sh} in the home; branches
  local, never pushed), each from Xapiand:3ca58ad13:
  | Mutant | Branch | Case | Local result |
  |---|---|---|---|
  | s1w forward's old count (max_attempts - tried) | mutant/xapiand/cluster-r92-s1w Xapiand:16994ee2d | route rf1_share | FAIL test_route.cc:598, :600; "504 after 1000 ms" at 1100 and 1500 |
  | u1 replace_attributes on `lookup` | mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81 | route attributes_deadline | FAIL test_route.cc:619, "unknown after 5508 ms" |
  | s1s search's old halving | mutant/xapiand/cluster-r92-s1s Xapiand:bbe2954cb | search rf1_share | FAIL test_search.cc:766 x2, "2 shards failed after 1008 ms" |
- Item 4, the other failures of 261215-050913-4b67cb (only the last 40 node-log lines kept, none naming a request):
  1. cluster_process_placement, `PUT /implicit/doc` 504 "shard rpc: timed_out": S1. The implicit index takes the
     defaults ("every shard a root group on 1 node": rf 1), so the write's one forward got half the remaining deadline
     (share(D, 2)) and timed_out is that forward's deadline passing while the new group elected and served on a loaded
     host. With S1 it gets everything left (route rf1_share is this case in process).
  2. cluster_process_schema_record, "writes adding no field ask the root nothing (28 -> 30; asks {'node2': 2};
     drops {})": load, not S1 or U1. A write adding no field makes no replace (U1 is not on its path) and no forward
     share decides whether the shard map asks the root; it asks only on a cache miss. The miss with no whole drop is a
     path forgotten by a keepalive answer naming it: the type race just before changed `s`'s record, and the case's
     1.5 s sleep ("past a keepalive") assumes that answer arrived in time; under load it came during the no-field
     writes, so node2 read `s` again (record + shards: 2 asks). Inferred, not shown: the log tail has no ask. Copy 1
     (fcf76e) passed it. Not a defect: no fix.
  3. cluster_server_reachable, test_cluster_node.cc:1036 (nodes 2 and 3 not marking node 1 unreachable within 3 s):
     load. In-process liveness only, no request path, no deadline; node.cc's keepalive/reachability code is unchanged
     in rounds 90-92 (only route/shards signatures); both nodes missed together (2 of 7 checks), the shape of a host
     stall, and copy 1 passed it.
  4. cluster_process_ready_term: the oracle (item 3 above); its answers were 504 timed_out on forwards to a SIGSTOPped
     leader, the round-90 contract, and its id checks passed.
- Next: the chain below; then the lead's closure check of S1 and U1.

2026-12-15 (91, contributor 91: the third converge decision, tenth re-check T1-T3; the one round it allows).
- One deadline: `cluster::request_budget` (8 s) moves to src/cluster/deadline.h with `cluster::share(deadline, waits)`
  (an equal share of what remains for the waits left in sequence). The view makes it once (`deadline_of(request)` =
  `Request::begins + request_budget`, search_views.cc) and passes it down; `DatabaseHandler::deadline` carries it to
  the schema record read and the search fan-out (every view handler that sets `routed_shard`, search, count).
- T2: route_write's forward takes `share(deadline, max_attempts - tried)` (was inline). New case `dead_hint`: node 4's
  address is a loopback listener that never accepts, so the forward is routed and held pending (never `not_connected`
  at once); node 2 serves 201 within 1.5 s at budget 1 s.
- T1: FanoutOptions is gone; cluster::search/statistics take the deadline. slots_of's reads take a fifth (search) or
  a third (statistics) of it, each attempt's asks `share(deadline, attempts left incl. later rounds)`; ServerMap::shards
  passes the fan-out's share (no fresh `now + request_budget`); fan_out/fan_out_statistics take the handler's.
  ShardMapView::shards has one signature, (index, deadline). Contract past the deadline: the shard is named in
  `_shards.failed` and the rest answers (docs/mechanisms/distributed-search.md, "The request's deadline", and its
  "Failures"). New case cluster_search_`deadline`: node 4 (a.3's first replica) holds every ask to its part's
  deadline (at most 3 s); the search is whole and equal to one node's within 1.5 s at budget 1 s; nodes 4 and 5
  silent: partial within 1.5 s.
- T3: pass_gates reads every path's record by `share(deadline, 2)` (Server::record and ShardMap::stamped take a
  deadline; no per-path 6 s). New case `record_deadline`: a ShardMap with no root leader, three stamped reads by
  `share(t0 + 1 s, 2)`, all unknown within 1.5 s.
- Request-path waits found (grep `now() +`, `seconds(`, option timeouts) and verdicts:
  1. route_write forwards: share each (T2). Fixed.
  2. FanoutOptions::attempt 30 s (search.cc:286/352): removed, share per attempt (T1). Fixed.
  3. ServerMap::shards fresh deadline (search_host.cc:613): takes the fan-out's. Fixed.
  4. pass_gates' record reads (search_views.cc, per path 6 s): share(deadline, 2) (T3). Fixed.
  5. Schema record read (ClusterSchemas::read -> Server::record, 6 s): DatabaseHandler::cluster_deadline(). Fixed
     for every view handler; a handler no request made uses `cluster::unrequested_budget` (30 s).
  6. fan_view's relays, each the whole deadline (search_views.cc:1139): one share per shard left. Fixed.
  7. resolve's root reads and placement (manager.cc): the view's deadline (round 90). wide_search::resolve (a
     search's or count's names, wide_search.cc:117) takes the view's deadline_of(request) too: every name's root reads
     end by it. Fixed (contributor 91b). A script's foreign document read (lua/processor.cc:537, from
     DatabaseHandler::call_script at a write's serving node): Processor::compile(script, deadline) gets the handler's
     cluster_deadline() (the view's deadline, else unrequested_budget), read_foreign_script passes it to the resolve
     and to its own handler. Fixed (91b). The fallback `now + request_budget` (no deadline passed) stays only off
     request paths or for N-b/N-c: schemas_lru.cc:127/185 (a foreign schema's load and save, N-c: kept),
     index_delete.cc:720 (a local delete after its commit, N-b: kept), handler.cc:1148 (a restore's), manager.cc:201
     (the schema move, background), main.cc (command line), index_resolver_lru (.xapiand/indexes: node_local).
  8. expand_paths' root prefix reads (IndexRecords::index_paths -> ShardMap::blocking, was lookup_budget 6 s each):
     index_paths takes a deadline; expand_paths' reads end together by `share(deadline_of(request), 3)`; blocking
     asks until it (lookup_until) and waits `late_answer` (4 s) past it only for a late home loop. Fixed (91b). New
     case cluster_route_paths_deadline (no root leader, deadline 500 ms: nullopt within 1.5 s), mutant t4.
     lookup_budget moves to cluster/deadline.h (`cluster::lookup_budget`, the pool's registration and the node's own
     reads, unchanged 6 s).
  9. route_stream: the whole deadline + 1 s/MiB, one forward (N-e). Kept, documented.
  10. Bulk parts, each `now + request_budget` (search_views.cc:2154): each part is a write arriving from the body,
      which may outlast one budget (N-e). Kept, documented.
  11. index_delete::gone's nudge 5 s and leave 6 s, gates.write behind a delete (N-b): kept, rare paths.
  12. ShardMap::ask's min(2 s, until) per ask: inside the deadline. Kept.
  13. In-place serve at a leader (N-a): bounded by CheckQuorum; named in shard-groups.md.
  Background, own bounds: register_indexes 30 s, departure, joins 10 s, probes, node.cc ping, identity, strata
  drain, the pool's turn waits, schema moves (lookup_budget).
- Docs: shard-groups.md ("One request deadline"), distributed-search.md ("The request's deadline").
- Local: build at 9621e3ff7 (quiet light, targets route/search/shard_map) has no errors; the new cases were
  run locally (quiet light) and pass: dead_hint "201 after 503 ms", record_deadline "3 reads unknown after 402 ms",
  deadline and lookup_deadline as before, cluster_search deadline "answered whole after 259 ms" and "1 shards failed
  after 514 ms".
- Contributor 91b (2026-12-15): merged master (b907c5244); the three remaining reads at Xapiand:42ff25864 (table items
  7 and 8); one file-set question (Blocked on). Local (quiet light): full build at 42ff25864 has no errors; every
  cluster_route_ case and cluster_search_deadline pass (paths_deadline "unknown after 301 ms", dead_hint, record_deadline,
  search deadline as above).
- Mutants (script .scratch/xapiand/cluster-r91/mutate.py, local check local_mutants.sh; branches local, never pushed),
  each from 42ff25864, each FAILs its case locally:
  | Mutant | Branch | Case | Local result |
  |---|---|---|---|
  | t2 forward takes the whole deadline | mutant/xapiand/cluster-r91-t2 Xapiand:05d8ff825 | route dead_hint | FAIL test_route.cc:568-570, "503 after 1000 ms" |
  | t1 fixed 30 s attempt | mutant/xapiand/cluster-r91-t1 Xapiand:ddef55c45 | search deadline | FAIL test_search.cc:732, :740 ("whole after 3001 ms", "failed after 6011 ms") |
  | t3 per-path lookup_budget in stamped | mutant/xapiand/cluster-r91-t3 Xapiand:684b69c21 | route record_deadline | FAIL test_route.cc:616, "after 16530 ms" |
  | t4 blocking ignores the deadline | mutant/xapiand/cluster-r91-t4 Xapiand:46e683158 | route paths_deadline | FAIL test_route.cc:642, "after 5505 ms" |
- Chain at Xapiand:066327d40 (all 261215-, slot xapiand-cluster-r72 after build 041341-ac77c8 unless named): route
  cases 041348-80952c (A2); every cluster test 041350-cf0a7b and copy 2 041351-c28cf1; parity 041353-24b708; new cases
  041355-20f5cc (A2); N29 case 041413-d81655 (slot -n29, own build). Fails-without (A2), each its own slot and build:
  t2 041404-ee93ef (-mutant), t1 041406-dcf2a4 (-mutant-m5), t3 041408-f5dd49 (-mutant-t3), t4 041411-cda775
  (-mutant-t4); each counts only with its FAIL line (table above). Round 90's set again: routing 041448-35dcd9,
  reconcile 041451-6207eb, TSan route x3 041454-2f8ca6 (slot -tsan, own build), crash loop 041456-d86c05, fan-out
  041459-ba1bd0, multishard 041502-6a79b2, schema record 041504-2402e3, test_pool 041507-d819db, root_close x3
  041510-493188, N18 x3 041513-bdb124, placement 041516-d3f03a, admission 041519-c2cf3b, S7 041522-e25d93, m9
  041525-ec9ca3, ASan 041528-b18c61 (slot -asan). Gates: cluster 041416-4875c2, no-walk 041416-293650 (exit 0).
- Next: read the chain; the two `^cluster_` copies must show routing's failover within 10 s, every answer 2xx or 503 +
  Retry-After.

2026-12-15 (90, contributor 90: routing's failover write timed out, job 261214-234904-a96acb; the R8 probe).
- Finding, from the log (only the last 40 node-log lines were kept): node4's two writes after node1's SIGTERM each
  took 30.0 s at the server ("Request took too long! ~30016.0ms", "~30050.1ms", begun 01:37:05 and 01:37:15), and
  doc2 is applied (node2-4 read it back). 30 s is RpcWritePeers' fixed attempt deadline, not starvation: node4's hint
  was node1 (node4 never logs node1 down), the transport holds a call to a node with no connection pending until its
  deadline (consensus host_transport.h `place` -> `pending`, `expire_rpc` -> timed_out, rpc.cc maps it `expired`),
  so the forward waited the whole 30 s, then never_ran sent it to node2, which applied it: a 204 to a client gone at
  10 s. node5's later read took 60.0 s the same way. Round 87's 6 s lookup was not on this path (the record cached).
- The waits on a write at a non-replica node, before this round, none sharing a deadline: pass_gates' record read
  (ShardMap::stamped, cache or lookup_budget 6 s); resolve's shards read (cache or 6 s); the placement on a create
  path (its root reads 6 s each, founds until a 10 s deadline); route_write's forwards, at most 2, each 30 s (stream:
  30 s + 1 s/MiB); the serving node's own resolve and propose (unbounded there, cut by the caller's forward deadline).
  Sum: well past the client's 10 s; one forward alone is 30 s.
- Fix (one request deadline, `cluster::request_budget` 8 s from the request's arrival, `Request::begins`):
  route_write/route_stream, WritePeers::forward/forward_stream take it (RpcWritePeers keeps no attempt); each forward
  takes an equal share of what remains for the attempts left, so a hinted node that never connects leaves the next
  replica its turn; past it the write answers 503 Retry-After (a forward not sent) or 504 unknown outcome (one sent,
  the A2 contract). Server/Node::shards, ShardMap::shards(index, deadline) and place_index(..., deadline) (its three
  root reads and founds) share it through XapiandManager::resolve_index_endpoints; fan_view uses the request's, a
  bulk's parts each their own. Docs: shard-groups.md (the deadline paragraph, the lookup and found deadlines).
- Not threaded, named: pass_gates' record read and ClusterSchemas' read (Server::record -> stamped) keep
  lookup_budget (a cached record answers at once; the root's own election is their wait); the receiving node's own
  in-process serve (a replica that leads) has no deadline; the transport extends a late pending deadline by its
  lateness (late_rule), so a stalled loop stretches any bound.
- Tests (tests/cluster/test_route.cc): `deadline` (budget 1 s: a hinted node with no connection, then node 2 serves
  within 1.5 s; replicas {4} only: 503 Retry-After within 1.5 s; a leader whose serve stalls: 504 unknown, one
  forward, within 1.5 s) and `lookup_deadline` (a ShardMap with a client and no root leader: shards(a, now+500 ms)
  unknown within 1.5 s). Local (quiet light, build at 6c9c47510): every cluster_route_ case and
  cluster_process_routing pass (35.5 s); "no replica connects, 503 after 0 ms" (node 4 is not routed: refused at
  once), "the leader stalls, 504 after 500 ms", "lookup_deadline: unknown after ~500 ms". Mutants (script .scratch/xapiand/cluster-r90/mutate.py in the home): m1 the forward ignores
  the deadline (30 s), m2 the root lookup ignores it (lookup_budget). Branches (local, never pushed):
  mutant/xapiand/cluster-r90-m1 Xapiand:31a4fd3ae, -m2 Xapiand:5d3d98946. Locally: m1 "the leader stalls, 504 after
  30001 ms", FAIL test_route.cc:539; m2 "lookup_deadline: unknown after 5504 ms", FAIL test_route.cc:555.
- R8 probe (jobs 261214-211545-a4ee84, -234902-ac47aa): a stress probe (no --for; "r85 R8 probe ... leadership moves
  under load"), no criterion's evidence. Its failures are load: every failing copy stopped at the probe's cap of 5
  leadership moves (6, 7, 6, 6 moves; "a record/leave refused at node N; the root's leader is node M (a later term),
  which commits"), so rounds_ok stopped at 13-15. One row is not explained by load: a4ee84 batch 1 copy 5's
  test_cluster_node.cc:694 `passed == 2` failed with no unexpected answer printed (695 held, so every answer was a
  pass or the named refusal: passed 1 or 3). The CHECK prints no values; a leave that committed after a "did not
  commit" answer and is asked again (drained, counted passed) would read 3 without breaking the bound. Not the
  routing mechanism: not fixed here; recommend the lead's probe prints `passed` before ruling.
- Chain at Xapiand:2e04d8ae0 (rerun of round 88's set, all 261215-): build 024528-017eb9, routing + async_check
  024529-a9b9a2, reconcile 024530-8b704b, TSan route x3 024530-7b5c95, parity 024531-32c394 and copy 2 024532-bd6420,
  crash loop 024532-fcbef7, fan-out 024533-3ee3b0, multishard 024534-b8b568, schema record + test_index_delete_node
  024534-54cf8f, test_pool 024535-5bdc3f, root_close_in_flight x3 024536-95c9a1, N18 x3 024536-5065ec, R8 probe
  024537-544fff, placement 024537-cf4137, every cluster test 024538-c9c592 and its second copy 024601-bbb412,
  admission 024539-54cfef, S7 024539-8065dc, m9 024540-79c5cf, ASan (round 88's cases) 024541-852b97; the route cases
  (A2) 024559-047acf. Fails-without (A2), each its own build and slot: m1 024606-54cd24 (`deadline`, slot
  xapiand-cluster-mutant; counts with FAIL test_route.cc:539 and "504 after 30001 ms"-like), m2 024609-8cf19d
  (`lookup_deadline`, slot xapiand-cluster-mutant-m5; counts with FAIL test_route.cc:555). Gates: cluster
  024624-b35565, no-walk 024624-421bda.
- Next: read the chain; the two -R "^cluster_" copies must show routing's failover within 10 s with every answer
  503+retry or 2xx.

2026-12-15 (89, contributor 89: N29 only, the ninth re-check's one blocker; N30-N37 go to a follow-up).
- Case `test_a_placement_resolved_across_the_first_token_answers_unknown` (tests/test_index_delete_node.cc, no
  production change; existing seams `Server::root_step` and `park_reader`): a post to `cluster_groups->io(0)` arms the
  thread-local, so the PUT's home-loop `root(nullptr, &placing)` parks after its load; a token create runs until
  `!server.closed()` (open_port is then in Node::unbind, waiting on the home loop); release. Checks: the PUT was
  unanswered while parked, answers within 5 s, 503; the token 200; the node open.
- Mutant M5 (local branch mutant/xapiand/cluster-r89-m5, Xapiand:841d58c1a, never pushed; script
  .scratch/xapiand/cluster-r89/mutate.py): root() counts without `word.load() != w`. The PUT is unanswered past the
  bound (`call`'s 30 s receive timeout ends the writer), so the case FAILs rather than hangs.
- Local (quiet light, build at 05281e543): the case passes, "the PUT answered at once: 503 ... the cluster's node is
  starting or being replaced", token 200. Under M5: "the PUT did not answer within 5 s: 0", `FAIL
  test_a_placement_resolved_across_the_first_token_answers_unknown`.
- N29's confirmation, each its own build and slot, at Xapiand:fad9a844d (the case's code at 05281e543): the case
  261215-000855-fc9005 (slot xapiand-cluster-n29), under ASan 261215-000857-0a457c (slot xapiand-cluster-n29-asan),
  fails-without M5 at Xapiand:841d58c1a 261215-000900-984a53 (slot xapiand-cluster-mutant-m5; counts only with
  `FAIL test_a_placement_resolved_across_the_first_token_answers_unknown` and "did not answer within 5 s" in its log).
  Round 88's chain (Doing 88) still stands for everything else.
- Next: read the three jobs and round 88's chain; then the lead's `campaign accept cluster correctness --confirm N29=...`.

2026-12-14 (88, contributor 88: the second converge decision, the design check's seven items, N24-N28).
- Ruling 2 first, one wrapper where every detached pool task passes (C3): `counted` (pool.cc, the posted path of
  `run_detached`) catches everything, logs it (`L_EXC`, as the inline path) and logs `task::cancelled` apart (debug).
  `PoolReplicas::answer` (manager.cc) catches everything: `internal` with the description (engine::Error's too),
  `task::cancelled` answers `unavailable` (ReplicaCalls' Done now carries `ReplicaResult`: an outcome, or none and its
  failure status, `internal` or `unavailable`). `Host::spawn` keeps its terminate (C4).
- Ruling 1: `root()` reads `word` (one `atomic<uintptr_t>`: the node's address, `own_bit`, `closing_bit`) with one
  acquire load and never dereferences the node. `own` names the node only under the swap's shared hold (`keep`) or to
  a counted placement. `place_index` pre-checks on the request path (unknown answers 503 at once), then resolves on
  the home loop (`options.groups->io(0)`) with `root(nullptr, &placing)`: a closed-node placement counts itself,
  reads the word again (Dekker with open_port), and the count's guard lives in the placement's `done`, so it ends with
  its last continuation (founds' answers, backoff timers). `open_port` sets `closing`, waits for the count (at most
  `Server::placement_bound`, 15 s, past a placement's 10 s deadline), then writes the marker and swaps under the
  exclusive hold; past the bound it restores the closed word and refuses the token 503, before the marker.
- N26: ShardMap's home-loop handlers (lookup_until's post, again's timer, ask's answer, place's post, a found's answer
  and its backoff timer, drop_index's forget) check an alive flag; `Node::unbind` clears it on the home loop before
  the drain rounds, so a late timer or answer is dropped.
- Docs: shard-groups.md "The root view" (the word, the two nodes' grace periods, the gate), shard-rpc.md "Detached
  answers", index-delete.md's root read paragraph. async_allowlist: the count's lock, lock_guard and wait_for rows,
  the swap row widened to exclusive_for_test (it was unclassified at 0e4476988), node.cc's promise row 2 -> 3.
- Class "a detached task or RPC handler lets an exception escape to terminate", every site searched:
  | Site | Before | Now | Test |
  |---|---|---|---|
  | pool.cc `counted` (run_detached posted) | no catch | catch-all, logged | C3 case (a posted task raising engine::Error), mutant M1 |
  | pool.cc `run_detached` inline | catch-all | the same, cancelled apart | (unchanged path) |
  | manager.cc `PoolReplicas::answer` (found, join, leave) | std::exception only | catch-all: internal; cancelled: unavailable | leave (drop_local raises busy), found and join (replica_step raises corrupt), mutant M2 |
  | run_detached callers: ClusterSchemas::run, reconcile, wake_index, met, autocommit_and_rearm | each its own catch | under `counted` too | the C3 case (any posted task) |
  | control_plane.h `Tasks::counted` | catch-all | unchanged (out of the file set) | - |
  | host.h `Host::spawn` | terminate | kept (C4) | - |
  | membership_node.cc:561 dial completion | Refused, std::exception | + catch-all | none: dial_seed reaches no engine code |
  | node.cc writer posts (save_admission, erase_ca_key, save_retired, save_peers, save_removed, groups open) | std::exception | catch-all | none: state files raise std types |
  | node.cc search parts' completion | rethrew a null exception_ptr when neither answer nor error | answers internal "part answered nothing" | none |
  | manager.cc ClusterSchemas::attributes (N28) | std::exception | + engine::Error: nullopt for that index | none |
  | manager.cc signal_loop (N28) | std::exception | + catch-all, logged | none |
  | pool.cc `Detached` (catalog shutdown) | terminate | unchanged: the catalog's, outside the cluster class (C5) | - |
- Class "a reader decides root state or uses the node from something other than the one published word", every
  site: serving() (ask, up, route, route_stream, replace_attributes), Server::shards, record, read, tombstones
  (`own` answers without the node), Records::at_node (keep: the node under the hold), Records::place_index (the
  count), root_asks/port/cache_drops (`running`, liveness, unchanged). Tests: (a) a reader parked by
  `Server::root_step` between the load and the answer across a token create; (b) a closed cluster's create, its
  local found held by `DatabasePool::replica_step`, and a token create meanwhile (the schema move unset so the token
  reaches open_port): the token waits >= 500 ms, then 200, the PUT answered. Mutants M3 (root() decides own from
  `node->closed()`, ASan) and M4 (open_port without the wait: the token does not wait).
- Local (quiet light, build at f9ec62863): the three new cases pass (leave, found and join answered internal; the
  token create 200 with a reader parked across it; the token waited for the held found, then 200, the PUT 503 "The
  root did not answer the shards of index 'fresh'": answered, the closing window reads unknown);
  test_a_root_read_under_the_swap_hold, test_the_leaves_end_at_the_server_stop,
  test_a_delete_after_the_cluster_stop, test_a_leave_the_root_does_not_answer pass; cluster_test_rpc_methods 264
  checks. async_check --strict --owed: 0 unclassified.
- Mutants (local branches, never pushed), from f9ec62863: M1 mutant/xapiand/cluster-r88-m1 (Xapiand:eb6784076,
  `counted` without its catch), M2 -m2 (Xapiand:11d7e11c1, `answer` and `counted` as at 0e4476988), M3 -m3
  (Xapiand:6115bb644, root() decides own from `node->closed()`), M4 -m4 (Xapiand:b6e8402de, open_port without the
  wait). Script: .scratch/xapiand/cluster-r88/mutate.py.
- Round 87's queued chain at 1f76d3ae0: my `campaign job cancel` was refused by the permission classifier; the
  rerun at this head replaces it.
- Chain at Xapiand:11e1943a9 (`campaign job rerun --minutes 60` of round 87's set, gates last), all 261214-: build
  234854-3e438d, routing + async_check 234854-428c39, reconcile 234855-d26e2c, TSan route x3 234855-e12ebd, parity
  234856-0a79b7 and copy 2 234856-75af27, crash loop 234857-168bcc, fan-out 234858-cfe1c2, multishard 234859-82baf4,
  schema record + test_index_delete_node (every case, the three new ones too) 234900-749d34, test_pool 234901-ccaf62,
  root_close_in_flight x3 234901-baad6d, N18 x3 234902-dacaed, R8 probe 234902-ac47aa, placement 234903-f20448, every
  cluster test 234904-a96acb, admission 234904-20632a, S7 234905-0b3bdf, m9 234905-051c22; gates cluster
  234906-ab3115, no-walk 234906-8a618c. ASan (slot xapiand-cluster-asan, own build): the three new cases
  234928-ec4950. Fails-without, each its own build, counts only with a FAIL of its named case: M3 (ASan, slot
  xapiand-cluster-mutant-asan) 234931-64710c test_a_root_read_across_the_first_token_never_reads_the_node; slot
  xapiand-cluster-mutant: M1 234934-f949cd and M2 234937-ba8660 test_a_replica_call_that_fails_answers_internal
  (an abort), M4 234940-ba3064 test_a_placement_in_flight_holds_the_first_token (`waited` false). CI 49491517312.
- Next: read the chain and the mutants; M3 counts only with an AddressSanitizer use-after-free in root().

2026-12-14 (87, contributor 87: round 86's parity job 261214-211540-940d7b failed delete_writers and delete_down).
- Lead's hypothesis (root()'s try-lock fails under writers, contention read as unknown): refuted for these failures.
  libc++'s `try_lock_shared` fails only once a writer has entered; the swap's exclusive hold is taken only by
  `open_port` (the first token, before the joins) and `unreadable` (the stop); no stop line precedes either 503 in the
  node logs (stops at 21:50:59 and 21:52:04, the 503s at ~21:50:29 and 21:50:41). Root causes, from the log and the
  crash reports (~/Library/Logs/DiagnosticReports/xapiand-2026-12-14-215145{,.000}.ips):
  1. engine::Error is deliberately no std::exception. `unanswered()` raises it; `nudge`'s inline self-leave and
     `met`'s detached leave caught `std::exception` only. delete_writers: node2's tombstone committed, its own leave's
     ack read the root unknown, the throw escaped the DELETE (503 "the leave's ack" after the commit), and node1's
     and node2's `met` leaves terminated their processes (both SIGABRT at 21:50:34.85 in a detached coroutine on
     Xapiand:MAIN: `run_then`'s done calls std::terminate): "0 of 26 acked", connection refused.
  2. A root lookup was one ask of the leader membership names, at most 2 s, one redirect. Under the job's load
     (every node logs "this node up -> suspect -> down" at 21:50:20-41: loops stalled; the run took 3-5x round 84's
     times) a stalled or moved leader answered nothing: delete_down's DELETE read unknown at exactly 2.0 s, with
     8 s of its budget left. Not a regression of round 86's code; round 84 passed under lighter load.
- Fixes (Xapiand:0e4476988):
  1. The class "a leave or detached task that catches std::exception only, missing engine::Error": nudge's
     self-leave, met's detached leave, the start's reconcile leaves (index_delete.cc, `failure_text()`), and
     `DatabasePool::wake_index` (a detached task; pin_request raises engine::Error). The DELETE whose tombstone
     committed answers 204; its own leave is logged and finishes at the next start or request.
  2. `ShardMap::lookup` asks again within `lookup_budget` (6 s, each ask at most 2 s, backoff 100 ms doubling to
     1 s) while no leader is known or an ask failed: a read (record, paths, tombstones) always, a write (create, drop,
     attributes) only when the root certainly did not take it (expired, not_connected, not_processed, overloaded,
     not_leader), never after a timeout. No transport (no client) answers unknown at once. shard-groups.md says so.
  3. root() takes no lock on a request's path: `readable` is now the published `Node*` (set at start_node, cleared
     under the swap's exclusive hold), and own/open is that node's `closed()`. Unknown means only that no node's root
     is read here. The keep path (at_node, chores) still waits for the shared hold.
- Every try-lock or timed lock feeding root state, and what it does on contention now:
  | Site | Before | Now |
  |---|---|---|
  | `root()` without keep (serving, shards, record, read, tombstones, replace_attributes, place_index, route, ask, up) | try_lock_shared; failure answered unknown | no lock: reads the published node; contention cannot answer unknown |
  | `root(&keep)` (`at_node`: record_index, read_index, drop_index, index_paths) | waits for the shared hold | the same (chores only; allowlist row 107) |
  | `unreadable()` (quiesce, unbind), `open_port` | exclusive hold, waits | the same; they clear `readable` under it |
  | `ShardMap::lookup`'s ask (2 s deadline) | one ask; its timeout answered unknown | asked again within 6 s as above |
  | `ShardMap::record` etc. `future.wait_for(wait)` (10 s, chores) | timeout answers nullopt | the same (its lookup ends by 6 s) |
  The stop path: `Server::quiesce`/`unbind` take the exclusive hold and clear `readable` (open node at quiesce, the
  closed node's at unbind); a request during it reads the published state, never the lock. `at_node` waits.
  Not fixed, noted: a request-path reader uses the node pointer after root() returns, as before (the try-lock was
  released at return too); `open_port` destroys the closed node under the hold, so a request racing the first token
  create may use it: pre-existing, unchanged.
- Tests: test_index_delete_node `test_a_leave_the_root_does_not_answer_ends_logged` (open cluster of one; the
  "acking" step quiesces the server, so the ack reads unknown: the DELETE answers 204, and `met`'s detached leave
  ends logged, the process alive) and `test_a_root_read_under_the_swap_hold_answers_the_root` (closed cluster of
  one: under `Server::exclusive_for_test`, a test-only seam, read/record/shards answer closed and tombstones empty);
  parity `delete_leader_down` (the root leader killed, a DELETE at once at another node: 204 within 10 s).
- Fails-without: delete_writers and delete_down cannot fail deterministically at 4705e7458 (they failed under load
  only; round 84's code passed them). The deterministic ones, on local mutant branches (never pushed):
  `mutant/xapiand/cluster-r87-tests-at-4705e7458` (Xapiand:28f5d4f79: round 87's tests and the seam at round 86's
  code) must FAIL the two node cases and delete_leader_down; `mutant/xapiand/cluster-r87-contention-unknown`
  (Xapiand:ff75fcb2c: the request path try-locks, contention answers unknown) must FAIL the swap-hold case.
- Chain at Xapiand:1f76d3ae0 (`campaign job rerun --minutes 60` of round 86's set plus the cancelled A6-A14 jobs,
  gates last), all 261214-: build 225319-ac9e24, routing + async_check 225319-e6aa49, reconcile 225320-fd5ccf, TSan
  route x3 225321-4d1905, parity 225321-f9d05a and copy 2 225350-d5f36b, crash loop 225322-ed6a8f, fan-out
  225323-37536b, multishard 225324-3b7346, schema record + test_index_delete_node 225324-cc0612, test_pool
  225325-5d0d8a, root_close_in_flight x3 225326-937c0c, N18 x3 225327-7419a4, R8 probe 225327-f45edb, placement
  225328-3c0544, every cluster test 225402-32499f (90 min), admission 225330-c7f79b, S7 225331-4f4980, m9
  225331-cf96cc; gates cluster 225332-832edf, no-walk 225333-55d053. Fails-without (slot xapiand-cluster-mutant, each
  its own --build): 225417-9c16c2, 225419-bef196, 225421-a89591 (at 28f5d4f79), 225424-c0b99b (at ff75fcb2c); each
  counts only with a FAIL of its named case. CI 49483250805. Locally (quiet light, build at 0e4476988): both node
  cases pass; delete_leader_down 204 in 2.3 s with node1 (the leader) killed.
- Next: read the chain and the four fails-without logs; on a parity miss, the node logs (CLUSTER_PROCESS_KEEP).
- Messages (answered in cluster.history.md, restated for the brief): msg-6 nothing builds against D173 here; msg-7
  consensus pinned at 6f7d92d (history 2628), the lead's current ruling keeps cluster's consensus pin; msg-10 every
  suite job of mine builds in its slot (rerun keeps each spec); msg-11 system pinned at 92a6595 (Xapiand:8f6b55e11);
  msg-12 'Whom a node asks' built (R68); msg-13 option (a) recorded; msg-14 round 53 answered (history 1567, 2492).

2026-12-14 (86, contributor 86: sixth re-check, N20 blocker, N21; lead's ruling: one root accessor, option (a)).
- N20: whether the root can be read is decided in one place, `Server::Impl::root()`, under one hold of the swap:
  open (the open node), own (the closed node: its own root), or unknown. Its inputs are `cluster`, `closed` (the
  identity) and `readable` (new, atomic: set once the node started; cleared under the swap's exclusive hold by
  `unreadable()`: at quiesce for an open node, at unbind for the closed node, and by `open_port` before the swap).
  Without `keep` it try-locks (a request's path, maybe a loop); with `keep` it waits and keeps the hold (chores).
  Deleted: `serving()`'s own derivation (now `root()` open), `at_node`'s and `place_index`'s `cluster->running()`,
  the four reads' `closed.load()` first, and `Node::running()` (no caller left).
- Option (a): the closed node's root stays open until unbind. `Node::quiesce` closes the root only for an open node;
  `Node::unbind` closes a closed node's root first, before the transport drains. `Server::quiesce` clears an open
  node's readability under the hold, then quiesces the node outside it (the control socket is joined first, so no
  token create replaces `cluster`); `Server::unbind` clears the closed node's under the hold (waiting for a chore
  that reads it), then unbinds. In join() that is after the HTTP drain and Stop 3. manager.cc's quiesce comment,
  index-delete.md's states (intro and table) and shard-groups.md "The process stop" say the same.
- Caller table, each row's only source of the root's state is `root()`:
  | Caller | open | own (closed node, until unbind) | unknown |
  |---|---|---|---|
  | `serving()` (ask, up, route, route_stream, replace_attributes) | the node | null: served here | null |
  | `Server::record` / `read` | the node's read | closed | unknown |
  | `Server::shards` | the node's shards | closed | unknown |
  | `Server::tombstones` | the node's list | empty | nullopt |
  | `Records::at_node` (record_index, read_index, drop_index, index_paths) | the node's shard map | the own root's | fallback (nullopt / unknown / false) |
  | `Records::place_index` | places | places at the own root | unknown: "the cluster's node is stopping" once the stop began, else "starting or being replaced" (N21) |
  Not root state: `closed` (identity: the control routes, `Server::closed`, `cluster::open`), `running` (liveness:
  `port`, `root_asks`, `cache_drops`, the control routes' node pointer).
- Test `test_a_closed_cluster_drain_completes_at_its_own_root` (test_index_delete_node, the reviewer's probe): a
  closed cluster of one writes `late` and `keep`, quiesces; GET, :count, :search and the pattern `/k*/:count` answer
  200; PUT /keep/9, the create PUT /fresh/1 and DELETE /late/ each complete (required: option (a)), files and intents
  agree with each answer; the restart reads `late`'s record absent, GET /late/1 404, /keep/9 and /fresh/1 200, no
  intent. `test_the_leaves_end_at_the_server_stop` now checks both halves: after quiesce the reads answer closed,
  tombstones empty, index_paths answered; after unbind unknown, nullopt, unanswered; the reconcile still ends < 3 s.
  N21: the N13 case checks a placement after the open node's stop answers unknown "the cluster's node is stopping".
- Local (quiet light, build at Xapiand:4705e7458, full tree built): test_the_leaves_end_at_the_server_stop,
  test_a_delete_after_the_cluster_stop_touches_nothing (503s, "the cluster's node is stopping") and the new case
  pass: after the quiesce GET/count/search/pattern 200, PUT /keep/9 204, PUT /fresh/1 204, DELETE /late/ 204; after
  the restart GET /late/1 404 "No such database", :count total 0. async_check --strict --owed: 0 unclassified
  (allowlist rows for root(): `shared_lock<std::shared_mutex>` 3, `hold.(try_)lock()` 2; unique_lock swap stays 2).
- Mutants (local only): `mutant/xapiand/cluster-r86-bypass-root` (Xapiand:6c99d0690: at_node decides from the stop's
  request, not root(): N20's shape) and `mutant/xapiand/cluster-r86-n20-at-030fa919d` (Xapiand:0d726d1f3: the new
  test file at the reviewed head).
- Round 85's pending jobs: the build 261214-191341-6f91c7 timed out under load (30 min), so routing + async_check
  -191342-990d94, the R8 probe -191413-e6bf9a and the rest were skipped: they rerun at this head (build at 60 min, the
  lead's msg). Fails-without unknown-as-absent -191417-860d75 passed as required: FAIL of test_index_delete_node,
  cluster_shard_map_read and cluster_search_unanswered. Open-from-port -191424-7f4542 still queued (mutant slot).
  The superseded gate -191352-530c53 (030fa919d) still ran: my cancel was refused by the permission classifier.
- CI 49453413417 (round 85, Xapiand:a8de15007): ASan+UBSan, TSan, E2E green; red: Build + unit `cluster_process_root_close_in_flight`
  Timeout (three rounds, each 60 s with no "root install under way", past ctest's 180 s); TSan unit the same test and
  `cluster_process_removed` Timeout ("node4 joins" and "the root grows to five voters" failed); ASan unit's build "No
  space left on device" on the runner (also in 49424858519: the runner's disk, not the code). root_close_in_flight
  timed out the same way at round 83's CI 49410674271, before round 85's code, and passed at 49424858519: a test
  that cannot fit its rounds in its timeout on CI runners, not a round 85 regression. Locally it passes (23 s, 18 s).
  Fix Xapiand:64b670715 (test only): rounds start within 220 s of a 300 s timeout, and a round with no install
  under way prints who joined and node1's last cluster lines. `removed` under TSan: one CI miss, not reproduced; the
  chain's routing job and CI rerun it. If CI shows the no-flight diagnosis again, the root grows slowly on CI runners:
  root-cause from those lines.
- Superseded (code at a1bbde3e6, before 64b670715): the chain below; rerun at the new head.
- Round 86 chain at Xapiand:a1bbde3e6 (`campaign job rerun --minutes 60` of round 85's set, gates last), all 261214-:
  build 205121-bcc08f, routing + async_check (N19, departure_voters) 205122-68e2ea, reconcile/restore/mlt 205122-bc46d7,
  TSan route x3 205123-94717e, parity 205124-5afef4, crash loop 205124-b1daf1, fan-out 205125-c8857d, multishard
  205125-f5915c, schema record + test_index_delete_node (the N20 case) 205126-74075c, test_pool 205127-93f84d,
  root_close_in_flight x3 205127-45e3f4, N18 late write x3 205128-53c3fd (A15), R8 probe 205129-177207; gates cluster
  205129-4a3087, no-walk 205130-4e98bc. Fails-without (A2, slot mutant, after -191424-7f4542): bypass-root
  205139-ad1c79, n20-at-030fa919d 205147-509cdb; each counts only with "FAIL test_a_closed_cluster_drain_completes_at_its_own_root".
- Round 86 chain at Xapiand:a6a28c525 (the same set, `--minutes 60`, gates last), all 261214-: build 211538-415f72,
  routing + async_check (N19, departure_voters) 211538-68d4ce, reconcile/restore/mlt 211539-565ec6, TSan route x3
  211539-dc62b5, parity 211540-940d7b, crash loop 211541-75a211, fan-out 211541-1f197d, multishard 211542-b8cc9d,
  schema record + test_index_delete_node (the N20 case) 211542-5ab5d5, test_pool 211543-fa7c9d, root_close_in_flight
  x3 211543-b3a6d1, N18 late write x3 211544-252955 (A15), R8 probe 211545-a4ee84; gates cluster 211545-676593,
  no-walk 211546-824891. Fails-without as above (mutant commits, unchanged): 205139-ad1c79, 205147-509cdb.
- Next, precisely:
  1. Read the chain and both fails-without logs (the FAIL line of the N20 case); open-from-port -191424-7f4542 too.
  2. Read the R8 probe: each move line followed by "which commits", every copy exit 0.
  3. Read CI run 49469593939 (at Xapiand:46072e8dd, pushed; 49466399166 at 2c1ac8e7a is superseded by it): root_close_in_flight's
     no-flight lines if it misses again; N15's test (Doing 84 Next 2) is still open.

2026-12-14 (85, contributor 85: fifth re-check, N18 N16 N19 R8 blockers, N17).
- Lead's ruling: "closed" is an identity, never a liveness. `Server::Impl::closed` (atomic) is set at construction
  (node 1 with no `open` marker) and cleared only by the first token's `open_port`, under the swap's hold. It is read
  lock-free: a closed cluster of one answers closed before, during and after its stop. `Server::closed()` exposes it.
  `serving()` answers the open node (try-lock, running, not the closed node) or null; `running_node` is deleted.
- N18: `record`/`read`/`shards`/`tombstones` answer closed from the identity first; a quiesced closed node stays its own
  root, so a write admitted before the stop reads its schema from the shards' metadata again. Test: test_node's
  `test_a_write_waiting_for_its_turn_is_let_finish_while_the_budget_has_time` (failed 3/3 at Xapiand:b159c2c03 in
  261214-180900-aa898c: the fails-without); value checks after a closed node's stop in test_index_delete_node's
  `test_the_leaves_end_at_the_server_stop` (closed(), !open, record/read/shards closed, tombstones empty).
- N17: `cluster::open` is `!server.closed()` (was `port() != 0`, 0 once quiesced). Test: the N13 case
  `test_a_delete_after_the_cluster_stop_touches_nothing` now also checks `!closed()`, `cluster::open` and GET /late/1,
  /late/:count, /late/:search each 503 after the open node's stop (200 local before: the reviewer's probe_quiesced).
- N16: `ShardMapView::shards` answers `IndexShards{outcome, shards}`: present, absent (no record or a tombstone),
  unknown, closed. `ShardMap::shards` tells absent from unknown (read_of, the cache as before); Node/Server pass it on.
  Callers: the resolve (`recorded_shards`, manager.cc) answers unknown with 503 ("The root did not answer the shards
  of index X"), never local settings; `slots_of` makes an unknown (or closed) index one failed slot naming it ("the
  root did not answer the index's shards"), so `_shards.failed` names it and the statistics round fails it.
  Tests: `cluster_search_unanswered` (StaticShardMap::set_unknown: b unknown beside a: total a+1, successful a, failed
  names b, count equals a's alone; b alone: 1 total, 0 successful; statistics fails it); `cluster_shard_map_read`
  (ShardMap with no root and no leader: shards unknown; dropped: absent); the N17 HTTP case (the resolve's 503).
  Mutant `mutant/xapiand/cluster-r85-unknown-as-absent` (local only). docs/mechanisms/index-delete.md's "shards only
  routes" is corrected: the states table has a `shards` column.
- N19: `Server::unbind` takes no lock: it quiesces first (idempotent), and the swap's exclusive hold is quiesce's
  alone (after it the control socket is joined, so no token create replaces `cluster`). The allowlist is unchanged:
  `unique_lock hold((i.)?swap)` has 2 hits (open_port, quiesce). `async_check.sh --strict --owed` passes locally.
- Sweep (the same class: a control-socket route inferred "closed" from `!running`): `Impl::route` now answers 503
  "the cluster's node does not run" for an open cluster with no running node, and reads `closed` for the token
  create's grow, the token list and revoke, leave and remove. Before, after a failed `open_port` (marker written, no
  node) a token create took the grow path over a null node.
- R8 (departure_voters, 261214-155936-91e9da): root cause, the test pins the root leader it found at the start.
  Under load (ctest -j2 beside cluster_process_three, elections at 250-500 ms) a root election moves the leadership;
  the old leader then answers "the root did not commit it" for every record and leave, and "no node N" for the adds
  that never committed: the signature of every round from 2 on. The root does not stop committing; the test stops
  asking its leader. Fix (test only): the test follows the leader; a commit refused at it finds the leader again,
  which must commit a fresh fake (a root that commits nothing in 20 s fails), then reads the fakes still active there
  and leaves the extra ones; that round does not count; at most 5 moves. Probe under load: see Evidence below.
  Local, 8 concurrent copies at once (quiet light, build at Xapiand:cd5fa8989): 8 of 8 pass, 4 moves in 2 copies:
  "round 18: a leave refused at node 1; the root's leader is node 3, which commits" (the old test's exact failure:
  pinned at node 1 it never commits again); "round 15: ... node 1, again (a later term), which commits". The job
  probe reruns it x3 batches at the head.
- Round 85 chain at Xapiand:030fa919d (`campaign job rerun` of round 84's set, gates last), all 261214-: build
  191341-6f91c7, routing + async_check (departure_voters in it) 191342-990d94, index_delete_node (N13, N17, N18 value
  checks) + restore_stream + mlt 191343-91ddb7, TSan route 191344-1f703e, parity 191345-b4d9a9, crash loop
  191346-0b3a7a, fan-out (cluster_search_unanswered in it) 191347-d0c5ac, multishard 191348-2d2166, schema record
  191349-9236ea, test_pool 191350-93bd41, root_close_in_flight x3 191351-98f309; gates cluster 191352-530c53, no-walk
  191353-88d4d9. New: N18 late write x3 191411-354721 (A15); R8 probe 191413-e6bf9a (8 copies x3 batches, prints
  each leadership move). Fails-without (A3, slot mutant): unknown-as-absent 191417-860d75, open-from-port
  191424-7f4542 (after it). CI: run 49453413417 at Xapiand:a8de15007 (pushed; this journal commit is local: a
  push would cancel that run).
- Next, precisely:
  1. Read the chain; the fails-without jobs count only with a FAIL of the named cases in the log (unknown-as-absent:
     cluster_search_unanswered, cluster_shard_map_read and the N13/N17 case; open-from-port: the `cluster::open`
     check). Read the R8 probe: a move line followed by "which commits" and every copy exit 0.
  2. Read CI (run id below); the TSan unit row's test_node late write must pass.
  3. N15's test (Doing 84 Next 2) is still open.
- Caller table (every reader of the root's state, every running/serving check), on present / absent / unknown /
  closed; "liveness" marks a value no state is derived from:
  | Caller | present | absent | unknown | closed |
  |---|---|---|---|---|
  | `Impl::closed` (identity) | - | - | - | set at construction, cleared by `open_port` only |
  | `Impl::serving` | open node | open node | null (no open node: try-lock lost, not running) | null |
  | `Server::record` / `read` | the record | absent | unknown | closed |
  | `Server::shards` | shards | absent (a tombstone too) | unknown | closed |
  | `Server::tombstones` | list | list | nullopt | empty |
  | `Server::replace_attributes` | applied/conflict | conflict/unknown | unknown | unknown (no schema there) |
  | `Server::ask` / `up` | via node | via node | not_connected / true | not_connected / true |
  | `Server::route`/`route_stream` | routed | routed | served here: only requests resolved before the stop reach it (after it, the resolve's 503); a non-leader's group refuses | served here |
  | `Records::at_node` (record_index, read_index, drop_index, index_paths) | reads through whichever node runs, closed or open | | no node: unknown/nullopt/false (a stopped closed node's root group is closed: a real no-answer) | the local root |
  | `Records::place_index` | places | places | unknown (503) | places at the local root |
  | control `route` (tokens, leave, remove) | at the leader | | open with no node: 503 (was: taken as closed) | grow / empty list / no token / 409 / 404 |
  | `port`, `root_asks`, `cache_drops` | liveness (metrics, tests) | | 0 | 0 |
  | `cluster::open` -> `fan_out_server` | identity: fans out | | fans out: the resolve 503s first | no fan-out |
  | `make_node` on_members, `start_node` | `Node::closed()`: the node's option, identity | | | |
  | `index_delete::run` | tombstone | 404 | 503 before any step | own delete by path (also after the stop) |
  | `leave` / `gone` / `reconcile` | as Doing 84 | | 503 / false / retries until the stop | false / false / none |
  | `pass_gates` | tombstone check | none | a write 503, a read goes on | none |
  | `ClusterSchemas::read` / `replace` | schema / replace | unknown | unknown | metadata (also after the stop: N18) / unknown |
  | `move_schemas` (stamped) | moves | throws | throws | - (the closed node reads its own root) |
  | `resolve_index_endpoints_impl` (both reads) | the record's shards | local settings (a create places) | 503 | local settings |
  | `slots_of` (ServerMap) | slots | none | one failed slot naming the index | one failed slot (no fan-out runs there) |
  | `get_term_statistics` | sums | | a failed slot: 503 | local |
  | pool open / found / registration (`read_index`, `record_index`) | founds | refuses / `record` | 503 / FoundAnswer::unknown / retried | the local root |
  | wide_search, schemas_lru load/save, index_resolver_lru, handler batch creates, search_views | through the resolve | | 503 | local |
  | `join()` | quiesce, then unbind after Stop 3 | | | |

2026-12-14 (84, contributor 84: fourth re-check, N13 blocker, N15, N14).
- N13 (lead's ruling: fix the model). `Server::read` answered nullopt for three states (closed cluster of one, no
  running node, the swap lock held) and `run` took each for "own root". Now every root read through the server
  answers a `membership::RootRead` in one of four states: present, absent, unknown (no leader, no answer, a corrupt
  record, or no running node: starting, being replaced, stopped), closed (this node is its own root, a cluster of
  one with its port closed, named by `running_node`, never inferred). `ShardMap::stamped` answers a RootRead too
  (absent told from unknown; the cache answers present at root index 0); `RootRead::stamp()` replaces
  `Stamped::stamp()` and index_delete's `stamp_of`. `Server::replace_attributes` answers unknown, not nullopt; the
  unused `Server::drop_record` is deleted. Xapiand:1e5cdb702.
- The sweep, each caller on present / absent / unknown / closed:
  1. `index_delete::run` (coordinator or relayed): tombstone at the stamp, or a relayed leave / 404, nothing
     touched / 503 before any step (no gate, drop or intent; was the own-root drop: N13) / the own delete by path.
  2. `leave` (relayed DELETE, `met`, `reconcile`, the coordinator's own nudge): drops if named, acks / false /
     503 / false (a closed cluster holds no tombstone). Was: nullopt 503, safe.
  3. `index_delete::gone` (a write meeting a tombstone): true unless tombstoned / true / false (503 "being
     deleted") / false. Was: nullopt false, safe.
  4. `pass_gates` via `Server::record`: the tombstone check / no tombstone / a write 503 ("the write waits for
     it"), a read goes on (touches nothing) / no tombstone. Was: nullopt and unknown both "no tombstone", so a write
     could land in a tombstoned index while the root did not answer.
  5. `ClusterSchemas::read` via `record`: the record's schema / unknown / unknown / the shards' metadata. Was:
     nullopt read the metadata unless `served_` or grown (an inference: an open node that never served and then
     stopped read the metadata); `served_` is deleted.
  6. `replace_attributes` (run's commit, leave's ack, `ClusterSchemas::replace`): unknown refuses (503 / Replaced
     unknown), as `!answer` did.
  7. `move_schemas` via `stamped`: anything but present throws, as before.
  Unchanged, one meaning each: `tombstones` (closed: none; nullopt: unknown, reconcile retries). `shards` answers
  empty for absent, unknown and closed alike: it only routes [WRONG, N16: the resolve and the fan-out took its
  unknown for absent; corrected in Doing 85]; the pool's open of a shard reads
  `IndexRecords::read_index`, whose unknown refuses (503). `route`/`route_stream` nullopt = served here (also with
  no node): not a root read; a write served at a non-leader is refused by its group.
- Test `test_a_delete_after_the_cluster_stop_touches_nothing` (test_index_delete_node, the reviewer's probe as a
  test): child 1, open node, write 3 docs, `cluster_server->stop()`, DELETE answers 503, shard files stay, no intent;
  child 2 restarts on the data: GET /late/1 200 within 20 s, :count total 3, no intent. Locally passes (503 "The
  root did not answer the delete: nothing is deleted"). Fails without: mutant `mutant/xapiand/cluster-r84-unavailable-as-own`
  (Xapiand:082b876e6: no running node answers closed) and the test at the reviewed head
  `mutant/xapiand/cluster-r84-n13-at-eb0db8bbe` (Xapiand:8ed14ff5b, eb0db8bbe + the test file). Both local only.
  Value tests per transition: run unknown (this test), absent (N9's test), present (parity delete rows), closed
  (test_index_delete_node's cluster-of-one cases and test_a_delete_killed_at_each_step); stamped absent:
  `cluster_shard_map_attributes` checks `stamped("missing")` is absent.
- N15: `Node::stop` splits into `quiesce()` (membership, seeds, the root's close; `running_` false) and `unbind()`
  (transport drain, groups unbind, parts go); `Server::stop` runs both, `Server::quiesce`/`unbind` the halves.
  `join()` quiesces before the HTTP drain and unbinds after Stop 3 (skipped when abandoned: _Exit follows). The swap
  and the tests keep the whole stop. docs/mechanisms/shard-groups.md "The process stop". No deterministic test of a
  shard install flight at stop this round (Next 2). Stall: before the close-order fix 1 in 20 (e50142); at it
  1 in 24 then 0 in 160; at Xapiand:2674cb3b4 0 in 80 (143427-9a034d) and learner stops 0 in 30, 1.2-1.3 s
  (143431-0700ce) (lead, msg in round). N15 is not claimed as the stall's cause; the x80 probe reruns at this head.
- N14: groups.cc reader comment fixed.
- Parity harness diagnostics (Doing 83 Next 3) committed: Xapiand:9e854c3b4.
- Rounds 84 and earlier: .campaign/xapiand/journal/cluster.history.md.

## Next

- Round 98k evidence: queued at Xapiand:63b37b04e (ids in Evidence, round 98k); `campaign wait --quest cluster`, then the lead's closure review. Pushed once with this journal.
- Round 98k evidence (the lead queues it; nothing queued by the contributor). Code: Xapiand:838176f9a changes the
  test binaries xapiand_cluster_test_node, _server, _rpc, _rpc_methods, _route (hosts.h, rpc_pair.h) and adds
  tests/cluster/load_loop.sh; src/ is unchanged. Rerun, after a build (rerun of 261216-050615-7964c2, same slot):
  1. Failed in 98j: 261216-050616-5cccf4 (every cluster test; leader_none :342).
  2. Every 98j test-only row (Evidence, round 98j): process 051308-f279c4, parity 051311-446b39, 051313-acda04,
     051316-353af2, 051320-8b671c, 051323-61ad87..051347-5315de, single x5 under load 4ef4e1, stored_closed x20
     d86b98, single x10 e44447, root_close x20 cce625; TSan route dc6c6d, TSan rpc f9ab66, root_close TSan 6e83cc;
     051426-aae75c, 051426-5aef8b, 051427-24c5ac, 051427-6e0030, 051428-95ab4e (+ slot build c3124f),
     051429-59aa37, 051430-83db92, 051430-c5a159.
  3. Gates: `campaign verify cluster` (replaces c2dfa5, ced287).
  4. New row (--for A2), the load loop: `sh -c 'cmake --build build-ninja --target xapiand_cluster_test_node
     xapiand_cluster_test_server && tests/cluster/load_loop.sh build-ninja/bin 10 4'` (light, --minutes 45).
  Stand (binaries unchanged): mutant 9d5a5f (never rerun a passed mutant), T6 mutant 042919-fbdce1, fuzz
  rpc_methods e3026b (fuzz_rpc_methods.cc does not include hosts.h), C1 measurements (12c793, b1b385, 47bf8d,
  3f609e, f29636, 93a0a5, a851b8, 3937c5) and m9 924b27 (xapiand binary), no-walk cc4358 — unless the tool
  marks them "other code", then rerun them as they are.
- Superseded line:
- Round 98j evidence: queued at Xapiand:1f4b0dee8 (ids in Evidence, round 98j); `campaign wait --quest cluster`, then the lead's closure review. Superseded line:
- Round 98j evidence (the lead queues it; nothing queued by the contributor). Code: Xapiand:acad79f62 (test_cluster_node.cc,
  the xapiand_cluster_test_server binary: its operator-new family is replaced, so every case of it reruns) and
  Xapiand:fc12604ec (test_cluster_process.py, test_single only). Red 1 has no code yet: its async_check rows wait for
  the lead's ruling; 032046-479e51 and 032149-0f9134 rerun after it (with (a), the two rows are the whole change).
  Rerun, all 261216-, after a build (rerun of 031955-8a9089) in the slot:
  1. Failed in 98i: 032058-2be049 (every cluster test), 032046-479e51 and 032149-0f9134 (after red 1's ruling).
  2. Passed, but their test binary changed: 032052-2e60af (server/shard_map/node/rpc), 032144-d2bc95 (root_id),
     032200-934bf3 (first_token), 032627-248175 (cluster_server_root x10).
  3. Passed, running test_single: 032133-4cf94b, 032139-114f6d.
  4. Still pending at 98i's head and running the server binary, if the tool marks them "other code": 032229-5a935c,
     032237-0645cf, 032243-40f9cf, 032305-13c8b4 (includes stored_closed), 032310-bbab0f, 032534-add5bd, 032536-2f090e.
  Every other 98i job stands (its code is unchanged by 98j). New rows (--for A2):
  5. `ctest --test-dir build-ninja -R "^cluster_server_stored_closed$" --repeat until-fail:10 --output-on-failure`.
  6. Fails-without (--commit) at mutant Xapiand:a6fb9d0db (local branch mutant/xapiand/cluster-r98j-stored, keep
     reserves x4): `build-ninja/bin/xapiand_cluster_test_server stored_closed` (72.4 B, FAIL :1047 locally, 3 of 3).
  7. single 4 in parallel x5 under load: `sh -c 'cd build-ninja && for r in 1 2 3 4 5; do for p in 1 2 3 4; do
     (mkdir -p s$p && cd s$p && CLUSTER_TEST_SERVER=../bin/xapiand_cluster_test_server python3 ../../tests/cluster/
     test_cluster_process.py ../bin/xapiand single > out.$r 2>&1 || echo FAIL >> ../fails.txt) & done; wait; done;
     ! test -s fails.txt'`. No mutant (a bound).
  The T6 mutant 261216-042919-fbdce1 is the lead's. Pushed at Xapiand:dd2c39867: CI 49801539503 (its async_check step stays red until red 1's ruling).
- Round 98i evidence: queued at Xapiand:6817582ca (ids in Evidence, round 98i); `campaign wait --quest cluster`, then the lead's closure review.
- Round 98i evidence (the lead queues it; nothing queued by the contributor). Code Xapiand:0f21909e4 changes
  pool.cc/h and membership_node.cc/h: every round-98h job reruns at the 98i head, after a fresh build in its slot.
  Build 003045-e6902e, then: 003535-a351d8, 003425-8dea2d, 003522-2cffc8, 003525-1a180c, 003527-4ab9bb,
  003530-e29e46, 003429-2aeb13, 003549-3e7f66, 003553-2b7bb0, 003532-fdcf0a, 003352-0b9e21, 003401-23cc53,
  003413-9c92c6, 003422-5f6aa1, 003621-18e5d0, 003456-447e41, 003459-4badc7, 003427-2e9fd4, 003542-e244d9,
  003545-c22352, 003432-ced02f, 003434-187728, 003436-829f0b, 003439-8f4e15, 003537-abce39, 003441-95823f,
  003443-f2921a, 003446-d374df, 003448-9c2549, 003451-aa4b7d, 003453-ca2ef2, 003502-faaf3d, 003557-9ce9a9,
  003504-f14549, 003507-183c2a, 003509-1626c3, 003512-0df793, 003514-606711, 003517-d5d968, 003520-eb2c80,
  strict C1 003601-4e0230, 003606-c9cd9b, 003611-ee0120, 003616-83cca3; gates 003745-031cf0 and 003746-0d29a2 last
  (all 261216-). T6 mutant 261215-214952-98fbd9 and the older fails-without jobs stand (their reverted code is
  unchanged by 98i).
- 98i's own rows (--for A2):
  1. `ctest -R "^test_index_delete_(node|http)$" --repeat until-fail:20` (the founder fix and the race it closes).
  2. Fails-without, at mutant Xapiand:d3f13366e: `bin/xapiand_test_index_delete_node test_two_founders` (deterministic:
     both PUTs 500).
  3. reachable x60 under load: `for r in $(seq 15); do for p in 1 2 3 4; do (mkdir -p w$p && cd w$p &&
     ../bin/xapiand_cluster_test_server reachable) & done; wait; done` (any FAIL fails the job), at the head; the same
     at mutant Xapiand:b71567191 as fails-without (11 of 60 failed locally there, traced).
  4. The ASan + UBSan unit job of the push's CI covers test_index_delete_http under ASan.
- Round 98h evidence (a contributor; nothing queued yet). Rerun at the 98h head every 98g job of the old State
  list: build 184049-1f2adb, then 184331-e7df2c, 184334-47a768, 184338-c11d18, 184341-f23a33, 184345-6a1199,
  184349-f8c389, 184354-5f27b9, 184358-67c85e, 184402-1f8354, 184406-89e7fe, 184410-77710a, 184415-1ecff2,
  184421-e2030c, 184426-e23521, 184430-0bd21b, 184434-a6cb1a, 184439-7fcc34, 184443-94e188, 184447-b6ac69,
  184452-1544ce, 184456-b05318, 184500-c42a5b, 184505-ec375c, 184510-d5691d, 184515-4ded01, 184520-217257,
  184525-7a5dde, 184529-d94e72, 184533-ba0c93, 184538-a3bbd2, 184542-222d5d, 184547-a55837, 184604-510acd,
  184613-2e481a, 184620-97d9f1, 184626-36af22, 184631-d41125, 184639-69c1c9, 184657-718797, 184703-905154,
  184708-01c069, 184714-1d935b, 184719-8aa64d, 184723-bc46e5 (T6, --minutes 120), 225042-b3c760, 214952-98fbd9
  (T6 mutant), gates 184730-91bae3 and 184731-f9cf3e last (all 261215-). Fails-without jobs stand (their reverted
  code is unchanged).
- 98h's own rows: A6 `ctest --test-dir build-ninja -R "^cluster_node_retired$" --repeat until-fail:100` (the fix);
  67c85e's rerun above runs every node case once. No mutant: a bound change, not a code fix.
- Round 98f: results of its jobs (Evidence, round 98f) and CI at Xapiand:22dd15ad8 (the lead checks it); then the
  lead's closure review.
- Round 98e: results of the jobs in Evidence (`campaign wait --quest cluster`); then the lead's closure review. Push of
  Xapiand:b4b1b4fab (journal-only) once CI 49660331595 ends.

## Dependencies at 2026-11-30

| Contract | State | What it gates here |
|---|---|---|
| `consensus:rpc-lane` | landed; at strata's consensus pin 6e1122cc, which this build uses | everything over the RPC |
| `consensus` node admission, `Seeds` | landed (`node-admission`, `multicast-seeds`); at consensus:6e1122cc | `membership`, multicast (A4) |
| `consensus` join v2, recover gate | landed (consensus:deb12f7b, newer than strata's pin) | joins after the root's recovery (A4); waits on strata's next consensus pin |
| `strata:group`, `strata:group-install` | landed (`group-core`, `group-heal`) | groups on `rf` nodes (A1, A2, A6) |
| `strata:placement-records`, `placement-repair` | landed (`placement`) | the shard map, patterns, drain, replicas |
| `xapiand:command` | landed (`journal-replaces-wal`, Xapiand:9c3ee442a) | what a forwarded write proposes at the leader |
| `prospect:supplied-stats` | landed | `search` (A3, met) |
| master's 7c rows | `master-rows-after-jrw` active | this quest lands after it |

## Blocked on

- (98j) The founder lock (93af71c6c) and async_check. Held across the founding's I/O, only on WorkPool workers, never
  on a reactor or across an await (Doing, 98j). The async gate cannot hold the open's found: strata's catalog calls
  resolve synchronously in its open chore. Options: (a) keep the striped std::mutex with two rows of its own
  (pool.cc `placing_mtx_` 1, pool.h `placing_mtx_` 1): "a path's founders one at a time: held across one founding's
  I/O, only on WorkPool workers (the open's found in the catalog's open chore; found_replica's and join_replica's
  query chores), never on a reactor thread nor across an await; a waiter blocks one worker for at most one founding";
  (b) an IndexGates-shaped async gate for found_replica and join_replica, plus a creating pin taking it before the
  catalog's open: every create-capable pin pays a map op, and a resolve that would found still cannot wait, so (b)
  needs (c); (c) strata's catalog gains an async resolve (another repo's change). Recommendation: (a); the rule's
  "short map op" premise was a reactor path, which this is not. The lead's call: (a) is the row the brief forbade.
- (98j) A document DELETE on a missing index creates it (DB_CREATE_OR_OPEN, as on master) and here founds every
  shard, to answer 404. User-visible; recommendation: open it DB_OPEN, as a read does (search_views.cc:933), so a
  delete of a missing index answers 404 and creates nothing. Not changed (the lead's call; fc12604ec only waits).

- (98g) traceback's SIGUSR2 handler unwinds with glibc `backtrace()` on x86_64 Linux, which is not async-signal-safe.
  Under TSan it wedged startup (round 98g; gated off there). Options: (a) keep the TSan gate, which loses nothing
  because the snapshot never settles under TSan; (b) after release, traceback walks frame records on x86_64 too
  (needs frame pointers in the build), and the gate goes; (c) drop the startup snapshot in every build (the SIGINFO
  dump then prints every thread, a visible change). Recommendation: (a) now, (b) as a traceback finding for its
  owner. The lead's call: whether 98g joins the frozen batch (it changes code, so A1's process rows rerun).

- (98e, closed in 98f: root_close_in_flight fixed in the test; ASan's disk is the runner's; C1's harness fixed by
  Xapiand:748e70915) CI 49660331595 at Xapiand:112067308 (code Xapiand:5aeb47510) is red in three jobs; the code did not change since. 1. Build + unit + smoke and
  Unit tests under TSan: the same test, `cluster_process_root_close_in_flight` (Failed 282 s and 283 s): "root_close_in_flight: attempt 2: no
  install under way in 60 s; joined ['2', '3']" then "no round left in the budget after 3 rounds", "FAIL: node1 stopped with a root install in
  flight (one of 12 rounds)"; node 2 went up -> suspect -> down at 23:09:36 (a test that passed locally in 29ec49 and a84081, so the CI runner's
  speed or the setup of a round, not the stop). 2. Unit tests under ASan + UBSan: "No space left on device" while linking
  xapiand_cluster_test_search and xapiand_cluster_test_parity_parts: the runner's disk, not the code. Options: (a) the lead reruns the two jobs
  and takes the root_close_in_flight result from the rerun; (b) a contributor makes the test's install-in-flight setup wait for the install
  rather than a fixed 60 s (a test change, so a new round). Recommendation: (a) once, then (b) if it recurs.
- (98e) C1 at `strict` (19a782, 66d648 failed; ae4455, 3df602 will): `harness/cluster/found_bench.cc:85` does not compile at the head:
  "too few arguments to function call, expected at least 3, have 2" at `pool.pin(Endpoint(path), CREATE)`; pin now takes a
  `cluster::WaitBound`. A harness fix (a bound argument, `cluster::unrequested` off request paths) in the quest's file set, hence a code
  commit and a new round; A15's measurement cannot pass at this head without it. Options: (a) a one-line harness fix, then the four C1 jobs
  rerun at `strict`; (b) accept the old exclusive rows (261207-224223-12ff0c and the three after it) at the code they ran on. Recommendation: (a).
- (98e) A7's fails-without 525a9d (T6 mutant, Xapiand:491dac9e0) ended at its 15-minute deadline, not as a failed test; rerun at 45 minutes
  as 152445-31c81a. If it times out again, A7 has no valid mutant (the lead's).

- (97, closed in 98e) Converge: the refusal no longer applies; m5, m7, m8 and the gates are queued (Evidence, round 98e).
- (96, closed in 97: green in CI 49646885605's Unit TSan; its red was a test race, fixed) C2, cluster_process_three under Unit TSan (CI 49622025950): not root-caused. used1 stopped between
  make_servers and set_ready_impl (no "Ready to Rock", no "cannot take a snapshot" line): candidates
  `traceback::callstacks_snapshot()` (the traceback library: SIGUSR2 to every thread, which TSan defers) or
  Metrics; its stop then waits in `drain_control` for that control task to the stop's deadline. The hung() dump has
  thread states only. Options: (a) CI at this round shows whether it recurs (it passed in Build + unit, 25 s);
  (b) a contributor adds stacks to hung() (gdb under sudo on the CI runner) and roots it, in the traceback library
  if there. Recommendation: (a), then (b) on a recurrence. The 95b item below is G1, now request-deadline's (D211).
- (95b) A DELETE during another DELETE of the same index waits until the first ends (local probe: 503 after 19 s
  with the first's drop held 20 s), past its 8 s deadline: a wait outside D208's pin, on the delete's own gate or
  intent (not located; budget). Options: (a) a contributor locates it and bounds it by the DELETE's bound, with its
  test (the probe above: the second DELETE answers 503 < 12 s); (b) accept: a DELETE waits for a DELETE in flight.
  Recommendation: (a), the same class.

- (93) File set: resolved, the files are lent. (93) `resolve_index_endpoints` with no bound: resolved,
  request-deadline A6 covers it.

- (round 82) strata's group close waits on any Sending install flight (`Busy` -> `release_since`), with no token:
  a learner that is dead holds a node's stop up to snapshot_timeout (60 s) per fresh close checkpoint. Options:
  1. strata: a closing group's checkpoint answers `Busy` at once (the close goes on; the log stands, the reopen
     replays it). Recommended: a stop never waits on a peer.
  2. strata: close(mode, token) observing the host's stop token.
  3. cluster: a shorter root snapshot_timeout (a timeout, not a mechanism; rejected).
  Needs a strata change and pin move: the lead's (the quest stays on its consensus pin).

Nothing open. (75) was ruled (a) by the lead and built at Xapiand:5cf8889c2 (msg-16, Doing 76). The entries below
are answered or closed, kept for the record.

- Answered 2026-12-09 (lead, Xapiand:1a116d6f9): option (a). Built at Xapiand:d1777da55 (Doing 74).
- Was: round 73 (contributor 73), the lead's commit row (ruling Xapiand:ba27f14dd): `commit_group` cannot run in the
  catalog's commit hook. The catalog calls the hook inside `chore_scope{s.index->lease()}` (strata
  catalog_transitions.hh: the bound close, shutdown, replace), and commit_group's checkpoint applies and commits on
  the group's chore, which takes that lease (`lease_scope`). strata's docs/mechanisms/group-catalog.md, "The hooks":
  "A commit hook that sync-waits on group.checkpoint() therefore waits on itself, on any lane" (Xapiand's
  journal-durability.md step 6 says the same, D169). The strata API gap: no ordered commit callable under the write
  lease. The group's `commit_at` (journal flush, then the strata commit) is private and exists only on Detent's
  strata quest/detent/strata-close-flush-both-devices (group.hh:1308), not at our pin strata:85c64fba, where no
  checkpoint flushes the journal's device either: until it lands, no journal flush exists to count. Options:
  (a) Xapiand only: with the group open, the hook raises no P_H. It posts the ordered commit (the autocommit ->
      commit_group) and returns. The bound close is refused for this pass (close_ready is false while uncommitted)
      and closes on a later pass once commit_group ran. Shutdown and replace leave the commit to close_payload's
      group close, whose checkpoint covers the commit index. A freed volume stays owed until that checkpoint, so
      test 3087 keeps its property for both kinds. Proof: the hook leaves the index's `manifest().applied_index`
      unchanged, and the next commit_group raises it. The test fails at the bare commit. Cost: an uncommitted group's
      bound close waits one sweep period plus an autocommit.
  (b) strata: a public lease-holder commit (`commit_at(applied, ix.commit)` with the journal's device flushed first,
      safe off the loop) once strata-close-flush lands, with a pin move; the hook calls it for an open group. The
      bound close stays immediate.
  (c) strata catalog: a host flag saying close_payload commits, so a group's close skips the hook and close_ready's
      uncommitted check.
  Recommendation: (a) now: no strata change, and no open group's commit bypasses the group. Take (b) if a
  measurement shows the bound close's delay.

- Answered 2026-12-08 (lead, Xapiand:a5bbdf111): option (a); exactly-once across failover is a hunt row after the
  release (D196). Implemented at Xapiand:3b259b401.
- Was: round 68 (contributor 67), ready_term's 504s: the lead's rule (503 before the leader accepted, 504 only after)
  needs R to know which, and an aborted forward cannot tell it (routed-write.md, "What R knows of an aborted
  forward"). Options:
  (a) Keep 504 for `aborted` (unknown outcome, rpc-lane D4 rule 6) and make the test tell the cases apart by
      value: every non-2xx is 503+Retry-After, a client timeout, or 504 `aborted`, and no 504 applied twice or
      took an id (ids one per 201, unique, increasing). Lands now.
  (b) Make the outcome knowable from the group: each routed write carries an id (R's node, a sequence) kept in its
      entry and in a bounded per-shard table of recent ids and answers; on `aborted` R sends the same id to the
      next replica, whose leader after its ready point answers the stored result if the id applied, else proposes
      (an entry absent from the new leader's log never commits). The 504s become 201s; exactly-once across
      failover. A new mechanism: lifecycle table and design check first; about a round.
  Recommendation: (a) for this landing, (b) as its own quest.


- Answered 2026-12-08 (lead): both tables approved. Path invalidation with three conditions, owed with its code:
  (1) CHANGES=4,096 and PATHS=256 each named by its mechanism in the doc (the keepalive frame's size, the ring's
      memory per root replica, the 500 ms keepalive rate), and whole drops counted as a metric with a reason label
      (floor, over PATHS, new leader, epoch behind); (2) rows: more than PATHS changes between keepalives gives a
      whole drop and every node then reads correct records; a new root leader at e' < e drops everything and no stale
      record is served; (3) the placement-answer race (generation_ moved) gets a row if a test can force it, else
      the journal says why not. Ready point per term approved as written; its test (leadership away and back, ids
      unique and increasing) plus a mutant skipping the rerun as a fails-without.
- Was: design check (2026-12-08, contributor 60): two lifecycle tables before their code, Xapiand:4d4b528ef.
  (1) Path invalidation, docs/design/shard-group-host/schema-record.md "Path invalidation": a ring of 4,096
      namespace changes per root replica, keepalives carry `root_known`, answers name up to 256 paths else `whole`;
      a non-empty list moves `generation_` so an answer in flight is used, not kept.
  (2) The ready point per term, docs/mechanisms/journal-durability.md "The ready point per term": `ready_term_`; a
      write at a replica leading in another term reruns the ready point under the index's turn before any id.
  The R-P2b table and P3 are answered (approved; strata pinned at 85c64fba).

- R-P2b lifecycle table (2026-12-08, contributor 59): docs/design/shard-group-host/schema-record.md, for the
  `design` lens before any code. Written against strata's API on its quest branch (strata:ec3e5584:
  `namespace_record::attributes`, `replace_attributes(view, path, read_version, bytes)`). Two asks:
  (1) the root epoch: every root command moves it and every node drops its whole placement cache (R31), so each
      field-adding write anywhere costs every node one root RPC per index it touches next. Options (a) accept and
      measure, (b) invalidate by path (answers and keepalives carry the paths changed since an epoch, bounded),
      (c) attributes-only changes outside the epoch, refreshed on a version mismatch. Recommendation: (b).
  (2) widen the file set by `src/database/schemas_lru.*` (the schema read and save in a cluster).
  No wiring commit was made: the skill's rule puts code after the table's design check, and the pin waits.

- P3 (2026-12-08, contributor 58): R-P2b's schema needs a place in the root's index record, and strata's
  `namespace_record` has none (rf, settings_version, shards); the root accepts only strata's record kinds. Options:
  (a) strata adds `std::string attributes` (the application's) to `namespace_record`, as directory and node records
      have, carried through create/replace/repair unchanged; a strata task and a pin move here (recommended: one
      field, the existing pattern, formats are open until release);
  (b) the schemas in the directory record's attributes: one record for every index, so every schema change contends
      on it and it grows with the index count (the many-indexes workload): no;
  (c) a Xapiand record kind in the root: refused by strata's command check, so (a) under another name.
  Until then routing covers single-shard indexes; a multi-shard write at a non-voter keeps R-P1's 503.

- P2 (2026-12-08, contributor 58): where a multi-shard index's schema lives in a cluster. Routing (B38 steps 3-4,
  R-P1) needs the document's shard at the receiving node (its key is serialized by the schema's `_id` type) and a
  write that touches only that shard's group; today the schema is metadata saved to and read from every shard
  (Doing, 57b). A contract change (where schemas are stored, what a schema change commits), so the lead's.
  Options:
  (a) The schema in the root's index record, beside `_settings` (recommended). A schema change is a root proposal
      conditioned on the schema version; every node reads it from its root copy; a document write opens and
      proposes on its one shard (the command's schema version, D3, names the root's). One place, any node can route
      with no extra hop, and step 3's "open only the shards it touches" follows. Cost: a write that adds fields pays
      one root commit before its shard's; a new dynamic index pays it per new field set, then none. The root's
      record grows by the schema (bounded by the fields cap).
  (b) A home group (shard 1's) owns the schema: the receiving node reads `_id`'s type from it (cached by version,
      one RPC on a miss), and a field-adding write proposes at the home group, then at its shard. Two groups per
      schema change, a remote read on every cold cache, and the home group's leader is on every new index's path.
  (c) Keep per-shard schemas and have the leader fan a schema change out to every shard's leader: N forwards per new
      field, no atomicity across shards, contradicts "at most one forward".
  With (a) the plan is: schema in the record (shard_map/server records), SchemasLRU reading it in a cluster,
  handler metadata for the schema through it; then the LocalWrites seam (http_* files), forward_write served at the
  node, the write views routing by `route_write`, and the tests the lead named (3-node non-voter write read back
  from every node, the hop cap, a leader move retried once), plus the fails-without.

- P1: resolved by the lead (R-P1 (a), design approved with three rows; Doing, round 56). Was: design check of join-leave.md "Where the coordinator runs", and one
  user-visible decision. With the coordinator, a write at a node that holds no voter of the document's shard can no
  longer found a LOCAL group; until B38 steps 3-4 route writes, it answers 503. Options: (a) refuse with 503 until
  routing lands (recommended: a LOCAL group in a cluster is data no other node knows, lost to search and to every
  replica count); (b) keep the LOCAL fallback for non-voters until routing, placing only the voter shards (keeps
  today's single-node-looking writes, but leaves unplaced data in a cluster); (c) build routing (B38 steps 3-4) in
  the same round (larger: search_views' relayed request seam, outside the set per B38's note). The 3-node test
  the coordinator asked for creates with `PUT /<index>/` and checks markers, so it needs no routing under (a).

- C1 plain rows (round 52, 2026-12-07): the found's waited list put (0.53 ms in plain, the journal's append floor)
  is required by start's list-only read; the marker's sync (0.33 ms) can leave the found only if the `pending`
  record carries the marker (L2 format, D3 change). Options: (a) accept the plain cost, measured above; (b) the
  pending record carries the marker (recommended next, -0.3 ms) plus the overhead fixes (-0.2 ms), leaving ~25% at
  plain x1; (c) a one-barrier append in the journal library (Detent's), or the list in the host's turn log
  (L1 option 4), for parity. Recommendation: (b) now, (c) asked of the owner with these numbers.

- Round 48 (2026-12-07): A15 is not whole, so no evidence was queued and State is not ready for review: D5's RPC
  methods, the founder's record check, the coordinator's and binding's tables, J-T2, T2, T3, T8 remain (Doing 48's
  list). Leave rows wait for strata-leave-rows' pin (seam drop_files). Q7 untouched; if approved, it must exempt
  rebuild_replica_list's offline walk (R94).

- Step 5 round 47 (2026-12-07): (1) D5's calls (found/join/leave/members RPCs, J-T1..J-T3) are the next
  contributor's (Doing 47 says where). (2) Leave rows (`V`, the ack) wait for strata-leave-rows' pin; seam:
  `DatabasePool::drop_files`. (3) Q7's no-walk extension waits for the owner; the check is untouched. (4) Q8: an
  index made before this build has a live marker and no list entry: it is not registered or kept at start until
  the offline `xapiand replicas rebuild` (Q8 (b)) exists; not built. (5) For the lead, outside the set:
  tests/test_index_delete_mutants.sh's `no-recovery` mutant matches `\tfinish_drops();\n\tfinish_index_deletes();`,
  and finish_drops is gone: drop its first line so it matches `\tfinish_index_deletes();` alone.

- Step 5's design (2026-12-07), for the lead's design check: start-store.md Q6 (file set: replica_list.*,
  test_replica_list.cc; rec. yes), Q7 (no-walk also fails on indexes_under: a gate change, owner's yes; rec. yes),
  Q8 (a damaged list: offline `xapiand replicas rebuild` by one walk; rec. (b)); join-leave.md Q9 (shard repair at
  millions of groups: event-driven passes over a records-by-node read; rec. (a)), Q10 (an uncommitted join's replica
  stays until a membership passes its incarnation; rec. (a)).

- Step 4 after round 45 (2026-12-07): nothing buildable is left without a ruling. Q5 is built (round 44) and CI is
  green (round 45). Each remaining step-4 piece waits on something this quest does not own:
  T9 (the scan's wiring) and T4's rf-3 half need the leave rows and Q2's `drop` membership (one strata quest, B56
  Q3; no such quest is open in `campaign status`); T10 and S3/S5 need step 5's start store (R76, Q4); T11's rf-3
  half and S4 need D5 (step 5). Options: (a) the lead opens the strata quest now from reconcile.md's split (leave
  rows `V`, `delete_namespace` writing one per member, `ack_leave`, `retire`, the range read, `drop` answering its
  membership), and this quest starts step 5's design: lifecycle tables for R76's start store (with its cost to
  measure) and D5's join and leave, for a design check before code; (b) hold this quest until the strata pin.
  Recommendation: (a), the start store first, since it also unblocks step 4's S3, S5 and T10. Default if no answer:
  the next contributor writes the start store's lifecycle table and stops for the design check.

- Q2 (strata, its own quest, B56 Q3): `drop` answering its membership, and the pending-leave rows (tag `V`, node,
  group; the delete writing one per member of the drop's membership; ack; retire; a range read by node). The group's
  drop entry (D7's order), the scan's wiring and S2/S6's ack wait for its pin. S3/S5 at start wait for step 5's
  start store (B56 Q4). Not this quest's to build.
- B51's pin move (round 41) needs a strata change: completion 9ca83cc (consensus 6118511's and journal dbd0dc4's
  pin) makes `journal::IO::flush_device` pure virtual, and strata (a16bd14 pinned, f833f5ef main) has three IO
  wrappers without it: core/counted_io.hh `counted_io` and group/install.hh `prefixed_io` (one class, two uses).
  Xapiand's TUs that include them fail to compile. Options: (a) a strata quest: forward `flush_device` in both
  wrappers and pin completion 9ca83cc, journal dbd0dc4, consensus 6118511, faultlab 0d1d33d; Xapiand then pins that
  strata with the rest; recommended, two lines plus pins. (b) Hold B51 until strata's next pin move carries it.
  Nothing in the set works around it. Meanwhile, in the set: consensus's bulk loops (Doing 41, item 2); ruling asked:
  the bulk loop's owner. Recommendation: Groups (D1: the manager owns the loops the transport runs on; a Node
  replaced by the first token keeps them), one bulk loop, its thread `JB`.
- B50, the single-write loss (round 40, cause found, fix is a library's): Groups' AsioCompletionDriver over
  completion's BsdCompletionQueue. On Darwin a write is aio_write with SIGEV_NONE and is reaped only by the
  driver's 1 ms poll timer (bsd_completion.h:119-123, asio_completion.h:310-312). Job 261202-015250-1ca49e:
  p50/p99 ms, A (e78d6c834) 0.83-0.99 / 1.13-2.26, B (head) 1.07-1.35 / 2.62-4.58, B on InlineCompletion
  0.96-1.06 / 1.18-1.71; consensus timing and quiesce change nothing. Options: (a) completion: wake the loop when
  a Darwin aio write ends (the fallback worker for writes too, as for syncs, which wakes by EVFILT_USER; or
  aio_suspend on the worker), recommended, for Detent's completion owner; (b) InlineCompletion on Groups' loops,
  which recovers it but runs fsync on the transport's thread (against D1); (c) accept ~0.25 ms p50 and ~2x p99 on
  macOS only. Linux and FreeBSD are not measured.
- consensus:4cd5f91 landing (B45). Then: the pin move, the root's flight back to the default, root_grow_reopened
  x50 and the suite.
- Ruling asked: keep or drop Xapiand:a8299fc43 (a member opens its journal host before it hosts). It is not a
  consensus workaround: it takes the host's first open (turn-log preallocation, 1.4-2.5 s on a loaded disk, measured
  by prints in join) off every learner's path, root and shard groups alike, and holds after 4cd5f91. Measured under a
  disk-write loop: learner named-to-open 0.58-0.87 s before, 0.10-0.19 s after. Recommendation: keep (its evidence is
  queued); drop is `git revert a8299fc43` with the root_grow and process-test lines it changed.
- B42, consensus's part (Detent, consensus-snapshot-first-flight, msg-587): each root learner still loses its first
  install flight (3 s with the workaround). Evidence (.scratch/xapiand/b42-trace/t2/run1.log, node 2): its replica
  opens at 5407 ms, Groups hands Begin 1 to Driver::transfer at 5517 ms (taken 1; unhosted 0, gated 0, Driver dropped
  0), the learner sends no frame back, Begin 2 arrives at 8509 ms and the learner answers at 9381 ms, installed at
  11987 ms. Not blocking the fix; the 3 s flight goes when that quest lands (B40).
- B36 done (Xapiand:6ee685d81). Outside the set, still naming the walk: docs/status/behavior-changes-audit.md:138
  (row 35: `--search-walk-queue`, `--search-walk-wait`) and docs/status/phase7c-wide-sr8.md:25 (`WalkGate` "is
  untouched"), both status records of past rounds; docs/design/cluster-release.md:591 lists `src/walk_gate.h` in
  quest 14's files. Ask: who edits them (recommendation: the lead marks the two status rows "removed by B35" and drops
  walk_gate.h from the design's list).
- B35's end-to-end proof needs B4's wiring (contract question for the lead). With the harness forming one cluster
  (Xapiand:21ff6e13b), the cluster check's read, search and aggregations items fail because a PUT on node 1 writes
  node 1's local index only: the HTTP write path does not resolve the shard through the map nor route the write
  (Next 5, B4's wiring); replay's reads on nodes 2 and 3 fail the same way. B35 (a), (b), (d) do not include it.
  Options: (1) widen this round to B4's wiring (handler.* and shard_group.* are in the set: the write path places
  shards at the root, opens rf groups by `install_of` and calls `route_write`; reads on a non-holder route to a
  holder), a multi-round build; (2) B35 is done when membership, failover and history are green and read, search,
  aggregations, replay stay red, named by `--expect-fail`, until B4 lands. Recommendation: (2) for B35, then (1) as
  the next round. Failover is mine either way: the root does not grow to three voters (Doing (35)).
- B37 (TLS-off build, record per B35 (c)): with TLS off there is no root: an index's create records nothing, and
  any pattern (`_all`, `test*`) answers 400 ("Index patterns read the root's records ..., which a build without TLS
  has none of"). Plain names, writes and deletes work. Nothing changed in CMakeLists.txt.

- B35 (lead; msg on no-walk 261201-170101-0adfc2, B1(a)): the root's expansion cannot replace the walk yet, so
  nothing is built (no second path). Read at Xapiand:f819295e2:
  1. The root knows only indexes created through `ShardMap::create` (placement `create`, src/cluster/shard_map.cc:309).
     The HTTP path creates an index with `create_index_directory` in `src/database/pool.cc:694` (the pool's open
     with `op.create`) and never asks the root; deletes never tell it either. So `ShardMapView::indexes(prefix)` on
     a running node answers none of its HTTP-created indexes: every pattern (`_all`, `test*`, `twitter/*`) would
     match nothing, single node and cluster alike. This is B4's wiring (the write path through the map), with
     `src/database/pool.*` and `handler.*` outside the file set.
  2. The cluster side builds only with `XAPIAND_TLS` (CMakeLists.txt:1214, `option(TLS ... ON)`): a TLS-off build has
     no root at all.
  3. A data directory from before the root records exists (indexes on disk, no records): nothing registers them.
  Shape I'd propose (one path): (a) the pool's create and delete of an index go through the root (`ShardMap::create`,
  and a `drop` op), on every node, a cluster of one included, which is B4 and widens the set to
  `src/database/pool.*` (and `handler.*` for the delete); (b) `expand_paths` asks `indexes(literal prefix of each
  glob)` and filters with `index_pattern`'s matcher (`fnmatch` rules, nested paths kept), then WalkGate,
  `--search-walk-queue/-wait`, `index_pattern::expand(Endpoint::cwd)`, the `names()` index and their tests go;
  (c) TLS becomes required (the cluster is the node), or the lead rules TLS-off builds out; (d) a one-time
  registration at startup of indexes on disk with no record (an upgrade step, which `upgrade.md` names), not a
  per-search walk. Parity test as asked: the root's answer against master's walk over a fixture tree (twitter,
  twitter/user, nested deeper, `-` exclusions, `_all`), mutant `root-drops-nested`. Options: (i) widen the set and
  build (a)-(d) here, after master-rows-after-jrw; (ii) leave no-walk red until B4 lands, as R11 had it.
  Recommendation (i), with (c) ruled first: it is one mechanism for patterns and creation, and A1/A2 need (a) anyway.

- B32 closed (lead B32, B34; Doing (32)): taken port 69 at Xapiand:96a61ce85; client_leaves attributed to http
  33c3f7f and moved to a reset at Xapiand:f819295e2. Was: CI at Xapiand:8f6b55e11 (job 143018530531) fails
  test_node: (1) `test_a_node_on_a_taken_port_ends_the_process` checks exit 70 (EX_SOFTWARE); B31 (Xapiand:123c0288a,
  msg-9) exits EX_UNAVAILABLE (69) naming the port. Options: (a) the test expects 69, the code as ruled;
  (b) B31 exits 70. Recommendation (a): 69 is sysexits' "service unavailable", what a taken port is. (2)
  `test_a_search_whose_client_leaves_frees_its_reactor_and_is_counted` and `..._in_its_first_schema_load_is_cancelled`
  (test_node.cc:3249 requests_inflight, :3252 cancelled metric): green at c586b7d, red at 8f6b55e; the http pin
  ec273dd (msg-8) is the likely cause (half-close handling), not attributed by a job.
- B30 closed (lead, 2026-12-01: file set restored). Was: Xapiand:5e8f7a291 `campaign set cluster files=src/server/search_views.cc` replaced
  the file set instead of adding to it: `campaign get cluster files` lists only that file, and the brief now calls
  every quest file outside it (src/cluster/**, tests/cluster/**, CMakeLists.txt, the notes, src/manager.*, ...). I
  worked as if it were added (B8 also touches src/cluster/**, tests/cluster/**, src/manager.*, the notes). Options:
  (a) the lead restores the 30 globs plus src/server/search_views.cc; (b) leave it. Recommendation (a).
- B8 status 2026-12-01 (26): (1) built, Xapiand:d9447088e, jobs in State. (2) the cluster check's harness options
  stay for after B4, as planned. B11 and B13 unchanged: nothing in this file set.

- B29 (lead, for Detent: consensus; attributed 2026-12-01 (24)): a same-id copy's link silences the live
  original. consensus links.h (deb12f7, unchanged at 901b677): the acceptor's tie-break `wins()` (links.h:441-447)
  refuses any hello of a lane whose slot holds an undrained link (`find`, :442), applied at :321 after `check_boot`
  passed. It assumes the held link is the same process (a crossed or repeated dial); the hellos carry boots (M7),
  and a held link of another boot is a second process. hello.md's contract checks a boot once per connection, so a
  link admitted under one answer (a member admits an unadmitted boot) outlives the answer (that member becomes the
  root leader, whose answer for that boot is `duplicate`). Mechanism, Doing (24): the copy links a member; the member
  is elected; the original's dials pass the new leader's check and are refused by the tie-break every 200 ms; its 2 s
  window closes unheard; the copy is admitted and the live original exits `duplicate`. Reproduction:
  `cluster_process` `leader_changes` (Xapiand:1a8ef6900, unregistered; about 1 round in 20, a probe trace in Doing
  (24)); a deterministic consensus test: Links A whose `check_boot` admits every boot; C (node 6's certificate, boot
  c) dials A and links; A's check then refuses c; B (node 6's certificate, boot b) dials A: refused, reason 0, for as
  long as C's link lives; expected: B links and C's link ends. Options: (a) consensus: on a held link (or offered
  dial) whose remote boot differs from the newcomer's, `adopt` runs `check_boot` on the held hello again and
  replaces the held link when it now refuses (the abort carries that reason when the held end can hear it); equal
  boots keep today's tie-break. (b) consensus adds `HostTransport::recheck_boots()` and our membership calls it
  at election: a second API and a second trigger to keep right. (c) ours alone: members refuse unadmitted boots of
  a node with an admitted one, so copies link only to the leader: unadmitted restarts lose the members' way to the
  leader (a scan of every member at scale), and it changes M7's contract. Recommendation (a). Its second symptom
  (a copy learns nothing from members holding the original's link) stays a slow exit, not a safety bug; (a) with
  both hellos given to `check_boot` would let a member answer it, Detent's call. A11's 20-change criterion stays red
  until then; `leader_changes` stays unregistered; the 3 s bound is unchanged.
- B28 status 2026-12-01 (23): `consensus-timeoutnow-reservation` still active (campaign brief), so the pin move
  (msg-5) was not started this session.
- B28 (lead, for Detent: consensus): a leader leaving a root of {itself as the only voter, learners} (a founder's
  `node leave` asked while the root still grows to three) wedges the root for good. strata's plan promotes a
  learner beside the leaving leader (no other voter to take leadership first, so D4's handoff); the leader commits
  its removal and sends TimeoutNow; the target, now the only voter, campaigns, wins at once and is Fenced:
  "persistence lacks preowned reservation". consensus admission.h's plan for a received TimeoutNow reserves the
  ballot (`hard`) alone; a quorum-1 target also appends the no-op and the commit continuation (Tick and
  PreVoteResponse reserve hard, noop, hard). Unchanged at consensus:901b677. Reproduction:
  `cluster_server_root_leave_early` (Xapiand:d40b9e77e; fails 2 of 2 locally, trace in Doing (22)). Options:
  (a) consensus plans hard, noop, hard for a TimeoutNow (a one-line plan change plus a lone-voter transfer test
  there), Xapiand takes it with B4's pin move; (b) Xapiand avoids the shape: the root's repair turns a change whose
  `leaving` is this lone-voter leader into a plain promotion, so the next pass transfers leadership first (a special
  case over a consensus bug). Recommendation (a); `root_leave_early` stays red until then.
- B27 (lead, async_check rows; `harness/async_allowlist.tsv` is outside this file set): `--strict` at
  the ca.key commit (Doing (22)): 6 unclassified (groups.cc open_mutex_), 2 rows over count (identity.cc 31,
  identity.h 13; amended from 29 and 12 for erase_ca_key).
  Rows as TSV (path, rule, pattern, class, count, reason): a new row, and rows 84, 86, 95, 96 replaced:
  src/cluster/groups.cc	mutex	hold\(open_mutex_\)	allow	6	Groups' host open (loop_of, chore), bind, start, stop and opened() serialize on it, from the start thread, the Node's writer thread (a root replica's join) and the stop thread, never a loop; the host's open runs under it (cluster R59, A10)
  src/cluster/groups.cc	wait	thread\.join|std::promise	allow	2	Groups' chore thread is joined at its teardown, and on_loop waits for one step on a loop, from Node::start, Node::stop and the host's first open on the start or writer thread, never a loop (cluster R59, A10)
  src/cluster/groups.cc	file	.	allow	2	Groups::open makes the journal directory and opens its host at the first hosted group: RootRecords' open on the start thread or its join on the Node's writer thread, never a loop (cluster R59, A10)
  src/cluster/identity.cc	file	.	allow	31	(existing reason) plus: load_peers in Node::start on the start thread, save_peers and erase_ca_key (remove, directory sync) on the Node's writer thread (cluster A10)
  src/cluster/identity.h	file	.	allow	13	paths of the state directory only (cluster M4, A10)
  Unrelated shrunk rows seen (pool.cc, schemas_lru.cc, shard_group.cc, index_delete.cc) are master's.

- B26 (lead, async_check rows; `harness/async_allowlist.tsv` is outside this file set): `--strict` at
  Xapiand:1ac13441a: unclassified 0, 4 rows over count, all A10 step (b)'s. Rows as TSV (path, rule, pattern,
  class, count, reason), replacing rows 75-78:
  src/cluster/membership_root.cc	wait	thread\.join|std::promise	allow	3	blocking() waits on the root group's work on its loop, replica() (tests) and close() for one step on the home loop, from Node::start, Node::stop and the node's writer thread, never a loop (cluster R23, A10)
  src/cluster/membership_root.cc	file	.	allow	9	a replica's directory, incarnation file and records' index are made, read and removed by open() on the start thread and by join() and drop() on the node's writer thread, never a loop (cluster R23, A10)
  src/cluster/membership_root.cc	sleep	.	allow	4	open() waits for a lone voter's election (at most 2 s), close() for a join or drop under way and for in-flight calls, drop() for in-flight calls, on the start, stop or writer thread (cluster R23, A10)
  src/cluster/membership_root.h	file	.	allow	2	RootRecords takes the directory a replica lives in, a path, used off the loops (cluster R23, A10)
  Not a row: Groups::erase calls journal's Host::delete_group on the group's loop, as its API requires (synchronous,
  right after the close); async_check does not flag it.
- B25 ruled (lead, 2026-12-01): the rows as worded (option a), on master at Xapiand:923dc7038, merged; the fetch
  reader's read on a loop is a hunt row for B4.
- B24 ruled (lead, 2026-12-01, msg-4): the root-replica table passes; build it. (1) voters 1/3/5 by strata's
  repair; (2) one `cluster::Groups` for every transport group, B4's shards to use it unchanged; (3) `peers` saved
  and dialed at start; (4) a `cold` request with the saved admission number; (5) `ca.key` deleted once the
  cluster record holds the CA; (6) root timing heartbeat 50 ms, election 250-500 ms, the doc stating heartbeats
  do not cost per index (one root group per cluster). Proofs as the table: one test and one mutant per claim.
- B22 closed: the rows are on master (Xapiand:4334a317c), merged; async_check clean at the merge.
- B20-B23 ruled (lead, 2026-12-01): A12 lands in parts; the concurrent-leave test built (Doing (17)).
- B22 (lead, async_check rows; `harness/async_allowlist.tsv` is outside this file set): `--strict` at
  Xapiand:4d57be9fa: 1 unclassified, 3 rows over count, all A12's. Rows as TSV (path, rule, pattern, class, count, reason):
  src/cluster/control.cc	sleep	.	allow	1	ControlSocket::stop waits at most 1 s, polling each 1 ms, for answers handed in before the stop to be written (a node leave answered as its node retires), on the server's main thread, never a loop (cluster A12)
  src/cluster/identity.cc	file	.	allow	26	(existing reason) plus: save_retired on the Node's writer thread, is_retired in resolve_identity on the start thread, erase_retired on the server's main thread after the manager joined (cluster A12)
  src/cluster/identity.h	file	.	allow	10	(unchanged reason)
  src/cluster/server.cc	file	.	allow	5	(existing reason) plus erase_retired's forward, called by the manager's main thread once the server stopped (cluster A12)
- B20 (lead): A12's "drains, hands off leaderships": the moves need the repair binding over running groups
  (B4; strata's repair steps run on each group). Built now: the drain is the root's record, retirement waits for
  `drained` (load 0), proven at the records (departure_retire moves the member as repair would). Today a node
  holding no group leaves end to end (process leave); one holding groups stays `leaving` and its `node leave`
  answers after 10 s naming the groups left. Options: (a) the moves land with B4's wiring, A12's clause proven
  then; (b) a record-only move now (no data moves while no group runs; wrong once groups exist). Recommendation (a).
- B21 (lead): "and any root replica": until A10 places root replicas the root's node (the founder) holds the
  root's only replica, so its leave and removal are refused `root` (tested). The handoff, with the CA key, is
  built with A10's root replicas, as B15 placed A11's root-replica clauses. Information unless you rule otherwise.
- B23 (lead, information): not built: `node leave --cancel`; a running force-removed node, or a removed node's
  copy, learning `retired` (its handshakes fail its pin, so it waits unadmitted; M7's join exchange by key now
  answers `retired`, but no node asks it yet). A12 asks only that removal revokes the pin, which the process
  test shows (the restarted directory is never admitted).

- B19 (lead, information): the B18 control `full-teardown` cannot fail: a refusal before serving tears down in
  ~10 ms here, so the 3 s check cannot tell it from the fast exit. The control used is `tick-paced`, which fails
  by ~10 ms (3.01 s against 3.0); a margin that thin is noted. No action needed unless you want a larger margin
  (the only lever left would be a shorter retry, which B18 keeps at 2.5 s).
- B17 ruled (lead): rows (1), (2), (4), (5) go to master; (3) refused and fixed (Doing (14)). Final rows in
  Doing (15) once the code settles.
- B18 ruled (lead): the 3 s bounds the process exit; fixed (Doing (14)).
- B17 (was, for the record) (lead, async_check rows, `harness/async_allowlist.tsv` is outside this file set): `--strict` at
  Xapiand:914091190 reports 3 unclassified and 3 rows over count, all A11's: (1) `src/cluster/server.cc:196`
  `std::lock_guard hold(admission_mutex)` in `on_admission`, on the cluster home loop once per boot (an
  outcome stored under a mutex the start thread waits on); (2) `server.cc:214` `std::unique_lock` and
  `server.cc:218` `admission_changed.wait_for(100 ms)` in `admitted()`, on the server's start thread before it
  serves, never a loop; (3) `src/cluster/identity.cc` 12 -> 16 (`load_admission` in Node::start on the start
  thread; `save_admission` on the home loop at each offer, once per start and per hourly refresh: a 20-byte file
  replaced by rename and synced, which M7 orders before the offer is presented); (4) `identity.h` 5 -> 7
  (their declarations); (5) `src/cluster/node.h` 1 -> 2 (`NodeOptions::state`, a path only). Recommendation:
  rows as worded; (3)'s fsync on the home loop is the design's (save before present) and rare.
- B18 (lead, A11's 3 s): the refusal is decided 2.5 s after the copy's first refused hello (B14's retry,
  outlasting the 2 s window; `cluster_membership_retry`), and the first hello now goes as soon as a seed
  answers, so the decision lands ~2.55 s after start. The process then tears down (~0.45 s here), so the exit
  measured 3.02 s after its `admitting` line locally. Options: (a) the 3 s bounds the refusal (decision),
  as the model's step does; (b) trim the teardown on a refusal before serving (exit at once, nothing opened);
  (c) a shorter retry (2.2 s, 0.2 s over the window). Recommendation (a), and (b) as a follow-up if the owner
  wants the process gone within 3 s.
- B14 closed (lead, 2026-11-30): passed with C1 (built in the WIP); B15 ruled: single-root clauses now, root-replica
  ones pending after A10; B13 ruled: a strata quest re-founds, A9's carry waits on it.
- B16 (lead, information): consensus's `JoinService` reads `steady_clock::now()` itself, so A14's rate check
  cannot inject the clock; it orders arrivals and owes delays from the burst's measured length, retrying a burst
  too slow to owe one (5 tries). A `JoinOptions::clock` in consensus would make it exact. No action needed for A14.
- B12 closed: the lead added the rows on master (Xapiand:260d86b20), merged here.
- B13 (lead): A9's last clause, "a never-peered solo node joins carrying its indexes (M3)", is not built: it needs
  strata to re-found a group from its checkpoint as a lone voter of the new cluster (M3, "strata must add this").
  Today a founder given another cluster's token is refused `cluster`, naming both ids. Options: (a) a strata quest
  for the re-founding, then M3 here; (b) drop carrying for the first release (join only when empty).
  Recommendation (a), as a separate quest after this one lands.
- Note closed: A7-A14 are criteria now (Xapiand:197d82b0b); M4's rows re-filed under A7, A8, A9.
- B11 (lead): B9's `called_from_lib:libcrypto.so` drops TSan's happens-before through every TLS link
  (OpenSSL's socket BIO calls `read()` from libcrypto; consensus `Connection` uses `SSL_set_rfd`). Tests now
  order teardown by joins, but any test that orders by a reply across nodes can report falsely again.
  Options: (a) consensus reads through its own BIO calling `recv` from instrumented code, the mirror of
  `socket_writes` (one shape both ways; the edge returns under B9; consensus repo, outside this file set);
  (b) keep it, tests order by joins (done at Xapiand:890be96e3); (c) a narrower suppression: not expressible
  (`race:` matches any frame; the control's stack passes through libcrypto, the forged frames are unnamed).
  Recommendation (a), with (b) meanwhile.
- B9 closed (owner, 2026-11-30): built at Xapiand:967a4d25f as ruled; proof jobs in State.
- B10 (lead, information): a true root move is not testable until M4 places root replicas (R24, R34); this
  round's "after the root moves" is the root leader's restart.
- B7 closed: the rows landed on master (Xapiand:71f521028), merged here; the 15th hit fixed at its cause.
- Was B7 (lead): CI's `async_check --strict` red on 14 unclassified hits in `src/cluster/membership_root.*`, `node.*`
  (Node's start and stop on the server's main thread: the root group's loop join, `blocking()`'s promise,
  directory creation, the election and drain polls). Rows checked locally (`--allowlist` on a copy: unclassified 0):
  ```
  src/cluster/membership_root.cc	wait	thread\.join|std::promise	allow	2	the root group's own loop thread is joined, and blocking() waits on its work, from Node::start and Node::stop on the server's main thread, never on a cluster or HTTP loop (cluster R23)
  src/cluster/membership_root.cc	file	.	allow	4	the root group's directories are made and opened by RootRecords' constructor, from Node::start on the server's main thread before any loop runs (cluster R23)
  src/cluster/membership_root.cc	sleep	.	allow	3	open() waits for the lone voter's election (at most 2 s) and close() and ~Group for the group's last turns, from Node::start and Node::stop on the server's main thread (cluster R23)
  src/cluster/membership_root.h	file	.	allow	1	RootRecords takes the root group's directory, opened in its constructor on the server's main thread (cluster R23)
  src/cluster/node.cc	sleep	.	allow	2	Node::stop polls the seeds' and the transport's drain from the server's main thread, never a loop's (cluster R23)
  src/cluster/node.cc	wait	thread\.join	allow	1	Node::stop joins the cluster's loop threads from the server's main thread, after they stopped (cluster R23)
  src/cluster/node.h	file	.	allow	1	NodeOptions names the root group's directory, a path only (cluster R23)
  ```
  Options: (a) the lead adds the rows to `harness/async_allowlist.tsv`; (b) widen the file set to it.
  Recommendation (a), as for B5.
- B8 (lead): the cluster check's membership item. (1) `GET /` must list the directory (`nodes`: name, leader),
  from `node_obj` in `src/server/search_views.cc`, which is the `api` task's / outside this file set; the
  directory's members carry node, cluster port and pin, and names come from the root's records. (2) The check's
  command starts nodes with no cluster options; `harness/cluster/run.sh check` needs a CA and per-node
  certificates and `--node-args`/`--join-args` with the cluster options (in this file set; I can do it with (1)).
  Options: (a) widen the file set to `src/server/search_views.cc` for `node_obj`'s `nodes` only; (b) leave it to
  the `api` task. Recommendation (a) after B4, so read and membership go green together.
- B6 closed (msg-3): built at Xapiand:349229200. Was: B6 (lead): the server's startup and shutdown running `cluster::Node` need `src/manager.*` and `src/opts.*`,
  outside the file set. The hook: at startup, with a cluster port configured, build `NodeOptions` (node id and
  cluster from the certificate, `--seed`, multicast on by default per Q7 (b), root directory
  `<data>/.xapiand/root` on the founder) and `start()`; at shutdown `stop()` before the HTTP side drains. Its
  certificate comes from M4's token join, so without M4 the cluster check cannot pass either way. Options:
  (a) widen the file set to `src/manager.*` and `src/opts.*` now, wiring behind a cluster-port option with
  certificate paths until M4; (b) wire it together with M4's token join. Recommendation (b): one wiring, no
  interim certificate flags to remove later.
- B4 (lead): A2's wiring. The router is built and tested (`src/cluster/write_route.*`); calling it
  from the HTTP write path needs `src/database/handler.*` (or `src/server/*_views.cc`) to resolve a
  write's shard to a group and call `route_write`, and `ShardEndpoint::write_document`'s propose to
  answer `not_leader`/`unavailable` as `LocalWrites`. The lead said not to touch `handler.*`,
  `pool.*` or `shard_group.*` unless a criterion needs it: A1 and A2 need it. Options:
  (a) widen the file set to `src/database/handler.*`, `src/database/shard_group.*` and
      `src/server/document_views.cc` (or wherever the write route sits) once master-rows-after-jrw lands;
  (b) a seam master owns: one hook in `handler.cc` that a cluster build fills, the rest in `src/cluster`.
  Recommendation: (b), a hook of a few lines plus (a) for `shard_group.*`'s leader answer, after
  master-rows-after-jrw lands, so the two never edit the same file at once.
- B5 closed (msg-2): the row landed on master (Xapiand:98b62425b), merged here. Was: CI's `async_check --strict` needs a row for `LeaderHints`' mutex, in
  `harness/async_allowlist.tsv` (not in the file set). Proposed row (tab separated):
  `src/cluster/write_route.cc	mutex	hold\(mutex_\)	allow	4	LeaderHints: O(log n) map sections
  over at most capacity hints (find, insert and trim, erase, size), no I/O or await under the lock,
  taken by route_write on the loops (R14)`. Options: (a) the lead adds the row; (b) widen the file set
  to that file for the one row. Recommendation (a).
- B3 closed (msg-1, PLAN D149). B1 and B2 closed: B1 answered (CMake in the file set); B2 landed as consensus `node-admission`.

## Evidence

Round 98k, all 261216-, at Xapiand:63b37b04e (journal-only over code Xapiand:838176f9a, frozen, D213), pending. Build 065740-222b95 (rerun of 050615-7964c2: the plain shape
`cmake -G Ninja ... -B build-ninja ... && cmake --build build-ninja -j4`, slot xapiand-cluster-r97); every test-only job runs after it in that slot, --minutes 120, by `job rerun`.
Rows whose old build used `--target` (vouches nothing under slot-stamp) are now test-only after 065740-222b95, same commands: root x10 065930-e86049, 051426's reconcile/shard_map/rpc_methods
065932-43eb25, test_(replica_list|index_delete|pool|node) 065938-1ae6f7, `^cluster_rpc` 065940-28711c (was `build`, now build-ninja), root_close x20 065946-5873b6; the rest were identical to a
rerun below (reused). TSan and fuzz rows keep their own dirs with the plain build (no --target): route a79eaf, rpc cb7cd2, fuzz rpc_methods 070113-acec54 (30 min); root_close under TSan
070126-a4aad2 (build in its command, rerun as is). C1 (cp into tests/ precedes the build, so its --build cannot take the vouching shape) reran as is: exclusive 070126-bc7e37, 1c7b3d,
0fcbdf, 6abae4; strict 070127-b97d42, fcaeae, 9c0007, bf5d7d: if the tool refuses them (125), they need the lead's ruling on a bench build shape. Own plain build 065957-7abd2c + 065957-fa22a4
(async_check + node/index_delete/replica_list), no-walk-style 065958-160a2f (expand grep), m9 survivor 065958-ff446a. Mutants stand (9d5a5f, T6 042919-fbdce1). The brief still lists the six old --target rows as ran other code (16c5f5, 59aa37, c5a159, dc6c6d, f9ab66, cce625): their replacements above run the same commands; rerunning them as is would keep the non-vouching --target build. New row (A2): load loop
`tests/cluster/load_loop.sh build-ninja/bin 10 4` 070136-7ccc63. Gates last (`campaign verify cluster`): cluster 070142-4d86f9, no-walk 070142-eecb24.

| Criterion | Evidence |
|---|---|
| A1 | gates 070142-4d86f9, 070142-eecb24; process 065913-2c16cb, parity 065914-f3de3e |
| A2 | 065909-bc61ea (routing, async_check), 065812-3e0b12 (server/shard_map/node/rpc), every cluster test 065909-23909c, stored_closed x20 065913-164bfc, reachable x60 065912-d971c3, reachable 4x15 065912-7717c0, root_close x20 065946-5873b6, root_close TSan 070126-a4aad2, load loop 070136-7ccc63; fails-without: 9d5a5f and the older ones (valid) |
| A3 | 065915-0d729b (search), 065915-0adeec (patterns, drop, codec, index_pattern), 065915-9cc34a (node), 065916-b77a5c (pool), parity 065914-f3de3e; no-walk 070142-eecb24 |
| A4, A8, A9, A12, A13, A14 | every cluster test 065909-23909c; A13 m9 survivor 065958-ff446a; A4 065812-3e0b12; gate 070142-4d86f9 |
| A5 | 065812-3e0b12, 065916-24fa79 (rpc, membership), 065940-28711c (rpc); TSan x3: rpc 070102-cb7cd2, route 070059-a79eaf; fuzz 070113-acec54 |
| A6 | 065910-fbdf42, 065910-de65cd, 065910-a8a573, 065909-419e72, single x10 065913-259ee9, single 4 in parallel x5 065918-8a20a0, retired x100 065916-18a798; cluster check 070142-4d86f9; e2e: CI |
| A7 | first_token 065910-24cb3c; every cluster test 065909-23909c; fails-without: T6 mutant 261216-042919-fbdce1 (proven) |
| A10 | 065911-eec3ed (root_grow x5), 065911-b0598b (root_leave x5), 065912-4bb437 (departure_voters x3), cluster_server_root x10 065930-e86049, 065916-c9279d, 065917-eace85, 065917-b74ca5, 065917-40339b |
| A11 | 065916-c9279d, 065917-eace85, 065917-40339b |
| A15 | 065911-f05c69, 065912-528995, 065932-43eb25, 065938-1ae6f7, 065957-fa22a4; cluster check 070142-4d86f9; C1 at exclusive 070126-bc7e37, 1c7b3d, 0fcbdf, 6abae4, at strict 070127-b97d42, fcaeae, 9c0007, bf5d7d |

Round 98j, all 261216-, at Xapiand:1f4b0dee8 (journal-only over code Xapiand:ec369ce06, frozen, D213), pending. CI 49802305379 at ec369ce06. Build 050615-7964c2 (rerun
of 031955-8a9089, slot xapiand-cluster-r97, incremental); every test-only job runs --after it in that slot, --minutes 120: the Next list's reruns, each its 98i job at the new head,
same command (old id -> new id below). Reds fixed at ec369ce06: 98j red 1 (async_check) = the founder lock's two rows in async_allowlist.tsv (pool.cc and pool.h `placing_mtx_`, 1 each,
before the `.` rows; the existing counts untouched) plus `assert(!reactor::inside_run())` before its lock_guard; `harness/async_check.py --strict` exits 0 locally. The 98i jobs the Next list said stand were rerun at
the head by the lead's ruling (below); the old gates 003745-031cf0 and 003746-0d29a2 are replaced by c2dfa5 and ced287.

98j's own rows (--for A2/A6): stored_closed x20 d86b98 (`^cluster_server_stored_closed$` --repeat until-fail:20); single x10 e44447 (`^cluster_process_single$` --repeat until-fail:10, A6);
fails-without (--commit) at mutant Xapiand:a6fb9d0db (keep reserves its table x4; own build) 9d5a5f. Gates last (`campaign verify cluster`): cluster c2dfa5, no-walk ced287.

Lead's ruling (closure): every 98i job the brief listed "ran other code" reruns at Xapiand:aae63762f (journal-only over code ec369ce06); the table below cites the reruns
(all 261216-). Test-only reruns (--after 050615-7964c2, slot xapiand-cluster-r97, --minutes 120): process rows 051308-f279c4, parity 051311-446b39, 051313-acda04, 051316-353af2,
051320-8b671c, 051323-61ad87..051347-5315de (the 98i 0321xx/0322xx rows, same commands), plus the new single 4 in parallel x5 under load 4ef4e1 (--for A6; journal Next item 7).
Own-build and own-command reruns (`job rerun`): TSan route dc6c6d, rpc f9ab66, root_close x20 cce625, root_close under TSan 6e83cc, strict C1 51454..51456 (plain 512x64 12c793,
plain 200x1 b1b385, full 40x1 47bf8d, full 256x64 3f609e), m9 survivor 924b27; older rows rerun at the head: 051426-aae75c, 051426-5aef8b, 051427-24c5ac, 051427-6e0030,
051428-95ab4e (+ its slot build c3124f), 051429-59aa37, 051430-83db92, 051430-c5a159, fuzz rpc_methods e3026b, no-walk (old command) cc4358 (done, exit 0), exclusive C1 (round 53
commands) f29636, 93a0a5, a851b8, 3937c5. The gates are 98j's c2dfa5 and ced287 (queued by `campaign verify cluster`; not duplicated). T6 mutant 261216-042919-fbdce1 stands.

| Criterion | Evidence |
|---|---|
| A1 | gates cluster c2dfa5, no-walk ced287; process rows 051308-f279c4, parity 051311-446b39 |
| A2 | 050616-2fa1a8 (routing, async_check; 032046-479e51), 050617-5dc895 (server/shard_map/node/rpc; 032052-2e60af), every cluster test 050616-5cccf4 (032058-2be049), stored_closed x20 d86b98, 98i's 050622-98fc1a (reachable x60), 050623-9d089b (reachable 4x15); fails-without: 9d5a5f (a6fb9d0db), the older ones (valid) |
| A3 | 051323-61ad87 (search), 051326-af7698 (patterns, drop, codec, index_pattern), 051329-7093d3 (node), 051331-b56cd7 (pool), parity 051311-446b39; no-walk ced287 |
| A4, A8, A9, A12, A13, A14 | every cluster test 050616-5cccf4; A13 m9 survivor 924b27; A4 050617-5dc895; gate c2dfa5 |
| A5 | 050617-5dc895 (032052-2e60af), 051334-1667fa (rpc, membership); TSan x3: rpc f9ab66, route dc6c6d |
| A6 | 050619-7ccd5f (032133-4cf94b), 050619-efa619 (032139-114f6d), 050618-dcdb98 (032144-d2bc95), 050617-cf9361 (032149-0f9134), single x10 e44447, single 4 in parallel x5 4ef4e1, retired x100 051336-3a94f0; cluster check c2dfa5; e2e: CI |
| A7 | first_token 050618-43d187 (032200-934bf3); every cluster test 050616-5cccf4; fails-without: T6 mutant 261216-042919-fbdce1 (proven) |
| A10 | 050620-530db2 (root_grow x5), 050620-d8d3f3 (root_leave x5), 050621-dfdb32 (departure_voters x3), cluster_server_root x10 050619-16c5f5, 051339-223ea6, 051341-6f9942 (x3), 051344-824f3a (founder_emptied x5), 051347-5315de (cold_lagging, peers x10) |
| A11 | 051339-223ea6, 051341-6f9942, 051347-5315de |
| A15 | tests 050621-8c1124 (032305-13c8b4), 050622-e2e10a (032310-bbab0f); cluster check c2dfa5 |

Round 98i, all 261216-, at Xapiand:6817582ca (journal-only over code Xapiand:0f21909e4, frozen, D213), pending. Build 031955-8a9089 (rerun of 003045-e6902e,
slot xapiand-cluster-r97, incremental); every test-only job runs --after it in that slot, --minutes 120 (the rerun of every 98h job at the 98i head, same commands);
own-build jobs are `job rerun` (their build is in the command); strict C1 keeps its 10-minute cap. Not rerun, as in 98h: the older fails-without jobs (their reverted
code is unchanged by 98i) and the stale pre-98h duplicates the brief lists as "ran other code" (superseded by their 98h rows). T6 mutant 261215-214952-98fbd9 stays timed
out (180 min, exit 124; the mutant hangs rather than fails): A7's fails-without is the lead's call, not rerun here.

98i's own rows (--for A2): founder lock x20 032531-a23120 (`^test_index_delete_(node|http)$`, includes test_two_founders_of_a_replica_both_answer); reachable
`cluster_server_reachable` x60 032534-add5bd; reachable 4 in parallel x15 under load 032536-2f090e; fails-without (--commit): founder mutant Xapiand:d3f13366e (lock
removed, test kept) 032557-08e251, reach mutant Xapiand:b71567191 (only the leader's miss marks) 032608-bda920; retired x100 032155-84bc20 (the 98h bound, rerun). The ASan
+ UBSan unit job of the push's CI (49783168448) covers test_index_delete_http under ASan.

| Criterion | Evidence |
|---|---|
| A1 | process rows `^cluster_process` 032018-23dd29; parity `^cluster_parity` 032024-b8ad91; gates cluster 032644-f28281, no-walk 032644-08b56b; fails-without: the old ones (valid) |
| A2 | 032029-4556b9 (parity_parts, T1 pool, index_delete), 032035-774ac4 (E1 cases), 032040-c19386 (route_deadline, root_close_in_flight), 032046-479e51 (routing, async_check), 032052-2e60af (server/shard_map/node/rpc), root_close x20 032627-50b97d, under TSan x3 032627-7de50b; every cluster test 032058-2be049; 98i: 032531-a23120, 032534-add5bd, 032536-2f090e; fails-without: m5, m7, m8 and the older ones (valid), 98i mutants 032557-08e251 and 032608-bda920 |
| A3 | 032104-14c083 (search), 032110-6473b6 (patterns, drop, codec, index_pattern), 032115-21a247 (node), 032122-0280a7 (pool), 032024-b8ad91 (parity); no-walk 032644-08b56b |
| A4, A8, A9, A12, A13, A14 | every cluster test 032058-2be049; A13 also m9 survivor 032630-da700c; A4 032052-2e60af; gate 032644-f28281 |
| A5 | 032127-3a17bb (rpc, membership), 032052-2e60af, TSan x3: rpc 032626-d3c588, route 032626-335ba3 |
| A6 | 032133-4cf94b, 032139-114f6d, 032144-d2bc95, 032149-0f9134; retired x100 032155-84bc20; cluster check 032644-f28281; e2e: CI |
| A7 | first_token 032200-934bf3; every cluster test 032058-2be049; fails-without: T6 mutant 261215-214952-98fbd9 (timed out twice, see above) |
| A10 | 032206-613d68, 032211-041447, 032217-f2ea25, 032223-0bbdaf, 032229-5a935c (root_grow x5), 032237-0645cf (root_leave x5), 032243-40f9cf (departure_voters x3), 032249-c70950, cluster_server_root x10 032627-248175 |
| A11 | 032255-83da5a (membership, admission, cold_lagging x5, m7 model), 032301-7a8133 (admission x20), 032211-041447, 032223-0bbdaf |
| A15 | tests 032305-13c8b4, 032308-d7beab, 032310-bbab0f, 032313-78776c, 032316-ba8ae8, 032206-613d68, 032249-c70950; C1 at `strict`: plain 200x1 032628-fb3e9a, plain 512x64 032628-70f374, full 40x1 032629-d5a59e, full 256x64 032629-da0a18; cluster check 032644-f28281 |

Round 98h, all 261216-, at head Xapiand:8d34d63de (journal-only over code Xapiand:7350522db), pending. Build 003045-e6902e (rerun of 261215-184049-1f2adb,
slot xapiand-cluster-r97, incremental); every test-only job runs --after it in that slot, --minutes 120; own-build jobs are `job rerun` (their build is in the
command; strict C1 keeps its 10-minute cap). Not rerun: superseded jobs (184439-7fcc34 by root_grow 003453-ca2ef2), 184723-bc46e5 (T6 mutant, timed out at 120 min;
its 180-minute rerun 261215-214952-98fbd9 still runs), A2/A3/A5/A15 fails-without jobs (their reverted code is unchanged; no new mutant: 98h is a test bound).

| Criterion | Evidence |
|---|---|
| A1 | process rows `^cluster_process` 003535-a351d8; parity `^cluster_parity` 003425-8dea2d; gates cluster 003745-031cf0, no-walk 003746-0d29a2; fails-without: the old ones (valid) |
| A2 | 003522-2cffc8 (parity_parts, T1 pool, index_delete), 003525-1a180c (E1 cases), 003527-4ab9bb (route_deadline, root_close_in_flight), 003530-e29e46 (routing, async_check), 003429-2aeb13 (server/shard_map/node/rpc), root_close x20 003549-3e7f66, under TSan x3 003553-2b7bb0; every cluster test 003532-fdcf0a; fails-without: m5, m7, m8 and the older ones (valid) |
| A3 | 003352-0b9e21 (search), 003401-23cc53 (patterns, drop, codec, index_pattern), 003413-9c92c6 (node), 003422-5f6aa1 (pool), 003425-8dea2d (parity); no-walk 003746-0d29a2 |
| A4, A8, A9, A12, A13, A14 | every cluster test 003532-fdcf0a; A13 also m9 survivor 003621-18e5d0; A4 003429-2aeb13; A12 root_leave x5 003456-447e41, departure_voters x3 003459-4badc7; gate 003745-031cf0 |
| A5 | 003427-2e9fd4 (rpc, membership), 003429-2aeb13, TSan x3: rpc 003542-e244d9, route 003545-c22352 |
| A6 | 003432-ced02f (process single/three, rpc_methods, membership, node: includes retired), 003434-187728, 003436-829f0b, 003439-8f4e15; retired x100 003537-abce39 (the 98h bound); cluster check 003745-031cf0; e2e: CI |
| A7 | first_token 003441-95823f; every cluster test 003532-fdcf0a; fails-without: T6 mutant 261215-214952-98fbd9 (Xapiand:491dac9e0, 180 min, running) |
| A10 | 003443-f2921a, 003446-d374df, 003448-9c2549, 003451-aa4b7d, 003453-ca2ef2 (root_grow x5), 003456-447e41 (root_leave x5), 003459-4badc7 (departure_voters x3), 003502-faaf3d, cluster_server_root x10 003557-9ce9a9 |
| A11 | 003504-f14549 (membership, admission, cold_lagging x5, m7 model), 003507-183c2a (admission x20), 003446-d374df, 003451-aa4b7d |
| A15 | tests 003509-1626c3, 003512-0df793, 003514-606711, 003517-d5d968, 003520-eb2c80, 003443-f2921a, 003502-faaf3d; C1 at `strict`: plain 200x1 003601-4e0230, plain 512x64 003606-c9cd9b, full 40x1 003611-ee0120, full 256x64 003616-83cca3; cluster check 003745-031cf0 |


Round 98g, all 261215-, at Xapiand:deee049d5 (code Xapiand:b429ff365), pending. Build 184049-1f2adb (slot xapiand-cluster-r97, incremental);
every test-only job runs --after it; own-build jobs are reruns; --minutes 120 except strict (cap 10).

| Criterion | Evidence |
|---|---|
| A1 | process rows `^cluster_process` 184604-510acd; parity `^cluster_parity` 184345-6a1199; gates cluster 184730-91bae3, no-walk 184731-f9cf3e; fails-without: the old ones (valid) |
| A2 | 184529-d94e72 (parity_parts, T1 pool, index_delete), 184533-ba0c93 (E1 cases), 184538-a3bbd2 (route_deadline, root_close_in_flight), 184542-222d5d (routing, async_check), 184354-5f27b9 (server/shard_map/node/rpc), root_close x20 184626-36af22, under TSan x3 184631-d41125 (CI TSan green at the head stands in for the 98g mutant, which needs Linux TSan); every cluster test 184547-a55837; fails-without: m5, m7, m8 and the older ones (valid) |
| A3 | 184331-e7df2c (search), 184334-47a768 (patterns, drop, codec, index_pattern), 184338-c11d18 (node), 184341-f23a33 (pool), 184345-6a1199 (parity); no-walk 184731-f9cf3e |
| A4, A8, A9, A12, A13, A14 | every cluster test 184547-a55837; A13 also m9 survivor 184719-8aa64d; A4 184354-5f27b9; gate 184730-91bae3 |
| A5 | 184349-f8c389 (rpc, membership), 184354-5f27b9, TSan x3: rpc 184613-2e481a, route 184620-97d9f1 |
| A6 | 184358-67c85e, 184402-1f8354, 184406-89e7fe, 184410-77710a; cluster check 184730-91bae3; e2e: CI |
| A7 | first_token 184415-1ecff2; every cluster test 184547-a55837; fails-without: T6 mutant rerun 184723-bc46e5 (Xapiand:491dac9e0, --minutes 120) |
| A10 | 184421-e2030c, 184426-e23521, 184430-0bd21b, 184434-a6cb1a, 184439-7fcc34 (root_grow x5), 184443-94e188 (root_leave x5), 184447-b6ac69 (departure_voters x3), 184452-1544ce, cluster_server_root x10 184639-69c1c9 |
| A11 | 184456-b05318 (membership, admission, cold_lagging x5, m7 model), 184500-c42a5b (admission x20), 184426-e23521, 184434-a6cb1a |
| A15 | tests 184505-ec375c, 184510-d5691d, 184515-4ded01, 184520-217257, 184525-7a5dde, 184421-e2030c, 184452-1544ce; C1 at `strict`: plain 200x1 184657-718797, plain 512x64 184703-905154, full 40x1 184708-01c069, full 256x64 184714-1d935b; cluster check 184730-91bae3 |

Round 98f, all 261215-, at Xapiand:390dae71e (test Xapiand:22dd15ad8, harness Xapiand:748e70915), pending.

| Criterion | Evidence |
|---|---|
| A2 | root_close_in_flight x20 160132-db9cd7 (slot xapiand-cluster, own build, --minutes 120); under TSan x3 160139-59bc73 (slot xapiand-cluster-tsan, own build dir, --minutes 120); no mutant (a test-schedule fix, no code) |
| A15 | C1 at `strict` reruns (the harness fix): plain 200x1 160149-b015ec, plain 512x64 160149-35da26, full 40x1 160149-7bc98e, full 256x64 160149-61919e (--minutes 10: the tool caps a strict job at 10; 120 refused) |

Round 98e, all 261215-, at Xapiand:b4b1b4fab (code Xapiand:5aeb47510), slot xapiand-cluster-r97 after build 141042-3479f1 unless
named, --minutes 120, pending. Gates last (cluster check dc2715, no-walk cb45bd: slot xapiand-cluster), queued after the rest.

| Criterion | Evidence |
|---|---|
| A3 | 151609-3da63d (cluster_search_, engine search, aggregation shards), 151623-d7204a (patterns, drop, codec, index_pattern), 151627-ef96a5 (node: over-cap wildcard, kill in create, kill in registration), 151638-747e8f (pool registration), 151951-ee3812 (cluster_parity*); no-walk 152506-cb45bd, 151919-1a6a83; fails-without: the old ones (valid) |
| A5 | 151643-957de3 (cluster_rpc_, membership_), 151657-5e74f0 (server, shard_map, node, rpc); TSan reruns 152129-bd4535 (cluster_rpc x3), 152131-be1d92 (cluster_route x3); fails-without: the old ones (valid) |
| A6 | 151702-827017 (process single/three, rpc_methods, membership, node), 151711-8b0d53 (http_port_taken, single, three), 151715-7baaea (root_id), 151719-7eef0c (placement set + async_check); cluster check 152504-dc2715; e2e: CI |
| A7 | 151600-49b855 (first_token), every cluster test 141104-a84081; fails-without: T6 mutant rerun 152445-31c81a (Xapiand:491dac9e0, --minutes 45) |
| A10 | 151724-8671c1, 151738-5dbd9a, 151741-b59805, 151745-b586e2, 151753-083941 (root_grow x5), 151757-85709a (root_leave x5), 151801-b37c8c (departure_voters x3), 151857-d85b05 |
| A11 | 151816-24ba4d (membership, admission, cold_lagging x5, m7 model), 151819-3363c0 (admission x20), 151738-5dbd9a, 151745-b586e2 |
| A15 | tests 151827-f760b3, 151831-2869c0, 151835-52cd4a, 151847-07e062, 151857-d85b05, 151909-1ca042, 151724-8671c1; C1 at `strict` (founds per second: plain 200x1, plain 512x64, full 40x1, full 256x64) 152018-19a782, 152029-66d648, 152049-ae4455, 152100-3df602 (slot xapiand-cluster-bench, no master baseline job: the old rows had none either); cluster check 152504-dc2715 |
| A2 | mutants (A2, fails-without): m5 152302-c98a15 (Xapiand:63fbf82af; 849218 still holds), m7 152420-f9ac00 (Xapiand:ec6ddd424, own slot -mutant-r97-m7), m8 152346-95723f (Xapiand:9bec4fb1b, slot -mutant-r97-m8) |

Round 97's set, all 261215-, at Xapiand:2f555d672 (code Xapiand:5aeb47510), slot xapiand-cluster-r97, --minutes 120,
every test job --after build 141042-3479f1, pending.

| Criterion | Evidence |
|---|---|
| A2 | parity_parts (D1, D2 probe case) + T1 + test_pool, test_index_delete, test_index_delete_node (D2 crash/resume, pre-drop) 141055-c8f7d8; E1 found_read_deadline, restore_twice, restore_deadline, create pin 141057-dbe468; C1 route_deadline + root_close_in_flight 141100-29ec49; routing + async_check 141102-100ead; fails-without: NOT QUEUED, the converge item refuses them: m5 (rerun of 133740-849218 at Xapiand:63fbf82af), m7 (Xapiand:ec6ddd424: parity_parts test_a_kept_intent, index_delete_node test_a_resumed_intent), m8 (Xapiand:9bec4fb1b: index_delete_node test_a_failure_before) |
| A4, A7-A9, A12-A14 | every cluster test 141104-a84081 |
| A1, A3, A15 | gates not queued (converge item; the lead's `campaign verify cluster`) |

Round 96 reruns at Xapiand:c004115ab (the lead's): build 133729-1ca991 exit 0; cases 133729-c607c7 exit 0; m5
133740-849218 and m6 133743-9bf954 exit 1 (FAIL, as meant); 3ce072, e8b801, 0cd944, 3d1e94, 0121a5 superseded by
round 97's set above (same commands at the new code).

Round 96 reruns (the lead's, all 261215-, at Xapiand:c004115ab, pending): build 133729-1ca991; D1/T1 cases 133729-c607c7; E1 133730-3ce072, 133730-e8b801; suite 133731-0cd944; C1 + root_close_in_flight 133731-3d1e94; routing + async_check 133732-0121a5; m5 133740-849218 (Xapiand:a153bd1a7), m6 133743-9bf954 (Xapiand:c77e590da). Probe 133711-a770b9 (reviewer): FAIL (D2).

Round 96's set, all 261215-, at Xapiand:757684371 (code Xapiand:ef06dedf2, doc Xapiand:de8a7cf38), slot
xapiand-cluster-r96 unless named, pending. Build 130227-bac682 (--minutes 120); every test job runs --after it.

| Criterion | Evidence |
|---|---|
| A1 | build 130227-bac682; gates cluster 130330-c89859, no-walk 130333-40df32 (slot xapiand-cluster) |
| A2 | D1 + T1 cases, test_pool, test_index_delete(_node) 130237-5164fa; E1 reruns 130240-8ab3fd (r95 cases), 130243-cecf77 (restore_deadline); C1 route_deadline + root_close_in_flight 130246-91c86c; routing + async_check 130327-608d51; fails-without: m5 130302-0695c3 (Xapiand:a153bd1a7, slot -mutant-r96-m5), m6 130312-cff9d9 (Xapiand:c77e590da, slot -mutant-r96-m6); RT1 routing x20 110023-9d4592 (0 of 20 failed, at 96f2048c2) |
| A3 | no-walk 130333-40df32 |
| A4, A7-A9, A12-A14 | every cluster test 130323-bc0891 |
| A15 | cluster gate 130330-c89859 |

Round 95b's set (below) is superseded at its code; its results: routing x20 9d4592 0 of 20 failed; e9564b and
fbf091 ran no test (E1), rerun above.

Round 95b's set, all 261215-, at Xapiand:96f2048c2 (code Xapiand:42c496418), slot xapiand-cluster-r72 unless named,
pending. Build 105924-aac18d (rerun of 094306-a7565a, --minutes 120). `campaign job rerun` drops `after` (it said so
for 119171's rerun) and has no --after, so the reruns below share the build's slot without it: if the tool marks one
raced, rerun it. The new case 110037-8447b3 runs --after the build.

| Criterion | Evidence |
|---|---|
| A1 | build 105924-aac18d; gates cluster 110025-e927b3, no-walk 110026-b4985c |
| A2 | r95b case (held part pin) 110037-8447b3; r95 cases 105949-e9564b; restore_deadline 110021-fbf091; routing + async_check 110022-6650ad; routing x20 110023-9d4592; fails-without: m4 110056-958338 (Xapiand:21103ec50, slot -mutant-r95b-m4); round 95's m1 094438-b78fdf (Xapiand:3fd3f6ee2), m2 094452-05a6ad (Xapiand:5e26f8144), m3 094505-236528 (Xapiand:295c321d9), r1 094534-095f50 (Xapiand:4532579e6), their reverted code unchanged; mutant branches local, never pushed |
| A3 | no-walk 110026-b4985c |
| A4 | every cluster test 110024-272121; cluster gate 110025-e927b3 |
| A7 | every cluster test 110024-272121 |
| A8 | every cluster test 110024-272121 |
| A9 | every cluster test 110024-272121 |
| A12 | every cluster test 110024-272121 |
| A13 | every cluster test 110024-272121 |
| A14 | every cluster test 110024-272121 |
| A15 | cluster gate 110025-e927b3 |

The reviewer's probe 072612-3942bb (r93_restore_deadline.py) runs at 36b1b8f69, the code before the fix.

CI (round 98f): run 49679506812 at Xapiand:030fdbc55 (pushed): Build + unit and Unit TSan's
`cluster_process_root_close_in_flight` must go green (ASan's last red was the runner's disk); the lead checks it.
CI (round 97): run 49660331595 at Xapiand:112067308 (pushed): Build + unit (async_check, A1), Unit TSan
(cluster_parity_parts race, C2) must go green; the lead checks it.
CI (round 96): run 49646885605 at Xapiand:dcc8f3307 (pushed): Unit TSan (C1, C2) and Build + unit
(root_close_in_flight) must go green; the lead checks it.
CI (round 95b): run 49622025950 at Xapiand:58c572752 (pushed).
CI (round 95): run 49606446184 at Xapiand:af2633959 (pushed).
CI (round 94): run 49586152804 at Xapiand:b72ca422e (pushed; this CI line's commit is not pushed).
CI (round 93): run 49574501837 at Xapiand:f9ddcf8b7 (pushed).
CI (round 92): run 49563471267 at Xapiand:5c3b86853; round 91's 49537802949 at Xapiand:47bee9210.

## Tasks for other agents

- For Detent (consensus, found 2026-12-01 (36), B39): a learner's first snapshot flight always fails. In
  `Driver::install_step` the first frame reaches `SnapshotChannel::receive` before any `run_one` tick, so Begin's
  `Receiving.active` takes the channel's `now_` of 0; the `run_one(tick)` right after sets `now_` to the steady ms
  and its timeout check (`now_ - active >= timeout_`) closes the session, dropping the queued Accepted. The leader's
  flight then waits `snapshot_timeout` (60 s by default) before a second flight, which works. Repro: Xapiand
  `cluster_server_root_grow_reopened` with the root's snapshot_timeout at 60000 (voters stay 1v 2l for 20 s).
  Fix suggestion: tick the channel (or set `now_` from the tick) before the first receive. Xapiand's root works
  around it with a 3 s install flight.

Parallel writers pay only once the strata contracts exist. Once `group-core` and
`journal-replaces-wal` land, `shard-map` and then `search` (after `shard-map`'s contract) are the
two worth their own agents; `migration` and `api` follow. `membership` waits on B2 and B3.

## Result

Not yet.

## Rulings I made

- (98k) A wait bound is `kept(derived, former)`: a former limit above its derived worst case keeps its value
  (never lowered), so one mechanism with sites at two former values gets two names (formation 5 s, seeded_formation
  10 s). loop_drain (2 s) and stream_bytes (5 s) name waits with no design constant: kept, said so in hosts.h.
- (98k) Request-deadline checks (`took < budget + 50%`) stay: the design gives no constant beyond the budget itself;
  listed in Doing.
- (98j) stored_closed counts keep's own bytes on the group loops (a replaced operator-new family in the test binary,
  as test_loop_yield.cc), not the process heap: 64 stays the bound; the old figure varied 50-62 B at both commits.
- (98j) single's loopback probes wait 12 s: the server's request budget (8 s) bounds its answer; the client's 5 s was
  below it, so a slow create read as a client timeout, not a status.
- (98i) The founder lock is striped (64) by lexical path, not one mutex: creates stay parallel across paths
  (many-indexes workload); a collision only serializes two creates' few syncs. found_replica's retry check reads the
  marker outside the lock (a read; place_replica re-reads under it).
- (98i) A missed keepalive marks its node whoever it is: the probe heals a live node within two intervals, and a
  redirect is still followed, so a wrong mark costs one interval of routing preference, never an answer.
- (98h) retired's bound is the mechanism's one-retry reach (3 intervals + dial = 2.5 s), not a margin: 2 s was
  below it. A failure past 2.5 s needs a second missed exchange or a stall: the instrumented probe in
  ~/.scratch/xapiand/cluster-retired (instrument.py) prints each node's apply time, node 2's keepalives and versions.
- (97) D2: a failed detached finish forgets the index's caches before it releases the gate, so a create after it
  reads the settings anew (they may be deleted already). A delete's key with no live group when the intent is
  written is left out of the intent: the live delete still drops what its pin finds there; a resume never does.
- (97) A pre-drop failure of a fresh intent removes it whatever the error (D212); a resumed intent's stays.
- (95) A pin under `cluster::unrequested` arms no deadline: it waits on an open whose cluster waits are bounded by
  their own 30 s, and a chore's or a start's long open must not fail at 30 s. `drop_local`'s pin is unrequested, ended
  by the delete's token (finish_holding cancels only the first drop, so a deadline there could halve a delete).
  `Shard`'s bound defaults to `unrequested` as its `cancel` defaults to empty (tests and chores); `lock_shard`, the
  request path's maker, states both. Tests state deadlines through `cluster::testing::Bounds` (tests/cluster/bounds.h).

- Round 94 (contributor 94):
  - R1: per part, not the request's deadline: a RESTORE's stream outlasts one budget like a bulk's body, and its parts'
    relays already took a fresh 8 s each (N-e). A relayed part is one request at its serving node: bound_of(request).
  - The serving node's bound starts at its arrival, not the relayer's send: Relayed carries no deadline, and every
    relayed write is bounded the same way. Carrying the deadline in the envelope would change every relay; not in
    this narrow round.
  - N-m: follow_record takes the resolve's deadline (it runs inside one); index_delete's and index_resolver_lru's
    `.xapiand/indexes` handlers have no request deadline in scope and keep `unrequested`, labelled node-local.
  - N-n: explicit constructor plus `bound_of(request)` in search_views.cc, so the 19 view sites stay one call.

- Round 93 (contributor 93):
  - The bound is a type, not a bare time_point: a restore's stream (request or command line) outlasts any one
    deadline, so its handler keeps the 30 s measured from each wait's start, as the fallback did; one named value,
    `cluster::unrequested`, says so at each such site. A request's sites pass a time_point (implicit).
  - schemas_lru's foreign and metadata handlers take _update's deadline (in scope there) instead of a bound of their
    own, and load/save_shared's resolves take it too (N-c's two resolves): nothing inside a request re-creates one.
    A single-flight load ends by its first caller's deadline (at most 8 s, was 30 s).
  - N-l: index_delete's reserved-record handler and the schema move keep 30 s (`cluster::unrequested`), unchanged.

- Round 92 (contributor 92):
  - A later round counts only its possible attempts too (`min(2, order.size() - at)` per later round, not a fixed
    2): the re-check's "plus `later`" read as attempts still possible, so a rf-1 statistics part gets half, not a
    third. A node asked for several slots takes the most any of them can still make, so a slot with a fallback keeps
    its time.
  - replace_attributes' deadline has no default (one shape, as round 91's compile): index_delete (N-b) and the schema
    move pass their own `lookup_budget`, unchanged.
  - The async allowlist row for ShardMap::blocking follows round 91's wait_until (in the set; it failed job
    261215-050915-c563ac alone).
  - Item 4's schema_record and reachable failures are load: no fix.

- Round 88 (contributor 88):
  - The placement count is waited in `open_port`, after `SchemaMoves::hold` in the same token-create gate (one 503
    path, one bound, both before the `open` marker), not inside `ClusterSchemas`: placements are the cluster server's,
    and a server with no schema moves (a test, or after the manager unsets it) still needs the wait. If the re-check
    wants it inside `SchemaMoves::hold`, it is a move of the wait, not of the count.
  - The count's guard lives in the placement's `done` (copied into every continuation of found_all), so it ends with
    the last one, not at the answer: C2(c)'s founds and backoff timers are covered without a ShardMap-side counter.
  - `task::cancelled` answers `unavailable` (ReplicaResult carries the status); found retries any non-ok answer, so
    callers see no new behavior beyond the status text.
  - RunningNode in test_index_delete_node always passes `--cluster-port` (a free port) and `--no-multicast`: a token
    create in a closed node's case would otherwise bind 9880 and announce.
  - The C5 widenings (dial completion, writer posts, a part's null exception) and N28's two get no test: no
    non-std exception is reachable there today; recorded in Doing 88's class table.
  - `Detached` at the catalog shutdown (pool.cc) keeps its terminate: the catalog's, outside the cluster class (C5).

- Round 86 (contributor 86):
  - The N20 test requires completion (write, create and DELETE 2xx after a closed node's quiesce), not only
    "completes or touches nothing": option (a) is the ruling, so a refusal there is a regression.
  - `Server::quiesce` clears readability under the swap's exclusive hold and quiesces the node outside it: the
    control socket is joined first, so `cluster` cannot change; a closed node's drain never loses the try-lock to
    the membership's stop.
- Round 85 (contributor 85):
  - N18's fails-without is the reviewed head itself (261214-180900-aa898c, 3 of 3 failed at Xapiand:b159c2c03), as
    the lead ruled: no new mutant.
  - The N13 DELETE after the stop now answers 503 at the resolve ("did not answer the shards"), before `run`; `run`'s
    own unknown check stays as the guard for a request that resolved first. The N13 test still checks 503, files kept,
    no intent, and the restart's reads.
  - The control route's "open, no running node" 503 has no test: the state arises only after a failed `open_port`
    (marker written, no node), which no test can induce without a fault hook.
  - An unknown index in a fan-out is a failed slot (named in `_shards.failed`), not a whole 503: A3 names a lost shard
    in `_shards.failed`; a search with every index unknown already 503s at the resolve.
  - master merged (docs/design/compatibility.md, site/, campaign files only).

- Round 78 (contributor 78):
  - The tombstone lives in the record's attributes (Xapiand's bytes), not strata's leave rows: the leave rows need
    the strata pin move (91 commits, completion bump, speed gate: D192's planned move), and the lead's (a)-(d)
    prescribe a tombstone in the record. The doc's Limits name the move: leave rows' `retire` replaces the holder
    list then (a removed holder never acks until that lands).
  - A closed cluster of one (no cluster port) and node-local indexes keep the local delete under the gate: no
    other node exists, so neither R1 nor R2 applies; the record goes last as before.
  - The coordinator waits for its nudges (5 s each, concurrent) before the 204, so with every holder up the index
    is gone everywhere at the 204 and a write right after creates it anew; (c) holds since the commit came first.
  - src/database/index_delete.{h,cc} are outside the file set (already changed on this branch); the lead's
    assignment names them. Lead: add them to the set.

- Round 77 (contributor 77):
  - The probe's code went in right after its lifecycle table (Xapiand:d4ad4b056) without stopping for the design
    check: the lead's round 77 message prescribed the mechanism (a probe, one mechanism, closed this round). The
    table is there for the lens; the lead may still send it back.
  - The probe is a fixed 1 s interval with a 1 s deadline, not a backoff: the bound stays two intervals, and a
    down node costs one dial per marked node per second at each marking node. A removed node stays marked and
    probed (its dials fail at once); clearing marks on directory removal is left out as not needed for correctness.
  - `ping` is a new rpc method (0x58530011) rather than reusing `directory` (whose answer grows with the cluster)
    or `keepalive` (whose handling at the root leader records liveness).

- Round 70 (contributor 69):
  - A group's chore is a device lane: its threads allow blocking for their life (engine::BlockingAllowed in
    src/cluster/groups.cc), not a per-site exemption. sync.h's comment on BlockingAllowed still describes only the
    reactor exception; sync.h is outside the file set, so it is left for the lead (a named lane marker there would
    read better).
  - GroupChores serves every open group, lone voters included (one mechanism): their refreshes and reclaims move
    from the work pool to the shard chores (2 by default). Not measured; a single-node write+read load at the chain's
    end says whether the chores count needs raising.
  - prepare stays on the turn's holder: it runs only at a leader past its ready point (the table's row); a lead lost
    between ensure_ready and prepare is a hunt row, not fixed here.

- Round 63 (failover), contributor 62:
  - The coordinator answers a creating write at the founders' quorum (join-leave.md step 3 as written) and stops
    retrying the founders still owed: the next write's place calls them again, so a down voter costs each write one
    in-flight `found`, not a 10 s chain of retries.
  - Membership feeds the router's reachability: the root leader's liveness transitions (suspect/down -> gone, up ->
    heard) and a node's own standing leaving up (its root leader -> gone). A node in no group with a stopped one
    otherwise never hears it gone.
  - The routing test's failover bound is 10 s from the SIGTERM to the first landed write; each answer must come
    within the client's 10 s.

- Round 62 (routing's third fix round), contributor 61:
  - A pending joiner's replica is never created by an open (a wake, a read, a write, a drop's pin): its index is its
    leader's install (join-leave.md). A founded replica's is created by its first open; a drop of a founded,
    never-opened replica therefore creates the empty index and drops it, as a create then a delete does.
  - Reachability lives in LeaderHints (the router's own state): a node the transport reports gone is skipped as a
    first or untried target until any answer or refusal from it; a redirect naming it is followed. Its set holds at
    most the directory's nodes. ShardMap's `up` stays as it is (the directory's view, unused at non-leaders).
  - A not_leader with no hint tries the next untried replica (within D8's two attempts) instead of answering 503 at
    once: the replica asked may have just woken and know no leader while another does.
  - Writes at the leader as last heard go through route_write, served in process (the relay), instead of in place:
    the lone voter and a read at a holder stay in place. Cost (one more pass through the view) to measure.
  - The ready point's term check reads the driver's state on the group's loop (one hop per clustered write); a
    LOCAL lone voter skips it once ready, since its lead never moves.
  - The leadership-moved check: the ready point holds for a term only if this replica led in the same term before
    and after its barrier; otherwise NotLeader (a retry).

- Round 56 (the coordinator), contributor 57:
  - The coordinator is a ShardMap member (it owns the root calls, the client and the home loop), not a new file.
  - This node's founds run one shard after another in shard order, other nodes' in parallel: a crash at a
    shard's step leaves the shards before it whole, which test_node's kill-at-each-step restart checks.
  - found_replica fires `create_step("recorded")` once the record names the shard, as the open's found does, so the
    kill-at-each-step test still kills at every step now that the coordinator founds before the open.
  - The open's found keeps `record_index` (create-or-answer): every write path runs the coordinator first, so it
    answers the coordinator's record. A shard the record lacks still founds LOCAL (an open that no coordinator ran
    before: none on the write path); test pools' records answer one empty founding, which stays LOCAL.
  - The rf check reads the directory's size, leaving nodes included, and only when no record exists, so a node
    lost later never refuses writes to an existing index.
  - Known limits, for the routing round: a drop at another node leaves this node's `placed_` stale until the
    root epoch moves (a recreate here would skip the founds; the open's found then reads the new record); every
    writable resolve posts once to the home loop.

- R96 (S7): a damaged `removed` or `admission` stops the start (EX_CONFIG) naming the file; it does not fall back
  to the next directory. The file exists to refuse a retired node before any root answers (S1, start alone), so
  ignoring it reopens S1's first-use window, and the state directory's other files (identity, admission) already
  fail closed; removing the file is the remedy, the next directory saves it again (cluster-membership.md).
- R95 (round 55): a create killed past the root's record leaves the record; start neither erases it nor founds
  from it (D8, D5), and the create's retry founds the replica. test_node's kill-during-create check holds
  records ⊇ disk, the extras unanswered and resumable, not records == disk at the restart.
- R93 (round 48): the rebuild lives in replica_list.{h,cc} (`rebuild_replica_list`), the CLI in opts.cc beside
  `token` and `node`. A damaged marker or a second path naming a listed group is left out and printed; the rebuild
  still writes the list and exits 0 (one bad marker must not keep every other index unlisted).
- R94 (round 48): the swap is not atomic (no portable directory exchange), so a cut between its renames leaves
  `<dir>.old` and no list; a start refuses that (ReplicaList::Damaged, EX_DATAERR) naming the rebuild, instead of
  making an empty list. The rebuild's walk is the one directory walk left in src/database: if Q7's no-walk extension
  is approved, it must exempt `rebuild_replica_list` (offline, never at a start).
- R88 (round 47): the list lives at `<journal>.replicas` (`.xapiand/groups.replicas` on a server), beside
  `<journal>.deleted`, so each journal (tests' too) has its own list and a reserved name the pool refuses as an
  index path. A new list is made in `<dir>.tmp` and renamed, so a crash leaves none or a whole one.
- R89 (round 47): a start does not open a `live` entry's group row; the index's open creates it as before (L-T2:
  no marker read, no open). `promote` (pending to live) keeps an in-memory set of owed groups, so a reopen pays no
  list IO.
- R90 (round 47): a checkpoint publishes covering the journal's whole sequence (the journal refuses anything
  else), so it encodes with no lock, then takes the writer's role and merges the changes made meanwhile in one pass
  over the slots (their paths appended); the next full encode drops unreferenced paths.
- R91 (round 47): found makes the index's directory chain itself (after `put pending`), also on a resumed found,
  instead of the catalog's resolve before it: L3's order, and a cut that lost `strata/` after the marker is made
  whole again.
- R92 (round 47): L-T1 is two sweeps: the faultfs power cut (marker-first, tombstone-first) and the kill sweep with
  the list flushed at each step (erase-first, which needs a `files removed` step after finish_dropped). L-T3's
  torn-tail mutant has no Xapiand site (the journal's recovery cuts the tail); only corruption-skipped is a mutant.

- R87 (step 5 design): the drop note (R84) folds into the replica list's `dropping` entry (L8): one durable fact,
  one list; `<journal>.deleted` keeps the moved files and intents. `put live` and `erase` are written unwaited (L3):
  start checks every pending and dropping entry against its marker, so a lost one costs a marker read, never a
  wrong keep. Lead may overturn L8: then the note stays and the list carries pending and live only.

- R86 (round 45): the Chore waits for its own thread at construction instead of the task library changing
  blocking_scheduler (its runs_here() documents "the constructing thread until a drive()"): the contract is the
  library's, the misuse ours. A fetch hook dispatches to its loop (inline there) rather than strata calling it
  on the loop: strata's contract names no thread for the hook. `node_of` refuses off its loop with a logic_error
  (a TLS lookup per send), so an off-loop caller fails loudly instead of racing.

- R85 (round 44): async_check's new hits get rows or notes that name them: `closed_mtx_` moved from shard_group.cc to
  pool.cc (its row moves), a row for the `namespace fs` aliases (no call), one for the drop note's reconcile
  (finish_drops, finish_noted, dropped_io, remove_note), the drop row's note names move_files and finish_moved,
  main.cc's `.xapiand/journal` stat its own row, and Groups' open_mutex_ row names holds, delete_group and
  chore(group) from the catalog's WorkPool chores and the start's reconcile; shard_group.cc rows whose hits left
  (thread.join, sleep_for, the moved fs rows) go. index_delete.cc's two shrunk rows are outside the set: left.

- R83 (round 43, D8): a tombstone alone lets start finish the drop's steps (move, rows, files) without the root's
  scan: the crash table's tombstone row ("never opens; finishes the steps"), and the tombstone is written only
  after the drop is decided (today after the root erased the record). The tombstone's removal still follows the
  files, as built, until D7's scan gates it. Lead may overturn: then start keeps the tombstone and files until a
  scan answers, and the index stays not_available meanwhile.
- R84 (round 43): start finds a half-dropped index from a note in `<journal>.deleted`, not from a walk (no-walk)
  or the root (the record is erased first). One small file per drop in flight; it also lets start remove the
  tombstone. A torn note (no newline; with the note synced before the tombstone, only where a sync persists
  nothing, D177's macOS plain flush) is logged and left: its tombstoned index stays not_available. Not chosen: the delete intent (a pool drop without index_delete::run, T1's, has none; its path
  needs the shard keys' markers) and the open finishing the drop (a marker read on every cold open).
- R76 (D6, round 39): start does not yet store every marked replica: at rf 1 no peer sends a frame, and the walk
  over millions of markers at start wants its cost measured with step 5's replicas. Open groups are stored at open
  and stay stored when closed. Lead may overturn: it is `Groups::keep` over the pool's index walk.
- R77 (D6, round 39): the pool installs no wake hook yet: a wake needs group -> path, and a per-group path in memory
  breaks N1's budget. Groups calls `on_wake(group)`; step 5 picks the lookup (recommendation: an on-disk index
  written at found, or the root record's path for replicated groups, which are the only ones peers send to).
- R78 (round 39): a group no record names (node-local index, no root, or a record naming another node) is this
  node's own: id with the top bit set, cluster XLOCAL, member 1. The last case keeps today's local copy until step 5
  routes writes.
- R79 (round 39): the closed records (consensus's closed state, a reopen without election) stay in memory in the
  pool for groups closed in this process, as ShardGroups kept them; not part of T12's stored set.
- R80 (round 39): the strays move (directories found inside `.xapiand/journal`) went with ShardGroups; no release
  wrote that layout. Groups keeps `engine::strata::posix_io_options()` for its host; the root's records' own
  `FlushMode::full` (B41 Q2) is not changed here.
- R81 (round 39): a TLS-off build no longer links (the pool calls cluster::Groups); D189 removes that build
  (task tls-required, not merged yet).
- B55 (lead, Xapiand:e4a856e23), on R82 and the half-dropped index: R82 stands (an empty `.xapiand/groups` opens
  no group). The half-dropped index goes to step 4's start reconcile, which finishes the drop; T1's sweep extends
  to that cut, with its mutant (Next for step 3, item 5).
- R82 (round 42): "the copy opens no journal host" means the host's open (turn logs, the delay before a hello),
  not the directory: `set_groups` makes it empty at start for J1b's identity, as set_journal made
  `.xapiand/journal`. The admission and leader_changes copies check the directory holds nothing. Not chosen: a
  pool that makes no directory, which needs J1b's another-spelling refusal for a journal not yet created (a
  symlink to it, a case-folded name). Lead may overturn: then the pool resolves the journal's identity at each
  miss and J1b's test spells a journal that does not exist yet.

- R73 (D1, round 38): the manager owns `Groups`, but its host does not open at construction. M7's process tests
  (A11: "the copy opens no journal host", test_cluster_process.py:976 and :1051) require a refused copy to create
  no `.xapiand/groups`, and B46 keeps a8299fc43's open-at-membership. One path: `Groups::open()`, from the Node at
  membership or from the first hosted group. Step 3's start (D6: store every marked replica, open none) fits it.
- R74 (D2/N2, round 38): the refusal keys on strata's fence plus a host row for group 1, not on "the host holds
  group 1" alone: from step 3 a shard group is group 1 (placement's first id), so a bare group-1 check would refuse
  every node holding the first index. A crash between the root's incarnation file and its group row leaves records
  without state, which strata does not fence, so it is not refused.
- R75 (T6's mutant, round 38): "a Node-owned host" is modelled as Node::stop also stopping the Groups (the host's
  lifetime ends with the Node, as before D1). T6 exits 1 at once when the host closed with the Node, since the
  stand-in cannot be closed after.

- B42 (Xapiand:a8299fc43): a hosting node opens its journal host in the background once it is a member, not at its
  first hosted group. M7's rule is "nothing opened before admission"; it still holds (admitted, or listed without
  admission). Cost: each hosting member writes its turn-log segments once at admission, which every member of a
  cluster of three or more needs anyway (the root's replicas, B38's shard groups).
- R69 (B35 (a)): the pool records an index with one shard at rf 1 (`ShardMap::record_index`); the record names the
  path, and B4's write path places its shards from the settings. Node-local indexes (a `.` segment) are never
  recorded. Order: directory, then record (a kill between is healed by (d) at the next start); delete: record, then
  files (the intent reruns both).
- R70 (B35 (b)): an expansion's work bound counts the recorded names read (cap + 1 asked per prefix, 400 past the
  cap), the "index names" work; the root answers at most `limit` paths so an RPC answer is bounded. Prefixes that
  extend another's are not read again.
- R71 (B35 (d)): registration runs at every start, before the HTTP listeners: one `paths("")` read and a create for
  each index on disk without a record, so it costs one read when nothing is missing; root silent 30 s: logged, the
  node serves, the next start registers.
- R72 (B35 (a)): a closed founder runs a `Node` with no cluster port (A7's "binds only the HTTP port", no datagram)
  so the root exists on every node; the first token swaps it for an open one.

- R68 (lead's design check of "Whom a node asks", 2026-12-01, approved with C1): (1) every "asked at once"
  is a hurried ask through `hurry` alone, at most two a tick across every row (the seed's first keepalive moves
  into it); test `leaders_crossed`. (2) The check: `nobody` IS reachable with members known (a replica that stops
  leading, e.g. a removed leader with no seed; an answer of none from the only other member), so its tick takes
  members and seeds by turns, members first. That row replaces fix (a)'s step-down special case: the step-down
  leaves `nobody`, whose row runs in the same tick. Two joiners that found each other still reach the seeds every
  other tick.

- R67 (B8): `nodes` is a snapshot published by the home loop, not a hop to it: a GET / never waits on a cluster
  loop, and no handler can be stranded on a stopped node's io_context (the manager stops and drops the server
  before the HTTP side drains). The view's `leader` is the root leader this node knows (membership's), so the
  checklist's "all agree on one leader" reads each node's own view. Names ride the directory answer rather than
  a second lookup at the root leader.

- R66 (A10 step c, cold): whether a root leader exists is membership's view (a root leader answered within the
  suspect window: `standing`), never the replica's Driver: consensus keeps a dead leader's id until an election
  succeeds and a closed record reopens naming it. A boot sends `cold` before its admission or while no leader
  answers it; a follower answers from its applied copy only while its standing is not `up`; the leader answers
  from its records, `wait` while another admitted boot of that node is heard. The gate passes a peer on this end's
  own judgment (a `cold` it accepted, or the directory's admitted boot), not on the peer having accepted this node
  (Next's "either end"): that the peer accepted us says nothing about the peer, and a stale backup's answer could
  open its own frames. The table's row already said "this voter accepted". So two voters with one lagging copy
  elect only with the third (cold_lagging starts node1 last).

- R64 (B4, msg-5): the pin move also moves task (477a7d3), completion (834bbbd) and allocators (51da477) to the
  pins consensus 901b677 and journal cf2bebb build with, since our earlier declarations win over theirs; faultlab
  and reactor stay (tests-only there).
- R65 (A10): `Cluster::settled()` waits for the event (every node applied the root's member list), not a quiet
  second; its only caller is `root`.
- R62 (A11, leader_changes): the hot copy is of the node holding no root replica, so the test isolates the
  election's heard rule; a root voter's hot copy opens its replica before admission (the table's "start with
  `.xapiand/root`" row), which is `cold`'s case. The copy's 3 s bound cannot hold from its start across a leader
  kill (the election and the discovery come first); A11's 3 s stays measured in `admission` (stable leader), and
  leader_changes' bound is to be restated when it is registered.
- R63 (A10, A11): the membership asks the next member at the first missed keepalive, not the second (the design
  table's "asks the next member at each missed keepalive"); a slow live leader costs one extra RPC, since the
  member answers the same leader.
- R60 (A10, A12): the concurrent-leave guard's test at three voters is `cluster_server_departure_voters` in process
  (test_cluster_node's Cluster with replicas), not test_shard_map's harness; its control is `check-then-mark`.
  `committed-view` cannot fail it: each prepare runs after a read index covering the previous commit, so the pending
  list is empty in practice. The pending view stays as the guard for a read index that does not (B24's table row
  amended in the note).
- R61 (A10 step c): `peers` lists the other members only (never this node's own address) and is rewritten only when
  the list changes; a failed save is retried at the next directory. The process test keeps each node's cluster port
  across its restart (a saved address names a port).
- R59 (A10 step a fix, A11): the journal host opens with the first hosted group, not at `Node::start`. Cause of
  step (a)'s admission failures: the host's open (120-640 ms measured) sat before the first hello, pushing the hot
  copy's exit past 3 s under load, and the copy opened a group's journal (A11: "opens no group"). A node with a
  saved root replica still opens it before serving; whether a hot copy of a root voter may (cold start) is step (c)'s
  `cold_check`.
- R57 (A10 step a): `Groups`' journal is `.xapiand/groups`, not B24's `.xapiand/journal`: that directory is the local
  write path's own journal host (`JOURNAL_DIRECTORY`, src/database/shard_group.h), and two hosts cannot lock one
  directory (the process tests failed `lock journal directory`). B4 merges them when shard groups move onto `Groups`.
- R58 (A10 step a): one chore thread per `Groups` for every hosted group's apply and checkpoints (the root alone
  today); B4 decides whether shard groups need a pool.

- 2026-12-01: master's engine::TermStatistics (shard.h, one shard, 32-bit df) and the search's per-index sums stay two
  types: the sums are 64-bit since they can pass one shard's doccount. Mine is renamed `IndexTermStatistics`; shard.h is
  outside this file set. Unifying (shard.h's df to 64 bits) is the lead's call if wanted.

- R53 (A12): a retired node's record stays `retired` (strata's `remove_node` is not used): its id and pin are
  never reused, and a join by its key is refused `retired` before any token check.
- R54 (A12): the leaving node saves its marker before it asks `retire`, and exits once the marker is saved
  whether or not the answer arrives (its pin may be dropped first); the leader retires a leaving, drained node
  once it is down, so either order ends retired. A crash before the marker leaves it leaving, resumed at the
  next admission.
- R55 (A12): `node remove` needs `--force` for any node not `down` in the leader's table (suspect included).
  `up` in the root command means that.
- R56 (A12): the data directory is emptied by the manager after its join (indexes closed), everything but
  `.xapiand/cluster/retired`; a crash before that leaves the data and the marker, and the marker alone
  decides a restart.

- R51 (B17): the offer's save runs on one writer thread the Node owns, not a WorkPool worker: the cluster
  libraries and their tests link no WorkPool (it brings the server's trace header and objects), and one 20-byte
  rename per start or hour needs no pool. Same property the ruling asks: no file write on a loop.
- R52 (B18): the retry's end is asked for by a keepalive exactly 2.5 s after the first refusal, not at the next
  tick, so the exit lands at ~2.55 s instead of up to 3.0 s plus teardown; the boot still ends only on a
  `duplicate` answer at least 2.5 s after the first, so a supervisor's restart is never ended by the timer.

- R48 (A11): a member passes a hello whose directory version is newer than its own and starts a fetch, instead
  of refusing it until fetched (B14's table said "fetching first"): the newcomer's own dials check members
  newer than itself, and a refusal cuts the link it would fetch over (node 2 was never admitted that way). A
  replaced boot reaching a member still behind is ended by the leader's answer to its next keepalive (C1).
  Table row and note updated.
- R49 (A11): timing clauses rest on unit cases with an injected clock (`retry`, `duplicate`); the process case
  orders events (log lines, the admission file, SIGSTOP/SIGCONT) and only reports the copy's measured exit.
- R50 (A11): a clean stop's `release` (B14's table) is not built this round: no single-root clause needs it (a
  restart within 2 s of a clean stop waits out the window as a killed one does); it goes with A12's leave.

- R47 (A11): the admission step rides the keepalive to the root leader (its `admitting` flag and number, the
  answer's outcome), not a method of its own: the keepalive already finds the leader with one redirect and carries
  the boot, and C1's `duplicate` arrives on the same answer. One exchange, no relay to duplicate.

- R44 (A14): the join pool's values live in Xapiand (`join_limits()`), equal to consensus's defaults, so the caps
  are named where the node is configured and a wiring mutant can fail them; the test checks each by what joiners
  get, never the options' values.
- R45 (A14): "killed after the root commits" is tested by cutting the killed joiner's directory back to the key
  alone, the exact state such a kill leaves, instead of timing a kill against the commit, which races the answer.
- R46 (A11): the admission wiring is a state machine across the root, keepalives and hellos; its lifecycle table
  goes to the lead's design check before code, as the rules ask of a new mechanism's state machine.

- R40 (M4): the membership routes are not routes of the HTTP server at all; it answers GET and DELETE 404 and POST
  405 (its method check comes first). The test accepts 404 or 405 with no token in the body: no HTTP path reaches them.
- R41 (M4): a token join dials `--seed` only; multicast stays a member's seed source (Q7 (b)). A token with no seed
  is refused at once naming the cluster ("no seed to ask"), never founding.
- R42 (M4): a founder opens its cluster port at its first `token create` and at every start after (the `open`
  marker in the state directory); a joined node always opens it. `token create` on a node that does not lead the
  root answers 503 naming the leader (no relay until root replicas exist, B10).
- R43 (M4): `token create` prints `XAPIAND_TOKEN=<token> xapiand --seed HOST:PORT`, the environment form, since
  other local users can read arguments; the token is printed once and only there.

- R36: a node record lists its HTTP address only when it has one (strata's node record refuses an empty address);
  readers take `addresses[0]` as the cluster port, so the order is unchanged. The state directory a founding
  writes is made by `found_cluster`, as consensus's `Joined::save` makes a joiner's.
- R37: the retry path stays as built (a recorded key pin answers its node without the token): only that key's
  holder can pass the issuer's CSR check, and a different key with a spent token is refused `used` (the test's
  `fourth`; control retry-any-key).

- R30 (B9): the suppression is `called_from_lib:libcrypto.so` as the owner wrote it, and `libcrypto.*.dylib` under
  `__APPLE__` so the local TSan jobs load it too (same library, macOS's file name). It compiles only under TSan
  (`__SANITIZE_THREAD__` or `__has_feature(thread_sanitizer)`), into every `xapiand_cluster_test_*` binary.
  Caveat: macOS's TSan defaults `ignore_noninstrumented_modules=1`, which already ignores libcrypto's
  intercepted calls there, so the local 20-of-20 shows no regression; CI's Linux TSan is where the race was.
- R31: the root epoch is the root group's applied index at the leader's last read (every root command moves
  it, an election's entry too); a node takes it only from the root leader's own keepalive answer and drops its
  whole placement cache on any change (`!=`, not `>`). Absent indexes and path lists are never cached.
- R32: the placement cache holds at most 65,536 records (about 100 bytes each at rf 3: under 8 MiB); a miss
  is one RPC. A node asks the leader membership knows and follows one `not_leader` redirect (D8's bound).
- R33: `ShardMap` replaces `RootShardMap`: one type on every node, reading the records at the root leader and
  asking it elsewhere.
- R36 (M4): the cluster record (CA certificate and key, tokens) is the root directory record's `attributes`, strata's
  slot for it (M1, M8); tokens keep the secret's SHA-256, expiry, a `limited` flag with uses left, `revoked` and when
  they died; at most 1,024 kept, dead ones dropped a day after they died, at a mint (a joiner holding one hears why).
- R37 (M4): the founder also saves `ca.key` (0600) in its identity directory and hands the record to `Node` as
  `founding`; `Joins` writes it once the root leads (a no-op once a CA is held), so a crash before that write loses no
  CA. Removing `ca.key` from the founder's disk is M8's.
- R38 (M4): an admitted id is at least 2: node 1 is the founder's, which may not have recorded itself yet.
- R39 (M4): a wrong secret answers consensus's `token` fault; `expired`, `revoked` and `used` answer `refused` with
  that reason (consensus's faults name no expiry); the joiner exits naming both.
- R35: B9's rpc teardown reports are (b), TSan's lost socket edge, not a product lifetime bug; fixed in the
  tests' teardown order (Pair stops its hosts first; test_placement's Loop outlives the nodes), the suppression
  unchanged (narrowing is B11). No mutant branch: CI does not run mutant/**; runs 46539979540 and 46554746318
  are the A/B.
- R34: "after the root moves" is tested as the root leader's restart (node 1 stopped, then started): the root
  is a lone voter on node 1 until M4 places its replicas (R24), so it cannot move to another node yet. The
  client follows whatever leader membership names, and the epoch moves on the new term's entry.

- R27: a create of an existing index path answers the record it has, whatever shards and rf it asks: two
  nodes creating one index on first write agree on one placement. Reads answer only at the root leader after
  its read barrier; elsewhere they answer none (the RPC and cache are Next 2).
- R28: a shard's group is founded by its recorded voters with one configuration id per incarnation (`G`, the
  group id, the incarnation's low 56 bits); learners and witnesses open as joiners and are added by
  placement-repair's membership change, since consensus admits a new member only as a learner.
- R29: `paths(prefix)` answers string-prefix matches sorted as strings (`twitter`, `twitter-a`, `twitter/user`),
  as `StaticShardMap` did, not the records' key order.

- R23: Node's start and stop block the calling thread (the root's election, drains, loop joins) and run on the
  server's main thread only, before the loop and in `join()`; the async check's rows say so (B7).
- R24: until the token join places the root's replicas, the node whose certificate names id 1 holds the root
  group (a lone voter in `.xapiand/root`): ids come from the root's counter (M1), so 1 is the founder's; nodes
  2 and up join through `--seed` or multicast. The cluster id is the URI's 32 hex digits (M1's 16-byte id);
  any other URI is refused at start (`EX_CONFIG`), naming it.
- R25: cluster events log at forced notice (as the listening lines), so a default-verbosity server shows joins,
  directory versions and `down`.
- R26: the cluster port binds `--bind-address`, else the detected node address, which it also reports; one
  address for both until a separate advertise address is needed.

- R19: the root group is a lone voter on the node given a root directory, its own journal host (not the shards'
  `ShardGroups`, which is `src/database`'s), syncing in `FlushMode::full`: node records are rare and are the
  cluster's identity. A node record's addresses are the cluster port, then the HTTP port; the directory record's
  strata version is the directory's version; `retired` nodes are no members. A known node is updated in place;
  a retired one refused; an unchanged one skipped (no write).
- R20: a node's own liveness counts only the root leader's answers (an answer whose leader is the answering
  node): every member answers keepalives, so another member's answer naming a dead leader proves nothing.
  `up` to `down` always passes `suspect`.
- R21: another CA's node announced by multicast is refused `tls`, not `unpinned`: the transport's handshake
  verifies the chain against the cluster CA before the pins see it (as `test_node refused` already shows).
- R22: `tests/cluster`'s server library sets `COMPRESSORS_EXCEPTION_HEADER="msgpack_exception.h"`: strata
  pulls compressors, whose own and Xapiand's exception headers both clash with msgpack's located exceptions;
  msgpack's is the same `Error` and `THROW`. The directory drops the root's compressors definition with R8's two.

- R16: under D149, a node with a CA-signed certificate joins by its first keepalive: the root leader
  records it (cluster port, the pin its first join recorded) and every node pins it from the
  directory (M5), so only the node it first contacts trusts the CA alone. The token exchange (M4)
  replaces how a node gets its certificate, not this path. The keepalive's node is the caller's
  certificate's, never the body's; the reported cluster port is trusted (trusted-cluster model).
- R17: every node answers `keepalive` and `directory` from what it applied, so any member names the
  leader; a missed keepalive to the leader, `suspect_after` (2) times, moves to the next member in the
  directory, then the seeds. The directory answer is whole (not changes since), at most 16 MiB: about
  200,000 members at 80 bytes each; changes-since waits for the root's records.
- R18: a directory pin that differs from the one recorded here wins: the node is removed and admitted
  again with the directory's pin (M5).

- R15: `tests/cluster` sets `CMAKE_NO_SYSTEM_FROM_IMPORTED`: on this host the compiler adds
  `-I/usr/local/include` (Homebrew's OpenSSL 4.1 headers) ahead of every `-isystem`, so OpenSSL::SSL's
  3.6 headers lost and consensus's `admission.h` called `ASN1_STRING_get_length` (4.1 only), which
  libcrypto 3.6 lacks. Hazard for the lead, not this quest's: master's `XAPIAND_OBJ` compiles its TLS
  code against the same 4.1 headers while linking 3.6 on this host; it links today only because it
  calls nothing version-gated.

- R13: one consensus in the build, strata's pin (consensus:6e1122cc), replacing this branch's
  consensus:e1f249d declaration (which came after strata's and was ignored). `CONSENSUS_TRANSPORT` is set
  before `FetchContent_MakeAvailable(prospect)`, and reactor's declaration moved ahead of it, so
  consensus's own reactor pin (ab69cf26) never wins over Xapiand's (886131ba). The branch's completion
  and journal pins are dropped for master's newer ones; strata sets `COMPLETION_TASK`.
- R14: the router counts attempts, not redirects: two at most, whether the first miss is a redirect or
  a node that never started the call (no connection, expired, drained, overloaded), which tries the
  record's next replica up. A node already asked is never asked again. `unavailable` and
  `unknown_group` answer 503 with no second attempt (an election cannot fix them within one hop). A
  failure after the server may have run is never resent (504, `unknown_outcome`). Every 503 carries
  Retry-After 1 s, the minimum election timeout. The hint table drops its lowest group when full
  (a dropped hint costs one redirect), rather than an LRU, since hints are an optimization.

- R12: membership's admission and liveness are built ahead of their wiring as pure code (no
  transport, no msgpack, their own static library), so they are tested now and the wiring only
  calls them. Timing: `suspect` at two silent 500 ms intervals and `down` at three (D6's "500 ms x
  3 misses"), so a 250 ms sweep logs `down` within 2 s (A4). The largest u64 number is `stale`
  (no offer above it). The admission control is an inverted job (`! ctest`), since `--fails-without`
  needs a criterion and M7's (A11) is not in the quest's A1-A6.

- R11: the cluster-check and no-walk reds are not this quest's code to fix now (the first is the
  check's command, outside the file set; the second is task `search`); the master merge is a plain
  `git merge master`, not `campaign land --merge-main`, which may land.

- R3: application failures ride the lane's `Error` frame (code 256 + Status, text), never a
  response body, so a stream that fails midway and one refused up front look the same to the
  caller; `not_leader`'s hint and `version_refused`'s range are decimal text.
- R4: an envelope is at most 16 MiB (Xapiand's largest buffered body, `search_service.h`);
  bodies and blobs are payloads, streamed, so the bound never caps a document.
- R5: `forward_write` and `get` relay the HTTP request itself (`Relayed`/`Answer`), so the
  serving node runs the handler a local request runs and `hops` carries D8's bound.
- R6: payload bytes that arrive before a handler sets its sink stay unconsumed, holding the
  caller's credit instead of extra memory.

- R1: the shard RPC carries its own version in every call's header (u16, the range `[1, 1]` now)
  instead of riding the lane's hello version (`Link::rpc`), which selects the lane's frame magic
  and is consensus's. A call outside the server's range is answered `version_refused` with the
  server's range, which the client names `PeerVersionRefused`.
- R2: method ids are `0x58530000 + n` ("XS"), so other users of the same host transport
  (consensus's own methods, Detent's fetch) never collide with Xapiand's.
- R7: completion is pinned in Xapiand too (d8b538c67, newer than strata's e49f288): journal 9e11713ed
  needs it, and its `completion::task` needs `COMPLETION_TASK` on before strata makes completion
  available, so the root sets it. journal is declared with no Xapiand include site, so
  `harness/pins_check.py` A1 now also lists journal (varint was already listed); the lead may
  prefer journal declared by strata at its next pin and the declaration dropped then.
- R8: `tests/cluster/CMakeLists.txt` drops the root's `MSGPACK_EXCEPTION_HEADER` and
  `RAPIDJSON_PARSE_DEFAULT_FLAGS` definitions in its directory, so the cluster code builds against
  `msgpack::msgpack` exactly as the library ships it (the build that was green standalone); linking
  `XAPIAND_OBJ` instead would pull the whole server into a decoder fuzz target.
- R9: the fuzz target adds `-fno-sanitize-recover=all` to the other targets' flags, so a UBSan
  report stops the run and leaves a crash file. Its oracle: a decoder returns a value whose
  re-encoding decodes to the same value, or throws `Malformed` (MsgPack-holding messages are
  re-decoded only: NaN never equals itself).
- R10: the hour is three 25-minute runs (75 minutes, seeds 1 to 3) behind a 60-second smoke: a
  light fuzz job is capped at 30 minutes including the run.
- Lead (2026-12-09): round 74's chain was submitted with `--slot xapiand-cluster-r72` as one quoted word, so ten jobs ran it as a command (exit 127): 261209-003249-d42372, -003250-6a73b6, -003252-a14140, -003254-fa47e4, -003255-9519db, -003257-e12721, -003259-b02894, -003300-6897c7, -003301-0ada6b, -003302-3fd52c, -003305-d2e2d3. Resubmitted with the same arguments: build 261209-004119-4dfc69; A3 004120-92a803; A2 routing 004122-b878f6, multishard 004123-cdb740, schema 004124-c1ff28, crash loop 004125-df8316; A6 004127-b534ff; A12 004128-387dd3; A15 ready_term 004129-ea6894, commit row 004130-38e6be, ready-point-once fails-without 004132-e6c909. Gates cluster 34aef5 and no-walk 0d1f85 passed at 33a804a4b; commit-row fails-without a004bb FAILs 6 of 12 checks as required.
  The ready-point-once fails-without 004132-e6c909 was skipped (it ran after the old failed ids); resubmitted as 261209-005806-0d8585. Round 74's chain at the resubmission: all 10 passed (build 4dfc69, A3 92a803, routing b878f6, multishard cdb740, schema c1ff28, crash loop of 20 df8316, A6 b534ff, A12 387dd3, ready_term ea6894, commit row 38e6be).
