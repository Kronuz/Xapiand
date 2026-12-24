# cert-ca-replace: journal

State: blocked on lead: design check of the narrowing trust write's table (docs/mechanisms/ca-replace.md, F4 cause 1); waiting on jobs 261224-090753-089e16; waiting on landings: root-pin-index (per_member from its indexed rate)
Quest: .campaign/xapiand/quests/cert-ca-replace.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 5 (msg-6; at 413077a5a): unit `cut` gains the quorum-loss block (six nodes Unheard at once, spread over [0, W), each backs off, Heard arms all at R); process case `quorum-loss-trusting` (test_ca_replace.py, ctest list) with `RenewalLog` (each node's Renewal lines timed as they appear); mutant branch `qlt-cut-kept` (eeb9bf525). docs/perf/ca-replace-renewal-rate.md's table from job 261223-213635-0a6916 and the ruling; the design note's "The result" paragraph; the mechanisms row states the built gates.
## Next

1. **F4.** Cause 1 (ruled (a)): once the table passes the design check, build the narrow due time in cert_renewal (the trust write that drops a CA waits `drain_by` after the apply; at once for the first directory after start; a replacing bundle supersedes it), unit `trust` rows, mutant "narrow at once"; rotate-stall then checks `unverified` 0 at every node at every generation. Cause 2: root-cause the 503 `not_leader: 1` with a run that has no settle holds (`-v` at the stall group's nodes, the term and leader at the release); name the group that loses or refuses leadership and where (file:line) here; if it is master's, show it with a job at master's commit for the lead to file. Then rerun rotate-stall and refill docs/perf/ca-replace-rotation-stall.md. Answer msg-8 (an undecodable ca.key case in state_files, its mutant requeued).
2. **root-pin-index (msg-6).** When it lands: merge master; drop tests/cluster/test_ca_replace_rate.cc, its target and ctest `cluster_ca_replace_rate_smoke` (the bench moved to test_root_admit_rate.cc) and this branch's `prepare_admit` declaration in membership_root.h if master's supersedes it; set `Renewal::Options::per_member` = 2 / r100k from that quest's indexed rate in cert_renewal.h, the design note's "The result" and the perf note.
3. Mutants not built yet: the driver's (trusting counts up members only; settle without `signed`; deadline from the step's start). Built, with their jobs once `--for` is allowed: `cut-edge-only` 1d4bda28e, `cut-kept` 2ae4992aa, `cut-no-leaf-check` e5d773b4d (unit `cut`, A2); `cut-ignored` 8c05358ac (partition-through-settle, A3); `qlt-cut-kept` eeb9bf525 (quorum-loss-trusting, A3); `late-save-arm-at-r`, `cold-all-ca-first`, `stall-drain-5s` (after item 1), `issuer-errors` 09536e7cf, step 2's fd7e85c50, 6cc5e2dfa, 9c01f86de.
4. At ready for review: A1 `live`, `live-file`, `rotate-stall`; A2 `blip`, `down-during`, `down-before`, `late-save`; A3 `crash-K1`..`K6`, `crash-save`, `partition-K3/K5`, `partition-through-settle`, `quorum-loss-trusting`, `cold-trusting/-resigning` with `--for`, and each mutant `--fails-without` (`--build "<the probe's cmake line> && cmake --build build -j4 --target xapiand xapiand_cluster_test_ca_replace"`, `--cpus 4`).

## Blocked on

**root-pin-index's rate (msg-6, the lead's ruling).** Job 261223-213635-0a6916 (macOS arm64, quiet strict, Release): `prepare_admit` p50 363 us at 1k, 3.2 ms at 10k, 38-41 ms at 100k, so 1 / t(100k) = 24-26 a second against the 111 floor. The pin and name index is the predecessor quest root-pin-index; `per_member` stays the provisional 20 ms until its measured rate sets it (Next 2).

**Consensus hardening**: landed in consensus 2aa14c6 (`ERR_clear_error()` before each SSL call in Connection), pinned at 4ad153c22.

