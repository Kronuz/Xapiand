> Status: CURRENT (2026-12-16) quest `query-floor` A1-A3, macOS: range counts and range searches on C-logs against
> v1.0.0-alpha.11, before and after each change. A1 and A2 are measured wins; the last section locates the next
> hotspot, a range in a conjunction scanning its column, which lies in prospect.

# query-floor: range queries decode only what the range needs

D198 asks every query class of speed-floor's harness to run at most 0.8x the time of the final Xapian-only release
(X, v1.0.0-alpha.11) at p50 and p99. speed-floor's macOS dry run (docs/perf/speed-floor.md on its branch,
Xapiand:37f4fec42) missed on C-logs' exact counts over ranges (1.11-1.59x X) and on `term_range` searches (p50
1.63x X).

## Where the time went

speed-floor's profile of S on the 120 C-logs range queries (job 261208-140950-c97d4a, macOS `sample`, 30 s): 52% of
the samples in `prospect::exhaustive_search::scan` are in `MultipleValueRange::accept`
(src/multivalue/range.cc), which builds a `StringList` over the candidate's value and walks it per candidate. Its
self time sits at one instruction (+443 in that binary): the list's iterator structs are written as two 8-byte stores
and read back as one 16-byte load, a store-forwarding stall, before any comparison runs. Every C-logs document holds
one value per field, so there is no list to walk at all.

## Changes

1. **Values read in place** (Xapiand:6969cdb2e). A value without the list magic is its own bytes: the source
   compares it against its bounds directly. A list is read in place by `ValueList`, which checks each length and
   skips a trailing empty value exactly as StringList's iterators do, so a malformed or odd list is refused or
   accepted as before. LE reads one length; GE and the range walk the lengths, as the old `back()` did.
2. **Bounds compared inline** (Xapiand:743ddfa61, reverted in Xapiand:b31e054f7): a byte loop in place of
   `std::string_view::compare`'s memcmp call, two per candidate. A loser: no measurable effect.

## Identity

`tests/test_query_floor.cc` checks MultipleValueRange, GE and LE against the StringList rules they replace:

- every range query of the harness (`logs.ranges.jsonl`: 42 `@timestamp` date ranges, 39 `size` integer ranges),
  each source built from the query DSL (`getQuery`'s description holds it), on a sweep of the values the field
  takes, on the values a second either side of each bound, and on lists of them of every shape (sorted, unsorted,
  empty values first, inside and trailing, the magic alone, cut short, with trailing bytes);
- 300,000 random values (lists, lists cut short, plain bytes) against 400 random bound pairs.

## Method

- **Arms**: S at base (Xapiand:206bd3e8c, whose `src/` is master Xapiand:5d3000833) and S at each change, both
  Release, AppleClang, `-G Ninja`, x86_64, built in the quest's slot into one build directory; X is speed-floor's
  fresh build at cfc2a5b80 (job 261208-130549-06e894, sha256 dc1447f7...).
- **Driver**: speed-floor's `harness/closing_floor.py` (Xapiand:37f4fec42) over the closing harness at
  Xapiand:ec4e6d937: per arm, load C-logs' first 200,000 lines into a fresh directory (`--processors 4 --shards 1`,
  X `--solo`), then one warm pass and 3 timed runs of every query, as a top-10 search and as an exact count, at
  concurrency 1. Queries: the 120 range queries (40 `range_time`, 40 `range_size`, 40 `term_range`).
- **Rounds**: one `strict` job per round, five rounds; each round runs the driver once per S arm, each against its
  own X run, the arms' order rotating by round. S/X is per round; the table gives the median and range of the five.
- **A/A**: X against X, the two X runs of a round.
- Host: Intel Core i9-9980HK (8 cores, 16 threads), 32 GiB, macOS 15.8.1, APFS, shared with other agents' light
  jobs.

## Results

### Change 1: values read in place

Base Xapiand:206bd3e8c against Xapiand:6969cdb2e; rounds 261208-153055-0bdedc, -153100-4dda4d, -153105-254763,
-153109-8c018f, -153113-e7b4c2 (strict, about 2.3 minutes each). Medians over the five rounds, the range of the five
per-round ratios in parentheses; X ms is the median of all ten X runs. "new/base" is S at the change over S at base,
round by round; "X A/A" is a round's first X run over its second, the noise of an arm-to-arm ratio.

