# memory-floor-linux: journal

State: ready for review (master merged at 123a1fd2b)
Quest: .campaign/xapiand/quests/memory-floor-linux.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Driver in the home's `.scratch/xapiand/memory-floor-linux/`: `job.sh build|measure` boots document-gate's
  Linux VM (port 18782; D105), syncs S (job commit), X (Xapiand:cfc2a5b80), SF/CH harness refs and the samples,
  builds (`vm/build.sh`, g++-13 Release, -G Ninja, CMake defaults incl. LTO), or runs `vm/measure.sh` (each server
  in its own cgroup v2 dir under /sys/fs/cgroup/mf via `vm/cgwrap.sh`; memory.peak read after it stops; sampler
  of anon/file at 20 Hz) and copies `out/CORPUS/rows.tsv` back. VM shut down on every exit.
- Iterating under a light hold (VM up): both arms configured (deps fetched in the VM), S built
  (-j2: -j4 OOMs cc1plus in the 6 GiB VM), X building. Dry run of S on 2,000 articles in a cgroup: memory.peak
  121.7 MiB, anon max 51.7, file max 66.5 (page cache of the index is charged to the cgroup); the harness's
  own cgroup peak agrees. Needed `umask 022`: the server refuses a group-writable journal directory.
  X built (1.0.0-alpha.11); the VM's `~/mf/stamp` names both arms' src/CMakeLists/cmake trees, which each
  measure job checks. Iteration hold ended, VM stopped.
- Measure jobs (exclusive, 10 min each, so one per corpus and round; S first in odd rounds): C-wiki 50,000
  r1 261222-190156-43a86a, r2 261222-190159-472925, r3 261222-190202-11534e; C-logs 200,000 r1
  261222-190157-baed94, r2 261222-190201-3cfec5, r3 261222-190205-e33be4. Rows land in the home's
  `.scratch/xapiand/memory-floor-linux/out/CORPUS-rK/rows.tsv`.

## Next

1. Lead: review A1. Also to the lead: in the VM, S indexes C-logs at 0.645 of X's docs/s (macOS: 1.75), not investigated.

## Blocked on

Nothing

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | `docs/perf/memory-floor.md`, "Linux: cgroup v2 memory.peak at 8 MiB": from six exclusive VM jobs (ids ending 43a86a, baed94, 472925, 3cfec5, 11534e, e33be4, all exit 0, at the commits the table names). S/X memory.peak medians: C-wiki 0.554, C-logs 0.849; met on both |

## Result

Linux (VM: kernel 6.8.0-149, 4 vCPUs, 5.8 GiB) cgroup v2 memory.peak, median MiB: C-wiki S 373.2 against X 673.1
(0.554); C-logs S 399.4 against X 470.3 (0.849). Anon maxima: 0.516 and 0.772. Written in `docs/perf/memory-floor.md`
("Linux: cgroup v2 memory.peak at 8 MiB"). Open: S's C-logs docs/s is 0.645 of X's in the VM.

## Rulings I made

- Builds ran under my light iteration hold, not as a job: the measure jobs need the binaries and a second full
  LTO build would double ~40 min of VM compile; each measure job checks the VM's stamp against its own commit's
  trees and refuses a mismatch.
- g++-13 (CI's Linux compiler) Release with the CMake defaults (LTO on), -j2.
- Each server's cgroup is a plain directory under /sys/fs/cgroup/mf (not a systemd scope) so memory.peak can be
  read after it exits; page cache is dropped before each run. memory.peak counts the index's page cache, so the
  table also gives the sampler's anon maximum.
