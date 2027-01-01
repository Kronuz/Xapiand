# cluster-gate review: design

Commit: Xapiand:b2ad6664efd3774aedfac8de8ae184ca1909b090
Verdict: APPROVE
Date: 2026-12-31

Round 2, a scoped re-check of fix round 1 on this lens. G1 is closed. During each cut, a writer and a `linearizable`
reader send to the cut node itself. What they get back enters the history, and `minority` fails any `ok` answer
invoked and answered inside the cut. A partition seed with no operation inside a cut is a harness error. The
partition rerun on the rebuilt Linux binary sends thousands of operations to cut nodes, and none is acknowledged
inside a cut. The non-blocking rows G2-G10 stand as round 1 wrote them. The gate's own verdict still waits on the
correctness review's C9 and C10, which are about evidence and the report, not design.

## Evidence I relied on

- Partition 1-5 261231-193607-430b09 at Xapiand:f8b1fc448 (code of the head; Linux build 261231-193607-a3c6e0).
  Per seed, `minority.inside` was 981, 3,646, 1,148, 24 and 4,085, with 5 cuts each and `answered` empty. 0
  history violations, convergence equal, no split term, final exits 0. The cut side was answered 503 (the shard's
  group refused the read, or not_leader), 504, or timed out at 3 s. Four `ok` answers were invoked inside a cut
  and answered after its `healing` line (seed 4: one write; seed 5: one write, then a read and a write). Quorum
  returned at healing, so they are legitimate, and faultlab's checker judges them with the rest of the history.
- Selftest 261231-182730-7f390d: `minority` PASS. Planted cases: a cut node acknowledges a write and is flagged;
  it answers a `linearizable` read and is flagged. Not flagged: a refused write (still counted inside), a write
  after healing, a majority-side write. `verdict` PASS: a vacuous cut side gives exit 2, a cut side that answered
  gives exit 1. Fails-without 261231-182733-33742e at a93e42475: `minority` FAIL, "no cut-side judgment".
- The VM checklist 261231-193607-7e9fe1 (7 of 7 items at 3 and 5 guests) and the host rows, read for the
  correctness review.

## What I checked myself

- `gate_faults.py:242-253`: the cut side's clients loop while the node is in `cut`, with 3 s timeouts.
- `:282` and `:286`: the window runs from the `cut` line, written after every L2 link is cut, to the `healing`
  line, written before any link is restored. So the window lies strictly inside the real cut.
- `:143-164`: `minority` takes its windows and operations from the same recorder clock.
- `:421-470`: `verdict` fails on `answered`, and treats no inside operation as a harness error.
- The report's R2 and R3 procedure (`docs/gates/cluster-release.md` "R2 and R3") names the eight checks and the
  harness errors. It also says that the host reaches a cut guest through its SSH forward, outside the L2, which is
  why the cut side can be reached at all.
- Script: `round2_scan.py` in `.scratch/xapiand/review-cluster-gate-correctness/`, which prints each seed's cut
  side. No probe job of my own.

## Findings

