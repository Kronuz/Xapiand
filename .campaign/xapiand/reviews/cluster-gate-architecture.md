# cluster-gate review: architecture

Commit: Xapiand:b2ad6664e (quest head; master Xapiand:1f15f10fb)
Verdict: Delete the report's verdict instead of generating it: the tool's fail-closed criteria at one verdict run, each sample tier one job, are the gate's only verdict; key gate builds and the jobs that run them by their builder (C10); land the harness now; split F10 to a release quest
Date: 2026-12-31

This repeat follows the evidence-round item that Xapiand:c6d57ff0c and its addendum Xapiand:387bf1781 answered. It
opened on review rounds: correctness round 2 (Xapiand:b8eca45d3) has blocking rows whose classes round 1
(Xapiand:cabd47ec0) had. It judges the lead's proposed ruling: `gate_report.py` generates the table and the
verdict, an unclassified failure fails, a selftest diffs the committed table, unrun seeds are not run, F10 is a
release quest, and C10 reruns seed 4. Of these, F10's quest stands, and "unrun seeds are not run" already holds.
Seed 4's rerun fixes one instance, not C10's class. The generator, its classifier and the table selftest go:
section 2 shows each moves the break.

## 1. The blocking rows

The last rounds' blocking rows, one line per round, counted by cause:

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| 1 at a93e42475 (correctness C1-C5, design G1) | 0 | 0 | 5: C1, C2, C3, C5, one class ("check fails closed") at four sites; G1, the cut side never sampled | 1: C4, the report's sample rows claim more than the jobs show | 0 rows (C2's count found main's F8 and F9 500s) |
| 2 at b2ad6664e (correctness C9, C10; design APPROVE) | 0 rows (C9's unrun seed 6 comes from C3's fix: `--budget 14` over six seeds of up to 172.3 s) | 1: C9, C4's class, at a new site: a Verdict written before the verdict run | 0 | 1: C10, power-loss seed 4 on a binary its job cannot name | 0 rows (behind C9, main's F10, new, and F5, known) |

"Check fails closed" did not recur. Its four sites closed with a test each: selftest 261231-182730-7f390d passes
11 of 11 modes at the fix, and 261231-182733-33742e passes 0 of 9 at a93e42475's harness. The tool names that class
anyway. Round 2 re-lists C1-C3 and C5 as "**Closed.**" with Blocking "yes", and `read_review` reads only the
Blocking cell (campaign `reviews.py:299`, `:523`). The class that did recur is the report's: C4, then C9.

## 2. The invariant the current shape cannot hold

The gate's verdict is what its jobs' exits say at the gated code, with every attempt counted and each job on the
binary it names.

- **The report is a second verdict,** typed beside the one the records already give. At b2ad6664e, `campaign
  status cluster-gate` reads A2 and A3 as unmet and names 261231-182745-c52dbd, -182751-37fc5f and -182808-baf304
  as failed at the head's code. The report reads "The gate sample passes except F5 and F7"
  (`docs/gates/cluster-release.md:320`). Each fix retypes a snapshot. Round 1 corrected the old sample's rows (C4,
  "closed for the sample it describes"), and the next round's jobs moved past them (C9).
- **The rule that prevents C9 already exists, unenforced.** The ruling of 2026-12-30 20:49 reads "the report is
  written once at the verdict ... Runs before then are probes". Xapiand:ddee24d72 still wrote a verdict at 16:47
  on 12-31, nine minutes after the merge Xapiand:45ff1ddf5 changed the inputs of every row but the RPC lane's,
  and Xapiand:b31807063 kept it.
- **C10 is one hole, seen from two sides.** `gate.sh bin` keys a build by its sources only
  (`harness/cluster/gate.sh:42`, `:45-46`), so the Linux path is `b600bea670e7` both at 0798ac914^ and at
  0798ac914, the `tar -m` fix (`key_check.sh`). One path held the pre-fix binary (261231-182928-7201d0, done
  19:09) and then the rebuilt one (261231-193607-a3c6e0, 19:40). The rebuild ran only because the old file was
  removed first: `gate_linux.sh:30` reuses any ELF at the path.
  - The power-loss jobs' `--inputs` omit the builder `gate_linux.sh`, which the partition and VM-check jobs
    declare (the specs of 94121a and e09c21 against 430b09 and 7e9fe1). So the tool kept 94121a at the head, and
    it keeps e09c21's harness error blocking A2 there.
  - `key()` ignores git's failure (`gate.sh:38` is `set -u` only). With a failing git, `gate.sh bin linux` exits
    0 with `.../linux/e69de29bb2d1/xapiand`, the empty blob's hash: one path for every broken checkout
    (`key_check.sh`). e09c21's checkout lost its git directory ("gitfile does not point to a valid repository",
    twice) and then ran with no binary.
