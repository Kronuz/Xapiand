> Status: CURRENT (2026-12-17) quest `query-floor` A1-A4, macOS: range counts and range searches on C-logs against
> v1.0.0-alpha.11, before and after each change, and the final full-harness table at the prospect 4e676ab bump. C-logs
> meets D198 on every range, term_range and sort class; C-wiki `and` and `phrase` miss (1.06-1.15x X) and the bump
> slowed them 10-15%: both carried by quest `query-floor-wiki` (D221).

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
(prospect/docs/perf/two-phase-source.md), with termdict 3f13708 and automata a289a07 at prospect's own pins.
prospect eef601d..4e676ab also brings prefix, wildcard and fuzzy expansion (inside phrases too, with a per-segment
byte budget), a minimum-match OR, the field pool's reader and new strata, completion and journal pins. The master
merge before it (Xapiand:3ecd513b2) changes no query on these paths beyond an id-range check every GET's route runs.
Rounds e5, the reruns (jobs 261217-062853-7fec67, -062853-76458c,
-062853-7f7391, -062854-88ce8f, -062854-428868; strict, macOS; base S at fix 2 Xapiand:444ba0a3d; new S at the bump
Xapiand:b8ba49455, built by 261217-030831-33fa3d; each against X; both arms run binaries copied to the scratch `bin/`),
median over five rounds (min-max). The first pass (261217-030836-d3755f .. -030842-55d189) raced a profile in the
slot and gave the same verdicts.

| Class | base S ms | new S ms | X ms | base S/X | new S/X | new/base | X A/A |
|---|---|---|---|---|---|---|---|
| p50 range_size/count | 6.61 | 7.02 | 10.4 | 0.637 (0.578-0.676) | 0.687 (0.555-0.772) | 1.061 (1.026-1.219) | 0.980 (0.815-1.076) |
| p50 range_size/search | 10.7 | 11.1 | 19.3 | 0.559 (0.509-0.645) | 0.557 (0.515-0.648) | 1.053 (0.926-1.153) | 0.923 (0.861-1.181) |
| p50 range_time/count | 6.7 | 5.58 | 9.35 | 0.754 (0.613-0.805) | 0.563 (0.510-0.703) | 0.761 (0.680-0.899) | 0.970 (0.895-1.275) |
| p50 range_time/search | 10.8 | 9.01 | 16.9 | 0.627 (0.540-0.662) | 0.553 (0.477-0.598) | 0.835 (0.819-0.863) | 1.032 (0.957-1.154) |
| p50 term_range/count | 2.03 | 0.539 | 1.59 | 1.277 (1.124-1.404) | 0.353 (0.322-0.376) | 0.253 (0.248-0.308) | 1.026 (1.017-1.179) |
| p50 term_range/search | 2.74 | 1.22 | 1.94 | 1.417 (1.219-1.521) | 0.656 (0.590-0.731) | 0.466 (0.412-0.484) | 1.032 (0.956-1.153) |
| p99 range_size/count | 18.6 | 20.2 | 24.9 | 0.707 (0.673-1.039) | 0.741 (0.685-0.833) | 1.047 (0.781-1.366) | 1.002 (0.747-1.026) |
| p99 range_size/search | 41.6 | 42.4 | 51.9 | 0.745 (0.642-1.098) | 0.737 (0.678-0.819) | 0.951 (0.805-1.227) | 0.926 (0.860-1.185) |
| p99 range_time/count | 15.7 | 17.1 | 30.2 | 0.510 (0.488-0.553) | 0.577 (0.459-0.678) | 1.079 (1.018-1.213) | 1.041 (0.816-1.227) |
| p99 range_time/search | 27.8 | 28.4 | 70.3 | 0.384 (0.349-0.402) | 0.420 (0.377-0.508) | 1.045 (0.999-1.083) | 1.060 (0.941-1.222) |
| p99 term_range/count | 15.6 | 18.2 | 31 | 0.555 (0.447-0.588) | 0.599 (0.508-0.675) | 1.144 (1.041-1.275) | 0.971 (0.879-1.121) |
| p99 term_range/search | 27.5 | 31 | 64.2 | 0.432 (0.400-0.464) | 0.502 (0.474-0.565) | 1.130 (1.028-1.218) | 1.007 (0.958-1.202) |

