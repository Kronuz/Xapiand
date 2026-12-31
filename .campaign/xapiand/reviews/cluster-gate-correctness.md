# cluster-gate review: correctness

Commit: Xapiand:a93e42475683f1ab7711bd52c26881f1a4723aa9
Verdict: CHANGES
Date: 2026-12-31

The quest's code is harness only (`harness/cluster/gate*`, `cluster.py`'s connection reuse,
`power_loss_check.sh`'s mkfs mark) plus the report. The round at the head (21 jobs at Xapiand:ddee24d72, whose code
is the head's) was 20 queued and 1 running when I started, so I judged the checks and the report against the gate
sample's jobs at the code they ran (product key 2da1c7bcadb9: Xapiand:c5dcd6317, 52772cf8f, 37a93c21a). Five of
the gate's checks can pass what they claim to fail, and the report's verdict that the sample passes is wrong.

## Evidence I relied on

- R1: 261231-124115-1a18ef (processes) and 261231-123958-6e61af (VMs), logs read: 7 of 7 items at each size, the
  report's timings and operation counts match.
- R2/R3, every attempt of: kill9 261231-124201-58ca7c, -124207-a88098, -124214-87640a, 261230-200027-cae68c; SIGSTOP
  261230-200045-7b62f7, -200046-889d9a, -200047-84c40a, -200047-0a53ed; partition 261231-124002-6b4fcd. The
  report's totals match the final attempts (kill9 196,064 writes, 661,441 ops, 75.6-173.7 s; SIGSTOP 171,825,
  763,911, 73.8-252.3 s; partition 13,323, 57,293, 118.9-164.6 s). The retained histories and node logs of the
  process seeds were read too; the partition tier keeps neither (C1).
- Power loss: 261231-130050-90be14 (seed 3), -130050-9bd687 (4), -130145-321290 (13): 60 of 60 replays, 0 failed;
  -130051-b39126 (1): exit 78 at a replay's start (F7). R9: 261231-124038-e571d5, -124046-e5206f, -124056-4858d7:
  the report's runs, exec/s, units and cov match. A13: 261231-124104-8c1e04, exit 65 at both starts.
- faultlab's checker at the pin (faultlab:a452a8c5 `python/faultlab/history.py`): its written, prefix and
  linearizable checks are sound for what the harness records; an acknowledged `quorum` write lost before the final
  `linearizable` read of its key is a violation. Writes classify conservatively (`fail` only when never sent or
  answered 4xx; `info` when sent without an answer or 5xx).

## What I checked myself

