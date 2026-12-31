# cluster-gate: journal

State: waiting on jobs (evidence round at 45ff1ddf5; ids follow): the lead reruns, because the merge of master (strata pin b0e267e7, src/cluster, src/database, CMakeLists.txt) changed their inputs: host build 261230-200328-086f34, Linux build 261230-200539-2fa606, cluster check 261231-124115-1a18ef, VM checklist 261231-123958-6e61af, partition 261231-124002-6b4fcd, kill9 261231-124201-58ca7c 261231-124207-a88098 261231-124214-87640a 261230-200027-cae68c, SIGSTOP 261230-200045-7b62f7 261230-200046-889d9a 261230-200047-84c40a 261230-200047-0a53ed, power loss 261231-130050-90be14 261231-130050-9bd687, fuzz build 261231-124032-4ee566 and smokes 261231-124038-e571d5 261231-124046-e5206f, A13 probe 261231-124104-8c1e04; the RPC lane 261231-124050-615df8 and 261231-124056-4858d7 only if the tool still counts them as other code (their one input, gate.sh, is unchanged)
Quest: .campaign/xapiand/quests/cluster-gate.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

- Finishing step (2026-12-31): merged master (Xapiand:8147e8dd0) at 45ff1ddf5; the one conflict, `.campaign/xapiand/hunt.md`,
  resolved to master's text: the branch no longer edits the lead's file (its F6 row is under "Hunt rows for the
  lead"). The merge changes product code (strata b0d2321f to b0e267e7, which still holds a16bd14f; src/cluster,
  src/database, src/main.cc, src/manager.cc, CMakeLists.txt), so every row's job but the RPC lane's reruns (State).
  Wrote the report's "Gate sample" table, F7 (torn founding), the findings' quests and the Verdict, from the
  jobs' logs: the sample passes at the code it ran (52772cf8f, c5dcd6317, 37a93c21a).

## Next

1. The lead reruns the State's jobs at 45ff1ddf5 (or the branch's head); their numbers replace the "Gate sample"
   table's if they differ, and the Verdict's first line names the commit. Then the correctness and design reviews.
2. At F5's quests' landing (adopt-answers-waiters, deposed-turn-held): SIGSTOP seeds 146 and 151, then r2-sigstop.
   At torn-founding's: power-loss seed 1, then r2-powerloss.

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
| A1 | at 52772cf8f: processes 261231-124115-1a18ef (`cluster` check, 3 and 5 nodes); VMs 261231-123958-6e61af (3 and 5 guests, after 261230-200539-2fa606). Rerun at 45ff1ddf5 (State) |
| A2 | the gate sample (D247): kill9 seeds 1-18 261231-124201-58ca7c, 261231-124207-a88098, 261231-124214-87640a at 52772cf8f, 19-24 261230-200027-cae68c at c5dcd6317; SIGSTOP 1-24 261230-200045-7b62f7, 261230-200046-889d9a, 261230-200047-84c40a, 261230-200047-0a53ed at c5dcd6317; partition 1-5 261231-124002-6b4fcd at 52772cf8f; power loss seeds 3 and 4 261231-130050-90be14, 261231-130050-9bd687 at 37a93c21a. Rerun at 45ff1ddf5 (State) |
| A3 | the same process and partition jobs (gate_faults.py: leaders per term, digests) |
| A6 | open: cluster's A6 jobs at Xapiand:63b37b04e ran under no consensus-fetch-macos load (report "R6"); the lead scopes the rerun |
| A7 | open: no T11/T12/Q14 job exists (261124-160825-6198e5 and -b2b5ef are RESTORE A/B/A at rf = 1 only; report "R7") |
| A9 | 600 s smokes at 52772cf8f: fuzz_rpc_methods 261231-124038-e571d5 and fuzz_index_pattern 261231-124046-e5206f (build 261231-124032-4ee566), RPC lane 261231-124056-4858d7 (build 261231-124050-615df8); sanitizers: CI at the head |
| A11 | D113 (PLAN.md): Q4 is 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A12 | docs/gates/cluster-release.md |
| A13 | pins: strata b0e267e7 (and b0d2321f) contain strata-journal-behind's a16bd14f; consensus 1f288fc1 pins no strata; probe 261231-124104-8c1e04 at 52772cf8f. Rerun at 45ff1ddf5 (State) |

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
