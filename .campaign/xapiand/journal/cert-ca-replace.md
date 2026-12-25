# cert-ca-replace: journal

State: waiting on jobs 261225-163729-1d95d1 261225-163731-9769f7 (stall-control and rotate-stall x2 at 8fe3d75e1, consensus 9093b49: the converge ruling's decider)
Quest: .campaign/xapiand/quests/cert-ca-replace.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 7 (lead's resume, attribution first): F4 cause 2 attributed with diagnostic builds and a no-rotation control (Blocked on); unit `cut` root-caused on the fake clock and fixed in Renewal (211152cb9), mutant `stale-expiry` df779ac64.
- Round 8 (lead's converge ruling 2026-12-25): merged origin/master at 322e33ee5 (log-full-turn; one conflict in tests/cluster/CMakeLists.txt, both sides kept: this quest's process cases and master's stop_quorum); the consensus pin edit in CMakeLists.txt stays until indexing-allocations lands. d5dc0c700: the no-rotation control as case `stall-control` (the review's section 3), rotate-stall's setup shared, and a write at both ends before each stream (A9 re-cache, master's).
- Round 9 (consensus-make-before-break landed, consensus:9093b49): decider at d5dc0c700 (consensus 2aa14c6): stall-control 03b6db passed; rotate-stall 606c5e failed, exit 8, on its first of two runs (3 checks; below under Evidence). Merged origin/master at 04dd0a1a4 (no conflict); 8fe3d75e1 pins consensus 9093b49 (CMakeLists.txt's consensus line only; the change is transport-internal, identity.cc already calls c9620a7's ct::join, so no source change). Decider queued again at 8fe3d75e1: 261225-163729-1d95d1, 261225-163731-9769f7.
## Next
1. **The converge ruling's decider** (lead, 2026-12-25), rerun at consensus 9093b49: jobs 261225-163729-1d95d1 (stall-control) and 261225-163731-9769f7 (rotate-stall twice) at 8fe3d75e1 (606c5e at d5dc0c700 failed, Evidence round 9). Both pass: refill docs/perf/ca-replace-rotation-stall.md (in-window p99 for N16's trigger), rewrite docs/mechanisms/ca-replace.md's Control-close row from the not_leader count, then steps 2-4 and `campaign verify`. rotate-stall fails: root-cause it with file:line before any change (lead, 2026-12-25), the cause in this journal.
2. At ready for review: unit `driver` `--for A1` and `--fails-without` at `settle-on-reports` (0b747b4f0); unit `bundle` `--fails-without` at `key-check-head` (eafe4ab1b); rotate-stall `--for A1` and `--fails-without` at `settle-on-reports` (that mutant's rotate-stall failure must show `unverified` above 0).
3. Mutants not built yet, the driver's, each a one-line change in `CaClock::decide` (ca_replace.cc:48-74) that unit `driver` catches: trusting counts up members only (`if (!m.up) continue;` in the trusting loop; fails test_ca_replace.cc:795-796), settle without `signed` (settle once `drained` passed with members behind; fails :819-820), deadline from the step's start (`now - start_ >= resigning`; fails :821). Cut them on the head once it settles after Next 1. Built, with their jobs once `--for` is allowed: `cut-edge-only` 1d4bda28e, `cut-kept` 2ae4992aa, `cut-no-leaf-check` e5d773b4d (unit `cut`, A2); `cut-ignored` 8c05358ac (partition-through-settle, A3); `qlt-cut-kept` eeb9bf525 (quorum-loss-trusting, A3); `late-save-arm-at-r`, `cold-all-ca-first`, `stall-drain-5s` (after item 1), `issuer-errors` 09536e7cf, step 2's fd7e85c50, 6cc5e2dfa, 9c01f86de.
4. At ready for review: A1 `live`, `live-file`, `rotate-stall`; A2 `blip`, `down-during`, `down-before`, `late-save`; A3 `crash-K1`..`K6`, `crash-save`, `partition-K3/K5`, `partition-through-settle`, `quorum-loss-trusting`, `cold-trusting/-resigning` with `--for`, and each mutant `--fails-without` (`--build "<the probe's cmake line> && cmake --build build -j4 --target xapiand xapiand_cluster_test_ca_replace"`, `--cpus 4`).

## Blocked on

**F4 cause 2**: master's, closed by log-full-turn (Xapiand:48b4bec4e), merged at 322e33ee5 (the lead's converge ruling 2026-12-25; architecture review Xapiand:df3abb825). The round-7 attribution chain is this journal's Blocked on at da623a20e and the f4c2 scratch logs; its two fix candidates were unproven and are dropped.

