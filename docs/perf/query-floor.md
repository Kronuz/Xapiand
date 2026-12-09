> Status: CURRENT (2026-12-08) quest `query-floor` A2, macOS: range counts and range searches on C-logs against
> v1.0.0-alpha.11, before and after each change. In progress.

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
