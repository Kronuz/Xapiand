# gen-cache-erase: journal

State: waiting on jobs 261222-005426-1cc277 261222-005458-e4ff1e 261222-005518-7336d8 261222-005537-5cc9bc 261222-005558-27f6ae 261222-005617-763a19 261222-005637-c12815 261222-005656-266164 261222-005716-f811b3 261222-005735-c2938e 261222-005757-dc0edf 261222-005816-4709c1 261222-005832-31f6b2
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
- 2026-12-21: all 15 jobs passed (mutants each failed their test with the intended FAIL line).
  A/B table committed to docs/perf/README.md at generation-cache:507bd18 (docs only).

- 2026-12-22: fix round 1 (review CHANGES at generation-cache:507bd18; F1 option a, N1, N3, N4).
  Code generation-cache:a0100d5: every mutation hands what it drops to the caller's `removed`
  (erased entry, overwritten value, grow()'s old table, whole table on clear() or a throwing
  move), declared before the lock; erase's shift and the overwrite move, never copy; a throwing
  move empties the table into `removed`; an overwrite looks the key up before growing. Tests:
  test.cc `drops_after_release` (MoveProbe/CopyProbe x hashed/ordered, sites erase, clear,
  overwrite, refused insert, grow, erase-shift-throws; then the same with re-entrant destructors
  under a 10 s watchdog), exception_safety.cc `run_overwrite` and "a throwing erase leaves the cache
  empty". Docs generation-cache:491ed83 (API, ARCHITECTURE, README, CHANGELOG, AGENTS N1, bench
  label N3). Local: test, exception_safety, differential, TSan test.cc pass; the reviewer's
  dtor_paths.cc reports nothing under the lock and every re-entrant case exits 0; the old header
  (507bd18) fails the new test.cc and exception_safety.cc; mutants m13-m22 (mutants2.py, refs
  refs/mutants/gen-cache-erase/m13..m22, parent 491ed83) all killed locally.

## Next

