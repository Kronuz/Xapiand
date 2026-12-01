# strata-journal-behind review: durability

Commit: strata:318217532180d9c9ecbdce24a429f6c93a392b65
Verdict: CHANGES
Date: 2026-11-25

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The check is in the right place for strata's files (nothing in the index directory changes before
it), its tests check values and its mutant dies at the refusal. The bound is wrong in two ways:
an install legitimately leaves P_H past E, so sound replicas are refused (F1, the build-test
failure); and the refused open lets a lone voter elect and append to the refused journal, so the
refusal erodes with each retry until the open passes and corrupts (F2). F2's fix likely needs a
consensus contract (a gate before Start); that is the lead's call to plan.

## Evidence I relied on

- 261125-004551-0bc60c (A1 test): clean-stop, crash, missing and sound pass (4 of 4).
- 261125-004553-aab292 (mutant journal-behind-unchecked, `--fails-without`): killed at the
  refusal's own assertions ("the open refuses", P_H and E in the message, byte-equal), then the
  replica reads damaged. The mutant removes only the new check.
- 261125-004550-50832e (build-test, A2): failed, simulation_group_corruption only (142 of 143
  pass). Root-caused below (F1).

## What I checked myself

Probes under the worktree's `.scratch/xapiand/review-strata-journal-behind/` (`probe.sh` names
each case and its submit line; `build_probe.sh` compiles a probe with a group test's flags):
build 261125-011910-39eaa9 (slot review-sjb), then:

- 261125-011917-b11e3f, `install_restart_probe.cc`: 3 voters, 6 writes and a checkpoint at
  every replica (bundle 7), then 5 more writes; a joiner added as a learner installs. At
  activation: installed at 7, P_H 12, E 7. Restarted at once by kill, power cut or clean close
  (with its closed record), it is refused "P_H = 12 ... E = 7" all three ways. With 0 writes past
  the bundle (P_H 7) it opens.
- 261125-011919-316e27, the same at the merge base's group.hh (539fa10): all six open, the
  cluster settles and every digest equals the replay of the merged log. The refused replica is sound.
- 261125-011923-0ee55a, `sim_corruption_probe.cc` with `trace_overlay.py` (stderr traces at each
  recovery and install activation): simulation_group_corruption [segment, seed 3]. Node 2's
  earlier process shows "install activated: bundle 2, strata P_H 3". Its restart shows "recover:
  P_b 2, P_H 3, E 2", refused twice: the build-test failure.