Verdict: a win for term_range at p50, and every range class meets D198 at the median.

- term_range takes 75% less time at p50 as a count (0.253, every round 0.248-0.308) and 53% less as a search (0.466,
  0.412-0.484), far outside the A/A: 0.35x and 0.66x X, from 1.28x and 1.42x.
- range_time at p50 is 17-24% faster (0.761, 0.835); the search's every round sits at 0.82-0.86, the count's worst
  round (0.899) inside the A/A's spread.
- Losses stated: p99 term_range/count is 14% slower (1.144, every round above 1.04) and term_range/search 13%
  (1.130), the wide ranges under `status:200` that now test the range on each candidate (prospect's A2 shows the
  same). p99 range_time/count is 8% slower (1.079, every round above 1.0) and p50 range_size/count 6% (1.061, every
  round above 1.02), both inside the X A/A's per-round spread (0.82-1.23), so small and not proven. Each stays under
  the margin (0.42-0.69x X).
- Against D198 after the bump, every range class meets 0.8 at the median; two cells have a round above it: p99
  range_size/count (worst 0.833) and p99 range_size/search (0.819).

### range_time counts: the column scan's floor in this file set

range_time/count (p50 0.86x X after fix 2) is a range alone, so prospect counts it with `source_scorer::next`, a scan
of the slot's column. Under `count_task` in profile 261216-183300-8d9170 (all count classes together, 6,788
samples): the column cursor's advance 1,299, the column's value reads 783, `accept` 1,093 (about half of it
memcmp), postings 720 (term_range's term). `accept` is at its floor in src/multivalue/range.cc: one length test
and two bound compares on a single value, and inlining the compares lost (change 2). The rest of a count is
prospect's column cursor, outside this quest's file set; a range count that reads no column (a points or
block-bounds index over the slot) is a prospect design, not a fix here.

## A4: the final table

S at the bump (Xapiand:b8ba49455, binary `bin/xapiand-S-b8ba49455`) against X (v1.0.0-alpha.11), speed-floor's full
harness (Xapiand:37f4fec42 driver, closing harness Xapiand:ec4e6d937) on the kept query sets: C-wiki's first 50,000
documents and C-logs' first 200,000, three timed runs of each query after a warm pass, concurrency 1. "final" is one
`exclusive` round per corpus (jobs 261217-085509-2786e1 wiki, 261217-085510-245dd1 logs), the table A4 asks for;
beside it the five `strict` rounds f2 (wiki 261217-062854-cc82bd, -062855-2c2c9a, -062855-53332a, -062856-87acb8,
-062820-1cb4e3; logs 261217-062854-0d5cd8, -062855-86de8f, -062855-0b81b3, -062410-ae0c95, -062856-e4210f), median
(min-max) of the per-round S/X. S and X ms are the final round's.

### C-wiki

| Class | S ms | X ms | S/X, final | S/X, five strict rounds | D198 |
|---|---|---|---|---|---|
| p50 and/count | 0.338 | 0.295 | 1.146 | 1.171 (0.742-1.270) | **misses** |
| p50 and/search | 0.525 | 0.481 | 1.093 | 1.039 (0.807-1.247) | **misses** |
| p50 or/count | 0.381 | 0.736 | 0.517 | 0.500 (0.482-0.564) | meets |
| p50 or/search | 0.776 | 1.29 | 0.604 | 0.532 (0.495-0.615) | meets |
| p50 phrase/count | 0.353 | 0.308 | 1.145 | 1.044 (0.770-1.281) | **misses** |
| p50 phrase/search | 0.4 | 0.351 | 1.141 | 1.031 (0.828-1.297) | **misses** |
| p50 term/count | 0.255 | 0.544 | 0.469 | 0.517 (0.404-0.607) | meets |
| p50 term/search | 0.588 | 0.922 | 0.638 | 0.632 (0.522-0.746) | meets |
| p99 and/count | 0.608 | 1.29 | 0.472 | 0.451 (0.363-0.495) | meets |
| p99 and/search | 1.35 | 1.97 | 0.686 | 0.804 (0.518-1.130) | meets |
| p99 or/count | 0.622 | 3.06 | 0.203 | 0.180 (0.151-0.191) | meets |
| p99 or/search | 1.81 | 9.72 | 0.186 | 0.177 (0.095-0.252) | meets |
| p99 phrase/count | 0.644 | 0.608 | 1.059 | 1.142 (0.969-2.392) | **misses** |
| p99 phrase/search | 0.866 | 0.778 | 1.113 | 0.894 (0.632-2.104) | **misses** |
| p99 term/count | 0.467 | 0.838 | 0.557 | 0.605 (0.374-0.668) | meets |
| p99 term/search | 0.821 | 2.05 | 0.400 | 0.415 (0.358-1.038) | meets |

### C-logs

| Class | S ms | X ms | S/X, final | S/X, five strict rounds | D198 |
|---|---|---|---|---|---|
| p50 agg_histogram/search | 112 | 125 | 0.898 | 0.765 (0.670-0.832) | **misses** |
| p50 agg_stats/search | 65.7 | 89.8 | 0.732 | 0.706 (0.652-0.772) | meets |
| p50 agg_terms/search | 82 | 108 | 0.756 | 0.735 (0.687-0.844) | meets |
| p50 range_size/count | 7.17 | 9.82 | 0.730 | 0.603 (0.539-0.714) | meets |
| p50 range_size/search | 11.2 | 17.1 | 0.654 | 0.559 (0.393-0.610) | meets |
| p50 range_time/count | 5.76 | 8.24 | 0.699 | 0.504 (0.422-0.574) | meets |
| p50 range_time/search | 9.43 | 16.1 | 0.587 | 0.491 (0.420-0.555) | meets |
| p50 sort_size/count | 1.87 | 54.5 | 0.034 | 0.017 (0.010-0.018) | meets |
| p50 sort_size/search | 24.7 | 80.7 | 0.306 | 0.268 (0.234-0.293) | meets |
| p50 sort_time/count | 0.513 | 68.1 | 0.008 | 0.012 (0.008-0.014) | meets |
| p50 sort_time/search | 38.2 | 89 | 0.430 | 0.407 (0.371-0.505) | meets |
| p50 term_range/count | 0.529 | 1.54 | 0.344 | 0.326 (0.277-0.383) | meets |
| p50 term_range/search | 1.37 | 1.88 | 0.728 | 0.656 (0.592-0.785) | meets |
| p99 agg_histogram/search | 120 | 154 | 0.779 | 0.747 (0.640-0.838) | meets |
| p99 agg_stats/search | 86.7 | 95.3 | 0.910 | 0.737 (0.649-0.785) | **misses** |
| p99 agg_terms/search | 94.9 | 148 | 0.643 | 0.747 (0.630-0.833) | meets |
| p99 range_size/count | 17.7 | 24 | 0.737 | 0.678 (0.588-0.852) | meets |
| p99 range_size/search | 37.4 | 53.3 | 0.702 | 0.720 (0.614-0.847) | meets |
| p99 range_time/count | 19.4 | 29.8 | 0.650 | 0.509 (0.452-0.576) | meets |
| p99 range_time/search | 32.1 | 66.1 | 0.486 | 0.431 (0.396-0.487) | meets |
| p99 sort_size/count | 18 | 81.1 | 0.222 | 0.250 (0.189-0.265) | meets |
| p99 sort_size/search | 62.3 | 114 | 0.548 | 0.473 (0.419-0.526) | meets |
| p99 sort_time/count | 19.3 | 104 | 0.185 | 0.205 (0.156-0.237) | meets |
| p99 sort_time/search | 71.1 | 149 | 0.479 | 0.549 (0.429-0.638) | meets |
| p99 term_range/count | 19.3 | 32.7 | 0.590 | 0.581 (0.427-0.754) | meets |
| p99 term_range/search | 29.8 | 60 | 0.497 | 0.452 (0.386-0.532) | meets |

Verdict: C-logs meets D198 on every class A4 asks of this quest; C-wiki `and` and `phrase` miss, and two C-logs
aggregation cells miss in the exclusive round. By D221 (Xapiand:876cbdb3e) this quest measures and states those
rows; their 0.8, and the prospect bump's 10-15% regression on C-wiki below, are carried by quest
`query-floor-wiki`.

- Every range, term_range and sort class meets 0.8 at p50 and p99 in the final round (0.008-0.737) and at the
  median of the five strict rounds. The dry run's C-logs misses (range counts 1.11-1.59x, term_range/search p50
  1.63x) are now 0.34-0.74x.
