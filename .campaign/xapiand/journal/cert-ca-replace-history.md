# cert-ca-replace: journal history

Doing entries trimmed from the journal, oldest first.

- Design round (assignment: design, lens `design`): docs/design/ca-replace.md, read at Xapiand f07f19a5c, consensus bc89f1a, reactor 886131b. No code, no jobs.

- Design revision 1 (answers review round 1, CHANGES at d0d04c164): note revision 2 closes D1-D6, folds Q1-Q7, answers N1-N10. No code, no jobs; claims by reading, file:line cited.

- Design revision 2 (answers re-check 2, CHANGES at 8203997c6; the lead's D7/D8 rulings and converge ruling, 2026-12-23): note revision 3 closes D7, D8, N11, N12. Last text round. Consensus cites checked against the bc89f1a copies in .scratch/xapiand/review-cert-ca-replace-design/consensus/. No code, no jobs.


- Implementation step 1 (formats; design APPROVE at bc2f7d31d, N13-N16; consensus-rotate landed at consensus:c9620a7): master merged; consensus pin bumped to c9620a7 and `join` callers adapted (cluster, pin set, secret); D2 record v3 (`cas`, `ca_generation`, `ca_since`, derived `step()`, `signer()`); D3 directory `c`/`g`/`s` through RootSnapshot and Membership (`Root::ca()`, `Membership::ca()`); D4 keepalive `t`/`s` fields (sent 0 until D8 fills them); D5 `read_bundle`, `renewal_request` pins every CA; D7 `save_joined(..., bundle)` with the C5 checks, `sign_renewal` answers the certificate alone, joins sign with `signer()`; `src/cluster/ca_replace.h` (bundle primitives, header-only); unit tests tests/cluster/test_ca_replace.cc (record, directory, keepalive, bundle, save, sign, founder).

- Implementation step 2 (node side; D4, D5's trust write, D7's source, D8, D9's rotate, D10's pin): `Renewal::trust(DirectoryCa, members)` from `on_directory`; `save_trust` (ca.key erased first, ca.pem published, identity loaded); the invariant (`invariant_due`), start cells with N15 (`start_due`), the draw per signer pin, the event kept per step; `save_source` (D7 rows, token CA first only when outside and offered); reload with `Reload{rotate, 30 s, applied}` when the leaf's issuer changes; keepalive `t`/`s` from `Renewal::report()` (`Membership::ca_report`); token pin from the run command (`NodeOptions::token_pin`) pinned in rounds; every-target-`ca` backoff at the cap with a warning. Unit cases `rules`, `trust`, `renewal` (frozen clock). docs/mechanisms/ca-replace.md (node side; A4 grows with step 3).

- Implementation step 3 (D1 driver, D11 routes and CLI, D12 mint refusal, test switches, cluster tests A1-A3): `CaClock` (pure, steady clock) and `CaDriver` (home loop, 500 ms tick at the root leader) in `src/cluster/ca_replace.*`; root commands `ca_begin` (settled -> trusting, every token revoked) and `ca_advance(G, from)` in `membership_root.*` (built ahead); `Membership::ca_heard` (each node's last `trusts`/`signed`, cleared at each election); Node `ca_status`/`ca_replace`/`ca_local`/`ca_record`; routes `GET /:cluster/ca`, `POST /:cluster/ca/:replace[?ca=PATH]`, `GET /:cluster/ca/:local`; `xapiand cluster ca [--local]`, `cluster ca replace [--ca FILE]`; switches `XAPIAND_CLUSTER_CA_DEADLINE`, `XAPIAND_CLUSTER_CA_WINDOW_MS`, hold file `ca-hold` (`begin`, `answer`, `trusting`, `resigning`); unit cases `driver`, `newca`; `tests/cluster/test_ca_replace.py` cases live, live-file, blip, down-during, down-before, crash-K1..K6; docs/mechanisms/ca-replace.md gains the driver, routes, kill points and failure rows (A4).

- F1 root cause (fix round 1). Instrumented `live` (temporary stderr lines at the router's not_leader, the node-gone report with LinkStats/HostTransportStats, the trust reload, and in the build's consensus copy Connection's read errors; all removed): within 2 ms of a node's trust reload its Control links end `failed` (not dead, stuck or unverified), again at every re-dial for ~12 s; `SSL_read` returned -1 with errno EAGAIN (would block) but `SSL_get_error` said SSL_ERROR_SSL with "provider signature failure | asn1 EVP lib" queued: two failed `X509_verify`s left on the loop thread by `issuer_index` (the leaf against the CA that did not sign it, [B, A]), at the trust write's `loaded`/`evaluate` and at every `cluster ca --local` (the pair check polls it every 0.5 s). Each failed Control link fires `on_node_gone`: followers under that node elect (`Driver::leader_gone`) and the router marks it gone, so writes answer 503 not_leader. Cause 1 (Xapiand) fixed by `OpensslErrors` (ERR_set_mark/ERR_pop_to_mark) in `issuer_index`, `pem_certificate`, `bundle_detail::certificates`, `save_joined`, `new_ca`; `valid_from`/`valid_until` parse through `pem_certificate`. After it: no SSL_ERROR_SSL read at any node; refusals fall from 9-23 to 2, both within 0.1-0.7 s of a node's renewal. Cause 2 (consensus): a rotating reload closes the node's Control links gracefully (close_notify, SSL_ERROR_ZERO_RETURN at the peers), and `HostTransport::ended` reports any Control end as the node gone (Blocked on).

- Lead's message (step-1 probe 261223-170018-8dab4a, cluster_server_state_files :1859): the damaged ca.pem's changed character falls in the CA's public key; `bundle_pins`'s `key_pin` threw "key pin: no key, or its encoding failed", naming no file. Fixed: `bundle_detail::certificates` refuses a certificate whose key does not decode (naming `what`), and `read_bundle` says ca.pem "is damaged". state_files gains a block that does not decode.

- Round 4 (msg-2: the remaining cases while consensus-graceful-close runs). Local K3, K4, K6 at 6605e33cf's code passed (r4/crash-K*.log). Holds: `ca-hold` takes several words; new points `save` (Renewal::save, home loop, async), `erased`/`published` (save_trust, writer), `saved` (save_joined, writer); a hold that stops a node writes `ca-at` (`ca_at`, `ca_wait` in ca_replace.*). Cases `late-save`, `crash-save`, `partition-K3/K5`, `cold-trusting/-resigning`, `rotate-stall` in test_ca_replace.py and tests/cluster/CMakeLists.txt; docs/perf/ca-replace-rotation-stall.md (pre-fix numbers); mechanisms note: the hold words, the node mid-write, partition and cold rows.

- F2 build (msg-5): D9 and N17-N22 folded into the table; `Renewal::cut`/`unheard`/`rearm`, node.cc's wiring, unit `cut`; the renewal-rate bench (tests/cluster/test_ca_replace_rate.cc).

- F2 table (msg-3, docs only): docs/mechanisms/ca-replace.md "The cut cell": S, Unheard/Heard, one per episode, the round's path; node states x events with races and a test per row; the duplicate-boot clock; a cut node still leading. Read at 323c57e3d (membership_node.cc judge/answered, cert_renewal.cc evaluate/failed, r4/f2-paused-through-settle.log).


- Pin round (at 4ad153c22): consensus pinned at 2aa14c6 (consensus-graceful-close; also ERR_clear_error before each SSL call, snapshot progress). `live`, `live-file`, `crash-K5` pass locally; `rotate-stall` fails on F4 (Evidence). docs/perf/ca-replace-rotation-stall.md filled with the 2aa14c6 rows, F4 and the N16 verdict.


## Evidence moved from the journal (2026-12-24)

Step 3 (local, quiet light, worktree build at fe1ed57ed's code): xapiand_cluster_test_ca_replace 165 checks passed (cases `driver`, `newca` new). Process cases as in Next 2. Probe 261223-182919-436bad queued at fe1ed57ed (no `--for`: A1 fails on F1).

Step 2 (local, quiet light, worktree build at 95267128d): xapiand_cluster_test_ca_replace 131 checks passed (cases rules, trust, renewal new). Mutants, each failing as it must (local; their jobs are held until the round is ready for review, Next 6): `membership-only-start` (fd7e85c50) renewal 4 of 25 FAILED, test_ca_replace.cc:477/482/492/504; `no-ca-key-erase` (6cc5e2dfa) trust FAIL :390; `event-moves` (9c01f86de) renewal 1 of 25 FAILED, :496. Probe 261223-173519-a0174a queued at 95267128d.

Other jobs: 261223-170018-8dab4a, a probe (no `--for`) of the touched cluster suites at Xapiand:e9fc2c49b. Locally (quiet light, worktree build): xapiand_cluster_test_ca_replace 70 checks, xapiand_cluster_test_cert_renewal 64, xapiand_cluster_test_rpc_methods 264, all passed.

F2 build (local, quiet light, worktree build at this round's code; .scratch/xapiand/cert-ca-replace/rate/run2.log): xapiand_cluster_test_ca_replace `cut` 31 checks passed, `renewal` 25, `trust` 9; the rate bench's smoke OK (N 100, 1k; numbers under light load, not measurements).

- Round 5 (msg-6; at 413077a5a): unit `cut` gains the quorum-loss block (six nodes Unheard at once, spread over [0, W), each backs off, Heard arms all at R); process case `quorum-loss-trusting` (test_ca_replace.py, ctest list) with `RenewalLog` (each node's Renewal lines timed as they appear); mutant branch `qlt-cut-kept` (eeb9bf525). docs/perf/ca-replace-renewal-rate.md's table from job 261223-213635-0a6916 and the ruling; the design note's "The result" paragraph; the mechanisms row states the built gates.


## Moved from the journal (round 6 trim)

Round 4 (local, quiet light, worktree build; logs .scratch/xapiand/cert-ca-replace/r4/): at 6605e33cf's code, crash-K3, crash-K4, crash-K6 OK (26 checks each). At 0ccef3eec's code: late-save OK (node3's leaf under B when settled(B) committed, signed 2, unverified 0 everywhere, 88 pair samples); crash-save OK at erased, published, save, saved (each node's files load on restart, ca.pem [A] after erased and [B, A] after published, node.pem A before the save and B after; the check "node1 holds ca.key" dropped: on_founded erased it at founding); cold-trusting OK (settled 16.2 s after the cold start) and cold-resigning OK (6.2 s), both after F3's fix and failing before it (r4/f3-cold-all-ca-node1.log: 392 rounds "every member answered ca", no copy renewal); partition-K3 and -K5 OK (a running node leads the root 1.6 s after the old leader stopped, `cluster ca` answering there; healed then, the old leader renews under B and the record settles); rotate-stall FAILED on F1 cause 2 only: both streams cut (503 not_leader at the receiver's rotation, 504 aborted at the sender's), every in-window load call 2xx, rotate_aborted 0 (docs/perf/ca-replace-rotation-stall.md), plus 2 warm-up checks fixed since (the leader's notice needs -v; the load's quiet 3 s). node1 of that run was still up 30 s after SIGTERM (sampled; not chased: the case failed first).

Round 4 probe (queued, no `--for`): 261223-204907-9bc86e at 76feeb186, ctest `cluster_(ca_replace|cert_renewal)`: every unit and process case; `live`, `live-file`, `rotate-stall` expected to fail on F1 cause 2 only.

F1 round jobs (queued): 261223-195305-e7cf57, the probe at 6605e33cf (ca_replace unit and process cases plus the touched cluster suites; `live` expected to fail on cause 2 only); 261223-195313-0b9c31, state_files at the mutant `mutant/xapiand/cert-ca-replace/key-check` (163a56284, expected to fail). The `errors` mutant `mutant/xapiand/cert-ca-replace/issuer-errors` (09536e7cf) is not queued: `--for A1 --fails-without` holds until State is ready for review.

F1 round (local, quiet light, worktree build at this round's code; logs .scratch/xapiand/cert-ca-replace/f1/): xapiand_cluster_test_ca_replace 179 checks passed (`errors` new, 14); cluster_server state_files 33 passed (the probe's :1859 failure fixed); xapiand_cluster_test_cert_renewal 64 passed. `live`: before the fix 2-23 refused per run with SSL_ERROR_SSL reads after every trust reload (live-diag4.log); after it 1 and 2 refused (live-fix1.log, live-fix3.log), each 0.06-0.7 s after a node's renewal rotation, none at the trust reloads; every other live check passed.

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

