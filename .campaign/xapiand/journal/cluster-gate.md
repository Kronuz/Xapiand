# cluster-gate: journal

State: waiting on jobs 261231-182730-7f390d 261231-182733-33742e 261231-182745-c52dbd 261231-182748-b9f4e1 261231-182751-37fc5f 261231-182755-a6dc64 261231-182759-75f083 261231-182803-d92fd2 261231-182808-baf304 261231-182812-1997c1 261231-182827-57976d 261231-182834-3d2d92 261231-182928-7201d0 261231-182931-ba795c 261231-182936-1a80aa 261231-182940-e09c21 261231-182944-94121a (evidence round at 1346ff323; ids follow): selftest at the head and against a93e42475 (fails-without), kill9 and SIGSTOP 1-24 with --budget 14, A13, the cluster check, a Linux build at -j3 (261231-165028-71194b ran out of memory four times, so its VM jobs were skipped), then the partition tier, the VM checklist and power loss seeds 3 and 4 after it. The lead reruns nothing of its own: the builds, fuzz smokes and RPC lane at ddee24d72 still count (inputs unchanged); its fault jobs there still queued or running (261231-165034-ea1168, -165034-ec789c, -165035-f1485d, -165036-4426cc, -165037-eb9f26) run the old harness and are superseded: the lead's to cancel.
Quest: .campaign/xapiand/quests/cluster-gate.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Finishing step (2026-12-31): merged master (Xapiand:8147e8dd0) at 45ff1ddf5; the one conflict, `.campaign/xapiand/hunt.md`,
  resolved to master's text: the branch no longer edits the lead's file (its F6 row is under "Hunt rows for the
  lead"). The merge changes product code (strata b0d2321f to b0e267e7, which still holds a16bd14f; src/cluster,
  src/database, src/main.cc, src/manager.cc, CMakeLists.txt), so every row's job but the RPC lane's reruns (State).
  Wrote the report's "Gate sample" table, F7 (torn founding), the findings' quests and the Verdict, from the
  jobs' logs: the sample passes at the code it ran (52772cf8f, c5dcd6317, 37a93c21a).

- Fix round 1 (2026-12-31, reviews cluster-gate-correctness and -design, both CHANGES at a93e42475). Harness only
  (gate_faults.py, cluster.py, gate_vm.py, gate_stalejournal_probe.py, new gate_selftest.py) and the report;
  gate.sh unchanged, so the builds, power loss and fuzz jobs keep counting. Answers by finding id below
  ("Review round 1"). Local iteration under quiet light at the head's host build (b600bea670e7): every
  gate_selftest mode passes (control, crash, nowrites, nemesis, stuck, budget, stalejournal, and the four judgment
  modes); against a93e42475's harness the four judgment modes fail (leaders sees no split, no cut-side, 5xx or
  exit judgment).

## Next

1. The evidence round's jobs (State). Then `campaign accept cluster-gate correctness|design --confirm` per finding.
2. At F5's quests' landing (adopt-answers-waiters, deposed-turn-held): SIGSTOP seeds 3, 57, 62, 92, 146, 151, 159,
   then r2-sigstop. At torn-founding's: power-loss seed 1, then r2-powerloss.

## Review round 1

| ID | Answer |
|---|---|
| C1 | Fixed: R3 keys leaders by (index path without `xapiand://<node>/`, term), `gate_faults.leaders`; seeds' histories and node logs go to `$JOB_OUT` before `CLUSTER_VM_OUT`, so the partition tier keeps them (gate.sh untouched: the guests' system journals still land in the checkout). Probe: selftest `leaders` (fails at a93e42475) |
| C2 | Fixed: `cluster.py` accounts every exit the harness did not cause (`Node.crashes`, read at each launch and at the end); the final SIGTERM's exits must be 0 within the grace (`close()` returns them); a nemesis or client exception, or no healed fault, is a harness error; each index must acknowledge writes sent after the first fault, and converge writes one fresh value per key; 5xx answers are counted per status and kind (`answers_5xx`), blob calls negotiate JSON errors so the message arrives. Probes: selftest `crash`, `nowrites`, `nemesis`, `answers`, `verdict` |
| C3 | Fixed: converge runs inside one 90 s deadline; each seed has a bound (420 s) and `--budget MINUTES` (the job's bound less setup) caps it and skips seeds that no longer fit (exit 2), so a job exits red inside its bound, never a void. The report counts every attempt (a voided attempt after a FAIL line is a failure). Probes: selftest `stuck` (FAIL in 91.4 s), `budget` |
| C4 | Fixed in the report: SIGSTOP sample FAIL on F5 (seed 3, attempt 1 of 261230-200045-7b62f7), F5's 7 seeds in 9 attempts, acknowledged writes (kill9 171,588 of 196,064; SIGSTOP 162,202 of 171,825, from the reviewer's count_outcomes.py), F8 (blob-locator 500s) and F9 (superseded 500s); Verdict "passes except F5 and F7, each a release quest" |
| C5 | Fixed: a start that never answers is a refusal only with exit 65 and the refusal's line (`REFUSAL`, F3's text or a journal-behind one); anything else is a crash and the probe fails. Probe: selftest `stalejournal` (stubs exiting 70 and aborting at the stale start: probe exit 1, no refusal claimed) |
| G1 | Fixed: during each cut a writer and a `linearizable` reader send to the cut node (3 s timeouts); `minority` flags any `ok` answer invoked and completed inside the cut window (fault lines `cut` to `healing`); a partition seed with no operation inside a cut is a harness error. Probe: selftest `minority`; the partition job shows `minority.inside` per seed |
| C6-C8, G2-G10 | C7, C8: one sentence each in the report. C6 not done (power_loss_check.sh is an input of the power-loss jobs; a body compare voids them): for the lead. G2 (bounds), G9 (F6, D141): the lead's. G3's close exits are judged now (C2); G4-G8 untouched |

