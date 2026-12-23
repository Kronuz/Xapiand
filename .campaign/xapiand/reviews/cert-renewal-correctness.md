# cert-renewal review: correctness

Commit: b541acd6a
Verdict: CHANGES
Date: 2026-12-23

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

Scope: `git diff $(merge-base master) b541acd6a` (src/cluster/{cert_renewal,identity,joins,node,
membership_node,membership_root}.*, the CMake files, tests/cluster/test_cert_renewal.{cc,py}); the
head 23a9b4413 changes no src or tests past b541acd6a. Consensus read at the pin bc89f1af7
(admission_join.h, host_transport.h, links.h, node_pins.h). Also covers the security questions
(trusted-cluster model).

## Evidence I relied on

None passed yet: 261223-040144-233ddd (unit renew/skew/issued/retired, process links and cold) was
running and 2d6fb5, 8132b8, 9333d5, c1a5ec, 05f838, 12cc8d were queued when I wrote this. I did not
re-run any of them. What they would establish, read from the tests: A1 by `links` (three nodes,
four lifetimes, serial, issuer, key and span checked, every write and count landing) with the
no-renewal and retry-10min mutants; A2 by `crash` (kills R-3 s .. R+1.5 s, a start past notAfter
renews at a cluster whose other members are valid) and `exchange` (old and renewed certificate both
get a hello); A3 by `retired` and `exchange` (refused `retired`, the dial closed after 0 bytes); D1
by `skew` with its mutant. My findings do not depend on their outcome.

## What I checked myself

Probe: `.scratch/xapiand/review-cert-renewal-correctness/expired_leader.py` (cases `closed`,
`single`), queued as job 261223-041106-7cc8f2 at b541acd6a, and run once locally under `quiet light`
against the worktree's build of the same sources (log `local-run.log` beside the script): both cases
FAIL (R1).

By reading:

1. Lifecycle in Node. start: `at_home(renew)` after `membership_->start()` (node.cc:408), a
   closed founder from `listen()` (node.cc:94); `at_home` is synchronous, so no posted `this` outlives
   a failed start. stop: `quiesce()` on home sets `alive_` false and cancels the timer
   (node.cc:588-589, cert_renewal.cc:136-140). Every later step checks `*alive` and `state_` on home
   before touching `this` (cert_renewal.cc:164-166, 189-191, 198-199, 212-213, 255-257); the writer
   lambdas carry `this` but dereference it only inside those home posts. A save queued before the
   stop still runs before the writer joins (node.cc:632-633) and writes a valid set (same key, CA);
   its answer is dropped. `renewal_.reset()` after the writer joins and two flushes of every loop
   (node.cc:640-652). The cold path's Node callback runs only while `RootRecords` lives
   (`run`'s `alive_`, membership_root.cc:1364-1380), and RootRecords dies before Node. No
   use-after-free found. One formal race, R5.
2. Reload. `HostTransport::reload` is documented from any thread: pins' trust under the directory
   mutex, JoinService's context and offer under its mutex, each loop's `Links::reload` posted to its
   own loop (host_transport.h:534-543, node_pins.h:105-114, admission_join.h:526-540,
   links.h:149-157). A dial between the pins' and a loop's reload presents the old certificate, still
   valid. `Membership::reload` swaps `tls_` on home; `dial_seed` takes the context by value
   (membership_node.cc:58-81, 554), so a dial in flight keeps its own. Holders: transport (and its
   pins and JoinService), Membership, `options_.tls`; `NodeOptions::tls` is read only in `start()`;
   server.cc:161 copies `identity.tls` once in `make_node`, called once (server.cc:724). Complete.
3. Overlap and disk (A2). Same key and CA: peers pin keys and verify chain and time per handshake;
   `Links::reload` aborts only links whose chain no longer verifies against the same CA. `Joined::save`
   renames `node.key`, `ca.pem`, then `node.pem`, each synced (the join's path, reviewed at design);
   the key bytes are unchanged, so a kill between renames leaves a matching pair. A reload that throws
   leaves the new files on disk and the old context in memory, stopped (R6).
4. A3, the cold path. `cold_issue` returns nullopt unless this replica is a voter, not leader, knows
   no leader, and has applied all it knows committed (membership_root.cc:966-972); it reads one
   `sp::view` on the chore and discards `prepare_admit`'s prepared command: nothing commits.
   `prepare_admit` answers a pinned key's node before the token check and `retired` for a retired pin
   (membership_root.cc:186-219). Node maps `retired` to stop and refuses an answer naming another node
   (node.cc:298-312). A voter removed while down signs itself from its stale copy; M5's pins refuse it
   (design N7, accepted). Through a leader a removed node is refused `retired` and stops.
5. Backoff and the not-newer guard (Q4). No spin: every failed round waits at least 1 s
   (cert_renewal.cc:283-292), and `wait` rounds synchronously only once R passed. No permanent stop
   from the guard: the issuer's cache entry ages out after `retry` from its signature
   (admission_join.h:843), so a later round gets a fresh `now + L`. Permanent stops are `retired`, an
   unreadable validity, and a reload that throws (R6). The guard itself is untested (R4). The
   expired-leader case backs off forever (R1).
6. Validity (Q5). Serial: 16 random bytes, top bit cleared (admission_join.h:764-768). notBefore =
   issue - min(1 h, L/12), notAfter = issue + L (:771-777); the renewer re-checks notBefore on its
   clock (cert_renewal.cc:234-239). Issuer name = the CA's subject; `Issuer` refuses a CA key that is
   not the CA's (`X509_check_private_key`, :816); the client checks the issued key equals its own and
   chains to the token's CA (:962-964). `certificate_lifetime()` feeds all three signers:
   `found_cluster` (identity.cc:319), `Joins::issue` (joins.cc:112, 129), `sign_renewal` (identity.cc:403). The env
   switch exists only with `BUILD_TESTS` (src/cluster/CMakeLists.txt:41-43); the release workflows
   (`freebsd.yml` package build, default `BUILD_TESTS=OFF`) do not set it.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| R1 | yes | defect | this branch | A root leader whose own certificate has expired never renews, and while it is expired no node can join it. The renewal round only works through a member whose leaf is valid now: `ct::join` refuses `ca` when the member's leaf does not chain "valid now" (admission_join.h:335-340, 951). The cold path excludes a leader (`cold_ready` = `root_->leader() == 0`, node.cc:296; `cold_issue` returns nullopt at a leader, membership_root.cc:970). So a closed founder (the default cluster of one, which renews only from `listen()`, node.cc:94) opened after its notAfter backs off forever, and a joiner holding a fresh token is refused `ca`. The same happens to an open cluster of one, or a root with a single voter, restarted after its notAfter. In production this is a standalone node opened to joins more than 365 days after founding: S2's outage, and the case the mechanism doc says renews ("a closed founder ... renews from listen(), at once if past R"). | Probe 261223-041106-7cc8f2 (queued at b541acd6a). Local run, same sources: `closed`: FAIL "node1, opened past its notAfter, renews" (serial unchanged after 60 s) and FAIL "node2 joins" (node2.log: "the token is refused: ca ... the member does not hold the token's CA"). `single`: FAIL "node1, the root's one voter, renews past its notAfter". The unit harness works around this by keeping node 1 at a year (test_cert_renewal.cc:86). | At a node that is the root leader, sign in process: `cold_issue`'s predicate over its applied copy plus `sign_renewal`, with no other target needed, or a leader path that never needs its own valid leaf. Either way it stays one admission predicate and one Issuer. A closed founder could also renew while closed, at R. Test: the probe's `closed` and `single` cases added to test_cert_renewal.py, plus a mutant without the leader's in-process path, which must fail them. | every admitted node can renew whatever its own certificate's state | |
| R2 | yes | gap | this branch | D2's fix, `Membership::reload` (membership_node.h:152, called at node.cc:288), has no test that fails without it. The design re-check required the `seed-rejoin` case and its `membership-not-reloaded` mutant at the wiring step, which is this round. The journal moves both to "Later rounds" (journal Next 2), and no decision in the quest file defers them. `links` restarts nodes and keeps live links, so nothing shows that it reaches `nobody()` with a renewed certificate. | journal "Next" 2; design review Re-check, D2 row | Add the `seed-rejoin` process case (past the first notAfter, a node whose contacts are gone reaches the cluster through a seed with no `tls` refusal) and submit the `membership-not-reloaded` mutant `--fails-without`. | every holder of the node context is reloaded | |
| R3 | yes | gap | this branch | D3's admission predicate on the cold path is untested. The `cold-off` mutant (`cold_ready` false) proves only that the cold path runs in `cold`. Nothing fails if the cold path signs without `prepare_admit`, or ignores `retired` or another node's pin (node.cc:298-312). D3's re-check named a unit case (a copy marking the node retired refuses, logged `retired`, state stopped; an active copy signs) and a mutant "cold path without the admission predicate". The journal moves the retired half to "Later rounds". | journal "Next" 2; design review Re-check, D3 row; membership_root.cc:966-987 | Add the unit case and submit the mutant `--fails-without`. | one issuance path and one admission predicate | |
| R4 | no | gap | this branch | The not-newer guard (cert_renewal.cc:240-244), new this round, has no test. Without it, an issuer answering the current certificate would save, reload, and arm an R already past, a tight loop of exchanges and fsyncs. By reading, with `issuer_retry` = min(10 min, L/12) the guard is not reached in normal runs. | cert_renewal.cc:240-244; identity.cc `issuer_retry` | A unit case: a member whose Issuer has `retry` >= L (the `AheadMember` pattern) answers the cached certificate, and the renewer logs "no newer", saves nothing, and backs off at least 1 s apart. Plus a mutant without the guard. | renewal never re-arms on a stale answer | |
| R5 | no | nit | this branch | `~Renewal` writes `*alive_ = false` on the thread calling `unbind()` (cert_renewal.cc:117-119, node.cc:652), while loop 0 keeps running. An exchange still in flight (up to 10 s per target) later reads `*alive` on loop 0 (cert_renewal.cc:198-199) with no happens-before. `stop()` already wrote false on home, so the value is the same, but it is a data race TSan can report. | cert_renewal.cc:117-119, 198-199; node.cc:640-652 | Drop the write from the destructor (stop() owns it), or make the flag atomic. | | |
| R6 | no | nit | this branch | A reload that throws stops renewal for good (cert_renewal.cc:262-269). The renewed files are already saved, so the node runs on its old certificate until its notAfter and then drops out, with one warning. Reaching this needs a key mismatch, which `save_joined`'s load and the Issuer's key check make unlikely. | cert_renewal.cc:262-269 | Owner's call. Options: keep it as designed (the doc row), or retry the reload at the backoff, or warn on each recheck past 5/6 L. | | |

## Not run

- The evidence jobs 233ddd, 2d6fb5, 8132b8, 9333d5, c1a5ec, 05f838 and 12cc8d had not ended. I
  read their tests, not their results. The landing still waits on them and on CI (build-test, ASan,
  TSan at 23a9b4413).
- Probe 261223-041106-7cc8f2 is queued, not finished. The failing result above comes from one local
  run against the worktree's build (RelWithDebInfo, BUILD_TESTS, built 03:48 from the b541acd6a
  sources, version string from its earlier configure). The job is the record to rerun at the fix.
- Not probed: a whole-cluster outage longer than L with three root voters. By reading, the cold path
  covers the voters and then the rest renew through them. A root with a single voter is R1's class.
- Not checked: the join pool's limits under simultaneous renewals in a large cluster; CA
  replacement (cert-ca-replace); the server.cc `on_renewal` logging follow-up (not at b541acd6a).
  The server logs no renewal line at this commit, so R1's round reason is read from code, not a log.
- Session: a subagent of the lead, not a session titled `xapiand · reviewer cert-renewal correctness`.

## Re-check (fix round, 5714f0fd1)

Commit: 5714f0fd1
Verdict: CHANGES
Date: 2026-12-23

Scope: `git diff b541acd6a 5714f0fd1` (cert_renewal.{cc,h}, node.{cc,h}, membership_root.{cc,h},
membership_node.h, identity.h, server.cc, the mechanism doc, the tests); f7973f200 and 050f49455
change only the journal. Plus the whole renewal state machine, since R1's fix adds a transition
(`due` at a leader straight to `local`).

### Evidence relied on

Jobs at f7973f200 (same code): A1 261223-045625-76f00b passed (8 unit cases, `links`, `cold`,
`closed`, `single`); A3 261223-045627-a08b6c passed (`retired`, `copy`, `exchange`). Mutants, each
failed with its FAIL line: R1 9a3c94 (no `leads`: `closed` FAIL "node1, opened past its notAfter,
renews", serial unchanged), R2 3a6e94 (membership not reloaded: test_cert_renewal.cc:393), R3
b19488 (renew_from_copy without the retired and node checks: :333, never stopped), R4 587945 (no
not-newer guard: :404), R6 fea925 (reload stops: :418). Still queued: A2 crash 246ac3, TSan unit
cases 7f70b2. CI run 51315117993 at 050f49455: TSan, ASan+UBSan, both sanitizer unit-test jobs and
the docs E2E green; "Build + unit + smoke" red at async_check (R7), so the plain ctest and smoke
never ran in CI.

### Questions

1. Same admission at the leader: yes. `renew_from_copy` (node.cc:71-92) runs `prepare_admit`
   (membership_root.cc:181) over the copy with an empty token, for this node's own key only:
   a pinned active key answers its node, a retired pin is `retired` (mapped to stopped,
   node.cc:78-80), another node's pin or an unpinned key is refused (node.cc:81-82, the token check
   fails with no secret). The answer goes through `issued()` like an exchange's, so the skew check
   and the not-newer guard apply (cert_renewal.cc:239-250, via from_copy at :223-236). One
   difference from the leader's exchange path: `admit` prepares over `sp::view(ix, pending)`
   (membership_root.cc:703), the copy over the applied index only (:977), so a removal of the
   leader appended but not yet committed is invisible to it (N1). Node records are never erased
   (the only `write::erase` is namespaces', membership_root.cc:306), so "a node the membership no
   longer holds" is always a retired pin, and that refuses.
2. Deposed or dual leader: bounded, and no wider than what main already does. `leads()` reads the
   home snapshot (refreshed every `every_`, membership_root.cc:1145-1150), and `issue_from_copy`
   re-checks on the group's loop that the replica is a voter, is Leader or hears no leader, and has
   applied all it knows committed (membership_root.cc:970). A stale leader that still believes it
   leads passes, as a leaderless voter already did on the cold path (design N7, accepted). The
   exchange path at a stale leader already signed without a quorum: a pinned key's `prepare_admit`
   is `skipped`, which `submit` returns without proposing (membership_root.cc:707-708). The copy
   path is narrower: it signs only this node's own key (node.cc:81), never a token admission
   (those need a commit). What bounds the certificate: lifetime L, the same key (its pin is the
   identity), and peers' retired pins (M5) once they learn the removal. A snapshot that says
   "leader" while the group says follower ends the round `nullopt` and backs off 1 s doubling,
   never a hang; the next refresh sends it to the exchange.
3. R2: yes for new dials. `Membership::tls_` has exactly one reader, `dial_seed` at
   membership_node.cc:554, taken by value per dial; the test compares that context's leaf with the
   saved node.pem, renewed past the first (test_cert_renewal.cc:388-393), and the mutant fails
   there. Accepts are not Membership's: it listens on nothing; the transport's accept and dial side
   is reloaded by HostTransport::reload and shown by `links` (four lifetimes, nothing refused) in
   76f00b. The dial in seed-rejoin asserts reaching node 1 with no refusal, which, as the commit
   says, TLS 1.3 cannot fail on the dialer's side; it is not the proof, the context check is.

### Findings

| ID | Blocking | Kind | Introduced | Status | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| R1 | no | defect | this branch | closed | A root leader renews in process from its copy (`leads`, cert_renewal.cc:196-199; node.cc:319); `issue_from_copy` admits at a leading voter (membership_root.cc:970). A closed founder opened past notAfter renews and a joiner is never refused `ca`; a cluster of one restarted past notAfter renews. | 76f00b (`closed`, `single`, `links`, `cold` pass); mutant 9a3c94 fails `closed` | done | every admitted node can renew whatever its own certificate's state | |
| R2 | no | gap | this branch | closed | `seed-rejoin` checks Membership's dial context is the renewed node.pem past the first notAfter (test_cert_renewal.cc:339-396). | mutant 3a6e94 fails :393; membership_node.cc:554 the only reader | done | every holder of the node context is reloaded | |
| R3 | no | gap | this branch | closed | `copy` (test_cert_renewal.cc:314-337): an active copy signs, same key, later notAfter; after removal refused `retired`, stopped, node.pem unchanged. The other-node and unpinned branches (node.cc:81-82) have no case of their own (N2). | a08b6c passes; mutant b19488 fails :333 | done | one issuance path and one admission predicate | |
| R4 | no | gap | this branch | closed | `not-newer`: an issuer caching an hour, one save and one reload, later rounds logged "no newer" at most 6 in 5 s, not stopped (test_cert_renewal.cc:398-412). | mutant 587945 fails :404 | done | renewal never re-arms on a stale answer | |
| R5 | no | nit | this branch | closed | `alive_` is `std::shared_ptr<std::atomic<bool>>` (cert_renewal.h:119), so the destructor's write races nothing. | reading; CI TSan jobs green at 050f49455; 7f70b2 queued | done | | |
| R6 | no | nit | this branch | closed | A reload that throws backs off with a warning and the next round saves and reloads (cert_renewal.cc:273-276, `failed(..., warn)` :288-299; doc row updated). | `reload-throws` in 76f00b; mutant fea925 fails :418 | done | | |
| R7 | yes | gap | this branch | open | CI's `async_check --strict` fails on the branch, so "Build + unit + smoke" is red and its ctest and smoke never ran: `async_allowlist.tsv:99` identity.cc covers 34 hits, allows 32 (new: `renewal_request` identity.cc:360, `save_joined` :378); `:102` identity.h covers 15, allows 13 (identity.h:136, :147); `cert_renewal.h:56` (`std::filesystem::path state`) unclassified. Both functions run on the Node's writer thread (cert_renewal.cc:173-177, 254-259), so this is a missing classification, not a reactor-path block. The allowlist is unchanged on the branch. | CI run 51315117993 job 158524167215; reproduced at 5714f0fd1 with `python3 -I harness/async_check.py --root WT --strict` | Rows (or counts) for renewal_request, save_joined and Renewal::Options::state naming the writer thread; the test is CI's async_check, then its ctest and smoke, green at the fixed head. | every blocking primitive on a reactor-reachable path is classified | |

Non-blocking notes:

- N1: the copy path at a leader prepares over the applied index, not `pending` (membership_root.cc:977
  vs :703): a pending removal of the leader is invisible for one commit latency. Bounded as in Q2;
  passing `pending` through would make it the exchange path's view exactly.
- N2: renew_from_copy's other-node and unpinned refusals (node.cc:81-82) have no unit case; by
  reading unreachable today (records never erased, the key is this node's own), so a case is
  optional.
- N3: `copy` drives renew_from_copy at node 1, the leader, through `cold_ready`; nothing unit-tests a
  copy issue at a voter that hears no leader. The process `cold` case covers it (76f00b).

Not run: A2 `crash` (246ac3) and the TSan unit cases (7f70b2) are queued; this verdict does not
depend on them, but landing does. CI's plain ctest and smoke at the head (blocked by R7). No probe
of my own: every question settled by reading and the jobs above. Session: a subagent of the lead,
not a session titled `xapiand · reviewer cert-renewal correctness`.