**root-pin-index's rate**: landed; per_member set (Rulings).

**Consensus hardening**: landed in consensus 2aa14c6 (`ERR_clear_error()` before each SSL call in Connection), pinned at 4ad153c22.

Edits outside the file set, built ahead as assigned (the lead widens the set when indexing-throughput and root-write-not-leader land): step 1's `CMakeLists.txt` (the consensus pin), `src/cluster/membership_root.h`/`.cc` (step 3 adds `ca_begin`, `ca_advance` and the mint refusal mid-replacement), `tests/cluster/test_cluster_node.cc` (one line; F1 round: state_files' undecodable block); `tests/cluster/CMakeLists.txt` (step 1's target; step 2 adds `rules trust renewal`, step 3 `driver newca` and the `cluster_ca_replace_process_*` cases, F1 round `errors`).

**For the lead (not blocking the jobs)**: the record-read 503 (A9, master's, schemas_lru.cc:396) fails stall-control and rotate-stall intermittently under load at every pin. Options: (a) both cases resend a stream answered 503 with Retry-After from the record read, once, and report it; rotate-stall's resend no longer crosses the rotation, so the generation reruns instead; (b) keep single-send and attribute each such run to A9 with its message (today's practice); (c) wait for request-deadline's A9 fix. Recommendation (a) for stall-control, (b) for rotate-stall until A9 lands.

## Open findings

**F4 (rotate-stall's stream does not survive a rotation).** Cause 1 closed by the driver's clause (settle waits drain_by + one handshake, 35 s, after the last progress): `unverified` 0 at every node before each generation and across each settle, in all three clean runs. Cause 2 master's, closed by log-full-turn (merged at 322e33ee5); the merged head's rotate-stall and stall-control decide F4 (Next 1).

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

Round 9, stall-control 261225-163729-1d95d1 at 8fe3d75e1 (consensus 9093b49, no rotation) FAILED, 2 checks: stream 1 204 in 13.2 s and read back; stream 2 (node2 -> node1, the leader) 503 "The root's record of 'stall' is not available; try again shortly" with `Retry-After: 1` after 13.5 s (Response-Time 13.513), then its read 404; the load 0 of 390 refused. Attribution (the lead's message on 1d95d1): **not 9093b49's; the same 503 class at older pins, master's request-deadline A9.** Evidence: (1) the message is master's record read, src/database/schemas_lru.cc:396 (`record_schema`, the record not present; unchanged on this branch, `git diff origin/master` empty there), answered after the body under a deadline that counts the upload (13.5 s ~ the 12 s pace); (2) the identical 503 at old pins: the architecture review's no-rotation control at log-full-turn's build (master's consensus, no CA code), .scratch/xapiand/review-cert-ca-replace-architecture/nostall-lft.log stream 1 (12.0 s), and 606c5e at consensus 2aa14c6, generation 2 (12.56 s); a job-store search of 12-24/12-25 logs finds it only in 606c5e and 1d95d1; (3) stall-control rotates nothing, so 9093b49's make-before-break path does not run; (4) at old pins it is intermittent: 03b6db (2aa14c6) passed both streams, nostall-lft2/3 passed all four, the design probe 261225-104247-87c8cf (d5dc0c700) landed both streams. The `recache` write at both ends 2 s before each stream (test_ca_replace.py:1248-1258) does not prevent it: a notice can still arrive inside the 12 s upload. Matches loaded-suite-flakes' H3 (a cached record dropped before the measured request's read, as schema_deadline's `The root's record of 'd0' is not available`) under a loaded host (the lead: load ~14; `uptime` 16:53 load 10.9-12.1). The test sends the stream once and checks any non-2xx as a failure: put_streamed (test_ca_replace.py:1132-1160) does not retry a 503 carrying Retry-After, nor does the stall-control check (:1274-1276). Not changed: in rotate-stall a resend would land after the rotation and void what the check proves, so whether a Retry-After 503 from the record read is resent (stall-control) or attributed per run (rotate-stall) changes what the gate accepts: the lead's call (For the lead, below).

Round 9, decider at d5dc0c700 (consensus 2aa14c6, break-before-make): stall-control 261225-100508-03b6db passed. rotate-stall 261225-100509-606c5e failed exit 8 on run 1 of 2, 3 checks: (1) generation 2 (node3, the /stall/ leader, rotates; node2 sends) the 64 MiB stream answered 503 "The root's record of 'stall' is not available" after 12.56 s, node2 having gone up -> suspect -> down at 10:34:53 mid-stream (back up 10:35:03); (2) its blob 404; (3) 2 of 1658 load calls refused, both writes at node3 503 `shard rpc: not_leader: 2` (10:34:52.7 in generation 2, 10:35:54.4 in generation 3, node2 down again 10:35:55). Generation 3 (node2 rotates and sends) passed: stream 204, blob 200. rotate_aborted 0 and unverified 0 at every node in both. In-window p99 7.04 s (gen 2, 28 calls) and 7.31 s (gen 3, 29 calls) against 0.21 s outside: above N16's 1 s, the make-before-break trigger, now 9093b49. Also unjournaled until now: 261225-104247-87c8cf (the design reviewer's probe, rotate-stall once at d5dc0c700 with node logs kept) failed; the reviewer's.

Round 7, unit `cut` (local, quiet light, worktree build): at 211152cb9's code 72 checks pass, 5 of 5 runs (f4c2/cut1-5.log); with the harness change alone (head's cert_renewal) 3 of 3 runs fail at :654, D9's block (the stale expiry). Mutants at the new test: `cut-edge-only` fails :654, :669; `cut-kept` :635, :640, :726, :727, :756, :757; `cut-no-leaf-check` :678, :683 (f4c2/mut-*.log). Probes (no `--for`): 261224-105751-c519de at 211152cb9, every ca_replace unit case `--repeat until-fail:10`; 261224-105752-614386 at mutant `stale-expiry` df779ac64 (branch mutant/xapiand/cert-ca-replace/stale-expiry), unit `cut`, expected to fail at :654.

Round 7, F4 cause 2 (local, quiet light, diagnostic builds, logs .scratch/xapiand/cert-ca-replace/f4c2/): rotate-stall.log (first run: gen 2 503 `not_leader: 1`, gen 3 504 at 31.2 s, rotate_aborted node2 1), rotate-stall2.log (both 504, 31.8 s and 31.6 s, rotate_aborted node2 1, node3 1), nostall.log and nostall2.log (no rotation: 504 `timed_out` 72.0 s, then 503 turn not in time 62.3 s); node logs under each run dir. Read consensus-drain-feed's Attribution: its five stream cases at consensus:8448965 agree, a draining link carries a started stream.

Round 6 (local, quiet light, worktree build at 514dbff43's code; logs .scratch/xapiand/cert-ca-replace/f4/): every ca_replace unit case passes (driver 32, cut 62 over 20 runs, bundle 13 after the msg-8 row); merge: cluster_root_pin_index_* and root_admit_rate_smoke pass, cert_renewal's pass. Mutant `settle-on-reports` (0b747b4f0): unit driver 4 of 32 FAILED (:792, :795, :805, :807). Mutant key-check at head (eafe4ab1b's change): unit bundle FAILED at :316. rotate-stall, no settle hold: rotate-stall.log and rotate-stall2.log (both ends rotated in generation 2: the sender renewed 130 ms after the held shard leader; 503 `not_leader: 1` at the receiver's, 504 at the sender's; unverified gates pass); rotate-stall3.log after the one-end fix (3073ab9f8's successor): both generations 504 `aborted` at drain_by, unverified 0 across each settle, the load 0 refused, rotate_aborted node2 1 and node3 1. Kept run dir: f4/ca_replace.rotate-stall.tteezt9d.

Round 6 probe jobs (no `--for`; State blocked): 261224-095710-5cb19c at f7562a3d2 (every ca_replace unit case, root_pin_index's, the admit smoke, process live and rotate-stall; rotate-stall expected to fail on F4 cause 2); 261224-095720-e19d29 at settle-on-reports 0b747b4f0 (unit driver, expected to fail); 261224-095723-503bed at key-check-head eafe4ab1b (unit bundle, expected to fail). Superseded, not cancelled by me: 261224-090753-089e16 (pin round probe at 4ad153c22).

Pin round (local, quiet light, worktree build at 4ad153c22, consensus 2aa14c6; logs .scratch/xapiand/cert-ca-replace/gc/): `live` OK, 42 checks, 0 of 720 calls refused during the replacement (14 warm-up refusals before it, cleared by the quiet period), pair check 22 samples; `live-file` OK, 42 checks, 0 of 808, 24 samples; `crash-K5` OK, pair check 11 samples (one run; msg-7's failure did not recur); `rotate-stall` FAILED 4 checks, the stream 504 `aborted` at both generations and the blob 404, the load 0 of 2280 refused, `rotate_aborted` 0 (docs/perf/ca-replace-rotation-stall.md). Diagnostics with patched copies of the test (gc/diag_hold_settle.py, gc/diag_stats.py): F4 under Open findings.

Pin round probe (queued, no `--for`): 261224-090753-089e16 at 4ad153c22, ctest `cluster_ca_replace_process_(live|live-file|rotate-stall|crash-K5)`; rotate-stall expected to fail on F4.

Round 5 (local, quiet light, worktree build at 413077a5a's code; logs .scratch/xapiand/cert-ca-replace/qlt/): unit `cut` 62 checks passed (cut2.log). `quorum-loss-trusting` passed (qlt2.log, 37 checks): healed 90.1 s after the stop (rounds to SIGSTOPped voters run to the 10 s exchange bound), node4's retry due 8.0 s after the heal and dropped; settled under B; no renewal after settle; pair check 164 samples. Report: renewals under A while trusting node3 1 (the running voter, from its copy), others 0; rounds in flight at the heal none; one cut episode per node. At the mutant (cut-kept applied, qlt-cut-kept.log): FAIL "node4 renews no more after the heal" (1 renewal, 0 episodes); renewals under A 1 at every node.

Round 5 probe (queued, no `--for`): 261223-224831-492d3b at 9b7fbaaa3 (413077a5a's code), ctest `cluster_ca_replace_(cut|process_quorum-loss-trusting)`. Tried and held by the tool while State is blocked: `--for A3` quorum-loss-trusting at the head and `--for A3 --fails-without` at `qlt-cut-kept` ("set State ready for review"); no `--force`.

Renewal rate (done, no `--for`): 261223-213635-0a6916 at 84867f733, the bound; docs/perf/ca-replace-renewal-rate.md holds its table.

F2 process case (local, quiet light, worktree build at this commit's code; rate/partition-through-settle.log): `partition-through-settle` passed: node1 SIGSTOPped at trusting 73.0 s while the others settled under B; resumed cut, it renewed under B 1.3 s after the resume, loaded [B], same pid, no `duplicate`; every node's file checks. Before the cell the same shape never healed (r4/f2-paused-through-settle.log, 96 s).

F2 jobs (queued at 84867f733, no `--for`): 261223-213602-349216, the probe of every ca_replace unit case (`cut` new), cert_renewal's, and the rate bench's smoke; 261223-213635-0a6916, the renewal-rate measurement (strict, Release, N 1k/10k/100k; docs/perf/ca-replace-renewal-rate.md waits on it). Mutants built locally at 84867f733's code (rate/mutants.log): `cut-edge-only` (1d4bda28e) `cut` 2 of 31 FAILED (:602, :617, the D9 blocks), `cut-kept` (2ae4992aa) 4 FAILED (:583, :588, :675, :676), `cut-no-leaf-check` (e5d773b4d) 4 FAILED (:626, :631); head 31 passed. Their `--for A2 --fails-without` jobs are held until ready for review (tried; the tool holds `--for` while State is working). `cut-ignored` (8c05358ac, node.cc) is for `partition-through-settle`.

## Messages

- Lead's resume (2026-12-25, converge ruling, no id): merged (Doing, round 8); rotate-stall and the control queued as jobs at the merged head; A9 re-cached in the test, not fixed; evidence round after their result.

- Lead's message (2026-12-24, architecture ruling, no id): done in order. 1. The node-side narrow was never committed; the worktree draft is reverted (scratch patch only). 2. docs/design/ca-replace.md's settle sentence corrected, plus its two other settle-timing claims (the step table row and "Keep the old"); the mechanisms note's F4 section is the clause with its failure row (a member judged down). 3. The clause, unit `driver` rows, mutant `settle-on-reports`, switch XAPIAND_CLUSTER_CA_DRAINED_MS (5 s for every case but live, live-file, rotate-stall). 4. rotate-stall with no settle hold and the gates: fails on cause 2, which is a group leader's rotation with a call in flight at generation 2 (and the sender's at 3): stopped and Blocked on. `--for` jobs wait for the lead's ruling.
- msg-8 (key-check mutant survived): the state_files damage (one base64 character) fails d2i_X509 before the key check, so the check went unexercised. Unit `bundle` gains a CA whose point is moved off the curve (it parses, its key does not decode): refused naming ca.pem; at the mutant it fails (:316). Mutant re-cut at head as key-check-head (eafe4ab1b); its `--fails-without` job waits for ready for review.

- msg-9 (rotate-stall's stream 504 aborted at both rotations, a not_leader write: cause 2 or new?): reproduced at consensus 2aa14c6. The load's not_leader refusals are gone (0 of 2280), so cause 2 is closed for the load. The stream still fails, from a new cause: F4 cause 1 (the settle's trust write aborts the draining link, `unverified` 0 -> 1 at the abort). Cause 2, a not_leader at a rotation, is still open. Open findings has F4; cause 1 is ruled (a) by the lead, and cause 2 is Next 1.
- msg-7 (crash-K5's pair check failed at 6605e33cf): crash-K5 passed at 4ad153c22 (consensus 2aa14c6) locally, pair check 11 samples, one run; probe 261224-090753-089e16 repeats it. Not attributed: one pass does not prove the cause was cause 2.
- msg-8 (key-check mutant survived): not done this session (assigned the pin step only); Next 1 carries it.

## Result

Design round: docs/design/ca-replace.md revision 3 (D1-D13, the Renewal invariant and its start cells, the renewal-rate measurement plan, the rotation-stall report, the consensus quest brief with C1-C11, kill points, failure rows, tests, file set). No measurement made.

## Rulings I made

- Round 7: unit `cut`'s fix is in Renewal itself: `wait()` numbers each wait and an expiry queued before a later wait does nothing (cert_renewal.cc wait). The class: "a timer handler acts on a superseded arm". Sites checked: `timer_` (fixed), `trust_timer_` (write_trust cancels and re-arms only after a failed write; its handler calls write_trust, which returns while a write runs; a stale one writes the held bundle once more, the same bytes), `hold_timer_` (test builds only; its handler checks state saving). One value test: D9's block on the 1 ms recheck harness.
- Round 7: the harness runs the Renewal on the frozen clock (recheck 1 ms) and waits for states, not real time; the 20 ms W (`small`) and the Harness floor argument are gone, W is the 10 min floor.
- Round 7: F4 cause 2 diagnosis used local patches to consensus (.deps, lane dump every 500 ms, drain/pending/abort lines) and Xapiand (body pause, propose, checkpoint, turn holders by std::source_location); kept as .scratch/xapiand/cert-ca-replace/f4c2/*.patch, not committed.

- Round 6: `per_member` = 1.1 ms. root-admit-rate.md's indexed renewal is 10.5 us at 100k (x86_64), but the issuer's signature, 538 us (this quest's bench, arm64), is now the larger per-renewal cost at the leader; r100k = 1 / 549 us = 1,823/s, c = 2 / r100k. Using the admission alone (21 us per member) would ask the leader for 10k renewals/s at 100k, five times its signing rate. Two hosts, TLS not included: an upper bound.
- Round 6: unit `cut`'s three 20 ms-W0 blocks start at [A] and get [B, A] from the trusting directory: start cell 2's round raced the real-time timer (6 of 16 runs failed); the loaded state is the same.
- Round 6: msg-8's row is in unit `bundle` (my file set), not state_files (test_cluster_node.cc is outside it): the decoder is the one site.
- Round 6: rotate-stall waits until every node but the held one reports signed = G before streaming, so one end rotates per window.
- Round 6: master's test_root_pin_index.cc founds with a real CA (cas, ca_generation): the merge needs it to build; minting decodes the record's CA.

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
