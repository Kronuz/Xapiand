# cluster-gate: journal

State: waiting on jobs 261231-130050-90be14 261231-130050-9bd687 261231-130051-b39126 261231-130145-321290 (evidence round at b5bb3ef95): the lead's power-loss fix (Blocked on 1, option a) reruns seeds 3 (90be14), 4 (9bd687), 1 (b39126) and 13 (321290); the round at 8f091a7a3 otherwise stands: 261231-123958-6e61af 261231-124002-6b4fcd 261231-124032-4ee566 261231-124038-e571d5 261231-124046-e5206f 261231-124050-615df8 261231-124056-4858d7 261231-124104-8c1e04 261231-124115-1a18ef 261231-124201-58ca7c 261231-124207-a88098 261231-124214-87640a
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
- Round 3 triage (2026-12-31, lead's assignment). Every non-passing job of the round, classified:
  1. VM checklist 261230-200539-269f04 and partition canary 261230-200554-c92c4e (seeds 1-5 "never answered:
     ['node2', 'node3']"): harness. Reproduced under quiet light: node2 and node3 log "cluster: joining
     d5efab37...: no seed to ask" and stop; a token join asks only its seeds (`src/cluster/identity.cc:503-504`),
     multicast is never asked. Not the host-process death of root-close's 261231-101622-0ca9d5 (there the node
     got past "Servers listening"). Fix Xapiand:8f091a7a3: nodes 2-N run the command `token create` prints
     (token and `--seed`); local 3-guest checklist GREEN, every item pass. The design gap is F6 (hunt).
  2. Power loss, 12 of 13 (seeds 1, 2, 5, 8, 9, 11, 12, 14, 16-19): harness. "mount -o loop .../replay.img:
     wrong fs type, bad superblock" at the first random-entry replay: `rng.sample(range(entries))` draws entries
     before the log's `mkfs` mark (#111 in the seed-13 probe), a device mkfs had not finished. Replaying the
     harness RNG offline reproduces the passing seeds' entry lists exactly (3, 4, 15); every passing seed's
     smallest entry is 127 or more, every failing seed's under 100 (9 and 17 depend on the log's length).
     The fix (sample after the `mkfs` mark) is in `harness/power_loss_check.sh`, outside my file set: Blocked on 1.
  3. Power loss seed 13 (261230-200549-f28ceb): "the node exited 78 at start on /home/cluster/replayed" at mark
     a4. Unexplained: the harness keeps no node log (stderr goes to the guest's ~/node.log, never collected);
     the guest journal shows only clean ext4 recoveries. A probe copy that keeps the log ran seed 13 five
     times (12-31): PASS each, 60 replays. Not a product finding until reproduced; Blocked on 1 asks for the log.
  4. Kill9 61-66, 73-78, 91-96, 97-102 at c5dcd6317 (exit 1): harness, FileNotFoundError on the host binary at
     the new key (journal round 3); reruns 201740-a707db, 201741-f2dd98, 201742-8daddd pass, 201741-379fec
     timed out with seeds 73-77 ok (146.8-164.5 s each): host load. All past the gate sample (seeds 1-20).
  5. SIGSTOP 109-114 (200058-4ab0fb), 115-120 (200059-82daf6): host-load timeouts, 5 seeds ok each at 82-220 s.
     SIGSTOP 145-150 (200103-e5223c) and 151-156 (200104-f58831): product finding F5, "seed 146 sigstop: FAIL
     digests differ: ['node2 gate/k0: None != s146-w2-4790', ...]" (633.2 s) and seed 151 the same (625.6 s);
     node2's `gate` turn never released after its SIGSTOP as the group's leader (report F5). Repro on a quieter
     host: seeds 146 and 151 pass (102.9 s, 77.6 s). Past the gate sample, but it fails R3 in the full tier
     `release` requires: release-breaking by D247 (a replica that stops serving an index is a crash in effect,
     and the --later tier cannot pass). For the lead: a product quest; not fixed here.
  6. A9 fuzz and A13 probe: passed in round 2 (261230-043700 .. -043740) at other code; requeued at the head.

Lead, 2026-12-31: the power-loss reruns at b5bb3ef95: seeds 3 (90be14), 4 (9bd687) and 13 (321290) pass; seed 1
(b39126) fails on a product finding the fixed harness now shows, a torn founding: a replay during the lone node's
first start restarts into "holds a join key and no certificate" (identity.cc:581), exit 78. Quest torn-founding
takes it (release work, D247); seed 1 reruns at its landing.

## Next

1. Read the gate sample's jobs at 8f091a7a3 (State) into the report's rows; the report's verdict is written once.
2. Once Blocked on 1 is answered: fix the power-loss sampling and keep the node log, rerun the two runs once.
3. A4, R5, R8, R10: harness or strata work the lead scopes (report sections "R4" and "R5, R8, R10").

## Blocked on

1. Answered by the lead, 2026-12-31: option (a); harness/power_loss_check.sh joined the file set and the lead
   applied the fix at Xapiand:b5bb3ef95 (samples past the mkfs mark, prints the node log on a failure).
   Was: `harness/power_loss_check.sh` is outside my file set. Its random-entry replays sample entries before the log's
   `mkfs` mark (12 of 13 failures), and it never keeps the guest's ~/node.log (seed 13's exit 78 is unexplained).
   Options: (a) add it to cluster-gate's file set: sample `range(mkfs + 1, entries)` from the `#N mark mkfs`
   point, copy ~/node.log to the out dir and name the replay in the error; (b) the lead or a harness quest makes
   that fix. Recommendation: (a), a 5-line harness change. Meanwhile the gate sample's two runs are seeds 3 and 4,
   whose 20 entries the RNG puts after the mark (Rulings 12).
