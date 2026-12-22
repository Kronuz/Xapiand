# gen-cache-erase: generation-cache: erase(key) and per-stripe generations, values freed outside the lock

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status gen-cache-erase`.

Repository: generation-cache (`../generation-cache`, github.com/Kronuz/generation-cache, branch main).

## Outcome

generation-cache's `Cache` can forget one key without clearing the whole cache: `erase(key)`
removes the key and moves the generation of the key's stripe only, so a fill begun before the erase
for a key in that stripe is refused (`insert` at an older generation returns false), while fills for
other stripes still land. `clear()` and an erase destroy the values they remove after releasing the
lock. Consumer: Xapiand's records-view (docs/design/records-view.md on branch
quest/xapiand/records-view, D2 and the design review's F2 and F7 in
.campaign/xapiand/reviews/records-view-design.md), whose view erases a path on every root apply and
write answer and reads from many request threads.

## Acceptance criteria

- A1 `erase(key)` and per-stripe generations: a fill read before an erase of its key's stripe is
  refused, a fill for another stripe lands, and `clear()` still refuses every fill begun before
  it; tests in test/ (the differential test against a reference model included), each with a mutant
  killed (`--fails-without`), run by the build-test check.
- A2 Values removed by `erase` or `clear` are destroyed outside the lock: a test whose value's
  destructor takes the cache's lock (or asserts it is not held) passes, with its mutant killed.
- A3 TSan clean: readers on several threads against erasing and clearing writers.
- A4 No hit-path cost: bench/ before and after at named commits, a hit within the A/A's spread
  (strict, five rounds); the numbers in docs/.
- A5 [artifact] README.md and CHANGELOG.md describe `erase` and the stripe generations.

## Contracts

Provides generation-cache:erase. `Cache`'s existing API (`get`, `insert` with its generation,
`clear`, `generation()`) keeps its signatures and meaning; `generation()` becomes the key's stripe
generation where a key is given (state the exact API in docs/ before coding).

## Decisions

- Lead, 2026-12-21: per-stripe generations (records-view design review F2), not one global
  generation moved by every erase, which would refuse every fill in flight on each root apply.
- Every library user is ours: change callers, no compatibility shim.

## May land early

None.

## Tasks

None: one contributor (implementation, strong, high).