- 261125-011921-926bd8, `erosion_probe.cc` (journal_behind_test's harness): a lone voter's
  running journal is copied, then P_H is one or two entries past it, and the same journal is
  opened again and again (results in F2).

Answers to the lead's questions:

1. The check runs first in `adopt` (group.hh:1173), before `resume` (:1179), the quarantine's
   release (:1187) and the file set's recover (:1191). The index directory is byte-equal after
   every refused attempt (A1 test; erosion probe). The journal is not untouched: a lone voter's
   refused open persists a new term and a NoOp before its row closes (F2).
2. E is read after `driver.recover`/`create` returns. That is at Start (driver.h:891-897),
   after the Worker recovered the log. In the harness the read excludes the election's NoOp:
   the refusal names the copy's end. Strata applies only through the durable commit index
   (core.h:1640-1644), so neither of the lead's hypotheses holds: no follower apply runs ahead
   of its log, and `last` is the recovered end. `last` is still the wrong bound after an install
   (F1).
3. Skipping the check at activation is right, but the activation leaves P_H = P_G > E = B. The
   next recovery refuses that (F1).
4. A first open creates over a deferred index (P_H 0) and passes. A node rebuilt by an install
   passes its create, then is refused at its next restart until its log reaches P_G (F1).
5. Values, yes: positions in the message come from the harness, and every file's bytes are
   compared. The mutant dies at the named check. Gaps are F2's (no test reopens a refused
   journal, and the journal is never compared) and N1-N2.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | **A sound replica is refused after an install whose pin is past its bundle.** `make_pin` pins `ix.checkpoint()` (install.hh:344): strata's commit at the leader's head when the flight starts, at or past the bundle B (group-install.md says so). Activation adopts that generation's applied position P_G (index.hh:1440-1450). consensus's install clears the learner's log to base B (core.h:733). Until the learner's log durably reaches P_G, every restart recovers P_H = P_G > E = B, and `adopt` refuses (group.hh:1173). This is the build-test failure. Also derived from code, not run: a crash after strata's install of G and before the set's files move refuses before `resume` can finish. There P_H is P_G, not B as the journal's lifecycle table says. | 261125-011917-b11e3f (refused 12/7 on kill, power cut, close); control 261125-011919-316e27 (merge base opens, digests equal); 261125-011923-0ee55a (sim trace); 261125-004550-50832e | Options, recommending (a). **(a)** Persist the last install's boundary B and adopted head P_G with the index at activation (an index attribute written by strata's install, or beside the stage marker). Refuse only when P_H > E and not (P_b >= B and P_H <= P_G): the gap (E, P_G] is then committed history the leader supplies. A journal from before the install (P_b < B), or an index that applied past G from its own log (P_H > P_G), still refuses. **(b)** Pin exactly at the bundle: the leader pins the generation its checkpoint committed at P_b, with no apply between capture and commit (or strata commits the capture's view). An install then leaves P_H = B <= E and the invariant holds with no exception. The cost is a chore stall during the checkpoint's syncs, or a strata feature. **(c)** Refuse only lone voters (rf = 1). Not recommended alone: a member whose journal went back also rolled back its votes and log. Its vote can elect a candidate missing committed entries, and strata would then skip the replacements at or below P_H (S1 on a replicated group). Test: the probe's three restarts as a group test (fails at 31821753), the half-activated crash, and simulation_group_corruption green. |
| F2 | yes | defect | **The refusal erodes: each refused open of a lone voter appends a NoOp to the refused journal. After P_H - E attempts the open passes and corrupts.** `open()` reads E after `driver.recover`, which returns at Start, and a lone voter's election is due at once (core.h:706-710). Its campaign and NoOp (core.h:1530-1549) persist while the recovery item waits for the chore, before the failed open closes the row (group.hh:257-295). Each later open recovers one more entry. With P_H = E + 1, the 2nd open passes and key c serves e's bytes ("ee"). With P_H = E + 2: refused at E 3, then at E 4, the 3rd open passes and every read fails "file-set read past the end of vol-0"; the index directory changed. That is S1's corruption, reached by retrying an open, which a host retrying requests does. "Journal missing" erodes the same way (the created group recovers on the next attempt). In production this needs the recovery item to wait behind two journal syncs (a busy chore lane); the harness runs that ordering. The A1 test never reopens a refused journal and never compares the journal. | 261125-011921-926bd8 (`erosion_probe` 1 and 2) | Decide the refusal before the group can start or elect. Either a consensus recover gate (the recovered log end handed to the host before Start; a throw refuses with nothing written: a contract change beside consensus:group-last), or compare terms: persist strata's head term with P_H and refuse unless the log holds P_H at that term (Core::term_at through the Driver). The term check also refuses a log whose entries at or below P_H were replaced. Test: open the refused journal P_H - E + 1 times; each refuses with the same E, and the journal's and the index's files stay byte-equal. |
| N1 | no | gap | `missing` reads E from the message under test (journal_behind_test.cc:316-320) and asserts only E < P_H. It should assert E's value (the created log's end, 0 in the local run). | journal_behind_test.cc:316 | Assert E == the created log's end. |
| N2 | no | gap | The sound case is a lone voter only; no follower, learner or install path recovers in the new test. F1's test covers it. | journal_behind_test.cc:325-350 | F1's test. |
| N3 | no | nit | group-open.md's sound row ("B once activated") and the journal's lifecycle row ("replaced by the image's B") are wrong: P_G >= B. The doc says E is read "before the group can elect and append": true of the read, but the election runs before the check (F2). | docs/mechanisms/group-open.md | Correct with F1 and F2's fixes. |
| N4 | no | nit | "Journal missing" also refuses a member removed and re-added over a directory its host kept. That is safer than before (the replay skipped new entries); a reinstall would serve better. The owner's call: keep the refusal or quarantine and reinstall. | not run | Owner's call. |