Per-seed times (G2): the sample's kill9 75.6-173.7 s (mean 108), SIGSTOP 73.8-252.3 s (mean 124), partition
118.9-164.6 s; at 1346ff323 under quiet light, seed 1: kill9 81.9 s, SIGSTOP 132.5 s (both ok; SIGSTOP 1 answered
one tolerated superseded 500). This round's jobs add theirs (`seconds` in summary.json).

## Blocked on

Nothing. Old blocks, answered: power-loss sampling (option a, the lead's Xapiand:b5bb3ef95); F5 is quests
adopt-answers-waiters and deposed-turn-held; torn-founding is F7's quest; F4 landed (umask-state-dirs).

Waivers: none needed at 45ff1ddf5 (the merge changes the code of every failed job below, which clears it). If
the lead lands without the merge, these needed `land --waive` at ba9d5fa29:
- 261230-200031-8b0c09, -200033-44936e, -200035-b7b6c4, -200035-17a0e0 (kill9 61-66, 73-78, 97-102, 91-96):
  harness, "FileNotFoundError: ... host/2da1c7bcadb9/xapiand" (claimed before the new host build ended).
- 261230-201741-379fec (kill9 73-78), 261230-200058-4ab0fb (SIGSTOP 109-114), 261230-200059-82daf6 (115-120):
  host load, "reached its 15-minute deadline", 5 seeds ok each (seed 77 at 165.4 s, 112 at 202.1 s, 118 at 155.6 s).
- 261230-200103-e5223c (SIGSTOP 145-150), 261230-200104-f58831 (151-156): product F5, "seed 146 sigstop: FAIL
  digests differ" (attempt 1), "seed 151 sigstop: FAIL gate/k0: no linearizable read in 60 s" (attempt 3).
- 261231-130051-b39126 (power-loss seed 1): product F7, "the node exited 78 at start on /home/cluster/replayed".
All are past the gate sample; the product ones rerun at their quests' landing.

## For the lead

- campaign-v3 case (C3): an attempt quiet voided after it printed a FAIL line is a failure, not a requeue
  (261230-200045-7b62f7, -200051-d502a4, -200052-88b0d5, -200055-8d0218, -200105-9f4486 each passed on a retry).
- Hunt row F9 (superseded 500s, F1's class) and the blob-locator check (F8) at the rerun; C6's body compare in
  power_loss_check.sh.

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

Jobs prove criteria by their tags (`--for A1`). Round 2's ids are in docs/gates/cluster-release.md "Jobs".

| Criterion | Evidence |
|---|---|
| A1 | at 1346ff323: processes 261231-182834-3d2d92 (`cluster` check); VMs 261231-182936-1a80aa (after Linux build 261231-182928-7201d0). Sample: 261231-124115-1a18ef, 261231-123958-6e61af at 52772cf8f |
| A2 | at 1346ff323: selftest 261231-182730-7f390d, fails-without at a93e42475's harness 261231-182733-33742e; kill9 1-24 261231-182745-c52dbd, -182748-b9f4e1, -182751-37fc5f, -182755-a6dc64; SIGSTOP 1-24 261231-182759-75f083, -182803-d92fd2, -182808-baf304, -182812-1997c1; partition 1-5 261231-182931-ba795c; power loss seeds 3 and 4 261231-182940-e09c21, -182944-94121a. The sample's at 52772cf8f and c5dcd6317 are in the report. Reviewer's probe 261231-172712-241890 at a93e42475: failed, as C1 and C2 predicted |
| A3 | the same process and partition jobs, and the selftest (`leaders`, `minority`) |
| A6 | open: cluster's A6 jobs at Xapiand:63b37b04e ran under no consensus-fetch-macos load (report "R6"); the lead scopes the rerun |
| A7 | open: no T11/T12/Q14 job exists (261124-160825-6198e5 and -b2b5ef are RESTORE A/B/A at rf = 1 only; report "R7") |
| A9 | 600 s smokes at 52772cf8f: fuzz_rpc_methods 261231-124038-e571d5 and fuzz_index_pattern 261231-124046-e5206f (build 261231-124032-4ee566), RPC lane 261231-124056-4858d7 (build 261231-124050-615df8); sanitizers: CI at the head |
| A11 | D113 (PLAN.md): Q4 is 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A12 | docs/gates/cluster-release.md |
| A13 | pins: strata b0e267e7 (and b0d2321f) contain strata-journal-behind's a16bd14f; consensus 1f288fc1 pins no strata; probe 261231-182827-57976d at 1346ff323 (refusal = exit 65 and its line); selftest `stalejournal` in 261231-182730-7f390d. Sample: 261231-124104-8c1e04 |

A4 is quest cluster-gate-sim; A5, A8 and A10 are quest cluster-gate-rows (the lead, 2026-12-30 and 12-31).

Examined, not evidence (round 1, report "Jobs" last paragraph): 261230-003907-7ca8ce (F2, exit 2), 261230-003926-11b6ac
(Linux build: deadline, then OOM), 261230-003941-e8d2b1 (probe path), 261230-004422-5d40eb (fuzz link),
261230-004516-1949b0 (kill9 seeds 1-6 passed at 2efe4c7df, superseded), 261230-004504-60cad8 (host build),
261230-010240-48df13 (F1 repro), 261230-004423-b069ef (cancelled), the skipped 261230-004027 to -004411.

Findings: F1, F3 (report "Findings"); F2 resolved by the lead.

## Result

docs/gates/cluster-release.md (rows, procedures, jobs, findings); harness/cluster/gate*.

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