| Class | S base ms | S new ms | X ms | base S/X | new S/X | new/base | X A/A |
|---|---|---|---|---|---|---|---|
| p50 range_size/count | 11.9 | 10.1 | 10.3 | 1.171 (1.104-1.403) | 1.002 (0.954-1.030) | 0.836 (0.743-0.911) | 1.007 (0.954-1.039) |
| p50 range_size/search | 14.2 | 12.7 | 19.2 | 0.771 (0.683-0.840) | 0.688 (0.630-0.713) | 0.907 (0.810-0.947) | 1.036 (0.840-1.126) |
| p50 range_time/count | 11.1 | 9.92 | 8.42 | 1.337 (1.143-1.529) | 1.217 (0.861-1.251) | 0.866 (0.696-0.947) | 1.000 (0.809-1.181) |
| p50 range_time/search | 14.4 | 12.4 | 16.2 | 0.876 (0.814-0.971) | 0.771 (0.691-0.838) | 0.870 (0.786-0.990) | 1.020 (0.933-1.044) |
| p50 term_range/count | 2.82 | 2.24 | 1.53 | 1.877 (1.499-1.988) | 1.468 (1.197-1.611) | 0.765 (0.684-0.942) | 0.975 (0.843-1.078) |
| p50 term_range/search | 3.28 | 2.75 | 1.82 | 1.858 (1.533-2.036) | 1.519 (1.411-1.644) | 0.854 (0.780-0.889) | 0.957 (0.881-1.152) |
| p99 range_size/count | 41 | 36.5 | 25.9 | 1.683 (1.351-1.751) | 1.442 (1.199-1.554) | 0.931 (0.793-1.012) | 0.919 (0.865-1.054) |
| p99 range_size/search | 52.3 | 43.3 | 53.8 | 0.994 (0.918-1.035) | 0.793 (0.629-0.886) | 0.870 (0.768-0.943) | 0.934 (0.667-1.112) |
| p99 range_time/count | 33.5 | 30.2 | 29.8 | 1.118 (1.089-1.276) | 1.012 (0.959-1.087) | 0.899 (0.797-0.967) | 1.005 (0.979-1.006) |
| p99 range_time/search | 44.1 | 39.6 | 69.5 | 0.617 (0.609-0.669) | 0.575 (0.497-0.614) | 0.895 (0.855-0.967) | 1.054 (0.821-1.106) |
| p99 term_range/count | 31.6 | 28.5 | 31.2 | 1.096 (1.005-1.173) | 0.928 (0.881-1.018) | 0.897 (0.845-0.962) | 0.984 (0.822-1.034) |
| p99 term_range/search | 40 | 35.5 | 62 | 0.683 (0.630-0.769) | 0.561 (0.459-0.789) | 0.914 (0.753-1.021) | 0.950 (0.809-1.005) |

Verdict: a win, and not the margin.

- At p50, S at the change is faster than S at base in every round in every class: 7-24% less time at the median
  (new/base 0.765-0.907), with each class's worst round at 0.889-0.990. The X A/A medians sit at 0.957-1.036, so the
  gain clears the noise at the median. Per round the A/A spans 0.81-1.18, so a single round tells nothing.
- At p99 the medians are 0.870-0.931. Two classes have a round above 1.0 (range_size/count 1.012,
  term_range/search 1.021).
- Against D198 (S/X at most 0.8 at p50 and p99), losses stated as losses: every count class still misses. p50
  range_size/count is 1.00x X, range_time/count 1.22x, term_range/count 1.47x; at p99, range_size/count is 1.44x,
  range_time/count 1.01x, term_range/count 0.93x. term_range/search still misses at p50 (1.52x X). The searches
  now meet the margin elsewhere: range_size and range_time at p50 (0.69, 0.77) and at p99 (0.79, 0.58), and
  term_range at p99 (0.56).
- Cost: the range scan's CPU time per query drops by the same 7-24%. At p50 S spends 0.6-1.8 ms less per range count
  than before (11.9 to 10.1 ms on range_size/count, 2.82 to 2.24 ms on term_range/count).

### Change 2: bounds compared inline (a loser, reverted)

Change 1 (Xapiand:6969cdb2e) against change 2 (Xapiand:743ddfa61); rounds 261208-174505-8e0005, -174509-8a6ad6,
-174512-f5ebd6, -174515-9608d2, -174518-554ce8. Columns as above, "e2/e1" change 2 over change 1.

