# delete-race-whole: A DELETE racing foreign-schema writers leaves the index whole: either fully deleted or fully present

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status delete-race-whole`.

## Outcome

A DELETE of an index that races writers creating it with a foreign schema ends with the index
either fully deleted (404 after, no schema, no documents) or fully present (its schema and the
writes acknowledged after the DELETE), never half-whole. Today
tests/test_index_delete_http.py's "foreign-schema writers racing a DELETE leave the index whole
(10 races)" still fails on master after one-delete landed (D10/Q5, a tombstoned record refused by
place with 503, was its fix): job 261223-212313-b34220 at duplicate-boot-clock's head (merge-base
master 1d15be9f5) printed (204, False, 200, [204, 503]) and (404, False, 404, [204]); the hunt row
(hunt.md:700) shows the same class since 2026-12-09. The cause is found first, then fixed where it
is, and the test runs its 10 races 20 times without a miss.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 The race's cause, named in the journal from a repro with logs (which step leaves the index half-whole: the DELETE's tombstone, place's refusal, a writer's create after the tombstone clears, the schema write), before any change.
- A2 The race case passes 20 of 20 runs beside a full suite (`--cpus 8`), at the landed code; fails 1 or more of 20 at the base; a mutant of the fix is killed on a FAIL line.
- A3 No acknowledged write is lost and no 204 DELETE leaves documents readable: the test checks both values after every race.
- A4 The suite passes at the landed code; A5 [ci] CI green.

## Contracts

None beyond the behavior in Outcome.

## Decisions

- Lead, 2026-12-23: opened because the race fails suites of unrelated quests (duplicate-boot-clock) and one-delete's fix did not end it. The file set widens to the cause once A1 names it (start: src/database/index_delete.cc, src/database/pool.cc, src/cluster/shard_map.cc, src/cluster/membership_root.cc, src/cluster/rpc_methods.cc); files other quests hold are listed for the lead.

## May land early

None.

## Tasks

One contributor: implementation, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
- Lead, 2026-12-23: fix round 1 (F1) also changes src/index_resolver_lru.cc and .h, held by query-floor-wiki (different hunks). This quest lands after query-floor-wiki; the files move here when it lands, and this branch merges master then. A strict create whose schema is refused after the resolve (an untyped field, 412) leaving a record and settings is on main too: hunt row, not this quest's.
