# put-fresh-409 review: correctness

Commit: ba1c1992b017c33af3b2ec6537c51a0671e19819
Verdict: APPROVE
Date: 2026-12-31

This review covers only the delta since the approved Xapiand:f010e5830: the master merge Xapiand:4cf50e8c1, the
relay-deadline and settings-save passages in docs/mechanisms/request-deadline.md and docs/mechanisms/shard-groups.md
(Xapiand:67448d1f4), and the deadline argument added to tests/cluster/test_cluster_parity_parts.cc (Xapiand:b0e7a2744).
The round at f010e5830 (APPROVE) covered everything else. There is no blocking finding.

## Evidence I relied on

- The APPROVE at f010e5830 and the job records it names (A2-A4), for the code itself. `git diff 4cf50e8c1 HEAD -- src
  tests` touches only test_cluster_parity_parts.cc, and the merge leaves the quest's src files unchanged (below).
- The jobs queued at this head are the lead's to settle. I relied on none of them and ran none.

## What I checked myself

1. The parity tests' deadline (test_cluster_parity_parts.cc:238-239, :279) is right. In process, the product's
   relayer passes the request's own deadline to `HttpRelay::serve` (search_views.cc:1245, `relay_shard`). For a
   buffered request that deadline is `deadline_of` = `max(begins, received) + request_budget` (search_views.cc:166-174),
   which is about now + 8 s (deadline.h:42). `Clock::now() + request_budget` is the same value. It is also what the
   served request got before this quest, when `serve` took no deadline and the relayed Request made a fresh one. So
   these tests test what they tested before.
2. That deadline cannot hide what the tests check. Both tests expect 503 with nothing created or written: the stale
   group's refusal in `resolve_index_endpoints`/`relayed_shard`. With an 8 s budget a busy 503 from the deadline cannot
   happen in a single local call. That could only happen with a deadline already past, and the tests do not pass one.
3. Doc claims, checked against the merged code:
   - `deadline_of` is the relay's when relayed (search_views.cc:166-174, `relayed_deadline`, http_relay.h:53 and
     http_relay.cc:115-121).
   - The mark carries the deadline the request runs by (http_relay.cc:201).
   - A peer's serving deadline is the call deadline less `reply_allowance` 250 ms (write_route.h:63,
     write_route.cc:378 `served_by`). With less than that left, the forward is refused `unavailable` busy
     (write_route.cc:385-388, :407-411, :460-464).
   - In process, the relayer's own deadline is used (search_views.cc:1245).
   - The test switches XAPIAND_ROUTED_WRITE_LEFT (search_views.cc:1131-1135, `engine::sleep_for(wait)`) and
     XAPIAND_RELAYED_WRITE_DELAY (search_views.cc:1143-1152, `engine::sleep_for(until - now)`) match the two new table
     rows. test_relay_deadline_http.py's three nodes, the 100 ms LEFT and the 2xx-or-503, never-504 contract match its
     docstring (:4-18, :49-55).
   - `settings_saves` is keyed by the index (index_resolver_lru.h:134, a `SingleFlight<std::string, ...>`). It is
     joined once (index_resolver_lru.cc:809), and the requester re-applies its settings and loops only while they
     still differ (:804-820).
   - `settings_own` is now joined once, for the reload only (index_resolver_lru.cc:763). The rows "`settings_saves.join(`"
     and "`settings_own.join(`" (no ×2) are right.
   - The shard-groups.md maker row for `bound_of`, the in-place serve "runs by the request's own deadline" (the
     in-process `serve` at search_views.cc:1245 gets the request's deadline), and the `HttpRelay` sentence all match.
4. The quest's passages do not contradict root-close's. root-close's text in these docs is limited to the node.cc and
   manager.cc wait rows (request-deadline.md:219-223, the `SHUTDOWN_GRACE_MIN` row dropped) and the unbind bound
   sentence (shard-groups.md:65-67). None of it mentions relays, request deadlines or settings flights. A grep of
   docs/mechanisms for stale claims ("no request deadline", "fresh budget", "same budget", "settings_own ×2", the old
   relayed `read_chunk` sentence) finds only the new text.
5. The merge resolved cleanly in the quest's files. On the quest's whole file set, master's side since the merge base
   Xapiand:a842fe6b1 changed only request-deadline.md (8 lines) and shard-groups.md (4 lines). The merge's diff against
   its quest parent is exactly those lines, compared line for line. `git show --remerge-diff 4cf50e8c1` on the set is
   empty, so there was no hand resolution. Against its master parent, the merge differs only by the quest's own
   changes.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | request-deadline.md:35-36 says a forward "that arrives, or whose body ends, with less than the allowance left is refused busy ... before it runs". The body-end check exists only for a buffered body. A streamed forward is checked only on arrival (write_route.cc:407-412); its view starts while the body streams, and a late body end makes the view's own waits answer busy instead of refusing it unrun. | write_route.cc:407-412, :460-464 | Say "or whose buffered body ends" | doc states the relay deadline's refusals | "" |
| N2 | no | nit | main | The two stale-relay parity tests check status 503 without telling the stale-group refusal from a busy 503. With the full budget a busy 503 cannot happen, so nothing is hidden today. This is the same as before the quest. | test_cluster_parity_parts.cc:241, :284 | Optional: check the 503's body names the stale relay | test asserts the refusal's reason | "" |

## Not run

No build, test or probe job was run; the jobs queued at ba1c1992b are the lead's. The test_cluster_parity_parts change
is checked by reading only: it compiles and passes only if its queued job does. The claim that
tests/cluster/test_request_deadline.py's relayed case still answers 2xx under the relay's deadline (an 8 MiB stream over
11 s, a call deadline of arrival + 16 s less 250 ms) is reasoned, not run. I am a subagent, not a titled session.
