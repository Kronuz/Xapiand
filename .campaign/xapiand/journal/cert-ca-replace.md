# cert-ca-replace: journal

State: working (step 3: driver, routes, CLI, cluster tests written; building)
Quest: .campaign/xapiand/quests/cert-ca-replace.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Design round (assignment: design, lens `design`): docs/design/ca-replace.md, read at Xapiand f07f19a5c, consensus bc89f1a, reactor 886131b. No code, no jobs.
- Design revision 1 (answers review round 1, CHANGES at d0d04c164): note revision 2 closes D1-D6, folds Q1-Q7, answers N1-N10. No code, no jobs; claims by reading, file:line cited.
- Design revision 2 (answers re-check 2, CHANGES at 8203997c6; the lead's D7/D8 rulings and converge ruling, 2026-12-23): note revision 3 closes D7, D8, N11, N12. Last text round. Consensus cites checked against the bc89f1a copies in .scratch/xapiand/review-cert-ca-replace-design/consensus/. No code, no jobs.

- Implementation step 1 (formats; design APPROVE at bc2f7d31d, N13-N16; consensus-rotate landed at consensus:c9620a7): master merged; consensus pin bumped to c9620a7 and `join` callers adapted (cluster, pin set, secret); D2 record v3 (`cas`, `ca_generation`, `ca_since`, derived `step()`, `signer()`); D3 directory `c`/`g`/`s` through RootSnapshot and Membership (`Root::ca()`, `Membership::ca()`); D4 keepalive `t`/`s` fields (sent 0 until D8 fills them); D5 `read_bundle`, `renewal_request` pins every CA; D7 `save_joined(..., bundle)` with the C5 checks, `sign_renewal` answers the certificate alone, joins sign with `signer()`; `src/cluster/ca_replace.h` (bundle primitives, header-only); unit tests tests/cluster/test_ca_replace.cc (record, directory, keepalive, bundle, save, sign, founder).
- Implementation step 2 (node side; D4, D5's trust write, D7's source, D8, D9's rotate, D10's pin): `Renewal::trust(DirectoryCa, members)` from `on_directory`; `save_trust` (ca.key erased first, ca.pem published, identity loaded); the invariant (`invariant_due`), start cells with N15 (`start_due`), the draw per signer pin, the event kept per step; `save_source` (D7 rows, token CA first only when outside and offered); reload with `Reload{rotate, 30 s, applied}` when the leaf's issuer changes; keepalive `t`/`s` from `Renewal::report()` (`Membership::ca_report`); token pin from the run command (`NodeOptions::token_pin`) pinned in rounds; every-target-`ca` backoff at the cap with a warning. Unit cases `rules`, `trust`, `renewal` (frozen clock). docs/mechanisms/ca-replace.md (node side; A4 grows with step 3).
- Implementation step 3 (D1 driver, D11 routes and CLI, D12 mint refusal, test switches, cluster tests A1-A3): `CaClock` (pure, steady clock) and `CaDriver` (home loop, 500 ms tick at the root leader) in `src/cluster/ca_replace.*`; root commands `ca_begin` (settled -> trusting, every token revoked) and `ca_advance(G, from)` in `membership_root.*` (built ahead); `Membership::ca_heard` (each node's last `trusts`/`signed`, cleared at each election); Node `ca_status`/`ca_replace`/`ca_local`/`ca_record`; routes `GET /:cluster/ca`, `POST /:cluster/ca/:replace[?ca=PATH]`, `GET /:cluster/ca/:local`; `xapiand cluster ca [--local]`, `cluster ca replace [--ca FILE]`; switches `XAPIAND_CLUSTER_CA_DEADLINE`, `XAPIAND_CLUSTER_CA_WINDOW_MS`, hold file `ca-hold` (`begin`, `answer`, `trusting`, `resigning`); unit cases `driver`, `newca`; `tests/cluster/test_ca_replace.py` cases live, live-file, blip, down-during, down-before, crash-K1..K6; docs/mechanisms/ca-replace.md gains the driver, routes, kill points and failure rows (A4).

## Next

Step 1 and step 2 are committed (step 2 at Xapiand:95267128d). Step 3 is next, for a fresh contributor:

1. Read probe 261223-173519-a0174a (cluster ca_replace, cert_renewal, rpc, membership, node, server at 95267128d; it replaces the step 1 probe 261223-170018-8dab4a). A failure there is step 2's to fix first; the known load-sensitive flakes (cert_renewal_process_exchange, cert_renewal_process_crash, departure_voters, process_removed, process_three) are named and not chased. The worktree's `build/` was last built at the `event-moves` mutant: rebuild before you use it.
2. D1 driver at the root leader (`src/cluster/ca_replace.cc`, a library in src/cluster/CMakeLists.txt): the keepalive table keeps each node's `trusts`/`signed_by` (`Membership::heard`, rpc::Keepalive already carries them); the leader counts itself from `Renewal::report()`; steady-clock deadlines from the step's commit or `full_at` (unit test on a fake steady clock, N12); the three commands through the root's cluster-record write (`membership_root.*`, held: build ahead, list the edit under Blocked on). `trusting` revokes every token.
3. D11 routes and CLI (server.cc, control.*, opts.cc): `GET /:cluster/ca`, `POST /:cluster/ca/:replace[?ca=PATH]` (D11's file refusals), `GET /:cluster/ca/:local` (Renewal report, bundle pins, leaf issuer pin, Links `unverified`, NodePins `unverified`, transport `rotated`/`rotate_aborted`). D12: mint answers 409 `in progress` unless settled.
4. Test switches in node.cc: W override (Renewal::Options floor and per_member), the two deadlines, holds at each step and before a renewal's save.
5. A1 `live` and `rotate-stall` (N16: fails on any refused or `rotate_aborted` call; reports the in-window p99 in docs/perf/ca-replace-rotation-stall.md), A2 `blip`, `down-before`, `down-during`, `late-save`, A3 `crash-K1`..`K6`, `crash-save`, `partition-K3/K5`, `cold`, in tests/cluster/test_ca_replace.py; the renewal-rate measurement sets `per_member` (docs/perf/ca-replace-renewal-rate.md). Extend docs/mechanisms/ca-replace.md with the driver and the failure rows (A4).
6. Then State "ready for review" and queue the held step 2 mutants with the round's evidence (each `--quest cert-ca-replace --fails-without --cpus 4 --build "<the probe's cmake line> --target xapiand_cluster_test_ca_replace"`): `--for A2 --commit fd7e85c50 -- build/bin/xapiand_cluster_test_ca_replace renewal` (membership-only start), `--for A3 --commit 6cc5e2dfa -- ... trust` (trust write keeps ca.key), `--for A1 --commit 9c01f86de -- ... renewal` (every directory moves the event). Mutant branches `mutant/cert-ca-replace/*`, off 95267128d.

## Blocked on

Nothing blocks step 3. Edits outside the file set, built ahead as assigned (the lead widens the set when indexing-throughput and root-write-not-leader land): step 1's `CMakeLists.txt` (the consensus pin), `src/cluster/membership_root.h`/`.cc`, `tests/cluster/test_cluster_node.cc` (one line); `tests/cluster/CMakeLists.txt` (step 1's target; step 2 adds the `rules trust renewal` cases to its foreach).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet: formats only (step 1); the cluster tests come with step 3> |
| A2 | <no evidence yet: formats only (step 1); the cluster tests come with step 3> |
| A3 | <no evidence yet: formats only (step 1); the cluster tests come with step 3> |
| A4 | <docs/mechanisms/ca-replace.md, written with the code> |

Step 2 (local, quiet light, worktree build at 95267128d): xapiand_cluster_test_ca_replace 131 checks passed (cases rules, trust, renewal new). Mutants, each failing as it must (local; their jobs are held until the round is ready for review, Next 6): `membership-only-start` (fd7e85c50) renewal 4 of 25 FAILED, test_ca_replace.cc:477/482/492/504; `no-ca-key-erase` (6cc5e2dfa) trust FAIL :390; `event-moves` (9c01f86de) renewal 1 of 25 FAILED, :496. Probe 261223-173519-a0174a queued at 95267128d.

Other jobs: 261223-170018-8dab4a, a probe (no `--for`) of the touched cluster suites at Xapiand:e9fc2c49b. Locally (quiet light, worktree build): xapiand_cluster_test_ca_replace 70 checks, xapiand_cluster_test_cert_renewal 64, xapiand_cluster_test_rpc_methods 264, all passed.

## Review round 1 (design, CHANGES at d0d04c164): answers

| Finding | How it closed (docs/design/ca-replace.md, revision 2) |
|---|---|
| D1 | D1: `trusting` waits for every non-retired member, down included, until `ca_since` + 10 min; "A member behind at a deadline" table names each outcome; test A2 `blip` (W 0 by switch) with mutant "guard on up nodes" |
| D2 | D9 uses the rpc lane's Drain (rpc.h:462-470, :851-868; host_transport.h:1146-1148, :1477-1481); "Consensus quest": `reload(tls, Reload{rotate, drain_by, applied})`, Bulk start_drain without loop.draining, Control graceful close, handshakes in flight rotated by count; bound drain_deadline 5 s default, Xapiand 30 s (write_route.cc:540); criteria C1-C10 |
| D3 | D8: one Renewal invariant (step resigning/settled and leaf not under signer => due in [0, W), at once when settled), replacing per-event rows; test A2 `late-save` with mutant "arm at R" |
| D4 | D7: bundle source order applied directory, else saved ca.pem (+ token's CA at an exchange), else the offer; test A3 `cold` with mutant "bundle from joined.ca" |
| D5 | D11 `cluster ca --local` (loaded state); every cluster test's pair check (j's leaf issuer pin in i's bundle, every ordered pair of up nodes, 100 ms) and Links `unverified` 0 before settle |
| D6 | "Renewal rate at the root leader": N 1k/10k/100k, K 8-64, Linux and macOS under quiet strict; W = max(10 s, members x 2 / r100k); prepare_admit scan (membership_root.cc:196-208) and the index rule; `resigning` deadline from last progress |
| Q1-Q7 | folded: D9, D12, D1, D2 + landing order, D11, measurement, D13 ("Owner rulings") |
| N1-N10 | "Notes": N4 `ca.key` erased before the first ca.pem rewrite (D5); N10 A3 `partition-K3`/`-K5`; N1 derived step (Q9); N9 kept (Q8) |

## Design re-check 2 (CHANGES at 8203997c6): answers

| Finding | How it closed (docs/design/ca-replace.md, revision 3) |
|---|---|
| D7 | Break-before-make, as ruled. D9 "Break-before-make" and "The stall"; "Consensus quest" item 1 as five cited steps (start_drain gains drain_by, host_transport.h:1542-1546; Drain rpc.h:462-468, :851-857; pending :1477-1481; slot kept by find/wins links.h:165-168, :498-499; graceful close :1146-1148, connection.h:167-173, :348; ended/redial :1211-1217; open_rpc :1529-1533; abort at drain_by :1823-1824). Worst-case stall drain_by 30 s + dial 5 s (links.h:22) + redial 200 ms (:345) ~ 35.2 s plus a handshake; a shorter-deadline queued call ends timed_out unsent (:1806-1818). Bulk groups (send_transfer :1853-1858) cross as whole frames (reset :992-1012). C2 rewritten (answered after the held call; mutant: slot freed at Drain aborts it), C11 Bulk transfer across a rotation (mutant: abort() for close() at :1148). A1 `rotate-stall` reports p50/p99/max in docs/perf/ca-replace-rotation-stall.md (mutant: drain_by 5 s aborts the stream). Make-before-break a follow-up with the proposed trigger |
| D8 | D8 "At start": cells 1 (at once), 2 (two CAs, leaf not under first: start + u x W0, W0 = 10 s), 3 (R); the first directory's invariant replaces an unfired start due. Draw keyed by signer pin (known at start). D1 behind-table row 4 and D10 row 2 re-walked. A2 `down-during` (round within W0, mutant membership-only start), unit start cells |
| N11 | D7 row 2: the token's CA added only when outside the saved bundle and in the offer, first, then saved[0]; else byte-equal, never reordered. D5: read_bundle refuses a repeated SPKI pin (damaged file), as D2/D3 decoders do; unit tests |
| N12 | D1 "Deadlines": both on the leader's steady clock from the step's commit or its full_at; ca_since display only; unit test on a fake steady clock |

## Result

Design round: docs/design/ca-replace.md revision 3 (D1-D13, the Renewal invariant and its start cells, the renewal-rate measurement plan, the rotation-stall report, the consensus quest brief with C1-C11, kill points, failure rows, tests, file set). No measurement made.

## Rulings I made

- Lead ruling (2026-12-23, journaled as the lead's): W's per-member cost stays the provisional 20 ms until step 3's renewal-rate measurement sets it; the measurement's result replaces it in the code and the design note.
- Step 3: a member that reported `trusts` = G to this leader and then went down still counts as trusting at `trusting` (the design says a down member counts as not trusting): `trusts` is reported only after the trust write persisted (Q8), so its ca.pem holds [B, A] across the down; a new leader's table starts empty, so it waits for the member's report or the deadline as the design says.
- Step 3: "up" for `resigning` is "not down" in the leader's liveness table (suspect counts as up: it waits up to 1.5 s more, never less).
- Step 3: the kill-point holds are a file `ca-hold` in the node's state directory (test builds only), so a test releases a hold and a new leader (another state directory) is never held.
- Step 3: the mint refusal is checked at the route (409 `in progress`) and again in the root's mint command (refused there, so a race answers 503 after the route's 5 s of retries, never a token mid-replacement).
- Step 2: "the leaf is under CA X" is X's key verifying the leaf's signature (`issuer_index`, no validity check), so an expired leaf still names its issuer.
- Step 2: a trust write that throws retries on its own timer (1 s doubling to 5 min) while the held bundle differs from ca.pem; the round's state machine (armed, due, saving, backoff) is unchanged, as in cert-renewal.
- Step 2: the invariant's event is kept while the directory's generation and step stay, and reset by a save; in backoff the invariant only brings a round earlier, never later.
- Step 2: `per_member` (W's c) is 20 ms provisionally, r = 100/s, below the design's 111/s floor, until the renewal-rate measurement sets it.
- Step 2: a trust write's reload never rotates (adding or dropping a CA keeps every renewed link verifying); only a save whose leaf's issuer changed rotates.
- Step 2: the token pin is read in server.cc's make_node from the run command's token; a token resolve_identity accepted decodes, so a decode failure there leaves no pin.

- Step 1 (implementation): the directory answer allows no CA only at generation 0, settled (a root before founding writes the record); D3's "count outside 1..2" otherwise holds. The record and the directory also refuse two CAs at generation 1 and one CA at generation 0 (generation 0 iff no CA).
- Step 1: the keepalive's `t`/`s` and the directory's `c`/`g`/`s` are required keys (no release holds the old formats); the C++ field for `signed` is `signed_by` (a keyword).
- Step 1: the bundle primitives (`bundle_pins`, `split_bundle`, `pem_certificate`) are header-only in `src/cluster/ca_replace.h`, so `rpc_methods.cc` (xapiand_cluster_rpc) checks the directory's CAs with no new library edge; `joins.cc`'s private `pem_certificate` moved there. Every bundle decoder reads blocks strictly: a key, another PEM type or text between blocks is refused, not skipped.
- Step 1: `collect` serves no CAs when the cluster record does not decode, rather than stopping the directory; the record's own readers (join, mint) refuse it by name.
- Step 1: the founding command's "held" is true when the record holds the founder's CA at any position.

- Four steps (settled, trusting, resigning, settled) instead of M8's five: trust before signing makes A1 hold by construction (D1).
- Per-node progress from keepalives (trusts, signed), not recorded in the root (D1, D4).
- PEM everywhere in Xapiand (record, directory, ca.pem); DER only in consensus's offer (D2, D3, D5).
- The down-node rejoin runs inside the Renewal at start, not in resolve_identity (D10).
- File set widens beyond the quest's current globs (see the design's file set): the lead sets it.
- The record's step is derived from the CAs and keys (N1), not a byte; the directory still carries it explicitly since keys never leave the root. Owner may overrule (Q9).
- Rotation's drain bound raised to 30 s for Xapiand (write deadlines grow 1 s/MiB, write_route.cc:540); consensus's default stays drain_deadline 5 s.
- (Superseded by the lead's D7 ruling) Rotation is break-before-make; revision 2's make-before-break claim is withdrawn.
- Make-before-break trigger proposed: rotation-window p99 above twice the outside p99, or any timed_out/refused call (lead rules).
- W0 = 10 s (W's floor) at start: no member count exists before a directory; the first directory's invariant replaces an unfired start due.
- The renewal draw is keyed by signer pin, not G, so start and runtime share one draw.
- read_bundle refuses a repeated CA (damaged file) rather than deduplicating: one decoder refuses shapes, like > 2.
- The consensus quest also carries D6 (join over a pin set): one pin bump. The lead may split it.
- Session: a subagent of the lead, not a session titled `xapiand · contributor cert-ca-replace`.