| Class | S e1 ms | S e2 ms | X ms | e1 S/X | e2 S/X | e2/e1 | X A/A |
|---|---|---|---|---|---|---|---|
| p50 range_size/count | 10.2 | 9.92 | 10.3 | 1.041 (0.944-1.043) | 0.977 (0.795-1.101) | 0.984 (0.813-1.117) | 0.991 (0.940-1.020) |
| p50 range_size/search | 11.9 | 12.2 | 18.5 | 0.643 (0.608-0.756) | 0.653 (0.597-0.708) | 1.070 (0.959-1.121) | 0.929 (0.867-1.039) |
| p50 range_time/count | 10.2 | 9.16 | 8.58 | 1.223 (1.052-1.276) | 1.113 (0.949-1.270) | 0.947 (0.787-1.110) | 0.990 (0.944-1.036) |
| p50 range_time/search | 12.5 | 12.2 | 15.8 | 0.812 (0.709-0.895) | 0.678 (0.592-0.878) | 0.962 (0.927-1.038) | 0.957 (0.758-1.043) |
| p50 term_range/count | 1.97 | 2.04 | 1.62 | 1.235 (1.178-1.365) | 1.282 (1.226-1.392) | 0.966 (0.884-1.179) | 1.028 (0.929-1.153) |
| p50 term_range/search | 2.54 | 2.65 | 1.79 | 1.366 (1.307-1.441) | 1.456 (1.295-1.537) | 1.007 (0.989-1.053) | 1.027 (0.901-1.174) |
| p99 range_size/count | 36.2 | 35.4 | 24.8 | 1.526 (1.259-1.653) | 1.476 (1.250-1.684) | 0.996 (0.820-1.114) | 0.986 (0.893-1.177) |
| p99 range_size/search | 45.4 | 45.6 | 51.9 | 0.853 (0.728-0.999) | 0.916 (0.766-0.967) | 0.989 (0.888-1.112) | 1.012 (0.977-1.106) |
| p99 range_time/count | 27.9 | 26.4 | 29.7 | 0.938 (0.902-0.988) | 0.883 (0.794-1.003) | 0.985 (0.904-1.034) | 0.981 (0.894-1.016) |
| p99 range_time/search | 36.9 | 38.2 | 67.7 | 0.549 (0.508-0.591) | 0.563 (0.506-0.570) | 1.055 (0.932-1.092) | 1.008 (0.791-1.063) |
| p99 term_range/count | 27.6 | 27.5 | 31.2 | 0.923 (0.872-0.993) | 0.874 (0.849-1.039) | 0.991 (0.972-1.087) | 0.990 (0.839-1.226) |
| p99 term_range/search | 36.4 | 33.8 | 64.2 | 0.555 (0.514-0.593) | 0.531 (0.515-0.652) | 0.929 (0.853-1.019) | 1.009 (0.985-1.274) |

Verdict: a loser. The medians of e2/e1 run from 0.93 to 1.07, and every class's range straddles 1.0, inside the X A/A
band. With change 1 in place, the memcmp call is not where the time goes, so the change is reverted.

This second set of rounds also re-measures change 1 against X. At p50, range_size/count is 1.04x X,
range_time/count 1.22x, term_range/count 1.24x, and term_range/search 1.37x. Those are the same misses as in the
first set, and the counts' values move by up to 0.24 between the two sets of five rounds (term_range/count 1.47 in
the first). The interval of a five-round median on this shared host is about that wide.

## Where the time goes after change 1: A2's floor