2. F5 (report Findings): a deposed leader's index turn never released after SIGSTOP. Release-breaking by D247 in
   my reading (R3 digests fail in the full SIGSTOP tier `release` requires; the replica never serves the index
   again and its shutdown hangs). For the lead: a product quest (src/database/pool.cc turn holder; consensus's
   step-down of a pending proposal or read); the SIGSTOP rows rerun at its landing.
3. Waivers the lead's: kill9 61-66, 73-78, 91-96, 97-102 at c5dcd6317 (261230-200031-8b0c09, -200033-44936e,
   -200035-17a0e0, -200035-b7b6c4; harness, the host binary missing; reruns a707db, f2dd98, 8daddd pass, 379fec a
   host-load timeout with 73-77 ok), SIGSTOP timeouts 4ab0fb and 82daf6 (host load). All past the gate sample.
   The power-loss and partition failures are cleared by 8f091a7a3 (gate_vm.py is their input).

- F4: resolved by quest umask-state-dirs (Xapiand:992c3a586), merged at f044bed3e.

Answered by the lead (2026-12-30): F1 is quest linearizable-get-rejected (evidence passed, landing on CI); the fuzz_index_pattern link is on master (Xapiand:ebc829107, job 261230-044301-cd98d7 passed); F3 is quest stale-journal-refusal (after root-close-answers-pending); round 1's jobs are cancelled or done; R4 stays with the lead; harness/cluster/cluster.py is in the file set; the Linux build and its 22 dependents were rerun (06ca35 passed).

## Evidence

Jobs prove criteria by their tags (`--for A1`). Round 2's ids are in docs/gates/cluster-release.md "Jobs".

| Criterion | Evidence |
|---|---|
| A1 | processes: `cluster` check 261231-124115-1a18ef; VMs 261231-123958-6e61af (after the Linux build 261230-200539-2fa606), both at 52772cf8f |
| A2 | the gate sample (D247): kill9 seeds 1-18 261231-124201-58ca7c, -124207-a88098, -124214-87640a at 52772cf8f and 19-24 261230-200027-cae68c; SIGSTOP seeds 1-24 261230-200045-7b62f7, -200046-889d9a, -200047-84c40a, -200047-0a53ed at c5dcd6317; partition seeds 1-5 261231-124002-6b4fcd; power loss seeds 3 and 4 261231-124006-33ff8a, -124010-461588 (Rulings 12), at 52772cf8f. Past the sample: Blocked on 2 (F5) and 3 (waivers) |
| A3 | the same process and partition jobs (gate_faults.py checks leaders per term and digests); F5 fails it in SIGSTOP seeds 146 and 151 (full tier) |
| A4 | not runnable: group_sim_test takes no seed range (report "R4"); group-heal's 261123-161744-632918 is at strata:04e52312, pin is b0d2321f |
| A5 | not run: harness missing (report "R5, R8, R10") |
| A6 | needs a rerun under load: cluster's A6 jobs at Xapiand:63b37b04e, none under the consensus-fetch-macos load |
| A7 | never run: no T11/T12/Q14 job exists (261124-160825-6198e5 and -b2b5ef are RESTORE A/B/A at rf = 1 only) |
| A8 | not run: alpha.11 Linux build and the ingest/search/agg driver missing |
| A9 | 10-minute smokes at 52772cf8f: fuzz_rpc_methods 261231-124038-e571d5, fuzz_index_pattern 261231-124046-e5206f (build 261231-124032-4ee566), RPC lane 261231-124056-4858d7 (build 261231-124050-615df8); sanitizers: CI |
| A10 | not run: samplers missing |
| A11 | D113 (PLAN.md): Q4 is 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A12 | docs/gates/cluster-release.md |
| A13 | pins: strata b0d2321f contains strata-journal-behind's a16bd14f; consensus 1f288fc1 pins no strata; probe 261231-124104-8c1e04 at 52772cf8f |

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
