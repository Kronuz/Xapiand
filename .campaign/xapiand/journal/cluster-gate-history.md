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


