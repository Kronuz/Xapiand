# The cluster gate's measured rows: R5, R8 and R10

Three rows of `docs/design/cluster-release.md` section 7 that `docs/gates/cluster-release.md` cites: failover
timing (R5), the comparison against the Xapian-era cluster (R8) and the scale statement (R10). The harness is
`harness/cluster/rows.sh` and its `rows_*.py`; it builds nothing in the product. The measured runs happen once,
at the release candidate, after every first-release quest whose file set meets the rows' inputs has landed;
until then this file holds each row's command and the harness's smokes, which prove the harness and measure
nothing.

## Commands

```sh
harness/cluster/rows.sh build                                   # build/bin/xapiand of this tree
harness/cluster/rows.sh failover --nodes 3 --kills 100          # R5
harness/cluster/rows.sh compare --target this=current:bin=build/bin/xapiand \
    --target alpha11=xapian:bin="$(harness/cluster/rows.sh reference host)" --trials 5   # R8
harness/cluster/rows.sh groups --groups 10000                   # R10
harness/cluster/rows.sh reference host|linux                    # v1.0.0-alpha.11's xapiand, from its release
```

Every row takes `--bin` (or `$BIN`; `compare` names its binaries in `--target`), `--out DIR` (default
`build/cluster/rows-ROW-PID`), `--timeout` (seconds, default 1,800) and `--keep` (keep a passing run's data
directories). Each run writes `result.json` in its directory: the row, the commit, the host, every sample and
the summary. Exit status: 0 green, 1 red, 2 a harness error (a node that never answered, a timeout, a signal).
`rows.sh` runs the Python in its own process group with every node it starts and kills the group on exit;
the Python also kills its nodes when `rows.sh` dies without reaping (SIGKILL). The faultlab pin is `run.sh`'s.

## R5 Failover

`rows_failover.py`. One index of one shard replicated on every node (`number_of_replicas` N - 1) is one
group. Each of `--kills` rounds:

1. Waits for a settled cluster: every node sees every member under one leader, and the root names the same
   voters on every node, at least three, with no learner (the checklist's `converge` and `root_settled`).
2. Writes through the nodes in turn until one is acknowledged, then reads the group's leader from the node
   logs' `The index '…/rows_failover' leads its group in term T` lines (the nodes run at `--verbosity 3`): the
   node whose log holds the highest term.
3. SIGKILLs it. From the kill, a write attempt starts every `--interval` seconds (default 0.05) through the
   survivors in turn, each a new document, at most 48 in flight, each allowed `--attempt-timeout` (60 s). The
   unavailability is the time from the kill to the end of the first acknowledged attempt; a kill with no
   acknowledgement within `--max-unavailable` (120 s) is unrecovered.
4. Restarts the killed node and waits until it reads the last acknowledged write.

At the end every acknowledged write must read back. The row prints p50, p99 and max, and states them against
the Xapian-era failover: a 300 s `--database-stall-time`, then a 10 to 30 s election (310 to 330 s). Green: every
kill recovered and nothing acknowledged was lost.

The resolution is the attempt interval (50 ms). Attempts are not aborted early, so a slow first acknowledgement
counts at its full length. The writes use the server's default acknowledgement (`quorum`); `--ack none` sends
`?ack=none`.

## R8 Against the Xapian-era cluster

`rows_compare.py`. Each `--target NAME=KIND:WHERE` is a cluster: KIND `current` (this tree: ingest rows at
`?ack=none` and `?ack=quorum`) or `xapian` (one ingest row, its asynchronous replication, no `ack`); WHERE
`bin=PATH` (N local processes started fresh for every trial: `current` forms as `cluster.py` does, `xapian`
by multicast discovery on 127.0.0.1) or `at=HOST:PORT,...` (nodes already running; each trial uses fresh
index names). The workload of one trial on one target:

1. Ingest, per level: create the index (`--shards`, default 3, a replica on every node, and a `_schema` that makes
   `gender` and `contact.state` keywords and `age` and `balance` numbers, which both releases read), write one
   warm-up document, then PUT every document of `site/public/assets/accounts.ndjson` (1,000 documents,
   `--replicate` copies, distinct ids) from `--clients` threads (16) round-robin over the nodes, then wait until
   every node's search counts them all. A 503 (`not_leader`: an election in progress) is sent again after its
   `Retry-After` (at most 1 s) for up to `--retry` seconds (30), as a client does; a document's latency runs from
   its first attempt, and `retries` counts the resends. The rate is acknowledged documents per second; the wait is
   `visible_seconds`. A `bin=` Xapian-era cluster that did not form fails here: its nodes would count different
   totals.
2. Search: `--seconds` (20) of `loadtest.py`'s seven-query mix from the same clients over the nodes.
3. Aggregation: `--seconds` of four aggregations (`_terms` on gender, `_terms` on state with an `_avg`,
   `_stats` and `_histogram` on age) over the whole index.

Trials go target after target with the order reversed every trial (ABBA), so host drift falls on both. Each
row's median over trials is compared, the ingest rows against the Xapian-era ingest. Green: no request errors,
every ingest visible on every node, and every query's total equal across trials and targets. `driver_cores`
records the client's CPU: near 1.0, the Python client and not the cluster may bound the rate, and the row needs
a second driver host.

The reference is the final Xapian release, `v1.0.0-alpha.11` (`REFERENCE_TAG`): alpha.9 plus its backports, cut
from alpha.9 on its own branch. `rows.sh reference host` fetches its macOS bottle and relinks it to the
Homebrew prefix; `rows.sh reference linux` fetches its `.deb` (`REFERENCE_ARCH`, default amd64) and extracts
`usr/bin/xapiand`, with the package's `Depends` beside it as `xapiand.control`.

## R10 Scale statement

`rows_groups.py`. The nodes run with `--shards 1`, so an index is one group. Phases, each sampled on every node
after `--settle` seconds: resident memory, open descriptors and CPU over `--idle-seconds` (30) of no requests,
from the OS (`/proc` on Linux; `ps` and `proc_pidinfo` on macOS), with the node's `xapiand_databases`,
`xapiand_file_descriptors` and `xapiand_resident_memory_bytes` gauges and its data directory's bytes per
top-level entry:

1. `empty`: the formed cluster before any index.
2. Create `--groups` indexes with one PUT each from `--clients` threads (8): the creation rate and latency.
3. `--probes` (100) more new indexes, one PUT each from one client: a new index's first-write latency.
4. `open`: per group = (open - empty) / groups.
5. Reopen: `--reopen restart` stops and starts every node; `--reopen idle` waits `--close-wait` seconds (660) for
   the catalog's sweep to close idle groups (10 min idle by default). Sampled as `closed`.
6. One PUT into each of `--probes` existing indexes, spread over them, from one client: a reopened group's first
   write.

"Against master" is two runs, `--bin` at the release candidate and at master.

Not in this harness yet: the retained turn log after 10^4 write-once indexes go idle (the `closed` phase's data
bytes per entry hold it, once the journal's directory is named), keepalives per second against the node count,
and the root's and a node's costs and index creations per second against index and shard counts
(`placement`'s measurements).

## Smokes

Harness proof on local processes under light holds, not the rows: their numbers measure nothing.

| Row | Smoke | Job | Result |
|---|---|---|---|
| R5 | `rows.sh failover --nodes 3 --kills 5` | 261230-213026-99c0c0 at Xapiand:0593e6458 | Green: 5 kills recovered, 32 acknowledged writes read back |
| R8 | `rows.sh compare --target this=current:bin=build/bin/xapiand --nodes 3 --replicate 1 --trials 2 --seconds 5` | 261230-224126-f5f91f at Xapiand:39b94316f | Red, every phase ran: 4 fresh-id PUTs answered 409 "Version mismatch" on their first attempt and were not stored (each node counts 1,000 of 1,001), a product defect the row reports |
| R10 | `rows.sh groups --groups 100 --probes 20` | 261230-213029-fc3277 at Xapiand:0593e6458 | Green: 120 groups created, sampled open and after a restart |

The R8 driver also ran locally against v1.0.0-alpha.11's macOS bottle on one node (`rows.sh reference host`): every
query's total equal between the two releases.

## Results

Not run: the rows run at the release candidate.