## Not run

- The half-activated crash (strata's install of G committed, the set's files not yet moved) as a
  run: derived from group.hh:1173 preceding :1179.
- F2 under production threads and real fsync timing: shown in the harness's ordering only; whether
  Xapiand's catalog retries a failed open on the next request.
- Linux and FreeBSD; TSan; Debug asserts. Every run was macOS, Release.
- Whether Xapiand keeps a removed member's directory (N4).
- The witness path: `witness.hh` holds no index and calls no `adopt`, so it has no check (read,
  not run).

## Re-check

Commit: strata:265e046eb331490ba794226ec381f18822c6000a
Verdict: CHANGES
Date: 2026-11-30

F1 is closed by D5 (the pin at the bundle, check_stage), and no recovery path I traced refuses a
sound group under it. F2 is not fixed: the open still calls the ungated `driver.recover`
(group.hh:263-266) and reads E after Start (group.hh:271). The erosion probe reproduces at this
head byte for byte. The evidence the lead named for F2 (mutant 247c98 no-busy-retry, probe d47653)
tests D5's Busy retry, not the refused journal. The consensus pin deb12f7b provides the gate
(`recover(..., accept, ...)`, driver.h), but strata does not pass an accept list: the contributor's
Blocked on 8 defers that to strata-applied-term.

### Evidence I relied on

- 261125-033117-9af144 (my install-restart probe, unchanged script, at e084e32d): kill, power cut
  and close each reopen with 0 and 5 writes past the bundle (installed at 13, P_H 13, E 13).
  Between e084e32d and 265e046e only CMakeLists.txt changed (the consensus pin and the bench
  target). consensus 6d710cb..deb12f7b changes the ungated recover only by delegating with an
  empty `accept`, which is no gate (driver.h `refuse`), and makes `retains_suffix` public.
- 261125-033120-14f397 (sim corruption trace at e084e32d): the cluster settles; activations land at
  P_H = bundle.
- 261125-033054-178f63 (mutant pin-at-head): killed at the restart case with 5 writes past.
  261125-033101-eb5028 (stage-head-unchecked) and 261125-033057-a58c2b (repair-epoch-dropped):
  killed at their own cases.
- A1 reruns at 265e046e (4531ef, cac12a) were still queued or running when I wrote this. I did
  not rely on them.

### What I checked myself

Script `.scratch/xapiand/review-strata-journal-behind-recheck/recheck.sh` in the worktree reruns
the first review's probe.sh. Job 261130-090540-263d6e at 265e046eb331 failed, exit 1:

- Erosion, gap 1 (copy E 3, P_H 4): the first open refuses at E = 3 and leaves the directory
  byte-equal. The second open opens (log end 5) and the directory changes. Key c serves "ee", not
  "cc", and d is absent.
- Erosion, gap 2 (E 3, P_H 5): refused at E = 3, then at E = 4. The third open opens and a read
  fails "file-set read past the end of vol-0".
- Install restart: all six cases open (F1 confirmed closed at the head).

Traced from code, not run:

- Half-activated install crash. Consensus persists the base B before ActivateInstall (core.h,
  `Persisted` with an install). A clear leaves E = B with the old P_H at or below the old log end,
  which is below B. A retained suffix, as in a requested repair, leaves E >= old last >= old P_H.
  After strata's install, P_H = B (check_stage checks the staged head, install.hh:612-617). The
  pre-resume check at group.hh:1255 therefore passes in every split. This is the case my first
  review left unrun.
- Fused checkpoint (group.hh:1121-1145): strata commits at P_b <= applied <= durable commit
  <= E before publication. A refused publication leaves P_H = P_b <= E. make_pin's
  `P_H != P_b` (install.hh:373) can only throw if an apply ran inside the item, and the item runs
  capture, sync and commit with no apply between.
