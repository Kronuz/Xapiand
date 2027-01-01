# cluster-gate: journal

State: waiting on jobs (evidence round at 7a10838b1; ids follow): increment per the converge ruling: 261231-213104-51ba62 261231-213135-7063f0 261231-213142-88c668 261231-213149-7b69b5 (host build, selftest all modes, buildkey fails-without at a93e42475's harness, `cluster` check); CI on the push
Quest: .campaign/xapiand/quests/cluster-gate.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; older entries and the rounds' review answers and job ids are in
cluster-gate-history.md.

- Converge increment (2026-12-31, ruling per the architecture review at Xapiand:a6bd25bbb, sections 3 and 4).
  Merged master (Xapiand:cd2f68a57) at ce1627ff9, clean. Xapiand:7449d0b3b: BUILD_INPUTS names gate.sh and
  gate_linux.sh; `key()` fails when git cannot read the tree (`gate.sh bin`, `host`, `linux`, `fuzz*` exit 2 with
  no path); `gate.sh inputs` prints the list as `--inputs` globs; selftest mode `buildkey`; the selftest tally
  counts failed modes ("1 of 1 failed"), so a fails-without run shows a failed test. Xapiand:7a10838b1: the
  report without its verdict (Rows' State, Gate sample, Jobs, Verdict gone), F10 added, "The verdict run" added.
  Under quiet light: `buildkey` passes at the fix (linux keys 598397ca9912 at 0798ac914^, de02aa6d8f74 at
  0798ac914; no git: exit 2, no path) and fails at a93e42475's harness (b600bea670e7 both; no git: exit 0,
  `host/e69de29bb2d1/xapiand`), as the review predicted; the five pure modes pass.

## Next

1. The increment's jobs (State): selftest, buildkey fails-without, `cluster` check, host build, CI. Then the lead's
   design re-check of the ruling and `land --upto`.
2. The verdict run, once blob-get-after-relaunch (F10) and deposed-turn-held (F5) land: the commands below.

## Verdict run (not yet)

Not submitted: SIGSTOP fails on F5 and kill9 on F10 until their quests land. B is the build list `gate.sh inputs`
prints: `CMakeLists.txt,cmake/**,contrib/**,src/**,config.h.in,package_config.h.in,harness/cluster/gate.sh,harness/cluster/gate_linux.sh`. Each command is `campaign job submit --quest cluster-gate` plus:

1. Host build: `--minutes 30 --cpus 4 --inputs "$B" --what "host xapiand of the verdict run" -- harness/cluster/gate.sh host`
2. Linux build: `--env JOBS=3 --minutes 30 --cpus 4 --inputs "$B" --what "Linux xapiand of the verdict run" -- harness/cluster/gate.sh linux`
3. kill9: `--for A2 --for A3 --after HOST --minutes 75 --long "the kill9 sample tier, one job whose exit is its verdict (ruling 12-31)" --inputs "$B,harness/env.sh,harness/cluster/run.sh,harness/cluster/gate_faults.py,harness/cluster/cluster.py" --what "A2/A3 kill9 seeds 1-20, --budget 73" -- sh -c 'harness/cluster/gate.sh faults --tier kill9 --seeds 1-20 --budget 73 --bin $(harness/cluster/gate.sh bin host)'`
4. SIGSTOP: item 3 with `sigstop` for `kill9`.
5. Partitions: `--for A2 --for A3 --after LINUX --minutes 30 --inputs "$B,harness/env.sh,harness/cluster/run.sh,harness/cluster/gate_faults.py,harness/cluster/cluster.py,tools/vm/**,harness/cluster/gate_vm.py,harness/cluster/checklist.py,harness/cluster/vm/**" --what "A2/A3 partition seeds 1-5 on 3 VMs, --budget 22" -- sh -c 'harness/cluster/gate.sh vm-faults --tier partition --seeds 1-5 --budget 22 --bin $(harness/cluster/gate.sh bin linux)'`
6. Power loss: `--for A2 --after LINUX --minutes 30 --cpus 2 --inputs "$B,harness/env.sh,tools/vm/**,harness/cluster/vm/**,harness/power_loss_check.sh" --what "A2 VM power loss seeds 3 and 4" -- sh -c 'for s in 3 4; do harness/power_loss_check.sh --bin $(harness/cluster/gate.sh bin linux) --seed $s --out "$JOB_OUT/pl$s" || exit 1; done'`
7. At the same code: the selftest (as this round's), `campaign verify cluster-gate --for A1`, the VM checklist, the
   stale-journal probe (A13), the R9 smokes, and A6's and A7's jobs once the lead scopes them.

A tier job whose `state.json` shows a voided attempt counts only when no attempt's log prints a seed `FAIL`.

## Blocked on

Nothing. The verdict run waits on quests blob-get-after-relaunch and deposed-turn-held (the ruling); G2 (tier
bounds) is the owner's.

Waivers: none.

## For the lead

- campaign-v3 cases (review section 5): a job's inputs should cover its `--after` build's inputs; e09c21's
  checkout lost its git directory mid-run and the old `key()` turned that into a path; a voided attempt after a
  FAIL line is a failure, not a requeue (261230-200045-7b62f7 and four more).
- 261231-182733-33742e (the fails-without at a93e42475's harness) printed `SELFTEST <mode>: FAIL` lines the tool's
  FAILED_TEST does not read, so it counted as "no failed test". The tally line now reads as a runner's
  ("N of M failed"), so this round's fails-without counts.
- After the increment lands: narrow cluster-gate's file set to the report (review section 4).

## Hunt rows for the lead

- F6 (moved out of hunt.md, the lead's file): a token join never asks multicast: an empty directory started with
  XAPIAND_TOKEN and no `--seed` exits "cluster: joining <id>: no seed to ask" (src/cluster/identity.cc:503-504),
  while docs/design/cluster-membership.md M2 says it "finds its cluster by multicast or `--seed`". `token create`
  prints the command with `--seed` (src/cluster/server.cc:378-379). Decide: multicast discovery for the join, or
  correct M2. Pending the owner (default: after the release).
- The tool counts 261231-124056-4858d7 (consensus RPC lane smoke) as "ran other code" at 45ff1ddf5 although its
  only declared input, harness/cluster/gate.sh, and its `--ref` consensus 1f288fc1 are unchanged since 52772cf8f:
  for campaign-v3, if that is not intended.

## Evidence

Jobs prove criteria by their tags (`--for A1`). Earlier rounds' ids are in cluster-gate-history.md.

| Criterion | Evidence |
|---|---|
| A1 | this round: `cluster` check 261231-213149-7b69b5; VMs at the verdict run |
| A2 | this round: selftest all modes 261231-213135-7063f0 (after host build 261231-213104-51ba62), `buildkey` fails-without at a93e42475's harness 261231-213142-88c668; tiers at the verdict run |
| A3 | the verdict run's three fault tiers |
| A6 | open: cluster's A6 jobs at Xapiand:63b37b04e ran under no consensus-fetch-macos load (report "R6"); the lead scopes the rerun |
| A7 | open: no T11/T12/Q14 job exists (report "R7"); verdict run or speed-floor (review section 4) |
| A9 | 600 s smokes at ddee24d72829: fuzz_rpc_methods 261231-165041-370d66 and fuzz_index_pattern 261231-165042-85f3a8 (build 261231-165040-431905), RPC lane 261231-165044-42e62b (build 261231-165043-5e53c8); rerun at the verdict run; sanitizers: CI |
| A11 | D113 (PLAN.md): Q4 is 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A12 | docs/gates/cluster-release.md |
| A13 | pins: strata b0e267e7 contains strata-journal-behind's a16bd14f; consensus 1f288fc1 pins no strata; probe at the verdict run |

A4 is quest cluster-gate-sim; A5, A8 and A10 are quest cluster-gate-rows.

Findings: F1-F10 in the report; F10 is quest blob-get-after-relaunch.

## Result

docs/gates/cluster-release.md (rows, procedures, findings, the verdict run); harness/cluster/gate*.

## Rulings I made

1. Writes carry no `node` in the R2 history: the receiving node may only forward, and the checker's
   "never reads behind a write it acknowledged" is about the acknowledging node (first smoke refused a
   restarted follower's older snapshot, which D4 allows).
2. The partition tier runs on VMs only: process nodes dial advertised addresses, so the proxy mesh cannot cut
   member traffic.
3. VM formation is multicast plus node 1's token, no seed (GATE_VM_FORMATION=seed for the other path).
4. One node faulted at a time (a minority of 3); nodes log at --verbosity 3 so R3 sees "leads its group in term".
5. The probe's journal is `.xapiand/groups` and `.xapiand/groups.replicas` (the replica list is `<journal>.replicas`,
   journal-durability.md): an operator's journal backup takes both. "Every file byte-equal" is every file outside
   those two.
6. Every round 2 job is `--inputs`-scoped and its builds keyed by input trees, so harness edits elsewhere (R5, R8,
   R10 work) do not void the 200-seed tiers. The partition tier's first job is a canary the other 39 run after.
7. The fuzz build leaves `fuzz_index_pattern` out until master links it; the consensus fuzz runs in Xapiand with
   `--ref CONSENSUS=consensus@1f288fc1`, each part in its own directory (rpc_fuzz.sh writes its log there).
8. Connection reuse lives in `cluster.py` (`call`), one mechanism for gate_faults, the checklist and `ready`: it
   is outside my file set (`harness/cluster/gate*`), edited on the lead's assignment ("do the same in
   cluster.py"); the lead adds it to the file set. No retry on a reused connection: a stale one is detected before
   the send (readable at EOF), and a retried write could apply twice.
9. A write whose connection failed (never sent) is `fail`, not `info`: it cannot have taken effect, so the checker
   may rely on it. A sent request without an answer stays `info`.
10. The readiness diagnostic (ready() logs why a node never answered) is not in cluster.py this round: cluster.py is an
   input of the 68 queued kill9/SIGSTOP jobs at 9455e9abb, and changing it voids them; the node log already names the
   exit. It goes in with the next round that changes cluster.py.
11. The VM nodes join with the command `token create` prints (token and `--seed`), not multicast: the product
   joins only through seeds (F6), and the printed command is the operator's. GATE_VM_FORMATION is gone; one path.
12. The gate sample's two power-loss runs are seeds 3 and 4: the harness's pre-mkfs replays (Blocked on 1) test no
   product state, and the offline RNG replay shows these seeds' entries all land after the mark; their 40 marks
   and 20 entries are the full check. New power-loss jobs declare the inputs the check reads (no gate_vm.py,
   gate_faults.py, checklist.py or cluster.py), so VM harness edits stop voiding them.
13. 5xx judgment: 503 and 504 are unavailability (`info`, no failure); `superseded` 500s are tolerated and counted
   (F9: the write did not commit, an error-code nuance by D247, a hunt row); `blob-locator` and any other 5xx fail
   the seed (a read that fails on stored data, or a dispatch exception, is a wrong answer or a crash).
14. gate.sh stays unchanged this round: it is an input of the host and Linux builds, power loss and the fuzz
   jobs, so C1's output fix is in gate_faults.py (`$JOB_OUT` before `CLUSTER_VM_OUT`); only the guests' system
   journals stay in the checkout. A later round that changes gate.sh anyway adds `--out "$JOB_OUT/vm"`.
15. The fault tiers' commands gain `--budget` (the job's minutes less one, less the VM boot for partitions), so
   their jobs are new submissions at the head, not reruns.
16. The final SIGTERM's exits are judged (exit 0 within the 10 s grace), the reviewer's C2 fix, though G3's
   `sigterm` tier stays the lead's: F5's shutdown hang now fails its seed where it shows.
17. A13's refusal line is F3's current text ("a layout no release wrote") or a journal-behind one
   (`REFUSAL`): stale-journal-refusal changes the text and the pattern with it.
18. The selftest's tally line says "N of M failed" so the tool's FAILED_TEST reads a failed mode (a fails-without
    is a job whose log shows a failed test); the per-mode `SELFTEST <mode>: PASS|FAIL` lines stay.
19. `buildkey` runs the harness's gate.sh in an empty repository whose HEAD is each commit, its objects the
    checkout's (alternates): the key of a commit's tree under that gate.sh, with no checkout and nothing written to
    the checkout's repository.
20. gate_linux.sh's default OUT assignment fails the script when `gate.sh bin linux` does (set -e), not in a
    `${1:-$(...)}` expansion.