Two profiles of the same 120 range queries, macOS `sample` for 30 s during 30 timed runs, on light jobs (shares only):
S at base (speed-floor's job 261208-140950-c97d4a, same `src/`) and S at change 1 (job 261208-182657-77a703). Each
share is of the samples under the query work (`prospect::exhaustive_search::scan` and `prospect::search_task`),
counting each site at its outermost frame.

| Site | Base | Change 1 | Where it lives |
|---|---|---|---|
| Query work (samples) | 16,430 | 15,503 | |
| `MultipleValueRange/GE/LE::accept` | 4,205 (26%) | 1,671 (11%) | src/multivalue/range.cc |
| Scoring (`conjunction_scorer`, `term_scorer`, `scale_scorer`, `source_scorer` `score()`) | 5,093 (31%) | 5,286 (34%) | src/engine/strata/search.cc (A1: counts score every match) and prospect |
| Value column: `values_plugin::column::cursor::advance` | 1,497 (9%) | 1,829 (12%) | prospect |
| Value column: `docvalues::column_view::value` (`packed_values::at`) | 1,718 (10%) | 1,924 (12%) | prospect |
| `postings_iterator::advance` (the term cover, `status`) | 893 (5%) | 1,025 (7%) | prospect |

Change 1 cuts `accept`'s samples by 60%. What remains there is the virtual call and two comparisons per candidate;
change 2 showed that the comparisons' memcmp call does not matter. So A2 has reached the floor of its file set
(src/multivalue/range.*). The rest of the range counts' time lies outside it:

1. **Scoring, 34%**: a count scores every match it never ranks (search.cc:714-715, A1). This is the largest item,
   and it is A1's, once cluster lands search.cc.
2. **The value column, 24%**: each candidate's value is fetched through the column's cursor and its packed values
   (prospect).
3. **Which side leads**: the source leads the conjunction and is checked on every document that holds a value,
   because the conjunction orders its children by cost. The source's cost is the column's document count (200,000),
   which is never below the term cover's, and a tie keeps the source first (prospect `conjunction_scorer`, the
   query's FILTER order in range.cc). Leading with the term cover instead would check the source only on the cover's
   candidates. Swapping FILTER's sides in range.cc would change the scores the source gives, so it is not open here;
   the cost estimate is prospect's and search.cc's.

## Where the time goes after cluster: what scores, what allocates

The same profile at the merged head (S at Xapiand:a36eaf147, cluster landed; job 261216-153548-dc4957, macOS
`sample` 30 s, light), counted at each site's outermost frame with `tools/shares.py` in the quest's scratch:

| Site | Change 1 (Dec 8) | Merged head |
|---|---|---|
| Query work (samples) | 15,468 | 14,279 |
| Exhaustive scan (`exhaustive_search::scan`) | 8,177 | 7,936 (56%) |
| Pruned top-k (`search_task` over one shard's segments) | 7,289 | 6,342 (44%) |
| `score()` under the exhaustive scan | | 2,212 |
| `score()` under the top-k | | 2,009 |
| The search's visitor (`run`'s `$_1`, which calls `m.score()` and the spy) | | 2,774 |
| `madvise` (top of stack) | 477 | 130, of which `~unpacker` 57 |

Two paths score matches nothing reads, and neither lies in `src/engine/strata/search.cc`:

1. **Searches visit every match.** `search_view` builds an `AggregationMatchSpy` for every request with a body
   (src/server/search_views.cc:2617), `_aggs` or not. A spy makes the search exhaustive: prospect skips nothing by
   score, the visitor scores every match (search.cc:882) and the handler sets `check_at_least` to all
   (src/database/handler.cc:1459-1463). Without `_aggs` the spy answers only `{"_doc_count": N}`, which the count
   prospect already keeps exactly gives too, except under a collapse (there `estimated` counts groups).
2. **Counts rank ten hits they never return.** COUNT reads its request as a search, so `limit` defaults to 10
   (search_views.cc:3264-3266) and a body's `_limit`/`_offset` apply (handler.cc:1388-1404); `count_view` answers
   only `estimated`. With k = 10 prospect's top-k scores each counted match its bound lets compete; with k = 0 it
   only counts (`count_task`).

The per-request unpacker (A3) is now 57 `madvise` samples in its destructor plus 59 elsewhere, under 1% of the query
work, down from the 32% that the quest cites from speed-floor's sub-millisecond profile.


### A1 fix 1: searches without aggregations run without a spy

Xapiand:8845377dc builds the aggregation spy only when the body asks for aggregations or the search collapses;
otherwise `aggregations` holds the exact total as `_doc_count`, as the empty spy did. The search then prunes by score
instead of visiting and scoring every match. Identity: tests/test_query_floor_count.cc (totals, hits and `_doc_count`
equal to the spied path's, one and three shards, three segments, erasures).

Rounds e3 (jobs 261216-172844-400140, -172845-52921a, -172847-118d23, -172848-c96f1c, -172850-a31827; strict, macOS;
base S at the merged head Xapiand:a36eaf147, new S at Xapiand:8845377dc, each against X), median over five rounds
(min-max):

| Class | base S/X | new S/X | new/base | X A/A |
|---|---|---|---|---|
| p50 range_size/search | 0.653 | 0.542 | 0.832 (0.767-0.887) | 1.007 |
| p50 range_time/search | 0.738 | 0.628 | 0.760 (0.657-1.106) | 0.959 |
| p50 term_range/search | 1.511 | 1.464 | 0.940 (0.883-1.008) | 0.986 |
| p99 range_size/search | 0.939 | 0.756 | 0.807 (0.788-1.160) | 0.962 |
| p99 range_time/search | 0.487 | 0.420 | 0.767 (0.698-0.910) | 1.158 |
| p99 term_range/search | 0.564 | 0.443 | 0.806 (0.706-0.823) | 0.977 |
| p50 counts (three classes) | 0.963-1.401 | 0.967-1.425 | 0.954-1.028 | 0.992-1.007 |

Range searches take 17-24% less time at p50 and 19-23% at p99; term_range searches 6% at p50 (inside the A/A's
spread) and 19% at p99. Counts are unchanged, as they never had a spy: they are fix 2's. Still missing D198 after fix
1: term_range/search p50 (1.46x X), every count class at p50 or p99 (term_range/count p50 1.43x, range_size/count
p99 1.57x, range_time/count p50 1.05x).

### A1 fix 2: a count asks for no hits and drops its sorter

Xapiand:9c489b20a sets `query_field_t::count` in `count_view` and `get_mset` honors it: the window is offset 0,
limit 0 over the URL and the body, so prospect only counts (`count_task`) instead of ranking ten hits nobody reads.
Xapiand:444ba0a3d also drops a count's sorter (still built, so its errors stay), since a sorter makes the search
visit and score every match. Identity: tests/test_query_floor_count.cc (totals equal the search's on two shards,
with ranges, URL and body windows, a query string, URL and body sorts and a collapse; `hits` empty; a sorted
count's `top` 0 while the sorted search's is above 0).

Rounds e4 (jobs 261216-183014-ae17c4, -183017-4b7827, -183020-68717e, -183024-7b220e, -183027-f97bee; strict, macOS;
base S at fix 1 Xapiand:56b4c927e, built by 261216-183004-ba4105; new S at Xapiand:444ba0a3d, built by
261216-183006-879dbc; each against X), median over five rounds (min-max):

| Class | base S ms | new S ms | X ms | base S/X | new S/X | new/base | X A/A |
|---|---|---|---|---|---|---|---|
| p50 range_size/count | 10 | 6.72 | 10.7 | 0.905 (0.880-0.947) | 0.640 (0.615-0.763) | 0.675 (0.660-0.788) | 1.031 (0.985-1.070) |
| p50 range_size/search | 10.6 | 10.9 | 19.9 | 0.532 (0.485-0.604) | 0.529 (0.493-0.708) | 1.083 (0.896-1.264) | 1.006 (0.912-1.053) |
| p50 range_time/count | 9.45 | 7.52 | 8.45 | 1.041 (0.899-1.260) | 0.861 (0.821-0.947) | 0.777 (0.664-0.866) | 1.051 (0.895-1.236) |
| p50 range_time/search | 10.4 | 10.8 | 16.4 | 0.648 (0.561-0.719) | 0.672 (0.520-0.718) | 1.000 (0.822-1.148) | 0.977 (0.938-1.023) |
| p50 term_range/count | 2.12 | 2.13 | 1.5 | 1.417 (1.272-1.524) | 1.435 (1.075-1.442) | 0.951 (0.895-1.132) | 0.997 (0.848-1.014) |
| p50 term_range/search | 2.81 | 2.74 | 1.82 | 1.506 (1.454-1.662) | 1.497 (1.185-1.608) | 0.982 (0.904-1.001) | 0.964 (0.839-1.119) |
| p99 range_size/count | 40.5 | 17.1 | 29.7 | 1.443 (1.258-1.703) | 0.589 (0.523-0.630) | 0.431 (0.358-0.492) | 0.966 (0.859-1.018) |
| p99 range_size/search | 41.3 | 37.9 | 54.7 | 0.788 (0.606-0.883) | 0.722 (0.585-0.765) | 1.026 (0.820-1.254) | 0.856 (0.808-1.161) |
| p99 range_time/count | 28.4 | 18.1 | 30.2 | 0.953 (0.700-1.007) | 0.598 (0.475-0.617) | 0.628 (0.562-0.655) | 1.002 (0.978-1.205) |
| p99 range_time/search | 28.8 | 30.4 | 72 | 0.414 (0.341-0.503) | 0.402 (0.375-0.484) | 1.034 (0.973-1.187) | 0.989 (0.890-1.132) |
| p99 term_range/count | 28.5 | 17.5 | 31.5 | 0.996 (0.880-1.074) | 0.504 (0.488-0.572) | 0.596 (0.560-0.682) | 0.865 (0.754-1.017) |
| p99 term_range/search | 29 | 28.7 | 61.4 | 0.474 (0.437-0.543) | 0.454 (0.436-0.518) | 0.989 (0.974-1.100) | 0.951 (0.854-1.079) |

Verdict: a win for range counts, none for term_range counts at p50.

- Range counts take 22-33% less time at p50 (range_size 0.675, range_time 0.777) and 37-57% less at p99
  (0.431-0.628); every round of those four cells is below 0.79, outside the A/A's band.
- term_range/count at p99 takes 40% less time (0.596), but at p50 it is unchanged (0.951, range 0.895-1.132, inside
  the A/A): its median query was not ranking much to begin with.
- Searches are unchanged (0.98-1.08, inside the A/A), as fix 2 touches only counts.
- Against D198, after fixes 1 and 2: every class meets 0.8 at p99 (0.40-0.72). At p50 three still miss:
  term_range/search 1.50x X, term_range/count 1.44x, range_time/count 0.86x. range_size/count (0.64) and the two
  range searches (0.53, 0.67) meet it.

Round 1 (ae17c4) does not count as evidence: its slot ran the A3 profile (261216-183300-8d9170, at another commit)
between the build of its base arm and the round. The two did not overlap: the profile ended at 19:26:56, round 1
began at 19:51:21, and the profile only ran the copied binary `bin/xapiand-S-444ba0a3d`, which its build had written
at 19:24. Fix 2 over rounds 2-5 alone, median (min-max), round 1 beside it (`tools/rounds.py` in the quest's
scratch):

| Class | new/base, rounds 2-5 | new/base, round 1 | new S/X, rounds 2-5 | new S/X, round 1 | X A/A, rounds 2-5 |
|---|---|---|---|---|---|
| p50 range_size/count | 0.717 (0.660-0.788) | 0.672 | 0.642 (0.615-0.763) | 0.640 | 1.010 (0.985-1.070) |
| p50 range_size/search | 1.091 (0.992-1.264) | 0.896 | 0.539 (0.518-0.708) | 0.493 | 1.011 (0.920-1.053) |
| p50 range_time/count | 0.793 (0.728-0.866) | 0.664 | 0.889 (0.821-0.947) | 0.841 | 1.023 (0.895-1.233) |
| p50 range_time/search | 1.060 (0.995-1.148) | 0.822 | 0.675 (0.574-0.718) | 0.520 | 0.987 (0.938-1.023) |
| p50 term_range/count | 0.941 (0.895-1.003) | 1.132 | 1.329 (1.075-1.442) | 1.435 | 0.934 (0.848-1.014) |
| p50 term_range/search | 0.960 (0.904-0.988) | 1.001 | 1.391 (1.185-1.608) | 1.497 | 0.904 (0.839-1.119) |
| p99 range_size/count | 0.444 (0.358-0.492) | 0.394 | 0.581 (0.523-0.630) | 0.621 | 0.941 (0.859-1.018) |
| p99 range_size/search | 0.957 (0.820-1.254) | 1.054 | 0.661 (0.585-0.740) | 0.765 | 0.852 (0.808-1.161) |
| p99 range_time/count | 0.613 (0.562-0.646) | 0.655 | 0.592 (0.475-0.617) | 0.604 | 0.997 (0.978-1.205) |
| p99 range_time/search | 1.004 (0.973-1.187) | 1.056 | 0.430 (0.375-0.484) | 0.402 | 0.965 (0.890-1.132) |
| p99 term_range/count | 0.612 (0.560-0.682) | 0.564 | 0.521 (0.488-0.572) | 0.504 | 0.857 (0.754-0.922) |
| p99 term_range/search | 0.983 (0.974-1.100) | 1.012 | 0.460 (0.436-0.518) | 0.437 | 0.925 (0.854-1.079) |

Rounds 2-5 give the same verdict: range counts 21-28% less time at p50 and 39-56% at p99, searches and
term_range/count at p50 unchanged. Round 1 falls outside rounds 2-5's range in four p50 cells, both ways (the two
range searches and range_time/count faster, term_range/count slower), with its own X A/A at 1.236 on
range_time/count: a noisy round, not one the profile explains, since the two never ran at once. It changes no
verdict, so it is dropped as the tool's race requires.

## A3: where the time goes after fix 2

Profile job 261216-183300-8d9170 (S at Xapiand:444ba0a3d, macOS `sample` 30 s on the 120 range queries as searches
and counts), counted at each site's outermost frame (`tools/shares.py` and `tools/split.py` in the quest's scratch):