- Repair epoch: strata's `epoch_` (group.hh:1889) and consensus's `epoch_` (core.h:1687) are both
  in memory and both start at 0 on each open, so a restart cannot leave them mismatched.
- Clean stop, crash with a tail, closed record and checkpoint plus tail: the check is unchanged
  since the first review, and all four are sound (P_H <= durable commit <= E).

Answers:

1. F1 is closed. The restart after an install past the bundle opens: 9af144 here, and
   install_bundle_test restart with its mutant 178f63.
2. F2 is open. A refused lone voter still elects and appends, the refusal erodes, and the open then
   corrupts (263d6e). E is read after Start (group.hh:263-271).
3. D5 adds no refusal of a sound group on any path I traced. The check still runs after the first
   write (the election), which is F2.
4. N1: open (journal_behind_test.cc:316-320 unchanged). N2: closed (install_bundle_test restart
   covers a learner after an install, by kill, power cut and close). N3: partly closed (see N3b).
   N4: closed by the owner's ruling (Q2, PLAN D183: refuse); its implementation (D4, refused before
   create) waits for step 3.

Deferring the gate leaves a durability hole in what this quest claims. The outcome says the open
"refuses ... before anything on disk changes" and "every file stays byte-equal". Job 263d6e shows
the journal changing on each refusal, then an open that corrupts the index after P_H - E retries.
A replicated member refused after Start can also grant a vote in between (derived from code, not
run).

