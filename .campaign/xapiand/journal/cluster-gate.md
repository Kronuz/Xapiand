# cluster-gate: journal

State: waiting on jobs (evidence round at c5dcd6317, master merged at f044bed3e): host build 261230-200328-086f34; 63 kill9/SIGSTOP reruns 261230-200027-cae68c .. 261230-200109-e3c7bc; Linux build 261230-200539-2fa606, VM checklist 261230-200539-269f04, 20 power-loss and 40 partition jobs 261230-200540-cfc9ba .. (mapping: docs/gates/cluster-release.md "Round 3"); 4 that failed on the missing host binary (kill9 61-66, 73-78, 91-96, 97-102) rerun after 086f34 passed: 261230-201740-a707db, 261230-201741-379fec, 261230-201741-f2dd98, 261230-201742-8daddd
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
- Round 2 (2026-12-30): root-caused round 1's failures. Stale-journal probe: the journal is `.xapiand/groups` plus
  `.xapiand/groups.replicas` on master; fixed, local run at Xapiand:2efe4c7df's binary refuses (exit 65), 27 files
  outside the journal byte-equal, refusal text misleading (F3). Linux build: OOM (g++ killed at -j4 in 6 GiB);
  gate_linux.sh starts 10 GiB, -j by memory, retries resume. F1 reproduced and root-caused
  (`src/database/shard_group.cc:1111-1128`). gate.sh: host, bin, fuzz-build, fuzz, consensus-fuzz-build,
  consensus-fuzz; builds keyed by input trees. Merged master (Xapiand:fdcbc10db, src/database/schema/index.cc).
  Queued round 2 at Xapiand:2be9db932, every job `--inputs`-scoped (report "Jobs").