- C-wiki misses at p50 on and/count 1.15x X, and/search 1.09x, phrase/count 1.15x, phrase/search 1.14x, and at p99
  on phrase/count 1.06x and phrase/search 1.11x. The five strict rounds agree at p50 (1.03-1.17 at the median);
  p99 and/search sits on the line there (0.804, 0.52-1.13). The dry run had and/count p50 0.93, and/search 1.06,
  phrase/search p99 1.05: no change of this quest targets these classes, and the bump made them slower (e6 below).
- C-logs agg_histogram/search p50 (0.898) and agg_stats/search p99 (0.910) miss in the exclusive round and meet at
  the strict median (0.765, 0.737), each straddling in the dry run too (0.878 and 0.762). This quest leaves a search
  with aggregations on its old path (fix 1 keeps the spy when `_aggs` is asked). In the exclusive round X ran
  agg_histogram at p50 13% faster than its strict median (125 against 143 ms) and S 6% slower (112 against 106): one
  round cannot place these cells on either side of 0.8.
- Not query classes, stated for completeness: peak_rss misses on both corpora (1.14x wiki, 1.11x logs, final);
  indexing rate and disk meet.

## C-wiki `and` and `phrase`: the bump against fix 2 (e6)

C-wiki, five `strict` rounds (jobs 261217-063016-0c5f97, -063018-9e4d23, -063019-373071, -063020-64d341,
-063021-486bea): base S at fix 2 (Xapiand:444ba0a3d), new S at the bump (Xapiand:b8ba49455), each against X, arms
rotating. Median (min-max):