| Site | Samples | Share of query work |
|---|---|---|
| Query work (prospect's tasks) | 11,776 | 100% |
| Counts (`count_task`): matching only, `score()` 0 | 6,788 | 58% |
| `score()` (all under the searches' top-10) | 4,316 | 37% |
| Range filter (`source_scorer::next`/`advance`: column reads and `accept`) | 4,237 | 36% |
| `MultipleValueRange::accept`, of which memcmp ~1,070 | 2,189 | 19% |
| Postings advance | 1,600 | 14% |
| `madvise` / `free` / `malloc` | 63 / 152 / 231 | under 4% |
| msgpack unpacker | 36 | 0.3% |

A3 does not apply: the per-request unpacker is 36 samples and `madvise` 63, 0.3% and 0.5% of the query work, so
there is nothing to reuse. Outside prospect's tasks the request path (HTTP, `search_view`, `count_view`,
`Shard::get`, `OwnedDocView`) is about 5% of the busy samples.

### The next hotspot: a range in a conjunction scans the column forward

Per query (e4's new arm, median of five rounds), term_range is bimodal. S beats X on wide ranges and on frequent
terms (0.23-0.75x), and loses 2-8x on narrow ranges (900 s, 3600 s) with a mid-frequency term: `status:302` with a
900 s range is 3.4-3.8 ms in S and 0.45-0.49 ms in X (queries 87, 102: 7.6x, 5.9x), `status:404` with 900 s 3.7-4.4 ms
against 0.8-1.0 ms (query 90: 4.6x). Those queries set the class's p50.

prospect's `source_scorer` (include/prospect/operators.hh) is not two-phase: `advance(t)` scans the slot's column
from `t` until a value the range accepts. In a conjunction led by the term, the first advance past the range scans
the column to its end, and an advance before it scans up to the range's start, so the query reads and tests about
every value of the slot (200,000) whatever the term's frequency. X tests the range only on the term's candidates.
prospect's conjunction already runs two-phase children (`approx_advance` and `matches()`, search.hh:690-726); a
`source_scorer` whose approximation is the slot's present ordinals and whose `matches()` is `accept` costs one value
per candidate in a conjunction and keeps its scan when it runs alone. The change lies in prospect's repository,
outside this quest's file set.

### Probe: a two-phase `source_scorer` (prospect, not landed)

A scratch copy of prospect (eef601d) whose `source_scorer` is two-phase: `approx_next`/`approx_advance` step over the
slot's present ordinals, `matches()` runs `accept`, and `next`/`advance` scan as before (a 30-line change in
include/prospect/operators.hh). S at the head built against it, one round, `quiet light`, beside S at
Xapiand:444ba0a3d, each against X, with the driver's `--check`: counts agree with X on all 120 queries in both arms
(kept 120, dropped 0; the 118 top-10 order differences against X are ranking ties, the same in both arms).

| Class | base S ms | probe S ms | X ms | probe/base | probe S/X |
|---|---|---|---|---|---|
| p50 term_range/count | 2.34 | 0.518 | 1.93 | 0.221 | 0.334 |
| p50 term_range/search | 3.23 | 1.33 | 2.21 | 0.411 | 0.726 |
| p99 term_range/count | 16.0 | 17.4 | 32.7 | 1.086 | 0.538 |
| p99 term_range/search | 29.7 | 33.1 | 67.2 | 1.115 | 0.506 |
| other range classes | | | | 0.86-1.19 | 0.44-0.73 |

One light round, so the other classes' ratios are noise (this round's X A/A runs 1.02-1.49). The narrow-range
term_range queries go from 3.5-4.7 ms to 0.38-1.16 ms, X's order (queries 87, 90, 95, 102). The cost: a wide range
under the frequent `status:200` tests the range on each of the term's candidates where the scan leapfrogged, 10-20%
slower (13.9 to 17.0 ms, still 0.56x X). That loss sets term_range's p99, which stays under 0.8.

