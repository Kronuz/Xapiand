# request-deadline: journal

State: ready for review at Xapiand:157341a98 (round 10 jobs ended: all pass, the mutant fails; design APPROVE accepted at 024aa64d8; the lead reruns the older evidence at the head)
Quest: .campaign/xapiand/quests/request-deadline.md (the lead's; never edit it)

## Design

Each criterion's mechanism and sites: docs/mechanisms/request-deadline.md (the how-it-works note); the round 1 design
paragraphs, with their master 6c26ac763 line numbers, are in request-deadline-history.md (rounds 7-8 there too).

## Doing

Round 10 at Xapiand:157341a98 (the lead's option (a) for cluster_record):
1. `RootRecords::cluster_record(until, done)`, required; its read by `applied_until` (until or the loop's stop).
2. Callers: server.cc's control routes pass `r.bound.deadline()` to Node's `ca_status`, `ca_replace`, `ca_record`,
   `mint_token`, `list_tokens` (each takes `until`), and on to Joins' `mint`, `list`; the join RPC passes
   `rpc_entry(*call).deadline()` to `issue`; a joiner's transport ask (`Joins::request`) and the CA driver's hook
   `unrequested.deadline()`.
3. Gate: the open row is gone (the read goes through `read_by`'s row, its text extended); rows for the two
   `unrequested` sites; `driver().state(` ×6. Self-test's D4 anchor moved to joins.cc's await_asio lambda.
4. Test `cluster_server_record_read_deadline` (test_cluster_node.cc): each root read held 3 s in the seam;
   list_tokens, mint_token, ca_record at node 1 answer nothing in 300-302 ms, one read ended by its token each.
   Mutant mutant/request-deadline/record-stop (Xapiand:b23362399): the read by the stop alone.
Local (quiet light): record_read_deadline, root_read_deadline, join, first_token, cert_renewal issued pass; gate 225
matches, 168 rows, 0 failures; self-test 24 cases, 0 failures.

Round 9 at Xapiand:194a29c88 (master 43ab64563 merged at 3f969c04f, no conflicts):
1. A3 N-g: consensus pin 9093b49 to main 1f288fc (CI green there, run 52337666527; it holds ab917c9).
   `ServerCall::deadline()` keeps `lane::Incoming::deadline`; `rpc_entry(call)` (now in rpc.cc) returns it.
2. A4 control route: `ControlRequest::bound`, `WaitBound::control_entry()` (request_budget from the head's arrival
   at the control socket); server.cc `route` takes `until = r.bound.deadline()`.
3. A4 root reads (D6): Group's reads go through `read_by(fn, token)`; `applied_until(fn, until)` arms a
   `task::deadline` on the group's loop (`Groups::scheduler_of`) under the loop's stop (`Groups::stopping`).
   `RootRecords::index_at/paths/tombstones/replace_attributes` take `until`; `ShardMap::answer` takes the lookup's
   `until`, the placement RPC passes `rpc_entry(*call).deadline()`. Refresh, repair, a node record's re-read and the
   open's read take the stop alone. `cluster_record` keeps its own read by the stop: open row (Blocked on).
   Test seam `membership::held_read` (a token-ended hold before each leader read).
4. Allowlist: the six edits plus a row for HeldRead's mutex (membership_root.h ×2). async_check --strict local: 0
   unclassified.
5. CMake: request_deadline_waits, _selftest, _census under Clang and Ninja; root_read_deadline in cluster_server.
6. D238 (owner's W4 ruling): test_node's late-write case re-based (release at 5 s, within the write's 8 s deadline;
   checks PUT_ANSWER 2xx), and a new case: release at 10 s answers 503, exit 0, nothing abandoned.
7. Gate rows for the merged-in waits (ca_replace.cc ×2, cert_renewal.cc ×3, node.cc ca_local ×4).

Local runs (quiet light): root_read_deadline OK (node 1: unknown in 302 ms; node 2: 301 ms; one held read ended by its
token each); 65 cluster ctests (shard_map, parity_placement, rpc, route, server socket/handoffs/paths/placement)
pass; both test_node cases OK; control case OK (8.1 s, `no root leader answers`); gate 225 matches, 167 rows, one
failure: the cluster_record open row; census before its EXPECTED update: only membership_root.cc's +1 armed
deadline and +1 deadline token.

## Next

0. Round 10 at Xapiand:157341a98: record_read_deadline 261229-130756-1a4a73 (A4), fails without: record-stop
   261229-130759-24650e; root_read_deadline 261229-130801-dee9d9 (A3, its code changed); gate (must exit 0, no open
   rows) 261229-130803-c779c3 (A4, A8); self-test 261229-130805-73f7b0 (A4); census 261229-130808-bdfc86 (A8);
   async_check --strict 261229-130809-99ef2d; cluster check 261229-130814-37fdc9 (A1).
   All queued at 13:23 behind another quest's strict job waiting on slot-truth's light holds; run ended there.

0. Round 9 at Xapiand:9b45b6660, all ended (exit 0 each; the gate probe exit 1 on the cluster_record row only;
   census 0 failures; self-test 24 cases):  root_read_deadline
   261229-122651-148337, control 261229-122652-78e3c0, D238 261229-122652-16e3dd and 261229-122652-e180b3, census
   261229-122653-b05b7c, gate probe 261229-122653-c8d876, async_check 261229-122653-7f752d, self-test
   261229-122655-9b316e, cluster suite 261229-122657-a6bbf4. At 194a29c88 every plain job passed (census 0 failures,
   37 waits, 167 rows; async_check 0 unclassified; the cluster check GREEN; the gate only the cluster_record row) and
   every mutant failed with its FAIL line: rpc-entry-fresh `CHECK(count == 1)` at node 2; read-token 4 FAILs at node
   1 (answered in 3 s); control-5s `answers at its deadline, 5.1 s`; grace-shortest `PUT_ANSWER HTTP/1.1 2`;
   turn-no-deadline `PUT_ANSWER HTTP/1.1 503`. The self-test failed on its D4 anchor (fixed).
   Round 9's first jobs: root_read_deadline 261229-115535-e0819c (A3, A4), fails without: rpc-entry-fresh
   261229-115538-f650bc (A3), read-token 261229-115541-071ec6 (A4); control case 261229-115543-b17580 (A4), fails
   without: control-5s 261229-115546-950257; D238 let-finish 261229-115604-322821, fails without: grace-shortest
   261229-115607-816d3a; D238 503 261229-115609-355be8, fails without: turn-no-deadline 261229-115612-ffbaf2;
   census 261229-115614-84bc5b (A8); gate self-test 261229-115616-5f9d67 (A4); gate probe 261229-115617-944bbe
   (expected exit 1: the cluster_record row only); async_check --strict 261229-115618-581ee8; cluster suite
   261229-115625-ee401a (A1). Round 8's census 261227-160438-792b77 was lost to a reboot (not retried); its other
   three ended as expected (census-line FAIL, self-test ok, gate: the two open rows). Mutant branches: mutant/request-deadline/{rpc-entry-fresh,
   read-token, control-5s, turn-no-deadline, grace-shortest} on 194a29c88.

## Blocked on

- File set: round 10 changes src/cluster/node.h, src/cluster/joins.h (the signatures option (a) named) and
  tests/cluster/test_cert_renewal.cc (a `mint_token` call); tests/cluster/test_cluster_node.cc (round 9's and this
  round's test) was outside already. Lead: add all four to the set.
- No-gate's test does not catch its mutant, pre-existing: 261227-104124-79c736 at this quest, 261227-110220-d21234
  at master ff75da620 (`ok`); the write during the delete waits behind its tombstone, not the gate. F2 is
  index-delete's; the lead's call.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | cluster suite round 10: 261229-130814-37fdc9. Round 9: 261229-122657-a6bbf4 (261229-115625-ee401a GREEN at 24fd562e7). 261227-110921-911ac7 (lead's rerun at 285d9c5b6). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` |
| A2 | 261227-110921-911ac7. Fails-without from cluster round 92: cluster-r92-s1w `FAIL test_route.cc:598`, cluster-r92-s1s `FAIL test_search.cc:766` |
| A3 | N-g round 10: 261229-130801-dee9d9. Round 9: 261229-122651-148337 (261229-115535-e0819c at 194a29c88); fails without: 261229-115538-f650bc (rpc-entry-fresh). N-h: 261227-110921-a1b598; fails without: 261227-084256-2b8225 at nh-share |
| A4 | round 10: record_read_deadline 261229-130756-1a4a73, fails without 261229-130759-24650e (record-stop); the gate 261229-130803-c779c3; self-test 261229-130805-73f7b0. Round 9: control 261229-122652-78e3c0 (261229-115543-b17580), fails without 261229-115546-950257; D6 261229-122651-148337, fails without 261229-115541-071ec6; self-test 261229-122655-9b316e; the gate as a probe 261229-122653-c8d876. Round 7: self-test 261227-152526-2adda7; fails without: 261227-152529-b3e735 (gate-r6); the gate as a probe 261227-152532-fa59b8. Round 6: self-test 261227-115202-1af678; fails without: 261227-115205-7ae2c2 (gate-old); the gate as a probe 261227-115206-de17e5 (exactly the two open rows fail) |
| A5 | S10, S11: 261227-084424-f3fe68; fails without: 261227-075307-80fd97 (`FAIL test_shard_map.cc:550`), 261227-075310-d1504e. S13: 261227-093021-7835a4, 261227-104123-e1e219; fails without: 261227-093024-4b3f73. S12: TSan in CI |
| A6 | round 6: 261227-115208-982261. 261227-104118-e56583; fails without: 261227-093053-17f57b (a6-default Xapiand:14c685349; stale). Mutant at 157341a98 pushed, not yet submitted (converge gate refuses `campaign job submit`): mutant/request-deadline/a6-default-r2 Xapiand:2c0eb5580 |
| A8 | round 10: census 261229-130808-bdfc86; the gate 261229-130803-c779c3. Round 9: census 261229-122653-b05b7c; D238 (owner, PLAN D238) 261229-122652-16e3dd, fails without 261229-115607-816d3a; 261229-122652-e180b3, fails without 261229-115612-ffbaf2. Round 8: census 261227-160438-792b77, fails without 261227-160442-b866aa (census-line); gate self-test 261227-160446-ecc442; the gate as a probe 261227-160447-1ef610. Round 7: census 261227-152518-3e12f5, fails without 261227-152523-260b71 (census-hide); gate self-test 261227-152526-2adda7, fails without 261227-152529-b3e735 (gate-r6); the slip2 probe 261227-152531-d8a8ae is a probe, not evidence (it exits 1 while N7's slips remain, nits under the ruling). Round 5: G1 261227-104055-eb0c4d, fails without 261227-104058-cc34a4; W2 261227-104100-d63c78, fails without 261227-104103-7536b9, 261227-104106-0e8a90; SingleFlight 261227-104116-633758; suite 261227-104126-e52ca0. Round 4: G1 fails without 261227-093016-d38c02, 261227-093019-ca748a; N1 fails without 261227-093027-4119aa; W3 261227-084303-f9dbfb, fails without 261227-075305-7c8a9f; W4 261227-084213-6cd402, fails without 261227-084228-5b8f8a, 261227-084243-ef8acb. Round 6: R2 261227-115146-825718, fails without 261227-115149-f420c7 (r2-gate); R3 and W2 261227-115151-ce89e0, fails without 261227-115154-c4116a (r3-reload); R1 commit join 261227-115156-e0e10d, fails without 261227-115159-a16760 (r1-join); gate self-test 261227-115202-1af678, fails without 261227-115205-7ae2c2; suite 261227-115217-8b0cf8. R5: no test (Rulings) |
| A9 | 261227-110921-a1b598, 261227-110922-9eaac5; fails without: 261227-093056-522807 (a9-from-arrival Xapiand:2063c664d; stale). Mutant at 157341a98 pushed, not yet submitted (converge gate): mutant/request-deadline/a9-from-arrival-r2 Xapiand:ae71f9e55 |
| A7 | <CI at the head> |

## Result

<pending>

## Rulings I made

- Round 10, cluster_record takes `until` (a time point), as its siblings `index_at`, `paths`, `tombstones`: one shape
  for the root's reads; `applied_until` always adds the loop's stop, so background callers pass `unrequested`'s
  deadline (30 s) with the stop, not the stop alone.
- Round 10, a joiner's transport ask (`Joins::request`) carries no deadline and no request waits on it:
  `unrequested`, its row naming the joiner's handshake.

- Round 9, control route: the control socket has no HTTP `Request`, so `bound_of` cannot make its bound: a fifth
  maker, `WaitBound::control_entry()`, request_budget from the head's arrival (as `bound_of` from a body's end).
- Round 9, rpc_entry: the call's deadline as consensus receives it (timeout from receipt, capped at 1 h), no clamp to
  request_budget: an `unrequested` caller's 30 s stays 30 s at the server.
- Round 9, the D6 test holds the read in a seam (`held_read`) rather than the probe: a held probe needs a quorum lost,
  where read leases and CheckQuorum decide the timing; the seam ends only by the read's token, so the test sees the
  token's deadline.
- Round 9, W4 case 1's mutant is the HTTP grace (shortest grace cuts the waiting write), case 2's the turn deadline
  ignoring the request (the write applies at 10 s).
- Rounds 1-7: request-deadline-history.md.
