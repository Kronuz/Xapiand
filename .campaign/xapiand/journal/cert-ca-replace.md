# cert-ca-replace: journal

State: waiting on jobs 261227-091014-56a765 261227-091022-b0cdbf 261227-091030-071b3d 261227-091041-81615c 261227-091046-290a87 261227-091113-70c74b 261227-091113-3935e7 261227-091114-d9af36 261227-091114-7e66c7 261227-091115-a927d0 261227-091124-7cb8e6 261227-091215-e7fcf8
Quest: .campaign/xapiand/quests/cert-ca-replace.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 13, correctness review (CHANGES at 1a52ffe93), fixes at 5bf6a930f, master merged at 3354f48a6 (campaign files only):
  - C1 (blocking): CaDriver's clock belongs to one term, named by its `full_at` (`term()`: `full_at` while `leads()`, else none). The record callback decides only if `term()` still equals the term that issued the read (ca_replace.cc tick's callback); a tick whose term differs from `term_` (off the lead, or re-elected between ticks) clears the clock first (`forget()`); `committed()` stamps `term_`. Class: "the driver acts only on a guard true when it acts". Sites: (1) the record callback's decide (the review's probe), (2) the same callback's `observe` start, `full` captured at the tick (a re-election during the read moves it), (3) the clock kept across a re-election between two ticks (no tick saw `!leads`: the old term's start, progress and `signed_` survived), (4) the advance callback: `committed(*after)` records a commit that happened, and the step's start is its answer time, which only lengthens the step; no decision, unchanged. Tests: unit `driver`'s `driver_terms`, one row per site 1-3 (advances 0 after the lead moved; advances 0, no read before the new `full_at`, `known` false after a re-election mid-read; `start` = the new term's `full_at` after a re-election between ticks). Mutants: record-guard-r13 c6c06cfe5 (FAIL :849, :859), tick-term-r13 90dcd32f4 (FAIL :862, :875), both checked locally.
  - C2: `read_ca_file` returns `CaRead{file, refusal}`: `open(O_RDONLY|O_NONBLOCK|O_CLOEXEC)`, `fstat` S_ISREG, read capped at `ca_file_cap` (64 KiB); refusals `<path> does not read`, `is not a regular file`, `is larger than 64 KiB`, answered 400 by server.cc. Unit `newca`: missing, a directory, /dev/zero, a FIFO with no writer, cap + 1 refused; exactly the cap read. Allowlist row 114 re-anchored (5 hits); async_check --strict clean.
  - C4: live reads each running node's `--local` once; a node that does not answer fails the check by name.
  - C3: unchanged (the lead's ruling).

## Next
1. Round 13 evidence at 3354f48a6: driver_terms and its two mutants, the C2 units, slow-stream and rotate-stall, the suite (Evidence, round 13).
2. The lead's `campaign accept cert-ca-replace correctness --confirm C1=<suite job>`.

## Blocked on

**D17: answered by the owner, D236 (2026-12-27), option 1**: A1 states the limit (a call started with more than `drain_by` left at a rotation is aborted and its client retries); `drain_by` stays 30 s. `slow-stream` is its test (Doing, round 11). Closed; the analysis below is kept for the record.

**File set (the lead's)**: this branch edits CMakeLists.txt (the consensus pin) and tests/cluster/test_root_pin_index.cc (the record's `cas`), which the quest's 12-25 Decisions return to this set once indexing-allocations lands (landed), and now harness/async_allowlist.tsv (rows for this quest's own blocking-call hits; CI's async_check --strict fails without them). Recommendation: widen the set with the three.

**F4 cause 2**: master's, closed by log-full-turn (Xapiand:48b4bec4e), merged at 322e33ee5 (the lead's converge ruling 2026-12-25; architecture review Xapiand:df3abb825). The round-7 attribution chain is this journal's Blocked on at da623a20e and the f4c2 scratch logs; its two fix candidates were unproven and are dropped.

**root-pin-index's rate**: landed; per_member set (Rulings).

**Consensus hardening**: landed in consensus 2aa14c6 (`ERR_clear_error()` before each SSL call in Connection), pinned at 4ad153c22.

Edits outside the file set, built ahead as assigned (the lead widens the set when indexing-throughput and root-write-not-leader land): step 1's `CMakeLists.txt` (the consensus pin), `src/cluster/membership_root.h`/`.cc` (step 3 adds `ca_begin`, `ca_advance` and the mint refusal mid-replacement), `tests/cluster/test_cluster_node.cc` (one line; F1 round: state_files' undecodable block); `tests/cluster/CMakeLists.txt` (step 1's target; step 2 adds `rules trust renewal`, step 3 `driver newca` and the `cluster_ca_replace_process_*` cases, F1 round `errors`).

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
| A1 | at code 10f7e8548: ca_replace units 261227-033429-615f00; live, live-file 261227-033431-9c74d3; stall-control, retry-rule, slow-stream (D236) 261227-033433-c4b03f; rotate-stall x2 261227-033614-8e0696; suite (build-test) 261227-050406-0346a5; fails without: 261227-033446-34db1d, 261227-033450-12a673, 261227-033454-0e6b60, 261227-033458-9b7b35, 261227-033502-277ff4, 261227-033506-d1fab3, 261227-033510-8fb842, 261227-033514-cf7d30, 261227-033518-212115, 261227-033522-25a447, 261227-033526-a222cf, 261227-033530-890dcb |
| A2 | 261227-033435-86fbc3 (unit cut, blip, down-during, down-before, late-save, at code 10f7e8548); fails without: 261227-033534-d5ed3b, 261227-033538-f2ed19, 261227-033542-daab6a, 261227-061555-4cc8e2 (late-save at save-due-from-r: 3 FAIL lines, settled at the deadline with node3 under A, signed 1) |
| A3 | 261227-033437-545e1c, 261227-033440-0cbc82, 261227-033442-458aee; fails without: 261227-033550-0c3c61, 261227-033553-9a4b27, 261227-033557-137db8 |
| A4 | docs/mechanisms/ca-replace.md (the bundle, the node, the driver, the routes, the kill points, the failure rows), at fe1ed57ed |

Round 13, queued at 1102327cd (code 3354f48a6 = 5bf6a930f plus master's campaign files), pending: A1 261227-091014-56a765 (ca_replace units: driver_terms for C1, newca's read_ca_file refusals for C2), 261227-091041-81615c (slow-stream), 261227-091113-70c74b (rotate-stall x2, rerun of 0207e5), 261227-091046-290a87 (live, live-file: C4), 261227-091124-7cb8e6 (campaign verify build-test, the suite); A1 fails-without 261227-091022-b0cdbf (driver at record-guard-r13 c6c06cfe5), 261227-091030-071b3d (driver at tick-term-r13 90dcd32f4); A2 261227-091113-3935e7 (rerun of 2356b6); A3 261227-091114-d9af36, 261227-091114-7e66c7, 261227-091115-a927d0 (reruns of c2dcd7, 3452ee, 0ac9b6): ca_replace.cc's driver changed, so every process case that drives a replacement runs again. stall-control 261227-091215-e7fcf8 (rerun of a77bab, the control; the driver ticks there too). Review probe jobs 261227-085358-9a8b31 (failed at 1a52ffe93: C1 shown) and 261227-082001-d96453 (timeout, the probe's own bug) are the reviewer's.

