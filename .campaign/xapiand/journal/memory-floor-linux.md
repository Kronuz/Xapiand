# memory-floor-linux: journal

State: working: S built and X building in the VM under a light hold (iteration, until 19:12); measured rounds next as exclusive jobs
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

## Next

1. Build job (light), then measure jobs (exclusive): C-wiki 50,000 and C-logs 200,000, rounds 1-3.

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
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
