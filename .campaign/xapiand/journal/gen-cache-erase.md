# gen-cache-erase: journal

State: ready for review
Quest: .campaign/xapiand/quests/gen-cache-erase.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-21: API stated in generation-cache docs/API.md ("Generations and stripes"): one clock, a
  stamp per stripe (64 by the table's seeded hash, 1 for an ordered Key); try_insert commits iff
  stamp[stripe(key)] <= g <= clock; erase stamps one stripe, clear all. Next: tests, then code.
- 2026-12-21: round 1 code done at generation-cache:368da27 (header generation-cache:ab1bbef,
  shift-throw test generation-cache:5c8cc35, bench A/B generation-cache:6ff02ee, docs
  generation-cache:368da27). Local: ctest 7/7, TSan 6/6, every mutant killed (local runner).
  Mutant commits (parent 368da27) under refs/mutants/gen-cache-erase/ in generation-cache:
  m1 stamp ignored, m2 erase stamps all, m3 clear no stamps, m4 absent key no stamp, m5 no
  shift, m6 stamp check strict, m7 shift test home==gap, m8 future token accepted, m9 shift
  throw keeps the run, m10/m11 erase/clear destroy under the lock, m12 overwrite assigns under
  the lock.

## Next

1. Submit round 1 evidence (build-test, TSan, 12 mutants, strict A/B), cite the ids, then wait.
2. When the A/B passes: its table into docs/perf/README.md, then State ready for review again.

## Blocked on

Nothing blocking. Outside the file set, for the lead: AGENTS.md (repo map: test.cc and
differential.cc now cover erase; Load-bearing invariants: try_insert checks the key's stripe stamp
under the same lock erase/clear stamp it; "Readers share...; try_insert and clear take it
exclusively" now includes erase) is not updated. CMakeLists.txt untouched: the erase tests live in
the existing programs.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R1. One clock instead of a global generation plus stripe generations: every invalidation takes
  `++clock`, erase stamps its stripe, clear stamps all 64; `generation()` and
  `get_with_generation` return the clock, so one snapshot is good for every key and the hit path
  reads one word as before (no hash for a stripe on the read side). The contract's "generation()
  becomes the key's stripe generation where a key is given" is met by try_insert's per-stripe
  check; no keyed `generation(key)` overload (one way to take a snapshot). Signatures unchanged.
- R2. `stripe(key)` and `stripes` are public: the consumer's tests need keys of one stripe and of
  two (records-view `view_fill_race`), and the differential model needs the mapping.
- R3. An ordered (non-hashable) Key has one stripe: erase refuses every fill in flight there.
- R4. Erase shifts the probe run back (no tombstones), so `find` is unchanged (A4).
- R5. The invariant swept for A2 is "a value the cache stops holding is destroyed after release":
  erase, clear, and try_insert's overwrite (when Value's moves are nothrow; else as before).
