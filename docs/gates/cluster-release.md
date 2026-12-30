# The release's cluster gate

The gate of `docs/design/cluster-release.md` section 7 (D117, D196), run once over the four landed cluster
features: `group-heal` (strata:04e523125802), `placement` (strata:e9f0fafde62e), `journal-replaces-wal`
(Xapiand:9c3ee442a) and `cluster` (Xapiand:04ccb164d). It builds nothing in the product: the gate's own runs
are `harness/cluster/gate*`. The gated commit is the quest branch's head, master plus the gate's harness and
this report; Xapiand pins strata b0d2321f and consensus 1f288fc1 there.

Scope (A11, D113 Q4): 3 to 5 local QEMU VMs through `tools/vm/cluster.sh`, never AWS; R8 against the
Xapian-era cluster; the 30- and 300-node rows after the release (D35).

## Rows

| Row | Target | Procedure | State |
|---|---|---|---|
| R1 Parity | Section 1's checklist, items 1 to 6 and the history check | `run.sh check` on 3 and 5 processes (the `cluster` check); `gate.sh vm-check 3` and `5` on VMs | Queued: see "R1" |
| R2 No acknowledged loss | Zero `quorum` writes lost; `quorum` writes and `linearizable` get-by-id linearizable, `prefix` get-by-id a consistent prefix (D4) | 200 seeded runs of 60 s per tier: `kill -9` and `SIGSTOP` on processes, partitions on 3 VMs (`gate_faults.py`); VM power loss, 20 runs (`harness/power_loss_check.sh`) | Queued, priority -1: see "R2 and R3" |
| R3 No split brain | At most one leader per group per term; every node's digest per group, stored blobs included, equal after healing | The same runs' checker output: node logs' "leads its group in term" lines, and each node's `prefix` reads of every key after healing | With R2 |
| R4 Simulation | 10^7 steps over 1,000 seeds, 3 and 5 voters, every fault class | `group-heal`'s simulator rows | Needs a budget option the simulator lacks: see "R4" |
| R5 Failover | Write unavailability after a leader kill, p99 over 100 kills, against the old 300 s stall plus a 10 to 30 s election | 100 kills on 3 VMs | Not run: harness missing, see "R5, R8, R10" |
| R6 Migration | `cluster`'s migration run (its A6) under the load that broke `detent:consensus-fetch-macos`, on macOS | `cluster`'s A6 jobs | Needs a rerun: see "R6" |
| R7 The journal's cost | T11, T12 and Q14 (`journal-replaces-wal`'s measurements) | `exclusive` jobs on the macOS host | Never run: see "R7" |
| R8 Against the Xapian-era cluster | Ingest (`ack=none`, `quorum` beside it), search and aggregation on the same 3 VMs, faster than v1.0.0-alpha.11 on every row | Five interleaved trials, `exclusive` jobs; the old cluster on the VM tier's multicast L2 | Not run: see "R5, R8, R10" |
| R9 Every gate | CI's sanitizers green at the gated commit; one CPU-hour of fuzzing per new decoder (the RPC lane, the shard RPC, index patterns); fixtures; coverage | CI, and light jobs | Fuzz queued, priority -1: see "R9" |
| R10 Scale statement | Per-group memory, descriptors, idle CPU at 10^4 groups per node; first-write latency; retained turn log; keepalives per second; the root's and a node's costs and index creations per second against index and shard counts | One `exclusive` job of at most 10 minutes per row, and the statement | Not run: see "R5, R8, R10" |
| A11 Scope | Q4 | D113 | Decided: 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A13 Stale journal | `strata-journal-behind` in the release; the stale-journal probe refuses with every index file byte-equal | Pins checked; the probe at the gated commit (`gate.sh stalejournal`) | Pins: yes. Probe queued |

## R1

The process rows are the quest's `cluster` check (`run.sh check --nodes 3` and `--nodes 5`), the same command
`cluster` landed on (job 261216-070142-4d86f9 at Xapiand:63b37b04e, which 111 files of `src/`, `tests/cluster/`,
`harness/cluster/` and `CMakeLists.txt` have changed since): it reruns at the gated commit.

The VM rows run the same `checklist.py` with `gate_vm.py`'s `GuestCluster`: one node per guest, bound to its L2
address 10.87.0.i, HTTP reached through an SSH forward, its data on the guest's disk. The nodes form the
cluster over the L2's multicast with node 1's token and no seed, as an operator on one LAN does; faults signal
the guest's process by its pid. The guests run a Linux build of the gated commit (`gate.sh linux`, built in
document-gate's VM, the base image the guests boot, libstdc++ static).

## R2 and R3

