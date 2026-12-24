# Indexing restructure: measurements

> Status: CURRENT (2026-12-22). Phase 1 (S2): the one walk with the plan as its memo against the plan walk and the
> base, the two steps that made it cheaper, the step rows that led there, and the baseline allocation sites.
> indexing-throughput T1 (2026-12-22): master against X, the pool's lanes, the serial stage (the index's write turn),
> allocations per site, and the ranked steps.
> T2 and T3 (2026-12-23): one leadership check per turn; the RESTORE slice's encode in parallel chores in the turn.
> The profile at S7 (2026-12-23): S against X, CPU per phase, allocations per site against master, the ranked plan.
> indexing-throughput's final table (A6, 2026-12-24): after against before and X on macOS and Linux, and why Linux
> gains more.

## indexing-throughput: the final table (A6)

After is indexing-throughput's landing, Xapiand:e5864abe0; before is its first parent, Xapiand:1f7e68553; X is
v1.0.0-alpha.11. Speed-floor's load as in T1 (`harness/closing_floor.py run` at Xapiand:37f4fec42 over the closing
harness at Xapiand:ec4e6d937, `--processors 4 --shards 1`, 4 senders of 1,000-document RESTOREs, `--runs 0`: the load
only), C-logs' first 200,000 lines and C-wiki's first 50,000 articles. Five rounds per row, exclusive, the arms' order
alternated per round, an A/A beside each A/B. Medians over the five rounds; a ratio is of the medians. Drivers in
`.scratch/indexing-table/` (committed): `mac/ab.sh`, `mac/sx.sh` and `mac/capture.py`; `linux/job.sh`,
`linux/vm/measure.sh` and `linux/vm/row.py`; `table.py` prints every median and ratio below
(`table.py mac mac/rows`, `table.py linux linux/out 5`).

- **macOS:** T1's host (Intel Core i9-9980HK, 8 cores, 16 threads, 32 GiB, macOS 15), Release, AppleClang x86_64, both
  arms built by job 261224-073539-1a8a63 (slot xapiand-indexing-table-mac); X is speed-floor's build-X. One job per
  corpus and pair, both arms as the harness's S (same flags, two binaries): C-logs A/B 261224-073553-f1045b, A/A
  261224-073556-d63348, after against X 261224-073559-321659; C-wiki A/B 261224-073602-e09cd8, A/A
  261224-073605-571913, after against X 261224-073608-1a8651. CPU is the server's user plus system time, start to
  stop, per 1,000 documents; peak is its lifetime `phys_footprint`.
- **Linux:** document-gate's Ubuntu 24.04 qemu VM (D105: kernel 6.8.0-149, 4 vCPUs under HVF on the same host, 6 GiB,
  virtio disk on qcow2 with cache=none), the arms built in the guest by jobs 261224-055227-0cce1c (after) and
  261224-055234-b75961 (before); X is memory-floor-linux's ~/mf/build-X (Xapiand:cfc2a5b80, alpha.11's code). One
  job per corpus and round holds four arms: after, before, X and after again (the A/A), in that order in odd rounds and
  reversed in even ones. C-logs rounds 1 to 5: 261224-065734-115f23, 261224-065738-870e7f, 261224-065743-b4f718,
  261224-081443-c12fc5, 261224-081444-a09356; C-wiki: 261224-065736-a5f449, 261224-065741-1fab3c,
  261224-065746-dd275a, 261224-081443-ea2c8a, 261224-081444-c7c13f. Each server runs in its own cgroup v2: CPU is
  `cpu.stat` usage per document (user plus system), peak is `memory.peak`, which counts the index's page cache, so
  the process's own memory is the sampled anonymous maximum beside it.

### Documents a second

| Platform, corpus | after (5 rounds) | before | X | after/before | after/X | A/A (per-round range) |
|---|---|---|---|---|---|---|
| macOS, C-logs | 28,384 (27,692-28,889) | 12,746 (12,376-13,228) | 8,008 (7,752-8,026) | **2.23× faster** | **3.51× faster** | 0.993 (0.985-1.158) |
| macOS, C-wiki | 10,849 (10,524-10,996) | 6,762 (6,615-7,061) | 2,280 (2,189-2,410) | **1.60× faster** | **4.61× faster** | 0.985 (0.912-1.020) |
| Linux VM, C-logs | 18,827 (17,884-19,619) | 1,999 (1,927-2,016) | 3,242 (3,037-3,282) | **9.42× faster** | **5.81× faster** | 0.996 (0.907-1.098) |
| Linux VM, C-wiki | 8,082 (7,505-8,395) | 1,811 (1,747-1,841) | 1,503 (1,137-1,544) | **4.46× faster** | **5.38× faster** | 0.956 (0.800-1.117) |

macOS's after is the A/B job's; its after/X uses the after-against-X job's own after (28,100 on C-logs, 10,499 on
C-wiki). The per-round ratios hold the same verdicts: after/before 2.15-2.32× and 1.49-1.66× on macOS, 8.87-10.1× and
4.26-4.63× on Linux; after/X 3.46-3.63× and 4.40-4.80× on macOS, 5.45-6.46× and 5.18-6.60× on Linux. The quest's
bar, at least 2× X's documents a second on both corpora on both platforms, holds everywhere, by 75% at the least
(macOS C-logs). No arm loses anywhere.

### CPU, peak memory and index bytes

| Platform, corpus | CPU-s/1k after | before | X | peak after | before | X | bytes/doc after | before | X |
|---|---|---|---|---|---|---|---|---|---|
| macOS, C-logs | 0.106 | 0.139 | 0.244 | 137.2 MiB | 109.0 | 137.1 | 1,089 | 1,089 | 1,461 |
| macOS, C-wiki | 0.213 | 0.248 | 0.616 | 139.9 MiB | 121.5 | 136.0 | 4,694 | 3,819 | 7,510 |
| Linux VM, C-logs | 0.108 | 0.446 | 0.471 | 209.7 (445.4) MiB | 158.9 (395.4) | 212.9 (469.8) | 1,088 | 1,087 | 1,304 |
| Linux VM, C-wiki | 0.218 | 0.534 | 0.907 | 186.9 (418.9) MiB | 159.7 (369.8) | 310.9 (660.0) | 4,687 | 3,832 | 7,152 |

Linux's peak is the anonymous maximum, `memory.peak` (with the index's page cache) in parentheses. X's macOS
columns are from the after-against-X jobs. The A/As bound CPU to 1.001 and 0.991 (macOS) and 0.993 and 1.047
(Linux), peak to 1.025 and 1.020 (macOS) and 1.001 and 1.001 (Linux `memory.peak`).

- **CPU:** after uses 24% less CPU per document than before on macOS C-logs (14% on C-wiki), 76% and 59% less on
  Linux, and 57% to 77% less than X everywhere.
- **Peak memory, a loss against before:** 26% more on macOS C-logs (28.2 MiB) and 15% on C-wiki (18.4 MiB); on Linux
  32% (50.8 MiB anonymous) and 17% (27.2 MiB). The per-phase peaks place it in the load: macOS C-logs' load peak is
  137.1 against 106.1 MiB while its after-commit peak is 76.6 against 81.3 MiB (C-wiki 138.9 against 121.3, then 57.6
  against 61.1). That is S7's transient, bounded by the group log's pressure point (ruled in indexing-throughput,
  2026-12-23, "S7 memory"); this quest measures it and does not fix it. Against X the peak is level on macOS (1.009
  and 1.064) and on Linux C-logs (0.985 anonymous), and 40% lower on Linux C-wiki.
- **Index bytes, a loss on C-wiki against before:** 23% more bytes per document at the settle point on both
  platforms (4,694 against 3,819 on macOS, 4,687 against 3,832 on Linux); C-logs is level (1.000 and 1.001). After is
  37% (macOS) and 34% (Linux) smaller than X on C-wiki, 25% and 17% on C-logs. The contract keeps the entries' bytes
  identical (indexing-restructure's identity checks), so the difference is what the index holds when the harness
  stops waiting for disk to settle, which follows the merges' timing (T3's rows above). Unverified: whether it is
  segments not yet merged or the group log the checkpoint no longer truncates per RESTORE; a `du` of the index's
  segment files apart from its log at the settle point, in both arms, settles it.

### Why Linux gains more over before

The before arm, not the after arm, differs between the platforms: Linux's larger ratio is before's slowness in the
VM. After runs at 0.66 of its macOS rate on C-logs (18,827 against 28,384) and 0.74 on C-wiki (8,082 against 10,849);
before runs at 0.16 (1,999 against 12,746) and 0.27 (1,811 against 6,762); X sits between, at 0.40 and 0.66.

| Linux VM, per arm (medians, 5 rounds) | after | before | X |
|---|---|---|---|
| C-logs CPU-s per 1k docs, Linux / macOS | 0.108 / 0.106 | 0.446 / 0.139 | 0.471 / 0.244 |
| C-logs user + system CPU-s, Linux | 16.8 + 4.9 | 36.7 + 52.9 | 62.6 + 31.8 |
| C-logs send seconds, Linux / macOS | 10.6 / 7.0 | 100.0 / 15.7 | 61.7 / 25.0 |
| C-wiki CPU-s per 1k docs, Linux / macOS | 0.218 / 0.213 | 0.534 / 0.248 | 0.907 / 0.616 |
| C-wiki user + system CPU-s, Linux | 8.7 + 2.4 | 13.3 + 13.3 | 32.6 + 12.2 |
| C-wiki send seconds, Linux / macOS | 6.2 / 4.6 | 27.6 / 7.4 | 33.3 / 21.9 |

The user and system split is the cgroup's `cpu.stat` (Linux only; macOS's capture records their sum).

1. **After's work per document costs the same in the VM** as on macOS (0.108 against 0.106 CPU-s per 1,000 C-logs
   documents, 0.218 against 0.213 on C-wiki). Before's costs 3.2× its macOS CPU on C-logs and 2.2× on C-wiki.
2. **The excess is mostly kernel time.** Before's VM CPU is 59% system on C-logs and 50% on C-wiki, against after's
   23% and 22%. Before spends 48 more system seconds than after on C-logs and 10.9 more on C-wiki: about 240 and
   220 µs per document, the same on both corpora although a C-wiki article is four times a C-logs line's bytes, so
   the cost is per write or per request, not per byte. Page faults do not carry it (C-logs round 1: 65,825 before,
   79,031 after, `memory.stat`).
