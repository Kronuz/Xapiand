# cluster-gate: journal history

Doing entries trimmed from the journal, oldest first.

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

## Moved 2026-12-31 (converge ruling at Xapiand:a6bd25bbb)

The journal's sections as they stood at Xapiand:b2ad6664e, replaced by the ruling's increment.

### Review round 1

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

### For the lead

- campaign-v3 case (C3): an attempt quiet voided after it printed a FAIL line is a failure, not a requeue
  (261230-200045-7b62f7, -200051-d502a4, -200052-88b0d5, -200055-8d0218, -200105-9f4486 each passed on a retry).
- Hunt row F9 (superseded 500s, F1's class) and the blob-locator check (F8) at the rerun; C6's body compare in
  power_loss_check.sh.

### Evidence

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