`gate_faults.py`, one 60 s run per seed on a fresh 3-node cluster. Indexes `gate` (8 keys) and `gate_blobs` (4
keys of 32 KiB stored blobs), one shard on every node. Three writers PUT unique values at the default `quorum`
ack, one in five a blob; two readers get by id at `linearizable` and `prefix`; clients pick nodes outside the
current fault. The nemesis faults one node at a time every 2 to 6 s, seeded. After healing, each key is read at
`linearizable`, then at `prefix` on every node until it returns that value, and the nodes' digests compare. A
seed passes on zero checker violations, equal digests and no group with two leaders in one term; a run whose
logs hold no leadership line is a harness error, not a pass.

Writes carry no `node` in the history: the node a client sends a write to may only forward it, so it is not
the node that acknowledges it, and the checker's "a node never reads behind a `quorum` write it acknowledged"
applies to the acknowledging node. The first smoke recorded the receiving node and the checker refused it: a
restarted follower served its older snapshot after forwarding a newer write, which D4 allows (`prefix` is any
replica's last refreshed snapshot).

The partition tier runs on VMs only. A process-tier node dials its peers at the addresses they advertise, so
the proxy mesh carries only the seed link and cannot cut member-to-member traffic; the guests' L2 cuts are
`guest/net.py partition`, both directions.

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
same way. The index-pattern hour waits for that line on master; the other two run (`gate.sh fuzz-build`,
`gate.sh fuzz`, `gate.sh consensus-fuzz-build`, `gate.sh consensus-fuzz`).

## R5, R8, R10

| Row | Needs | Harness |
|---|---|---|
| R5 | 3 VMs; 100 leader kills, each a kill, an election and a first `quorum` write through a survivor (about 15 to 25 s), so 4 `exclusive` jobs of 10 minutes, 25 kills each | Missing: a timing loop on `gate_vm.py`'s `GuestCluster` (kill the group's leader, then PUT through a survivor every 50 ms until one is acknowledged) |
| R8 | 3 VMs (the same guests); the final Xapian release v1.0.0-alpha.11 (D195, tag `v1.0.0-alpha.11`) built for Linux in document-gate's VM with its Xapian dependency; five interleaved trials per row, one `exclusive` job of at most 10 minutes per trial pair | Partial: the VM tier's multicast L2 exists and section 1 cites the old cluster's discovery; missing are an ingest/search/aggregation driver that runs against both clusters on the guests, and the alpha.11 Linux build |
| R10 | One process node with 10^4 groups (no VMs), plus 3 to 5 VMs for keepalives against the node count; one `exclusive` job of at most 10 minutes per row, about 10 rows | Partial: `harness/cluster/start_store_bench.cc` (the start store per index) and `found_bench.cc` (founds per second) exist; the per-group memory, descriptor and idle-CPU sampler, the turn-log census and the keepalive counter are missing; `placement`'s root-cost rows live in strata's placement tests |

## Jobs

