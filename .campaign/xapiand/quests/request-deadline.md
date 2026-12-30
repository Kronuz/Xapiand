# request-deadline: One request deadline, fully shared: schema saves, shares by remaining attempts, forwarded deadlines

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status request-deadline`.

## Outcome

Every request carries one deadline from its arrival, and every wait it causes anywhere in the
cluster takes a share of it sized by the attempts still possible: a schema save during a write, a
forwarded request at the serving node, a search's statistics and part rounds and fan-out relays.
A healthy cluster never answers a needless 503, 504 or partial result for time it reserved for a
retry that cannot happen. Started from cluster's third converge decision (cluster.md) and the
eleventh re-check (reviews/cluster-correctness.md); split off by D204.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 (moved back to cluster by D205) U1: a write that adds a field saves the schema within the request's deadline (deadline passed
  through schemas_lru, ClusterSchemas::replace, Server::replace_attributes and
  ShardMap::replace_attributes into lookup_until); test: replace_attributes with no root leader by
  t0 + 1 s answers unknown within 1.5 s; a mutant restoring `lookup` fails it.
- A2 (moved back to cluster by D205) S1: shares count only the attempts still possible (search parts and statistics:
  `min(2 - attempt, order.size() - at)` plus `later`; write forwards: the targets `untried` can
  still name); test: a one-replica part needing 700, 1100 and 1500 ms of a 2000 ms budget answers
  whole each time (the reviewer's probe .scratch/xapiand/review-cluster-correctness/r91_rf1_share.*);
  a mutant halving the share fails it.
- A3 N-g, N-h: a forwarded request carries the forwarder's deadline to the serving node, and
  fan_view shares by the shards still to answer; each with a test and a mutant.
- A4 No fixed or fresh bound on any request path: a grep table in
  `docs/mechanisms/request-deadline.md` lists every wait with its source of time (the how-it-works
  note); a closure-first review checks it.
- A5 Security delta findings from cluster's last security re-check (reviews/cluster-security.md,
  Commit Xapiand:42ff25864) that belong to the deadline: S10 (a closed cluster of one keeps founding
  a many-shard create past its deadline, holding the placement count) and S13 (`gone()`'s fixed 5 s
  nudge and undeduped inline leave); each with a test on the `replica_step` hook and a mutant. S11
  and S12 (forward_stream's length assumption, StreamedBody::resume cleared unlocked) are fixed in
  passing with a test each.
- A6 No deadline-taking API has a defaulted or self-made bound: `resolve_index_endpoints` still makes
  its own 8 s deadline when the caller passes none (cluster round 93, Doing 93), the same class as
  the DatabaseHandler fallback round 93 removed; every such API takes a required `cluster::WaitBound`
  (`deadline_of(request)` or `cluster::unrequested`), with the call-site table in the mechanism note.
- A8 (D211) Every wait a request or RPC can reach ends by its WaitBound, cluster or local, with a
  grep gate defined as in reviews/cluster-design.md "Converge ruling fourth check" W4 (matches event
  awaits, async_mutex, condition variables, SingleFlight joins, pins, read_applied and driver calls,
  `now() +` deadlines; excludes only bounded local CPU/I/O holders, each listed). Sites known: IndexGates
  write/enter/remove/pass (G1: 503 Retry-After past the bound; a cancelled remove decrements removers and
  removes_, wakes waiters and erases an idle entry under mtx_), nudge's peer ask (N1: min(bound, now + 5 s)),
  consensus reads via caught_up/read_applied (W1), shared settings loads and save_shards joined with each
  requester's token (W2, D208's shape), wide_search Pins::take (W3), pool take_turn at min(turn_timeout,
  bound) with a token at every caller (W4). Each with a fails-without test.
- A9 A streamed body's transfer is the client's time: a request's deadline for the work after its
  body starts when the body is complete, so a 40 MiB stream that takes 8 s to arrive is not answered
  503 "The root's record of ... is not available" (today `stamped` asks the root with
  remaining_ms=-3 after `ShardMap::changed` erased the cached record mid-body, shard_map.cc:143-146,
  search_views.cc:158-166, schemas_lru.cc:398-400); test: log-full-turn's two-copy stream case
  without its re-cache write (tests/cluster/test_replica_checkpoint.py) passes; probe
  261224-131934-416027 at master answers 503 without the fix.
- A7 [ci] CI green at the landed commit.

## Contracts

Consumes cluster's `cluster/deadline.h` (`request_budget`, `share`, `deadline_of`) as landed. Changes
no wire format: a forwarded deadline travels as remaining milliseconds in the existing RPC header
field if one exists, else a design note first.

## Decisions

- Lead, 2026-12-24: A9 from log-full-turn's attribution (journal, Xapiand:4e7957e92): the deadline covers the server's work, not the client's upload.

- D204 (lead): split from cluster; U1 and S1 deferred here from cluster's eleventh re-check.
- N-f (a slow body upload spends the deadline before the view runs) is the owner's call: default,
  keep arrival-time start; revisit only on the owner's word.
- The consensus transport's fail-fast on a failed dial is shared with Detent: a message to its lead,
  not this quest's code.

Lead, 2026-12-27 (converge): ruling: Not a fix loop: rounds 1-5 each built distinct criteria (A9; A6, A8 W3, A5 S10-S12; A8 W4/W1/N1, A5 S13, A3 N-h; A8 G1, A4; G1 seam, W2), no criterion reworked twice. The class is one: a wait a request or RPC can reach that does not end by that request's bound. Its sites are A4's table (docs/mechanisms/request-deadline.md, 77 rows, each with its source of time). The design that ends it: every deadline-taking API takes a required cluster::WaitBound with no default or self-made bound (A6), and the A8 grep gate (tests/test_request_deadline_waits.py, run in the suite) fails on any matched wait not in the table, so a new unbounded wait cannot land. Remaining: A3 N-g on consensus:ab917c9's Incoming::deadline (pin bump) and A4's two rows in cert-ca-replace's files, both mechanical once those land.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-27 (converge): ruling: Architecture review Xapiand:c806f3fa7: The class is one: a wait a request or RPC can reach that does not end by that request's bound. Its sites at this code are A4's table, and their completeness is shown by the compiler, not by patterns: the census (tests/test_request_deadline_census.py; reviews/request-deadline-architecture.md, job 261227-145225-2d1e1a) lists every task wait and every empty token in src, and each has a row. The wait gate is a regression net: it fails when the table and the tree disagree on a statement its patterns match and claims nothing about a wait written another way; "a new unbounded wait cannot land" is withdrawn. One increment lands here with no change in src: the claim restated, the census committed, rows for the 15 `await_asio` waits and the relay's push, three rows made true, D4 and D5 (a) fixed with their self-test cases. After it a shape that slips the patterns is a nit; a wait in src with no row is blocking. The design that ends the class is quest typed-waits (after the release, D233): src waits only through src/wait.h, whose waits take an `Until` made from a `WaitBound`, so the compiler rejects a wait with no bound; it deletes this gate. Remaining here: A3 N-g, A4's two open rows, the allowlist rows, and the owner's call on test_node.cc:1470.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-29 (converge): ruling: Architecture confirmation Xapiand:99aff8614 at Xapiand:157341a98: the ruling of Xapiand:338bfad99 stands unchanged. Rounds 8-10 closed its own remainders (A3 N-g, A4's two open rows, allowlist rows, D238) with no new wait primitive (census 261229-130808-bdfc86: 37 waits), gate patterns unchanged, no second mechanism; design approved. Nothing after 157341a98 changes the quest's code: the '6 evidence rounds' are reruns at journal-only heads and two one-commit revert mutants (Xapiand:2c0eb5580, Xapiand:ae71f9e55), the tool's false count (campaign-v3 msg-1531). Remaining: evidence, CI, the correctness re-check.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

None.

## Tasks

One contributor, implementation, strong tier, high effort.
