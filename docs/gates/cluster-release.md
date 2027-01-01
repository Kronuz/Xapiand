# The release's cluster gate

The gate of `docs/design/cluster-release.md` section 7 (D117, D196), run once over the four landed cluster
features: `group-heal` (strata:04e523125802), `placement` (strata:e9f0fafde62e), `journal-replaces-wal`
(Xapiand:9c3ee442a) and `cluster` (Xapiand:04ccb164d). It builds nothing in the product: the gate's own runs
are `harness/cluster/gate*`. The gated commit is the quest branch's head, master plus the gate's harness and
this report. The gate sample ran with Xapiand's pins strata b0d2321f and consensus 1f288fc1; the merge of master
at Xapiand:45ff1ddf5 moves strata to b0e267e7 (16 commits on, a16bd14f still in it) and changes `src/cluster/`,
`src/database/` and `CMakeLists.txt`, so the sample reruns there ("Verdict").

Scope (A11, D113 Q4): 3 to 5 local QEMU VMs through `tools/vm/cluster.sh`, never AWS; R8 against the
Xapian-era cluster; the 30- and 300-node rows after the release (D35).

## Rows

| Row | Target | Procedure | State |
|---|---|---|---|
| R1 Parity | Section 1's checklist, items 1 to 6 and the history check | `run.sh check` on 3 and 5 processes (the `cluster` check); `gate.sh vm-check 3` and `5` on VMs | Pass at Xapiand:52772cf8f: every item on 3 and 5 processes (261231-124115-1a18ef) and 3 and 5 VMs (261231-123958-6e61af); see "Gate sample" |
| R2 No acknowledged loss | Zero `quorum` writes lost; `quorum` writes and `linearizable` get-by-id linearizable, `prefix` get-by-id a consistent prefix (D4) | The gate sample (D247): seeds 1-20 of 60 s for `kill -9` and `SIGSTOP` on processes, seeds 1-5 of partitions on 3 VMs (`gate_faults.py`), two VM power-loss runs (`harness/power_loss_check.sh`). The full tiers (200 seeds each, 20 power-loss runs) are `--later` checks `release` requires | Sample, every attempt: kill9 seeds 1-24 and partition 1-5 pass, 0 violations; SIGSTOP fails on F5 (seed 3, attempt 1 of 261230-200045-7b62f7); power loss seeds 3 and 4 pass, seed 1 fails on F7. Full tiers: F5 (SIGSTOP) and F7 (power loss) fail them until their quests land |
| R3 No split brain | At most one leader per group per term; every node's digest per group, stored blobs included, equal after healing | The same runs' checker output: node logs' "leads its group in term" lines, and each node's `prefix` reads of every key after healing | Sample: no split term in the 48 process seeds once R3 keys leaders by group (the sample's check keyed them by node, so it could not fail; reviewer's recount); the partition seeds' logs were not kept. F5 fails the convergence check in 7 SIGSTOP seeds over 9 attempts ("Gate sample") |
| R4 Simulation | 10^7 steps over 1,000 seeds, 3 and 5 voters, every fault class | `group-heal`'s simulator rows | Moved to quest `cluster-gate-sim` (the simulator's seed range, "R4") |
| R5 Failover | Write unavailability after a leader kill, p99 over 100 kills, against the old 300 s stall plus a 10 to 30 s election | 100 kills on 3 VMs | Moved to quest `cluster-gate-rows` |
| R6 Migration | `cluster`'s migration run (its A6) under the load that broke `detent:consensus-fetch-macos`, on macOS | `cluster`'s A6 jobs | Needs a rerun: see "R6" |
| R7 The journal's cost | T11, T12 and Q14 (`journal-replaces-wal`'s measurements) | `exclusive` jobs on the macOS host | Never run: see "R7" |
| R8 Against the Xapian-era cluster | Ingest (`ack=none`, `quorum` beside it), search and aggregation on the same 3 VMs, faster than v1.0.0-alpha.11 on every row | Five interleaved trials, `exclusive` jobs; the old cluster on the VM tier's multicast L2 | Moved to quest `cluster-gate-rows` |
| R9 Every gate | CI's sanitizers green at the gated commit; one CPU-hour of fuzzing per new decoder (the RPC lane, the shard RPC, index patterns); fixtures; coverage | CI, and light jobs | Smokes pass, 0 crashes: 600 s of each decoder ("Gate sample"); sanitizers are CI's at the gated commit; the CPU-hour per decoder is a `--later` check (D247) |
| R10 Scale statement | Per-group memory, descriptors, idle CPU at 10^4 groups per node; first-write latency; retained turn log; keepalives per second; the root's and a node's costs and index creations per second against index and shard counts | One `exclusive` job of at most 10 minutes per row, and the statement | Moved to quest `cluster-gate-rows` |
| A11 Scope | Q4 | D113 | Decided: 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A13 Stale journal | `strata-journal-behind` in the release; the stale-journal probe refuses with every file byte-equal | Pins checked; the probe at the gated commit (`gate.sh stalejournal`) | Pass: strata b0d2321f and b0e267e7 contain a16bd14f; probe 261231-124104-8c1e04 at Xapiand:52772cf8f refused twice (exit 65, the refusal's line each time), the 27 files outside the journal (6 the index's) byte-equal. Refusal text wrong: F3 (quest stale-journal-refusal, after the release by D247) |

## R1

The process rows are the quest's `cluster` check (`run.sh check --nodes 3` and `--nodes 5`), the same command
`cluster` landed on (job 261216-070142-4d86f9 at Xapiand:63b37b04e, which 111 files of `src/`, `tests/cluster/`,
`harness/cluster/` and `CMakeLists.txt` have changed since): it reruns at the gated commit.

The VM rows run the same `checklist.py` with `gate_vm.py`'s `GuestCluster`: one node per guest, bound to its L2
address 10.87.0.i, HTTP reached through an SSH forward, its data on the guest's disk. Nodes 2 to N run the
command node 1's `xapiand token create` prints, its token and `--seed` (a token join asks only its seeds,
`src/cluster/identity.cc:503-504`; F6); faults signal the guest's process by its pid. The guests run a Linux build of the gated commit (`gate.sh linux`, built in
document-gate's VM, the base image the guests boot, libstdc++ static).

