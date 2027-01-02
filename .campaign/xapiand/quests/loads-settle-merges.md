# loads-settle-merges: Speed harness loads settle strata's merges and check the load state

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status loads-settle-merges`.

## Outcome

Every speed harness load of Xapiand ends with S's merges settled and a checked load state, so no
timing runs on the 224 MB state retired-segments-linger found (a merge that finished after the last
commit, its output named by no head, rerun by worker W14 after each reopen).

## Acceptance criteria

- A1 `Xapiand.segments()` in harness/systems.py (harness/systems.py:486-501 at Xapiand:ec4e6d9375da
  makes `settle_merges` a no-op for Xapiand) reports the head's segment count (an info field or the
  loadstate reader), so `settle_merges` waits for S's merges before the stop. A job showing a C-wiki
  50k load whose head is the merged one, 10 of 10 loads at stop delay 0.
- A2 every speed driver in use runs docs/perf/retired-segments-linger/loadstate.sh after its load and
  refuses to time on exit 1: a job showing the refusal on the forced 224 MB load and a pass on a
  clean one.

## Contracts

None.

## Decisions

- Lead, 2027-01-01: the set is harness/systems.py, harness/bench/** (the speed drivers) and its docs; speed-floor
  lands after this quest (its gate run needs settled loads).

- Lead, 2026-12-25: the harness settles merges even after merges-settle-at-stop lands: C7 asks
  every system's merges settled before timing.
- Lead, 2026-12-26 (architecture review Xapiand:6b77e9b8d, section 4): restored as release scope from
  closing-benchmark A16, which is blocked until after the release. A segment count holds still for the
  40 s between a merge and its commit and `settle_merges` returns after 5 s of stillness, so `segments()`
  reports what the engine knows (`merges_pending()`, `merge_output_unsynced()`, src/database/shard.cc:1040).
  When it lands, the 60 s stop hold (stopdelay.py) is deleted.
