# cert-ca-replace: journal

State: ready for review at 1a52ffe93
Quest: .campaign/xapiand/quests/cert-ca-replace.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 11 (D236, owner 2026-12-27, answers D17 with option 1; A1 now states the limit): merged master at fcd899e50 (one conflict, CMakeLists.txt: master's strata b0d2321f, this branch's consensus 9093b49; strata b0d2321f pins consensus f6bc278 as 153f0d02 did, an ancestor of both). No derivation of drain_by was ever built (checked: no STORED_UPLOAD_LIMIT or 4103 in the branch's src/tests diff), so nothing dropped. `slow-stream` now asserts D236 (`aborts`): the paced stream answers 504 `aborted`, leaves no blob, counts rotate_aborted 1 at the receiver (0 elsewhere), and the client's one retry of the same stream lands and reads back; registered in CTest. Docs: mechanism note's Link rotation paragraph, failure row, tests paragraph; perf note's "The limit" section and a8ca8a's four rows; the design's failure row. CI at 5c4b66424 failed on async_check --strict (this branch's 18 unclassified hits and 4 rows over count): `new_ca` read the operator's `--ca` file on the home loop (inside cluster_record's callback), now `read_ca_file` on the control socket's thread (server.cc) and `new_ca` takes the bytes (`CaFile`); ca_wait's body compiled under XAPIAND_CLUSTER_TEST_SWITCHES; rows for the rest in harness/async_allowlist.tsv (outside the file set: Blocked on). Local: async_check --strict and --strict --owed exit 0.
- Round 11 follow-up (lead's task, 2026-12-27: late-save passed at its mutant, c9b93e): case (a), the mutant is equivalent. `late-save-arm-at-r-r11` (81903350d) deletes the reload callback's `evaluate` (cert_renewal.cc:509), but Renewal::save's home handler runs `evaluate(options_.now())` itself at cert_renewal.cc:524, right after `arm(tls)` (:519) and in the same handler, before the reload's callback: the invariant (:212-228) sees the new leaf_ (:517, under A) against the applied resigning bundle and waits at true_since_ + due (true_since_ reset by the save, :518), due < W (10 s floor), inside the 20 s resigning deadline. The callback's evaluate only re-runs that with the loaded bundle, which the invariant does not read (only cut() reads loaded_bundle_, and late-save's victim is never down). A third path: each newer directory's trust() (node.cc:259 -> cert_renewal.cc:202) evaluates again at the same step, keeping true_since_. Line 524 was there when e901804ab was cut (95267128d, 2026-12-23 17:34, before e901804ab at 20:43; e901804ab^ has it), so that mutant was equivalent from its cut; no job at e901804ab is on record (the jobs directory and journal history hold none), only Next's claim "late-save fails". New mutant at the carrier, `save-due-from-r` a3257c976 (branch mutant/xapiand/cert-ca-replace/save-due-from-r, plumbing): the save starts the invariant's clock at the new leaf's R (`true_since_ = times_->renew` after `arm`, in place of the reset), so every evaluate at that step (:524, :509, each directory's) arms at R. Local run (quiet light, worktree build, .scratch/xapiand/cert-ca-replace/late-save-mut.log): 4 FAIL lines, settled(B) committed at the resigning deadline 21.9 s after the save with node3's leaf under A, signed 1 (members row (True, 2, 1)), pair check broken. No code or test changed.

- Round 12 (converge ruling 4a5d9f030, architecture review 4d42bf69f): 71ab66c3c deletes the void-and-rerun rule from test_ca_replace.py: `record_retry`, `one_retry`, rotate-stall's `last` and both void branches, `report["voided"]`, `retry_summary`, the `retry-rule` case and its CTest entry; local mutant branches no-unit-retry and no-unit-retry-r11 deleted. Each case runs only its parameters' generations (rotate-stall 2 and 3, slow-stream 2), each measured stream sent once; a non-2xx fails at once, and the check message names a record-read 503 (`a9`, the `record_schema` text with Retry-After) as request-deadline's A9 with its Retry-After and cache drops. slow-stream's client retry goes through `tcp.resent`. N34: `stall_leader` finds /stall/'s leader at each generation (the receiver to rotate) and before each stream; the sender holds no copy, so it is fixed. Site 3: `outside` is one case-wide set, the calls in no generation's stream span (`report["outside"]`). Docs: mechanism note's F4 tests paragraph, perf note's opening and outside definition, design's rotate-stall entry and the drain_by failure row. Merged master at 1a52ffe93 (clean; master's schemas_lru save reread, index_delete, sockstat parse). Mutants re-cut at 1a52ffe93 by plumbing: drain-by-long-r12 82d746027, stall-drain-5s-r12 c64b79d5c, settle-on-reports-r12 99ad6e470. Product code (src/cluster) unchanged from 10f7e8548: `git diff 10f7e8548 1a52ffe93 -- src/cluster` is empty. Local (quiet light, worktree build at 1a52ffe93, .scratch/xapiand/cert-ca-replace/local-r12.log): stall-control passed (both streams 204 in 12.1 s, sent once, drops empty); slow-stream passed (504 aborted at 40.0 s, blob 404, node3 rotate_aborted 0 -> 1, retry through resent 204 in 40.2 s with no resend, read back 200, rotate_aborted {node3: 1, others 0}). ruff clean; pyrefly 10 errors against 14 at the parent, none new.
- Round 12, the class (D18 is D16's one unit up): "an oracle counts only runs of a unit that contains it; no retry moves a unit's edge". Sites (architecture review section 2's table) and what each became:
  1. :1549-1555 `rotate_aborted` against `want`: unchanged, now exact: one generation per rotating end, so `want` (1 at slow-stream's rotated receiver, `rotated_ends[0]`, else 0) is the whole count.
  2. the void returns before :1471-1506: deleted; every generation runs every check (rotated, blob by value, settle, one CA, unverified 0 across settle, window).
  3. `outside`: excludes every generation's stream span; one set per case (perf note says so; earlier rows keep their own-span definition).
  4. `load.failures` over the case: unchanged, holds (no voided generation feeds it).
  5. TIMEOUT 400: unchanged; no rerun adds a replacement (rotate-stall 2 generations, 119.5 s on CI; slow-stream 1).
  6. `led` fixed once: re-found per generation and stream (`stall_leader`); `sender` stays (holds no copy, never leads).
  7. stall-control's `one_retry(stream)`: a direct send, once; a 503 fails, named A9.
  8. `retry-rule`: deleted, with its CTest entry and mutants; nothing left to test (`grep -n "one_retry\|record_retry\|voided"` on the file finds nothing).

## Next
1. Evidence round at the head (Evidence, round 12): slow-stream, rotate-stall, stall-control, their mutants, the suite.
2. The design re-check of the converge ruling's code (the lead launches it), then correctness.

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

Round 11 results (code 10f7e8548): every job above passed; each A1/A3 mutant and the three A2 cut mutants failed with FAIL lines. **Equivalent, dropped from the table:** 261227-033546-c9b93e passed at `late-save-arm-at-r-r11` (81903350d): it deletes cert_renewal.cc:509, and :524 in the same handler re-runs the invariant on the saved leaf (Doing, round 11 follow-up); its replacement is 261227-061555-4cc8e2 at save-due-from-r. Of the other late-save-era mutants (stall-drain-5s, cold-all-ca-first, cut by the same round) none deletes one of the redundant evaluate calls, and both failed (890dcb, 137db8); the one other r11 mutant that deletes a re-check, cut-edge-only (evaluate's `cut()`), failed (d5ed3b), so none is affected. Suite: 261227-050406-0346a5 passed at 0af38bfe8 (code 10f7e8548). Two earlier runs at the same code failed on known flakes, neither repeated: 261227-033619-d6b746 (stall-control's two streams 503 not_leader, a load flake: stall-control passed alone in c4b03f and inside the suite in 6fa518; stop_quorum_frozen, a known load flake) and 261227-044049-6fa518 (cluster_root_close_in_flight, on the hunt list, hunt.md:830).

Round 11, queued at ebfff88ce (code 10f7e8548), pending: A1 261227-033429-615f00 (ca_replace units), 261227-033431-9c74d3 (live and live-file), 261227-033433-c4b03f (stall-control, retry-rule, slow-stream (D236)), 261227-033614-8e0696 (rotate-stall x2, per-generation p99, retries and drops printed), 261227-033619-d6b746 (campaign verify build-test (the suite)); A1 fails-without 261227-033446-34db1d (unit driver at mutant trusting-up-only), 261227-033450-12a673 (unit driver at mutant settle-without-signed), 261227-033454-0e6b60 (unit driver at mutant deadline-from-start), 261227-033458-9b7b35 (unit driver at mutant settle-on-reports-r11), 261227-033502-277ff4 (unit bundle at mutant key-check-r11), 261227-033506-d1fab3 (unit renewal at mutant membership-only-start-r11), 261227-033510-8fb842 (unit renewal at mutant event-moves-r11), 261227-033514-cf7d30 (unit trust at mutant no-ca-key-erase-r11), 261227-033518-212115 (unit errors at mutant issuer-errors-r11), 261227-033522-25a447 (retry-rule at mutant no-unit-retry-r11), 261227-033526-a222cf (slow-stream at mutant drain-by-long (drain_by 120 s)), 261227-033530-890dcb (rotate-stall at mutant stall-drain-5s-r11); A2 261227-033435-86fbc3 (unit cut, blip, down-during, down-before, late-save); A2 fails-without 261227-033534-d5ed3b (unit cut at mutant cut-edge-only-r11), 261227-033538-f2ed19 (unit cut at mutant cut-kept-r11), 261227-033542-daab6a (unit cut at mutant cut-no-leaf-check-r11), 261227-033546-c9b93e (late-save at mutant late-save-arm-at-r-r11); A3 261227-033437-545e1c (crash-K1..K6), 261227-033440-0cbc82 (crash-save, partition-K3/K5, partition-through-settle), 261227-033442-458aee (quorum-loss-trusting, cold-trusting, cold-resigning); A3 fails-without 261227-033550-0c3c61 (partition-through-settle at mutant cut-ignored-r11), 261227-033553-9a4b27 (quorum-loss-trusting at mutant qlt-cut-kept-r11), 261227-033557-137db8 (cold-trusting at mutant cold-all-ca-first-r11). Local before queuing (quiet light, worktree build at 10f7e8548): 14 ca_replace units and retry-rule pass; slow-stream passes (504 aborted at 40.0 s, blob 404, node1 rotate_aborted 0 -> 1, retry 204 in 40.2 s, read back 200, 5656 load calls none refused; .scratch/xapiand/cert-ca-replace/slow-stream.log); async_check --strict and --strict --owed exit 0. CI at 5c4b66424 (run 51866371877) failed on async_check (fixed here) and the ASan+UBSan unit job hit the 2 h cap (not examined; the next push shows whether it recurs).

Round 10, at 5c4b66424 (code 016921c78): rotate-stall a8ca8a passed 2 of 2, `retries 0` printed without -V, every generation 204, in-window p99 0.099-0.125 s (outside 0.097-0.111 s), cache drops empty before and after every stream; stall-control 71a846 passed, retries 0; retry-rule 109560 passed and failed at mutant no-unit-retry 83ace3 (rows "503 then 204", "503 twice": 1 run, 0 retry); unit driver and bundle 8a5f45 passed. D17 probe slow-stream 261225-174737-b93227 failed as expected: 504 `shard rpc: aborted` across node1's (the receiver's) rotation, blob 404, `rotate_aborted` node1 1, retries 0, the same as the reviewer's 7a1a70: the case reproduces D17.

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