- Harness fix (2026-12-30, lead's urgent assignment): port exhaustion. Each harness request opened its own HTTP
  connection (one TIME_WAIT each); kill9 jobs 261230-042851-feee8b and -042853-f5850d died on it (`asyncio
  start_server` could not bind 127.0.0.1:0). Xapiand:1b97092e6: `cluster.call`, one keep-alive connection per
  (thread, port), reopened once the node closes it; status 0 records `error` (local/refused/connect: never sent,
  a write `fail`; timeout/closed: sent, `info`); result.json `unanswered` and `connections`. Local checks: 200
  requests on 1 connection; SIGSTOP timeout, resume reconnects; kill9 gives `refused` (sent False); relaunch
  reconnects. Probes, kill9 seed 1, 30 s, run side by side: 261230-104216-09fba7 (fix): 42 connections for
  11,936 ops, 0 TIME_WAIT to its node ports, unanswered 4 writes + 1 linearizable get `closed` (sent, kill),
  0 violations; 261230-104218-9feb00 (before, af952ffcc): 12,077 ops, peak 11,708 TIME_WAIT to its node ports.
- VM checklist harness error (2026-12-30, lead's assignment): job 261230-111329-0a2b58's HARNESS ERROR reproduced by
  probe 261230-132355-72ac60 at Xapiand:2d04d4845 (run dir copied to its `a1/out/cluster-vm`). Not the harness:
  node1's log shows each of its 7 launches exit at once, "journal directory requires exclusive ownership"
  (`completion/posix.h:646-647`, PosixIO refuses a group- or other-writable directory), so no guest ever listened;
  the ssh -L forward accepts the host connection and resets it when its channel to 10.87.0.i:8880 is refused, which
  is the `closed: ConnectionResetError` (call() already drops a failed connection; probes open a new one each time;
  1b97092e6 is not the cause). Host repro, `gate.sh bin host` binary: umask 022 starts ("Ready to Rock"), umask 002
  exits 78 with the same line; its `.xapiand`, `groups`, `root`, `groups.replicas` are drwxrwxr-x (only `cluster`
  is 0700). The guests' ssh sessions run with Ubuntu's user umask (002, pam_umask with USERGROUPS_ENAB; inferred,
  the host repro proves the mechanism). Harness bug found on the way: GuestCluster.start dropped node1 from the
  missing list when the token failed (Xapiand:7ab3fd24a). The cluster.py readiness diagnostic was reverted
  (Xapiand:daf721862, Rulings 10).

- Round 3 (2026-12-30): merged origin/master (Xapiand:42af96e31, umask-state-dirs clears F4) at f044bed3e; reran the
  63 kill9/SIGSTOP jobs, the host and Linux builds, the VM checklist, 20 power-loss and 40 partition jobs at c5dcd6317.
  The process reruns kept `--after` the passed host build 8f1a7b, whose binary is at the old input key (c152092210c4,
  new key 2da1c7bcadb9): those claimed before the new host build 086f34 ended failed (`FileNotFoundError ...
  host/2da1c7bcadb9/xapiand`, harness, not product): 4 (200031-8b0c09, 200033-44936e, 200035-17a0e0, 200035-b7b6c4),
  rerun after 086f34 passed as 261230-201740-a707db, -201741-379fec, -201741-f2dd98, -201742-8daddd.

## Next

1. Read the 68 kill9/SIGSTOP reruns' `unanswered` counts into the report (status 0 now names its kind).
2. Read the round's jobs into docs/gates/cluster-release.md's rows (a .md edit voids no job).
3. If the partition canary 261230-043307-25a4f0 fails on the harness, fix `gate_faults.py --vm` (its 39 followers
   skip behind it) and resubmit the tier.
4. After master's `fuzz_index_pattern` line (Blocked on 2): `gate.sh fuzz-build fuzz_index_pattern` and 5 parts.
5. A4, R5, R8, R10: harness or strata work the lead scopes (report sections "R4" and "R5, R8, R10").

## Blocked on

- F4: resolved by quest umask-state-dirs (Xapiand:992c3a586), merged at f044bed3e; the VM tiers rerun in this round.

Answered by the lead (2026-12-30): F1 is quest linearizable-get-rejected (evidence passed, landing on CI); the fuzz_index_pattern link is on master (Xapiand:ebc829107, job 261230-044301-cd98d7 passed); F3 is quest stale-journal-refusal (after root-close-answers-pending); round 1's jobs are cancelled or done; R4 stays with the lead; harness/cluster/cluster.py is in the file set; the Linux build and its 22 dependents were rerun (06ca35 passed).

## Evidence

Jobs prove criteria by their tags (`--for A1`). Round 2's ids are in docs/gates/cluster-release.md "Jobs".

| Criterion | Evidence |
|---|---|
| A1 | processes 261230-043748-d78774 (the `cluster` check); VMs 261230-200539-269f04 at c5dcd6317 (after the Linux build 261230-200539-2fa606) |
| A2 | at c5dcd6317 (report "Jobs", "Round 3"): 63 process reruns 261230-200027-cae68c to 261230-200109-e3c7bc (5 of the 68 passed earlier at 9455e9abb), 20 power-loss and 40 partition jobs (canary 261230-200554-c92c4e), all after host build 261230-200328-086f34 or Linux build 261230-200539-2fa606 |
| A3 | the same process and partition jobs (gate_faults.py checks leaders per term and digests) |
| A4 | not runnable: group_sim_test takes no seed range (report "R4"); group-heal's 261123-161744-632918 is at strata:04e52312, pin is b0d2321f |
| A5 | not run: harness missing (report "R5, R8, R10") |
| A6 | needs a rerun under load: cluster's A6 jobs at Xapiand:63b37b04e, none under the consensus-fetch-macos load |
| A7 | never run: no T11/T12/Q14 job exists (261124-160825-6198e5 and -b2b5ef are RESTORE A/B/A at rf = 1 only) |
| A8 | not run: alpha.11 Linux build and the ingest/search/agg driver missing |
| A9 | fuzz 261230-043700-29bd09, 261230-043704-21a3b7, 261230-043708-9be12a, 261230-043713-7e1487, 261230-043717-95445c (shard RPC), 261230-043725-b1ed6d, 261230-043730-b4f34e, 261230-043735-4d2052 (RPC lane); index patterns blocked (Blocked on 2); sanitizers: CI |
| A10 | not run: samplers missing |
| A11 | D113 (PLAN.md): Q4 is 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A12 | docs/gates/cluster-release.md |
| A13 | pins: strata b0d2321f contains strata-journal-behind's a16bd14f; consensus 1f288fc1 pins no strata; probe 261230-043740-3ab75d |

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
