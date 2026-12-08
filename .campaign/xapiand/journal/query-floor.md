# query-floor: journal

State: waiting on jobs 261208-152712-9203d2 261208-153011-4a4b0e 261208-153015-19b9d0 261208-153055-0bdedc 261208-153100-4dda4d 261208-153105-254763 261208-153109-8c018f 261208-153113-e7b4c2 261208-154210-91d1df
Quest: .campaign/xapiand/quests/query-floor.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

A2 experiment 1 (Xapiand:6969cdb2e): range sources read values in place (single value: its own bytes; a list:
`ValueList`, StringList's walk without its iterators). Jobs: S build at base 261208-152712-9203d2 (206bd3e8c,
`src/` = master 5d3000833), S build at the change 261208-153011-4a4b0e, identity tests 261208-153015-19b9d0,
five strict rounds 261208-153055-0bdedc, -153100-4dda4d, -153105-254763, -153109-8c018f, -153113-e7b4c2.

Setup (scratch `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor`): X is speed-floor's
v1.0.0-alpha.11 binary (fresh job 261208-130549-06e894 at cfc2a5b80, sha256 dc1447f7...), copied to `bin/xapiand-X`;
C-logs 200k slice and `logs.ranges.jsonl` (the 120 range_time, range_size, term_range queries) copied from
speed-floor's data. `round.sh OUT K NAME=BIN ...` runs speed-floor's driver (Xapiand:37f4fec42
`harness/closing_floor.py`, closing harness Xapiand:ec4e6d937) once per S arm, each against X, arms rotating by
round; `compare.py EXPDIR base new` gives per class S/X per arm, new/base and the X-against-X A/A.

## Next

1. When the rounds finish: `python3 compare.py ab/e1 base new`; record in docs/perf/query-floor.md.
2. Profile S at the change on the range queries (driver `--profile 30`), pick experiment 2 from what is left.
3. Mutant job queued: 261208-154210-91d1df (`--fails-without --for A2` at Xapiand:0469cc9ce, local branch
   `query-floor-mutant-lt`: a single value equal to the start refused); rerun it if the fast path changes.
4. At the round's end: State "ready for review", then `--for A2` identity job at the final commit.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A2 | pending: identity 261208-153015-19b9d0, mutant 261208-154210-91d1df; rounds above |

## Result

<pending>

## Rulings I made

- Profile: speed-floor's job 261208-140950-c97d4a at the same `src/` (master 5d3000833 = a5bbdf111 in `src/`).
  `MultipleValueRange::accept`'s self time sits at +443 (disassembly of that S binary): the StringList iterator
  structs written as two 8-byte stores and read back as one 16-byte load (a store-forwarding stall), per candidate.
- X binary reused from speed-floor's fresh build at cfc2a5b80 (same sha256), not rebuilt.
- The A/A beside each A/B is X against X: each round runs X twice (once beside each S arm).
- "Fails without the change": the change keeps every result, so no test can tell it from the code it replaces; the
  identity test's teeth are shown at a mutant of the change instead.
