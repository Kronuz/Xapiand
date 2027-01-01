# cluster-gate review: correctness

Commit: Xapiand:b2ad6664efd3774aedfac8de8ae184ca1909b090
Verdict: CHANGES
Date: 2026-12-31

Round 2, a scoped re-check of fix round 1 (`git diff a93e42475..b2ad6664e -- harness docs`, the journal's "Review
round 1" table). The harness fixes hold: each of C1, C2, C3 and C5 is closed at `file:line`, and a job at the fixed
code shows it, with a fails-without job at a93e42475's harness. The checks now fail what they must, and the round's
own jobs show it. Three of its fault jobs fail, on the product. The report and the journal do not carry those
results (C9). Power-loss seed 4 ran the Linux binary that the lead rebuilt because it could hold another tree's
objects (C10).

## Evidence I relied on

Host jobs at Xapiand:b31807063 (code of 1346ff323; the head adds only `gate_linux.sh`, which they do not run). VM
jobs at Xapiand:f8b1fc448 (code of 0798ac914 = the head's). Each log read under `~/.scratch/campaign/jobs/<id>/a1/`.

- Selftest 261231-182730-7f390d: 11 of 11 modes PASS (leaders, minority, answers, verdict, control, crash,
  nowrites, nemesis, stuck 90.0 s, budget 133.0 s of 168, stalejournal).
- Fails-without 261231-182733-33742e (the same modes, `--harness $JOB_REF_OLD` = a93e42475): 9 of 9 FAIL. leaders
  sees no split. minority and answers have no judgment. crash, nowrites and nemesis exit 0. budget has no
  `--budget`. stalejournal exits 0 and claims a refusal for both stubs.
- kill9 1-24: 261231-182745-c52dbd (1-6, exit 1), -182748-b9f4e1 (7-12, 0), -182751-37fc5f (13-18, 1),
  -182755-a6dc64 (19-24, 0). SIGSTOP 1-24: -182759-75f083, -182803-d92fd2, -182812-1997c1 (0), -182808-baf304
  (13-18, 1). One attempt each, none voided.
- A13 261231-182827-57976d: exit 65 and the refusal line at both starts, 27 files byte-equal, RESULT ok.
- Cluster check 261231-182834-3d2d92: 7 of 7 items on 3 and 5 processes, GREEN.
- VM rerun: Linux build 261231-193607-a3c6e0 (rebuilt at 19:40, `b600bea670e7/xapiand`, 627,616,880 bytes).
  Partition 1-5 261231-193607-430b09, 5 of 5 ok. VM checklist 261231-193607-7e9fe1, 7 of 7 items at 3 and 5
  guests, GREEN. Power loss seed 3 261231-193608-9cdd21 PASS. Seed 4 261231-182944-94121a PASS, on the old
  binary (C10).

## What I checked myself

`round2_scan.py` in `.scratch/xapiand/review-cluster-gate-correctness/` (home checkout) prints, for each seed of
the named jobs, the verdict fields, R3 recomputed from the node logs with the fixed regex, busy refusals per node
and the cut side's outcomes. Rerun it with `python3 -I round2_scan.py <job ids>`. No probe job was run.

- C1: on real logs the regex keys by path. kill9 seed 1 gives `('gate', 1): node1`, `('gate', 2): node3`,
  `('gate', 3): node1`. Partition seed 3 has gate terms 1-4 on three nodes. 0 splits in every seed of the round.
- G1 and the partition job: operations inside a cut, per seed, were 981, 3,646, 1,148, 24 and 4,085. None was
  answered `ok` inside its cut. Four cut-side `ok` answers (seed 4: one write; seed 5: one write, then a read and a
  write) were each invoked inside a cut and answered after its `healing` line. That is legitimate, and faultlab's
  checker judges them with the rest of the history.
- Acknowledged counts are real: `ok` answers from the history (for example, kill9 seed 1: 9,595 of 10,867 writes).
  The per-index count covers the `w*` clients' writes after the first fault.
- SIGSTOP seed 17 (job -182808-baf304) fails on F5's signature only. node2 logs 25 "its turn did not come in time"
  refusals and 2 "HTTP is busy" lines, its final SIGTERM exit is -9 (it outlived the grace), and "gate/k1: no write
  acknowledged after healing in 90 s". The seed took 176.5 s, and the job exited 1 inside its bound.
- kill9 seeds 1 and 14 fail on a 500 that is new to the gate (F10 below). Seed 6 was not run: "142 s left of the
  14-minute budget".
- `gate_linux.sh:42` `tar -xmf` stamps the tree with the time it was unpacked. Every source is then newer than
  every object in the persistent `~/cg/build`, so ninja recompiles each unit, and ccache keys by content, so no
  other tree's object can return. The change is correct. The timeline below (C10) shows the defect it fixes was
  live for this quest's own binary.
- `gate_selftest.py` review: each mode feeds a bad input to the real code, and none can pass vacuously.
  - The pure modes call `gate_faults.leaders`, `minority`, `answers_5xx` and `verdict` on planted data. The split
    uses the product's own line format, and each mode has a negative control: two terms, refused writes, writes
    after healing, majority writes, 503 and 504.
  - `control` requires a real kill9 seed to pass.
  - `crash` aborts node2's first launch under `sigstop`, so the nemesis never kills, and it requires exit 1 and an
    "unasked" crash.
  - `nowrites` patches the module globals that `put` calls.
  - `nemesis` raises from `Cluster.kill9`.
  - `stuck` and `budget` pause node2 for good at converge.
  - `stalejournal` runs the real probe against stubs.
  - One weakness: each run mode goes through `--one` in a fresh interpreter, so its patches die with it. A mode
    that raises prints FAIL rather than PASS.

## Findings

| ID | Blocking | Kind | Introduced | Where | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| C1 | yes | defect | this branch | `harness/cluster/gate_faults.py:77`, `:133-140`, `:515` | **Closed.** Leaders are keyed by the index path without `xapiand://<node>/`. A job's seeds keep their history and node logs under `$JOB_OUT`, ahead of `CLUSTER_VM_OUT`. | Selftest `leaders` PASS 261231-182730-7f390d, FAIL at a93e42475 (261231-182733-33742e). Real logs: 261231-182745-c52dbd seed 1. Partition logs kept: 261231-193607-430b09 `out/partition/seed-*/node*/node.log` | Done | check fails closed | |
| C2 | yes | defect | this branch | `cluster.py:269-280`, `:347`, `:361-367`; `gate_vm.py:155`, `:171`; `gate_faults.py:118-130`, `:371`, `:399`, `:421-470`, `:492` | **Closed.** Any exit the harness did not cause counts as a crash. Exits at the final SIGTERM must be 0. A nemesis or client that raises, or no healed fault, is a harness error. Each index must acknowledge writes under faults, and each key one fresh write after healing. A 5xx other than 503, 504 or `superseded` fails the seed. | Selftest `crash`, `nowrites`, `nemesis`, `answers`, `verdict` PASS at the head; `crash`, `nowrites` and `nemesis` exit 0 at a93e42475. At work in the round: kill9 seeds 1 and 14 fail on a 500 (F10), and SIGSTOP 17 on an exit of -9 | Done | check fails closed | |
| C3 | yes | defect | this branch | `gate_faults.py:78`, `:306-346`, `:481`, `:523` | **Closed.** Converge runs inside one 90 s deadline, each seed has a bound, and `--budget` skips seeds that no longer fit, with exit 2. A failing seed now ends its job red inside the bound. | Selftest `stuck` (converge 90.0 s), `budget` (exit 1 after 133.0 s of 168, seed 917 exit 2), `budget` argparse FAIL at a93e42475. SIGSTOP 17 failed in 176.5 s, one attempt, no void | Done | check fails closed | |
| C4 | yes | defect | this branch | `docs/gates/cluster-release.md:158-185`, `:318-343` | **Closed for the sample it describes.** Every attempt is counted (SIGSTOP FAIL on F5, seed 3), acknowledged writes are counted (171,588 and 162,202), and F8 and F9 are listed. The round at the fixed harness is C9. | The rows match the jobs' attempts (round 1's `scan_seeds.py`, `count_outcomes.py`) | Done | report matches every attempt | |
| C5 | yes | defect | this branch | `gate_stalejournal_probe.py:32-34`, `:99-105`, `:261` | **Closed.** A start that never answers counts as a refusal only with exit 65 and the refusal's line. | Selftest `stalejournal` PASS (stubs exiting 70 and aborting: probe exit 1, no claim); at a93e42475 exit 0 claiming a refusal. A13 261231-182827-57976d: exit 65 and the line at both starts | Done | check fails closed | |
| C6 | no | gap | this branch | `harness/power_loss_check.sh:158-159` | A replayed document counts as present on status 200 alone, so one that reads back with other content passes. The write is `{"i": i}`; compare it. | `file:line` | Compare the body | power loss judged by value | |
| C7 | no | nit | this branch | `gate_faults.py:209-224` | "Digests" are a convergence check: each node's `prefix` reads are polled until they equal node1's `linearizable` value, so "equal" means every node served the final value within 60 s per key, not a digest of the replica (documents outside the 12 keys, or other fields, are never compared). Enough for this workload; say so in the report's R3 row. | `file:line` | Name it in R3's procedure (done in round 1) | | |
| C8 | no | nit | this branch | `docs/gates/cluster-release.md:147`, `:289` | The power-loss sample is seeds 3 and 4, chosen while the harness sampled entries before mkfs (journal ruling 12); at the fixed harness, 3 of the 4 seeds run pass and seed 1 fails (F7). The report discloses F7; state the 3 of 4. | 261231-130051-b39126 | One sentence (done in round 1) | | |
| C9 | yes | gap | this branch | `docs/gates/cluster-release.md:158-185`, `:318-343`; journal State and "Review round 1" | The round at the fixed harness is in neither the report nor the journal, and the Verdict "passes except F5 and F7" is not what the head's jobs show. (1) kill9 seeds 1 and 14 FAIL on a 500 that matches no finding (F10): a `prefix` GET of `gate_blobs/b3`, on a node 0.5 to 4 s after its kill9 relaunch, is answered "journal file requires exclusive ownership and a singly linked regular inode". The node log calls it an "unhandled exception in GET /gate_blobs/b3". (2) kill9 seed 6, inside D247's 1-20, was not run: the 14-minute budget left 142 s after five seeds of 112 to 165 s. (3) SIGSTOP seed 17 FAILs on F5 (25 busy refusals on node2, SIGTERM exit -9). This is new evidence, not a repeat of round 1's miscount, but its class is C4's. | 261231-182745-c52dbd seed 1 (node1 launch 5, 53.6 s); 261231-182751-37fc5f seed 14 (node2 launch 3, 57.2 s; node2 healed at 53.1 s); seed 6 "HARNESS seeds 6-6 not run"; 261231-182808-baf304 seed 17; `round2_scan.py` | (a) Add the round's rows to the report: kill9 22 of 23 run seeds pass, with F10 in seeds 1 and 14 and seed 6 unrun; SIGSTOP 23 of 24 pass, F5 in seed 17; partition 5 of 5; power loss 3 and 4. (b) File F10 with its evidence. Whether it becomes a release quest or a hunt row is the lead's call by D247 (the product's code, on main). (c) Run kill9 seed 6 in a job sized for the budget: at 75 to 172 s a seed, 4 seeds fit 14 minutes. (d) Set the Verdict from (a). Test: the report's rows match `round2_scan.py` over the round's jobs | report matches every attempt | round 1 (seed 6 only: the `--budget` jobs' sizing) |
| C10 | yes | gap | this branch | `harness/cluster/gate_linux.sh:42` (before 0798ac914); journal State "seed 4 94121a kept (its inputs unchanged)" | Power-loss seed 4 261231-182944-94121a (started 19:09) ran the `b600bea670e7` binary from build 261231-182928-7201d0, attempt 2 (19:01 to 19:09). That build predates `tar -m`. Its tree was stamped with b31807063's commit time (18:27:13), and the persistent VM build already held torn-founding's objects, from 261231-173454-922a4c at fda1769184 (18:24 to 18:34, built after that stamp). fda1769184 differs from the head's product code in `src/cluster/identity.cc` and `identity.h`: torn-founding's fix for F7, the power-loss founding path. So ninja could keep torn-founding's objects in that binary. This is the defect 0798ac914 fixes, and the reason the lead rebuilt it. The job's declared inputs did not change, but the binary it ran is not known to be the head's code. | Job timelines (`state.json` began and ended); `git diff b31807063 fda1769184 -- src`; a3c6e0 rebuilt the path at 19:40 | Rerun power-loss seed 4 on the rebuilt binary: one light VM job, about 5 minutes | evidence runs the code it names | |

Non-blocking notes, for the lead:

- `campaign status` reads 261231-182733-33742e as "its log shows no failed test". The selftest prints
  `SELFTEST <mode>: FAIL ...`, not a line that starts with `FAIL`, yet the log shows 9 of 9 modes failing at
  a93e42475. Either the selftest also prints `FAIL <mode>`, or this is a campaign-v3 case. Otherwise
  `campaign accept --confirm` may refuse the job.
- `stuck` is not in the fails-without set. At a93e42475 it would take the old 60 s-per-key converge, so it is left
  out for time. Its fix shows only at the head (90.0 s), and `budget`'s fails-without covers the bound half of C3.
- F10 is product code on main, a hunt candidate unless the lead makes it a release quest. A read answered 500 is
  an error, not a lost or wrong answer. The unhandled exception reaching the HTTP dispatch is F1's and F9's shape.
- The `superseded` tolerance (`gate_faults.py:82`) narrows the 5xx check to the D247 ruling on F9, as round 1's
  note asked. One superseded 500 appears in partition seed 5, and it is correctly not failing.

## Not run

- No probe job. Every conclusion above reads the round's jobs.
- CI at the head (running when this was written).
- The `--later` tiers at any commit. Power-loss seed 4 on the rebuilt binary (C10's fix). kill9 seed 6 (C9's fix).
- The root cause of F10 in the product: whether it is a race between a relaunch's journal check and a link or
  rename elsewhere in strata.