- **The proposed generator moves the break instead of ending it:**
  1. A classifier that matches failures to findings rebuilds "passes except", because a matched failure is
     excused. SIGSTOP seed 17 matches F5 "by signature only" (the correctness review), and a signature is not a
     root cause.
  2. A selftest that diffs the committed table against one regenerated from job records reads host state outside
     every job's inputs (`~/.scratch/campaign/jobs`). At one commit it passes or fails by which jobs ran since.
     Every new job makes the committed table stale, so it forces a report commit and a new evidence round
     (`own_text` excludes only `.campaign/`, campaign `reviews.py:431-440`). That churn was round 6 of the last
     item.
  3. Its counts (acknowledged, run, not run) move C4's miscounts into new code, which then needs its own review.

## 3. The design that ends it

Deletion first, with nothing to revert but the verdict text of ddee24d72 and b31807063. Round 1's harness fixes
are right, as the selftest shows.

1. **Delete the report's verdict:** the Rows table's State column (`cluster-release.md:16-29`), "Gate sample"
   (`:158-178`), "Jobs" (`:179-227`) and "Verdict" (`:318-348`). Add F10 to its Findings. Until the verdict run,
   the report holds targets, procedures and findings, and the journal holds the probes' job ids. The cost is a
   report with no numbers until then; each job's `summary.json` holds them.
2. **Add no `gate_report.py`, no classifier and no table selftest.** The tool already holds the invariant:
   - A criterion is met only when its jobs at the code passed and none failed.
   - An unrun seed exits 2 (`gate_faults.py:519-528`), which is already a failure, so "out of budget counts as
     not run" needs no new code.
   - A failure clears only on a code change or `land --waive JOB --reason R`, recorded with the landing. That
     waiver is the classification: one per failure, with its reason.
   - One gap remains. The tool requeues a voided attempt without reading it (campaign `jobs.py:611-616`, round 1's
     campaign-v3 case, still open). A tier job whose `state.json` shows a void therefore counts only when no
     attempt's log prints a seed `FAIL`.
3. **Each sample tier is one job, and its exit is the tier's verdict.** That is the `--later` checks' own command
   at 20 seeds instead of 200:
   - kill9: `gate.sh faults --tier kill9 --seeds 1-20 --budget 73`, as a 75-minute job after the host build;
   - SIGSTOP: the same command with `--tier sigstop`;
   - partitions: `vm-faults --tier partition --seeds 1-5`, as 430b09 ran it;
   - power loss: seeds 3 and 4 in one job, looping as `r2-powerloss` does.

   The head's slowest seeds (172.3 s for kill9, 176.5 s for SIGSTOP) take 59 minutes at most for 20. A2's row
   cites the four jobs and the selftest. A3's row cites the three fault tiers.
4. **C10's class: the build key names its builder.** The key covers `BUILD_INPUTS` plus `harness/cluster/gate.sh`
   and `gate_linux.sh` (`gate.sh:42`), and `key()` exits non-zero when git fails. Every job that runs a gate-built
   binary declares that same list in `--inputs`.

The verdict is then written once, at the verdict run's code, as `campaign brief`'s Evidence table pasted, not
typed, and it lands with the quest.

The proof:

- A pure selftest mode, `buildkey`, checks two things, and each fails at a93e42475's harness:
  1. `gate.sh bin linux` differs between 0798ac914^ and 0798ac914. Without the fix, both are `b600bea670e7`.
  2. Under `GIT_DIR=/nonexistent`, `gate.sh bin host` exits non-zero and prints no path. Without the fix, it
     exits 0 with `e69de29bb2d1`.
- The other 11 selftest modes pass again at the fixed harness.
- At the verdict run, the four tier jobs, the selftest, and A1's, A6's, A7's, A9's and A13's jobs pass at one
  code, and `campaign status` shows every criterion met.

## 4. What lands now and what splits

**Lands now, as an increment** (`land --upto`, which "May land early" allows): the harness (`gate*.py`, `gate.sh`,
`gate_linux.sh`, `cluster.py`, `power_loss_check.sh`) with section 3's key fix, and the report without its
verdict.

- Its checks fail closed (7f390d, 33742e), and the design re-check approved it at b2ad6664e. That round 2 is
  still uncommitted in the home checkout: commit it before the decision.
- The first architecture review's increment waited on vm-check 261230-200539-269f04, which failed on F6. Landing
  it then would have shipped checks that could not fail (round 1). Those checks can fail now.
- The harness is what `release` A9 runs at the release commit (`verify cluster-gate --deferred`, D247). It is also
  what deposed-turn-held's A4 and torn-founding's A4 run "from cluster-gate's branch or master once it lands".
- Before it lands, merge master into the branch with git. Master has changed two non-campaign files since the
  branch point, `docs/mechanisms/request-deadline.md` and `harness/async_allowlist.tsv`, and neither is a gate
  job's input. Then CI and the `cluster` check must be green at the increment, and the ruling's design re-check
  must pass.