1. Jobs at generation-cache:491ed83 (pushed): build-test, TSan, mutants m13-m22, reviewer probe.
2. Lead: `campaign accept gen-cache-erase correctness --confirm F1=261222-005426-1cc277` once they pass.
3. Lead: `campaign brief` counts A4's 261221-231452-fabe6e as "ran other code" at 491ed83 (the header
   changed, though not `get` or construction: R9). Not rerun per the assignment; queue the A/B at
   491ed83 if the gate needs it. Round 1's A1 mutants m1-m9 still count; m10-m12 are stale (code
   changed) and replaced by m13-m20.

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
Fix round 1, at generation-cache:491ed83 (rows below are round 1's; these supersede where code changed):

| Criterion | Evidence |
|---|---|
| A1 | build-test 261222-005426-1cc277; fails-without: m14 throwing erase keeps the table (exception_safety) 261222-005537-5cc9bc, m21 no shift 261222-005757-dc0edf, m22 shift test home==gap (differential) 261222-005816-4709c1; round 1's m1-m4, m6, m8 where they still hold |
| A2 (F1) | build-test 261222-005426-1cc277 (test.cc drops_after_release, re-entrant destructors); fails-without: m13 erase copies 261222-005518-7336d8, m14 261222-005537-5cc9bc, m15 overwrite assigns 261222-005558-27f6ae, m16 grow drops old table 261222-005617-763a19, m17 try_insert removed under lock 261222-005637-c12815, m18 erase removed under lock 261222-005656-266164, m19 clear removed under lock 261222-005716-f811b3, m20 ordered overwrite assigns 261222-005735-c2938e |
| A3 | TSan 261222-005458-e4ff1e |
| A4 | 261222-005947-dda1f1 (lead: the A/B rerun at fix round 1, 491ed83); 261221-231452-fabe6e (get and construction unchanged at 491ed83: R9) |
| A5 | [artifact] README.md, CHANGELOG.md 2026-12-21, docs/API.md "Thread safety" and "Exception safety", ARCHITECTURE.md "Dropping values after the lock", AGENTS.md at generation-cache:491ed83 |

Probe (no criterion): reviewer's dtor_paths.sh at the fix 261222-005832-31f6b2.

Round 1:

| Criterion | Evidence |
|---|---|
| A1 | build-test 261221-231310-b0d727 (test.cc erase/stripe cases, differential.cc model runs, exception_safety.cc erase sweep); fails-without at mutants: m1 261221-231328-01be2a, m2 261221-231334-32097f, m3 261221-231340-16c6d2, m4 261221-231346-99dee9, m5 261221-231352-1124c6, m6 261221-231358-6f6dd6, m7 (differential) 261221-231404-ba86be, m8 261221-231411-28b926, m9 (exception_safety) 261221-231418-516e36 |
| A2 | build-test 261221-231310-b0d727 (test.cc dropped_values_destroyed_after_release); fails-without: m10 erase 261221-231424-5fa108, m11 clear 261221-231431-a8a332, m12 overwrite 261221-231439-bf602a |
| A3 | TSan build, all tests incl. test.cc erase_clear_race: 261221-231315-95ba16 |
| A4 | strict A/B, 5 rounds with A/A, main generation-cache:89a8195 vs head generation-cache:368da27: 261221-231452-fabe6e passed: every get cell within the A/A band; construct+destroy +4.1 ns (19%, outside its 16.4% band) for the 512 B of stamps; docs/perf/README.md |
| A5 | [artifact] README.md (Highlights, quick start, testing), CHANGELOG.md 2026-12-21, docs/API.md "Generations and stripes", ARCHITECTURE.md "Forgetting one key" at generation-cache:368da27 |

Mutant commits: refs/mutants/gen-cache-erase/<name> in generation-cache, parent 368da27, one line of
generation_cache.hh each (generator ~/.scratch/xapiand/gen-cache-erase/mkmutants.sh, mutants.py).

## Result

generation-cache `Cache` gains `erase(key)`, `stripe(key)` and `stripes` (64, or 1 for an ordered
Key). One clock orders invalidations; each stripe keeps the clock of its last one; `try_insert`
commits iff `stamp[stripe(key)] <= g <= clock`. Erased, cleared and overwritten values are destroyed
after the lock. Hit path unchanged within the A/A band (261221-231452-fabe6e, docs/perf/README.md);
construction +4.1 ns, sizeof(Cache) +512 B. Docs: docs/API.md "Generations and stripes",
ARCHITECTURE.md "Forgetting one key" and "Dropping values after the lock", CHANGELOG 2026-12-21.
Open: AGENTS.md (outside the set) still describes the pre-erase invariants.

## Rulings I made

- R6 (F1, option a). One rule for every Key and Value: a mutation never destroys a live value
  under the lock. Inside the table erase's shift and an overwrite move (never copy); grow()
  keeps copying for throwing-move types (strong insert) and hands its old table to `removed`
  (N4: same mechanism, fixed here). A move that throws in erase or an overwrite empties the cache
  into `removed` (basic guarantee; before: erase strong for the erased entry and dropped the tail
  under the lock, an overwrite kept a half-assigned value). Residual, documented in API.md and
  ARCHITECTURE.md: a Value with no move constructor "moves" by copy, so its originals are destroyed
  under the lock; not detectable by traits, no fix short of an O(capacity) rebuild per erase.
- R7. An overwrite never grows the table (key looked up first): grow()'s old table and a
  throwing overwrite's spill would otherwise share `removed.slots`.
- R8 (N3). The cell times an empty cache's construct+destroy, the per-cache fixed cost the
  review analyzed; renamed to "empty cache: construct+destroy" (ab.py, docs/perf), timing unchanged.
- R9. A4 not rerun: `get` (hit and miss) and construction are unchanged; only try_insert's
  overwrite/insert path changed, which A4 does not time.
- Class swept (F1): "a value the cache stops holding is destroyed after the lock". Sites: erase's
  entry (m13), erase's shift (m13), erase shift throw (m14), overwrite hashed (m15) and ordered
  (m20), grow's old table (m16), try_insert/erase/clear `removed` before the lock (m17/m18/m19),
  refused insert (test case). One value-checking case per site in test.cc drops_after_release.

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
