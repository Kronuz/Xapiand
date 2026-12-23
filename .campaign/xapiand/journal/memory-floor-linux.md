# memory-floor-linux: journal

State: waiting on jobs 261222-190156-43a86a 261222-190157-baed94 261222-190159-472925 261222-190201-3cfec5 261222-190202-11534e 261222-190205-e33be4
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

1. When the six jobs end: table under a "memory.peak" heading in docs/perf/memory-floor.md, Evidence A1 row.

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
| A1 | pending: measure jobs 261222-190156-43a86a, 261222-190157-baed94, 261222-190159-472925, 261222-190201-3cfec5, 261222-190202-11534e, 261222-190205-e33be4; table to come in `docs/perf/memory-floor.md` |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Builds ran under my light iteration hold, not as a job: the measure jobs need the binaries and a second full
  LTO build would double ~40 min of VM compile; each measure job checks the VM's stamp against its own commit's
  trees and refuses a mismatch.
- g++-13 (CI's Linux compiler) Release with the CMake defaults (LTO on), -j2.
- Each server's cgroup is a plain directory under /sys/fs/cgroup/mf (not a systemd scope) so memory.peak can be
  read after it exits; page cache is dropped before each run. memory.peak counts the index's page cache, so the
  table also gives the sampler's anon maximum.