- Afterwards, narrow cluster-gate's file set to the report. Today that file set holds loads-settle-merges (first
  release, D247), consensus-spki-pin and typed-waits.

**What splits:**

- **F10, a release quest** (a gate blocker, D233; release-breaking until its mechanism is known, D247). A GET
  answers 500 "journal file requires exclusive ownership and a singly linked regular inode", an unhandled
  exception on stored data after a crash restart. The check is `validate_file` at Xapiand's completion pin
  (completion:c4d6fabd3 `include/completion/posix_support.h:101-107`), run on every journal file open
  (`posix.h:478`). Both hits are `prefix` GETs of `gate_blobs/b3`:
  - 261231-182745-c52dbd seed 1: node1's launch 5, 4.7 s after its relaunch;
  - 261231-182751-37fc5f seed 14: node2's launch 3, 4.1 s after its relaunch.

  In the round's 52 seeds, no other 5xx fails: the F8 blob-locator 500s are gone, and 14 superseded 500s are
  tolerated as F9. Adding F10 to `TOLERATED` now would reopen "check fails closed". Its criteria:
  - the cause at `file:line`: which file had `st_nlink` other than 1, another owner, or a group- or
    other-writable mode, what made it so, and why a GET opened it;
  - a deterministic test;
  - the fix;
  - kill9 seeds 1-20 pass at the fix on the landed harness.

  If the cause is a transient that puts nothing at risk, D247 sends it to hunt.md, as it did F9.
- **cluster-gate's verdict run** waits (`after`) on F10's quest and on deposed-turn-held (F5, SIGSTOP seed 17's
  signature). torn-founding (F7, power-loss seed 1) gates only `r2-powerloss`, because the sample's power-loss
  seeds are 3 and 4. This replaces the earlier ruling's computed set of every quest touching the gate's inputs.
  D247 moved the tiers' proof to the release commit, so the gate waits only for the quests its failing jobs name.
  A6 and A7 run in the same verdict run, or A7 moves to speed-floor.
- **C10's seed-4 rerun** is optional now: a 5-minute probe on a3c6e0's binary. The job that confirms C10 is the
  verdict run's power-loss job, at the new key.
- **G2 is the owner's.** The full tiers do not fit their bounds. At the head, kill9 averaged 108.3 s over 23
  seeds: 361 minutes for 200, against a 300-minute bound. SIGSTOP averaged 83.0 s: 277 minutes plus a 12-minute
  host build, which fits only if no seed is slow. The options:
  1. Split each tier into ten `--later` checks, each section 3's job over seeds 1-20, 21-40 and so on, with a
     `--budget` net of the host build. A red check names its seeds, no job can void, and none runs past 90
     minutes.
  2. Keep one check per tier, with its bound set from these times and a `--budget`.

  The default is option 1.

The decision: `campaign converge cluster-gate --ruling` with section 3, citing this file. F10's quest is new, and
cluster-gate takes it and deposed-turn-held as `after`.

## 5. Process causes

| Cause | Change that stops it |
|---|---|
| The adopted ruling's "the report is written once at the verdict" had no check, so the branch wrote a verdict at a code it had already left (ddee24d72, after 45ff1ddf5) | The report carries no verdict before the verdict run, and then only the brief's table (section 3) |
| C4's fix was a retyping with no test ("Fixed in the report"), so only a re-review could confirm it, and that re-review found the next gap | A report finding is fixed by deleting text or generating it, never by retyping |
| The re-check ran at a head red on product defects (F10, F5) and on proof gaps (seed 6, seed 4), with CI running | On a gate quest, a red round goes to the lead's triage, where findings become quests. The correctness re-check runs at the verdict run |
| Closed rows re-listed with Blocking "yes" made the trigger name a closed class | A re-check marks a closed row Blocking "no" and the lead confirms it with `accept --confirm`. Send campaign-v3 the case: the trigger named "check fails closed", but the repeat was C4 to C9 |
| Power-loss jobs declared no builder (journal ruling 12 narrowed them), and the tool accepts a job `--after` a build that declares narrower inputs than the build | A job that runs a built binary declares the builder. For campaign-v3: check that a job's inputs cover its `--after` build's inputs |
| A job's checkout lost its git directory mid-run (e09c21), and `key()` turned that into a path | `key()` fails loudly (section 3). Send campaign-v3 the case with e09c21's log |
| Sample jobs were sized at six seeds per 14 minutes, though the journal already held seed times of up to 173.7 s | Size jobs from measured seed times: one job per tier (section 3) |

No probe job. Every claim above comes from job logs, job specs, `state.json` and the code at the head. The key
checks are read-only git, in `~/.scratch/xapiand/architect-cluster-gate/key_check.sh`.
