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

Pending.