| ID | Blocking | Kind | Status | Note |
|---|---|---|---|---|
| F1 | yes | defect | closed | D5: make_pin at P_b (install.hh:370-378), check_stage head (install.hh:612-617). Evidence 9af144, 263d6e (install-restart ok), mutant 178f63. |
| F2 | yes | defect | open | Unchanged at group.hh:263-271. Job 263d6e: gap 1 opens on the 2nd attempt and c serves "ee"; gap 2 opens on the 3rd and reads past vol-0's end. The fix is the gate already designed (journal-binding D3, C1): pass an accept list to the gated `recover`. A positions-only interim, `accept = {}` plus the after-Start check, does not close it. Test: C1 (open P_H - E + 1 times; same E each time; journal and index byte-equal). Either land C1 with strata-applied-term before this quest, or narrow the quest's outcome and A1 (the lead's call). |
| N1 | no | gap | open | `missing` still asserts only E < P_H. |
| N2 | no | gap | closed | install_bundle_test restart. |
| N3 | no | nit | partly | "B once activated" is right under D5. group-open.md:11-12 still says E is read "before the group can elect and append" (false, F2). |
| N3b | no | nit | new | group-open.md:51: the new install-restart row comes after a blank line, so it renders outside the table. The install row's "below B (consensus installs only above its commit index)" is false for a requested repair, which retains its suffix (core.h `asked_by`). The pair is still sound there. |
| N4 | no | nit | closed | Owner ruled Q2 (refuse). |

### Not run

- The half-activated crash at the group level (derived above). install_test.cc:466-502 crashes
  the activation through `sg::resume`, not through group.hh's adopt and its E check.
- A replicated member voting between Start and its refusal.
- Linux, FreeBSD, TSan, Debug. This job ran on macOS, Release.

## Design check (third round)

Commit: strata:60c8ff00 (docs/design/journal-binding.md, "The open's lifecycle"); journal at Xapiand:620615325
Verdict: CHANGES
Date: 2026-11-30

The lifecycle table matches the code at strata:265e046e and consensus:deb12f7b, and the sweep finds
every open path. The gate refuses both erosion cases on the first open and on every retry, and it
accepts the sound pairs I traced. One blocking hole remains. The table adds "a complete stage's
bundle boundary" to `accept` unconditionally, and a stage left over from an install consensus
never persisted can then admit a journal older than its index (G1). The fix is one condition.
This check is a read of the design against code; nothing was run for it.

### Q1: is the table true to the code?

- Steps 4-7 match the gated `recover` (consensus driver.h:362-377). It runs `decode_closed_state`
  (memory), `w.recover` (Store::recover and the restore callback, worker.h:154-180), `w.reopen`
  (memory), then `refuse(accept)`.
- `refuse` fences the Worker in memory. Worker::fail (worker.h:1208) calls `fence_storage` and
  steps Core with a StorageFault. `opened` is still set after a refusal, but the next
  `step` → `turn` returns Fenced before inventory, typed initialization, the reclaim branch in
  `run_one` and `admit`'s Start (worker.h:183, 511-536; driver.h:820-833, 924-926). Steps 8-10
  therefore cannot run on a refused row, so the claim that only Store::recover writes before the
  refusal holds.
- Byte-equality on refusal is consensus's to prove, and its tests assert it.
  `recover_gate_lone` (driver_test.cc at deb12f7b) refuses a lone voter three times across
  restarts, with the turn log and host table byte-equal to an idle restart's and no term or NoOp.
  `recover_gate_closed` covers a closed lone voter. The only write is the closed group's table
  entry, which the owner accepted as Q1.
- strata's side after a refusal writes nothing to the index directory. `fence_local`
  (group.hh:~800) is memory only. `tear_down` closes the file set, and my first review showed the
  directory byte-equal after `close`.
- Steps 11-12 match today's code: E is read at group.hh:271 after Start, and the check is at :1255.

### Q2: does the sweep miss an open path?

There are no other callers: `git grep` at 60c8ff00 finds `driver.recover`/`create` only at
group.hh:263/268 and witness.hh:47/49.

1. Bounded: right. It is journal damage, not a refusal. The next open finds `none`, and D4 then
   refuses it whenever H != (0, 0), so a bounded journal over an index with state stays refused.
   That is correct, and worth one line in the doc.
2. `none`: right. D4 runs before `create`.
3. Witness: right that it is ungated, since it has no index. Note that D3's vote reason applies to
   a witness whose journal was put back, and nothing here detects it (W1).
4. `activate_image`: right. The image replaces the index, and check_stage pins its head to B
   (install.hh:612-617).
5. Missing from the table: D6's in-place repair loop. After `recover_refused`, a learner, or a
   member whose index is older, marks its replica damaged and opens again with `{}`. The refused
   row is fenced, so a second recover on it fails at `begin` (driver.h:540). The loop must close
   the row and restart at step 1. The marker write is the one post-refusal write D7 exempts (G2).

### Q3: does accept = {H} plus the stage boundary give the right answer?

- Erosion, both cases: refused on every open. With E = 3 and H = (4, 1) or (5, 1), P_H > last,
  so `retains_suffix` fails, and there is no stage. Nothing is appended (recover_gate_lone), so
  every retry recovers the same log and refuses the same way.
- Sound pairs P_b <= P_H <= E: accepted. The base is the last published bundle, so base <= P_H.
  A crash tail, a clean stop, a closed record or a checkpoint plus tail holds H in the log at T_H.
- Install restart past the bundle: accepted. Under D5, H = (B, T_B) is the base.
- A persisted install, crashed before strata's install: accepted through the stage boundary,
  which consensus made the base. That holds for a cleared log and for a requested repair that
  retains its suffix.
- This assumes T_H is the term of the log entry at P_H at every position strata commits. That
  includes the empty transaction `capture_work` writes at a NoOp or chunk position
  (group.hh:1102-1104). It holds if that write passes `applied_term_`, which the apply loop sets
  for every delivered entry (group.hh:915) (W2).

### Findings

| ID | Blocking | Kind | Finding | Fix |
|---|---|---|---|---|
| G1 | yes | defect | **A leftover complete stage admits a journal older than its index.** Step 3 adds the stage's boundary S without knowing the restored bundle R (it arrives at step 5). A stage validated but never persisted, because of a crash between `validated` and PersistInstall, stays when S > R (install.hh:690-698: "waits for consensus to retry"). The replica can then catch up past S by log, for example from a new leader whose base is lower, and its index reaches P_H > S. Put its journal back to an E with S <= E < P_H: the log retains S, so the gate passes, `resume` keeps the stage (S != R), the position check is gone (step 12), and replay skips at or below P_H: S1's corruption. Derived from code, not run. It needs the fault this quest refuses plus a leftover stage. | Options: **(a)** Add S only when S.position > P_H (recommended, no API change). Every legitimate case satisfies it or holds H itself. A cleared install has P_H_old <= commit < S. A retained requested repair keeps E >= old last >= P_H_old with committed terms, so H is held. In G1's case S < P_H, so S is left out and H refuses. Residual: a leftover stage with S > P_H over a log holding S but another history at P_H; option (b) closes it. **(b)** A base-only accept in consensus (S matches only as the recovered base, which is exactly "consensus persisted this install"): a small consensus:recover-gate change. Test: a leftover complete stage above the restored bundle, the replica applied past S, the journal put back between S and P_H: refused on every open, files byte-equal. A mutant that adds S unconditionally must fail it. |
| G2 | no | gap | The table omits D6's repair-in-place loop: after recover_refused, close the fenced row, write the damage marker (D7's exemption), reopen from step 1 with `{}`. | One row, or a note under step 7. |
| W1 | no | nit | A witness, and a marked replica that passes `{}`, is ungated, so a journal put back there can still vote with lost state (D3's second reason). This is by design here: no index to bind. | State it in D3 or the States table. |
| W2 | no | nit | T_H at a capture's empty transaction must be `applied_term_`, the term of the entry at P_b. Otherwise a sound pair at a NoOp position is refused. | Say it in strata:applied-term's contract, and test a checkpoint taken right after an election's NoOp, then a restart. |
| W3 | no | nit | Bounded, then `none`: D4 refuses the retry. That is correct, and the doc should say so. | One line in the sweep. |

## Re-check (gate)

Commit: strata:aa94bf0a5b28ba2077ef4b46fa8f4e00238b22b3
Verdict: APPROVE
Date: 2026-11-30

The gate is built as designed. The open reads H = (P_H, T_H) on the chore before the journal
(group.hh:259-261) and passes `accept` to consensus's gated `recover` (group.hh:269-276). A
refusal becomes `group_fenced` before Start. The after-Start position check is gone, so no path
reaches Start with a journal older than the index. F2 and G1 are closed, each by a test that its
mutant fails. The failed-open change is correct under D2 and loses nothing: the P_b > P_H
invariant still stands in `adopt` (group.hh:1312) behind the gate.

### Evidence I relied on

- 261130-155243-173b02 (suite at aa94bf0a, exit 0). Results:
  1. Stable, gap 1 and 2: 10 opens each, every one refused with the same P_H and E ("P_H = 4 ... E = 3", "P_H = 5 ... E = 3"). The index files are byte-equal and the journal equals an idle restart's.
  2. Leftover-stage: 3 opens, each refused.
  3. Predates-term: 3 opens, each refused.
  4. Clean-stop, crash, missing and sound (8 seeds) pass.
  5. Catalog and lifetime failed-open pass.
  6. install_bundle_test restart passes 6 of 6: kill, power cut and close, with 0 or 5 writes past the bundle.
  7. lone_voter passes 200 crash points and 3076 second crashes; sim corruption, repair and voters (24 crashes, 124 checkpoints) pass.
- Mutants at 928e595e, all exit 1, each killed at its own assertions:
  1. 702335 (recover-ungated, stable) and a52fae, 380b3a (recover-ungated, clean-stop and crash).
  2. 356d6c (stage-always, leftover-stage): the open passes, the index changes, and open 3's journal differs.
  3. 887a3f (create-over-head, missing) and b575c9 (term0-as-history, predates-term).
  Between 928e595e and aa94bf0a only the two failed-open tests and docs change (`git show --stat aa94bf0a`), so the mutants' targets are unchanged.
- consensus pin unchanged since deb12f7b. `refuse` (driver.h:782-789) passes when any `accept`
  boundary is retained (`retains_suffix`). An empty list is no gate.

### What I checked myself

- F2: with no stage, `accept` = {H}. With E < P_H, `retains_suffix(H)` fails, the row is fenced
  before Start and nothing is elected or appended. Every retry therefore recovers the same log
  (173b02 shows the same E on all 10 opens).
- G1: `binding()` (group.hh:1251-1258) adds S only when `s->base.position > b.head.index`. This
  is the design check's fix (a): it conditions on P_H, not on the restored bundle R, which the gate
  cannot know before step 5. That is the condition the check asked for. The leftover-stage test
  writes a complete stage at S = E < P_H (journal_behind_test.cc:396-415). It fails without the
  condition (356d6c).
- What S can still admit: S > P_H with S in the log means E >= S > P_H, so it never admits a
  journal older than the index. With P_H below the log's base:
  1. If S == R, resume activates the image. That is sound.
  2. Otherwise `adopt` still throws P_b > P_H (group.hh:1312), and nothing corrupts.
  The design check's other-history residual remains (non-blocking; Raft's log matching closes it
  within one group).