3. **It sits in the serial stage.** Before's C-logs load keeps 0.9 of the VM's 4 vCPUs busy on average (89.1 CPU-s
   over about 101 s) against after's 1.9, and its send phase takes 100 s against 15.7 s on macOS: about 0.5 s per
   1,000-document RESTORE through the index's write turn, against 53 ms for after.
4. **Per document, not per RESTORE (probe 261224-104437-a6a11b, dry run 261224-104434-d2fa66).** Before on the VM,
   C-logs 200,000, one job, RESTORE batches of 4,000, 1,000 and 4,000 documents (`linux/probe.sh`,
   `linux/vm/batch.sh`): 2,046, 1,952 and 1,992 docs/s, system CPU 50.3, 54.7 and 51.2 s. A quarter of the requests,
   and so a quarter of the per-RESTORE checkpoints S7 removed, gains 3% docs/s and 7% system time, so the
   checkpoint's sync is not what the VM amplifies: at most about 25 ms of system time per RESTORE, against the
   48 s the arm spends over after.
5. **Which step removed it: T2, by elimination, unverified directly.** Of the four steps that landed, T3 adds
   hand-offs (K encode chores per slice, per request), F1 removes allocations and S7 is per request (point 4); T2
   removed the one per-document cross-thread round trip (the per-write `leadership()` hop onto the group's loop, 25%
   of C-logs' wall on macOS in T1). A wake of a thread on another vCPU is an inter-processor interrupt, which under
   HVF exits the guest, and the guest counts the time as kernel time; that fits points 2 and 3, and X, which pays
   31.8 system seconds on C-logs, but these rows do not isolate it. The check that settles it: T2's probe (master at
   Xapiand:43e748df7 with `one_ready.patch`, T2's section) against itself without the switch on the VM, with the
   guest's context switches and IPIs per arm (`/proc/PID/status` switches, `/proc/interrupts` CAL) beside the docs/s.
6. **No pinning skews it; the VM is the platform.** The VM jobs ran under `quiet exclusive` on the macOS host with
   no `QUIET_VM` (the jobs' env is empty, and the hold pins VM threads only on a Linux host), so the vCPUs float on
   the host's 16 threads as macOS schedules them, the same for every arm in a job. What the VM does skew is the price
   of the mechanism: exits for IPIs and virtio flushes cost more than on bare metal. These are a VM's numbers; the
   same rows on a bare-metal Linux host are unmeasured (none is available), so how much of the 9.4× and 4.5× a
   bare-metal Linux keeps is unverified. After's equal CPU per document on both platforms suggests its own rates
   carry; before's do not.

### What the Linux C-wiki A/A allows

The Linux C-wiki A/A, after against itself in each job, spans 0.800 to 1.117 per round (ratio of medians 0.956);
C-logs' spans 0.907 to 1.098 (0.996). Most of it is the arm's place in the job, not the code: the after arm run last
in a job (A in odd rounds, S in even ones) is faster than the one run first, right after the VM boots, in every
round but C-wiki's third: medians 8,395 against 7,726 docs/s on C-wiki and 19,549 against 18,073 on C-logs, 8% both.
C-wiki's third round (261224-065746-dd275a) is also disturbed past its middle: X at 1,137 docs/s with 38.7 system
seconds against 12.2 in the other rounds, and the A/A arm at 6,002 with 6.7 against about 2.4; the cause is outside
the logs.

What that allows: on Linux C-wiki, a difference smaller than about 12% between two medians is not a result, and a
single round tells nothing under 20%. The claims here clear it many times over: after/before is 4.46× (4.26 to 4.63×
per round) and after/X 5.38× (5.18 to 6.60×); even after's slowest round against before's and X's fastest gives
4.08× and 4.86×. So C-wiki on Linux states as "about 4.5× faster than before and about 5.4× faster than X, each
good to roughly 12%", and the quest's 2× bar holds with any of that noise. Its CPU (A/A 1.047) and the memory and
index-bytes differences under 12% on this row are not claims; the 23% index-bytes rise clears it, the 17% peak rise
barely. Future rows on this VM should run an untimed warm-up arm after the boot, so no timed arm is the
first.

## indexing-throughput T1: master against X, the lanes, the ranked steps

Master at Xapiand:dcebf9f8f (`src/` equal to master after numeric-id-collision and memory-floor-linux), Release
(AppleClang, x86_64, LTO), against X (v1.0.0-alpha.11, speed-floor's build-X). Speed-floor's load:
`harness/closing_floor.py run` at Xapiand:37f4fec42 over the closing harness at Xapiand:ec4e6d937,
`--processors 4 --shards 1`, 4 senders of 1,000-document RESTORE batches, C-logs' first 200,000 lines and C-wiki's
first 50,000 articles. Host: Intel Core i9-9980HK (8 cores, 16 threads), 32 GiB, macOS 15. Scripts: the home's
`.scratch/xapiand/indexing-throughput/` (`sx.sh`, `capture.py` with the server's user plus system CPU at the stop,
`lanes.sh` and `lanes.patch`, `prof.sh`, `counts.sh`).

### Documents a second and CPU per document, S against X

Exclusive, 5 rounds per corpus, S first in odd rounds (jobs 261222-212159-b35464 C-logs, 261222-212200-9f2fc2 C-wiki).
CPU is the whole server's, start to stop (load, commit and settled merges), per 1,000 documents.

| Corpus | S docs/s (5 rounds) | X docs/s | S/X docs/s | S CPU-s/1k | X CPU-s/1k | S/X CPU |
|---|---|---|---|---|---|---|
| C-logs 200,000 | 12,730 (12,400-13,120) | 8,085 (7,984-8,182) | **1.575** | 0.142 | 0.242 | 0.588 |
| C-wiki 50,000 | 6,856 (6,637-6,898) | 2,421 (2,363-2,604) | **2.832** | 0.249 | 0.581 | 0.430 |

C-wiki meets the quest's 2x; C-logs misses it by 27% (2x is 16,170 docs/s). S's C-logs load spends 28 CPU-seconds
in about 16 s of wall: under 2 of the host's 16 threads are busy on average, so C-logs is not short of CPU but
waits on a serial stage. Footprint peaks in the same rows: S/X 0.755 (C-logs) and 0.889 (C-wiki).

### The pool's lanes: does forwarding open_for change concurrency?

From code (strata be39b21bc, workpool 406d2f37c): an index opens its segment builds' group with
`open_for(work_kind::flush)` (index_merge.hh:117), its own group beside the merges', the scan runs' and the
deletes'. `PoolExecutor` (src/database/pool.cc:742) does not override `open_for`, so the builds' group is a
merge-class group; it is still its own group, and `work_pool_executor(pool, 1)` caps every group at one running item.
Forwarding `open_for` changes the class (flush picks go ahead of queued merges unless a merge has aged 100 ms), not the
width: one build per index at a time either way. The class matters only when the background slots are full, at
threads minus the one reserved worker. The work pool has the hardware's thread count (manager.cc:531 passes 0;
16 here), not `--processors`.

The counted run (lanes.patch: every background item counted by its group's kind, with its wait from post to start,
its run time, and the most running at once; `XAPIAND_PROBE_OPEN_FOR=1` forwards `open_for`,
`XAPIAND_PROBE_WORK_THREADS` sets the pool's width): strict, one round per row, jobs 261222-212215-0ef2a2 (C-logs)
and 261222-212216-1be2b8 (C-wiki).

| Corpus | Workers x processors | open_for | docs/s | most running (all) | builds: items, run s, most at once, longest wait |
|---|---|---|---|---|---|
| C-logs | 16 x 4 | default | 12,556 | 2 | 58, 0.97, 1, 0.06 ms |
| C-logs | 16 x 4 | forwarded | 12,947 | 2 | 59, 0.95, 1, 0.04 ms |
| C-logs | 8 x 8 | default | 11,829 | 2 | 100, 1.03, 1, 2.4 ms |
| C-logs | 8 x 8 | forwarded | 13,269 | 2 | 52, 0.95, 1, 0.03 ms |
| C-logs | 4 x 4 | default | 12,547 | 2 | 52, 0.96, 1, 0.48 ms |
| C-logs | 4 x 4 | forwarded | 12,521 | 2 | 52, 0.97, 1, 0.03 ms |
| C-wiki | 16 x 4 | default | 6,657 | 2 | 23, 1.44, 1, 0.04 ms |
| C-wiki | 16 x 4 | forwarded | 6,946 | 2 | 20, 1.38, 1, 0.03 ms |
| C-wiki | 8 x 8 | default | 7,009 | 2 | 20, 1.35, 1, 0.02 ms |
| C-wiki | 8 x 8 | forwarded | 6,565 | 2 | 21, 1.47, 1, 0.02 ms |
| C-wiki | 4 x 4 | default | 6,771 | 2 | 22, 1.42, 1, 0.03 ms |
| C-wiki | 4 x 4 | forwarded | 6,762 | 2 | 22, 1.39, 1, 0.93 ms |

The answer: no, on 8 workers or on 4. The background never runs more than two items at once (one build and one
merge-class item) and never reaches its slot cap (`starts_at_cap` 0 in every row, the cap 3 at 4 workers), so there is
no queue for the class to reorder; the longest wait of any build is 2.4 ms. The docs/s differences are single rounds
in both directions (C-logs 8x8 +12%, C-wiki 8x8 -6%), inside the round-to-round spread of the exclusive rows. Segment
builds hold 0.95-1.0 worker-seconds per 200,000 C-logs documents (0.005 CPU-s/1k, 3% of S's CPU) and 1.4 per 50,000
C-wiki articles (0.028, 11%); merge-class items 2.2-3.7 s and 1.1-1.4 s. The fix is still right (builds are the
foreground's), but it buys nothing on this load; the Linux VM's 0.645 (memory-floor-linux) is not explained by it.

### Per-thread CPU and the stage split: the serial stage is the index's write turn

`prof.sh` (job 261222-220949-17372c, strict): two timed runs per corpus with each thread's CPU every 10 ms, then one
under `sample` at 1 ms, split by stage (`harness/closing_profile.py split`) and by the frames inside the turn
(`turn_split.py`, `wait_paths.py`, `fsync_paths.py` in the scratch directory). The timed runs: C-logs 11,884 and
11,922 docs/s on 1.63 and 1.69 cores; C-wiki 6,804 and 6,746 on 1.61 and 1.65. No thread is the cap: the busiest,
the journal's loop `JL`, runs 25% of the wall, the group's applier `JC02` 14% (C-logs) and 20% (C-wiki), each of the
16 workers at most 14% (one C-wiki worker 25%), the reactors 6%.

The serial stage is a lock passed between threads: the index's write turn. `Shard::restore_slice`
(src/database/shard.cc:1355) takes `endpoint().take_turn()` for each RESTORE slice and holds it through the slice's
prepare, on one worker at a time, and then through each command's proposal until its quorum and apply, on the journal's
threads. Requests wait for it (4 in flight, p50 305-325 ms for 1,000 C-logs documents, of which 140 ms is CPU). Its
parts, as shares of the sampled wall (12,355 ticks on C-logs at 10,393 docs/s, 5,269 on C-wiki at 5,296):

| Turn part (thread) | C-logs | C-wiki |
|---|---|---|
| prepare, busy (one worker): the log's encoding in `finalise_write` | 16.8% | 11.6% |
| prepare, busy: zstd of the stored record (in `finalise_write`) | 11.0% | 13.1% |
| prepare, busy: the rest (of it `leadership()`'s posts 4.6% and 2.7%) | 8.9% | 6.1% |
| prepare, blocked in `sync_wait` on the per-write `leadership()` hops | 20.4% | 13.3% |
| proposal: the journal's loop (`JL`, log append; also the hops' far side) | 9.0% | 6.6% |
| proposal: the log's `F_FULLFSYNC` (the completion queue's thread) | 4.6% | 4.0% |
| proposal: apply of the logged writes (`JC02`) | 13.9% | 17.4% |
| proposal: the commit's `F_FULLFSYNC` (`JC02`, `flush_device`) and the rest of the commit | 7.8% + 0.6% | 6.2% + 1.3% |
| sum | about 93% | about 80% |

The per-write hops: `ShardEndpoint::do_replace_term` and `write_document` each call `ensure_ready()`, which on a
cluster's index (not `LOCAL_CLUSTER`) awaits `leadership()` (shard_group.cc:1089): a `schedule_on` the group's loop
and back, two round trips per write, although `restore_slice` already ran `ensure_ready()` once in the same turn.
Schema::index and term generation run outside the turn, on all workers (in the turn: 0.5% and 0.2%). C-wiki's sum
is lower because its turn idles while the heavier per-document work outside it catches up; it meets 2x already.

The split's `sync` stage counts only `fcntl`/`fsync` leaves; `sample` names the `F_FULLFSYNC` leaf `__fcntl`, so
those samples (1,543 on C-logs) sit in the commit and "other" stages above, counted here by `fsync_paths.py`.

### Allocations per document by site at master

`counts.sh` (job 261222-220953-a132a6, light): count_interpose over one counted load per corpus, every allocation
by its first return address in the executable, the 60 top sites grouped by stage. The baseline below (465 per C-logs
document) is the indexing-restructure base; master is after S2 and msgpack-zone-decode.

| Stage (top-60 sites) | C-logs per doc | C-wiki per doc |
|---|---|---|
| all allocations | **292.6** | **484.9** |
| StrataDocument build (`intern`, postings, values, `field_of`, `Document::field`) | 59.7 | 133.0 |
| MsgPack tree (`_init_map` twice, the map's emplace) | 57.1 | 42.1 |
| string copies | 38.1 | 51.0 |
| write buffer append (`append_write`) | 27.0 | 10.9 |
| apply on `JC02` (`apply_entry`) | 22.1 | 17.5 |
| background merge (`inverted_plugin::merge`, positions reads) | 13.7 | 138.8 |
| per-document msgpack zone (`make_shared<zone>`, two sites) | 11.1 | 11.1 |
| other listed sites | 39.4 | 46.0 |

A3's 5x is 58.5 per C-logs document and 97 per C-wiki article. The request path's share outside the turn (the
StrataDocument build, the MsgPack tree, the zone, most string copies) is about 170 of C-logs' 293; merges are
C-wiki's largest site and are background work.

### Ranked steps

The ranking orders by what can move C-logs' docs/s, the corpus short of 2x: only work taken off the index's turn
does. Expected gains are the turn's shares above, as an upper bound on the docs/s ratio 1 / (1 - share).

1. **One leadership check per turn (T2).** `restore_slice` runs `ensure_ready()` once per turn; the prepare's
   per-write calls repeat it, two hops to the group's loop per write: 20.4% blocked plus 4.6% busy of C-logs' wall
   (13.3% plus 2.7% on C-wiki). Expected: up to 1.33x on C-logs (12,730 to about 16,900, past 2x's 16,170) and
   1.19x on C-wiki. Output unchanged by construction (no bytes move); files src/database/shard.cc and pool.h.
2. **The stored record finished outside the turn.** `finalise_write` decodes the stored object, writes the turn's
   version into it, re-packs it and compresses it with zstd: 27.8% of C-logs' wall, 24.7% of C-wiki's. The version
   is known only in the turn; a record prepared outside with the version the turn will assign (1 for a new key) and
   checked in the turn (redone there on a mismatch) keeps the bytes identical. Expected: up to 1.39x C-logs.
   Files src/database/shard.cc, handler.cc. This is also most of A4's "one encode".
3. **Release the turn before the quorum wait.** The proposal's share (36% of C-logs' wall, 35% of C-wiki's) holds
   the turn while the journal appends, syncs and applies; pipelining the next slice's prepare behind it is an
   ordering and durability change for a design check, as A5 is.
4. **A5's per-shard parallel write.** Each shard has its own turn; on `--shards 1` loads it buys nothing.
5. **Allocation churn (A3).** About 170 of C-logs' 293 allocations per document sit outside the turn, on the workers
   that are 86% idle: CPU per document (A6's row), not docs/s, on this load.
6. **Segment builds, merges, `open_for`.** Off the turn; measured above.

## indexing-throughput T2: one leadership check per turn

Code Xapiand:b0ed1f27c. Its exclusive A/B against the master merge never ran validly (the harness started the second
binary with `--solo`, which strata rejects: job 261222-231437-5529ec), so T2's rows are the strict probes: master at
Xapiand:43e748df7 with `one_ready.patch`, an environment switch that skips a RESTORE slice's per-write `leadership()`
after its `ensure_ready()`, as T2's `ready_in_turn_` does. Same load as T1, S only, 3 rounds per arm, order
alternated (jobs 261222-223718-0103b1 C-logs, 261222-223719-4ac0e0 C-wiki).

| Corpus | a check per write, docs/s (3 rounds) | one per turn, docs/s | ratio of medians |
|---|---|---|---|
| C-logs 200,000 | 12,723 (12,500-12,828) | 18,653 (18,557-19,090) | **1.466** |
| C-wiki 50,000 | 6,499 (6,271-6,821) | 8,168 (7,851-8,184) | **1.257** |

Both exceed T1's bounds (1.33x and 1.19x): the hops' far side, on the group's loop, also shortened the proposals.
The probe does not capture CPU. T2's code is T3's X arm below: 0.113 CPU-s per 1,000 C-logs documents and 0.222
per 1,000 C-wiki articles, against master's 0.142 and 0.249 in T1 (another job and day: 20% and 11% less, not an
A/B). A strict probe with no A/A beside it: the rounds' spread is the only noise bound.

## indexing-throughput T3: the slice's encode in parallel chores in the turn

T3 (code Xapiand:9bf6c55c5, measured at Xapiand:4cc0fdab7, `src/` the same) against T2 (Xapiand:d9c80c016). Both
arms run as the harness's S (same flags, two binaries; `RUN_AS_S` in `run.sh`). Exclusive, 5 rounds, order
alternated, A/A of T3 against itself beside each A/B (jobs 261223-023454-a5a81a and 261223-023455-fbf2d0 A/B,
261223-023456-885206 and 261223-023458-b93e92 A/A). CPU as in T1, per 1,000 documents.

| Corpus | T3 docs/s (5 rounds) | T2 docs/s | T3/T2 docs/s | A/A docs/s | T3 CPU-s/1k | T2 CPU-s/1k | T3/T2 CPU | A/A CPU |
|---|---|---|---|---|---|---|---|---|
| C-logs 200,000 | 21,780 (21,440-22,280) | 18,760 (18,280-19,060) | **1.161** | 1.004 | 0.117 | 0.113 | 1.035 | 1.014 |
| C-wiki 50,000 | 9,731 (9,241-9,803) | 8,325 (8,025-8,617) | **1.169** | 0.983 | 0.2245 | 0.2215 | 1.014 | 0.998 |

T3 gains 16% on C-logs and 17% on C-wiki, well outside the A/A's 0.4% and 1.7%; it falls short of the plan's
1.41x and 1.29x. CPU per document rises 3.5% on C-logs (its A/A: 1.4%) and 1.4% on C-wiki (within its
A/A's spread): the same encode on other workers plus K chore hand-offs per slice. Footprint peaks: S/X 0.986 and
1.031 (A/A 1.058 and 0.955: noise). Index bytes at the stop follow the merges' timing in both arms and share a range
(C-logs 217.7 to 234.5 MB, C-wiki 191.0 to 219.4 MB); the entries' bytes are pinned by the turn test instead.

Against speed-floor's X in T1 (another job): C-logs about 21,780 / 8,085 = 2.69x, C-wiki 9,731 / 2,421 = 4.02x.
What the turn still holds after T3 is unmeasured: the next profile names it before a T4.

### What the turn holds after T3 (C-logs)

`prof.sh` at Xapiand:1be5ac975 (T3 with master merged), strict, T1's method (job 261223-033350-0782d5): the timed
runs 20,685 and 21,365 docs/s on 2.34 and 2.46 cores, request p50 181 and 178 ms with 4 in flight. Shares of the
sampled wall (7,006 ticks), set beside T1's rows; the encode is busy on K = 4 workers at once, so its wall is about
a quarter of its busy samples (a lower bound: uneven runs wait for the slowest).

| Turn part (thread) | T3 | T1 |
|---|---|---|
| ordering pass, busy (one worker) | about 3.5% | (in prepare's 8.9%) |
| encode, busy on 4 workers: `finalise_write` 22.0%, zstd within it 10.3%, `command_write` 5.0% | 33.6% busy, about 8.4% wall | 27.8% + 4.8% |
| per-write `leadership()` hops | 0 | 25.0% |
| proposal: the journal's loop (`JL`) | 3.5% | 9.0% |
| proposal: the log's `F_FULLFSYNC` (completion queue) | 5.2% | 4.6% |
| apply to the write buffer (`JC02`) | 22.1% | 13.9% |
| commit: `F_FULLFSYNC` in `sync_and_commit` (`JC02`), one per request | 14.0% | 7.8% |
| sum (encode at its wall) | about 57% | about 93% |

The turn no longer fills the wall: with 4 senders the load is bound by each request's latency (4 x 1,000 / 0.181 s
is 22,100 docs/s), its work before the turn (Schema::index, term generation: 25% of busy samples, on all workers)
plus its wait for the turn plus the turn. A shorter turn buys less than 1 / (1 - share) on this load. Off the turn,
workers wait 262 samples on `UUIDGenerator`'s mutex (`cuuid_v6::generate`, one UUID per C-logs document) and 185 on
`Node::get_node`'s.

Ranked next steps, C-logs (upper bounds 1 / (1 - share), lower on this latency-bound load):

1. **Apply after the turn** (22.1%, up to 1.28x): release the turn once an entry is durable and apply behind the next
   slice's prepare. Changes when a write is visible and the turn's ordering: a design check first.
2. **The commit's `F_FULLFSYNC`** (14.0%, up to 1.16x): one per request; sharing it across requests' commits changes
   durability per acknowledgement: a design check first.
3. **Option 2, the encode before the turn** (about 8.4% of wall, up to 1.09x; more where the 4 runs are uneven): a
   speculative encode with `_version` 1 (both corpora mint their ids outside the turn), checked in the turn and
   redone there on a miss. Same log bytes, entry order and durability.
4. **A3's allocations and the two mutexes off the turn**: CPU per document and request latency, so docs/s through the
   latency bound above.

## indexing-throughput T4: the record finalised before the turn (measured, reverted)

T4 (code Xapiand:ae14bbd6d) finalised, in K chores before `restore_slice` took the turn, the record of each write
placement found no document for at a predicted version 1; the turn kept it when prepare decided version 1 and
finalised the rest as T3 does. Against T3 with master merged (Xapiand:55f81c9ad), both arms as the harness's S,
exclusive, 5 rounds, order alternated, A/A of T4 against itself beside each A/B (jobs 261223-041623-a6dd25 and
261223-041624-041a4a A/B, 261223-041625-e9f66a and 261223-041626-652549 A/A). CPU per 1,000 documents as in T1.

| Corpus | T4 docs/s (5 rounds) | T3 docs/s | T4/T3 docs/s | A/A docs/s | T4/T3 CPU-s/1k | A/A CPU | T4/T3 peak | A/A peak |
|---|---|---|---|---|---|---|---|---|
| C-logs 200,000 | 21,982 (21,771-22,564) | 21,844 (21,147-22,201) | 1.006 | 1.020 | 1.005 (0.1191 / 0.1186) | 0.969 | 0.989 | 0.962 |
| C-wiki 50,000 | 10,201 (10,082-10,388) | 9,893 (9,791-10,017) | 1.031 | 1.010 | **1.078** (0.2378 / 0.2207) | 0.997 | 1.023 | 0.972 |

A loser: C-logs gains nothing outside its A/A's 2.0%, and C-wiki's 3.1% costs 7.8% more CPU per document and
2.3% more peak memory. The load is bound by request latency (T3's profile above), so a shorter turn buys little,
while every encode redone on a miss is extra CPU; per-index CPU decides on the many-indexes workload. T4's code is
reverted on the branch (its `entries` input of a new key written twice in one RESTORE stays: it tests T3).

The profile at T4 (`prof.sh`, strict, job 261223-041641-01c0ff; timed runs 21,877 and 22,569 C-logs docs/s on 2.58
and 2.64 cores) has 5.8% more busy samples than T3's (18,335 against 17,328): `finalise_write` in the turn falls
from 1,543 to 556, and the speculation shows as "other" (1,050 to 2,887). Off the turn, the two mutexes T3 named
still show on C-logs and not on C-wiki, which brings its own ids:

| C-logs samples under | T3 busy | T3 waiting | T4 busy | T4 waiting |
|---|---|---|---|---|
| `UUIDGenerator::operator()` (`cuuid_v6::generate`) | 62 (0.36%) | 273 | 76 (0.41%) | 203 |
| `Node::get_node` | 34 (0.20%) | 188 | 26 (0.14%) | 69 |

Shares are of all busy samples. With about 3.6 requests in flight over 6,238 sampled ticks, their busy and waiting
samples together are about 1.2% and 0.4% of the requests' time: taking both off the path bounds at about 1.016x
C-logs docs/s and 0.5% of its CPU, below the A/A's noise.

## indexing-throughput S7: a RESTORE ends without its checkpoint

S7 (code Xapiand:aa02789cc, design in docs/design/indexing-pipeline.md, "S7") against T3 with master merged
(Xapiand:55f81c9ad), both arms as the harness's S, exclusive, 5 rounds, order alternated, A/A of S7 against itself
beside each A/B. C-logs A/B 261223-074624-eb3a74 (the valid rerun of 261223-063814-70228d, which the laptop's CPU
limit stopped, exit 124), C-wiki 261223-063815-1fc3d0; A/A 261223-063817-f00e56 and 261223-063818-13f9d1. Peak is
the server's sampled `phys_footprint` (100 Hz).

| Corpus | S7 docs/s (5 rounds) | T3 docs/s | S7/T3 docs/s | A/A docs/s | S7/T3 CPU-s/1k | A/A CPU | S7/T3 peak | A/A peak |
|---|---|---|---|---|---|---|---|---|
| C-logs 200,000 | 26,910 (25,300-27,990) | 21,910 (21,730-22,250) | **1.228** | 1.013 | 0.965 (0.1123 / 0.1163) | 0.986 | **1.335** (145.2 / 108.8 MiB) | 0.968 |
| C-wiki 50,000 | 10,760 (10,300-10,950) | 9,897 (9,340-9,952) | **1.087** | 1.007 | 0.994 (0.2183 / 0.2197) | 1.000 | **1.114** (134.3 / 120.6 MiB) | 1.006 |

The throughput win clears both A/As: 22.8% more documents a second on C-logs, 8.7% on C-wiki, at 3.5% and 0.6%
less CPU per document. So does a peak rise: 33.5% (36.4 MiB) and 11.4% (13.7 MiB).

### What the peak holds, and its bound

The peak is a transient. In every round of both arms the footprint jumps from 10 to about 90 MiB in the load's
first 30 ms (four clients' first 1,000-document requests decoded and encoded at once), and the peak comes 0.30 to
0.35 s after the load starts (S7 at 1.96-2.25 s, T3 at 1.83-3.01 s). T3 checkpoints at the end of every request
(every 1,000 documents) and stays near 100-110 MiB. S7 climbs until the first pressure checkpoint cuts, then drops
38 MiB within 70 ms (C-logs r2: 145 to 107 MiB at 2.02-2.11 s). After that it sawtooths every 0.3 s at lower
crests (119, 101, 96 MiB) and settles near 80 MiB, below T3's 95-100 MiB at 3-4 s. T3 builds a segment per request,
S7 one per cut; why the settled levels differ is not profiled.

The heap at the high-water mark (job 261223-091833-aef7cf: C-logs 200,000 under full `MallocStackLogging`,
`malloc_history -highWaterMark`, bucketed by stack with harness/hwm_buckets.py) differs between the arms in two
buckets only:

| Live at the high-water mark, MiB | S7 | T3 | S7 - T3 |
|---|---|---|---|
| Write buffer (`group::write` into the index: prospect `tuple_buffer` chunks) | 11.7 | 2.0 | +9.7 |
| Consensus log (`Core::take_staged`, `persist`: entries retained until a checkpoint cuts) | 5.2 | 1.8 | +3.4 |
| Merges (strata background) | 37.8 | 34.8 | +3.0 |
| Encode (`Schema::index`, terms), request bodies, group apply, turn log, threads, other | 91.5 | 91.8 | -0.3 |
| Total | 146.2 | 130.4 | +15.8 |

Full stack logging slows the server 40-80 times (655 and 329 docs/s), so these absolute numbers come from another
regime than the A/B's. The composition is the finding: the extra memory is the index's write buffer and the
group log's entries that wait for the next checkpoint. The turn's batches, the request bodies and the allocator
are the same in both arms.

What bounds them: the group log's pressure checkpoint (src/database/shard_group.cc `propose_entry`,
`ShardGroup::pressed`; docs/mechanisms/journal-durability.md, "The log's bound"). Every in-turn proposal, PUT or
RESTORE alike, checkpoints before its turn passes on once the shard's retained log reaches half its bound:
`LOG_BYTES / 2` = 8 MiB placed, or 32,768 entries. Nothing else cuts within a run. Xapiand configures no strata
indexing budget (src/engine/strata/shard.cc `index_options`: no `budget`, so `buffer_share` is unlimited), and the
autocommit debounces for 1 s (3 s busy) and is forced only at 8-10 s. So per shard being written:

- The retained log holds at most 8 MiB plus one turn's proposals.
- The write buffer holds those entries' documents: 2.2 bytes of buffer per log byte at the high-water mark
  (11.7 / 5.2), about 18 MiB at the cut.
- The cut's segment build (strata's flush working set, 26% of the buffer) overlaps the next turn.

That makes about 30 MiB per actively written shard, which matches the 38 MiB drop at the first cut. It scales with
the number of shards written at once, not with a RESTORE's size: a RESTORE of any length is cut every 8 MiB of log,
as a stream of PUTs already is. T3's per-request checkpoint bounded a RESTORE more tightly, by its request size.
Under S7 a RESTORE meets the bound a PUT stream has always had.

### The bound's probe: the log's pressure point at a quarter (measured, not landed)

To check that the pressure point causes the peak and to measure the trade's slope, a probe commit
(Xapiand:68add0d80, branch probe/indexing-throughput/log-quarter, never landed) opens the groups with
`LOG_BYTES / 4`, so the pressure checkpoint cuts at 2 MiB placed instead of 8 MiB. Same method as above, against T3:
A/B 261223-095114-9415e7 (C-logs) and 261223-095117-446ce8 (C-wiki), A/A of the probe 261223-095120-0b9b07 and
261223-095122-0ff9d0.

| Corpus | probe docs/s | T3 docs/s | probe/T3 docs/s | A/A docs/s | probe/T3 CPU-s/1k | A/A CPU | probe/T3 peak | A/A peak |
|---|---|---|---|---|---|---|---|---|
| C-logs 200,000 | 21,690 (21,370-21,980) | 21,970 (21,650-22,220) | 0.987 | 0.996 | 1.030 (0.1197 / 0.1162) | 1.008 | 1.114 (123.5 / 110.9 MiB) | 0.965 |
| C-wiki 50,000 | 8,809 (8,683-8,863) | 9,711 (9,566-9,849) | **0.907** | 0.972 | **1.091** (0.2435 / 0.2233) | 1.006 | 0.912 (108.0 / 118.4 MiB) | 0.967 |

The peak follows the pressure point. C-logs' extra over T3 falls from 36.4 to 12.6 MiB, and C-wiki's peak drops
below T3's. The throughput follows it too: at 2 MiB the checkpoints come about as often as T3's per-request ones
on C-logs (0.987x, inside its A/A) and more often on C-wiki, whose documents are larger (1.1 KB of JSON each, against C-logs' 135 B)
(0.907x docs/s at 9.1% more CPU per document). Any pressure point tight enough to bring the peak within T3's A/A
also brings back T3's checkpoint rate, and with it T3's throughput. Each checkpoint costs two device flushes
(`sync_and_commit`). So the trade stands as measured at the 8 MiB bound: 1.228x and 1.087x docs/s for a 33.5%
and 11.4% higher transient peak, about 30 MiB per written shard. Releasing the write buffer without a checkpoint
(a strata indexing budget whose flush builds a segment and skips the device flush) would remove the write buffer's
share of the extra (9.7 of 15.8 MiB at the high-water mark) without the flushes' cost. That is a separate design: it sets the node-wide budget the
many-indexes workload needs, and it is not built here.

## indexing-throughput: the profile at S7 and the ranked plan

S7 with master merged (Xapiand:ef3d3113e), Release, T1's host and harness (speed-floor's load, `--processors 4
--shards 1`, 4 senders of 1,000-document RESTOREs). Scripts as T1's, out the home's
`.scratch/xapiand/indexing-throughput/` (`counts-s7`, `counts-master`, `prof-s7`, `sx-s7`); the grouping and the
call-tree splits by `.scratch/indexing-throughput/harness/site_groups.py`, `site_callers.py`, `under.py`, `above.py`.

### Documents a second against X

Exclusive, 5 rounds, S first in odd rounds (jobs 261223-114712-384506 C-logs, 261223-114714-7ed86f C-wiki):

| Corpus | S docs/s (median, 5 rounds) | X docs/s | S/X docs/s | S CPU-s/1k | X CPU-s/1k | S/X CPU | S/X peak |
|---|---|---|---|---|---|---|---|
| C-logs 200,000 | 27,370 (26,860-27,740) | 7,945 (7,843-7,981) | **3.445** | 0.1105 | 0.2452 | 0.451 | 1.003 |
| C-wiki 50,000 | 10,540 (10,180-10,860) | 2,477 (2,406-2,521) | **4.256** | 0.2209 | 0.5913 | 0.374 | 1.043 |

The outcome's 2x holds on both corpora on macOS, by 72% and 113%. What is left is Linux (A6's final table), A3's
allocations and A5.

### CPU per phase

`prof.sh`, strict (job 261223-114711-7a865f): timed runs C-logs 27,478 and 26,838 docs/s on 3.0 and 2.9 cores, request
p50 108 and 118 ms with 3.9 in flight; C-wiki 9,946 and 9,818 on 2.2 cores, p50 384 and 407 ms. Shares of busy samples
under `sample` (17,285 C-logs, 8,429 C-wiki):

| Phase | C-logs | C-wiki |
|---|---|---|
| Schema::index: field mapping and the data object | 19.1% | 4.0% |
| Schema::index: term generation | 14.4% | 18.9% |
| strata apply to the write buffer (`JC02`, in the turn) | 11.4% | 12.7% |
| other DocIndexer | 10.0% | 3.4% |
| `finalise_write` without zstd (in the turn's encode chores) | 8.8% | 7.2% |
| freeing request objects (MsgPack trees, batches) | 6.7% | 3.1% |
| HTTP and reactors | 6.0% | 9.3% |
| zstd of the stored record | 5.1% | 7.0% |
| background merge, segment builds (off the turn) | 7.9% | 21.0% |
| commit's segment build (`JC02`) | 2.5% | 3.2% |
| device flushes | 0.1% | 0.3% |

S7 took the commit's `F_FULLFSYNC` off (T3's 14.0% of wall). No thread is the cap: `JC02` is the busiest at 49% of the
wall on C-logs (apply 40%), the workers at 13-22%. The load is bound by request latency: a request's CPU (109 ms per
1,000 C-logs documents) is 78% of its mean latency (3.86 x 1,000 / 27,478 s = 140 ms), so CPU taken off a request's
path shortens its latency almost one for one, and docs/s gains up to 1 / (1 - share).

Across phases, MsgPack's map index is the largest single cost on C-logs: `MsgPack::_init_map` holds 1,871 samples
(10.8%) and the maps' teardown 1,383 (8.0%; the two overlap where a tree is freed inside an index build). C-wiki: 347
and 301 (7.7% together). `_init_map` makes two `make_shared<Body>` and one hash node per key of a map the first time it
is searched: `document_id_of` (443 samples), the object build's `_put` and `emplace` (496, 277), `finalise_write` (264).

### Allocations per document by site

`counts.sh`, light, count_interpose (every allocation, by its first return address in the executable): S7 job
261223-114651-4bf78f, master at the merge-base (Xapiand:fda5726eb, A3's baseline) job 261223-114700-822810.

| Stage (top-60 sites) | master C-logs | S7 C-logs | master C-wiki | S7 C-wiki |
|---|---|---|---|---|
| all allocations | **295.2** | **278.3** | **455.3** | **418.4** |
| MsgPack tree (two `Body` and a hash node per indexed key) | 63.1 | 64.0 | 49.1 | 49.1 |
| StrataDocument build (`intern`, `field_of`, values, postings, `positions_into`) | 58.7 | 59.7 | 133.0 | 134.0 |
| string copies | 34.1 | 34.2 | 44.5 | 44.5 |
| write buffer append (`append_write`'s term strings) | 27.0 | 28.0 | 10.9 | 11.9 |
| apply on `JC02` (`apply_entry`) | 24.1 | 20.1 | 19.5 | 16.5 |
| background merges | 14.2 | 8.1 | 79.3 | 61.0 |
| Data record, msgpack zone | 23.1 | 23.1 | 22.1 | 23.1 |
| other listed, unlisted | 51.0 | 41.2 | 96.8 | 78.3 |

A3's 5x is 59.0 per C-logs document and 91.1 per C-wiki article. S7 is 1.06x and 1.09x below master, all of it
fewer checkpoints (merges and apply). The top sites, with who owns them:

1. `positions_into` from `append_write` (src/engine/strata/shard.cc `fill`): a `std::vector` of positions per term
   of every write, 82.8 per C-wiki article, 6.6 per C-logs document; and `append_write`'s term strings beside it
   (23.0 and 7.9). Both are fields of strata's transaction op (`prospect::inverted_plugin::field_part`), so the fix
   is a strata API (an op that views the document's term bytes and positions): its own quest in strata.
2. MsgPack's map index (Kronuz/msgpack `MsgPack::_init_map`): 19.0 keys per C-logs document indexed, three
   allocations each (57.0); 14.0 and 42.1 on C-wiki. A Kronuz/msgpack change (a map's index and its key and
   value bodies in one allocation, or no index for small maps): its own quest in that repository.
3. StrataDocument's build (src/engine/strata/document.cc: `intern`, `field_of`, `add_value`, `add_posting`,
   engine::Document::field): 53 per C-logs document and 51 per C-wiki article besides positions; Xapiand, outside
   the quest's file set.
4. `finalise_write`'s second decode of the stored object (src/database/shard.cc): 7 keys indexed again (21), its
   zone, serialize and record (about 7 more); in the set: F1 below.

### Ranked steps

Expected gains are upper bounds from the shares above: CPU per document by the samples removed, docs/s by
1 / (1 - share) on this latency-bound load, allocations by the counted sites.

| Step | Owner | allocations per doc, C-logs / C-wiki | CPU, C-logs / C-wiki | docs/s bound, C-logs / C-wiki |
|---|---|---|---|---|
| MsgPack map index without per-key bodies | Kronuz/msgpack quest | -57 / -42 | up to -15% / -7.7% | 1.18x / 1.08x |
| strata op viewing terms and positions | strata quest, then src/engine/strata | -30 / -91 | -4.2% / -4.6% (JC02's allocation and free samples in apply) | 1.04x / 1.05x |
| StrataDocument arena | src/engine/strata (outside the set) | -53 / -51 | not split out | - |
| F1: the version patched into the packed record | this quest, src/database/shard.cc | -28 / -22 | -4.1% / -2.4% | 1.043x / 1.025x |
| T5: per-thread UUID state, the local node read once | Kronuz/cuuid (the mutex is `UUIDGenerator`'s) and src/node.h | 0 / 0 | -0.7% / 0 | 1.031x / 1.0x (wait 1.9% + 0.8% of busy) |

T5 grew since T4 (its waits were 1.6% of request time, now 3.0%: more requests a second meet the same two mutexes)
but stays the smallest, and neither half is in the set. F1's 21 tree allocations are also the MsgPack row's, so the
rows together remove about 147 per C-logs document and 191 per C-wiki article, leaving about 131 and 227: 2.2x and
2.0x below master, short of A3's 5x. The rest is string copies (34,
44), the per-document msgpack zone and the record (23), and the request's other sites; A3 needs every row above
plus those.

F1 is the top step this quest can take inside its files, and the only one that is: one mechanism, 230 lines with
its test.

## indexing-throughput F1: the version patched into the packed record

F1 (code Xapiand:d5c831e67) against S7 with master merged (Xapiand:ef3d3113e), both arms as the harness's S,
exclusive, 5 rounds, order alternated, A/A of F1 against itself beside each A/B. C-logs A/B 261223-124243-3df372,
C-wiki 261223-124244-a7edd9; A/A 261223-124246-194913 and 261223-124247-02325a. Allocations counted by job
261223-124242-6f6203 (light, the same count as the S7 profile's 261223-114651-4bf78f).

| Corpus | F1 docs/s (5 rounds) | S7 docs/s | F1/S7 docs/s | A/A docs/s | F1/S7 CPU-s/1k | A/A CPU | F1/S7 peak | A/A peak |
|---|---|---|---|---|---|---|---|---|
| C-logs 200,000 | 27,790 (27,470-29,240) | 27,600 (26,330-27,800) | 1.007 | 1.005 | **0.978** (0.1079 / 0.1103) | 0.999 | 0.984 (139.2 / 141.4 MiB) | 0.983 |
| C-wiki 50,000 | 10,170 (10,030-10,290) | 10,230 (9,823-10,480) | 0.994 | 0.998 | 0.993 (0.2271 / 0.2287) | 0.999 | 1.027 (141.4 / 137.7 MiB) | 0.952 |

| Corpus | allocations per document, S7 | F1 | F1/S7 |
|---|---|---|---|
| C-logs | 278.3 | 250.7 | 0.901 (-27.6) |
| C-wiki | 418.4 | 396.6 | 0.948 (-21.8) |

F1 removes the allocations the ranking named (-28 / -22 counted, as expected) and 2.2% of the CPU per C-logs
document, past its A/A's 0.1%; C-wiki's 0.7% is near its A/A. Documents a second do not move on either corpus: the
load is bound by request latency, so the CPU comes back as CPU per document (the many-indexes measure), not as
throughput. Peak memory is within the A/As' spread (0.952 to 0.983) on C-logs and 2.7% above S7 on C-wiki, where its
A/A spread is 4.8%.

## Phase 1, S2: the one walk, the plan as its memo

The architecture ruling (reviews/indexing-restructure-architecture.md) keeps today's walk as the only walk and folds
the plan into it as a per-field memo (Xapiand:ce3e13430); the plan walk of the step rows below (Xapiand:7943cc6da) is
deleted. The same bench as the step rows: 5 rounds, strict holds, macOS arm64, arms r8 (261216-193024-64d5d5, each
built with the head harness). CPU-seconds per 1,000 documents, medians; both arms index the same documents with 0
errors and take 199,999 of C-logs' and 49,999 of C-wiki's documents whole.

| Comparison | Job | logs prepare | logs Schema::index | wiki prepare | wiki Schema::index |
|---|---|---|---|---|---|
| A/A: plan walk against itself | 261216-193037-b8a841 | 1.008 | 1.001 | 1.002 | 1.002 |
| fold (B) against the plan walk (A) | 261216-193036-dc3895 | 1.336 | **1.559** | 1.139 | **1.192** |
| fold (B) against the base (A) | 261216-193039-e40fad | 0.650 | **0.536** | 0.862 | **0.800** |

Medians, `Schema::index`: base 0.02907 / 0.03930, plan walk 0.01023 / 0.02653, fold 0.01595 / 0.03144 (C-logs /
C-wiki). The A/As inside each run: 0.967 and 1.028 for the decision A/B, 0.999 and 0.954 for the base A/B; the
A/A run's halves 1.037 and 1.120 (one slow A round on C-wiki).

The architecture review bounded the fold at no worse than 0.47 of the base on C-logs and 0.82 on C-wiki. It reads
0.536 and 0.800: C-wiki is inside its bound, C-logs is 14% above it and above A2's half (0.5). Against the plan walk
the fold costs 56% more `Schema::index` CPU on C-logs and 19% more on C-wiki; the prepare 34% and 14%. The bound
counted only the stored object packed once (1c) and the decision on raw keys (1b); the fold also keeps every root
cost the plan walk skipped per document: `default_spc`'s copy, the root's feed and `dispatch_process_properties`,
the `Fields` list of name strings, the id and version holders, and the stored object's tree of inserts.
The profile of the fold (261216-215427-afe0b3, .scratch/xapiand/indexing-restructure/profile-r8/, inclusive samples
in 20 s) names the split. C-logs: `Schema::index` 7,793; `index_new_object` 6,123, of which `index_item` (terms and
values, as in the plan walk) 3,534. The rest of the field step is the stored object's tree: `MsgPack::insert` 1,023,
`MsgPack::_init_map` 1,263 and `Schema::stored_value` 640, which returns a copy of every value whose stored form
is the value itself (the plan walk packed it in place). Outside the fields, 1,664 samples (21%) are the root's
work per document, `dispatch_process_concrete_properties` 342 of them. C-wiki: `Schema::index` 8,563, `index_item`
6,908 (`GenerateTerms::text` 6,204): the field and root work is a small part there, which is why its gap is smaller.
So C-logs' gap is the stored tree (about a third of `Schema::index`) and the root (about a fifth), the costs the
plan walk skipped whole-document; none of it is in the shared emitters.

## Phase 1, S2: the one walk made cheaper

The lead's ruling on the fold's gap: make the one walk cheaper on C-logs, not two walks. Targets from profile
afe0b3: the stored tree and the root's work per document. Same bench, 5 rounds, strict holds, arms r9
(261216-230521-0eb9e3 for fold, e1, e2; base from 261217-001649-d3b917), all built with the head harness.

| Step | Commit | Job | logs prepare | logs Schema::index | wiki prepare | wiki Schema::index |
|---|---|---|---|---|---|---|
| e1: the stored form built in place (vs fold) | Xapiand:3ec543447 | 261216-233610-b9db8f | 0.908 | **0.851** | 0.969 | 0.945 |
| e2: the root from the plan's fed specification (vs e1) | Xapiand:5d6b0355d | 261216-233612-2129f6 | 0.952 | **0.925** | 0.946 | 0.931 |
| A/A: e2 against itself | - | 261216-233614-2a57ac | 0.981 | 0.982 | 1.002 | 1.002 |
| e2 against the base | Xapiand:5d6b0355d | 261217-003416-28ee0c | 0.580 | **0.439** | 0.805 | **0.719** |
| e2 against the base, first run (A/A 1.146 / 0.990: noisy) | Xapiand:5d6b0355d | 261217-001649-4bade9 | 0.624 | 0.476 | 0.779 | 0.695 |

Against the base, e2 reads 0.439 on C-logs (A/A 1.031) and 0.719 on C-wiki (A/A 1.094): inside the review's
bounds (0.47 and 0.82) and A2's half on C-logs. The first base run read 0.476 with its A runs' halves 15% apart, so
it was run again; the step rows chain to 0.536 x 0.851 x 0.925 = 0.422. Medians, `Schema::index`: base 0.02934 /
0.03966, e2 0.01288 / 0.02852. Against the deleted plan walk (r8's median 0.01023 on C-logs, another arms set) the
one walk still costs about 26% more on C-logs; the experiments stopped at the bound, with the stored tree's growth
and the uuid normalization the next costs named below.

e1: `stored_value` returned a `MsgPack` copy of every stored value (a body, a zone and its chunk), and the memo
inserted an undefined entry and assigned the copy over it. `stored_form` names only the forms that differ (a uuid
string normalized, a date's ISO 8601 text), and the memo emplaces the value or that string into the stored object.
C-logs' `Schema::index` falls 15% (A/A 1.018), C-wiki's 5.5% (A/A 1.016); kept. e2: the plan keeps the root's
specification as the feed leaves it, so a document on an unwritten schema copies it instead of copying
`default_spc` and feeding the root's properties again, and an absent `_version` points at one shared nil. C-logs
falls 7.5% more (A/A 1.013), C-wiki 6.9% (A/A 0.954); kept.

Profile of e2 (261216-233616-172a78, .scratch/xapiand/indexing-restructure/profile-r9/,
20 s): C-logs `Schema::index` 7,107 samples, `index_item` 3,932 (55%). The stored tree is still the largest cost
outside the emitters: the memo's emplaces 1,216 (17%), nearly all `MsgPack::_init_map`'s two bodies and hash node
per entry and the map's growth (4, 6, 9, 13 entries: three reallocations, each re-finding every key);
`stored_form` 319, of which `normalize_uuid` 253. The root: `dispatch_process_concrete_properties` 377, two hash
lookups per document key (MsgPack's iterator reads the key and the value each through `at(key)`, msgpack.h:552-582),
a library cost.

## Phase 1, S2: CPU per document, step by step

The identity harness's bench (tests/test_indexing_restructure_bench.sh): one thread runs a RESTORE's prepare of
every document of C-logs (200,000) and C-wiki (50,000) on the corpora's explicit schemas, A and B binaries
alternating, 3 rounds, the second (warm) pass of each kept; medians. CPU-seconds per 1,000 documents of the whole
prepare and of `Schema::index` alone. Strict holds, macOS arm64. The arms are built by
tests/test_indexing_restructure_arms.sh with the same harness; the bench fails when the arms' error counts differ.

A/A (the base against itself, 261209-052840-7dbc28): B/A 0.98-1.01, the A runs' halves 0.97-1.00. A step is kept
when its B/A against its predecessor is below that band on both corpora's prepare, or on one with the other
inside it.

| Step | Commit | Job | logs prepare | logs Schema::index | wiki prepare | wiki Schema::index |
|---|---|---|---|---|---|---|
| base | Xapiand:6b89126fb | - | 0.0403 | 0.0288 | 0.0609 | 0.0403 |
| 1: the field plan, root scalar fields (vs base) | Xapiand:5a56d8657 | 261209-053152-a431fb | 0.765 | 0.689 | 0.914 | 0.874 |
| 1c: the stored object packed once, packing fixed (vs 1) | Xapiand:db98b58b0 + c7df11189 | 261214-005848-679be0 | 0.888 | 0.867 | 0.957 | 0.954 |
| 1b: plan coverage on the raw keys (vs 1c) | Xapiand:554bbae40 | 261214-005849-24a288 | 0.955 | 0.927 | 0.918 | 0.903 |
| 1 + 1c + 1b (vs base) | Xapiand:554bbae40 | 261214-005849-ff35f1 | 0.658 | 0.559 | 0.812 | 0.760 |
| 1d: flat document values (vs 1b), **reverted** | Xapiand:549b98e37 | 261214-005902-58aa9f | 0.994 | 0.985 | 1.028 | 1.018 |
| 1e: scalars read in place (vs 1b, 1d reverted) | Xapiand:a0d88027d | 261214-071349-71964c | 0.784 | 0.685 | 0.963 | 0.928 |
| 1f: planned documents reserve their engine fields (vs 1e), **reverted** | Xapiand:4bda3e434 | 261214-112339-e4d3da | 1.052 | 1.025 | 1.018 | 1.000 |
| 1g: the stored date read in place (vs 1e, 1f reverted) | Xapiand:b61e1d3a5 | 261214-130328-c49036 | 0.960 | 0.950 | 0.989 | 0.992 |
| 1 to 1g (vs base) | Xapiand:b61e1d3a5 | 261214-142439-e45b1f | 0.513 | 0.375 | 0.783 | 0.705 |
| O1: the record without `_version` (vs 1g) | Xapiand:e6471ddd0 | 261214-142441-21d51b | - | 1.001 | - | 0.989 |

Base row: CPU-s/1k, the A medians of 261209-053152-a431fb; the step rows are B/A against the row named.

The 1c, 1b and cumulative rows are 3-round runs on arms 261214-005848-d0014c (1c with the packing fix as a patch),
each with its own A/A: 1.020-1.035 for 1c, 0.920-0.955 for 1b, 0.894-0.948 for the cumulative row. 1c is below
its band on both corpora. 1b is inside its wide band on C-logs and below it on C-wiki, so it stays by the rule.
The cumulative gain stands well outside any band: `Schema::index` 0.559 on C-logs and 0.760 on C-wiki.

Step 1e is a 5-round run on arms 261214-071340-241734 (A/A 1.040-1.043 on C-logs, 1.007-1.008 on C-wiki): C-logs
`Schema::index` falls by 31%, C-wiki's by 7%, both outside their bands, so it stays. Its profile
(261214-071352-ec7247, .scratch/xapiand/indexing-restructure/profile-r4/) puts `MsgPack` construction and release
at 10.9% of `Schema::index` on C-logs (37.2% before) and 2.5% on C-wiki (12.3%); `engine::Document::field` at 11.3%
and 1.8%, a quarter of it allocation; the engine document's terms and values at 29.7% and 41.7%.

Step 1f's loss: a 5-round run on arms 261214-112338-921f03 (A/A 0.993-0.996 on C-logs, 0.952-0.953 on C-wiki) is
2.5-5% slower on C-logs and inside the band on C-wiki, so it was reverted. Its profile (261214-112340-ba70d9,
profile-r5/) shows the allocation gone from `engine::Document::field` (11.3% of `Schema::index` on C-logs at 1e,
6.5% at 1f), but a reserved table hashes every name from the first field on, where 1e compares the first 16
linearly: the hash is a quarter of what remains. What is left is the lookup by name per term, which only
precomputed field references would remove.

Step 1g is a 5-round run on arms 261214-130318-67d4c4 (A/A 1.029 / 1.025 on C-logs, 0.956 / 0.954 on C-wiki):
C-logs `Schema::index` falls by 5% and its prepare by 4%, both below the band; C-wiki is inside it, so it stays.
Its identity run (261214-130310-5a2db0) passed. Its profile (261214-130335-3296ec, profile-r6/) shows the copy
gone: `Schema::stored_datetime` holds 78 C-logs samples in 20 s, against 272 at 1e (profile-r4), and none of them
is `MsgPack::Body`'s copy or release, which were 71% of it; what remains is the parser and the ISO formatter.

The cumulative row (5 rounds, arms r6 261214-142427-8389bb, A/A within 1.2%): phase 1 so far cuts `Schema::index`
by 62.5% on C-logs and 29.5% on C-wiki, the prepare by 48.7% and 21.7%. C-logs meets A2's half; C-wiki's remaining
cost is term generation, phase 3's with analysis-bulk-append.

O1 (D203) shows no measurable gain in `Schema::index`: 1.001 on C-logs and 0.989 on C-wiki, inside A/As of 1.017 and
1.029. The walk still walks `_version` for its schema; only the stored null goes. Its gain is in the turn and on JC
(E5's `_version` find and E8's record rewrite), which phase 4's S3 removes in shard.cc and shard_group.cc. Its
identity goldens were re-recorded at the base with `_version` erased (261214-142437-493a24, two runs equal): every
terms digest is unchanged, and only the stored records differ.

Step 1d's loss: inside the band on C-logs and 2-3% slower on C-wiki (the run's own A/A 0.997-1.008; C-wiki B was
slower in 4 of 5 rounds), so it was reverted (Xapiand:597992a6c). Its first, 3-round run (261209-064739-c755e6)
read 0.968 / 0.952 on C-logs with an A/A of 1.071 from one slow A round, and does not count. A flat value list
over a byte arena, as the design has it, is not this step's per-value `std::string`; it waits for a profile that
shows the values' `std::set` nodes.

Steps 1c (Xapiand:db98b58b0, the stored object packed once) and 1b (Xapiand:6c8c405fe, coverage on the raw keys)
were benched at their commits (261209-053157-243ca5, 261209-053201-9a58ec) and read as a prepare regression on
C-logs (B/A 1.25 and 1.20) with `Schema::index` at 0. Those runs are void: every planned document threw
(261209-053155-9fb77b: 199,999 of 200,000 C-logs and 49,999 of 50,000 C-wiki documents), because `pk.pack(MsgPack)`
resolves Kronuz/msgpack's `pack<MsgPack>` adaptor back to itself and packs nothing, so `MsgPack::unserialize`
fails. The harness's timer skipped throws; it now counts them, and the bench compares the arms' errors.


## Allocation sites, baseline

Job 261209-044306-ed4241 (light; counts, not timings): the indexing profile's Release binary (build-S, master's
src/ at Xapiand:8ee236019) under its load (4x1000 RESTORE bulks, `--processors 4 --shards 1`), with
harness/bench/count_interpose.c changed to take the main executable's image (`MH_EXECUTE` among
`_dyld_image_count()`) instead of image 0. Sites are the first return address in the executable, symbolized
with `atos`; the 60 largest by calls per document. Grouped in docs/design/indexing-pipeline.md.

### C-logs

```text
image 0x10def1000 docs 200000 allocations 93081995 per_doc 465.4

# by site: calls/doc bytes/doc site
   32.01       7171 MsgPack::_init_map(unsigned long) + 1188
   32.01       2561 MsgPack::_init_map(unsigned long) + 1455
   32.01       7171 MsgPack::_init_map(unsigned long) + 830
   24.00        960 engine::Document::field(basic_string_view<char, char_traits<char>>, engine::FieldKind) + 1938
   23.00       1603 engine::strata::append_write(strata::basic_transaction<strata::layout<prospect::inverted_plugin, strata::keys_plugin, st
   20.03     164241 shared_ptr<msgpack::v1::zone> make_shared<msgpack::v1::zone, 0>() + 58
   20.03       1602 shared_ptr<msgpack::v1::zone> make_shared<msgpack::v1::zone, 0>() + 20
   14.19         57 prospect::inverted_plugin::merge(strata::merge_context const&, span<prospect::inverted_plugin::reader const* const, 1844
   14.00        112 vector<bool, allocator<bool>>::vector(vector<bool, allocator<bool>> const&) + 68
   13.02        625 MsgPack::Body::Body<msgpack::v1::object>(msgpack::v1::object&&) + 80
   12.03        596 <deduplicated_symbol> + 51
    9.97       5647 basic_string<char, char_traits<char>, allocator<char>>::__init_copy_ctor_external(char const*, unsigned long) + 74
    7.64         31 engine::strata::StrataDocument::positions_into(engine::strata::DocTerm const&, vector<unsigned int, allocator<unsigned i
    7.00         28 specification_t::specification_t(specification_t const&) + 229
    7.00         28 specification_t::specification_t(specification_t const&) + 354
    7.00        448 engine::strata::StrataDocument::add_value(unsigned int, basic_string<char, char_traits<char>, allocator<char>>) + 132
    7.00        448 strata::group::group<ShardApplication>::apply_entry(kronuz::consensus::Entry const&) + 5565
    6.00        336 pair<__tree_iterator<basic_string<char, char_traits<char>, allocator<char>>, __tree_node<basic_string<char, char_traits<
    6.00        288 void vector<unsigned long long, allocator<unsigned long long>>::__assign_with_size<unsigned long long*, unsigned long lo
    6.00       1344 Schema::index_item(engine::Document&, MsgPack const&, unsigned long) + 200
    6.00         96 Schema::get_partial_paths() + 4585
    6.00        528 Schema::index_item_value(engine::Document&, MsgPack*&, MsgPack const&, unsigned long) + 382
    6.00        288 Schema::get_partial_paths() + 4194
    6.00        192 pair<basic_string<char, char_traits<char>, allocator<char>>, bool>* vector<pair<basic_string<char, char_traits<char>, al
    6.00        288 pair<__hash_iterator<__hash_node<__hash_value_type<unsigned int, set<basic_string<char, char_traits<char>, allocator<cha
    6.00        252 engine::strata::StrataDocument::field_of(engine::Field const&) + 1099
    6.00        864 void vector<basic_string<char, char_traits<char>, allocator<char>>, allocator<basic_string<char, char_traits<char>, allo
    6.00       2016 strata::group::group<ShardApplication>::apply_entry(kronuz::consensus::Entry const&) + 6450
    5.00        704 engine::Document::field(basic_string_view<char, char_traits<char>>, engine::FieldKind) + 2732
    4.01       3388 basic_string<char, char_traits<char>, allocator<char>>::__shrink_or_extend(unsigned long) + 69
    4.01        795 vector<unsigned int, allocator<unsigned int>>::assign(unsigned long, unsigned int const&) + 165
    4.00        192 MsgPack::Body::Body<MsgPack const&>(MsgPack const&) + 94
    4.00        480 engine::strata::append_write(strata::basic_transaction<strata::layout<prospect::inverted_plugin, strata::keys_plugin, st
    3.00        432 void vector<basic_string<char, char_traits<char>, allocator<char>>, allocator<basic_string<char, char_traits<char>, allo
    3.00        252 basic_string<char, char_traits<char>, allocator<char>>& basic_string<char, char_traits<char>, allocator<char>>::__assign
    3.00        144 Schema::index_item_value(engine::Document&, MsgPack*&, MsgPack const&, unsigned long) + 750
    3.00        432 Data::parse() + 788
    2.14        103 strata::merge_plan strata::detail::merge_layout<prospect::inverted_plugin, strata::keys_plugin, strata::stored_plugin, p
    2.00       1027 basic_string<char, char_traits<char>, allocator<char>>::__assign_external(char const*, unsigned long) + 207
    2.00        285 vector<unsigned int, allocator<unsigned int>>::__append(unsigned long) + 154
    2.00         80 pair<__hash_iterator<__hash_node<basic_string<char, char_traits<char>, allocator<char>>, void*>*>, bool> __hash_table<ba
    2.00        448 Serialize::exact(basic_string_view<char, char_traits<char>>, FieldType, MsgPack const&) + 96
    2.00        300 basic_string<char, char_traits<char>, allocator<char>> MsgPack::serialize<msgpack::v1::sbuffer>() const + 161
    2.00        448 (anonymous namespace)::exact_number(FieldType, MsgPack const&) + 345
    2.00      16385 basic_string<char, char_traits<char>, allocator<char>> MsgPack::serialize<msgpack::v1::sbuffer>() const + 47
    2.00         52 engine::Document::field(basic_string_view<char, char_traits<char>>, engine::FieldKind) + 570
    2.00        288 Data::set_obj(MsgPack const&, bool) + 240
    2.00         16 Data::flush() + 291
    2.00        307 Data::flush() + 2223
    2.00        304 Data::flush() + 2101
    2.00      12288 engine::strata::StrataDocument::intern(unsigned long, basic_string_view<char, char_traits<char>>) + 806
    2.00        184 engine::strata::StrataDocument::group(engine::strata::StrataDocument::Grouped&) const + 308
    2.00         52 strata::group::group<ShardApplication>::apply_entry(kronuz::consensus::Entry const&) + 5920
    1.37       1419 engine::strata::StrataDocument::serialize() const + 2177
    1.01        366 CommandWrite* vector<CommandWrite, allocator<CommandWrite>>::__emplace_back_slow_path<CommandWrite>(CommandWrite&&) + 13
    1.00         48 MsgPack::Body::Body(MsgPack::Body::unpack_tag, char const*, unsigned long, unsigned long&) + 405
    1.00       2819 MsgPack::Body::Body(MsgPack::Body::unpack_tag, char const*, unsigned long, unsigned long&) + 194
    1.00          1 <deduplicated_symbol> + 63
    1.00       1025 <deduplicated_symbol> + 110
    1.00         48 MsgPack::Body::Body<basic_string<char, char_traits<char>, allocator<char>>>(basic_string<char, char_traits<char>, alloca
```

### C-wiki

```text
image 0x106e03000 docs 50000 allocations 25267005 per_doc 505.3

# by site: calls/doc bytes/doc site
   85.05        776 engine::strata::StrataDocument::positions_into(engine::strata::DocTerm const&, vector<unsigned int, allocator<unsigned i
   53.19        435 prospect::inverted_plugin::merge(strata::merge_context const&, span<prospect::inverted_plugin::reader const* const, 1844
   23.03       5159 MsgPack::_init_map(unsigned long) + 1188
   23.03       5159 MsgPack::_init_map(unsigned long) + 830
   23.03       1842 MsgPack::_init_map(unsigned long) + 1455
   21.23      17660 basic_string<char, char_traits<char>, allocator<char>>::__init_copy_ctor_external(char const*, unsigned long) + 74
   16.05       1284 shared_ptr<msgpack::v1::zone> make_shared<msgpack::v1::zone, 0>() + 20
   16.05     131577 shared_ptr<msgpack::v1::zone> make_shared<msgpack::v1::zone, 0>() + 58
   10.03        482 MsgPack::Body::Body<msgpack::v1::object>(msgpack::v1::object&&) + 80
   10.01         80 vector<bool, allocator<bool>>::vector(vector<bool, allocator<bool>> const&) + 68
    9.31         91 prospect::positions_reader::read(prospect::postings_iterator&) + 755
    9.04        405 <deduplicated_symbol> + 51
    9.00        950 basic_string<char, char_traits<char>, allocator<char>>& basic_string<char, char_traits<char>, allocator<char>>::__assign
    8.95        358 engine::Document::field(basic_string_view<char, char_traits<char>>, engine::FieldKind) + 1938
    7.94       5027 engine::strata::append_write(strata::basic_transaction<strata::layout<prospect::inverted_plugin, strata::keys_plugin, st
    7.36        273 prospect::positions_reader::read(prospect::postings_iterator&) + 1890
    6.66       3818 vector<unsigned int, allocator<unsigned int>>::assign(unsigned long, unsigned int const&) + 165
    5.01       2561 basic_string<char, char_traits<char>, allocator<char>>::__assign_external(char const*, unsigned long) + 207
    5.00         20 specification_t::specification_t(specification_t const&) + 354
    5.00         20 specification_t::specification_t(specification_t const&) + 229
    4.02       4536 basic_string<char, char_traits<char>, allocator<char>>::__shrink_or_extend(unsigned long) + 69
    4.00        192 MsgPack::Body::Body<MsgPack const&>(MsgPack const&) + 94
    4.00        128 pair<basic_string<char, char_traits<char>, allocator<char>>, bool>* vector<pair<basic_string<char, char_traits<char>, al
    4.00        352 Schema::index_item_value(engine::Document&, MsgPack*&, MsgPack const&, unsigned long) + 382
    4.00        192 Schema::get_partial_paths() + 4194
    4.00        896 Schema::index_item(engine::Document&, MsgPack const&, unsigned long) + 200
    4.00         64 Schema::get_partial_paths() + 4585
    4.00         60 engine::strata::StrataDocument::field_of(engine::Field const&) + 1099
    4.00        480 strata::group::group<ShardApplication>::apply_entry(kronuz::consensus::Entry const&) + 6450
    3.94       1157 MsgPack::str() const + 97
    3.29       3339 void rapidjson::GenericReader<rapidjson::UTF8<char>, rapidjson::UTF8<char>, rapidjson::CrtAllocator>::ParseString<432u, 
    3.08        197 engine::strata::StrataDocument::add_value(unsigned int, basic_string<char, char_traits<char>, allocator<char>>) + 132
    3.07        197 strata::group::group<ShardApplication>::apply_entry(kronuz::consensus::Entry const&) + 5565
    3.00        144 engine::Document::field(basic_string_view<char, char_traits<char>>, engine::FieldKind) + 2732
    3.00        432 Data::parse() + 788
    3.00        224 engine::strata::append_write(strata::basic_transaction<strata::layout<prospect::inverted_plugin, strata::keys_plugin, st
    2.95         98 prospect::format::competitive(vector<prospect::format::impact, allocator<prospect::format::impact>> const&) + 331
    2.13        119 pair<__tree_iterator<basic_string<char, char_traits<char>, allocator<char>>, __tree_node<basic_string<char, char_traits<
    2.13        102 pair<__hash_iterator<__hash_node<__hash_value_type<unsigned int, set<basic_string<char, char_traits<char>, allocator<cha
    2.01        937 vector<unsigned int, allocator<unsigned int>>::__append(unsigned long) + 154
    2.00        448 Serialize::exact(basic_string_view<char, char_traits<char>>, FieldType, MsgPack const&) + 96
    2.00         96 void vector<unsigned long long, allocator<unsigned long long>>::__assign_with_size<unsigned long long*, unsigned long lo
    2.00      16389 basic_string<char, char_traits<char>, allocator<char>> MsgPack::serialize<msgpack::v1::sbuffer>() const + 47
    2.00       2293 basic_string<char, char_traits<char>, allocator<char>> MsgPack::serialize<msgpack::v1::sbuffer>() const + 161
    2.00        288 Data::set_obj(MsgPack const&, bool) + 240
    2.00       1717 Data::flush() + 2223
    2.00         16 Data::flush() + 291
    2.00       1709 Data::flush() + 2101
    2.00      12292 engine::strata::StrataDocument::intern(unsigned long, basic_string_view<char, char_traits<char>>) + 806
    2.00         80 pair<__hash_iterator<__hash_node<basic_string<char, char_traits<char>, allocator<char>>, void*>*>, bool> __hash_table<ba
    2.00        288 void vector<basic_string<char, char_traits<char>, allocator<char>>, allocator<basic_string<char, char_traits<char>, allo
    2.00         64 engine::strata::StrataDocument::group(engine::strata::StrataDocument::Grouped&) const + 308
    1.07         53 strata::group::group<ShardApplication>::apply_entry(kronuz::consensus::Entry const&) + 5408
    1.02        473 CommandWrite* vector<CommandWrite, allocator<CommandWrite>>::__emplace_back_slow_path<CommandWrite>(CommandWrite&&) + 13
    1.00        144 void vector<basic_string<char, char_traits<char>, allocator<char>>, allocator<basic_string<char, char_traits<char>, allo
    1.00         48 MsgPack::Body::Body(MsgPack::Body::unpack_tag, char const*, unsigned long, unsigned long&) + 405
    1.00       2819 MsgPack::Body::Body(MsgPack::Body::unpack_tag, char const*, unsigned long, unsigned long&) + 194
    1.00       1025 <deduplicated_symbol> + 110
    1.00          1 <deduplicated_symbol> + 63
    1.00          8 deque<pair<basic_string<char, char_traits<char>, allocator<char>>, MsgPack const*>, allocator<pair<basic_string<char, ch
```
