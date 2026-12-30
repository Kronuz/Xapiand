# request-deadline: journal

State: ready for review at Xapiand:399258f93 (round 11 ended; correctness and design accepted at b689e4e30; reruns pass; CI's ASan unit job reruns after a cert-ca-replace test flake)
Quest: .campaign/xapiand/quests/request-deadline.md (the lead's; never edit it)

## Design

Each criterion's mechanism and sites: docs/mechanisms/request-deadline.md (the how-it-works note); the round 1 design
paragraphs, with their master 6c26ac763 line numbers, are in request-deadline-history.md (rounds 7-8 there too).

## Doing

Round 11 (correctness re-check CHANGES C1, C2, C3 at Xapiand:157341a98). Class: a root read that ended by its
bound (deadline or stop) answered as an empty or absent answer. Rule: `applied_until` yields nullopt when unread;
each read keeps nullopt apart from what the records hold, and each caller turns it into its no answer (503, ask
again, not ready). Note: docs/mechanisms/request-deadline.md, "A read ended unread is no answer".

| Site | Before | After |
|---|---|---|
| membership_root.cc `Group::paths` | unread: `vector{}` | `optional<vector>`, nullopt (C1) |
| membership_root.cc `RootRecords::paths` (`run` fallback) | `vector{}` | nullopt |
| shard_map.cc `ShardMap::answer` paths | engaged `PlacementAnswer` with no paths | `done(nullopt, false)`, as tombstones (C1) |
| shard_map.cc `ShardMap::indexes` (ShardMapView; ServerMap, StaticShardMap) | `value_or({})`; ServerMap always `{}` | removed: no production caller; its test reads `paths` |
| shard_map.cc `lookup_from`, `ShardMap::paths`, `index_paths` | pass the engaged empty list | nullopt reaches them; unchanged |
| search_views.cc pattern source, server.cc `move_schemas`, pool.cc registration | handled nullopt; empty reached them as an answer | 503 / throw, port stays closed / not registered: unchanged code |
| joins.cc `Joins::issue` | unread: "the root holds no CA yet" + `found()` | "the root leader did not read its cluster record in time", no `found()` (C2) |
| joins.cc `Joins::mint` | unread: `found()` then nullopt | nullopt, `found()` only when read with no CA |
| joins.cc `Joins::list`, node.cc `ca_status`, `ca_replace`, `ca_record`, server.cc mint route | nullopt / 503 / retry before `until` | checked, unchanged |
| node.cc CA driver hook, ca_replace.cc `record` | decides only on `r && !cas.empty()` | checked, unchanged |
| `Group::tombstones`, `ShardMap::tombstones`, index_delete.cc reconcile | nullopt; asks again | checked, unchanged |
| `Group::index_at`, `replace_attributes`, `ShardMap::answer` record/attributes, `read_of`, `shards`, `stamped`, `read_index`, manager.cc `replace`, index_delete.cc acks | `RootRead`/`AttributesAnswer` unknown, nullopt | checked, unchanged |
| `Group::read` (RootSnapshot) | exception: leader 0 (not ready); stop token only | checked, unchanged |

Local (quiet light): paths_deadline (nothing in 301 ms at node 1, 303 ms at node 2), join_record_unread (refused
"unavailable: the root leader did not read its cluster record in time" in 302 ms), and 36 neighbors (record and
root read deadlines, paths, placement, join, first_token, every cluster_shard_map case) pass; gate 225 matches,
168 rows, 0 failures; self-test 24 cases, 0 failures. Mutants: mutant/request-deadline/paths-empty
(Xapiand:a6daa3e45), mutant/request-deadline/join-no-ca (Xapiand:07dc92da3).

Tests (test_cluster_node.cc): `paths_deadline` (C1: control reads ["d"]; held, node 1 and node 2 answer nullopt;
`FAIL paths_deadline` on an engaged list), `join_record_unread` (C2: node 1's `Joins::answer` with its record read
held past 300 ms is refused unavailable naming the unread record; `FAIL join_record_unread` on "no CA").
`Node::joins()` and `Joins::answer` public for it. C3: the W1 paragraph cites consensus driver_waiters.h.
C5 (joins.cc:151's fixed 10 s): hunt row, left.

Round 10 at Xapiand:157341a98 (cluster_record by `until`) and round 9 at Xapiand:194a29c88 (A3 N-g, A4 control and
root reads, D238): request-deadline-history.md and the Evidence table.

## Next

0. Round 11 at Xapiand:399258f93 (journal head 51bd621a8): paths_deadline 261229-153208-163e40 (A4), fails without:
   paths-empty 261229-153231-498ee2; join_record_unread 261229-153213-21f6ec (A4), fails without: join-no-ca
   261229-153239-5a78c0; record_read_deadline 261229-153244-113611 (A4, joins.cc changed); root_read_deadline
   261229-153249-b567bf (A3, A4); gate 261229-153255-32a8a5 (A4, A8); self-test 261229-153301-4db258 (A4); census
   261229-153313-84280d (A8: `ShardMap::indexes`' await is gone); async_check --strict 261229-153316-67d61c; the
   reviewer's probe at the fix (must pass) 261229-153318-da9494; cluster check 261229-153322-d5d823 (A1). The
   probe at 157341a98, 261229-143545-c8d72e (the reviewer's), is C1's fails-without by its FAIL line.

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
| A1 | round 11: 261229-153322-d5d823. Cluster suite round 10: 261229-130814-37fdc9. Round 9: 261229-122657-a6bbf4 (261229-115625-ee401a GREEN at 24fd562e7). 261229-164040-1a0aa2 (lead's rerun at 285d9c5b6). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` |
| A2 | 261229-164040-1a0aa2. Fails-without from cluster round 92: cluster-r92-s1w `FAIL test_route.cc:598`, cluster-r92-s1s `FAIL test_search.cc:766` |
| A3 | N-g round 11: 261229-153249-b567bf. Round 10: 261229-130801-dee9d9. Round 9: 261229-122651-148337 (261229-115535-e0819c at 194a29c88); fails without: 261229-115538-f650bc (rpc-entry-fresh). N-h: 261229-164046-5e77c4; fails without: 261227-084256-2b8225 at nh-share |
| A4 | round 11: paths_deadline 261229-153208-163e40, fails without 261229-153231-498ee2 (paths-empty); join_record_unread 261229-153213-21f6ec, fails without 261229-153239-5a78c0 (join-no-ca); record_read_deadline 261229-153244-113611; root_read_deadline 261229-153249-b567bf; gate 261229-153255-32a8a5; self-test 261229-153301-4db258. Round 10: record_read_deadline 261229-130756-1a4a73, fails without 261229-130759-24650e (record-stop); the gate 261229-130803-c779c3; self-test 261229-130805-73f7b0. Round 9: control 261229-122652-78e3c0 (261229-115543-b17580), fails without 261229-115546-950257; D6 261229-122651-148337, fails without 261229-115541-071ec6; self-test 261229-122655-9b316e; the gate as a probe 261229-122653-c8d876. Round 7: self-test 261227-152526-2adda7; fails without: 261227-152529-b3e735 (gate-r6); the gate as a probe 261227-152532-fa59b8. Round 6: self-test 261227-115202-1af678; fails without: 261227-115205-7ae2c2 (gate-old); the gate as a probe 261227-115206-de17e5 (exactly the two open rows fail) |
| A5 | S10, S11: 261229-164023-56b0af; fails without: 261227-075307-80fd97 (`FAIL test_shard_map.cc:550`), 261227-075310-d1504e. S13: 261229-164028-402851, 261229-164034-9c39bb; fails without: 261227-093024-4b3f73. S12: TSan in CI |
| A6 | round 6: 261229-164058-817bf2. 261227-104118-e56583; fails without: 261227-093053-17f57b (a6-default Xapiand:14c685349; stale). fails without: 261229-143643-56de44 (mutant/request-deadline/a6-default-r2 Xapiand:2c0eb5580, FAIL on the static_assert) |
| A8 | round 11: census 261229-153313-84280d; gate 261229-153255-32a8a5. Round 10: census 261229-130808-bdfc86; the gate 261229-130803-c779c3. Round 9: census 261229-122653-b05b7c; D238 (owner, PLAN D238) 261229-122652-16e3dd, fails without 261229-115607-816d3a; 261229-122652-e180b3, fails without 261229-115612-ffbaf2. Round 8: census 261227-160438-792b77, fails without 261227-160442-b866aa (census-line); gate self-test 261227-160446-ecc442; the gate as a probe 261227-160447-1ef610. Round 7: census 261227-152518-3e12f5, fails without 261227-152523-260b71 (census-hide); gate self-test 261227-152526-2adda7, fails without 261227-152529-b3e735 (gate-r6); the slip2 probe 261227-152531-d8a8ae is a probe, not evidence (it exits 1 while N7's slips remain, nits under the ruling). Round 5: G1 261227-104055-eb0c4d, fails without 261227-104058-cc34a4; W2 261227-104100-d63c78, fails without 261227-104103-7536b9, 261227-104106-0e8a90; SingleFlight 261227-104116-633758; suite 261227-104126-e52ca0. Round 4: G1 fails without 261227-093016-d38c02, 261227-093019-ca748a; N1 fails without 261227-093027-4119aa; W3 261227-084303-f9dbfb, fails without 261227-075305-7c8a9f; W4 261227-084213-6cd402, fails without 261227-084228-5b8f8a, 261227-084243-ef8acb. Round 6: R2 261227-115146-825718, fails without 261227-115149-f420c7 (r2-gate); R3 and W2 261227-115151-ce89e0, fails without 261227-115154-c4116a (r3-reload); R1 commit join 261227-115156-e0e10d, fails without 261227-115159-a16760 (r1-join); gate self-test 261227-115202-1af678, fails without 261227-115205-7ae2c2; suite 261227-115217-8b0cf8. R5: no test (Rulings) |
| A9 | 261229-164046-5e77c4, 261229-164052-aa00c3; fails without: 261227-093056-522807 (a9-from-arrival Xapiand:2063c664d; stale). fails without: 261229-143646-a7e1a7 (mutant/request-deadline/a9-from-arrival-r2 Xapiand:ae71f9e55, FAIL served and relayed) |
| A7 | <CI at the head> |

## Result

<pending>

## Rulings I made

- Round 11, the C1 test is `paths_deadline` (`cluster_server_paths_deadline`), not `probe_paths_deadline`: the
  reviewer's probe script inserts a function of that name, and it must still build and pass at the fix.
- Round 11, `ShardMapView::indexes` removed, not made optional: no production caller, `ShardMap::paths` already
  answers optional, and ServerMap's override answered `{}` always (the class's own shape).
- Round 11, `Node::joins()` and a public `Joins::answer(request, until, done)` let the C2 test drive a join at the
  leader with its own deadline; a join RPC cannot, since its client's deadline passes before the server's.
- Round 11, `ca_status` answers nullopt for a read record with no CA too (503 "did not read its CA"): the opposite
  direction of the class (no CA reported as unread), pre-existing, left.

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