- Failed-open (aa94bf0a): a lost index (H = (0, 0)) under base P_b > 0 is not retained. `refusal`
  orders its branches term-0 (P_H > 0 only), then past-last, then below-base, so the message names
  "index older". Before the gate, the open refused at `adopt` after Start. It now refuses before
  Start with nothing written, which matches D2 and is stricter. The old check is kept as an
  invariant at group.hh:1312, and `git grep "P_b > P_H"` in test/ finds no other site.
- W2 (accept list at a NoOp position): `apply_entry` sets `applied_term_ = e.term` for every
  delivered entry (group.hh:927), and `capture_work` writes its empty transaction with that term
  (group.hh:1117). Probe job 261130-160841-9b9c62 checks this directly. It checkpoints at the
  first election's NoOp and at a re-election's NoOp, restarts by shut and by power cut, and must
  open each time. Its control (term - 1) must refuse. Script:
  `.scratch/xapiand/review-strata-journal-behind-gate/probe.sh` and `noop_probe.cc` in the
  worktree. The job was still queued when I wrote this. I did not rely on it: the code reading and
  lone_voter's crash points are the basis for this answer.

Answers:

1. F2 is closed. The lone-voter erosion is refused on the first open and on all 10 retries, with
   the journal byte-equal (173b02, stable). It fails without the gate: 702335 (recover-ungated).