### The prospect bump: a two-phase `source_scorer` (prospect:4e676ab)

Xapiand:39ba3a619 pins prospect 4e676ab, where prospect-two-phase-source landed the probe's change
(prospect/docs/perf/two-phase-source.md), with termdict 3f13708 and automata a289a07 at prospect's own pins. No
Xapiand source changes. Rounds e5 (jobs 261217-030836-d3755f, -030838-39891e, -030839-955e50, -030841-a184d6,
-030842-55d189; strict, macOS; base S at fix 2 Xapiand:444ba0a3d; new S at the bump Xapiand:b8ba49455, built by
261217-030831-33fa3d; each against X), median over five rounds (min-max):

| Class | base S ms | new S ms | X ms | base S/X | new S/X | new/base | X A/A |
|---|---|---|---|---|---|---|---|
| p50 range_size/count | 6.73 | 7.09 | 11 | 0.645 (0.490-0.740) | 0.597 (0.529-0.675) | 0.945 (0.914-1.208) | 1.036 (0.856-1.053) |
| p50 range_size/search | 11 | 11.1 | 19.9 | 0.578 (0.507-0.608) | 0.563 (0.504-0.606) | 0.921 (0.891-1.175) | 1.019 (0.979-1.092) |
| p50 range_time/count | 7.25 | 5.12 | 9.11 | 0.783 (0.625-0.840) | 0.577 (0.565-0.707) | 0.754 (0.635-0.897) | 1.068 (0.960-1.197) |
| p50 range_time/search | 11.1 | 8.58 | 16.8 | 0.662 (0.535-0.705) | 0.545 (0.500-0.629) | 0.774 (0.742-0.951) | 1.112 (0.940-1.190) |
| p50 term_range/count | 2.11 | 0.525 | 1.53 | 1.212 (1.052-1.549) | 0.355 (0.316-0.366) | 0.249 (0.233-0.297) | 1.132 (0.993-1.169) |
| p50 term_range/search | 2.73 | 1.25 | 1.84 | 1.416 (1.237-1.759) | 0.726 (0.619-0.788) | 0.458 (0.422-0.545) | 1.117 (0.975-1.169) |
| p99 range_size/count | 19 | 19.8 | 29.8 | 0.637 (0.614-0.855) | 0.720 (0.602-0.834) | 1.045 (0.865-1.161) | 0.994 (0.813-1.228) |
| p99 range_size/search | 45.9 | 42.2 | 59.8 | 0.799 (0.712-0.837) | 0.749 (0.623-0.789) | 0.919 (0.735-1.015) | 1.002 (0.897-1.281) |
| p99 range_time/count | 16.3 | 16.9 | 30.1 | 0.546 (0.508-0.790) | 0.560 (0.499-0.567) | 1.037 (0.708-1.347) | 0.892 (0.829-1.000) |
| p99 range_time/search | 32.1 | 29.6 | 67.8 | 0.477 (0.414-0.606) | 0.412 (0.392-0.493) | 0.870 (0.732-1.238) | 0.989 (0.750-1.058) |
| p99 term_range/count | 16.2 | 18 | 31.5 | 0.542 (0.494-0.690) | 0.570 (0.525-0.600) | 1.102 (0.969-1.164) | 0.993 (0.889-1.036) |
| p99 term_range/search | 28.9 | 30.7 | 64.3 | 0.462 (0.442-0.624) | 0.445 (0.441-0.471) | 1.070 (0.924-1.099) | 0.895 (0.766-1.029) |

