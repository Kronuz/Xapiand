# request-deadline: journal

State: ready for review at Xapiand:9999c01c8, waiting on jobs 261227-160438-792b77 261227-160442-b866aa 261227-160446-ecc442 261227-160447-1ef610 (round 8: the design re-check's D6, N10-N14; docs and tests, no src)
Quest: .campaign/xapiand/quests/request-deadline.md (the lead's; never edit it)

## Design

Each criterion's mechanism and sites: docs/mechanisms/request-deadline.md (the how-it-works note); the round 1 design
paragraphs, with their master 6c26ac763 line numbers, are in request-deadline-history.md.

## Doing

- Round 8, the design re-check of 6c0caedb5 (reviews/request-deadline-design.md, last section), no change in src:
  D6: the 6 request-path `await_asio` rows (9 waits) say the lookup's bound holds where a remote root answers; on the
  root leader `ShardMap::answer` takes no deadline and the root group ends the wait. The open rows' text (note, the
  `read_applied` row and "Open rows") covers that path, and so does the carrier below (item 2). N10: the census keys a
  site by file, line and column; its control has a line with two awaits (CONTROL_WANTS event-await 5). N11: four limits
  in the note and the census's docstring. N12: the rule's first category names a shared load's joiner on a write.
  N13: the `add_test` line (below) is for Clang and Ninja only. N14: A8 cites slip2 as a probe.

- Round 7, the converge ruling's increment (reviews/request-deadline-architecture.md section 4, items 1-5), no
  change in src:
  1. Claim: the note's gate section and the gate's docstring say the gate is a regression net (matched lines and
     rows agree, an `open:` row fails, nothing about a wait written another way); completeness is the census's.
  2. tests/test_request_deadline_census.py: the architect's census.py made a test. EXPECTED counts by kind and file
     (37 waits: 13 event awaits, 5 locks, 4 sleeps, 15 `await_asio`; 40 empty tokens, 8 deadline tokens, 2 armed
     deadlines, 4 cancel callbacks); each wait must lie on a matched line one row names; the task include path comes
     from the build's commands; its scratch is BUILD/request_deadline_census. Rows: the 15 `await_asio`, the relay's
     push (pattern `co_await .*push(`), every `unrequested` line (D5) and each asio timer: 113 rows to 161.
  3. Rows made true: lua `resident_lock.lock(token)` an exclusion (the turn token is empty on a write); the
     schemas_lru joiners end with the leader's load on a write; the proposal (N9) a local append (exclusion) plus a
     library's own quorum wait. The rule's fourth category: a library's own wait, its end named.
  4. D4: `matches` reports each pattern match on its own line (one per line); a row names the matched lines whose
     statement from that line on holds its key. Rekeyed: node.cc `return r.get()` (was hidden in its joined
     statement), membership_node.cc interval ×3, shard.cc's chore turn and autocommit commit. D5 (a): `unrequested`,
     `await_asio`, `steady_timer>(` with a duration, `expires_after(`/`expires_at(`. Self-test: 7 new cases (two
     D4 lambdas, unrequested on a request path, two asio timers, `await_asio`, an awaited push); 24 cases. Patterns
     frozen.

## Next

0. Round 8 at Xapiand:9999c01c8: local runs (gate: 215 matches, 161 rows, exactly the two open rows fail, the
   `read_applied` row now also naming the leader path; self-test 24 cases; the census control 5 event awaits). Jobs:
   census 261227-160438-792b77 (A8); its mutant mutant/request-deadline/census-line (sites keyed by line only, the
   control then reports 4) 261227-160442-b866aa; self-test 261227-160446-ecc442; gate probe 261227-160447-1ef610
   (expected exit 1: only the open rows).

1. Round 7 at Xapiand:6c0caedb5: local runs passed (census 37 waits, 0 failures; gate 215 matches, 161 rows, only the
   two open rows fail; self-test 24 cases). Mutants: mutant/request-deadline/census-hide (the Placement row removed),
   gate-r6 (the gate of 119abc032). Jobs: census 261227-152518-3e12f5, its mutant 261227-152523-260b71; self-test
   261227-152526-2adda7, its mutant 261227-152529-b3e735; probes slip2 261227-152531-d8a8ae, gate
   261227-152532-fa59b8. All ended as expected: census 0 failures (37 waits, 91 uses, 161 rows); census-hide
   `FAIL census: src/manager.cc:1871 await-asio-no-token: a wait named by 0 rows`; self-test 24 cases, 0 failures;
   gate-r6 7 FAIL lines (the D4 and D5 cases); slip2 8 SLIPPED, all N7 spellings (nits under the ruling), its D4
   lambda and D5 cases caught; the gate fails only on the two open rows.

## Blocked on

- A3 N-g: consensus-incoming-deadline landed at consensus:ab917c9 (`rpc::Incoming::deadline`); the consensus pin
  in the root CMakeLists.txt is held by cert-ca-replace. Then: the pin bump, and `WaitBound::rpc_entry(call)`
  (src/cluster/deadline.h) takes `call.deadline`. A3 is not met until then.
- A4: the gate fails on its two open rows until cert-ca-replace lands and the lead widens the set (ruling 3); the
  exact changes:
  1. src/cluster/server.cc `route(ControlRequest r, done)`: `until = now() + 5 s` becomes the HTTP request's
     bound: `ControlRequest` gains `cluster::WaitBound bound`, set from `bound_of(request)` where the HTTP side
     dispatches a control route, and `route` takes `until = r.bound.deadline()`.
  2. src/cluster/membership_root.cc (the root's scan and `applied`): `group->read_applied(fn, token)`: an RPC's reads
     arm it at `WaitBound::rpc_entry(call)`'s deadline, the repair loop's scan passes its loop's stop token. And a
     request's own lookup on the root leader (D6): `ShardMap::answer` (src/cluster/shard_map.cc:379-391) takes the
     lookup's `until` and arms the root read's token with it (`RootRecords::run`, then `Group::applied`; a served RPC's
     token is `rpc_entry`'s); a create's quorum wait is strata's own. Test, built with the open rows (tests/cluster
     registers in CMakeLists, cert-ca-replace's): a lookup on the root leader with its read probe held ends by its
     deadline.
- No-gate's test does not catch its mutant, pre-existing: 261227-104124-79c736 at this quest, 261227-110220-d21234
  at master ff75da620 (`ok`); the write during the delete waits behind its tombstone, not the gate. F2 is
  index-delete's; the lead's call.
- New test cases in tests/cluster register in tests/cluster/CMakeLists.txt (cert-ca-replace holds it).
- owner: W4 shutdown guarantee. tests/test_node.cc:1470 fails on master's code here (261227-145011-7ce57c, CI
  52148059944): the turn wait ends at the request's deadline, not the 30 s turn timeout. Lead's default (a): the
  deadline holds during a stop too; untouched this round.
- harness/async_allowlist.tsv (cert-ca-replace's set), for async_check --strict: a new row
  `src/server/search_views.cc	sleep	engine::sleep_for\(delay\.second\)	allow	1	a test's switch
  (XAPIAND_PART_VIEW_DELAY): unset no sleep; set, the part view's delay on the host's timers`; counts +1 on five
  rows: :41 shard.cc mutex 6 to 7 (the commit join's leave, shard.cc:961), :83 single_flight.h 3 to 4 (`join`),
  :96 write_route.cc `queued(mutex_)` 3 to 4 (S12), :131 index_delete.cc `lk(mtx_)` 9 to 10 (G1's leave), :134
  `lk(leaving_mtx)` 2 to 3 (S13's leaves).
- The census in the suite: CMakeLists.txt is outside the set. The line, beside sortable_xlang's, only under a Clang
  compiler and the Ninja generator (it passes clang-only flags and runs `ninja -t compdb`; a GCC or non-Ninja build
  skips it): `if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND CMAKE_GENERATOR STREQUAL "Ninja")
  add_test(NAME request_deadline_census COMMAND ${Python3_EXECUTABLE} -I
  "${PROJECT_SOURCE_DIR}/tests/test_request_deadline_census.py" "${PROJECT_SOURCE_DIR}" "${CMAKE_BINARY_DIR}")
  endif()`
  (about 7 min on 4 cores), and the gate and its self-test likewise. Until then A8's job runs it.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261227-110921-911ac7 (lead's rerun at 285d9c5b6). Fails-without from cluster round 92: mutant/xapiand/cluster-r92-u1 Xapiand:d539b2c81, `FAIL test_route.cc:619` |
| A2 | 261227-110921-911ac7. Fails-without from cluster round 92: cluster-r92-s1w `FAIL test_route.cc:598`, cluster-r92-s1s `FAIL test_search.cc:766` |
| A3 | not met: N-g blocked (Blocked on). N-h: 261227-110921-a1b598; fails without: 261227-084256-2b8225 at nh-share |
| A4 | not met: the gate fails on its two open rows (ruling 3). Round 7: self-test 261227-152526-2adda7; fails without: 261227-152529-b3e735 (gate-r6); the gate as a probe 261227-152532-fa59b8. Round 6: self-test 261227-115202-1af678; fails without: 261227-115205-7ae2c2 (gate-old); the gate as a probe 261227-115206-de17e5 (exactly the two open rows fail) |
| A5 | S10, S11: 261227-084424-f3fe68; fails without: 261227-075307-80fd97 (`FAIL test_shard_map.cc:550`), 261227-075310-d1504e. S13: 261227-093021-7835a4, 261227-104123-e1e219; fails without: 261227-093024-4b3f73. S12: TSan in CI |
| A6 | round 6: 261227-115208-982261. 261227-104118-e56583; fails without: 261227-093053-17f57b (a6-default Xapiand:14c685349) |
| A8 | round 8: census 261227-160438-792b77, fails without 261227-160442-b866aa (census-line); gate self-test 261227-160446-ecc442; the gate as a probe 261227-160447-1ef610. Round 7: census 261227-152518-3e12f5, fails without 261227-152523-260b71 (census-hide); gate self-test 261227-152526-2adda7, fails without 261227-152529-b3e735 (gate-r6); the slip2 probe 261227-152531-d8a8ae is a probe, not evidence (it exits 1 while N7's slips remain, nits under the ruling). Round 5: G1 261227-104055-eb0c4d, fails without 261227-104058-cc34a4; W2 261227-104100-d63c78, fails without 261227-104103-7536b9, 261227-104106-0e8a90; SingleFlight 261227-104116-633758; suite 261227-104126-e52ca0. Round 4: G1 fails without 261227-093016-d38c02, 261227-093019-ca748a; N1 fails without 261227-093027-4119aa; W3 261227-084303-f9dbfb, fails without 261227-075305-7c8a9f; W4 261227-084213-6cd402, fails without 261227-084228-5b8f8a, 261227-084243-ef8acb. Round 6: R2 261227-115146-825718, fails without 261227-115149-f420c7 (r2-gate); R3 and W2 261227-115151-ce89e0, fails without 261227-115154-c4116a (r3-reload); R1 commit join 261227-115156-e0e10d, fails without 261227-115159-a16760 (r1-join); gate self-test 261227-115202-1af678, fails without 261227-115205-7ae2c2; suite 261227-115217-8b0cf8. R5: no test (Rulings) |
| A9 | 261227-110921-a1b598, 261227-110922-9eaac5; fails without: 261227-093056-522807 (a9-from-arrival Xapiand:2063c664d) |
| A7 | <CI at the head> |

## Result

<pending>

## Rulings I made

- Round 7, census: only the six wait kinds need a row; empty tokens, armed deadlines, deadline tokens and cancel
  callbacks are counted (EXPECTED), and the wait an empty token feeds has the row (the architect's 9). A new empty
  token fails the count until EXPECTED moves.
- Round 7, http_relay.cc:89: a row needs a matched line, so the gate matches an awaited `push(` (one site in src);
  the other `->push(` calls are not awaited. A name, like `read_applied(`, added before the freeze.
- Round 7, D4: a match's key text is its statement from the match's line on, so a key on a continuation line still
  names it and a wait inside a lambda is not named by the call's row.
- Round 7, N9: the rule's fourth category, "a library's own wait, ended by that library's mechanism, named", for
  strata's quorum wait; the placement is an exclusion.
- Round 6, R2: the save's gate is an `enter` the requester takes before it posts the save (with its bound), not one
  the detached work takes: a work posted late would enter after a delete that ran meanwhile. The requester holds the
  path's write already, so the enter is immediate; the hold lives in `save_and_publish`'s frame (a shared_ptr: the
  flight's load is copied).
- Round 6, gate: matching is per statement (a line joined while a parenthesis is open, 8 lines at most); a matched
  statement must be named by exactly one row; future names come from the same file's declarations (a global set
  matched unique_ptr `.get()`s), events and SingleFlights from any file's; an event name followed by `(` is a call.
  SingleFlight declarations are found in every declarator form; the declaration itself is not a row.
- Round 6, commit join: it waits as a turn would (`turn_deadline(bound)`, the turn timeout or the request's
  deadline, and its token), so the join and the turn share one bound; past it busy, as the turn's.
- Round 6, R5: the token is the turn holder's own (`cancel`, the request's), not a deadline: the placement is a
  local append whose cancel leaves the outcome unknown, so `unapplied_` makes the next holder catch up. No test:
  no seam outside consensus holds a placement, and strata's quorum wait after it takes no token.

- Round 5, g1-wake: the seam is a second `index_delete::Seam`, `counted`, awaited once per gate delete after its count
  and before its first check (a no-op unset); the test holds the delete there past its 200 ms deadline while a write
  queues behind it, so only the leave's own wake can wake the write.
- Round 5, W2: one mechanism, `SingleFlight::join(key, load, probe, post, token)`: the first caller posts the work to
  the pool's control loop (`DatabasePool::post_detached`), every caller waits by its own token; with no loop the first
  caller runs it inline (shutdown). The work's `Lead` is its parameter, so a frame destroyed unrun still ends the
  flight. `run` keeps its inline leader for schemas_lru and the leave.
- Round 5, W2: a save is per request content, so it is a flight of its own (`settings_own`, keyed by a number): no
  other request joins it. A reload (after a version conflict) is the same: it wants the settings as they are now.
  The save's work stores into the cache (with the request's epoch), so a request answered 503 still sees it land.
- Round 5, W2: `resolve_index_settings` and `IndexResolverLRU::resolve_index_endpoints` take a required
  `cluster::WaitBound` (A6's class); manager passes the resolve's bound, tests `unrequested`; test_request_deadline.cc
  asserts no call without one compiles. The requester's token is `task::deadline` on its host, as pool.pin's; past it
  `busy` (503 Retry-After).
- Round 5, W2: `waiting()` counts a join's first caller too: test_concurrent_first_uses waits for N, not N - 1.
- W1 (lead ruling 3): met by the token `caught_up` passes; the apply after the probe never parks (consensus settles a
  read only once applied >= read index; strata reports applied after its apply). Note: request-deadline.md "The
  apply after a read's probe".

- Rounds 1-4: request-deadline-history.md, "Rulings, rounds 1-4".