2. G1 is closed. S is added only above P_H (group.hh:1256). leftover-stage fails without the
   condition (356d6c, stage-always).
3. The sound pairs pass at aa94bf0a with the persisted term (173b02): checkpoint plus tail (sound),
   install restart past the bundle (install_bundle_test), and lone-voter crash points. For the NoOp
   position, the code is right (above). The direct probe 9b9c62 is pending.

| ID | Blocking | Kind | Status | Evidence |
|---|---|---|---|---|
| F2 | no | defect | closed | Was blocking. Gate before Start (group.hh:269-276); 173b02 stable (10 opens x 2 gaps, same E, journal and index byte-equal); fails without: 702335, a52fae, 380b3a |
| G1 | no | defect | closed | Was blocking. S only when S.position > P_H (group.hh:1256); 173b02 leftover-stage (3 opens refused); fails without: 356d6c (stage-always) |
| V1 | no | nit | new | The index-older row in group-open.md says the gate refuses before Start with the journal untouched. One combination, derived from code and not run, reaches the backstop at group.hh:1312 after Start: P_H below the base plus a complete leftover stage S above the base and held in the log. It still refuses and nothing corrupts (P_b is fixed, so it does not erode), but the journal is not byte-equal there. Fix: one line in the doc, or leave it. |
| V2 | no | gap | open | W2's direct test (a checkpoint at an election's NoOp, then a restart) is probe 9b9c62, pending. Code: group.hh:927, :1117. |
| V3 | no | gap | closed | W2's probe 261130-160841-9b9c62 (exit 1) does not show a defect. At aa94bf0a, all four cases open on both restarts (noop-first: P_H 1, E 2 and 3; noop-reelect: P_H 4, E 5 and 6; by shut and by power cut). The "REFUSED" lines ("P_H = 1 (term 0) predates", "P_H = 4 (term 1): another history") all come from the control, whose capture writes term - 1, and the control must refuse. So the gate rejects a wrong term at a NoOp and accepts the right one. The exit 1 comes from the probe's own check "strata's head moved to the NoOp: P_H 0", which is wrong: `durable_head()` returns `head_` (group.hh:498), and `head_` is set only in `adopt` (group.hh:1311), not by a checkpoint. The restarts read P_H at the NoOp. Fix: none in strata. The probe should read P_H after the restart. |

