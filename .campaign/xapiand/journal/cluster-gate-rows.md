# cluster-gate-rows: journal

State: blocked on lead: harness ready for an early landing at 0c7963196 (smokes 261230-213026-99c0c0, 261230-213029-fc3277 passed; R8 smoke 261230-224126-f5f91f red on a product 409)
Quest: .campaign/xapiand/quests/cluster-gate-rows.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1: harness/cluster/rows* + docs/gates/cluster-rows.md; smokes as light jobs, not tagged --for.
- Harness at 8ad02106a: rows.sh (build, failover, compare, groups, reference host|linux), rows_lib.py (keep-alive
  HTTP with 503 retry, percentiles, OS process samples, run lifetime), rows_failover.py (R5), rows_compare.py (R8),
  rows_groups.py (R10). ruff format/check clean; pyrefly clean on rows_* (vm/ errors are pre-existing, vm/ has its
  own pyrefly.toml). Iterated under quiet light with cluster-gate's host build (cluster-gate:2da1c7bcadb9 key).
- Smokes queued at 0593e6458 (light, --cpus 4, --build rows.sh build), not tagged --for. R5 261230-213026-99c0c0
  passed (5 kills, p50 1.642 s, p99 1.956 s); R10 261230-213029-fc3277 passed. R8 261230-213027-7e36e2 never ran
  (exit 125: the tool refuses a build dir that `--target xapiand` leaves incomplete); 261230-222200-ecaf0e (whole
  build) ran and went RED: 2 PUTs answered 409 per trial. Cause 1 (harness): corpus docs carry `_id`, so the warm
  doc and d0 both said _id 1; fixed at the next commit (bodies drop `_id`). Cause 2 (product, below): 409s remain.
- R8 smoke resubmitted at the fix: 261230-224126-f5f91f at 39b94316f: every phase ran (ingest none/quorum, search,
  aggregation, 2 trials); RED on 4 PUTs answering 409 at 0 resends (d3, d11, d13, d21: the first seconds of an
  ingest), each not stored. The harness's own causes are fixed; this one is the product's.

## Next

1. Lead: rule on the R8 smoke (Blocked on). Smokes table filled in docs/gates/cluster-rows.md; branch pushed.
2. Release-candidate round (later): VM targets for failover/groups (needs cluster-gate's gate_vm.GuestCluster on
   master) and the Xapian-era cluster on the guests' multicast L2; then the measured rows.

## Blocked on

This round, the lead decides: the R8 smoke is red on a product defect (the 409 below), so no R8 smoke "passed".
Options: (a) open a quest for the 409 and land the harness now, citing f5f91f as the defect's reproduction and the
R5/R10 smokes as harness proof (recommended: the driver ran every phase and found a real defect, which is its job);
(b) hold the landing until that quest lands, then rerun the same smoke.

For the release-candidate round (lead):
- R8's reference on the VMs: `rows.sh reference linux` fetches v1.0.0-alpha.11's amd64 `.deb` and extracts
  `usr/bin/xapiand` (no build needed). The guests (document-gate's Ubuntu base image) must carry its Depends:
  libicu74, libuuid1, zlib1g, libzstd1, libcap2, libssl3t64 | libssl3; unchecked (no VM this round). If the base
  image lacks libicu74, install it in the base or ship the libs beside the binary.
- Running rows on VMs needs a VM cluster class with cluster.Cluster's interface (cluster-gate's gate_vm.py
  GuestCluster, not on master yet) and, for alpha.11, a formation by multicast with `--cluster` (no token).
- Product signals seen while iterating (light holds, host load ~14 on 16 CPUs, so not measurements; for the lead
  to route): (1) single-PUT ingest on one node, this build (cluster-gate:2da1c7bcadb9 binary) 325 docs/s at
  ack=none and 649 at quorum vs alpha.11's 2,113 docs/s, 2 trials ABBA: R8's ingest row may be red, and ack=none
  ran slower than quorum in every trial; (2) group creation at 6 per second with 8 clients (100 groups in 16 s):
  10^4 groups would take ~27 min, past R10's 10-minute job; (3) one 3-node formation where node2 logged
  "listening" but never answered GET / within 60 s (once in 7 starts).
- Candidate defect for its own quest: a PUT of a fresh id with no version (`PUT /rows_ingest_quorum_t2/dK`, body
  without `_id`, 3 nodes, index of 3 shards x 2 replicas, 8 clients) answers 409 "Conflict: Version mismatch: the
  current version is 11" on its first attempt (0 resends), 1 to 4 documents per 1,000, at ack=none and quorum, in
  about half the trials; the document is then missing (every node counts 1,000 of 1,001). Seen at master's product
  code (this branch changes no src/) with the slot's build. The R8 smoke goes RED while it stands: the harness
  reports it, it is not a harness error (exit 1, not 2).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | Measured at the release candidate. Harness smoke: 261230-213026-99c0c0 (not --for) |
| A2 | Measured at the release candidate. Harness smoke: 261230-213027-7e36e2 (not --for) |
| A3 | Measured at the release candidate. Harness smoke: 261230-213029-fc3277 (not --for) |
| A4 | `docs/gates/cluster-rows.md` (commands and procedures; results at the release candidate) |
| A5 | CI at the pushed head |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Reference = v1.0.0-alpha.11, not alpha.9: alpha.11 is cut from alpha.9 on its own branch with backports (211
  commits, xapiand-final-release), the final Xapian release; the gate report and the architecture review name it.
  `REFERENCE_TAG` overrides. Its published release assets are the binaries (bottle for macOS, .deb for Linux), so
  nothing is rebuilt: the row compares against what users got.
- rows.sh carries its own faultlab fetch and process-group wrapper (run.sh is outside the file set); the pin is
  read from run.sh, so there is one pin. Folding run.sh, gate.sh and rows.sh's prologue into one is for whoever
  owns run.sh.
- R8 writes retry 503 (`not_leader`, "an election in progress", routed-write.md) after Retry-After (<= 1 s) for
  30 s, and each index gets one acknowledged warm-up write before the clock: without them a fresh 3-shard index
  refused 53-100% of writes in the first seconds. Retries are counted per row.
- R8 indexes carry a `_schema` (keywords for `_terms`, numbers for `_stats`/`_histogram`): `_terms` on text is
  removed in this build. Both releases accept it (probe against the alpha.11 bottle, totals equal).
- R5 attempts are never aborted: one starts every 50 ms (<= 48 in flight), so the resolution is 50 ms and a slow
  first acknowledgement counts at full length.
- R10 counts first-write latency from one client on --probes indexes, apart from the creation (8 clients), so the
  latency is not queueing; the remaining R10 items (retained turn log, keepalives, root costs) are listed in the
  doc as not harnessed yet.

## Rulings (lead)

- 2026-12-31, Blocked on 1: the 409 is quest put-fresh-409 (high risk). The harness lands now as an increment
  (`land --upto` at f605c561b once its CI is green); R8's measured run waits for put-fresh-409.
- Blocked on 2: the VM rows wait for gate_vm's GuestCluster on master (cluster-gate's harness increment) and guests
  with alpha.11's libraries (libicu74 and the rest); the lead adds that to cluster-gate's harness landing.
- The two signals (ingest 3-6x slower than alpha.11; groups created at ~6/s) are recorded on hunt.md as leads,
  not measurements; R8 and R10 measure them at the release candidate under exclusive holds.