| Class | base S ms | new S ms | X ms | base S/X | new S/X | new/base | X A/A |
|---|---|---|---|---|---|---|---|
| p50 and/count | 0.363 | 0.417 | 0.358 | 1.002 (0.876-1.157) | 1.132 (1.074-1.610) | 1.152 (1.030-1.450) | 1.041 (0.937-1.196) |
| p50 and/search | 0.605 | 0.668 | 0.552 | 1.085 (0.919-1.244) | 1.120 (1.067-1.621) | 1.104 (0.958-1.408) | 1.063 (0.922-1.211) |
| p50 or/count | 0.399 | 0.411 | 0.769 | 0.499 (0.457-0.632) | 0.537 (0.487-0.629) | 1.030 (0.783-1.207) | 1.023 (0.955-1.140) |
| p50 or/search | 0.927 | 0.851 | 1.47 | 0.664 (0.468-0.716) | 0.607 (0.538-0.739) | 1.031 (0.918-1.086) | 1.079 (0.910-1.148) |
| p50 phrase/count | 0.36 | 0.378 | 0.358 | 0.989 (0.685-1.135) | 1.210 (1.024-1.432) | 1.145 (0.976-1.337) | 1.091 (0.992-1.330) |
| p50 phrase/search | 0.419 | 0.44 | 0.414 | 0.995 (0.721-1.102) | 1.191 (1.014-1.408) | 1.104 (0.971-1.400) | 1.113 (1.011-1.279) |
| p50 term/count | 0.284 | 0.356 | 0.575 | 0.455 (0.451-0.599) | 0.549 (0.522-0.781) | 1.325 (1.119-1.420) | 0.946 (0.858-1.060) |
| p50 term/search | 0.646 | 0.712 | 0.931 | 0.702 (0.585-0.832) | 0.711 (0.644-1.176) | 1.170 (0.861-1.620) | 0.972 (0.802-1.078) |
| p99 and/count | 0.695 | 1.06 | 1.35 | 0.477 (0.449-0.548) | 0.804 (0.444-1.118) | 1.531 (0.857-1.993) | 0.976 (0.859-1.216) |
| p99 and/search | 1.63 | 2.38 | 1.97 | 0.833 (0.550-0.901) | 1.164 (0.792-2.432) | 1.497 (1.088-3.106) | 0.940 (0.817-1.324) |
| p99 or/count | 0.662 | 0.667 | 3.43 | 0.169 (0.154-0.229) | 0.204 (0.174-0.447) | 1.047 (0.913-1.981) | 1.071 (0.911-1.315) |
| p99 or/search | 2.12 | 2.16 | 10.3 | 0.181 (0.166-0.299) | 0.204 (0.169-0.389) | 1.147 (0.785-1.240) | 1.049 (0.981-1.217) |
| p99 phrase/count | 0.633 | 0.661 | 0.65 | 0.941 (0.656-1.571) | 1.270 (0.885-3.121) | 1.016 (0.928-1.878) | 1.170 (0.993-1.556) |
| p99 phrase/search | 0.95 | 1.45 | 0.86 | 1.062 (0.600-1.458) | 1.693 (0.803-2.154) | 1.113 (1.024-1.680) | 1.306 (1.019-1.308) |
| p99 term/count | 0.508 | 0.54 | 0.92 | 0.620 (0.377-0.810) | 0.610 (0.399-1.729) | 1.446 (0.617-2.468) | 0.929 (0.739-1.081) |
| p99 term/search | 1.01 | 2.56 | 2.14 | 0.473 (0.362-1.042) | 1.083 (0.931-2.104) | 2.303 (1.554-3.571) | 1.005 (0.800-1.183) |