Round 12, queued at 662de5d77 (code 1a52ffe93), pending: A1 261227-070641-4a6518 (slow-stream), 261227-070647-0207e5 (rotate-stall x2, per-generation p99, drops, outside printed), 261227-070657-a77bab (stall-control, the control), 261227-070704-36eef5 (campaign verify build-test, the suite), 261227-070909-fa1823 (ca_replace units, rerun of 615f00), 261227-070909-930033 (live, live-file, rerun of 9c74d3); A1 fails-without 261227-070645-cdc274 (slow-stream at drain-by-long-r12 82d746027), 261227-070651-727ebe (rotate-stall at stall-drain-5s-r12 c64b79d5c), 261227-070655-389e3e (rotate-stall at settle-on-reports-r12 99ad6e470); A2 261227-070909-2356b6 (rerun of 86fbc3); A3 261227-070910-c2dcd7, 261227-070910-3452ee, 261227-070910-0ac9b6 (reruns of 545e1c, 0cbc82, 458aee). The table above is round 11's at code 10f7e8548; retry-rule (c4b03f's third case) and its mutant 25a447 leave A1's row. The earlier unit and A3 fails-without jobs (34db1d to 25a447 but 25a447, d5ed3b, f2ed19, daab6a, 4cc8e2, 0c3c61, 9a4b27, 137db8) revert product code that round 12 did not change. A record-read 503 in any measured stream fails its job; it is attributed to A9 by its message and waived by the lead, never resent.