Verdict: a win for term_range at p50, and every range class meets D198.

- term_range takes 75% less time at p50 as a count (0.249, every round 0.233-0.297) and 54% less as a search (0.458,
  0.422-0.545), far outside the A/A: 0.36x and 0.73x X, from 1.21x and 1.42x.
- range_time at p50 is 23-25% faster at the median (0.754, 0.774), but its worst rounds (0.897, 0.951) sit inside the
  A/A's spread (up to 1.19): likely a win, not a proven one. The range_size cells and every p99 cell are inside the
  A/A (0.87-1.10).
- Loss stated: p99 term_range/count is 10% slower at the median (1.102, 0.969-1.164) and term_range/search 7%
  (1.070), the wide ranges under `status:200` that now test the range on each candidate (prospect's A2 shows the
  same, 1.08-1.10 of main). Both stay well under the margin (0.57x, 0.45x X).
- Against D198 after the bump, every range class meets 0.8 at p50 and p99 at the median: the closest are p99
  range_size/search 0.749 (worst round 0.789), p50 term_range/search 0.726 (0.788) and p99 range_size/count 0.720
  (one round at 0.834).

### range_time counts: the column scan's floor in this file set

range_time/count (p50 0.86x X after fix 2) is a range alone, so prospect counts it with `source_scorer::next`, a scan
of the slot's column. Under `count_task` in profile 261216-183300-8d9170 (all count classes together, 6,788
samples): the column cursor's advance 1,299, the column's value reads 783, `accept` 1,093 (about half of it
memcmp), postings 720 (term_range's term). `accept` is at its floor in src/multivalue/range.cc: one length test
and two bound compares on a single value, and inlining the compares lost (change 2). The rest of a count is
prospect's column cursor, outside this quest's file set; a range count that reads no column (a points or
block-bounds index over the slot) is a prospect design, not a fix here.
