# The release's cluster gate

The gate of `docs/design/cluster-release.md` section 7 (D117, D196), run once over the four landed cluster
features: `group-heal` (strata:04e523125802), `placement` (strata:e9f0fafde62e), `journal-replaces-wal`
(Xapiand:9c3ee442a) and `cluster` (Xapiand:04ccb164d). It builds nothing in the product: the gate's own runs
are `harness/cluster/gate*`. The gated commit is the quest branch's head, master plus the gate's harness and
this report.

The gate's verdict is its criteria's jobs at one code, as `campaign status cluster-gate` reads them: a criterion
is met when its jobs at that code passed and none failed, and a failure clears only by a code change or a
recorded `land --waive`. This report holds the targets, procedures and findings; its verdict is written once, at
the verdict run's code ("The verdict run"), as `campaign brief`'s Evidence table pasted. Until then the quest's
journal holds the probes' job ids, and each job's `summary.json` its numbers.

Scope (A11, D113 Q4): 3 to 5 local QEMU VMs through `tools/vm/cluster.sh`, never AWS; R8 against the
Xapian-era cluster; the 30- and 300-node rows after the release (D35).

## Rows

| Row | Target | Procedure |
|---|---|---|
| R1 Parity | Section 1's checklist, items 1 to 6 and the history check | `run.sh check` on 3 and 5 processes (the `cluster` check); `gate.sh vm-check 3` and `5` on VMs |
| R2 No acknowledged loss | Zero `quorum` writes lost; `quorum` writes and `linearizable` get-by-id linearizable, `prefix` get-by-id a consistent prefix (D4) | The gate sample (D247): seeds 1-20 of 60 s for `kill -9` and `SIGSTOP` on processes, seeds 1-5 of partitions on 3 VMs (`gate_faults.py`), two VM power-loss runs (`harness/power_loss_check.sh`). The full tiers (200 seeds each, 20 power-loss runs) are `--later` checks `release` requires |
| R3 No split brain | At most one leader per group per term; every node's digest per group, stored blobs included, equal after healing | The same runs' checker output: node logs' "leads its group in term" lines, and each node's `prefix` reads of every key after healing |
| R4 Simulation | 10^7 steps over 1,000 seeds, 3 and 5 voters, every fault class | Quest `cluster-gate-sim` |
| R5 Failover | Write unavailability after a leader kill, p99 over 100 kills, against the old 300 s stall plus a 10 to 30 s election | Quest `cluster-gate-rows` |
| R6 Migration | `cluster`'s migration run (its A6) under the load that broke `detent:consensus-fetch-macos`, on macOS | `cluster`'s A6 jobs, rerun under that load ("R6") |
| R7 The journal's cost | T11, T12 and Q14 (`journal-replaces-wal`'s measurements) | `exclusive` jobs on the macOS host ("R7") |
| R8 Against the Xapian-era cluster | Ingest (`ack=none`, `quorum` beside it), search and aggregation on the same 3 VMs, faster than v1.0.0-alpha.11 on every row | Quest `cluster-gate-rows` |
| R9 Every gate | CI's sanitizers green at the gated commit; one CPU-hour of fuzzing per new decoder (the RPC lane, the shard RPC, index patterns); fixtures; coverage | CI, and light jobs |
| R10 Scale statement | Per-group memory, descriptors, idle CPU at 10^4 groups per node; first-write latency; retained turn log; keepalives per second; the root's and a node's costs and index creations per second against index and shard counts | Quest `cluster-gate-rows` |
| A11 Scope | Q4 | D113: 3 to 5 local VMs, R8 against the Xapian-era cluster, scale rows after the release (D35) |
| A13 Stale journal | `strata-journal-behind` in the release; the stale-journal probe refuses with every file byte-equal | Pins checked; the probe at the gated commit (`gate.sh stalejournal`) |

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
that did not answer. Those completions were `info`, so they weaken the check but fail no seed.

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

**F10 (blob GET after relaunch).** A `prefix` GET of a stored blob answers 500 "journal file requires exclusive
ownership and a singly linked regular inode", an unhandled exception on stored data after a crash restart. Both
hits are GETs of `gate_blobs/b3` soon after a node's relaunch: kill9 seed 1 of 261231-182745-c52dbd (node1's
launch 5, 4.7 s after it) and seed 14 of 261231-182751-37fc5f (node2's launch 3, 4.1 s after). The check is
`validate_file` at Xapiand's completion pin (completion:c4d6fabd3 `include/completion/posix_support.h:101-107`),
run on every journal file open (`posix.h:478`). No other 5xx failed a seed in that round's 52; the harness fails
a seed on it, with no tolerance, until its cause is known (D247).

**Findings' quests.** F1: `linearizable-get-rejected`, landed (Xapiand:26725890b). F3: `stale-journal-refusal`,
after the release (D247: the refusal is right, its text is not). F4: `umask-state-dirs`, landed
(Xapiand:992c3a586). F5: strata `adopt-answers-waiters` (the cause: an install's `adopt` answers no quorum waiter
at or below its index), then `deposed-turn-held`; the SIGSTOP tier reruns at their landing. F6: a hunt row
pending the owner (default: after the release; the printed join command works). F7: `torn-founding`. F10:
`blob-get-after-relaunch`, release work, root cause first.

## The verdict run

One run at one code, after `blob-get-after-relaunch` (F10, the kill9 tier) and `deposed-turn-held` (F5, the
SIGSTOP tier) land. Each sample tier is one job whose exit is the tier's verdict, the `--later` checks' command
at 20 seeds instead of 200:

| Tier | Command | Job |
|---|---|---|
| `kill -9` | `gate.sh faults --tier kill9 --seeds 1-20 --budget 73 --bin $(gate.sh bin host)` | 75 minutes, after `gate.sh host` |
| `SIGSTOP` | the same with `--tier sigstop` | 75 minutes, after `gate.sh host` |
| Partitions | `gate.sh vm-faults --tier partition --seeds 1-5 --budget 22 --bin $(gate.sh bin linux)` | 30 minutes, after `gate.sh linux` |
| VM power loss | `power_loss_check.sh --bin $(gate.sh bin linux) --seed S` for S in 3 and 4, looping as `r2-powerloss` does | 30 minutes, after `gate.sh linux` |

An unrun seed exits 2, a failure. A tier job whose attempts quiet voided counts only when no attempt's log prints a
seed `FAIL`. A2's row cites the four jobs and `gate_selftest.py`; A3's the three fault tiers; A1, A6, A7, A9 and
A13 run at the same code.

A build is keyed by the tree of `BUILD_INPUTS` in `gate.sh`, which names the builders `gate.sh` and
`gate_linux.sh` beside the sources, and `gate.sh bin` exits non-zero with no path when git cannot read that tree
(selftest `buildkey`). Every job that builds or runs a gate-built binary declares those paths in `--inputs`, as
`gate.sh inputs` prints them, plus the harness files it runs, so the tool keeps a result exactly as long as its
binary's key holds.