## R2 and R3

`gate_faults.py`, one 60 s run per seed on a fresh 3-node cluster. Indexes `gate` (8 keys) and `gate_blobs` (4
keys of 32 KiB stored blobs), one shard on every node. Three writers PUT unique values at the default `quorum`
ack, one in five a blob; two readers get by id at `linearizable` and `prefix`; clients pick nodes outside the
current fault. The nemesis faults one node at a time every 2 to 6 s, seeded. On VMs, while a node is cut, a
writer and a `linearizable` reader send to that node itself (3 s timeouts, so a cut holds several). After
healing, one fresh value is written to each key, read at `linearizable`, then at `prefix` on every node until it
returns that value, inside one 90 s deadline; the nodes' digests of those reads compare. This is a convergence
check of the 12 keys: every node serves each key's final value, not a digest of the replica (documents outside
the keys, or other fields, are never compared). Every node then stops by SIGTERM. A seed passes when
(`gate_faults.py` docstring):

1. the history checker finds no violation;
2. the cut node acknowledges no write and answers no `linearizable` read (a 404 included) inside its cut;
3. the convergence check holds;
4. no group has two leaders in one term: the "leads its group in term" lines of every node log, keyed by the index
   path without the node (the product logs `xapiand://<node>/<path>`);
5. every node exit is one the harness caused (a kill, or the final SIGTERM), and each node exits 0 within 10 s of
   that SIGTERM;
6. both indexes acknowledge writes under faults, and every key one after healing;
7. no request is answered 5xx other than 503, 504 and `superseded` (F9, an error-code nuance by D247);
8. the seed ends within its bound (420 s, or less when the job's `--budget` leaves less).

A run that cannot judge is a harness error (exit 2), not a pass: nodes that never formed, a nemesis or client
that raised, no fault that healed with its node answering, no leadership line, or, on VMs, no operation sent
inside a cut. `result.json` counts acknowledged writes per index, 5xx answers by status and kind, and the exits.
`gate_selftest.py` plants one defect per check (a split term in the product's line format, a cut node that
acknowledges, a 500 of each kind, a node that aborts, writes refused after the first fault, a nemesis that raises,
a node stopped for good before converging, a seed longer than its budget, a stale start that exits 70 or aborts)
and requires its verdict.

Writes carry no `node` in the history: the node a client sends a write to may only forward it, so it is not
the node that acknowledges it, and the checker's "a node never reads behind a `quorum` write it acknowledged"
applies to the acknowledging node. The first smoke recorded the receiving node and the checker refused it: a
restarted follower served its older snapshot after forwarding a newer write, which D4 allows (`prefix` is any
replica's last refreshed snapshot).

The harness keeps one keep-alive HTTP connection per worker thread and node (`cluster.call`), opened again
once the node closes it (a kill, `Connection: close`), so a run opens connections per fault, not per request.
A request without an answer is status 0 and records why (`error`): `local` (EADDRNOTAVAIL and the host's other
socket errors), `refused` or `connect` when the connection failed and the request never left, so a write that
never left is `fail`; `timeout` or `closed` once it was sent, `info` for a write. `result.json` counts them by
op, level and kind (`unanswered`), and the connections opened (`connections`).

Before Xapiand:1b97092e6 every request opened and closed its own connection, one TIME_WAIT socket per
operation. On 2026-12-30 the host held 15,905 TIME_WAIT sockets of its 16,384 ephemeral ports at 16:35 UTC
(12,931 at 16:50), about 15,000 of them to the gate nodes' HTTP ports, and binds and connects failed host-wide.
A status-0 completion in a run of that harness during the exhaustion may be a local connect failure, not a node
that did not answer. Those completions were `info`, so they weaken the check but fail no seed; the runs the
exhaustion failed outright are in "Jobs".

The partition tier runs on VMs only. A process-tier node dials its peers at the addresses they advertise, so
the proxy mesh carries only the seed link and cannot cut member-to-member traffic; the guests' L2 cuts are
`guest/net.py partition`, both directions. The host reaches a cut guest through its SSH forward, outside the L2,
so the cut side's clients reach it. A job keeps each seed's history and node logs under `$JOB_OUT`; the guests'
system journals go to `cluster.sh run`'s own output, inside the job's checkout.

VM power loss is `harness/power_loss_check.sh`, one node on one guest, 20 seeds, each a job after the Linux
build.

## R4

The criterion is design section 5's quest 7 budget: at least 10^7 steps over at least 1,000 seeds for 3 and 5
voters. `group-heal` proved its own A5, a short budget per voter count (`suite.sh ^simulation_group_`, job
261123-161744-632918 at strata:04e523125802), which Xapiand's strata pin b0d2321f has moved past (347 commits,
70 files of `src/`, `sim/`, `test/group/` and `include/`). `group_sim_test ROW VOTERS` fixes its seeds in code
(1 to 8 per row, `test/group/sim_test.cc:756`, `:1011`, `:1064`) and takes no seed range or step budget, so no
job can run the gate's budget. It needs a seed-range argument in strata's `group_sim_test` (a strata quest for
the lead); then 1,000 seeds per row and voter count, as light jobs of at most 15 minutes.

## R6

`cluster`'s A6 jobs (261216-065909-419e72, 065910-fbdf42, 065910-de65cd, 065910-a8a573, 065916-18a798,
065913-259ee9, 065918-8a20a0, all at Xapiand:63b37b04e) passed on the macOS host, one of them with four
instances in parallel. None ran under the load that broke `detent:consensus-fetch-macos` (the macOS x86_64
runner's contention), and the code has changed since: it reruns at the gated commit under
`harness/cluster/loaded.sh`'s lanes.

## R7

`journal-replaces-wal` named T11, T12 and Q14 as the lead's measurements (its restore task journal, "T11/T12 are
the lead's measurements"); no job with those rows exists. The nearest, its like-for-like RESTORE A/B/A against
master (261124-160825-6198e5 plain, 261124-160827-b2b5ef full), is a T12 at `rf = 1` only, at the quest's
pre-landing code. All three run as `exclusive` jobs of at most 10 minutes; `harness/profile_bulk.sh --put` keeps
the WAL baseline build (its ruling 22).

## R9

Sanitizers are CI's (ASan, TSan) at the gated commit. The fuzz hours, each split into four 15-minute light
jobs of one worker:

| Decoder | Target | Where |
|---|---|---|
| The RPC lane | `consensus_fuzz_rpc` (`fuzz/rpc_fuzz.sh`) | consensus at Xapiand's pin 1f288fc1 |
| The shard RPC | `fuzz_rpc_methods` (`tests/cluster/`) | Xapiand, `-DFUZZ=ON` with Homebrew clang |
| Index patterns | `fuzz_index_pattern` (`tests/`) | Xapiand, `-DFUZZ=ON` |

`cluster` landed with the `FUZZ=ON` build waived for pre-existing CMake defects (`fuzz_index_pattern` lacking
`index_pattern.cc`, hunt Xapiand:b80da4c95 and Xapiand:34da5d6b2). The defect is still on master: the first fuzz
build, 261230-004422-5d40eb, fails to link `fuzz_index_pattern` (undefined `index_pattern::match`,
`Glob::Glob`, `Glob::step`, `Glob::start`), because its target at `CMakeLists.txt:1993-1995` lists only
`tests/fuzz_index_pattern.cc`; `fuzz_index_expand` beside it (`:2000-2002`) also lists
`src/index_pattern.cc`, the fix. Its replacement 261230-005624-c651c4 builds the same target, so it fails the
same way. Master links it since Xapiand:ebc829107 (job 261230-044301-cd98d7), so all three decoders run (`gate.sh
fuzz-build`, `gate.sh fuzz`, `gate.sh consensus-fuzz-build`, `gate.sh consensus-fuzz`).

## R5, R8, R10

| Row | Needs | Harness |
|---|---|---|
| R5 | 3 VMs; 100 leader kills, each a kill, an election and a first `quorum` write through a survivor (about 15 to 25 s), so 4 `exclusive` jobs of 10 minutes, 25 kills each | Missing: a timing loop on `gate_vm.py`'s `GuestCluster` (kill the group's leader, then PUT through a survivor every 50 ms until one is acknowledged) |
| R8 | 3 VMs (the same guests); the final Xapian release v1.0.0-alpha.11 (D195, tag `v1.0.0-alpha.11`) built for Linux in document-gate's VM with its Xapian dependency; five interleaved trials per row, one `exclusive` job of at most 10 minutes per trial pair | Partial: the VM tier's multicast L2 exists and section 1 cites the old cluster's discovery; missing are an ingest/search/aggregation driver that runs against both clusters on the guests, and the alpha.11 Linux build |
| R10 | One process node with 10^4 groups (no VMs), plus 3 to 5 VMs for keepalives against the node count; one `exclusive` job of at most 10 minutes per row, about 10 rows | Partial: `harness/cluster/start_store_bench.cc` (the start store per index) and `found_bench.cc` (founds per second) exist; the per-group memory, descriptor and idle-CPU sampler, the turn-log census and the keepalive counter are missing; `placement`'s root-cost rows live in strata's placement tests |

