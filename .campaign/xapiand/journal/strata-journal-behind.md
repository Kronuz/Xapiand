# strata-journal-behind: journal

State: ready for review
Quest: .campaign/xapiand/quests/strata-journal-behind.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Session 8 (2026-11-30), the lead's message: CI linux-asan-ubsan fails simulation_group_faults_5 with
LeakSanitizer at aa94bf0a (job 142277641780) and fb562472 (142081940463); main 98834302 green.
- Attributed (local, macOS x86_64 homebrew clang, CI's flags: Debug -O1, ASan+UBSan,
  detect_leaks=1): faults 5 leaks at aa94bf0a (3 indirect allocations: a propose frame, its spawn
  root frame, a started<answer>; the "TurnDriver::run" block is a pooled frame reused by the root);
  the merge base 98834302 passes. A probe (local only, not committed) found the second of two
  quorum waiters at index 8 on one replica: placed (8, term 1), lost to another leader's (7, term 3),
  then the same replica, leader in term 4, placed (8, term 4) before applying 8.
- Cause, product: group.hh `waiters_` was `std::map<cs::Index, pending*>`; pending::await_suspend's
  `waiters_.emplace(placement.index, this)` failed on the occupied index but set `linked`, so no
  apply, fence or close answered it (fail_waiters walks waiters_ only) and its task leaked. A real
  hang in production: that propose never answers. Latent since the waiter map; this branch's
  timing (D5, the gate, consensus deb12f7b's random Start nonce) reaches it, the base does not.
- Fix at strata:a16bd14f: `waiters_` is a multimap (as `readers_` already is); answer_waiter
  answers every waiter at the index (the entry's term gets the verdict, the rest superseded) and
  records `recent_` for unregistered proposals whether or not it answered one; ~pending erases its
  own entry. Class: every place that assumed one proposal per index: emplace (await_suspend),
  erase (~pending), answer (answer_waiter, plus its early return that skipped recent_), fail
  (fail_waiters, unchanged: it walks all). sim_test's lost() checks a write at a stopped node
  answered. Docs: replication-group.md step 5; CHANGELOG 2026-11-30 Fixed. Mutant
  waiter-per-index (the map back).
- Local rate (quiet light, ASan, LSan on): mutant 6 of 6 runs leak, fixed 6 of 6 pass. The
  lost() check alone did not kill the mutant (1 run, leaks off): the stuck write was abandoned at
  drain, not on a stopped node. faults 5 is not reproducible run to run (consensus's Start nonce
  comes from std::random_device), so the leak is the detector.
- Jobs at a16bd14f: 261130-175105-063ac8 (A2: ASan faults 5), 261130-175108-605431 (A2,
  fails-without: the same at aa94bf0a), 261130-175117-87379d (A2, fails-without: mutant
  waiter-per-index, ASan faults 5); suite rerun 261130-175120-72b718 (of 173b02); verify build-test 261130-175158-3b3d3e.
- 173b02 at aa94bf0a passed (exit 0): catalog and lifetime failed-open fixed.
- At handback: 063ac8 passed (exit 0, no leak at a16bd14f); 605431 running; 87379d, 72b718,
  3b3d3e queued. GitHub CI runs on the push of a16bd14f.
- 261130-160841-9b9c62 (exit 1) is the durability reviewer's W2 probe at aa94bf0a: the exit is
  the probe's own pre-restart check (it read P_H before the restart; durable_head() moves only at
  adopt). All four cases open on both restarts; the review closes it as V3. No strata change.

Session 3 (2026-11-25). Design review CHANGES at strata:786f7102 (D-1 blocking, D-2..D-8); the lead's
rulings (msg-1, below). Revised docs/design/journal-binding.md at strata:4c5536f7, pushed: D5 tracks
peers awaiting an install across flights, pins each checkpoint while one waits, retries a Busy
publication after the next release (D-1); make_pin and check_stage at the bundle (D-3, C7); D6 split
by refusal, marked owner default (D-4, D-5); D7's three pre-gate writes (D-7); States rows (D-6);
consensus:recover-gate as a value API with recover_refused (D-8); C5 with an install in flight and a
10% p99 threshold (D-2). Building D5 now.

msg-1 (lead, 2026-11-25), answered: the binding (D1-D4, D3's gate) approved; Q1 (a), Q2 (a), Q3 (a).
D-1: retry the pinning checkpoint after the flight's release, not pin every bundle; C2's busy case in
the probe's order; the model 1b8f9a installs at all 54 timings. D-4/D-5 owner default: index older
and a refused learner reinstall in place, journal older or another history on a voter refused and
replaced. D-2 C5 threshold; D-3 a learner check_stage case with a mutant; D-6, D-7 fixed; D-8 the
value API, exact signature (Contracts). Done: all in the doc at strata:4c5536f7; D5 builds here, the
gate and applied-term stay other quests'.

D5 built at strata:e084e32d, pushed (step 1). group.hh: fused checkpoint item (checkpoint_work: capture,
sync, commit or pin), `awaiting` peers across flights (cleared by Installed/CaughtUp/Removed/
LeadershipLost/Fenced, and by forget_awaiting at each checkpoint for a non-leader or a non-member),
pin_wanted, start_pinning/pinning_checkpoint (one at a time, counted as a task), the Busy retry
(releases_ counter, release_awaiter woken by install_released, fence and teardown). install.hh:
list_pin factored out of make_pin; make_pin refuses P_H != P_b; check_stage refuses a staged head
!= the bundle's position (install_failed). Found while making simulation_group_corruption pass: a
replica repaired by a requested reinstall checkpointed with epoch 0 while consensus's epoch had
advanced, so every later checkpoint was refused InvalidCheckpoint (the Driver reports any discarded
capture so); D5 made it fatal once that replica led. Fixed: reinstall_once keeps RepairCompleted's
epoch, the capture names it; dispatch forwards an unawaited RepairCompleted too.

Local (quiet light, macOS Release): group_install_bundle_test restart (6 cases: P_H = B after
activation; 0 writes past: B 7; 5 past: B 13) and busy (3 seeds: installs at 13 after 2 flights held
in the Sending order); group_install_test all cases; simulation_group_corruption ok; group suite 33
of 33 after the fixes below. Mutants killed locally: no-busy-retry (busy: never installs in 6
flights), pin-at-head (restart: never installs), stage-head-unchecked, repair-epoch-dropped (sim
corruption: the cluster never settles).

Jobs at strata:e084e32d: tests 261125-033043-326a1d passed (install-bundle, install, sim corruption, repair,
voters, journal-behind); the rest queued when this session ended.

Model (job adce3d's script .scratch/xapiand/strata-journal-behind/d5_retry_model.py over the
reviewer's d5_flight_model.py): 54 of 54 fixed timings install under the retry, 16000 of 16000
jittered learners. Worst 49 flights at rpc_timeout 40 ms and c = 2000 ms: the flights before the
pinning checkpoint's own duration elapses, not Busy losses (flights ~ c / (rpc_timeout + 1.5 s)).

Session 3, second round (lead's message after the first handback). Blocked on 6 answered: the file
set gained group-install.md, replication-group.md and bench/group/**; both docs now say the pin is at
the bundle (strata:0b3d0092). Blocked on 7 is filed in hunt.md by the lead (not this quest's).

msg-2 (lead, 2026-11-25), answered: the owner confirmed D-4/D-5 and Q1-Q3 (PLAN D183); the "owner
default" marks are gone from journal-binding.md (status line and D6's title, strata:16cc3dfd).
journal-replaces-wal lands first (D182); noted.

C5 bench (D-2), strata:63ff3773..888d24b5: bench/group/checkpoint_latency.cc, target
group_checkpoint_latency (and _base when STRATA_GROUP_BENCH_BASE names the merge base's
strata/group headers). Three voters on in-memory faultfs (world.hh), a learner whose fetches fail so
a peer always awaits an install and each flight fails after its pin fetch; every voter checkpoints
each 20 writes; a write's wall time runs from propose to its quorum answer. bench/group/ab.sh build
(light) then run (strict/exclusive: ABAB rounds, base-base the A/A). The device is memory, so it
measures the chore's CPU (D5's extra pin read and commit), not fsync. Local dry run (300 writes,
unheld, not evidence): base p50 90 us p99 787 us, fix p50 91 us p99 907 us; 15 checkpoints
published per side, 8 refused learner fetches, 0 installs. Smoke 261125-035701-f909a8 (strict) and
A/B 261125-040332-16209b (exclusive, after the smoke) queued.

Session 7, lead's message (c62cfd failed): group_catalog_test failed-open, "P_H = 0 (term 0) is
below the recovered log's base (4, term 1), last 4: the index is older than the journal", twice.
Not hunt.md's flake (that one says "two pins opened the group and failed: 3"). Attributed: base
strata:98834302 passes catalog and lifetime failed-open (job 261130-152247-a96b42); the head
928e595e fails both, deterministically (c62cfd; local repro: lifetime failed-open fails the same
way, base (2, term 1), last 3). Cause: both tests lose the index under a published bundle (P_b >
P_H = 0), the design's "index older" (D2), which the now-unstubbed gate refuses before Start, as
it should; the tests asserted adopt's text "P_b > P_H", the old site. No ordering defect: the
refusal fires before Start whether or not the group ever committed, and P_H = 0 is not the term-0
branch (it needs P_H > 0). Fix: both tests assert the gate's index-older refusal with its value
(P_H = 0 (term 0) below the base); group-open.md's index-older row, its example text and
replication-group.md step 1 say the gate refuses it (strata:aa94bf0a). Class: every test that asserts a refusal
text the gate now owns; git grep "P_b > P_H" in test/ finds only these two (install_test's own
`P_b > P_H` is its harness's, not the group's); local ctest -R '^group_' (Release, quiet light) at the fix: 27 of 27 pass, catalog and lifetime
failed-open included. Rerun of
c62cfd's command plus group_lifetime_test: 261130-155243-173b02 at aa94bf0a. Mutants at 928e595e
all killed (exit 1): 702335, a52fae, 380b3a, 356d6c, 887a3f, b575c9; aa94bf0a changes only the
two failed-open tests and docs, none of the mutants' targets.

Session 7 (2026-11-30): strata-applied-term landed (strata:988343021861). At strata:928e595e:
- Merged strata main (merge 65ea3668; CHANGELOG conflict: both entries kept under 2026-11-30).
- msg-3: the stub is gone. `applied_term_known`, its ungated path, mutants.py's
  APPLIED_TERM_STUB and the position check after Start (adopt's log_end) are deleted: binding()
  always reads (P_H, applied_term()), every write passes its entry's term, stable and
  leftover-stage run with no SKIP_RETURN_CODE. A marked replica still passes {} (W1, by design).
  The journal-behind-unchecked mutant targeted the removed check; recover-ungated replaces it for
  A1 (clean-stop, crash).
- msg-4: refusal() names a term-0 head at P_H > 0 first: "P_H = 3 (term 0) predates the applied
  term (the index was written before strata kept it); base (3, term 1), last 3; a replacement
  snapshot is owed: reinstall it, or replace this member". Test predates-term: a group's stored
  journal under an index whose head is P_H at term 0 (applied two-argument, as a pre-term build),
  opened 3 times: that text, never "another history", index byte-equal, journal equal to an idle
  restart's. Mutant term0-as-history removes the branch. (A first version used a closed journal:
  open 1 changed the table entry, Q1's exemption; the test now stops without close.)
- G1 (the review's only blocking finding): fix (a) built in session 6; its class is every accept
  entry besides H, which is only the stage boundary; tests leftover-stage and mutant stage-always,
  rerun now without the stub.
- Local (quiet light, Release): clean-stop, crash, missing, stable (gap 1 and 2, 10 opens each),
  leftover-stage (3 opens), sound (8 seeds), predates-term (3 opens, base (0, term 0), last 3) pass;
  mutant term0-as-history killed locally ("another history" text). Docs: group-open.md (E read in the gate, the four refusal
  texts), journal-binding.md (stub paragraph replaced by the built state), CHANGELOG.
- Jobs at 928e595e: tests c62cfd (A1, A4: every journal-behind case and the group gate tests);
  fails-without: recover-ungated stable 702335 (A4, done: killed, exit 1), clean-stop a52fae (A1), crash 380b3a (A1);
  stage-always leftover-stage 356d6c (A4, G1); create-over-head missing 887a3f (A1);
  term0-as-history predates-term b575c9 (msg-4). build-test (A2) is held until State is ready
  for review (`campaign verify` says so).

Session 6 (2026-11-30): the design check (durability review, "Design check (third round)")
confirmed the table with G1 blocking. Built at strata:fb562472:
- Gate: open() reads the binding on the chore before the hold and the journal: H = (P_H, T_H),
  plus a complete stage's S only when S.position > P_H (G1 fix (a)); a marked replica binds
  nothing. Gated `driver.recover(..., accept)`; `recover_refused` becomes group_fenced naming H,
  base, last and the remedy (journal older keeps "P_H = X ... E = L: the journal is older").
- D4: `none` with P_H != 0 (not marked) refuses before create; missing now checks no group in the
  table, the journal and index byte-equal.
- Every write passes its entry's term; the capture's empty transaction passes applied_term_ (W2).
- Stub: `applied_term_known<Index>` (requires applied_term() and apply(t, at, term)); false today,
  so no gate and the after-Start check stays; stable and leftover-stage exit 77 (SKIP_RETURN_CODE).
  mutants.py `applied-term-stub` overlays index.hh (term 1, memory only) so the gated path runs as
  a job now; recover-ungated and stage-always carry it.
- Found and fixed while building: reading the binding with a front chore item released the hold
  before recover, so Core's ranges applied before adopt (group_catalog_test bare-commit-crash
  segfaulted in drain). The binding now runs before the hold is set.
- A4's "every journal file byte-equal": each host start adds its own turn-log segment
  (l...-turns-N, 16 KiB) whatever the group does, so the test compares the journal with an idle
  restart's (a process started and stopped with no open), as consensus's recover_gate_lone does;
  index and volumes stay byte-equal. Local, stub applied: stable gap 1 and 2 refuse 10 times with
  the same P_H and E; leftover-stage refuses 3 times; mutants recover-ungated, stage-always and
  create-over-head (no stub) killed. Group suite 35 (2 skipped) passes locally.
- Docs: G1 condition in step 3, G2's repair loop (not built: every refusal throws), W1, W3 in the
  sweep, the stub paragraph; group-open.md's missing row and the gate note; CHANGELOG 2026-11-30.
- Jobs: tests 2da838 (A1), stub run 491bd7, mutants 7fbee1 (recover-ungated, A4), d623d9
  (stage-always), a83ea4 (create-over-head, A1).

Session 5 (2026-11-30), third round on the open's check (durability re-check: F2 open, F1 closed;
quest A4 new, lands after strata-applied-term). Before code, at strata:60c8ff00:
- Lifecycle table: docs/design/journal-binding.md "The open's lifecycle": steps 0-14 from the
  catalog's index open to the first append, reads, writes, where E and P_H are read, today vs
  gated. Writes before today's check: Store::recover (step 4), typed init (8), reclaim (9), Start's
  term, vote and NoOp (10); step 10 moves E, which is F2's erosion. Gated: only step 4 precedes the
  refusal, and it keeps the recovered state (D7).
- Sweep, every open path: group::open stored/closed/bounded (bounded loses the group in
  Store::recover, the journal's damage path); group::open none (create's bootstrap before E: D4
  refuses before create); witness::open (ungated by design); activate_image (no E, D5).
- Class: every write before the refusal. Its transitions and their tests once code starts: the
  gate refusal (A4, 10 opens byte-equal, mutant recover-ungated), D4's refusal before create
  (missing: no group after 10 opens), a closed group's refusal (Q1: state equal, bytes may change
  once), the stage boundary accepted (install resume still activates).
- N1 closed: journal_behind_test missing asserts E == 0 (5 local runs ok). N3: group-open.md says E
  is read after Start. N3b: the install-restart row is inside its table; a requested repair keeps
  its suffix.
- Plan once the table passes: a helper reads T_H via `index.applied_term()` when strata's core has
  it (requires check), else none: accept {} and today's check, A4's test reports skipped (exit 77).
  The A4 test is the reviewer's erosion probe (gap 1 and 2) opened 10 times.

Session 4 (2026-11-30, after the quota reset; the lead's message). Every job finished green:
- Mutants, each failing only its named case: no-busy-retry 247c98 (busy, seeds 77/3/11: "the
  learner installs", 6 flights); pin-at-head 178f63 (restart kill/power/close with 5 writes past
  the bundle: "the learner activates an install"; the 0-past cases pass); repair-epoch-dropped
  a58c2b (simulation_group_corruption manifest seed 1: "the cluster settles"); stage-head-unchecked
  eb5028 (stage-head: "check_stage refuses a staged head past its bundle").
- Probes passed at D5: b11e3f's install restart (9af144), 0ee55a's sim trace (14f397), 991b02's
  busy probe (d47653), 1b8f9a's model with the retry, 54 of 54 (adce3d).
- Reruns at 888d24b5: journal-behind af5eae, D5 tests e5c703, build-test e243ee; verify b6ba15 at
  e084e32d.
- C5: smoke f909a8 (strict), A/B 16209b (exclusive). Results in strata bench/group/README.md: p99
  median base 1931 us vs fix 2208 us (+14%), p50 97.2 vs 92.7 us (-5%). A run's p99 (its 20th
  slowest write) spans 1.73-2.72 ms on base alone, the A/A differences reach 0.43 ms against a 10%
  step of 0.19 ms: the bench cannot resolve 10%. The pairs still lean: fix above the base before
  it in 9 of 10 (sign test p = 0.02), median +0.27 ms. Honest cost: about +14% p99 (unresolved
  against the A/A), none on p50; likely D5's pin (every checkpoint while a peer awaits reads and
  CRC32Cs each pinned file), unmeasured. What would resolve it: 20000 writes per run over 10+
  rounds, first round dropped, and the no-learner A/B. Note to the lead: your read "inside the A/A
  noise" holds for the medians; the paired order says the cost is probably real.
- consensus pin bumped to deb12f7b (recover-gate, consensus main): strata:265e046e; the whole tree builds and the group suite passes 33 of 33 locally (quiet light); A1 reruns 4531ef and cac12a at 265e046e, build-test reruns at ready for review.
- The gate's accept list is not wired: see Blocked on 8.

Session 2 notes follow.

Session 2 (2026-11-25), design round after the durability review (CHANGES: F1, F2, N1-N4). The
position check at strata:31821753 is wrong twice: E moves (a refused lone voter elects at Start and
appends a NoOp, so the refusal erodes: F2) and an install lands P_H past E on purpose (F1). Design:
strata docs/design/journal-binding.md at strata:786f7102, pushed. No code this round: it needs a
consensus API (Blocked on 2), so the assignment stops at the design.

The model. The index's head is an identity, H = (P_H, T_H): the index and term of the entry strata
applied last, kept in strata's manifest with the applied position. The pair is sound iff the
recovered log holds H (its base boundary, or an entry at P_H of term T_H; consensus's own
`retains_suffix`): by log matching that says the journal's history through P_H is the one the index
applied. One comparison covers index older (P_H below the base), journal older (P_H past last) and
another history (another term at P_H). It runs in a consensus gate before Start, so a refused
journal never elects, votes or appends: every retry refuses the same way, and no term is issued
twice. An install pins strata exactly at its bundle, so the rule holds in every state.

Decisions (the doc has the alternatives):

- D1 H = (P_H, T_H) in strata's manifest (strata:applied-term). Lost: positions; a group term file
  (strata commits outside the group: catalog.hh:385-388; one more file per open); a metadata key
  (in the digest).
- D2 open rule holds(H). Binds: a complete stage for the recovered bundle, its boundary; else a
  damaged-marked replica, nothing (reinstalls); else H ((0, 0) held only by base 0).
- D3 the check in `recover`'s gate before Start (consensus:recover-gate).
- D4 the table holds no group and H != (0, 0): refused before `create`, nothing created.
- D5 install at the bundle: checkpoint = capture, align, sync, commit in one chore item; a pin is
  that commit (made while a peer awaits); SnapshotNeeded with strata past the bundle starts a
  pinning checkpoint and the flight retries after rpc_timeout; `check_stage` refuses a staged head
  that is not the bundle's boundary. Lost: the reviewer's F1 (a) (a floor, a second rule, a
  lone-voter clause).
- D6 a replicated member whose log does not hold H is refused, not repaired from the quorum: it
  lost entries it may have acknowledged and its votes; refused before Start it stays out of every
  quorum; repair = remove and re-add (installs). Under D5 no sound member has a short log.
- D7 a refusal leaves the index and set files byte-equal, the journal's state equal; journal bytes
  equal except a closed group's first recovery (reopens its table entry, journal.h:604-610) (Q1).

States (the doc's table has the index, journal and compare columns):

| State | Open compares | Outcome |
|---|---|---|
| clean stop | H = base (P_b, T_b) | opens; closed record resumes its term |
| crash with a tail; checkpoint plus tail | term at P_H = T_H (last >= P_H: strata applies only the durable commit index, core.h:1640-1644) | opens, replays from P_b |
| power cut, full flush | as the crash | opens |
| power cut, plain mode on macOS (journal tail lost, strata kept) | holds(H) fails | refused before Start, nothing written |
| closed record | H = base | opens, no election |
| install: stage complete and persisted; half-activated crash | the bundle's boundary = base | resume activates; opens at B |
| install activation | none (image replaces the index; check_stage checked its head) | H = (B, T_B) |
| restart after activation before the log reaches P_G (P_G = B under D5) | holds(H) | opens (F1's refusal gone) |
| member removed and re-added, directory kept | table holds no group, H != (0, 0) | refused before create (Q2) |
| lone voter / replicated member | holds(H), the same rule | refused: own journal back / replaced (D6) |
| journal put back older; copy of a running data root (journal first) | holds(H) fails | refused before Start, nothing written |
| copy of a running data root (index first); index put back older | holds(H), or base past P_H | opens and replays more, or refused (index older) |
| refused open retried N times | the same | the same refusal each time (D3) |
| index damaged at open | nothing (marked) | opens damaged, reinstalls |
| fresh index, no group | - | creates |
| log damaged (bounded) | - | recover fails inside consensus |

## Next

1. Read the session 8 jobs and the verify run; paste the brief's table; CI at a16bd14f.
2. If the lead wants C5 resolved: the longer A/B and the no-learner A/B (README's list).

## Blocked on

9. Answered: applied-term landed and the stub is gone (msg-3); A4's reading is the quest file's
   (lead, 2026-11-30: option (a)). Was: A4's final
   evidence needs strata:applied-term (it waits on rocksdb-parity): on this
   branch the gate runs only under mutants.py's applied-term-stub overlay (term 1, memory only),
   so jobs 491bd7, 7fbee1 and d623d9 prove the wiring, not the persisted term. And A4's "every
   journal file byte-equal" is read as "equal to an idle restart's": the host adds a turn-log
   segment at every start. Options: (a) accept that reading (recommend: it is consensus's own
   test's); (b) the host stops preallocating at start, a journal change.

8. (lead) The recover gate's accept list cannot be wired before strata:applied-term. The open must
   accept H = (P_H, T_H) on every sound path (a crash tail holds H inside the log, D2), and strata
   persists no T_H (group.hh keeps applied_term_ in memory only, :915). A non-empty accept without
   H refuses sound opens; an empty one is no gate. Options: (a) wire it with applied-term in step
   3, keeping 31821753's position check meanwhile (recommend: no dead path, and the gate's test,
   C1, needs a real refusal); (b) pass `{}` through the gated overload now: plumbing with nothing
   to test. Done here: the pin moved to deb12f7b, so step 3 needs no pin change. docs/perf: the
   C5 result went to bench/group/README.md because docs/perf/** is outside the file set; widen it
   to docs/perf/group-checkpoint-latency.md if you want it there.

6. Answered: the file set gained both docs; fixed at strata:0b3d0092. Was: group-install.md and
   replication-group.md said the pin is "at or past" the bundle (D16). Options: (a) widen the file set to them and I
   update them to D5 (recommend); (b) the lead edits them at landing.
7. Filed in hunt.md by the lead (not this quest's). Pre-existing, seen while choosing voters seeds: ungated storage schedules
   28, 46 and 52 (outside the suite's seeds) fail "the cluster settles" at the merge base too (a
   leader fenced by a short write on its manifest log); 14 joins them under D5's interleaving. And 8
   mutants in test/group/mutants.py no longer apply at the merge base (first-commit-unsynced, four
   catalog ones, read-on-loop, bounded-as-stored, bounded-at-bound). For hunt.md.

1. (lead, not blocking this quest) Consensus 6d710cb's own pins (task 477a7d3, completion 3061516,
   journal f66c16e, faultlab 1ac0b17, crc32c 52889db) fail strata's build: completion's PosixIO now
   takes a required FlushMode (`PosixIO(dir, PosixIOOptions{FlushMode, ...}, mode)`), and 15 files
   construct it the old way: bench/{catalog_tiers,eager_open,hybrid,idle_index,kv,kv/probes,kv/proto,
   manifest-log}, test/{counted_hooks.hh,counted_io_test.cc,directory_test.cc}, README.md,
   include/strata/core/index.hh (a comment), test/group/footprint_test.cc. Only the last is in this
   file set. Strata declares task, completion and journal first, so its pins win and consensus
   6d710cb builds and passes against strata's (journal 9c7e31c): group_tests built, the targeted
   group tests pass. Options: (a) land as is (consensus pin only) and move the wave in its own quest
   that picks each bench's flush mode; (b) widen this file set to the 15 paths. Recommend (a): the
   wave is mechanical but separate, and each bench's mode is a measurement choice.

1 answered (lead, 2026-11-25): agreed; only the consensus pin moves here. strata's move to the rest of the pin wave (completion's FlushMode in 15 files) is its own quest, filed in hunt.md.

2. (lead: a consensus quest) `consensus:recover-gate`, needed for D3 (F2's fix and a refused
   member's vote). Exact API, in consensus docs/DRIVER.md:
   ```cpp
   struct GroupState { Role role; Term term; NodeId leader; Index committed, applied, last; Membership membership; bool resting = false; LogBoundary base; };
   // On the loop: the term of the open group's entry at `index` (the base's term at base.index);
   // nullopt outside [base.index, last], at 0 with base 0, or for a group not open (Core::term_at).
   std::optional<Term> term_at(GroupId, Index) const;
   // recover, then `admit()` on the loop once the log is recovered (and `closed` applied), before
   // Start; state() and term_at() read the recovered log there. A throw out of admit completes the
   // call with it: the Worker never starts (no election, vote, append or checkpoint), and the row's
   // close releases the group without a close record, so the next recover finds the same log.
   template <class Restore, std::invocable<> Admit>
   task::task<void> recover(GroupId, Restore, std::optional<std::string> closed, Admit admit, task::cancel_token = {});
   ```
   Tests there: a lone voter refused at admit persists no term and appends no NoOp, and the next
   recover finds the same base, last and terms; turn log and host table byte-equal for a group
   recovered from the turn log; a follower refused at admit grants no vote. Today `recover`
   completes after Start (driver.h:891-897) and Driver exposes neither base nor term_at (Worker and
   Core have both: worker.h:212, core.h:221, 329). Options: (a) this API (recommend); (b) a term
   check after Start: refusals stable but the refused journal still elects (a lone voter's new term
   and NoOp per retry) and a member can vote: not byte-equal, rejected by D3.
3. (lead) `strata:applied-term` in strata's core: `verdict apply(const transaction&, files::position
   at, std::uint64_t term)`, `applied_term()`, the manifest log's `applied_term` scalar after
   `applied_count` (`files::pre_freeze` moves), install adopts it; files outside this file set
   (include/strata/core/{index.hh,index_apply.hh,index_checkpoint.hh,manifest_log.hh,files.hh}, core
   tests). Options: (a) a small strata quest of its own, which this quest consumes (recommend: a
   manifest format change with its own tests, lands independently); (b) widen this file set.
4. (lead) D5 changes `strata:group-install`: the pin moves from "at or past the bundle" (install.hh
   make_pin, group-install.md D16) to "exactly at the bundle", and every checkpoint fuses capture
   and commit. Options: (a) D5 (recommend: one rule in every state; no floor; cost one rpc_timeout
   per install that finds its leader past its bundle, one more commit per checkpoint while an
   install waits, the fused order measured by C5); (b) the reviewer's F1 (a): persist B and P_G and
   accept P_H > E inside (B, P_G], a second rule with a floor each catch-up checkpoint moves and a
   lone-voter clause. D5 needs neither 2 nor 3 and can build first; it fixes F1 and the build-test
   failure under today's check.
5. (owner, defaults in the doc) Q1 closed group's first refused recovery changes journal bytes:
   accept (a). Q2 (review N4) member re-added over a kept directory: refuse (a). Q3 a journal rolled
   back to a copy taken after the index's last commit passes: consensus's stable-storage
   assumption, documented (a).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261130-090034-4531ef, 261130-090035-cac12a (at 265e046e; 261125-061552-af5eae, 261125-061557-e5c703 at 888d24b5); fails without: 261125-004553-aab292, 261125-033050-247c98, 261125-033054-178f63, 261125-033057-a58c2b, 261125-033101-eb5028 |
| A2 | 261130-160401-2245b5 (the build-test check at aa94bf0a); at a16bd14f: 261130-175105-063ac8 (ASan faults 5), 261130-175158-3b3d3e (build-test); fails without: 261130-175108-605431 (aa94bf0a), 261130-175117-87379d (mutant waiter-per-index) |
| A4 | 261130-155243-173b02 (aa94bf0a), rerun 261130-175120-72b718 (a16bd14f); fails-without 702335, 356d6c, b575c9 |
| A3 | docs/mechanisms/group-open.md (three refusals, what each leaves on disk, the sound paths); CHANGELOG.md 2026-11-25 entry; rewritten from the design at step 3 (N3) |

Examined this round (the review's probes, all at strata:31821753, failing as F1 and F2 say):
261125-011910-39eaa9 (probe build); 261125-011917-b11e3f (F1: a learner restarted after an install
with 5 writes past the bundle is refused "P_H = 12 ... E = 7" by kill, power cut and close; 0 writes
past opens); 261125-011919-316e27 (control at the merge base: opens, digests equal);
261125-011921-926bd8 (F2: P_H = E + 1, the second open serves "ee" for c; P_H = E + 2, refused at E 3
then E 4, the third open reads past the end of vol-0); 261125-011923-0ee55a (simulation_group_corruption
segment seed 3: "install activated: bundle 2, strata P_H 3", the restart refused at E 2). GitHub CI
run 45579169240 at strata:31821753: red on freebsd-x86_64 and linux-tsan, simulation_group_corruption
only (the same F1 refusal, "P_H = 3 ... E = 2"); strata:786f7102 adds docs only.

## Result

D5 at strata:888d24b5 plus the consensus pin at deb12f7b: include/strata/group/{group.hh,install.hh},
test/group/install_bundle_test.cc (C2), install_test.cc stage-head (C7), the mutants above;
docs/design/journal-binding.md, docs/mechanisms/{group-install,replication-group,group-open}.md;
bench/group/{checkpoint_latency.cc,ab.sh,README.md} (C5). The gate and applied-term half wait
(Blocked on 8).


Design: strata docs/design/journal-binding.md at strata:786f7102 (D1-D7, the states table, contracts
consensus:recover-gate and strata:applied-term, checks C1-C6, Q1-Q3, steps). The code at
strata:31821753 (the position check in group.hh's adopt) stands refused by review F1 and F2; step 3
replaces it.

## Rulings I made

- Session 8: the leak's fix is in the product (group.hh waiters_), not the harness: the test
  shut its world correctly; the group lost a waiter. The ASan faults 5 run is the test that fails
  without it (6 of 6 locally); a deterministic voters_test case (a cut-off leader re-elected at
  an unapplied index) was not built, to keep the change within the review's scope.
- Session 7 (msg-4): the term-0 text takes precedence over journal older and index older: a
  pre-term head matches no entry whatever E is, so the snapshot is the remedy in every case.
- Session 7: the merged CHANGELOG keeps one dated format; main's "Unreleased" applied-term entry
  sits under 2026-11-30 Added.

- Session 3: the Busy retry holds the checkpoint serializer while it waits (bounded by the flight's
  release, snapshot_timeout at the latest); it retries only when a flight explains the refusal (one in
  progress or released since the attempt began), else throws as before.
- Session 3: a refused learner check (check_stage head) throws install_failed, not damage: the source
  is wrong, not the learner's bytes; the stage is swept as for any refused complete stage.
- Session 3: the repair epoch fix is in this quest (group.hh, file set): D5 cannot pass its sim
  without it. Its class: every capture after a repair; the checkpoint is the only capture path.
- Session 3: repair_test refusal's oracle reads a write below the install's boundary from the source's
  log (an install past the writes is D5's normal outcome); voters_test's D109 seeds are re-chosen
  (3, 24, 27, 45, 49, 51, 60): which schedules leave a replica behind depends on the chore's item
  count, and 8, 12, 16, 18, 23 now catch up by log (a checkpoint pending at 1 until its node's cut
  holds the schedule's one checkpoint slot; the merge base shows the same pending-then-cancelled
  checkpoint on another seed).
- Session 3: install_test's leader pins at its bundle before applying past it (make_pin refuses
  otherwise).

- The check runs on create too (recover() serves both): a journal holding no group over an index
  with state is P_H > E with the new log's E (0), the "journal missing" refusal. Before, replay
  skipped new entries at or below P_H. Superseded by D4: refused before `create`, nothing created.
- Checked before `resume` unconditionally (session 1). Superseded by D2: a complete stage for the
  recovered bundle binds its boundary instead of the old index's head.
- E is read in open's continuation right after recover/create returns (session 1). Superseded by D3:
  Start has run by then.
- CHANGELOG.md did not exist in strata: created in consensus's format with this entry.
- Pins: consensus only (Blocked on 1).
- Session 2: the binding is the head's identity (P_H, T_H), not positions (D1, D2); one rule for the
  three refusals; a replicated member's short log is refused, not repaired (D6); a damaged-marked
  replica binds nothing and reinstalls (D2). D5 and the two contracts are the lead's (Blocked on
  2-4).
