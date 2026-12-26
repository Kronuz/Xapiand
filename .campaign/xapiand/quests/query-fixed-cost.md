# query-fixed-cost: the per-request fixed cost, measured by stage and removed by mechanism

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status query-fixed-cost`.

## Outcome

The per-request fixed cost of a query (routing, gates, resolve, DSL, prepare, headers, write,
teardown) is split by stage at S and X and cut by mechanism, each change identity-proved, and the
C-logs agg_terms and agg_stats cells meet 0.8x X. The design check (Xapiand:8908f7b79) showed the
C-wiki misses sit in the engine stage at the median (and/count 1.63x X, phrase/count 2.02x), not in
fixed cost, so C-wiki's 0.8x moves to the engine quests and speed-floor (D231); this quest's table
states how much of each C-wiki class's gap it closes.

## Acceptance criteria

- A1 [artifact] `docs/design/query-fixed-cost.md`: the request's fixed cost split by stage (parse,
  routing, lookup, open or pin, serialize, write, teardown) for a missing-id GET and an and/count at S
  and X, measured under `strict` at master, each stage at file:line, with the change per stage and its
  predicted cut; reviewed (lens design) before code.
- A2 Per change, an identity test across builds: every response's status, headers and body equal
  between the before and after binaries, with a check that fails on one changed byte (a mutant); a
  cached value also reads correctly after a settings change on a live index, a delete and recreate,
  and with nested `twitter` and `twitter/user`. Each change's cut is proved by the per-stage stamp
  deltas under `strict` (A/A beside them); the wall before/after, median and p99, is the
  no-regression check, in `docs/perf/query-fixed-cost.md`.
(Criterion A3 moved to quest query-fixed-cost-table: lead, 2026-12-26, architecture review
Xapiand:6b77e9b8d, section 4; the final table is measured on master after this landing.)
- A4 The suite passes at the landed code; TSan on the changed request path when a change touches
  threads or loops.

## Contracts

Consumes the HTTP request path and the shard map lookup; changes no wire or disk format and no
response byte (A2's identity).

## Decisions

- Lead, 2026-12-24 (D231, design check Xapiand:8908f7b79): F1, F2 and F6 restate the split at the
  median, place S's probe overhead (12-22 us) by stage, and include the C-logs agg cells. F3: change
  5 (a resolved-route cache) is dropped; a read fast path in pass_gates when no delete is pending,
  plus a cheaper IndexResolverLRU hit, replaces it (one resolver cache, never two). F4 is A2's
  cross-build identity. F5: A3 is scoped to the fixed-cost cut and the C-logs agg cells; C-wiki's
  0.8x moves to engine-stage-split and the prospect quests it names, and speed-floor gates it.

- Lead, 2026-12-24 (D230): D198's floor stands; query-floor-table lands its table as the record and
  this quest carries the misses. Design first (A1), since the remaining cost is spread across stages.

- Lead, 2026-12-24 (design re-check, Xapiand:428967fcb): F7 fixed at Xapiand:e7c4c171e (the
  residual per class at engine parity); N8 makes the stamp deltas A2's proof of each cut; N10, the agg
  cells read over five exclusive rounds; N12 (the fast path's test through pass_gates, no cluster
  server) and N13 (a settings change on a live index in idcross) are this quest's tests; N11
  (QueryDSL and prepare, 10.6-14.2 us, unranked) is split before change 5 is ranked final.

Lead, 2026-12-26 (converge): ruling: The class is evidence rounds that fail outside the quest's code: suites timed out under host load (00b862, 44c144, 87c86b; bc0cc4 passed), the build-slot race voided dependents (dbffbc, 5a7b35, c15cc3; reported to campaign-v3 as msg-705), and every C-wiki load at master 3f22590d2 ends with an uncommitted merge's seg-18.sx (5 of 5 loads in cd48af and 396160, kept after a reopen in 4c0893), a strata defect (hunt row; reported to strata). The design that ends it: (1) A2's stamp deltas and wall check, and A3's gating C-logs agg cells, are measured on C-logs loads that pass the clean-load check unchanged; (2) C-wiki rows are stated, not gating (A3 already says so), on the dirty load with its size and the leftover named beside each row, until strata's fix is pinned; (3) each measurement job builds its own binaries inside the job, with no --after across jobs of different --env, so no slot stamp can void it; (4) the suite runs once at the landing head. No criterion changes and the clean-load check is not weakened.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-26 (converge): ruling: Per the architecture review Xapiand:6b77e9b8d (.campaign/xapiand/reviews/query-fixed-cost-architecture.md), no code change: revert the harness's reload loop and the corpus split; hold each load's stop 60 s through the landed stopdelay.py (engine-stage-split's load_clean) so its merges commit, gate on loadstate.sh unchanged, and time every arm on a clone of that one load checked again after its stop; C-wiki gates A2's wall check with the review's pre-stated reading rule (section 3, item 6); every job of the quest that builds, the TSan included, builds in its own command with no --after; the suite runs once at the landing head with 60 minutes; A3's final table splits to a quest on master (query-fixed-cost-table); the two server-dependent halves (change 2's condition 2, change 4b's skip) move to a quest after cert-ca-replace; A1's design doc drops its dirty-load ratios.; the count resets after a design-lens APPROVE reviewed after it.

- Lead, 2026-12-26 (split, architecture review Xapiand:6b77e9b8d section 4): A3, the final table, moves to
  query-fixed-cost-table, measured on master after this landing; its gating C-logs cells cannot move by
  this branch (fixed cost 142-146 us of 60-80 ms). Change 2's second condition and change 4's
  `Server::shards` skip move to query-fixed-cost-server, after cert-ca-replace; not this landing's criteria.

## May land early

Measurement harness and docs (A1's profile scripts, the design doc).

## Tasks

- T1 A1's stage split and the design (docs; performance, strong tier, high effort).