Queued at Xapiand:2efe4c7df (the gate head). Builds land outside the checkouts, in
`~/.scratch/xapiand/cluster-gate/` (a critical quest's jobs run in fresh checkouts, so a later job cannot
read an earlier one's build directory).

| Job | What | For |
|---|---|---|
| 261230-004504-60cad8 | Host build of the head | R1, R2 |
| 261230-010415-c4925d | `run.sh check --nodes 3`, then `5` | R1 |
| 261230-003926-11b6ac | Linux build of the head (`gate.sh linux`) | R1, R2 |
| 261230-003937-4b56d3 | `gate.sh vm-check 3`, then `5` | R1 |
| 261230-003941-e8d2b1 | `gate.sh stalejournal` | A13 |
| 261230-010240-48df13 | Probe of finding F1 | F1 |
| 261230-005624-c651c4, 261230-005625-754f14 | Fuzz builds: Xapiand `-DFUZZ=ON`; consensus at 1f288fc1 | R9 |

R2/R3 `kill -9`, 6 seeds a job, priority -1: 261230-004516-1949b0 (seeds 1-6), 261230-004519-02c409 (seeds 7-12), 261230-004523-cc6e19 (seeds 13-18), 261230-004526-917225 (seeds 19-24), 261230-004531-8c566a (seeds 25-30), 261230-004535-824a47 (seeds 31-36), 261230-004538-f693a5 (seeds 37-42), 261230-004542-d9441d (seeds 43-48), 261230-004546-7b4caf (seeds 49-54), 261230-004550-584afc (seeds 55-60), 261230-004553-f64fdf (seeds 61-66), 261230-004558-f0e21a (seeds 67-72), 261230-004602-31db62 (seeds 73-78), 261230-004605-6e9389 (seeds 79-84), 261230-004608-94558b (seeds 85-90), 261230-004612-e472fc (seeds 91-96), 261230-004616-e70983 (seeds 97-102), 261230-004621-04c344 (seeds 103-108), 261230-004625-83f140 (seeds 109-114), 261230-004629-e569ff (seeds 115-120), 261230-004633-4aea0e (seeds 121-126), 261230-004638-29b610 (seeds 127-132), 261230-004643-eaa8b4 (seeds 133-138), 261230-004647-31afce (seeds 139-144), 261230-004652-3efd8a (seeds 145-150), 261230-004656-241af0 (seeds 151-156), 261230-004701-a4e8aa (seeds 157-162), 261230-004706-0b2165 (seeds 163-168), 261230-004711-56ed8f (seeds 169-174), 261230-004715-d328be (seeds 175-180), 261230-004720-d65b33 (seeds 181-186), 261230-004724-664b45 (seeds 187-192), 261230-004728-f401f1 (seeds 193-198), 261230-004730-673cd5 (seeds 199-200).

R2/R3 `SIGSTOP`, 6 seeds a job, priority -1: 261230-004733-5a3419 (seeds 1-6), 261230-004736-34d5d4 (seeds 7-12), 261230-004739-66b017 (seeds 13-18), 261230-004742-9715aa (seeds 19-24), 261230-004745-108f5b (seeds 25-30), 261230-004748-382e1c (seeds 31-36), 261230-004750-230129 (seeds 37-42), 261230-004753-ccd516 (seeds 43-48), 261230-004756-1dc267 (seeds 49-54), 261230-004758-3d52c0 (seeds 55-60), 261230-004801-99e5bc (seeds 61-66), 261230-004804-afa28f (seeds 67-72), 261230-004807-d17ba2 (seeds 73-78), 261230-004810-adc072 (seeds 79-84), 261230-004812-837069 (seeds 85-90), 261230-004815-947cad (seeds 91-96), 261230-004817-66a22a (seeds 97-102), 261230-004820-39edb9 (seeds 103-108), 261230-004822-a6aa21 (seeds 109-114), 261230-004825-90854a (seeds 115-120), 261230-004828-0fd5ae (seeds 121-126), 261230-004831-e4c266 (seeds 127-132), 261230-004834-eae6bf (seeds 133-138), 261230-004837-1ec7ac (seeds 139-144), 261230-004840-62246f (seeds 145-150), 261230-004843-3f2b81 (seeds 151-156), 261230-004846-92dc01 (seeds 157-162), 261230-004848-158dda (seeds 163-168), 261230-004851-688f04 (seeds 169-174), 261230-004853-5723e9 (seeds 175-180), 261230-004856-1a6719 (seeds 181-186), 261230-004858-f7315f (seeds 187-192), 261230-004900-22b0a1 (seeds 193-198), 261230-004902-92a85e (seeds 199-200).

R2 VM power loss, one seed a job, priority -1: 261230-004327-97d9a8 (seed 1), 261230-004330-08bf79 (seed 2), 261230-004332-895589 (seed 3), 261230-004334-dc216a (seed 4), 261230-004337-22f7b7 (seed 5), 261230-004339-1c76d1 (seed 6), 261230-004341-c15291 (seed 7), 261230-004343-0099e5 (seed 8), 261230-004346-15e91b (seed 9), 261230-004348-b610e0 (seed 10), 261230-004350-10d46d (seed 11), 261230-004353-e298e6 (seed 12), 261230-004355-9154fc (seed 13), 261230-004357-ca25bf (seed 14), 261230-004400-68fc8b (seed 15), 261230-004402-ca2df4 (seed 16), 261230-004404-762fe2 (seed 17), 261230-004407-32bd51 (seed 18), 261230-004409-d086cf (seed 19), 261230-004411-e94f66 (seed 20).

R9 fuzz, priority -1: 261230-005842-b90a99 (`fuzz_rpc_methods` part 1), 261230-005854-95f20b (`fuzz_index_pattern` part 1), 261230-005907-d748ce (`consensus_fuzz_rpc` part 1), 261230-005942-af0573 (`fuzz_rpc_methods` part 2), 261230-005944-c02d05 (`fuzz_rpc_methods` part 3), 261230-005946-5c8857 (`fuzz_rpc_methods` part 4), 261230-005948-1c6c10 (`fuzz_rpc_methods` part 5), 261230-005950-1f1da3 (`fuzz_index_pattern` part 2), 261230-005952-6a5ee1 (`fuzz_index_pattern` part 3), 261230-005954-3b53bc (`fuzz_index_pattern` part 4), 261230-005957-2b1cad (`fuzz_index_pattern` part 5), 261230-005959-fc4bd7 (`consensus_fuzz_rpc` part 2), 261230-010001-765643 (`consensus_fuzz_rpc` part 3).

The partition tier on 3 VMs (`gate.sh vm-faults --tier partition`, 5 seeds a job, 40 jobs) is held until
261230-003937-4b56d3 shows `GuestCluster` driving guests.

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

## Verdict

Pending: the rows above.