Round 11 results (code 10f7e8548): every job above passed; each A1/A3 mutant and the three A2 cut mutants failed with FAIL lines. **Equivalent, dropped from the table:** 261227-033546-c9b93e passed at `late-save-arm-at-r-r11` (81903350d): it deletes cert_renewal.cc:509, and :524 in the same handler re-runs the invariant on the saved leaf (Doing, round 11 follow-up); its replacement is 261227-061555-4cc8e2 at save-due-from-r. Of the other late-save-era mutants (stall-drain-5s, cold-all-ca-first, cut by the same round) none deletes one of the redundant evaluate calls, and both failed (890dcb, 137db8); the one other r11 mutant that deletes a re-check, cut-edge-only (evaluate's `cut()`), failed (d5ed3b), so none is affected. Suite: 261227-050406-0346a5 passed at 0af38bfe8 (code 10f7e8548). Two earlier runs at the same code failed on known flakes, neither repeated: 261227-033619-d6b746 (stall-control's two streams 503 not_leader, a load flake: stall-control passed alone in c4b03f and inside the suite in 6fa518; stop_quorum_frozen, a known load flake) and 261227-044049-6fa518 (cluster_root_close_in_flight, on the hunt list, hunt.md:830).

Rounds 1-7's evidence paragraphs (local runs, probes, F2/F4 diagnostics) are in cert-ca-replace-history.md.

## Messages

- msg-1 (duplicate-boot-clock edits test_membership.cc): this branch never edited tests/cluster/test_membership.cc (`git diff master --stat` empty there at fcd899e50); nothing changed.
- msg-2 (F1 cause 2 is consensus-graceful-close): done; the pin went to 2aa14c6 (4ad153c22) and then 9093b49 (8fe3d75e1); K3-K6, rotate-stall, late-save, crash-save, partition, cold and the renewal-rate measurement were built meanwhile (Doing, rounds 4-6); state_files' failure fixed in the F1 round.
- msg-4 (node.* and tests/cluster/CMakeLists.txt to stop-registry-task): it landed and master is merged; the edits stayed on this branch and the files are back in the set.
- msg-5 (D9 ruling): done in rounds 5-7: the cut cell fires once per down episode at the first moment the whole condition holds; unit `cut` and its pending-round variant; mutant `cut-edge-only` 1d4bda28e (its `--fails-without` is in Next 4).
- msg-6 (renewal rate to root-pin-index): done in round 6: test_ca_replace_rate.cc dropped at the merge, `per_member` 1.1 ms from the indexed rate (Rulings, round 6).

- Lead's message (2026-12-25, design re-check rulings D16, D17, N29, no id): D16 done (016921c78, Doing round 10), N29 and N30 done, D17 stopped at the bound (Blocked on, 4103 s); decider and A1 round queued at 016921c78.

- Lead's ruling (2026-12-25, record-read 503, no id): done at d40379329 (Doing, round 9); attribution to A9 accepted; schemas_lru.cc untouched; decider rerun at the new head. The "For the lead" item is closed by it.
- Lead's message (2026-12-25, stall-control 1d95d1, no id): attributed to A9 with evidence (Evidence, round 9); loaded-suite-flakes' note read, its files untouched.

- Lead's resume (2026-12-25, converge ruling, no id): merged (Doing, round 8); rotate-stall and the control queued as jobs at the merged head; A9 re-cached in the test, not fixed; evidence round after their result.

