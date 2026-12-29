# gen-cache-erase review: correctness

Commit: 507bd18
Verdict: CHANGES
Date: 2026-12-21

## Evidence I relied on

- build-test 261221-231310-b0d727 and TSan 261221-231315-95ba16, both at 368da27 (507bd18 adds
  docs/perf only): test.cc's stripe cases, differential.cc's `EraseModel` (an independent log of
  invalidations scanned per insert, 100k random ops over string, int, three-hash and ordered keys,
  stale tokens included), exception_safety.cc's erase sweep, and the TSan reader/filler/eraser/
  clearer race with a retired-version oracle. Enough for the stripe rule's values and races.
- Mutants m1-m11 (01be2a, 32097f, 16c6d2, 99dee9, 1124c6, 6f6dd6, ba86be, 28b926, 516e36, 5fa108,
  a8a332), each failing its named test: every clause of `stamp[stripe] <= g <= clock`, the shift,
  and the erase/clear destroy-after-release sites have a fails-without test.
- A4 261221-231452-fabe6e: every `get` cell within its A/A band.

## What I checked myself

Probes under `.scratch/xapiand/review-gen-cache-erase/` (rerun with `dtor_paths.sh` and
`ctor_cause.sh` as quest jobs):

- 261222-000517-516f17 (`dtor_paths.cc`, a forked child per case, alarm 10 s): where erase, clear
  and an overwrite destroy live values (another thread's `size()` times out while the lock is
  held), and whether a destructor that re-enters the cache on its own thread completes.
- 261222-002506-f45c32 (`ctor_cause.sh`, strict, 5 rounds): main's header against main's header
  plus one unused zero-initialized `std::array<uint64_t, 64>`.
- 261222-000518-65bcfa failed, my own error: it left the head's stamps unzeroed, and the bench's
  check inserts, which then refuse. Superseded by f45c32; not a finding.

Q1, stale fills. No interleaving lands a stale fill. Tokens are clock values with no stripe, so
a token read for one key and used on another is checked against that key's stripe, which refuses
it iff that stripe was invalidated after the read (conservative, correct). The check, the stamp
and the clock change under one exclusive hold (generation_cache.hh:387, :401, :414). The hash taken
before the lock reads only `seed_`, set at construction (:161) and never written; `Cache` can be
neither copied nor moved. A stripe is a function of the stored hash alone (bits 1-6), so a grow,
shift or clear cannot move a key between stripes. `g > clock` is refused. The 64-bit clock needs
2^64 invalidations to wrap. `clear()` stamps every stripe with the new clock, so every earlier
token is refused (clear_refuses_every_stripe, m3).

Q2, destruction after release. With nothrow-move Key and Value, the records-view shape
(`std::shared_ptr<const Kept>`), yes on every path, and the shift cannot throw there. 516f17:
erase, overwrite and clear destroy every live value after the lock. Destructors that call
`size`, `get`, `erase` and `try_insert` on the same cache all complete: clear's 64 re-entrant
inserts are all held, and the ordered Key works the same way. With a Key or Value whose move can
throw (copy relocation) it fails; see F1.

Q3, API. It is what D2 needs, and docs/API.md states it ("Generations and stripes"). The refusal
is per stripe. An erase of an absent key still stamps, which D3's absent answers and write erases
need. Overwrites are freed after release (F7). `stripe()` and `stripes` are public for
`view_fill_race`. D2 and the lifecycle table say "the global and stripe generations"; the library
returns one clock value. That is equivalent, but the design text should say one token (N2).

Q4, construct+destroy. The cause is zeroing the 512 bytes of `stamps_{}` (:433); nothing else in
construction changed. f45c32: the zeroed array alone on main's header costs +15.2% (26.3 to
28.9 ns, A/A band 8.7%), against the head's +18.9% (+4.1 ns) in fabe6e. `sizeof(Cache<int,int>)`
is 640 bytes (65bcfa's output). It does not matter for the consumer. records-view builds one Cache
per Node (D10), so the cost is 4 ns and 512 bytes once per node. No Xapiand source uses the
library today (`git grep` on master). The cell's label "64 int keys" is misleading: it constructs
an empty cache (N3).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | For a Key or Value whose move can throw (copy relocation), `erase` destroys live values under the exclusive lock: the erased entry's original (:253-254), the original of every entry it shifts back (:264), and on a shift throw every dropped tail entry (:260), which are values the erase removed. A destructor that takes the cache's lock then deadlocks. That contradicts API.md:112 ("a `Value` whose destructor ... takes the cache's own lock ... stalls neither readers nor writers"), ARCHITECTURE.md:108 ("no value is destroyed under the lock") and README's "Erased ... values are destroyed after the lock is released". API.md:108 concedes only the erased original. Records-view's `shared_ptr` is unaffected. | 516f17: copy-relocated erase(2) in a run of 8 destroys {2 3 4 5 6 7} under the lock; with the first shift copy throwing, the same six are under the lock and the size is 2 after; a re-entrant destructor on that type hangs (SIGALRM). Nothrow-move controls all pass. | Either (a) code: move the erased entry out unconditionally (it is leaving; a throwing move only loses it sooner), and on a shift throw hand the whole table to caller-owned storage (swap `slots_` into a `removed_all` destroyed after the lock) instead of `drop`ping the tail in place, with `dtor_paths.cc`'s copy-relocation cases as the fails-without test; or (b) docs: state on every site (API.md, ARCHITECTURE.md, README, CHANGELOG) that destruction after release, and re-entrant destructors, hold only for nothrow-move Key and Value, as the overwrite already says. | values dropped outside the lock | "" |
| N1 | no | nit | this branch | AGENTS.md still describes a clear-only cache: its test map and invariants omit erase and the stripes. Outside the quest's file set; the contributor flagged it for the lead. | AGENTS.md:11-29 | Lead: update with the landing. | docs truth | "" |
| N2 | no | nit | this branch | The records-view design says `get_with_generation` yields "the global and stripe generations" (D2, lifecycle "filling at g"); the library returns one clock value good for every key. | records-view.md:33-35, :106; docs/API.md "Generations and stripes" | records-view: say one token. | docs truth | "" |
| N3 | no | nit | this branch | The A/B cell "64 int keys: construct+destroy" times an empty cache's construction and destruction (bench.cc small_row: `C c; sink = c.size();`), not 64 keys. | bench/bench.cc small_row; docs/perf/README.md table | Rename the cell to "construct+destroy (empty)". | measurement labels | "" |
| N4 | no | nit | main | `grow()` has the same shape as F1 for copy-relocated types: the old table's originals are destroyed under `try_insert`'s lock (:179, the local `next` after the swap). It predates this branch and is not a removal. Hunt candidate if (a) is chosen for F1. | generation_cache.hh:179-190 | Hunt row. | values dropped outside the lock | "" |

## Not run

- No Linux or arm64 run of the probes, and no ASan run of the exception paths. CI covers those
  platforms; ASan is not part of this quest's gates.
- No measurement of `try_insert` or `erase` cost (A4 covers the hit path only), and none of the
  refused-fill rate under records-view's absent-index workload (the records-view quest's A4 row).
- The F1 fix's test is the next round's required probe: rerun `dtor_paths.sh` at the fix, and with
  (a) every case must report nothing under the lock and the re-entrant copy-relocation case must
  exit 0.
