# cluster-gate review: design

Commit: Xapiand:a93e42475683f1ab7711bd52c26881f1a4723aa9
Verdict: CHANGES
Date: 2026-12-31

The question: do D247's gate sample (`kill -9` and `SIGSTOP` seeds 1-20 on processes, partition seeds 1-5 on 3 VMs,
two power-loss runs, 10-minute fuzz smokes) and the `--later` tiers that `release` reads at its commit cover the
release line (no acknowledged loss, no split brain, no wrong answer or crash, v0.4.0 parity)? One release
criterion is not measured as the gate stands: split brain and stale answers on the cut side of a partition (G1).
The full tiers' bounds, set on main, do not fit their measured run time (G2, the lead's). The correctness
review's C1 to C5 (checks that cannot fail) apply to every tier below.

## Evidence I relied on

The gate sample's jobs and logs (correctness review, "Evidence I relied on"); the `--later` check definitions in
`.campaign/xapiand/state.json` (`r2-kill9`, `r2-sigstop`, `r2-partition`, `r2-powerloss`, `r9-fuzz`,
`r9-consensus-fuzz`); `docs/design/cluster-release.md` sections 1, 4 and 7 and D14; PLAN D113, D141, D196, D247;
the architecture review (`reviews/cluster-gate-architecture.md`).

## What I checked myself

Coverage against the release line, from the harness code and the sample's jobs:

| Release criterion | Measured by | Not measured |
|---|---|---|
| No acknowledged loss | kill9, SIGSTOP and partition histories (faultlab's checker; a final `linearizable` read per key); power loss on one node, 60 replays a run | Writes that never resume after a fault (C2); a power cut of every node at once (G4); a full disk (G7) |
| No split brain | Leader lines per term (cannot fail, C1); digests after healing | The cut node during a partition (G1); the root group (G6) |
| No wrong answer or crash | get-by-id histories; R1's search and aggregations, once, on a quiet cluster and after one replay; fuzz smokes | 500s and node crashes under faults (C2); search and aggregations under faults (G5) |
| v0.4.0 parity | R1's six items and the history, on 3 and 5 processes and VMs | Multicast discovery (G9, F6); restarts by SIGTERM (G3); replacing a node (G6) |

The `--later` tiers' run times, from the sample's per-seed times (`count_outcomes.py`, the job logs): kill9 averages
108 s a seed over 24 seeds (fastest 75.6 s), SIGSTOP 124 s (fastest 73.8 s), partition 143 s, power loss 3.3 to
5.0 minutes a run; the fuzz build took 20.4 minutes (261231-124032-4ee566), the head's host build 12.3 minutes
(261231-165027-5fdbcf). No probe job of my own for this lens: both of my jobs are the correctness
review's (261231-172712-241890, 261231-172714-3bd683).

## Findings

| ID | Blocking | Kind | Introduced | Where | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| G1 | yes | gap | this branch | `harness/cluster/gate_faults.py:91-95`, `:164-184` | Split brain under a partition is not measured. Clients never send to the node under fault: `healthy()` excludes `faulted`, which holds the cut node from before the cut until after the heal and `ready`. An isolated leader's acknowledgments and `linearizable` reads, the client-visible split brain, never enter the history; the leader-per-term check cannot fail (correctness C1); digests compare only after healing. SIGSTOP reaches a deposed leader only after it resumes and answers `ready`, past the window in which it does not yet know the new term, and kill9 leaves none. | `file:line` | During each cut, pin one `linearizable` reader and one writer to the cut node beside the healthy-node clients, and record them: `info` is allowed; an `ok` stale read, or an acknowledged write a later read misses, is a violation. Probe: a partition seed whose history holds operations on the cut node inside the cut, and a mutant that serves reads locally at a cut leader fails it | minority side sampled | |
| G2 | no | defect | main | `state.json` checks `r2-kill9`, `r2-sigstop` (300 minutes each, set at Xapiand:0860b3d53); campaign `jobs.py:611` | The full tiers do not fit their bounds. Each is the host build plus 200 seeds in one 300-minute job, but the sample's seeds average 108 s (kill9) and 124 s (SIGSTOP): about 361 and 414 minutes. Even at the fastest seed times (75.6 s, 73.8 s) 200 seeds take 246 to 252 minutes plus the 12-minute host build: they fit only on a quiet host, with about half an hour of slack for an F5-like seed (620 s) or load. At the deadline quiet voids the attempt, the tool requeues it twice and then records a timeout: `release`'s required checks then cannot pass, after about 15 hours of host time each. `r9-fuzz` is tight (20 minutes of build and 120 of fuzzing in 150). The lead's to fix before `release` runs them; it changes nothing on the branch. | The sample's job logs (seed times) | Split each tier into jobs sized from measured seed times (for example 10 seeds per 30-minute job), or set the bound from the measurement; land the correctness review's C3 first, so a FAIL ends a job red, not void | check fits its bound | |
| G3 | no | gap | this branch | `cluster.py:316-341`; `gate_faults.py:309-312` | A restart by SIGTERM under writes, the operator's rolling restart, is never judged. Every seed ends with SIGTERM to each node, after its result is computed, and the exits are recorded and never read, so a node that ignores SIGTERM (F5's shutdown hang, "HTTP is busy", report :245-246) is killed after the 10 s grace unseen. Mixed-version upgrades are out of the release (design section 4); same-version restarts are not. | `file:line` | Judge the exits after close (correctness C2), and a `sigterm` tier: stop, require exit 0 within the grace, relaunch | node lifecycle judged | |
| G4 | no | gap | this branch | `harness/power_loss_check.sh:22-37` | Power loss is one node, a quorum of one (D14's tier). A `quorum` write that a leader and one follower acknowledged, then a power cut of every node at once (one hypervisor host, one rack), is never run; `kill -9` keeps the page cache, so no tier loses a follower's unsynced append. D14 and D247 define this tier on one node; a 3-guest variant would cut every guest's `dm-log-writes` log at one host-side mark. | `file:line` | Owner's call | | |
| G5 | no | gap | this branch | `gate_faults.py:116-133` | R2 and R3 judge get-by-id only. Search and aggregations run once on a quiet cluster (R1 items 3 and 4) and as a total after one replay (item 6); a replica whose term index diverged after healing, with its document store equal, is never seen, and search is the product. | `file:line` | In `converge`, a search per index on every node compared with the final values (hits by id, `_doc_count`) | | |
| G6 | no | gap | this branch | `gate_faults.py:239`; `src/database/shard.cc:435`, `:683` | No index is created, deleted or changed, and no node joins, leaves or is replaced, while faults run; the root group's leadership is never logged, so R3 covers data groups only. `placement`'s A3 proved replacement and drain in simulation-style tests; no real-process or VM run replaces a node. The Xapian-era cluster never rebalanced (design section 1), so parity does not require it. | `file:line`; state.json `placement` landing | A metadata nemesis (create and delete an index under faults) and a 5-node replacement row; owner's call | | |
| G7 | no | gap | this branch | | A full disk (ENOSPC) on one node under writes is untested anywhere in the gate. A crash or a lost acknowledged write there is on the release line. | | A guest whose data disk fills mid-run; owner's call | | |
| G8 | no | gap | this branch | `src/cluster/tokens.h:94` | Clock skew and clock jumps: the VMs share the host's clock. Linearizable reads take no lease (consensus's read lease needs `lease_drift`, 0 by default and refused by its Driver, consensus `docs/mechanisms/read-lease.md`; Xapiand sets none), so the exposure is certificate validity windows and token expiry (default 24 h). | `file:line` | A guest clock stepped hours forward and back mid-run; owner's call | | |
| G9 | no | gap | this branch | `docs/gates/cluster-release.md:259-265`, `:278-279`; `src/cluster/identity.cc:503-504` | F6: a token join never asks multicast, against D141 (the owner: multicast yields seeds, for the zero-flag LAN demo) and against the Xapian-era discovery. Since journal ruling 11 the VM formation runs only `--seed`, so no gate row exercises multicast discovery. By D247's line a parity behavior that does not work is release work; the report defaults it to after the release. Narrowing the behavior is the owner's call. | `file:line`; D141 | Options for the owner: (a) a release quest: a token join takes seeds from multicast, and the VM formation keeps a multicast row; (b) keep F6 after the release and narrow D141 and `cluster-membership.md` M2 to `--seed`, the report saying so | | |
| G10 | no | nit | this branch | `docs/gates/cluster-release.md:23-24`, `:293-294` | A6 (R6, migration under the old load) and A7 (R7, the journal's cost) are open, and the report says so: the gate cannot be accepted on them until they run. | | None here | | |

What is right: the fault tiers' shape (fresh 3-node clusters, seeded faults one node at a time, unique-value
registers, a checker with linearizable and prefix levels) matches section 7 and D4; partitions on the VMs' L2
(journal ruling 2) cut what the process tier cannot; R1 runs the Xapian-era checklist on both tiers; the soak tiers
as `--later` checks that `release` reads at its own commit match D247 and the architecture review.

## Not run

- No probe job for G1 (a VM partition job with pinned minority clients) or G2 (a 200-seed run); G2 rests on the
  sample's seed times. G3 to G8 are design gaps, unprobed.
- The `--later` tiers at any commit.