Edits outside the file set, built ahead as assigned (the lead widens the set when indexing-throughput and root-write-not-leader land): step 1's `CMakeLists.txt` (the consensus pin), `src/cluster/membership_root.h`/`.cc` (step 3 adds `ca_begin`, `ca_advance` and the mint refusal mid-replacement), `tests/cluster/test_cluster_node.cc` (one line; F1 round: state_files' undecodable block); `tests/cluster/CMakeLists.txt` (step 1's target; step 2 adds `rules trust renewal`, step 3 `driver newca` and the `cluster_ca_replace_process_*` cases, F1 round `errors`).

## Open findings

**F4 (rotate-stall's stream does not survive a rotation; F1 cause 2 closed at consensus 2aa14c6; cause 1 ruled (a), cause 2 open).** Every node renews in each generation's window, the held node last; its save lets the record settle 0.36-0.72 s later, while the stream still runs on the rotation's draining link.
- Cause 1, attributed: the settle's trust write drops the old CA; that reload does not rotate, so consensus `Links::reload` (links.h:155-163) aborts every link whose peer's chain no longer verifies, the draining link under the old leaf included. The stream ends `connection_aborted`, counted `unverified`, not `rotate_aborted` (counters every 0.5 s: the receiver's `unverified` 0 -> 1 at the generation 3 abort, 0 elsewhere; gc/diag2.log). Options: (a) Xapiand: a node keeps the old CA in its trust until `drain_by` (30 s) after it applies settled, then writes [B]; any link still under the old leaf by then was already aborted at `drain_by`, counted. Xapiand only (cert_renewal's trust write); the old CA, whose key is erased, stays trusted 30 s longer. (b) A node reports `signed` only once its rotation's drain ended, so the settle follows the last drain: needs a consensus "drained" callback (`Reload.applied` runs at the reload). (c) Consensus drains, instead of aborting, a link that no longer verifies when its peer has rotated: weakens the verify rule. Recommendation (a): smallest, keeps consensus's abort rule, and settle's meaning stays "every leaf under B". A lifecycle row (settled x trust write) comes first.
- Cause 2, not attributed: generation 2 answered 503 `not_leader: 1` with `unverified` 0 at every node (diag2), and one load write `not_leader` at generation 3: a group still loses or refuses leadership at a rotation. With every settle held through the stream (gc/diag.log), generation 3's stream did not finish on the draining link within the 30 s `drain_by` (`rotate_aborted` 1); the holds stop the root's driver, so that run is confounded.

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

Pin round (local, quiet light, worktree build at 4ad153c22, consensus 2aa14c6; logs .scratch/xapiand/cert-ca-replace/gc/): `live` OK, 42 checks, 0 of 720 calls refused during the replacement (14 warm-up refusals before it, cleared by the quiet period), pair check 22 samples; `live-file` OK, 42 checks, 0 of 808, 24 samples; `crash-K5` OK, pair check 11 samples (one run; msg-7's failure did not recur); `rotate-stall` FAILED 4 checks, the stream 504 `aborted` at both generations and the blob 404, the load 0 of 2280 refused, `rotate_aborted` 0 (docs/perf/ca-replace-rotation-stall.md). Diagnostics with patched copies of the test (gc/diag_hold_settle.py, gc/diag_stats.py): F4 under Open findings.

Pin round probe (queued, no `--for`): 261224-090753-089e16 at 4ad153c22, ctest `cluster_ca_replace_process_(live|live-file|rotate-stall|crash-K5)`; rotate-stall expected to fail on F4.

Round 5 (local, quiet light, worktree build at 413077a5a's code; logs .scratch/xapiand/cert-ca-replace/qlt/): unit `cut` 62 checks passed (cut2.log). `quorum-loss-trusting` passed (qlt2.log, 37 checks): healed 90.1 s after the stop (rounds to SIGSTOPped voters run to the 10 s exchange bound), node4's retry due 8.0 s after the heal and dropped; settled under B; no renewal after settle; pair check 164 samples. Report: renewals under A while trusting node3 1 (the running voter, from its copy), others 0; rounds in flight at the heal none; one cut episode per node. At the mutant (cut-kept applied, qlt-cut-kept.log): FAIL "node4 renews no more after the heal" (1 renewal, 0 episodes); renewals under A 1 at every node.

Round 5 probe (queued, no `--for`): 261223-224831-492d3b at 9b7fbaaa3 (413077a5a's code), ctest `cluster_ca_replace_(cut|process_quorum-loss-trusting)`. Tried and held by the tool while State is blocked: `--for A3` quorum-loss-trusting at the head and `--for A3 --fails-without` at `qlt-cut-kept` ("set State ready for review"); no `--force`.

Renewal rate (done, no `--for`): 261223-213635-0a6916 at 84867f733, the bound; docs/perf/ca-replace-renewal-rate.md holds its table.

F2 process case (local, quiet light, worktree build at this commit's code; rate/partition-through-settle.log): `partition-through-settle` passed: node1 SIGSTOPped at trusting 73.0 s while the others settled under B; resumed cut, it renewed under B 1.3 s after the resume, loaded [B], same pid, no `duplicate`; every node's file checks. Before the cell the same shape never healed (r4/f2-paused-through-settle.log, 96 s).

F2 jobs (queued at 84867f733, no `--for`): 261223-213602-349216, the probe of every ca_replace unit case (`cut` new), cert_renewal's, and the rate bench's smoke; 261223-213635-0a6916, the renewal-rate measurement (strict, Release, N 1k/10k/100k; docs/perf/ca-replace-renewal-rate.md waits on it). Mutants built locally at 84867f733's code (rate/mutants.log): `cut-edge-only` (1d4bda28e) `cut` 2 of 31 FAILED (:602, :617, the D9 blocks), `cut-kept` (2ae4992aa) 4 FAILED (:583, :588, :675, :676), `cut-no-leaf-check` (e5d773b4d) 4 FAILED (:626, :631); head 31 passed. Their `--for A2 --fails-without` jobs are held until ready for review (tried; the tool holds `--for` while State is working). `cut-ignored` (8c05358ac, node.cc) is for `partition-through-settle`.

Round 4 (local, quiet light, worktree build; logs .scratch/xapiand/cert-ca-replace/r4/): at 6605e33cf's code, crash-K3, crash-K4, crash-K6 OK (26 checks each). At 0ccef3eec's code: late-save OK (node3's leaf under B when settled(B) committed, signed 2, unverified 0 everywhere, 88 pair samples); crash-save OK at erased, published, save, saved (each node's files load on restart, ca.pem [A] after erased and [B, A] after published, node.pem A before the save and B after; the check "node1 holds ca.key" dropped: on_founded erased it at founding); cold-trusting OK (settled 16.2 s after the cold start) and cold-resigning OK (6.2 s), both after F3's fix and failing before it (r4/f3-cold-all-ca-node1.log: 392 rounds "every member answered ca", no copy renewal); partition-K3 and -K5 OK (a running node leads the root 1.6 s after the old leader stopped, `cluster ca` answering there; healed then, the old leader renews under B and the record settles); rotate-stall FAILED on F1 cause 2 only: both streams cut (503 not_leader at the receiver's rotation, 504 aborted at the sender's), every in-window load call 2xx, rotate_aborted 0 (docs/perf/ca-replace-rotation-stall.md), plus 2 warm-up checks fixed since (the leader's notice needs -v; the load's quiet 3 s). node1 of that run was still up 30 s after SIGTERM (sampled; not chased: the case failed first).

Round 4 probe (queued, no `--for`): 261223-204907-9bc86e at 76feeb186, ctest `cluster_(ca_replace|cert_renewal)`: every unit and process case; `live`, `live-file`, `rotate-stall` expected to fail on F1 cause 2 only.

F1 round jobs (queued): 261223-195305-e7cf57, the probe at 6605e33cf (ca_replace unit and process cases plus the touched cluster suites; `live` expected to fail on cause 2 only); 261223-195313-0b9c31, state_files at the mutant `mutant/xapiand/cert-ca-replace/key-check` (163a56284, expected to fail). The `errors` mutant `mutant/xapiand/cert-ca-replace/issuer-errors` (09536e7cf) is not queued: `--for A1 --fails-without` holds until State is ready for review.

F1 round (local, quiet light, worktree build at this round's code; logs .scratch/xapiand/cert-ca-replace/f1/): xapiand_cluster_test_ca_replace 179 checks passed (`errors` new, 14); cluster_server state_files 33 passed (the probe's :1859 failure fixed); xapiand_cluster_test_cert_renewal 64 passed. `live`: before the fix 2-23 refused per run with SSL_ERROR_SSL reads after every trust reload (live-diag4.log); after it 1 and 2 refused (live-fix1.log, live-fix3.log), each 0.06-0.7 s after a node's renewal rotation, none at the trust reloads; every other live check passed.

## Messages

- msg-9 (rotate-stall's stream 504 aborted at both rotations, a not_leader write: cause 2 or new?): reproduced at consensus 2aa14c6. The load's not_leader refusals are gone (0 of 2280), so cause 2 is closed for the load. The stream still fails, from a new cause: F4 cause 1 (the settle's trust write aborts the draining link, `unverified` 0 -> 1 at the abort). Cause 2, a not_leader at a rotation, is still open. Open findings has F4; cause 1 is ruled (a) by the lead, and cause 2 is Next 1.
- msg-7 (crash-K5's pair check failed at 6605e33cf): crash-K5 passed at 4ad153c22 (consensus 2aa14c6) locally, pair check 11 samples, one run; probe 261224-090753-089e16 repeats it. Not attributed: one pass does not prove the cause was cause 2.
- msg-8 (key-check mutant survived): not done this session (assigned the pin step only); Next 1 carries it.

- msg-6 (pin index to root-pin-index, membership_root.* and the bench moved there; merge main after it lands, set per_member then; keep quorum-loss-trusting and the design note going): membership_root.* not touched this round. Built quorum-loss-trusting (unit block, process case, mutant `qlt-cut-kept`), filled the perf table and the design note's result with the ruling; Next 2 holds the merge, the bench's removal and per_member; Blocked on names it.

- msg-5 (F2 re-check CHANGES, D9 blocking; take the reviewer's fix; fold N17-N21, N19 a row; build with unit `cut`, its pending-round variant, mutant `cut-edge-only`): table updated (docs/mechanisms/ca-replace.md "The cut cell": the condition checked at Unheard, each load and each invariant run while down, once per episode; the mark through the episode's backoffs; rows for D9, N18, N19; N20's and N21's tests; N22's rate sentence). Built in `Renewal::cut`/`unheard`/`rearm`, `evaluate` = invariant then cut; unit `cut` covers D9 and its variant; mutant jobs per Next 2.
- msg-4 (node.* and tests/cluster/CMakeLists.txt to stop-registry-task until it lands): this round edits both, built ahead on this branch: node.cc's `on_standing` calls `renewal_->unheard` (2 lines); tests/cluster/CMakeLists.txt adds the `cut` case and the renewal-rate bench target. Master merged when it lands.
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

- F2 build: the Renewal's `evaluate` is the invariant then the cut cell, so every load (trust write, save) and directory re-checks the condition while down; Heard while a cut round is in flight lets it run, and its failure re-arms (no backoff); an issued round clears the mark. Suspect transitions are not events (Unheard is `down`, Heard is `up`).
- Renewal-rate bound: `prepare_admit` leaves membership_root.cc's anonymous namespace and is declared in membership_root.h (for the bench only); the bench is tests/cluster/test_ca_replace_rate.cc (`xapiand_cluster_bench_ca_renewal_rate`, ctest `cluster_ca_replace_rate_smoke`), an index on PosixIO (plain flush) as the root's, records shaped as `prepare`/`admit_boot` write them.
- F2 (msg-3's option (a)): S is the standing's `down` (Timing::down_after x interval), no new threshold; the cut round is due u x W with W over the last applied directory's members (W0 with none), not u x W0; it fires on the transition only (one per episode); Heard drops an unstarted cut round and ends a cut backoff, a round in flight runs to its end. Proposed for the design check, not built.
- Round 4, F3 (fixed): "every target answered `ca`" is not "this node is cut": a member past its leaf's validity answers `ca` too (consensus's join client chains the member to a pinned CA on its clock). The class: a `ca` answer read as a CA mismatch. Sites: cert_renewal.cc's round (the only reader of JoinFault::ca, `out.ca` at :75 counts it); fixed so a root voter hearing no leader takes the copy path, warning kept; a non-voter still backs off at the cap. Test: cold-trusting (fails without it, the mutant `cold-all-ca-first`).
- Round 4: partitions are a SIGSTOP of the root leader (every link to it ends, it runs on once resumed, deposed) rather than a link-drop switch: no switch exists in Xapiand, and consensus is not this quest's to edit. Healed once a running node answers `cluster ca` as leader (N10).
- Round 4: crash-save kills at holds on each write boundary (erased, published, save, saved) instead of time offsets: deterministic, and every boundary between two of the node's identity files is a point.
- Round 4: the cold case is two cases, cold-trusting and cold-resigning (each under ctest's 400 s), 3 nodes, a 30 s lifetime.
- Round 4: rotate-stall's window runs from the save's release to the stream's answer plus 1 s (consensus logs no redial line); the generation 2 run rotates the shard's leader, generation 3 the sender, in one cluster.

- F1 round, the class: "Xapiand code on a loop thread leaves the OpenSSL error queue as it found it". Sites checked: `issuer_index` (fails by design on every non-issuer CA), `save_joined` (`chains_to` each CA), `pem_certificate`, `bundle_detail::certificates` (bundle_pins, split_bundle, read_bundle), `new_ca` (an operator file at the root's route), `valid_from`/`valid_until` (now through `pem_certificate`); `founder_record` (startup) and `sign_renewal` (a damaged record only) go through the scoped primitives. One test, `errors`, checks each site's failing path leaves the queue empty and an earlier error kept.
- F1 round: a bundle entry whose CA key does not decode is refused by the one decoder (record, directory, ca.pem), and `read_bundle`'s refusals say ca.pem "is damaged", as every state-file refusal does.

- Lead ruling (2026-12-24, journaled as the lead's), F4 cause 1, option (a): a node keeps the old CA in its trust until `drain_by` (30 s) after it applies settled, then writes [B]. The lifecycle row (settled x trust write) goes into the mechanism doc first. Reasons: Xapiand only, consensus's abort rule unchanged, settle still means every leaf is under B, and 30 s more trust in an erased-key CA fits the trusted-cluster model. Its test is rotate-stall's stream landing with `unverified` 0 at every generation. Cause 2: root-cause it with no settle holds before any fix (Next 1). Table at docs/mechanisms/ca-replace.md "The narrowing trust write (F4)"; added rows of my own: the first directory after start narrows at once, and a replacing bundle supersedes a pending narrow.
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
