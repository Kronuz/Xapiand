# put-fresh-409 review: correctness

Commit: f010e58304390efb47be17ca0d7816c1db2b46a0
Verdict: APPROVE
Date: 2026-12-31

APPROVE: lands as is, at this commit's code, with no blocking finding. The branch head ca14d8c72 differs from
f010e5830 only in the journal (`git diff f010e5830 ca14d8c72 -- src tests` is empty). A5 (CI, held on the
request-deadline.md rows another quest holds) is the lead's known wait, not part of this verdict.

## Evidence I relied on

- A2: 261231-052218-1b9478 (test_put_fresh_http, one and three processes, every document a new field) and
  261231-052241-06358c (test_relay_deadline_http), with their fails-without at the every-fix-reverted mutant
  261231-052224-2e6bb2 and 261231-052246-9bcd87. These are passing job records at this code, so I did not rerun them.
- A3: 261231-052229-6ff041 (test_put_fresh_node) and its fails-without 261231-052235-2e47fa.
- A4: 261231-052300-8b00bc (TSan 25x of the new tests and the handler's write tests).
- `campaign status put-fresh-409` reports A1-A4 met at this code.

## What I checked myself

I read the code against the quest file and the lead's rulings of 2026-12-31. I ran no probe jobs: every question
below was settled from the code and the passing jobs, and the one residual (F1) is pre-existing and has a `file:line`.

1. **Settings saves take turns** (src/index_resolver_lru.cc:802-821). A joiner gets the joined save's stored
   settings. It re-applies its own request settings (`apply_settings`, :614-673, which clears `saved` only when a
   count differs), and saves again at the stored version only when they differ. A joiner's own settings are never
   dropped: last finisher wins, and no loop can livelock, because each request stops after its own save. The
   flight's lifetime is safe:
   - The work is `post_detached`, so a leader that is cancelled or times out leaves with 503 (`bounded`, :525-541)
     and the save goes on.
   - The save's frame owns copies of everything it uses (`path`, `unsaved`, `epoch` and the gate's `shared_ptr`).
   - Abandonment (no pool) re-runs the work, per single_flight.h:152-153.
   - Each pass takes `save_gate` and `bounded` by the same request bound, so a pass ends by its deadline.
2. **Schema offers run to the write's deadline** (handler.cc:353-361 `offer_refused`; prepare :561-570;
   update_schema/write_schema :938-997; DocIndexer::take :3905-3916). Each `false` from `SchemasLRU::set` comes
   from one of two sources:
   - A compare that found another writer's schema in the cache or metadata (schemas_lru.cc:619, 648, 696, 795, 890,
     944, 1033). The newer schema is put into the cache, or the next read loads it.
   - The root's record conflict, or a base that moved (schemas_lru.cc:417-420, 462-464).

   Either way the next pass is made over a newer schema. `until` is captured once per write. For `unrequested`,
   `deadline()` is now+30 s at capture (deadline.h:72-74), so no loop is unbounded. Past `until` the write throws
   `errc::busy` (503 with Retry-After). test_put_fresh_node checks the 503, the Retry-After header and the absent
   document for a PUT and a RESTORE item, and that the item has no 500 status.
3. **Forwarded deadline.** Every path that serves a forward takes its deadline from the call that carries it:
   - serve_forward_write takes `call.deadline() - reply_allowance`, on the streamed path (write_route.cc:407-411)
     and on the buffered one (:460-464, checked again once the body has arrived).
   - route_write's in-process serve gets the relayer's own deadline (:306), as does relay_shard's (search_views.cc:1245).
   - HttpRelay carries the deadline into the request's user data (http_relay.cc:201), and deadline_of returns it
     for a relayed request (search_views.cc:166-174).
   - A relayed restore part uses bound_of and is never re-parted (search_views.cc:2418, 2426-2428).

   `ServerCall::deadline()` is the caller's timeout measured from receipt (rpc.h:241-242), so it is not an
   absolute time compared across hosts. A late forward is refused `unavailable` before it runs. The relayer then
   answers 503 with Retry-After (write_route.cc:335-337).
4. **Test switches** (search_views.cc:1097-1158). Each environment variable is read once, into a function-local
   static. Unset, it is an empty vector and the switch returns at once. The delay also requires `relayed()` and an
   id prefix match. This follows the XAPIAND_PART_VIEW_DELAY precedent, and nothing on a non-test path depends on them.
5. **Tests check values**: documents are read back by field value at every node, along with status, Retry-After,
   the JSON message, timing within the share, absence after a 503, and the schema record's attributes. Where the
   tests count something, the count sits beside those value checks.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | gap | main | A request misses the turn-taking when its settings snapshot was read before a save stored, but it joins only after that save's flight has ended. It then saves that stale snapshot as a new flight. At UNKNOWN_REVISION (fresh placements) this is a harmless identical merge. At an explicit version, the update throws version_conflict: a 409 for a fresh PUT. That happens when a loaded index's shard is modified by a replica-count change or a missing-replica rebuild. The stale snapshot can also revert settings that a concurrent request saved. Master saved every snapshot this way, so this change narrows the window and does not open it. | src/index_resolver_lru.cc:755 (snapshot from the cache; or the load flight at :779-785) to :807-813 (join); probe `[] { return std::optional<IndexSettings>(); }` at :812; handler.cc:927 (explicit version: no retry) | Give `settings_saves` a probe that returns the cache's settings when they are `saved`. A request that missed the flight then re-applies its own settings over what was stored, as a joiner does. Test: a hook between the snapshot and the join, with a save completing in between at an explicit version, answers 2xx and the stored settings stay the newer ones. A hunt row unless the lead extends this quest. | settings saves never race on a stale snapshot | "" |
| F2 | no | nit | this branch | A stale comment says the serving node bounds a relayed restore part "by the same budget from its arrival". It now runs by the relay's deadline less `reply_allowance`. | src/server/search_views.cc:2318-2319 | Reword the comment to name the relay's deadline. | comments match the mechanism | "" |
| F3 | no | nit | this branch | Behavior change: a joiner whose request names a different `number_of_shards` than the joined save now gets 400 "not allowed to change". It runs apply_settings over the loaded result (index_resolver_lru.cc:816 to :655-656). On master it overwrote the save with its own. A conflicting shard count is a client error, so this is arguably better. I did not show it reachable for a fresh PUT, since every follow carries the record's count. The owner's call: keep it (recommended) or document it. | src/index_resolver_lru.cc:816, :655-656 | None required. | settings precedence | "" |

## Not run

- No probe jobs ran. F1's window (between the snapshot and the join, with a cross-thread save completing inside it)
  has no deterministic hook in the code at this commit. Its fix's test needs one.
- Post-proposal waits at a serving node now run by a shorter deadline. I did not trace whether any of them answers
  503 busy for a write that already applied (shard.cc:971's commit join is the local path and predates this
  change). This is outside the change; the relay test covers only waits made before the write.
- The search parts (stats, search_partial) are served by `rpc_entry(call)` with no reply allowance
  (cluster/node.cc:414). They are reads, so no write applies after their answer, and they are outside the quest.
- CI (A5) and the request-deadline.md and shard-groups.md passages that root-close-answers-pending holds.