- Lead's message (2026-12-24, architecture ruling, no id): done in order. 1. The node-side narrow was never committed; the worktree draft is reverted (scratch patch only). 2. docs/design/ca-replace.md's settle sentence corrected, plus its two other settle-timing claims (the step table row and "Keep the old"); the mechanisms note's F4 section is the clause with its failure row (a member judged down). 3. The clause, unit `driver` rows, mutant `settle-on-reports`, switch XAPIAND_CLUSTER_CA_DRAINED_MS (5 s for every case but live, live-file, rotate-stall). 4. rotate-stall with no settle hold and the gates: fails on cause 2, which is a group leader's rotation with a call in flight at generation 2 (and the sender's at 3): stopped and Blocked on. `--for` jobs wait for the lead's ruling.
- msg-8 (key-check mutant survived): the state_files damage (one base64 character) fails d2i_X509 before the key check, so the check went unexercised. Unit `bundle` gains a CA whose point is moved off the curve (it parses, its key does not decode): refused naming ca.pem; at the mutant it fails (:316). Mutant re-cut at head as key-check-head (eafe4ab1b); its `--fails-without` job waits for ready for review.

- msg-9 (rotate-stall's stream 504 aborted at both rotations, a not_leader write: cause 2 or new?): reproduced at consensus 2aa14c6. The load's not_leader refusals are gone (0 of 2280), so cause 2 is closed for the load. The stream still fails, from a new cause: F4 cause 1 (the settle's trust write aborts the draining link, `unverified` 0 -> 1 at the abort). Cause 2, a not_leader at a rotation, is still open. Open findings has F4; cause 1 is ruled (a) by the lead, and cause 2 is Next 1.
- msg-7 (crash-K5's pair check failed at 6605e33cf): crash-K5 passed at 4ad153c22 (consensus 2aa14c6) locally, pair check 11 samples, one run; probe 261224-090753-089e16 repeats it. Not attributed: one pass does not prove the cause was cause 2.
- msg-8 (key-check mutant survived): not done this session (assigned the pin step only); Next 1 carries it.

## Result

Design round: docs/design/ca-replace.md revision 3 (D1-D13, the Renewal invariant and its start cells, the renewal-rate measurement plan, the rotation-stall report, the consensus quest brief with C1-C11, kill points, failure rows, tests, file set). No measurement made.

## Rulings I made

- Round 12: `record_retry` becomes `a9`, a check-message attribution only (no branch reads it): the ruling asks the case's message to name A9, which needs the 503's text. N31 is moot (no void record); N32 and N33 are product nits, left unchanged as the ruling holds product code.

- Round 7: unit `cut`'s fix is in Renewal itself: `wait()` numbers each wait and an expiry queued before a later wait does nothing (cert_renewal.cc wait). The class: "a timer handler acts on a superseded arm". Sites checked: `timer_` (fixed), `trust_timer_` (write_trust cancels and re-arms only after a failed write; its handler calls write_trust, which returns while a write runs; a stale one writes the held bundle once more, the same bytes), `hold_timer_` (test builds only; its handler checks state saving). One value test: D9's block on the 1 ms recheck harness.
- Round 7: the harness runs the Renewal on the frozen clock (recheck 1 ms) and waits for states, not real time; the 20 ms W (`small`) and the Harness floor argument are gone, W is the 10 min floor.
- Round 7: F4 cause 2 diagnosis used local patches to consensus (.deps, lane dump every 500 ms, drain/pending/abort lines) and Xapiand (body pause, propose, checkpoint, turn holders by std::source_location); kept as .scratch/xapiand/cert-ca-replace/f4c2/*.patch, not committed.

- Round 11 follow-up: late-save's mutant is cut at the save's invariant event (true_since_ from R), not at an evaluate call: three paths re-run the invariant after a save (:524, :509's reload callback, each newer directory), so deleting any one is equivalent.
- Round 11: `slow-stream` is registered in CTest now that D236 rules what it checks (the abort, no blob, rotate_aborted 1 at the receiver, the retry landing). Its retry runs at once after the 504 (a client's retry), at the same pace, inside the generation unit: a record-read 503 on it voids the generation as D16 does.
- Round 11: the operator's `--ca` file is read on the control socket's thread (server.cc, `read_ca_file`), not in `new_ca` on the home loop; an unreadable file is refused there as `<path> does not read` (400), before any hold or loop. The class: "no loop reads a file for the CA replacement"; sites: `new_ca` (moved), `ca_held`/`ca_at` (test builds only, `ca-hold` absent unless a test writes it; allowlisted with the switch named), `ca_wait` (writer thread; body compiled under the switch), `read_bundle`/`save_trust` (start thread, writer thread), `Node::ca_local` (socket thread, 2 s bounded waits).
- Round 10: a voided rotate-stall generation still waits for its settle (checked) so the rerun's replacement can start; its load calls stay in the case's no-refusal check, and the rerun's in-window set is its own.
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