## Gate sample

The rows D247 makes the gate's, at Xapiand:52772cf8f (code of Xapiand:8f091a7a3: master 42af96e31 plus the
harness) unless noted, judged by the harness before review round 1's fixes ("R2 and R3" lists today's checks).
Every attempt counts: an attempt quiet voided after a seed printed FAIL is a failure, not a retry to pass. "0
violations" is the history checker on every operation; "acknowledged" counts `ok` answers to `quorum` writes.

| Row | Job | Result |
|---|---|---|
| R1, 3 and 5 processes | 261231-124115-1a18ef (`cluster` check, 14.7 min) | 7 of 7 items pass at each size; new leader 3.0 s (3 nodes) and 1.0 s (5) after the leader's kill, a write through a survivor 3.0 s and 1.1 s after; replay 40 of 40 on every node; history 89 and 93 operations on 82 keys, 0 violations |
| R1, 3 and 5 VMs | 261231-123958-6e61af (after Linux build 261230-200539-2fa606) | 7 of 7 items pass at each size; new leader 1.5 s and 1.4 s, write 1.6 s and 1.6 s after the kill; replay 40 of 40; history 89 and 93 operations, 0 violations |
| R2/R3 `kill -9`, seeds 1-24 | 261231-124201-58ca7c (1-6), -124207-a88098 (7-12), -124214-87640a (13-18); 261230-200027-cae68c (19-24, at Xapiand:c5dcd6317) | 24 of 24 ok: 171,588 `quorum` writes acknowledged of 196,064 sent, 661,441 operations, 0 violations, digests equal, no split term (recounted by group); 75.6 to 173.7 s a seed. 500s: 5 blob-locator GETs (seeds 3, 5, 13, 15, 18; F8) |
| R2/R3 `SIGSTOP`, seeds 1-24 | 261230-200045-7b62f7 (1-6), -200046-889d9a (7-12), -200047-84c40a (13-18), -200047-0a53ed (19-24), at Xapiand:c5dcd6317 | FAIL (F5): attempt 1 of 261230-200045-7b62f7, seed 3, "gate_blobs/b0: no linearizable read in 60 s" (623.4 s; node1 logs 88 busy refusals), then quiet voided the attempt at its bound and attempt 2 passed. The final attempts: 162,202 writes acknowledged of 171,825, 763,911 operations, 0 violations; 73.8 to 252.3 s a seed. 500s: 1 blob-locator GET (seed 3, F8), 15 superseded writes (seeds 1, 6, 8, 10, 12, 14, 15, 23, 24; F9) |
| R2/R3 partitions on 3 VMs, seeds 1-5 | 261231-124002-6b4fcd | 5 of 5 ok: 13,323 writes sent (acknowledged not counted: the job kept no history), 57,293 operations, 0 violations, digests equal; 118.9 to 164.6 s a seed. Clients never sent to the cut node, and R3 cannot be recounted (no logs) |
| R2 VM power loss, two runs | 261231-130050-90be14 (seed 3), -130050-9bd687 (seed 4), at Xapiand:37a93c21a (harness fix b5bb3ef95) | 60 of 60 replays each (20 acknowledged writes, the marks and random entries past `mkfs`): every acknowledged write present, 0 failed. At the fixed harness 3 of the 4 seeds run pass; seed 1 fails (F7, next row) |
| R2 VM power loss, outside the sample | 261231-130145-321290 (seed 13), 261231-130051-b39126 (seed 1) | Seed 13: 60 of 60. Seed 1: FAIL, "the node exited 78 at start on /home/cluster/replayed" after 42 replays passed: F7 |
| R9 shard RPC | 261231-124038-e571d5 (build 261231-124032-4ee566) | `fuzz_rpc_methods` 600 s: 1,988,152 runs, 3,308 exec/s, 247 new units, 0 crashes |
| R9 index patterns | 261231-124046-e5206f (build 4ee566) | `fuzz_index_pattern` 600 s: 711,565 runs, 1,183 exec/s, 2,395 new units, 0 crashes |
| R9 RPC lane | 261231-124056-4858d7 (build 261231-124050-615df8, consensus 1f288fc1) | `consensus_fuzz_rpc` 612 s at `-fork=2`: 3,520,546 runs, cov 1464, 0 oom/timeout/crash |
| A13 stale journal | 261231-124104-8c1e04 | Refused at start twice (exit 65, "a layout no release wrote" each time: F3's text), the 27 files outside the journal byte-equal (changed, removed, added: none) |

## Jobs

Round 2, at Xapiand:2be9db932 (master at Xapiand:fdcbc10db plus the gate's harness and this report). Each job
names its inputs (`--inputs`: the build's `src/`, `cmake/`, `contrib/` and build files, and the harness files
it runs), so a later commit that changes none of them keeps it. Builds land outside the checkouts at paths
keyed by their inputs' tree (`gate.sh bin host|linux`), because a critical quest's jobs run in fresh
checkouts.

| Job | What | For |
|---|---|---|
| 261230-042833-8f1a7b | Host build of the head (`gate.sh host`) | R1, R2 |
| 261230-043748-d78774 | The `cluster` check: `run.sh check --nodes 3`, then `5` (`campaign verify`) | R1 |
| 261230-042834-405cb1 | Linux build of the head (`gate.sh linux`), 3 retries that resume the build | R1, R2 |
| 261230-043148-aac732 | `gate.sh vm-check 3`, then `5` | R1 |
| 261230-043740-3ab75d | `gate.sh stalejournal` | A13 |
| 261230-043656-9f1879, 261230-043721-0af286 | Fuzz builds: Xapiand `fuzz_rpc_methods` and `fuzz_rpc_seed`; consensus at 1f288fc1 (`--ref`) | R9 |
| 261230-010240-48df13 | Probe of finding F1 (round 1, done) | F1 |

R2/R3 `kill -9`, 6 seeds a job, priority -1, after the host build, at Xapiand:9455e9abb (connection reuse, "R2 and R3"): 261230-110812-d84368 (1-6), 261230-110813-4f8f24 (7-12), 261230-110813-08e2de (13-18), 261230-110814-1e510d (19-24), 261230-110816-383563 (25-30), 261230-110817-056abc (31-36), 261230-110817-e81149 (37-42), 261230-110818-3c4d76 (43-48), 261230-110820-d1d4bd (49-54), 261230-110820-6433ee (55-60), 261230-110821-42dc51 (61-66), 261230-110822-6eba80 (67-72), 261230-110823-46547c (73-78), 261230-110823-09d901 (79-84), 261230-110824-5f0c6e (85-90), 261230-110825-dd4391 (91-96), 261230-110825-08c0bb (97-102), 261230-110826-b0685d (103-108), 261230-110827-8b2fde (109-114), 261230-110828-0abb8e (115-120), 261230-110829-f26372 (121-126), 261230-110830-6aec22 (127-132), 261230-110831-9d07a3 (133-138), 261230-110831-d98f42 (139-144), 261230-110832-08b6f2 (145-150), 261230-110833-ea114b (151-156), 261230-110834-9072a2 (157-162), 261230-110835-6bdab1 (163-168), 261230-110836-3cea48 (169-174), 261230-110836-0ea88d (175-180), 261230-110837-c6ba49 (181-186), 261230-110838-5b4c68 (187-192), 261230-110840-97fe8f (193-198), 261230-110841-390a47 (199-200).

R2/R3 `SIGSTOP`, 6 seeds a job, priority -1, after the host build, at Xapiand:9455e9abb (connection reuse, "R2 and R3"): 261230-110842-cbfdf6 (1-6), 261230-110843-03c85b (7-12), 261230-110844-545825 (13-18), 261230-110844-fe9db4 (19-24), 261230-110845-122052 (25-30), 261230-110846-e448aa (31-36), 261230-110847-f9b787 (37-42), 261230-110848-4e10a3 (43-48), 261230-110849-c27a45 (49-54), 261230-110850-0f92d5 (55-60), 261230-110850-fef8f7 (61-66), 261230-110851-7008c5 (67-72), 261230-110852-faf28e (73-78), 261230-110853-00951e (79-84), 261230-110854-03873e (85-90), 261230-110855-f91c8c (91-96), 261230-110856-8e14f3 (97-102), 261230-110856-5d962b (103-108), 261230-110857-cd15a8 (109-114), 261230-110858-1100c2 (115-120), 261230-110859-16c80c (121-126), 261230-110901-14ae35 (127-132), 261230-110902-77ccc5 (133-138), 261230-110902-f38dac (139-144), 261230-110903-a44228 (145-150), 261230-110904-607d64 (151-156), 261230-110905-7d72f8 (157-162), 261230-110905-fe4f2a (163-168), 261230-110906-740a02 (169-174), 261230-110907-cd95fa (175-180), 261230-110908-d5b6ce (181-186), 261230-110908-5f29a2 (187-192), 261230-110909-a6bccf (193-198), 261230-110910-8510d4 (199-200).

R2 VM power loss, one seed a job, priority -1, after the Linux build: 261230-043152-939fc3 (seed 1), 261230-043156-e6cb4b (seed 2), 261230-043200-6a6893 (seed 3), 261230-043204-10a73f (seed 4), 261230-043207-8f5511 (seed 5), 261230-043211-31c8ac (seed 6), 261230-043215-7ad31e (seed 7), 261230-043218-092603 (seed 8), 261230-043222-cf554e (seed 9), 261230-043226-ebf958 (seed 10), 261230-043230-a4dc29 (seed 11), 261230-043234-6ad07a (seed 12), 261230-043238-d7b04c (seed 13), 261230-043241-34bff9 (seed 14), 261230-043245-4da9e5 (seed 15), 261230-043249-4a740d (seed 16), 261230-043252-07ef3d (seed 17), 261230-043256-0171f0 (seed 18), 261230-043300-8a54ce (seed 19), 261230-043303-5626e6 (seed 20).

R2/R3 partitions on 3 VMs, 5 seeds a job, priority -1: 261230-043307-25a4f0 (seeds 1-5, after the Linux build), then,
after it: 261230-043310-96bc59 (6-10), 261230-043318-06a655 (11-15), 261230-043327-b4a655 (16-20), 261230-043332-a5ead1 (21-25), 261230-043335-945f3f (26-30), 261230-043339-7211b4 (31-35), 261230-043343-c8ebcf (36-40), 261230-043346-b211e8 (41-45), 261230-043350-91b359 (46-50), 261230-043353-3dbe30 (51-55), 261230-043357-df563a (56-60), 261230-043401-aef0cb (61-65), 261230-043406-2cc6e0 (66-70), 261230-043411-66fedd (71-75), 261230-043416-36cf27 (76-80), 261230-043421-9353c0 (81-85), 261230-043427-f7ae43 (86-90), 261230-043433-1faa9c (91-95), 261230-043439-18ccfa (96-100), 261230-043445-aa20ec (101-105), 261230-043451-ed27b5 (106-110), 261230-043458-433011 (111-115), 261230-043504-0da012 (116-120), 261230-043509-0bafbf (121-125), 261230-043515-15961a (126-130), 261230-043521-bcb290 (131-135), 261230-043528-b819a3 (136-140), 261230-043533-3d44a8 (141-145), 261230-043539-ae126d (146-150), 261230-043544-3d7cab (151-155), 261230-043550-56785a (156-160), 261230-043554-ebf52c (161-165), 261230-043559-b95af9 (166-170), 261230-043604-6c314d (171-175), 261230-043609-f6f77d (176-180), 261230-043614-efd84c (181-185), 261230-043619-e2f7d6 (186-190), 261230-043624-3c431d (191-195), 261230-043628-baf429 (196-200).

R9 fuzz, priority -1: 261230-043700-29bd09 (`fuzz_rpc_methods` part 1), 261230-043704-21a3b7 (`fuzz_rpc_methods` part 2), 261230-043708-9be12a (`fuzz_rpc_methods` part 3), 261230-043713-7e1487 (`fuzz_rpc_methods` part 4), 261230-043717-95445c (`fuzz_rpc_methods` part 5), 261230-043725-b1ed6d (`consensus_fuzz_rpc` part 1), 261230-043730-b4f34e (`consensus_fuzz_rpc` part 2), 261230-043735-4d2052 (`consensus_fuzz_rpc` part 3).

Round 3, at Xapiand:c5dcd6317 (master merged at f044bed3e with umask-state-dirs, which clears F4; every input changed, so every job reruns). New id (the job it reruns): host build 261230-200328-086f34 (261230-042833-8f1a7b); Linux build 261230-200539-2fa606 (261230-111051-06ca35 and 261230-042834-405cb1); kill9 and SIGSTOP: 261230-200027-cae68c (261230-110814-1e510d), 261230-200028-fb4219 (261230-110817-056abc), 261230-200028-8bb8c0 (261230-110817-e81149), 261230-200029-177c98 (261230-110818-3c4d76), 261230-200030-1952cc (261230-110820-6433ee), 261230-200030-142e7b (261230-110820-d1d4bd), 261230-200031-8b0c09 (261230-110821-42dc51), 261230-200032-068ea6 (261230-110822-6eba80), 261230-200033-d8a9a4 (261230-110823-09d901), 261230-200033-44936e (261230-110823-46547c), 261230-200034-c887ca (261230-110824-5f0c6e), 261230-200035-b7b6c4 (261230-110825-08c0bb), 261230-200035-17a0e0 (261230-110825-dd4391), 261230-200036-8ff91b (261230-110826-b0685d), 261230-200037-b2df86 (261230-110827-8b2fde), 261230-200037-3afa55 (261230-110828-0abb8e), 261230-200037-3602ef (261230-110829-f26372), 261230-200038-d8a82e (261230-110830-6aec22), 261230-200038-8e971e (261230-110831-9d07a3), 261230-200039-774cfe (261230-110831-d98f42), 261230-200040-2c2b0a (261230-110832-08b6f2), 261230-200040-652e8e (261230-110833-ea114b), 261230-200041-c4911c (261230-110834-9072a2), 261230-200041-875e21 (261230-110835-6bdab1), 261230-200042-18a530 (261230-110836-0ea88d), 261230-200042-16f461 (261230-110836-3cea48), 261230-200043-a92f15 (261230-110837-c6ba49), 261230-200044-5a9a47 (261230-110838-5b4c68), 261230-200044-617414 (261230-110840-97fe8f), 261230-200045-05bfd2 (261230-110841-390a47), 261230-200045-7b62f7 (261230-110842-cbfdf6), 261230-200046-889d9a (261230-110843-03c85b), 261230-200047-84c40a (261230-110844-545825), 261230-200047-0a53ed (261230-110844-fe9db4), 261230-200048-0be123 (261230-110845-122052), 261230-200048-4f84d0 (261230-110846-e448aa), 261230-200049-113498 (261230-110847-f9b787), 261230-200050-3e15b4 (261230-110848-4e10a3), 261230-200050-848594 (261230-110849-c27a45), 261230-200051-d502a4 (261230-110850-0f92d5), 261230-200052-88b0d5 (261230-110850-fef8f7), 261230-200052-0d9032 (261230-110851-7008c5), 261230-200053-6c00f1 (261230-110852-faf28e), 261230-200054-079a25 (261230-110853-00951e), 261230-200054-8191bc (261230-110854-03873e), 261230-200055-8d0218 (261230-110855-f91c8c), 261230-200056-e5d292 (261230-110856-5d962b), 261230-200057-f68254 (261230-110856-8e14f3), 261230-200058-4ab0fb (261230-110857-cd15a8), 261230-200059-82daf6 (261230-110858-1100c2), 261230-200100-3458e3 (261230-110859-16c80c), 261230-200101-317e94 (261230-110901-14ae35), 261230-200101-63cba3 (261230-110902-77ccc5), 261230-200102-0aad2b (261230-110902-f38dac), 261230-200103-e5223c (261230-110903-a44228), 261230-200104-f58831 (261230-110904-607d64), 261230-200105-9f4486 (261230-110905-7d72f8), 261230-200106-37e82a (261230-110905-fe4f2a), 261230-200106-d3a454 (261230-110906-740a02), 261230-200107-16785d (261230-110907-cd95fa), 261230-200108-7abe7a (261230-110908-5f29a2), 261230-200109-e20d69 (261230-110908-d5b6ce), 261230-200109-e3c7bc (261230-110909-a6bccf). VM tiers, after the Linux build: 261230-200539-269f04 (261230-111329-0a2b58), 261230-200540-cfc9ba (261230-043152-939fc3), 261230-200541-f47f0d (261230-043156-e6cb4b), 261230-200542-05921f (261230-043200-6a6893), 261230-200543-5b7100 (261230-043204-10a73f), 261230-200543-760244 (261230-043207-8f5511), 261230-200544-6c5bcb (261230-043211-31c8ac), 261230-200545-a4412f (261230-043215-7ad31e), 261230-200545-ea873f (261230-043218-092603), 261230-200546-c559e9 (261230-043222-cf554e), 261230-200547-8f1afc (261230-043226-ebf958), 261230-200548-ab0031 (261230-043230-a4dc29), 261230-200548-855ffd (261230-043234-6ad07a), 261230-200549-f28ceb (261230-043238-d7b04c), 261230-200549-5a4acb (261230-043241-34bff9), 261230-200550-cff2bd (261230-043245-4da9e5), 261230-200550-bad464 (261230-043249-4a740d), 261230-200551-150a70 (261230-043252-07ef3d), 261230-200552-418510 (261230-043256-0171f0), 261230-200553-a91f9e (261230-043300-8a54ce), 261230-200553-e4da05 (261230-043303-5626e6), 261230-200554-c92c4e (261230-043307-25a4f0), 261230-200554-7b46c0 (261230-043310-96bc59), 261230-200555-14353f (261230-043318-06a655), 261230-200555-87074d (261230-043327-b4a655), 261230-200556-54e5da (261230-043332-a5ead1), 261230-200557-85263a (261230-043335-945f3f), 261230-200558-23cc29 (261230-043339-7211b4), 261230-200558-889d83 (261230-043343-c8ebcf), 261230-200559-dc8574 (261230-043346-b211e8), 261230-200559-10dcba (261230-043350-91b359), 261230-200600-893dd3 (261230-043353-3dbe30), 261230-200600-3aabe6 (261230-043357-df563a), 261230-200601-c9ba98 (261230-043401-aef0cb), 261230-200601-9399ee (261230-043406-2cc6e0), 261230-200602-05e3b6 (261230-043411-66fedd), 261230-200602-7b7954 (261230-043416-36cf27), 261230-200603-66ab1c (261230-043421-9353c0), 261230-200603-7be09a (261230-043427-f7ae43), 261230-200604-4748cb (261230-043433-1faa9c), 261230-200604-831a16 (261230-043439-18ccfa), 261230-200605-fb1576 (261230-043445-aa20ec), 261230-200606-b9fa3d (261230-043451-ed27b5), 261230-200606-d298cd (261230-043458-433011), 261230-200607-6a7692 (261230-043504-0da012), 261230-200607-224515 (261230-043509-0bafbf), 261230-200608-00f500 (261230-043515-15961a), 261230-200609-313b86 (261230-043521-bcb290), 261230-200609-e370cd (261230-043528-b819a3), 261230-200609-d045aa (261230-043533-3d44a8), 261230-200610-dfa60b (261230-043539-ae126d), 261230-200610-0ae584 (261230-043544-3d7cab), 261230-200611-ca7e28 (261230-043550-56785a), 261230-200611-28a1ae (261230-043554-ebf52c), 261230-200612-e91b42 (261230-043559-b95af9), 261230-200613-e06e4c (261230-043604-6c314d), 261230-200613-e656fd (261230-043609-f6f77d), 261230-200614-9df202 (261230-043614-efd84c), 261230-200614-ad8ae8 (261230-043619-e2f7d6), 261230-200615-8915af (261230-043624-3c431d), 261230-200615-577603 (261230-043628-baf429). The process reruns queued before the host build 261230-200328-086f34 run after the passed build 261230-042833-8f1a7b, whose binary is at the old input tree: those claimed before the new build finished failed on the missing `host/2da1c7bcadb9/xapiand`: kill9 61-66, 73-78, 91-96 and 97-102 (261230-200031-8b0c09, -200033-44936e, -200035-17a0e0, -200035-b7b6c4), rerun after it passed as 261230-201740-a707db, -201741-379fec, -201741-f2dd98 and -201742-8daddd.

Round 2's kill9 and SIGSTOP jobs at Xapiand:2be9db932 are superseded by the reruns above at Xapiand:9455e9abb:
seeds 1-12 and 25-54 passed there (261230-042846-c3380b, -042848-be09ed, -042856-3fafcb, -042858-a24cbe,
-042901-819afa, -042903-bb1de8, -042906-041360); 261230-042851-feee8b (13-18) and 261230-042853-f5850d (19-24)
died on the port exhaustion (`could not bind on any address out of [('127.0.0.1', 0)]` at a seed's start, after
seeds 13-14 and 19 passed), a harness error, not the product's. Probes of one 30 s kill9 seed run side by side:
261230-104218-9feb00 (before) peaked at 11,708 TIME_WAIT sockets to its nodes' HTTP ports over 12,077 ops;
261230-104216-09fba7 (connection reuse) opened 42 connections for 11,936 ops and left none, 0 violations.
The partition and VM power-loss jobs were skipped behind the failed Linux build 261230-042834-405cb1 and are not
rerun here.

Round 1's jobs (at Xapiand:2efe4c7df, keyed by the whole tree) are superseded by these: the host build
261230-004504-60cad8 and kill9 seeds 1-6 261230-004516-1949b0 passed (6 seeds, 4,762 to 10,260 writes each,
0 violations, digests equal); the Linux build 261230-003926-11b6ac ran out of memory (g++ killed at `-j4` in
the 6 GiB VM, attempts 2 and 3, after attempt 1's apt and cold build reached its 30-minute deadline); the
stale-journal probe 261230-003941-e8d2b1 looked for `.xapiand/journal`, which master no longer has; the fuzz
build 261230-004422-5d40eb failed to link `fuzz_index_pattern` (R9); the rest were skipped behind those or
queued.

## Findings

**F1.** A `linearizable` get-by-id answers `500 Internal Server Error` with "Dispatching HTTP request: consensus
call rejected" in the node log. The harness smoke (kill9 seed 1, 20 s, on footprint-regression's host build: master plus that quest's change) saw 1,171 of 3,109 `linearizable` reads
answer 500, the first 2.5 s before the first fault, at every node; writes in the same windows answered 503. A
refused consensus call is a retryable unavailability (503 with `Retry-After`, as writes answer), not a server
error. The history checker counts a 500 as unknown, so R2 is unaffected. Repro: job 261230-010240-48df13 at
the gate head (master's product code). For the lead: a quest; this gate fixes nothing.

**F1, root cause.** `caught_up` (`src/database/shard_group.cc:1111-1128`), the `read=linearizable` barrier of
`Shard::engine_for_read` (`src/database/shard.cc:1627`), maps only `consensus::closed`; a `consensus::rejected`
(`NotLeader` or `NotReady` at a replica that does not lead the group, or not yet) escapes to the HTTP dispatch
as a `std::runtime_error`, a 500. Its siblings map it: `read_caught_up` (`:813-819`) raises `NotLeader`, and
the propose path (`:1068-1077`) raises `NotLeader` or an `engine::Error` of `refusal_kind`. Job
261230-010240-48df13 (kill9 seed 1, 30 s, the gate head's product code, Xapiand:2efe4c7df) reproduces it: 201 of
471 `linearizable` reads answer 500 (252 answer 200, 16 404), at all three nodes (85, 56, 60); 144 of the 201
come in the 5 s before the first fault (first 500 at 6.59 s, first `kill -9` at 9.23 s), while the groups
elect; 545 "consensus call rejected" lines in the node logs. `prefix` reads answer no 500. The fix (a quest of
its own, not this gate's): map `rejected` in `caught_up` as `read_caught_up` does (`NotLeader`, which a relayed
request answers as `not_leader`, `src/server/http_relay.cc:189`), so a follower's linearizable read is never a
server error.

**F3.** A data directory whose journal is older than its root's records (the stale-journal probe's step 3:
`.xapiand/groups` and `.xapiand/groups.replicas` put back from a copy taken at an earlier clean stop) refuses
to start, exit 65, with every file outside the journal byte-equal; but the line names the wrong cause and
remedy: "`.xapiand/root` holds the root group's records at group 1, a layout no release wrote. Export the data
with the build that wrote it ...". `RootRecords::open` (`src/cluster/membership_root.cc:1307-1313`) reads any
`group_fenced` of the root as the legacy layout when the host holds group 1 (`Groups::legacy_root_group`), and
the current layout holds group 1 too, a shard group's (placement's counter starts there; the probe's
`.xapiand/groups` has `g0000000000000001-*` files from its first start).
The legacy test needs the root's own row missing too (`!groups_.holds(Groups::root_group)`); a fenced root
otherwise names the journal being behind, the remedy of `docs/mechanisms/journal-durability.md` "Refusals at
open" (put back the journal this directory last stopped with). Repro: `gate.sh stalejournal` (the probe at
Xapiand:2efe4c7df's binary: refused, the index untouched). The refusal is right (A13); its text is a quest's.

**F2 (the gate's configuration, the lead's).** The quest's `cluster` check runs `harness/run_all.sh cluster`, a
layer `run_all.sh` does not have: `campaign verify` job 261230-003907-7ca8ce exits 2 ("unknown layer: cluster")
after its build. `cluster` replaced that command with `run.sh check --nodes 3` and `--nodes 5` (2026-11-21);
R1's process rows run that command as job 261230-010415-c4925d.

**F5.** After a `SIGSTOP` of the node that leads index `gate`'s group, that node's `gate` turn is never
released: every later request and autocommit on it answers "The index is busy: its turn did not come in time"
(`src/database/pool.cc:411`) for 10 minutes, until SIGTERM, whose shutdown then hangs on "HTTP is busy"
(`src/manager.cc:1039`). The other two nodes agree, so R3's digests differ at the stopped node only; no
acknowledged write is lost. At c5dcd6317 it hit 7 SIGSTOP seeds in 9 attempts: 3 (the gate sample,
261230-200045-7b62f7), 57, 62, 92, 146 twice, 151 twice and 159, each with one node logging 51 to 187 busy
refusals, each attempt then voided at its job's bound and requeued. Seeds 146 (job 261230-200103-e5223c) and
151 (261230-200104-f58831), under the round's full host load: node2 leads `gate` in term 1, is stopped with a `gate`
request in flight (seed 151: a prefix GET /gate/k7 at 09:10:57 that never answers, "Request taking too long
~10002.8ms"), node1 leads term 2 four seconds later, and node2 resumes as the deposed leader; its prefix
reads answer 503 64 times in the converge check (seed 146), 177 busy refusals in seed 151. The holder waits on
something no bound covers: `take_turn`'s waits are bounded (`turn_deadline`, `caught_up`'s
`WaitBound::deadline`), so the holder is a turn taken before the pause whose await a step-down never wakes. Not
reproduced on a quieter host (both seeds pass, 102.9 s and 77.6 s). Across the jobs' three attempts each (quiet
voided two), seed 146 failed twice and passed once (126.9 s), and seed 151 failed twice, the third time as "gate/k0:
no linearizable read in 60 s" (634.4 s), and passed once (92.4 s). Both jobs hit their 15-minute bound because
the stuck seed took 633 s and 626 s.

**F6.** A node started with a join token and no `--seed` exits at once, "cluster: joining <id>: no seed to ask"
(`src/cluster/identity.cc:503-504`): a token join asks only its seeds, and multicast serves membership after
the join, never the join itself. `docs/design/cluster-membership.md` M2 says an empty directory "finds its
cluster by multicast or `--seed`"; `xapiand token create` prints the run command with `--seed`
(`src/cluster/server.cc:378-379`), so the documented operator command works. The gate's VM formation ran the
multicast path and every VM row failed on it (round 3's checklist 261230-200539-269f04, partition seeds 1-5
261230-200554-c92c4e); the VM rows now run the printed command.


**F8 (blob-locator 500s).** Six GETs of stored blobs answered 500 "A stored blob's record ends before its
locator's size" (`engine::errc::corrupt`) in the sample: kill9 seeds 3, 5, 13, 15 and 18, SIGSTOP seed 3 (the
reviewer's recount of the node logs). `blob-read-at-catchup` fixes this class after the sample's code; the
harness now fails a seed on one, so the rerun at the gated commit shows whether any remain.

**F9 (superseded 500s).** Fifteen `quorum` writes answered 500 "another term's entry committed at the placement"
(`consensus::superseded` reaching the HTTP dispatch) in SIGSTOP seeds 1, 6, 8, 10, 12, 14, 15, 23 and 24. The
write did not commit and its outcome stays unknown (`info`), so no acknowledged write is lost: an error-code
nuance by D247 (F1's class, a retryable status wanted), a hunt row; the harness counts it and fails no seed on it.

**F7 (torn founding).** A power loss during a lone node's first start, before any write, leaves a directory that
never starts: VM power-loss seed 1 (261231-130051-b39126, harness fixed at Xapiand:b5bb3ef95) replays the log
to such an entry and the restart exits 78, "cluster: refused: token (.xapiand/cluster holds a join key and no
certificate: run with the token ...)" (`src/cluster/identity.cc:581`). A node that cannot restart after a
crash is a crash in effect (D247): quest `torn-founding`, release work; seed 1 reruns at its landing, and the
20-run power-loss tier cannot pass before it.

**Findings' quests.** F1: `linearizable-get-rejected`, landed (Xapiand:26725890b). F3: `stale-journal-refusal`,
after the release (D247: the refusal is right, its text is not). F4: `umask-state-dirs`, landed
(Xapiand:992c3a586). F5: strata `adopt-answers-waiters` (the cause: an install's `adopt` answers no quorum waiter
at or below its index), then `deposed-turn-held`; the SIGSTOP tier reruns at their landing. F6: a hunt row
pending the owner (default: after the release; the printed join command works). F7: `torn-founding`.

## Verdict

**The gate sample passes except F5 and F7, each a release quest** (A2 and A9 as D247 defines them), at the code
before the merge of master at Xapiand:45ff1ddf5, every attempt counted:

| Row | Status |
|---|---|
| R1 Parity | Pass: 3 and 5 processes, 3 and 5 VMs, every item |
| R2 No acknowledged loss | `kill -9` seeds 1-24 and partitions 1-5 pass; `SIGSTOP` fails on F5 (seed 3, attempt 1), its final attempts pass; power loss seeds 3 and 4 pass, seed 1 fails on F7. 0 of the 333,790 acknowledged process-tier `quorum` writes lost, 0 violations |
| R3 No split brain | No split term in the 48 process seeds (recounted by group); convergence fails on F5 in SIGSTOP seed 3's first attempt; the partition seeds cannot be recounted (no logs kept) |
| R4 Simulation | Quest `cluster-gate-sim` |
| R5, R8, R10 | Quest `cluster-gate-rows` |
| R6 Migration | Open: needs `cluster`'s A6 rerun under the `consensus-fetch-macos` load ("R6") |
| R7 The journal's cost | Open: T11, T12 and Q14 were never run ("R7") |
| R9 Every gate | Smokes pass (three decoders, 600 s each, 0 crashes); sanitizers are CI's at the gated commit |
| A11 Scope | Decided (D113) |
| A13 Stale journal | Pass (the refusal's exit and line at both starts) |

The merge at Xapiand:45ff1ddf5 changes the inputs of every row but the RPC lane's (strata pin b0e267e7,
`src/cluster/`, `src/database/`, `CMakeLists.txt`), so the sample's jobs rerun there before the gate lands; the
numbers above are the sample's at the code it ran.

The sample's harness could not fail on a split term, a node crash, zero acknowledged writes, a nemesis
exception or a 500, and never sent to a cut node (review round 1's C1, C2, G1); those checks exist now and the
rows rerun at the gated commit. A seed stuck on F5 ended in a void and a requeue (C3); now it fails within its
converge deadline and its seed bound, and the job exits 1 inside its own bound.

The full tiers stay `--later` checks that `release` requires green at its own commit: `r2-kill9`,
`r2-sigstop`, `r2-partition`, `r2-powerloss`, `r9-fuzz`, `r9-consensus-fuzz`. `r2-sigstop` cannot pass until
`adopt-answers-waiters` and `deposed-turn-held` land (F5, seeds 146 and 151), nor `r2-powerloss` until
`torn-founding` does (F7, seed 1).