Scripts in `~/.scratch/xapiand/review-cluster-gate/` (the lead's path), each rerunnable:

- `scan_seeds.py`: every seed line of every attempt of the quest's jobs. Five SIGSTOP jobs of the round at
  Xapiand:c5dcd6317 hold a FAIL inside an attempt quiet voided, then read done exit 0 (C3, C4).
- `count_outcomes.py`, `dispatch_errors.py`: outcomes and 5xx answers per seed of the sample's histories and node logs
  (C2, C4).
- `split_scan.py`: R3's leader check redone with the node's name taken out of the index string, over the 762
  retained process seeds: 0 splits, so the sample's conclusion holds where logs exist; the check itself cannot fail
  (C1).
- Probe job 261231-172712-241890 (`probe_verdict.sh`, the head's harness, the sample's host build): asserts what a
  correct verdict must do; exit 1 when a check passes what it must fail. Result: PENDING (see "Not run").
- Acceptance job 261231-172714-3bd683 (after the head's host build 261231-165027-5fdbcf, product key b600bea670e7):
  `gate.sh faults` kill9 seed 257 and SIGSTOP seed 3, recounted by `analyze_dir.py`. Result: PENDING.

## Findings

| ID | Blocking | Kind | Introduced | Where | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| C1 | yes | defect | this branch | `harness/cluster/gate_faults.py:65`, `:226-233`; `harness/cluster/gate.sh:128`; `tools/vm/cluster.sh:64` | R3's "no group with two leaders in one term" cannot fail. `LEADS` captures the index as the node prints it, `'xapiand://node1/gate'` on node1 and `'xapiand://node2/gate'` on node2 (`src/database/shard.cc:435`, `:683` log `to_string()`), so `leaders()` keys every (index, term) per node and two nodes leading one group in one term never share a key. "No split term in all 53 seeds" (report :290) was vacuous. The partition tier's node logs and histories are not kept: `vm-faults` passes no `--out`, so `cluster.sh run` writes `build/cluster-vm/` inside the job's checkout, which is deleted with it, and its R3 cannot be redone. | Sample node logs, 261231-124201-58ca7c `seed-1` (node1 `'xapiand://node1/gate' ... term 1`, node2 `'xapiand://node2/gate' ... term 3`); probe 261231-172712-241890 mode `leaders`; `split_scan.py` (0 real splits in 762 process seeds; the partition seeds cannot be checked) | Key by the index path without the node (`xapiand://<node>/<path>` to `<path>`); keep the VM run's output under `$JOB_OUT` (`--out "$JOB_OUT/vm"`, as `power_loss_check.sh` does). Test: the probe's `leaders` mode passes, its control still passes | check fails closed | |
| C2 | yes | defect | this branch | `gate_faults.py:280-297`, `:247`, `:253-254`, `:266`, `:110`, `:131`; `cluster.py:174`, `:341` | The verdict judges only the history, the digests and the leader lines, so a seed passes when (a) a node died that the nemesis did not kill (the heal loop relaunches it; `Node.exits` is recorded and never read, nor the SIGTERM exits at close); (b) no write was acknowledged after the first fault (nothing requires one); (c) the nemesis raised (`gather(..., return_exceptions=True)` drops it, and faults stop); (d) nodes answered 500 (a 500 is `info`, and `unanswered` counts only status 0, so result.json, the log and the report never see it). The sample shows (d): 6 GETs of stored blobs answered 500 "A stored blob's record ends before its locator's size" (kill9 seeds 3, 5, 13, 15, 18; SIGSTOP seed 3), the `engine::errc::corrupt` that `blob-read-at-catchup` fixed after the sample's code, and 15 writes answered 500 "another term's entry committed at the placement" (`consensus::superseded` reaching the HTTP dispatch, F1's class) in SIGSTOP seeds 1, 6, 8, 10, 12, 14, 15, 23, 24. A crash under faults, the release line's "a crash" (D247), passes every tier. | Probe 261231-172712-241890 modes `crash`, `nowrites`, `nemesis`; `count_outcomes.py` and `dispatch_errors.py` over the sample (for example 261231-124214-87640a `seed-15` node1, GET `/gate_blobs/b2` at 12:57:30) | A seed fails, or is a harness error, on: a node exit the nemesis did not cause; a SIGTERM exit at close that is not 0 within the grace; a nemesis exception, or no fault healed and `ready` (its result is dropped at `:183`); no acknowledged write per index after the last heal (write one fresh value per key in `converge` and read it back on every node); a 5xx other than 503 and 504 (count them in result.json by status and message). Test: the probe's three modes pass | check fails closed | |
| C3 | yes | defect | this branch | `gate_faults.py:201-208`, `:213-219`; campaign `jobs.py:611` | A failing seed becomes a voided attempt, and the job reads done exit 0. Converge's "no linearizable read in 60 s" is 60 tries of a request with a 10 s timeout, 1 s apart, and each node's digest read waits 60 s per key, so a stuck node makes a seed take 411 to 634 s (8 of the 9 failing attempts past 620 s); six seeds then overrun the 15-minute job bound, quiet voids the attempt ("its result is invalid"), the tool requeues it (up to two voids), and a rerun in which the flaky seed passes is the job's result. It happened in 5 jobs of the round at Xapiand:c5dcd6317, one of them in the gate sample: 261230-200045-7b62f7 attempt 1, seed 3 FAIL "gate_blobs/b0: no linearizable read in 60 s" (623.4 s; node1 logged "The index is busy: its turn did not come in time" on 88 lines, F5), done exit 0 at attempt 2. The others: -200051-d502a4 (seed 57), -200052-88b0d5 (62), -200055-8d0218 (92), -200105-9f4486 (159, attempt 2 of 3), each F5's signature (one node logs 51 to 187 busy refusals), each done exit 0; the journal's waiver list (:68-77) names none of them. The `--later` tiers run the same loop, so a failure there costs a void, not a red check. | `scan_seeds.py`; the attempts' logs and node logs | One wall-clock deadline for the whole converge phase (for example 90 s), so a failing seed ends in about a minute and its job exits 1 inside its bound. Test: a seed against a node that never answers (node1 stopped for good) FAILs within the bound. Send campaign-v3 the case: an attempt voided after printing a FAIL line is a failure, not a requeue (5 jobs here) | check fails closed | |
| C4 | yes | defect | this branch | `docs/gates/cluster-release.md:145`, `:243-257`, `:283-290` | The report's gate sample is not what the jobs show. It counts SIGSTOP seeds 1-24 "24 of 24 ok" and its Verdict says the sample passes, but sample seed 3 failed with F5's signature (C3), so the SIGSTOP sample fails at Xapiand:c5dcd6317 until F5's quests land. F5 is "seen in SIGSTOP seeds 146 and 151" and "not reproduced on a quieter host" (report :247, :253-254), and the journal files it "past the gate sample" (:39, :77), but it hit 7 seeds in 9 attempts (3, 57, 62, 92, 146 twice, 151 twice, 159). "0 of 381,212 `quorum` writes lost" counts write invocations, `fail` and `info` included (`gate_faults.py:262`): the kill9 sample acknowledged 171,588 of its 196,064. The 500s of C2 are not among the findings. The other rows match their logs (see "Evidence I relied on"). | The jobs' attempts and histories (C2, C3) | Build the sample rows from every attempt. SIGSTOP: FAIL (F5, seed 3), rerun at F5's quests' landing (`deposed-turn-held` A4 already names seeds 1-24). Count acknowledged writes. List the blob-locator 500s (blob-read-at-catchup, landed, so the head's rerun shows whether they are gone) and the superseded 500s (a hunt row by D247's line, F1's class) | report matches every attempt | |
| C5 | yes | defect | this branch | `harness/cluster/gate_stalejournal_probe.py:174-176`, `:243`; `gate.sh:135` | A13's probe takes any failed start for a refusal: it sets `refused_all` when the node is not up, whatever its exit, and `gate.sh` greps only "refused with the index untouched: True". A crash at the stale journal's open, a release-breaking crash, passes A13. The sample's run exited 65 at both starts (261231-124104-8c1e04), so its evidence holds; the rerun at the head (261231-165042-a090c1) is judged by the same grep. | `file:line`; 261231-124104-8c1e04's log | Require exit 65 and the journal-behind refusal line at both starts. Test: a stub binary that exits 70, or aborts, at the third start fails the probe | check fails closed | |
| C6 | no | gap | this branch | `harness/power_loss_check.sh:158-159` | A replayed document counts as present on status 200 alone, so one that reads back with other content passes. The write is `{"i": i}`; compare it. | `file:line` | Compare the body | power loss judged by value | |
| C7 | no | nit | this branch | `gate_faults.py:209-224` | "Digests" are a convergence check: each node's `prefix` reads are polled until they equal node1's `linearizable` value, so "equal" means every node served the final value within 60 s per key, not a digest of the replica (documents outside the 12 keys, or other fields, are never compared). Enough for this workload; say so in the report's R3 row. | `file:line` | Name it in R3's procedure | | |
| C8 | no | nit | this branch | `docs/gates/cluster-release.md:147`, `:289` | The power-loss sample is seeds 3 and 4, chosen while the harness sampled entries before mkfs (journal ruling 12); at the fixed harness, 3 of the 4 seeds run pass and seed 1 fails (F7). The report discloses F7; state the 3 of 4. | 261231-130051-b39126 | One sentence | | |

What holds: R1's checklist judges values (counts, sums, averages, reads by value, a history at its own levels); the
power-loss accounting is right (acknowledged = the `a` marks at or before the replay point; present must be the
prefix 1..m with m at least that; entries sampled after the `mkfs` mark); writes and reads classify conservatively;
the leader log is appended across launches (`cluster.py` opens it `ab`); the kill9 sample is not vacuous (171,588
acknowledged writes, 90,108 `ok` linearizable reads, 6 to 8 faults a seed).

Non-blocking notes, for the lead:

- F6 (report :259-265, :278-279): D141 is the owner's ruling that multicast yields seeds for the zero-flag LAN demo,
  and the Xapian-era cluster discovered by multicast; by D247's line a parity behavior that does not work is release
  work. The report's default ("after the release") needs the owner's word or a quest. Options in the design review.
- The 15 superseded 500s are F1's class (`consensus::superseded`, a write whose entry another term replaced, answered 500 as
  "consensus call rejected" was before Xapiand:26725890b): a hunt row by D247.

## Not run

- The partition tier and the VM checklist at any commit (VM jobs); C1's partition half rests on `file:line`.
- The power-loss tier beyond reading its logs and code; C6 was not probed.
- Probe 261231-172712-241890 and acceptance 261231-172714-3bd683 (both at Xapiand:a93e42475683, 60 minutes) were
  queued behind 15 jobs at 17:49 when this was written: their results are the next round's required evidence.
  C2's (a) to (c) rest on `file:line` until the probe reports; a probe that passes what it must fail confirms them.
- The round at the head (ddee24d72: host build done, the rest queued) and CI at the head (running).
