# query-floor-wiki: C-wiki term/and/phrase at 0.8x X, and the prospect bump's fixed cost

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status query-floor-wiki`.

## Outcome

C-wiki's sub-millisecond classes (term, `and`, phrase; count and search) and the two C-logs agg cells meet 0.8x X at p50 and p99 on macOS, and the 10-15% fixed cost per term/conjunction query that the prospect 4e676ab bump (query-floor) added is located and taken back or justified. Split from query-floor by D221: query-floor's exclusive finals (261217-085509-2786e1 wiki, -085510-245dd1 logs) miss on C-wiki p50 and/count 1.146, and/search 1.093, phrase/count 1.145, phrase/search 1.141; p99 phrase/count 1.059, phrase/search 1.113; C-logs agg_histogram/search p50 0.898 and agg_stats/search p99 0.910 (both meet at the strict rounds' median).

## Acceptance criteria

- A1 The bump's fixed cost is located: a profile of C-wiki term/`and` counts at both arms (fix 2 444ba0a3d and the bump b8ba49455, or their successors on master) names the function and repository (prospect, termdict, automata or strata) that holds the +0.04-0.08 ms per query, with job ids, at p50 and at the p99 tail e6 shows (term/search 2.30x the base arm, and/count 1.53x, and/search 1.50x); the change that removes it, or the measured reason it stays, in `docs/perf/query-floor-wiki.md`.
- A2 A sub-millisecond request-path profile on C-wiki names where S spends the time X does not (parse, plan, open, postings, response) per class, with the share each change targets.
- A2b The C-logs agg cells (agg_histogram/search p50, agg_stats/search p99: 65-125 ms searches on the aggregation path, not a sub-ms fixed cost) are profiled on their own, with five strict rounds deciding a cell that straddles 0.8 (exclusive 0.898 and 0.910, strict median 0.765 and 0.737).
- A3 Before and after per class, speed-floor's driver under `strict`, five rounds, one `exclusive` run for the final table, in `docs/perf/query-floor-wiki.md`, losses stated: every C-wiki class and the C-logs agg cells at most 0.8x X at p50 and p99 on macOS; results identical (an identity test per change).
- A4 [artifact] Changes in other repositories (prospect, termdict, automata, strata) land there with their own tests, and this repository's pins move to them in one commit.

## Contracts

No format, wire or API change; results stay identical.

## Decisions

D221 (lead, 2026-12-17): split from query-floor; C-logs met there. D198 applies: profile first, one change at a time, an A/A beside each A/B, stop at the margin or the third loser in a row and report.

- Lead, 2026-12-21 (e2/e3, docs/perf/query-floor-wiki.md): changes 1-3 land early once their identity jobs and the suite pass (May land early). C-wiki still misses at `and`/phrase p50 (0.96-1.13) and phrase p99 (0.87-0.97); the harness resolves about 10% (X against itself 0.90-1.09). Next: p4's per-class table picks the site among the engine (34% of S's server time), http_lib (27%) and the request path (about 25%), and the set widens there (Tasks). About half of S's client-side time is the Python driver itself, a fixed cost both arms pay that pulls every ratio toward 1; cutting it changes speed-floor's instrument, a gate change that waits for the owner's yes. A3's target stays as written.
- Lead, 2026-12-23 (r2 read): site M dropped (ab/nm doesn't confirm the bound: MallocMediumZone=0
  trades the medium madvise for large-zone map/unmap); change 4 reverted (no resolved win);
  agg_stats/search p99 on C-logs is noise (g1-g5: the same binaries reverse sign). Site E's files
  (src/index_resolver_lru.*, src/endpoint.*, src/manager.*) join the set; indexing-throughput
  released the LRU, which it never changed. A 7-15% site can't clear a 0.64-0.86 s latency
  phase's spread: this quest's deciding A/Bs may run a longer latency phase (a quest-local
  measurement, named in each job); the gate's harness and the A3 table's procedure stay as the
  quest file defines them, and changing those is the owner's call.
- Lead, 2026-12-23 (site E's unit): option (a). Site E (index resolution: 22-28% of the count
  classes' busy samples, 9-14% of search's in p5) is one change: its pieces land together and are
  measured as one A/B with an A/A, because a 1-6% piece cannot resolve inside the spread and the
  site can. Each piece keeps its own test and identity; the third-loser rule counts sites, not
  pieces. A3's target stands (every class at most 0.8x X at p50 and p99).
- Lead, 2026-12-23 (site E's files): src/database/wide_search.*, src/database/schemas_lru.* and
  tests/test_endpoint.cc join the set. `pass_gates` lives in src/server/search_views.cc, which
  indexing-throughput holds for S7: build it on this branch (gates decide landing, not starting);
  it joins the set when indexing-throughput lands, and this quest lands after it.

- Owner, 2026-12-23 (D224): A3's latency phase uses a C client under harness/latency/ (keep-alive
  HTTP/1.1, the same request bodies and order as speed-floor's driver, p50/p99 per class). The
  index phase and the gate's other phases stay on speed-floor's driver. Before/after reruns at
  master and at this branch with the C client; the r4 per-stage split rerun with it.

- Lead, 2026-12-23 (r5 read, docs/perf/query-floor-wiki.md "r5" at Xapiand:00416dcfd): with the
  C client, A3 is met at term, or, the `and` p99 cells and C-logs' agg cells; it misses at p50 for
  and/count 1.10x faster than X, and/search 1.09x, phrase/count 1.10x, phrase/search 1.11x (strict
  medians; A/A 0.87-1.16). For `and`, S is under X on every stage, so no site remains there. One
  site is left: phrase's Operation-Time, 0.025-0.034 ms over X's in the latclient passes and
  0.008-0.012 ms in the driver passes of the same job. It is the third site under D198: profile
  it first in both passes, so the excess is located before any change, then one change with its
  identity test, A/B beside an A/A. If it resolves, rerun the A3 table; if it does not (or the
  excess does not reproduce), A3 is reported as measured and the remaining gap goes to the
  owner. The target stands until then.

## May land early

Each change with its identity test once it is measured.

## Tasks

One contributor: performance, strong tier, high effort. The file set widens to the measured site when the profile names it.
