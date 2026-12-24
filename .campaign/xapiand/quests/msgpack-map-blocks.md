# msgpack-map-blocks: msgpack: one block per map, non-owning links inside a block (indexing-allocations S1)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status msgpack-map-blocks`.

## Outcome

A MessagePack map's bodies (keys and values) live in one block per map instead of one heap node per
element, as Xapiand's design docs/design/indexing-allocations.md (D2, S1; accepted at Xapiand:03517404c)
specifies: links inside a block do not own it (a value body's `_key`, msgpack_class.h:590,
msgpack_init.h:54), only a handle copied out of the block owns it; a nested body's `_parent` is taken
from the enclosing block's owning alias (msgpack_init.h:516, :625; msgpack_ctor.h:133); a map's first
block holds 8 keys; growth by `_put` chains blocks. Behavior and the wire format are unchanged.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 A counting test: decoding, modifying (including a nested map changed after a search) and destroying maps of 1, 8, 9 and 1,000 keys allocates one block per map plus chained growth, and allocations equal frees; fails without the change.
- A2 The existing test suite and fuzz corpus pass unchanged (decode, encode, modify, compare byte for byte), and ASan/UBSan is clean.
- A3 Xapiand's indexing count at S1 (indexing-allocations, its counted mode) moves by the design's S1 delta: a map's index 40.0 / 30.1 to about 4 / 3 per document on C-logs / C-wiki, measured after the pin moves.
- A4 [ci] CI green on msgpack's main at the landed commit.

## Contracts

<What this quest provides or consumes (APIs, formats, protocols), stated precisely enough that a
quest depending on it can start before it lands.>

## Decisions

- Lead, 2026-12-23 (design check CHANGES D1-D4 on the lifecycle table): the block model makes ownership a rule set (in-block aliases, `away`, anchors, pins, orphan marks) and each review finds a new hole of F1's or F2's class, so the model is in question, not the rule. Next step is a bake-off, before more code: (a) the lifecycle table with D1-D4 fixed, against (b) main's ownership unchanged (every body its own control block) with its memory from a msgpack-private pool: `allocate_shared` and the map's hash nodes through a pool allocator whose chunk holds a map's bodies, freed bodies back on the pool's free list, the pool owned by the control blocks' allocator state (no cycle, churn reuses). Decided by allocations per document on C-logs / C-wiki at S1, CPU per document, peak memory under the review's churn loops, and the number of ownership rules; a prototype of each runs the counting test and the review's probes. R6 and R7 wait on it.
- Lead, 2026-12-23 (fix round 1, journal R6, R7): R6 accepted: eager reclaim through a per-slot `away` count on the moved-out handle's deleter, and a parent anchor that expires with the parent, replace the earlier ruling's means (reclaim before chaining, `_lent` as a list); its cost (one allocation per handle moved out of a map, one anchor per array stored in a block) is counted in A1's test and reported. R7 is held for the design check of the lifecycle table (docs/mechanisms/map-blocks.md at msgpack:3d557ce): a slot pinned by a move deeper into its own tree is a documented limit only if the check finds no bounded alternative.
- Lead, 2026-12-23 (bake-off CPU, strict, 9 rounds of 20,000 documents each, ns per document,
  median (min-max)): main 10,124 (8,147-11,484) C-logs, 4,645 (4,529-6,057) C-wiki (job
  261223-175136-a35bcd); (a) 4,823 (3,845-4,922) and 3,175 (2,631-3,650) (261223-175130-35d323);
  (b) 7,018 (6,730-7,311) and 4,951 (4,171-5,324) (261223-175133-db9078). (a)'s and (b)'s ranges
  do not overlap: (b) is 46% slower than (a) on C-logs and 56% on C-wiki, and 6.6% slower than main
  on C-wiki with a sixth of its allocations. Allocations are equal and (a) holds less (23,280 against
  28,800 bytes per C-logs document), so (b) wins only on ownership rules (1 against 11). Before the
  ruling, (b) gets one cost step, because the simpler shape is made cheaper before the complex one
  is chosen: profile where its extra 2.2 us per C-logs document goes (map-ownership.md names a spin
  lock per allocation and free, two 272-byte control blocks per key, the 240-byte `Body`), then
  change the cost that profile names, measured strict against (a) and main in one job each. Bar:
  (b) within 10% of (a) on both corpora. Stop at the bar or the third loser. If (b) meets it, (b)
  is ruled; if not, (a) is ruled, with its 11 rules, D1-D4's tests and the lifecycle table as the
  review's subject.

