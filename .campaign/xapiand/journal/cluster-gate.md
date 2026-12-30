# cluster-gate: journal

State: waiting on jobs 261230-004504-60cad8 261230-010415-c4925d 261230-003926-11b6ac 261230-003937-4b56d3 261230-003941-e8d2b1 261230-010240-48df13 (and the priority -1 queue in docs/gates/cluster-release.md "Jobs")
Quest: .campaign/xapiand/quests/cluster-gate.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 (2026-12-30): merged origin/master (Xapiand:81adc7956); wrote docs/gates/cluster-release.md (every row,
  target, procedure, citations) and the gate's harness: harness/cluster/gate.sh, gate_faults.py (R2/R3 seeded runs),
  gate_vm.py (GuestCluster: checklist and faults on VMs), gate_linux.sh (Linux build in document-gate's VM),
  gate_stalejournal_probe.py (copy of job 261124-220619-fb40f3's script). Smoke under quiet light (host binary of
  another slot, harness only): kill9 seed 1, 20 s: ok, 4,642 writes, 6 leaderships, digests equal, 0 violations.

## Next

1. Read the round's jobs; write each row's result into docs/gates/cluster-release.md (a .md edit voids no job).
2. When 261230-003937-4b56d3 shows GuestCluster driving guests: queue the partition tier, `gate.sh vm-faults
   --tier partition --seeds A-B --bin <linux build>` as 40 light jobs of 5 seeds, priority -1, --cpus 6.
3. A4, R5, R8, R10: harness or strata work the lead scopes (report sections "R4" and "R5, R8, R10").

## Blocked on

Lead: F2, the quest's `cluster` check runs `harness/run_all.sh cluster` (unknown layer, exit 2, job
261230-003907-7ca8ce); `cluster` replaced it with `run.sh check --nodes 3` and `5`. A1's process rows run that
command as 261230-010415-c4925d. Lead: R4 needs a seed-range option in strata's group_sim_test (report "R4").
Lead (no cancel here): 261230-004422-5d40eb and 261230-004423-b069ef are void fuzz builds (they build into
their own fresh checkout, which no later job reads); cancel them. Their replacements are c651c4 and 754f14.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | processes 261230-010415-c4925d; VMs 261230-003937-4b56d3 (after the Linux build 261230-003926-11b6ac) |
| A2 | 68 process jobs and 20 power-loss jobs, priority -1, listed in docs/gates/cluster-release.md "Jobs"; partitions held (Next 2) |
| A3 | the same process jobs (gate_faults.py checks leaders per term and digests) |
| A4 | not runnable: group_sim_test takes no seed range (report "R4"); group-heal's 261123-161744-632918 is at strata:04e52312, pin is b0d2321f |
| A5 | not run: harness missing (report "R5, R8, R10") |
| A6 | needs a rerun under load: cluster's A6 jobs at Xapiand:63b37b04e, none under the consensus-fetch-macos load |
| A7 | never run: no T11/T12/Q14 job exists (261124-160825-6198e5 and -b2b5ef are RESTORE A/B/A at rf = 1 only) |
| A8 | not run: alpha.11 Linux build and the ingest/search/agg driver missing |
| A9 | fuzz 13 jobs, priority -1, after builds 261230-005624-c651c4 and 261230-005625-754f14; sanitizers: CI |
| A10 | not run: samplers missing |
| A11 | D113 (PLAN.md): Q4 is 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A12 | docs/gates/cluster-release.md |
| A13 | pins: strata b0d2321f contains strata-journal-behind's a16bd14f; consensus 1f288fc1 pins no strata; probe 261230-003941-e8d2b1 |

Examined, not evidence: 261230-003907-7ca8ce (F2, exit 2); 261230-004027-342b9a and the first 68 A2 jobs
261230-004036 to -004318 (skipped: their --after was the failed check, and they read a build directory a fresh
checkout lacks; replaced by 261230-004516 to -004902).

Findings: F1, linearizable get-by-id answers 500 "consensus call rejected" (report "Findings"; repro
261230-010240-48df13).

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