Per query (each query's median over the five rounds, new minus base), against X's own per-query A/A of 0.90-1.04:

| Class | Median added time | Queries slower |
|---|---|---|
| term/count, term/search | +0.079 ms, +0.082 ms | 40 of 40, 40 of 40 |
| and/count, and/search | +0.042 ms, +0.050 ms | 40 of 40, 36 of 40 |
| phrase/count, phrase/search | +0.036 ms, +0.037 ms | 24 of 26, 24 of 26 |
| or/count, or/search | +0.011 ms, +0.013 ms | 23 of 40, 23 of 40 |

Verdict: a regression. The bump slowed C-wiki's term, `and` and phrase queries against fix 2, by 10-15% at p50
(and/count 1.152, and/search 1.104, phrase 1.10-1.15, term 1.17-1.33), while `or` is unchanged (1.03); at p50 S/X
went from 1.002 to 1.132 on and/count and from 0.989 to 1.210 on phrase/count. Quest `query-floor-wiki` (D221)
owns it: locating the fixed cost and taking it back is its A1. Before it (base) `and` and phrase were already at X's
time (S/X 0.99-1.09 at p50), so the bump explains the step from about 1.0x to 1.13-1.21x, not the miss of 0.8.

- The added time is nearly constant per query (0.04-0.08 ms whatever the query's length or matches), on every
  term and `and` query, so it is a fixed cost per term query or per search, not a cost per match.
- Cause, not located: profile 261217-031247-19ecfc samples only the C-logs range queries, whose 5-30 ms hide a
  0.05 ms fixed cost; its differences from fix 2's profile are the two-phase source's own (`two_phase()`,
  `matches()`, `approx_advance` on the range's scorer). The bump brings, besides the two-phase source, termdict
  3f13708 (`cursor::seek(from, visit)`), automata a289a07, the term expansion and phrase byte budget, the
  minimum-match OR, the field pool's reader and new strata/completion/journal pins (prospect eef601d..4e676ab); that
  `or`, which looks its terms up the same way, stayed flat points away from the term lookup and toward the
  single-term and conjunction scorers' paths. A `sample` of C-wiki term/`and` queries at both arms would name it.
- The floor these classes sit on: the harness's client floor (a trivial request to the same server) is 0.21-0.32
  ms on S and 0.20-0.44 ms on X across e6, f2 and the final round, and X answers and/count in 0.30-0.41 ms at p50.
  0.8x X is 0.24-0.33 ms, S's own term/count time (0.25-0.34 ms): meeting it asks an `and` or phrase query to cost S
  no more than a single-term count does now, or a shorter request path for every query.
