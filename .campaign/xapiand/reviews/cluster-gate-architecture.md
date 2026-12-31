# cluster-gate review: architecture

Commit: Xapiand:e907f9697 (quest head; master Xapiand:1b49e2e37, campaign records only past the merged 42af96e31)
Verdict: Key each row to the code it must hold at: land the gate's harness now, make the R2/R3 seeded tiers, VM power loss and R9 fuzz `--later` milestone checks that `release` reads green at its own commit, split A4 to strata and A5/A8/A10 to a harness-first quest, and run the short rows once, after every release quest whose file set meets the gate's inputs has landed
Date: 2026-12-30

## 1. The blocking rows

The record has no review rounds. The six "evidence rounds" are the tool's own count (`evidence_groups`,
`reviews.py:453`: `--for` jobs grouped by the quest's own diff text). Counted from job states and their notes:

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| 1 `2efe4c7df` (170 jobs: 2 failed, 89 skipped, 77 cancelled) | 0 | 0 | 0 | 2: Linux build OOM (`003926-11b6ac`), probe looked for `.xapiand/journal` (`003941-e8d2b1`) | 4: F1 500 on `rejected`, F3 refusal text, F2 check ran a removed layer (`003907-7ca8ce`), `fuzz_index_pattern` link (`004422-5d40eb`) |
| 2 `2be9db932` (139: 2 failed, 61 skipped, 57 cancelled) | 0 | 1: the Linux build again, exit 3 after round 1's fix (`042834-405cb1`; 61 VM jobs skipped behind it) | 0 | 1: harness port exhaustion (`042851-feee8b`, `042853-f5850d`) | 0 |
| 3 `9455e9abb` (68: 5 done, 63 cancelled) | 0 | 0 | 0 | 0 | 0: all 63 cancelled "head moved to b55c98096", their declared inputs byte-equal there (`git diff --stat 9455e9abb b55c98096 -- <inputs>` is empty) |
| 4 `d9f5b7107` (22: 1 failed, 21 cancelled) | 0 | 0 | 0 | 1: `GuestCluster.start` dropped node 1 (fixed at 7ab3fd24a) | 1: F4 umask (`111329-0a2b58`) |
| 5 `7ab3fd24a` + `c5dcd6317` (187: 50 cancelled, 4 failed, 120 queued) | 1: reruns chained `--after` the old-key host build 8f1a7b, so 4 failed on a missing binary (`200031-8b0c09` and three more) | 0 | 0 | 0 | 0: 50 cancelled by the master merge f044bed3e, which F4's fix needed |
| 6 `309c1aaed` (4 queued) | 0 | 0 | 0 | 0 | 0: a round only because the report gained two lines of job ids |

The totals are 3 product defects (F1, F3, F4), all on main and each moved to its own quest, plus 2 main defects in
configuration and build (F2, the fuzz link). There are 5 harness defects and 1 resubmission error, and 2 rounds
have no row at all (3 and 6). One master merge voided evidence (round 5), and it was a merge the gate needed. The
ruling's class, "a head master keeps moving", explains one round in six. The gate's own commits (harness
fixes, report edits, the cancellation of round 3) explain four.

## 2. The invariant the current shape cannot hold

Hours of gate evidence count only at the code that lands. In this shape that code is a quest head, and the
gate's own harness and report commits move it as often as master does.

- Every job's `--inputs` includes `src/*`, `CMakeLists.txt` and `harness/cluster/gate.sh` (job specs, for example
  `261230-110830-6aec22`), so any harness edit for R5, R8 or R10, which still have no harness, voids every tier.
- `own_text` (`reviews.py:429-438`) excludes only `.campaign/`, so an edit to `docs/gates/cluster-release.md` starts
  a new round (round 6).
- A queued job is cancelled when the head's code moves (`worker.py:1225`). Round 3's 63 jobs were cancelled with
  their inputs unchanged.
- `land` refuses while main changed any non-meta file since the merge base (`reviews.py:765-771`). That is the
  flaw the lead found: a quest cannot stay at an old merge.
- The lead's corrected list (six quests) is enumerated by hand and incomplete. These first-release quests are not
  landed and change gate inputs: `compat-xapiand` (`src/cluster/membership_root.cc`, `src/database/data.*`),
  `consensus-spki-pin` (`src/cluster/**`, `CMakeLists.txt`, the consensus pin and the peer identity on the RPC
  lane), `footprint-residue` (`CMakeLists.txt`) and `loads-settle-merges` (`harness/**/*.sh`, which matches
  `gate.sh`; `campaign status` already shows cluster-gate holding both of the last two).
- `release` lands after the gate, and its A2 renames every identifier in `src/`. No run at cluster-gate's landing
  is a run at the release commit. "Runs once" cannot hold for rows that must hold at the release.

Freezing master fixes the last two bullets only for the freeze's length, which no one can bound while half the
rows have no harness. It does not stop the harness-edit rounds or the round in the report, and it ends at the
rename.

## 3. The design that ends it

Deletion first, no product change:

1. Delete the R1 process half as a separate job. It is the `cluster` check (`run.sh check --nodes 3` and `5`, the
   report's "R1"), and the check already runs it.
2. Stop writing job ids into `docs/gates/cluster-release.md` while jobs run. They go in the journal (meta), and the
   report is written once, at the verdict. Cost: none.
3. Revert nothing. The harness fixes (`1b97092e6`, `7ab3fd24a`) are right, and no product code is on the branch.

Then the existing mechanisms, each keyed to the code its row must hold at:

1. **The harness lands as an increment now** (`land --upto`, which the quest's "May land early" allows). Its
   proof is the smokes already run: kill9 seed 1 with 0 violations (`104216-09fba7`), plus the queued `vm-check`
   (`200539-269f04`), which must pass first. Once it is on master, the quest's own diff is the report alone, and harness edits stop moving the quest
   head.
2. **Soaks are milestone checks.** The R2/R3 tiers (`kill -9`, `SIGSTOP`, partitions, 200 seeds each), VM power
   loss and the R9 fuzz hours become cluster-gate `--later` checks (`set --check NAME=CMD --later`, on the record
   with `--weaken`). The skill says so ("Crash matrices, fuzzing, soaks ... are milestone checks"), and so does
   the quest's own "When done" ("as `--later` light jobs at priority -1"). They run at priority -1 on main at the
   landed commit. A red one is a fix-forward quest, then `verify cluster-gate --deferred`. The crash-model
   exception does not apply, because the gate writes no format. Pass `--later` explicitly, since at critical
   risk the tool otherwise classes a check named crash as a gate (`state.py:519-526`).
3. **`release` reads them at its own commit.** Add a criterion to `release`: cluster-gate's deferred checks pass
   at the release commit (`verify cluster-gate --deferred` there). Once `release` starts, its file set `**` holds every
   other quest's start. That is the freeze, and it lasts one soak window.
4. **The short rows stay cluster-gate's `--for` evidence:** A1 (the `cluster` check, plus `vm-check 3` and `5`),
   A6, A7, A9 (CI's sanitizers), A11 to A13. Each is a job of minutes, or an exclusive run of at most 10 minutes,
   so a merge of main reruns them cheaply. They run once, after every first-release quest whose `files` meet the
   gate's inputs has landed. Compute that set from state.json (file set intersected with the job inputs); do not
   list it by hand. Then: one `--merge-main`, one round, land.

The proof:

- The increment's CI is green at its head. CI failed at b55c98096 and is queued at e907f9697: root-cause it
  before landing.
- `campaign status cluster-gate` shows one evidence round after the increment.
- The deferred checks pass at cluster-gate's landing commit and again at the release commit.

## 4. What lands now and what splits

Lands now: the harness increment (`harness/cluster/gate*`, `cluster.py`'s connection reuse, the report skeleton).
It needs no merge, because master's commits past 42af96e31 are `.campaign/` only.

What splits (`converge --split`):

- **`cluster-gate-sim`, in strata (A4):** a seed range and a step budget for `group_sim_test`
  (`test/group/sim_test.cc:756`, `:1011`, `:1064`). Its job runs in strata at Xapiand's pin. The tool refuses to
  cite a strata job from a Xapiand quest (status: "ran in /Users/kronuz/code/Kronuz/strata").
- **`cluster-gate-rows` (A5, A8, A10):** the harness first (the failover timing loop, the ingest/search/agg driver
  with the alpha.11 Linux build, the per-group samplers), landed with smokes. Then its measurements run at the
  release candidate under the same rule as section 3's short rows.

The rest of cluster-gate then waits only on the computed set. The soak queue now at c5dcd6317 (120 jobs) keeps
running as probes. A defect a probe finds becomes its own quest, as F1, F3 and F4 did.

## 5. Process causes

| Cause | Change that stops it |
|---|---|
| 200-seed tiers were queued against a harness still being fixed (5 harness defects in rounds 1 to 4) | One seed per tier as a probe until the tier passes once on the landed harness; full tiers only after that |
| Soak rows ran as `--for` quest evidence, against the quest's own "When done" and the skill's milestone-check rule | `--later` checks; `release` reads them at its commit |
| A report edit counts as an evidence round (`reviews.py:435` excludes only `.campaign/`) | Job ids go in the journal until the verdict; send campaign-v3 the case (round 6 at 309c1aaed) |
| Head-move cancellation ignored declared inputs: 63 jobs at 9455e9abb cancelled at b55c98096 with byte-equal inputs | Send it to campaign-v3 with its cost: the whole process tier queued again behind the merge |
| The ruling named its class from narrative, and the remaining-quest list was typed by hand (it missed 4 quests and the rename) | Count causes from job notes, and compute the set from file sets and job inputs |
| The critical gate went active with R4, R5, R8 and R10 unrunnable | The rows' harness is its own quest before the gate's evidence starts |

Non-blocking notes:

- R7 (T11, T12, Q14) is a journal-cost measurement. It could move to `speed-floor`, which is parked for the gate
  run at the release candidate. Either way works.
- If the lead reads the move to `--later` as a gate change (memory: gate changes wait for the owner's yes), ask
  the owner. The quest text already prescribes it.

## Addendum (2026-12-31)

Verdict: split A4 to cluster-gate-sim (strata's group_sim_test seed range and step budget) and A5,A8,A10 to cluster-gate-rows (harness first, measured at the release candidate); the rest of section 3 stands.

- Criteria text unchanged (`quests/cluster-gate.md:24-36`): A4 is the 10^7-step, 1,000-seed simulator row; A5, A8, A10 are VM-measured rows.
- A4 runs in strata: `strata:test/group/sim_test.cc:756`, `:1011`, `:1064` still hard-code 8, 16 and 3 seeds, with no seed-range or step-budget input.
- `harness/cluster` on master and `quest/xapiand/cluster-gate` has kill primitives (`cluster.py:303`, `gate_vm.py:168`) and a one-kill functional check (`checklist.py:28`), but no 100-kill failover timing loop, no ingest/search/agg driver against the Xapian-era cluster, and no per-group samplers.