### Not run

- 9b9c62 had not run when I wrote this (see V2).
- V1's combination as a run.
- Linux, FreeBSD, TSan and Debug: CI's. build-test 261130-160401-2245b5 was still running.

## Re-check (waiters)

Commit: strata:a16bd14fa04581764c75a01e9cec84c16c4a65cf
Verdict: APPROVE
Date: 2026-11-30

Scope: strata:aa94bf0a..a16bd14f, one commit. `waiters_` becomes a multimap. `answer_waiter`
answers every waiter in `equal_range(index)` and then erases the range. A waiter's destructor
erases only its own entry (group.hh:1029-1034, 1098-1112).

### Evidence I relied on

- 261130-175105-063ac8 (fix): `group_sim_test faults 5` under ASan with detect_leaks at a16bd14f,
  exit 0.
- Pending when I wrote this, not relied on:
  1. 605431 (the same run at aa94bf0a, `--fails-without`): running.
  2. 87379d (mutant waiter-per-index): queued.
  3. 72b718 (suite) and 3b3d3e (verify): queued.

### What I checked myself (code, not run)

- The term check is per waiter. Each waiter in the range goes through `pending::take`
  (group.hh:1082-1088). `take` sets `superseded` when `o.term != placement.term` and takes the
  verdict only on an equal term. When (8, t4) applies, the stale (8, t1) waiter is answered
  `superseded`, never committed, and the (8, t4) waiter gets the verdict. That check is unchanged
  in this range. Its fails-without already exists: mutant superseded-ignored (mutants.py:305)
  against voters_test `superseded_entry` (voters_test.cc:794-835), which asserts the value
  `superseded`.
- A waiter whose index a new leader truncated is answered when that index next applies, with
  whatever term the new entry has. That answer is `superseded`, because a replaced entry's term
  differs. A fence or close answers every waiter through `fail_waiters` (group.hh:1742-1747),
  which iterates the whole multimap.
- The unregistered path keeps one `recent_` outcome per index. The outcome carries its term, and
  `take` compares it, so a later term at that index still supersedes correctly.
- The destructor's scan `while (at->second != this) ++at;` runs only when `linked`, so the entry
  is present. `answer_waiter` and `fail_waiters` clear `linked` under `mu_` before they erase.

| ID | Blocking | Kind | Status | Evidence |
|---|---|---|---|---|
| X1 | no | gap | open | No deterministic test puts two waiters at one index and asserts each one's answer: the stale term gets `superseded`, the current term gets its verdict. faults 5 shows the answer happens (LeakSanitizer, and sim_test.cc:225-229 checks `done`), not its value. The per-waiter value is covered by superseded-ignored with superseded_entry. Fix: optionally, a voters_test case driving this interleaving. |
| X2 | no | nit | n/a | A waiter at an index truncated below the new leader's log end stays unanswered until that index is filled again or the group closes or fences. This is as before the range, with the same Raft client semantics. |
| X3 | no | gap | open | The fails-without (605431 at aa94bf0a, mutant 87379d) and suite 72b718 had not run when I wrote this. The campaign's evidence gates the landing on them. |

### Not run

- No probe of my own. Linux and TSan are CI's.