| ID | Blocking | Kind | Introduced | Where | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| G1 | yes | gap | this branch | `harness/cluster/gate_faults.py:242-253`, `:282`, `:286`, `:143-164`, `:421-470` | **Closed.** Clients now send to the cut node during each cut, with their answers recorded and judged: an `ok` answer inside the cut fails the seed, and a cut with no operation inside it is a harness error. The isolated leader's acknowledgments and `linearizable` reads are in the history, and the leader-per-term check can fail (correctness C1). | 261231-193607-430b09 (inside 24 to 4,085 per seed, 0 answered); selftest `minority` PASS at the head, FAIL at a93e42475 | Done | minority side sampled | |
| G2 | no | defect | main | `state.json` checks `r2-kill9`, `r2-sigstop` (300 minutes each, set at Xapiand:0860b3d53); campaign `jobs.py:611` | The full tiers do not fit their bounds. Each is the host build plus 200 seeds in one 300-minute job, but the sample's seeds average 108 s (kill9) and 124 s (SIGSTOP): about 361 and 414 minutes. Even at the fastest seed times (75.6 s, 73.8 s) 200 seeds take 246 to 252 minutes plus the 12-minute host build: they fit only on a quiet host, with about half an hour of slack for an F5-like seed (620 s) or load. At the deadline quiet voids the attempt, the tool requeues it twice and then records a timeout: `release`'s required checks then cannot pass, after about 15 hours of host time each. `r9-fuzz` is tight (20 minutes of build and 120 of fuzzing in 150). The lead's to fix before `release` runs them; it changes nothing on the branch. | The sample's job logs (seed times) | Split each tier into jobs sized from measured seed times (for example 10 seeds per 30-minute job), or set the bound from the measurement; land the correctness review's C3 first, so a FAIL ends a job red, not void | check fits its bound | |
| G3 | no | gap | this branch | `cluster.py:316-341`; `gate_faults.py:309-312` | A restart by SIGTERM under writes, the operator's rolling restart, is never judged. Every seed ends with SIGTERM to each node, after its result is computed, and the exits are recorded and never read, so a node that ignores SIGTERM (F5's shutdown hang, "HTTP is busy", report :245-246) is killed after the 10 s grace unseen. Mixed-version upgrades are out of the release (design section 4); same-version restarts are not. | `file:line` | Judge the exits after close (correctness C2), and a `sigterm` tier: stop, require exit 0 within the grace, relaunch | node lifecycle judged | |
| G4 | no | gap | this branch | `harness/power_loss_check.sh:22-37` | Power loss is one node, a quorum of one (D14's tier). A `quorum` write that a leader and one follower acknowledged, then a power cut of every node at once (one hypervisor host, one rack), is never run; `kill -9` keeps the page cache, so no tier loses a follower's unsynced append. D14 and D247 define this tier on one node; a 3-guest variant would cut every guest's `dm-log-writes` log at one host-side mark. | `file:line` | Owner's call | | |
| G5 | no | gap | this branch | `gate_faults.py:116-133` | R2 and R3 judge get-by-id only. Search and aggregations run once on a quiet cluster (R1 items 3 and 4) and as a total after one replay (item 6); a replica whose term index diverged after healing, with its document store equal, is never seen, and search is the product. | `file:line` | In `converge`, a search per index on every node compared with the final values (hits by id, `_doc_count`) | | |
| G6 | no | gap | this branch | `gate_faults.py:239`; `src/database/shard.cc:435`, `:683` | No index is created, deleted or changed, and no node joins, leaves or is replaced, while faults run; the root group's leadership is never logged, so R3 covers data groups only. `placement`'s A3 proved replacement and drain in simulation-style tests; no real-process or VM run replaces a node. The Xapian-era cluster never rebalanced (design section 1), so parity does not require it. | `file:line`; state.json `placement` landing | A metadata nemesis (create and delete an index under faults) and a 5-node replacement row; owner's call | | |
| G7 | no | gap | this branch | | A full disk (ENOSPC) on one node under writes is untested anywhere in the gate. A crash or a lost acknowledged write there is on the release line. | | A guest whose data disk fills mid-run; owner's call | | |
| G8 | no | gap | this branch | `src/cluster/tokens.h:94` | Clock skew and clock jumps: the VMs share the host's clock. Linearizable reads take no lease (consensus's read lease needs `lease_drift`, 0 by default and refused by its Driver, consensus `docs/mechanisms/read-lease.md`; Xapiand sets none), so the exposure is certificate validity windows and token expiry (default 24 h). | `file:line` | A guest clock stepped hours forward and back mid-run; owner's call | | |
| G9 | no | gap | this branch | `docs/gates/cluster-release.md:259-265`, `:278-279`; `src/cluster/identity.cc:503-504` | F6: a token join never asks multicast, against D141 (the owner: multicast yields seeds, for the zero-flag LAN demo) and against the Xapian-era discovery. Since journal ruling 11 the VM formation runs only `--seed`, so no gate row exercises multicast discovery. By D247's line a parity behavior that does not work is release work; the report defaults it to after the release. Narrowing the behavior is the owner's call. | `file:line`; D141 | Options for the owner: (a) a release quest: a token join takes seeds from multicast, and the VM formation keeps a multicast row; (b) keep F6 after the release and narrow D141 and `cluster-membership.md` M2 to `--seed`, the report saying so | | |
| G10 | no | nit | this branch | `docs/gates/cluster-release.md:23-24`, `:293-294` | A6 (R6, migration under the old load) and A7 (R7, the journal's cost) are open, and the report says so: the gate cannot be accepted on them until they run. | | None here | | |

Non-blocking notes, for the lead:

- G3's first half, the exits at the final SIGTERM, is judged now (correctness C2): SIGSTOP seed 17's -9 failed the
  seed. The `sigterm` tier (a restart under writes) is still unbuilt.
- G2 shows in the sample itself. kill9 seeds 1-6 at `--budget 14` ran five seeds and skipped seed 6 (correctness
  C9), because 6 seeds of up to 172 s do not fit 14 minutes. Size the full tiers' jobs from these seed times
  (4 kill9 seeds, or 6 SIGSTOP seeds, a 15-minute job).
- `gate_linux.sh:42` `tar -xmf` is the right mechanism: fresh file times make ninja recompile every unit, and
  ccache, keyed by content, keeps that cheap and cannot return another tree's object. The persistent VM build
  directory stays shared between quests, serialized by `linux/.lock`.

## Not run

- No probe job for this lens. CI at the head was running. The `--later` tiers at any commit. G3 to G8 stay design
  gaps, unprobed.
