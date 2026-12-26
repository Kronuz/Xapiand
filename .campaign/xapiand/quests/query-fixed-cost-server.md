# query-fixed-cost-server: query-fixed-cost's server-dependent halves: change 2's second condition and change 4's Server::shards skip

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status query-fixed-cost-server`.

## Outcome

query-fixed-cost's two server-dependent halves, never built because cert-ca-replace holds
src/cluster/server.{h,cc}: change 2's second condition (the synchronous "cached, no tombstone" answer
through a Server method beside the view's bit, shard_map.cc:206) and change 4's skip of `Server::shards`
in `_impl` (a Server method for the own-root state). Started only if query-fixed-cost's stage-delta job's
`pa` arm still shows 2 us or more in the gates-and-records or the resolve stage; otherwise dropped with a
PLAN row (architecture review Xapiand:6b77e9b8d, section 4).

## Acceptance criteria

- A1 Each half's cut proved by the per-stage stamp deltas under `strict` with an A/A beside them, on a
  clean C-wiki load, and an identity test across builds with a mutant, as query-fixed-cost's A2.
- A2 The suite passes at the landed code; TSan on the changed request path.

## Contracts

Consumes cluster::Server; changes no wire or disk format and no response byte.

## Decisions

- Lead, 2026-12-26: start only on the 2 us condition above; the measurement that decides it is
  query-fixed-cost's stage-delta job.

## May land early

None.

## Tasks

- T1 Both halves (implementation, strong tier, high effort).