- Lead, 2026-12-23 (bake-off ruled: (a), the block model): (b)'s cost step met no bar. Five
  changes at msgpack:d742bf3 (power-of-two buckets, one lookup per new key, Body's flags packed,
  the index holding its pool; unlocked nodes reverted) took it from 8,097 / 4,528 to 6,441 / 4,000
  ns per C-logs / C-wiki document, still 31% / 26% slower than (a) at 4,929 / 3,178 (main 9,290 /
  5,012; job 261223-204447-b16ed0, five interleaved rounds). The rest is main's ownership itself
  (about 18 atomic read-modify-writes per key against (a)'s 8, about 1 us per C-logs document) and
  the node-based table. (a) is ruled: 1.88x / 1.58x faster than main, less held memory than (b).
  Its cost is the 11 ownership rules, so the quest's review subject is the lifecycle table and
  D1-D4's tests, not prose. Body's packed flags (2933252) are ownership-neutral and join (a). This
  is the third round on this mechanism (correctness F1/F2, design D1-D4, the bake-off): the owner
  is told (rule V5); a fourth CHANGES on an ownership hole of the same class goes to the owner.

Lead, 2026-12-23 (converge): ruling: Remove rule 4's linking Away: every Away outside the place's own slot holds, so no alias that owns nothing survives a store; the class 'in-block links own nothing' ends with its mechanism (quest file, lead decision 2026-12-23). Holds-only must keep at least 1.5x main's speed on both rows, else the owner chooses a walk on every move or dropping the quest.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

<Internal code behind tests, unless the quest is a format, wire or public API. "None" when
everything waits for the review; `land --upto` refuses then.>

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
- Lead, 2026-12-23, after the re-review's R1 (fourth CHANGES in the "in-block links own nothing" class; owner informed under V5, decision posted with this default): rule 4's linking `Away` is removed, not patched. Every `Away` outside the place's own slot holds; no alias that owns nothing survives a store. Proof: R1's three escape cases and seed 16 in test/map_ownership.h checking values, the random model's 200 seeds clean under ASan+UBSan (job), and the cost of holds-only measured against the head with links (6939e30) and main under quiet exclusive. If holds-only keeps at least 1.5x main's speed on both rows, it lands; if not, the owner chooses between a walk on every move (the reviewer's option 2) and dropping the quest.
- Lead, 2026-12-23, after the design check's H1/H2 (fifth CHANGES on the ownership mechanism): each model so far trades one class for another (in-block links dangle, R1; holds make cycles, F1; the cycle-avoiding copy frees its own place and diverges from main's reads, H1/H2). Parked for the owner (V5). Options: (1) drop the quest and keep main's model, fixing main's erase-of-a-moved-out-entry crash and N6 as their own quests; (2) holds-only without the copy, accepting F1's swap/move-back cycle leak as a stated limit (Xapiand has no such call site); (3) a new design quest for value-identity aliasing across blocks. Lead's recommendation: (1). No further rounds until the owner rules.
- Lead, 2026-12-23, for the owner's decision: Xapiand's counted indexing load at msgpack main (job 261223-215659-6e4e63): 302.2 allocations and 206.5 KB a document, of which the msgpack tree is 70.1 calls a document (23%; `_init_map`'s hash-table emplace alone 19.0); 7,619-7,623 docs/s. The quest head's count (261223-230838-80169f) is queued.
- Lead, 2026-12-23: R1 cost (job 261223-230431-923c21, quiet exclusive, five interleaved rounds, median of medians, ns a document of the indexing walk): C-logs holds-only 4,432, links 4,387, main 8,103 (holds-only 1.83x faster than main); C-wiki holds-only 2,936, links 3,160, main 5,214 (1.78x). Holds-only clears the 1.5x bar on both rows and costs nothing against links; the open question is only H1/H2's copy (option 2 removes it).
- Lead, 2026-12-24, for the owner's decision: the quest head's counted indexing load (job 261223-215710-80857a) against main (261223-215659-6e4e63): 232.0 allocations a document against 302.2 (23% fewer), the msgpack tree 11.07 against 70.10 calls a document (84% fewer); CPU 0.2079 against 0.2089 CPU-s per 1000 docs (equal within noise: the walk's 1.8x is a small share of a document's CPU). Docs/s are sync-bound on a loaded host and not comparable.
- Lead, 2026-12-24: at the holds-only head the erase-keeps-stored mutant SURVIVED (job 261223-230808-53bab1: msgpack_alloc and msgpack_lifetime pass with an erase that keeps the stored entry); the same mutant died at the earlier head (261223-215600-d6b1a0). If option 2 goes ahead, its first task is a test that kills it.
