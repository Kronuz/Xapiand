# cert-ca-replace: The cluster CA can be replaced: every live node is re-signed without a cluster-wide outage

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status cert-ca-replace`.

## Outcome

The cluster's CA can be replaced while the cluster runs: the directory answer carries a CA bundle, the root's cluster record holds the bundle and the replacement's progress, `ca.pem` holds a bundle, consensus's join pins any CA of the bundle, and `xapiand cluster ca replace [--ca FILE]` drives it through a control route. Every live node is re-signed under the new CA without a cluster-wide outage; a node down during it rejoins with the token flow. Split from cert-renewal (its A4 and design steps 1-5, docs/design/cluster-membership.md M8 at quest/xapiand/cert-renewal).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 CA replacement re-signs every live node without a cluster-wide outage (writes and searches between nodes never refused during it): a cluster test. A call already started with more than `drain_by` (30 s) left at a rotation is aborted there and its client retries (D236, owner 2026-12-27); `drain_by` is not derived from the longest possible deadline.
- A2 A node down during the replacement rejoins with the token flow: a cluster test.
- A3 A replacement interrupted at each step (kill the driving node) completes or rolls back on restart, never leaving a node trusting neither CA: a cluster test per step.
- A4 [artifact] docs/mechanisms/ca-replace.md: the lifecycle and its failure rows.

## Contracts

Changes the wire (directory answer: CA bundle; rpc_methods.*), the root's cluster record (tokens.*), the `ca.pem` state file (a bundle), consensus's join (any CA of a bundle) and the CLI (control.*). Its file set widens to those files when it starts, after cert-renewal lands.

## Decisions

- Lead, 2026-12-25: the consensus pin (2aa14c6) lands with indexing-allocations' pin bump; this
  quest is after it and takes the pin by merging master, so CMakeLists.txt leaves its file set.
  membership_root.*, node.*, tests/cluster/CMakeLists.txt and test_root_pin_index.cc join it
  (root-write-not-leader and indexing-throughput landed).
- Lead, 2026-12-25: tests/cluster/test_root_pin_index.cc moves to indexing-allocations (its pin bump
  changes `placement::root::transaction`'s third argument there); it rejoins this set once
  indexing-allocations lands and this branch merges master.
- Lead, 2026-12-25 (msg-1474): the consensus pin bump stays this quest's, with its identity.cc
  port; CMakeLists.txt rejoins this set once indexing-allocations (strata and prospect pins only)
  lands.

- Lead, 2026-12-17 (cert-renewal B3 (a)): its own quest after renewal; still required for the first release (D195). Formats change before the first release on proof (formats open until release); the design review rules them before building.
- Lead, 2026-12-23 (design revision 2): Q8 persist then load, so `trusts` means what survives a
  restart; a disk-full node is named behind and cut at the deadline. Q9 the step is derived from
  the CAs and keys, one source of truth with no cross-check refusals. The consensus change
  (`HostTransport::reload` with rotate and drain; `join` over a set of pins) is its own quest in
  the consensus repository, opened once the design re-check approves, and lands first.
- Lead, 2026-12-23 (design re-check 2, D7 and D8): D7, break-before-make. Rotation drains a
  link (started calls finish, queued ones wait for the redial) on consensus as pinned, with no
  per-link lanes; the note states the bound (drain_by) and A1 reports the p99 of writes and
  searches between nodes during a rotation with a large streaming write in flight, plus a
  criterion that a Bulk group transfer survives a rotation. Make-before-break becomes its own
  consensus follow-up only if those numbers say the stall costs. D8, the reviewer's fix: at start,
  a two-CA bundle whose leaf is not under its first CA makes a round due within [0, W), with its
  start-cell test and the membership-only-start mutant. Revision 3 is the design's last text
  round; a fourth finding of these classes is settled by an executable model, not a rewrite.

Lead, 2026-12-23 (converge): ruling: Link rotation is break-before-make on consensus as pinned: started calls finish, queued calls wait for the redial within drain_by, and A1 reports the p99 during a rotation with a large streaming write in flight. Make-before-break is a follow-up decided by those numbers. Renewal answers every step, start included: at start, a two-CA bundle whose leaf is not under its first CA makes a round due within [0, W). Revision 3 is the last text round; a further finding of these classes is settled by an executable model.; the count resets after a design-lens APPROVE reviewed after it.
- Lead, 2026-12-23 (make-before-break trigger): the follow-up opens when A1 `rotate-stall` shows
  the rotation-window p99 above twice the p99 outside it, or any call `timed_out` or refused.
- Lead, 2026-12-23 (design APPROVE at bc2f7d31d, notes N13-N16): N13 and N14 go to consensus-rotate.
  N15, the reviewer's fix: start cell 1's token clause is due within W0 and the first applied
  directory replaces it, like cell 2. N16: A1 `rotate-stall` fails on any refused call or any call
  `rotate_aborted`; a call `timed_out` (its own deadline shorter than the stall) or an in-window p99
  above 1 s (calls placed during the rotation, the 64 MiB stream excluded) opens the make-before-
  break follow-up and does not fail A1; this replaces the earlier twice-the-p99 trigger.
  Files: needs consensus-rotate. CMakeLists.txt (the pin), src/cluster/membership_root.* and
  tests/cluster/CMakeLists.txt join when indexing-throughput and root-write-not-leader land; build
  ahead on the branch.

Lead, 2026-12-24 (converge): ruling: Per the architecture review (reviews/cert-ca-replace-architecture.md, Xapiand:fb5395db7): delete the node-side narrowing timer and the F4 table (D10-D13, N23); one clause at ca_replace.cc:67: resigning advances to settle only when every up member signed and drain_by plus one handshake deadline (35 s) has passed since progress_, so a node narrows at apply as approved at bc2f7d31d. The invariant: a CA leaves a node's trust only after every live link carrying a leaf under it has ended. Tests: unit driver rows on the fake clock, mutant settle-on-reports, rotate-stall with no settle hold, unverified 0 and rotate_aborted 0. F4 cause 2 is root-caused from that run before another design round; a split only if it is a group leader's rotation with a call in flight (the owner's call).; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-25 (converge): ruling: Per the architecture review at Xapiand:df3abb825: F4 is closed with no new mechanism. Cause 1 is closed by the driver's settle clause (Xapiand:514dbff43). Cause 2 was a master bug, closed by log-full-turn (Xapiand:48b4bec4e: on_checkpoint runs on the chore, shard_group.cc:882-885). N16 stays, so any rotate_aborted call fails A1. The drain_by abort is a failure row only for calls that outlive drain_by (a stream slower than 1 s/MiB, write_route.cc:540); make-before-break for those is the owner's later call and does not block. Merge master, then rerun rotate-stall and the no-rotation control; their result decides it.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-25 (correction, design review D17): the 12-25 converge ruling's "a stream slower than 1 s/MiB" is wrong. The drain_by abort takes every started call with more than drain_by (30 s) left at a rotation: a stream over 22 MiB slower than 30/S s/MiB (0.47 s/MiB at 64 MiB; probe 261225-172219-7a1a70, case slow-stream). Deriving drain_by from the longest started call's deadline gives 4103 s (STORED_UPLOAD_LIMIT at 8 s + 1 s/MiB), settle 68.5 min per replacement, so it is not built; D17 waits on the owner (options in the journal's Blocked on).

Lead, 2026-12-27 (converge): ruling: Architecture review Xapiand:4d42bf69f: delete the void-and-rerun rule (one_retry, both void branches, the retry-rule case) from test_ca_replace.py. Each stall case runs only the generations its parameters name; its measured streams are sent once and a record-read 503 fails them (request-deadline's A9). slow-stream's client retry goes through master's resent. D18's case-wide abort total then holds as written. Product code at 10f7e8548 unchanged. Tests: slow-stream fails at drain-by-long; rotate-stall fails at stall-drain-5s and settle-on-reports; stall-control is a control.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

None.

## Tasks

None: one contributor (design first, then implementation; strong, high).
