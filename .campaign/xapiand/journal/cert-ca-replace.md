# cert-ca-replace: journal

State: blocked on lead: design check (F2's table)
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
- F1 root cause (fix round 1). Instrumented `live` (temporary stderr lines at the router's not_leader, the node-gone report with LinkStats/HostTransportStats, the trust reload, and in the build's consensus copy Connection's read errors; all removed): within 2 ms of a node's trust reload its Control links end `failed` (not dead, stuck or unverified), again at every re-dial for ~12 s; `SSL_read` returned -1 with errno EAGAIN (would block) but `SSL_get_error` said SSL_ERROR_SSL with "provider signature failure | asn1 EVP lib" queued: two failed `X509_verify`s left on the loop thread by `issuer_index` (the leaf against the CA that did not sign it, [B, A]), at the trust write's `loaded`/`evaluate` and at every `cluster ca --local` (the pair check polls it every 0.5 s). Each failed Control link fires `on_node_gone`: followers under that node elect (`Driver::leader_gone`) and the router marks it gone, so writes answer 503 not_leader. Cause 1 (Xapiand) fixed by `OpensslErrors` (ERR_set_mark/ERR_pop_to_mark) in `issuer_index`, `pem_certificate`, `bundle_detail::certificates`, `save_joined`, `new_ca`; `valid_from`/`valid_until` parse through `pem_certificate`. After it: no SSL_ERROR_SSL read at any node; refusals fall from 9-23 to 2, both within 0.1-0.7 s of a node's renewal. Cause 2 (consensus): a rotating reload closes the node's Control links gracefully (close_notify, SSL_ERROR_ZERO_RETURN at the peers), and `HostTransport::ended` reports any Control end as the node gone (Blocked on).
- Lead's message (step-1 probe 261223-170018-8dab4a, cluster_server_state_files :1859): the damaged ca.pem's changed character falls in the CA's public key; `bundle_pins`'s `key_pin` threw "key pin: no key, or its encoding failed", naming no file. Fixed: `bundle_detail::certificates` refuses a certificate whose key does not decode (naming `what`), and `read_bundle` says ca.pem "is damaged". state_files gains a block that does not decode.
- Round 4 (msg-2: the remaining cases while consensus-graceful-close runs). Local K3, K4, K6 at 6605e33cf's code passed (r4/crash-K*.log). Holds: `ca-hold` takes several words; new points `save` (Renewal::save, home loop, async), `erased`/`published` (save_trust, writer), `saved` (save_joined, writer); a hold that stops a node writes `ca-at` (`ca_at`, `ca_wait` in ca_replace.*). Cases `late-save`, `crash-save`, `partition-K3/K5`, `cold-trusting/-resigning`, `rotate-stall` in test_ca_replace.py and tests/cluster/CMakeLists.txt; docs/perf/ca-replace-rotation-stall.md (pre-fix numbers); mechanisms note: the hold words, the node mid-write, partition and cold rows.
- F2 table (msg-3, docs only): docs/mechanisms/ca-replace.md "The cut cell": S, Unheard/Heard, one per episode, the round's path; node states x events with races and a test per row; the duplicate-boot clock; a cut node still leading. Read at 323c57e3d (membership_node.cc judge/answered, cert_renewal.cc evaluate/failed, r4/f2-paused-through-settle.log).

## Next

1. **F1 cause 2 (consensus-graceful-close, another contributor).** When the lead says it landed: bump the consensus pin, rerun `live`, `live-file`, `rotate-stall` (0 refused; the stream lands; fill docs/perf/ca-replace-rotation-stall.md's numbers and the make-before-break verdict per N16).
2. **F2 (ruled (a), msg-3): design check of the cut cell's table** (docs/mechanisms/ca-replace.md, "The cut cell"). Once it passes the `design` lens: `Renewal::unheard(bool)` from `Membership::on_standing` (node.cc), the unit case `cut`, the process cases `partition-through-settle` and `quorum-loss-trusting`, mutants `cut-ignored`, `cut-kept`, `cut-no-leaf-check`.
3. **The renewal-rate measurement** (docs/perf/ca-replace-renewal-rate.md, strict), not started. Plan: first an in-process bound, `prepare_admit` over a strata placement index (`strata/placement/root.hh` `view`, `add_node`) holding N = 1k/10k/100k synthesized node records, timed per call under `quiet strict`: the leader prepares root commands one at a time, so 1/t_scan bounds r from above; if 1/t_scan(100k) < 111/s the index is needed whatever the rest costs (Blocked on, both numbers). Then the designed end-to-end run (3 voters, K = 8..64 raw renewal exchanges, a test switch admitting N synthesized records in batches; membership_root.* built ahead) to set c = 2 / r100k in `Renewal::Options::per_member` and the design note.
4. Mutants, branches off this round's code commit (built locally only where Evidence says so): `late-save-arm-at-r` (the save's applied lambda skips `evaluate`: late-save fails), `stall-drain-5s` (`Options::drain_by` 5 s: rotate-stall's stream aborted, `rotate_aborted` 1; meaningful only after F1 cause 2), `cold-all-ca-first` (the old all-ca short-circuit before the copy path: cold-trusting fails, as r4/f3-cold-all-ca-node1.log shows). Plus the earlier ones: `issuer-errors` (09536e7cf), step 2's fd7e85c50, 6cc5e2dfa, 9c01f86de; driver mutants (Next 5 of the earlier list: trusting counts up members only, settle without `signed`, deadline from the step's start).
5. At ready for review: A1 `live`, `live-file`, `rotate-stall`; A2 `blip`, `down-during`, `down-before`, `late-save`; A3 `crash-K1`..`K6`, `crash-save`, `partition-K3/K5`, `cold-trusting/-resigning` with `--for`, and each mutant `--fails-without` (`--build "<the probe's cmake line> && cmake --build build -j4 --target xapiand xapiand_cluster_test_ca_replace"`, `--cpus 4`).

## Blocked on

**F2's design check (the lead launches a `design` reviewer).** The lifecycle table is docs/mechanisms/ca-replace.md "The cut cell" (states x events, races, a test per row). Points for the check: S = down_after x interval (1.5 s), the standing's existing `down`, rather than a longer new clock (a root failover longer than S + u x W renews a trusting node once under A, harmless); the cut round's W from the last directory's member count, not W0, so a whole-cluster outage spreads at the leader's rate; Heard drops an unstarted cut round and a cut backoff (without it, every node renews under A when a lost root quorum returns).

**F1 cause 2, consensus (the lead opens the quest; this quest does not edit consensus).** At consensus:c9620a7, `HostTransport::ended` (include/consensus/transport/host_transport.h, the Control branch after `pump`) calls every loop's `gone(node)` for any Control link end but the host's stop, a rotation's graceful close included (`rotate` -> `link.connection->close()`, ConnectionEnd::closed). Xapiand's handler (src/cluster/groups.cc, `on_node_gone`) runs `Driver::leader_gone(node)`, so every follower under a leader on the rotating node drops it and elects, and the router's `LeaderHints::gone` stops picking the node until it answers. Measured in `live` after cause 1's fix: 2 writes 503 not_leader, 0.06 s and 0.7 s after node2's renewal rotated its links. Repro in consensus terms (`groups_test`): two hosts, a group led on host 2 with a follower on host 1, quiet; `reload(own context, Reload{rotate = true})` at host 2; expect host 1's `stats.gone` 0 and the follower's term and leader unchanged after 3 s; today gone is 1 and the follower elects. Options: (a) a Control end by close_notify (ConnectionEnd::closed) is no node gone: the redial decides, gone only if it fails within dead_after; (b) the rotating end sends a "moving" frame before its close so its peers skip the report; (c) make-before-break rotation (the design's follow-up). Recommendation (a): smallest, and a peer that closes gracefully is alive by construction.

**Consensus hardening (same quest, not blocking once cause 1's fix lands).** `Connection::fill`/`flush` call `SSL_read`/`SSL_write` with whatever the loop thread's OpenSSL error queue holds; OpenSSL requires it empty first, and `SSL_get_error` reports any queued error as SSL_ERROR_SSL, so one stale error from any code on the loop fails a would-block read and ends the link (F1 cause 1's path). Repro: an established idle Control link; on its loop `ERR_raise(ERR_LIB_X509, X509_R_CERT_ALREADY_IN_HASH_TABLE)`; one frame from the peer; today the link ends `failed`, expected delivered. Fix: `ERR_clear_error()` before each SSL I/O call in Connection (handshake, read, write, shutdown).

Edits outside the file set, built ahead as assigned (the lead widens the set when indexing-throughput and root-write-not-leader land): step 1's `CMakeLists.txt` (the consensus pin), `src/cluster/membership_root.h`/`.cc` (step 3 adds `ca_begin`, `ca_advance` and the mint refusal mid-replacement), `tests/cluster/test_cluster_node.cc` (one line; F1 round: state_files' undecodable block); `tests/cluster/CMakeLists.txt` (step 1's target; step 2 adds `rules trust renewal`, step 3 `driver newca` and the `cluster_ca_replace_process_*` cases, F1 round `errors`).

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
| A4 | docs/mechanisms/ca-replace.md (the bundle, the node, the driver, the routes, the kill points, the failure rows), at fe1ed57ed |

Round 4 (local, quiet light, worktree build; logs .scratch/xapiand/cert-ca-replace/r4/): at 6605e33cf's code, crash-K3, crash-K4, crash-K6 OK (26 checks each). At 0ccef3eec's code: late-save OK (node3's leaf under B when settled(B) committed, signed 2, unverified 0 everywhere, 88 pair samples); crash-save OK at erased, published, save, saved (each node's files load on restart, ca.pem [A] after erased and [B, A] after published, node.pem A before the save and B after; the check "node1 holds ca.key" dropped: on_founded erased it at founding); cold-trusting OK (settled 16.2 s after the cold start) and cold-resigning OK (6.2 s), both after F3's fix and failing before it (r4/f3-cold-all-ca-node1.log: 392 rounds "every member answered ca", no copy renewal); partition-K3 and -K5 OK (a running node leads the root 1.6 s after the old leader stopped, `cluster ca` answering there; healed then, the old leader renews under B and the record settles); rotate-stall FAILED on F1 cause 2 only: both streams cut (503 not_leader at the receiver's rotation, 504 aborted at the sender's), every in-window load call 2xx, rotate_aborted 0 (docs/perf/ca-replace-rotation-stall.md), plus 2 warm-up checks fixed since (the leader's notice needs -v; the load's quiet 3 s). node1 of that run was still up 30 s after SIGTERM (sampled; not chased: the case failed first).

Round 4 probe (queued, no `--for`): 261223-204907-9bc86e at 76feeb186, ctest `cluster_(ca_replace|cert_renewal)`: every unit and process case; `live`, `live-file`, `rotate-stall` expected to fail on F1 cause 2 only.

F1 round jobs (queued): 261223-195305-e7cf57, the probe at 6605e33cf (ca_replace unit and process cases plus the touched cluster suites; `live` expected to fail on cause 2 only); 261223-195313-0b9c31, state_files at the mutant `mutant/xapiand/cert-ca-replace/key-check` (163a56284, expected to fail). The `errors` mutant `mutant/xapiand/cert-ca-replace/issuer-errors` (09536e7cf) is not queued: `--for A1 --fails-without` holds until State is ready for review.

F1 round (local, quiet light, worktree build at this round's code; logs .scratch/xapiand/cert-ca-replace/f1/): xapiand_cluster_test_ca_replace 179 checks passed (`errors` new, 14); cluster_server state_files 33 passed (the probe's :1859 failure fixed); xapiand_cluster_test_cert_renewal 64 passed. `live`: before the fix 2-23 refused per run with SSL_ERROR_SSL reads after every trust reload (live-diag4.log); after it 1 and 2 refused (live-fix1.log, live-fix3.log), each 0.06-0.7 s after a node's renewal rotation, none at the trust reloads; every other live check passed.

Step 3 (local, quiet light, worktree build at fe1ed57ed's code): xapiand_cluster_test_ca_replace 165 checks passed (cases `driver`, `newca` new). Process cases as in Next 2. Probe 261223-182919-436bad queued at fe1ed57ed (no `--for`: A1 fails on F1).

Step 2 (local, quiet light, worktree build at 95267128d): xapiand_cluster_test_ca_replace 131 checks passed (cases rules, trust, renewal new). Mutants, each failing as it must (local; their jobs are held until the round is ready for review, Next 6): `membership-only-start` (fd7e85c50) renewal 4 of 25 FAILED, test_ca_replace.cc:477/482/492/504; `no-ca-key-erase` (6cc5e2dfa) trust FAIL :390; `event-moves` (9c01f86de) renewal 1 of 25 FAILED, :496. Probe 261223-173519-a0174a queued at 95267128d.

Other jobs: 261223-170018-8dab4a, a probe (no `--for`) of the touched cluster suites at Xapiand:e9fc2c49b. Locally (quiet light, worktree build): xapiand_cluster_test_ca_replace 70 checks, xapiand_cluster_test_cert_renewal 64, xapiand_cluster_test_rpc_methods 264, all passed.

## Messages

- msg-3 (F2 ruled (a): the lifecycle table first, then a design check, then the code with partition-through-settle and its mutant): the table is committed in docs/mechanisms/ca-replace.md "The cut cell" (every state, Unheard/Heard and the round's events, races incl. resume mid-settle, a leader heard during the round, two CAs in steady state, a whole-cluster partition, the duplicate-boot clock; a test per row). State is blocked on the design check; no code until it passes.
- msg-1 (duplicate-boot-clock edits tests/cluster/test_membership.cc): this quest has not edited test_membership.cc and does not need to; nothing changed.
- msg-2 (F1 cause 2 to consensus-graceful-close; continue the other items; state_files :1859): State set to working. The state_files failure at test_cluster_node.cc:1859 (jobs 261223-170018-8dab4a, 261223-173519-a0174a) was fixed in the F1 round (Doing, "Lead's message": the undecodable CA key refused by name; mutant job 261223-195313-0b9c31 queued). Round 4 ran K3, K4, K6 (OK) and built late-save, crash-save, partition-K3/K5, cold, rotate-stall (Evidence); the renewal-rate measurement is not started (Next 3).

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

- F2 (msg-3's option (a)): S is the standing's `down` (Timing::down_after x interval), no new threshold; the cut round is due u x W with W over the last applied directory's members (W0 with none), not u x W0; it fires on the transition only (one per episode); Heard drops an unstarted cut round and ends a cut backoff, a round in flight runs to its end. Proposed for the design check, not built.
- Round 4, F3 (fixed): "every target answered `ca`" is not "this node is cut": a member past its leaf's validity answers `ca` too (consensus's join client chains the member to a pinned CA on its clock). The class: a `ca` answer read as a CA mismatch. Sites: cert_renewal.cc's round (the only reader of JoinFault::ca, `out.ca` at :75 counts it); fixed so a root voter hearing no leader takes the copy path, warning kept; a non-voter still backs off at the cap. Test: cold-trusting (fails without it, the mutant `cold-all-ca-first`).
- Round 4: partitions are a SIGSTOP of the root leader (every link to it ends, it runs on once resumed, deposed) rather than a link-drop switch: no switch exists in Xapiand, and consensus is not this quest's to edit. Healed once a running node answers `cluster ca` as leader (N10).
- Round 4: crash-save kills at holds on each write boundary (erased, published, save, saved) instead of time offsets: deterministic, and every boundary between two of the node's identity files is a point.
- Round 4: the cold case is two cases, cold-trusting and cold-resigning (each under ctest's 400 s), 3 nodes, a 30 s lifetime.
- Round 4: rotate-stall's window runs from the save's release to the stream's answer plus 1 s (consensus logs no redial line); the generation 2 run rotates the shard's leader, generation 3 the sender, in one cluster.

- F1 round, the class: "Xapiand code on a loop thread leaves the OpenSSL error queue as it found it". Sites checked: `issuer_index` (fails by design on every non-issuer CA), `save_joined` (`chains_to` each CA), `pem_certificate`, `bundle_detail::certificates` (bundle_pins, split_bundle, read_bundle), `new_ca` (an operator file at the root's route), `valid_from`/`valid_until` (now through `pem_certificate`); `founder_record` (startup) and `sign_renewal` (a damaged record only) go through the scoped primitives. One test, `errors`, checks each site's failing path leaves the queue empty and an earlier error kept.
- F1 round: a bundle entry whose CA key does not decode is refused by the one decoder (record, directory, ca.pem), and `read_bundle`'s refusals say ca.pem "is damaged", as every state-file refusal does.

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
