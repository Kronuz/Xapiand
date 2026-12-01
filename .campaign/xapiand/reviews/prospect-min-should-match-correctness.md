# prospect-min-should-match review: correctness

Commit: prospect:fdd3ecd4c26a (quest/xapiand/prospect-min-should-match)
Verdict: CHANGES
Date: 2026-11-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

- 261130-104839-cf4a59 (build-test at fd53fb2; the code is unchanged to fdd3ecd, docs only after):
  min_should_match_test passes, so the suite's model checks hold on its own corpora.
- 261130-102909-209fe0 and 261130-104842-17e98b (fails-without) and 261130-104847-9639e5 (21 of
  21 mutants caught): the suite kills a double count in each counting path and the unmasked OR fill.
- 261130-213948-3028b8: m = 1 timing within the A/A. Not my lens; I checked m = 1 by reading
  (below), not by timing.

## What I checked myself

Scripts in `.scratch/xapiand/review-prospect-min-should-match-correctness/` (home checkout):
`probe.cc` (includes the suite's test to reuse its corpus, model and `check()`), `probe.sh` (builds
it beside the suite in a job's checkout and restores the checkout), `mutate.py` (one mutant and the
candidate fix), `fix-candidate.diff`.

The probe runs the suite's `check()` on new data: 30,000 documents (8 windows) and 12,000 documents,
clauses whose bound order and cost order disagree (boosted common terms, damped rare terms),
repeated clauses, and composite children (AND, OR, 2-of-3, scale 0); for every m it adds top-k
under a floor seed (k-th score halved and nextafter below it, counted and not, bulk and doc at a
time), the scorer nested under `required_optional_scorer` (both sides) and `max_scorer`, where
thresholds pass down to it, and `fill` from 12 random states per m (advance, threshold, 0-5
`next`s) window after window, as `count_task` drives it.

- 261130-220202-6baa98 (probe at fdd3ecd): fails, composite n = 9, m = 2, in the suite's own
  `check()`, bulk top-k at k = 1000: 24 hits of 25 matches (count 25). Root-caused locally (scratch
  build of fdd3ecd): the missing document 5161 scores 0, held only by two scale-0 clauses. F1.
- 261130-221558-538f94 (the final probe at fdd3ecd) and 261130-221601-f4715d (same, with
  `fix-candidate.diff` applied): the first fails as above and prints the missing document and its
  clauses; the second passes (min_should_match_test ok, probe ok over 334 queries: every m, floors,
  nesting, fill states). F1 is the only failure the probe finds.
- 261130-220204-eadcaf (mutant `window-global-from`: the counted window starts only at clauses
  above the global MaxScore prefix): the suite SURVIVES it; the probe catches it (composite n = 2,
  m = 2, floor). F2.

By reading (search.hh at fdd3ecd), against the four named risks:

1. Skip bounds at m > 1. There is no m-th-largest bound: score pruning uses the sum of all
   remaining clause bounds (sound, as a match may hold more than m clauses); the count prunes
   separately (`held + left < need`). Both lazy sets are valid: any document with need matches
   holds a clause outside the need - 1 costliest (the tail), and any competitive document holds a
   clause above the bound prefix. Doc at a time the swap is one way (tail to prefix, when the
   prefix's cost passes the tail's); `rebuild_heap` advances former tail clauses to `doc()` before
   they enter the heap, never past a match. Per window, the window starts at the non-tail clauses
   (all of them, not only those above `global_from`, which F2's mutant shows is load-bearing). The
   one unsound case is F1.
2. m = n: the factory builds `conjunction_scorer`; `disjunction_scorer(children, n)` sums in the
   given order as the AND does (both use `rank_`), and `edges()` checks them bit for bit. m > n:
   the factory returns null, the constructor throws. m = 0 maps to 1. m = 1: every changed line
   reduces to the old behavior (`lazy_[i]` is `i < essential_from_`, `settle` returns the heap's
   front, `rebuild_heap` advances nothing because non-lazy clauses never lag, the window path is
   the `Counted = false` instantiation), apart from the intended fill fix.
3. Partial-match scoring: in a window each essential clause's own bits give `held` and `acc` gives
   its score, reset for every visited bit before any `continue`; probed clauses set `parts_` and
   `held` together; a document is collected only after every clause's part is written. Doc at a
   time, `score()` positions every lazy clause. Repeated clauses and scale-0 matches count once
   each (probe, passes outside F1).
4. Fill paths behind `doc()`: the OR's fill masks from `doc()` when a lazy clause may lag, and
   `fill_counted` masks from `doc()` always once started. The other `fill` overrides cannot see a
   lagging clause: term (its own postings), conjunction's term path (every term sits on `doc()` at
   a match; under a threshold it takes the generic `next()` fill), exclusion (the include side is
   `doc()`, the exclude side only removes), scale and live (forward). The probe's fill-state check
   passes for every m once F1 is fixed.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | With need > 1 the bulk top-k drops a match whose score and remaining bounds are 0 while the collector is not full: the counted window always takes the tail as non-essential (min = 0 gives `essential = 0`, so `prefix_cost <= tail_cost_`), and the probe loop's `sum_upper(score + below[e + 1], n) <= c.min_competitive()` is `0 <= 0`. The OR never reaches that line at min = 0 (`essential` is 0 there). Visible as fewer hits than matches (24 of 25, count 25) for any query with zero-weight subqueries (boost 0). | 261130-220202-6baa98; search.hh:1923 | Test the threshold only once there is one, `c.min_competitive() > 0 && ...` (`fix-candidate.diff`; with it the suite and the probe pass, 261130-221601-f4715d). Fails-without test: n clauses including two scale-0 clauses, a document held only by those two, m = 2, bulk `top_k` with k above the match count, counted and not: every match returned. |
| F2 | no | gap | No suite test fails when the counted window starts only at clauses above the global MaxScore prefix (a competitive document whose only clause above the prefix is a tail clause is then lost): mutant `window-global-from` survives. The code is right; the proof is missing. | 261130-220204-eadcaf | Add the case to `min_should_match_mutants.py` with a test that kills it, e.g. the probe's floor-seeded top-k on skewed clauses, or a multi-window corpus with composite children in `windows()`. |
| F3 | no | gap | The suite's composite children (AND, OR, 2-of-3, scale 0) and floor seeds run only on 3,000 documents (one window); `windows()` uses plain terms. F1 and F2 both needed several windows or a floor to show. | probe.cc vs min_should_match_test.cc | Run `check()` with composite children on the 40,000-document corpus and pass a floor in `check_top`. |
| F4 | no | nit | docs/mechanisms/query-operators.md says need 1 is "the same scorer and the same instructions"; the window path is, but the doc-at-a-time and fill paths changed (`settle`, `rebuild_heap`, the masked fill). | docs/mechanisms/query-operators.md "Minimum should match" | "the same results", or name the window path. |

## Not run

- Sanitizers, Debug asserts and other platforms (CI's).
- No timing; A2's numbers and the m = 1 A/B are not reviewed under this lens.
- Two-phase children (phrases) under the minimum match; none in the suite or the probe.
- Not titled as a session of its own: I ran as a subagent of the lead.
