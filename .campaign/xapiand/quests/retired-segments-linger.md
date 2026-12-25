# retired-segments-linger: Why a load sometimes leaves merged-away segment files and makes every request run worker W14

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status retired-segments-linger`.

## Outcome

The cause is known at file:line and reproducible on demand: why loading C-wiki 50k with one binary
sometimes ends with the merged-away segment files still on disk (the 224 MB state: `wiki/strata`
holds seg-1..9, 11, 12 beside the merged seg-10 and seg-13) and sometimes not (the 182 MB state), and
what worker `Xapiand:W14` runs per request on such a directory (0.07-0.22 ms of CPU per request,
74-182 us of wall; engine-stage-split's c1 and its r1 rerun). The fix is named as its own quest with
criteria, and every speed harness in use can tell the two states apart.

## Acceptance criteria

- A1 [artifact] the cause: `docs/perf/retired-segments-linger.md` "Cause" names, at file:line in
  Xapiand or strata, what keeps a merged-away segment's files after the merge commits (a pin, a
  reader, a deferred unlink that never reruns, the stop's order) and why it varies between loads of
  one binary, with a reproducer script in `docs/perf/retired-segments-linger/` that reaches the
  224 MB state at least 8 of 10 times (or a probe build that forces it every time), cited by job ids.
- A2 [artifact] the per-request cost: the note's "W14" section names the work W14 does per request
  on such a directory (a `sample` or stamps, at file:line) and shows that it disappears on a clean
  load of the same binary (thread CPU per request, both states, one strict job).
- A3 [artifact] the fix: the note's "Fix" section proposes the fix quest (repository, file set,
  risk, criteria including a test that fails without it), and whether open must also reclaim files
  a past run left behind (data directories already in this state).
- A4 [artifact] the guard: a load-state check (`docs/perf/retired-segments-linger/loadstate.sh DIR`:
  exit 0 clean, 1 with the leftover files listed) that speed jobs can run after a load.

## Contracts

None: a diagnosis. The fix is its own quest.

## Decisions

- Lead, 2026-12-24: engine-stage-split's reruns at b4ead948bc4c (strict 261224-225035-7fff5a,
  261224-225036-ef8dea; load 261224-225035-18a556) loaded with the same S binary (CH ec4e6d9375da) as
  its r1 (261224-205331-4f52eb) and ended in the 224 MB state where r1 ended in the 182 MB one, so the
  state is not a commit range (the hunt row's 83c4af6df..639b81c20 reading is wrong); data in
  engine-stage-split's `.scratch/xapiand/engine-stage-split/work/S/work/wiki-S`. Copy what you need;
  never write there.
- Measurements stay off the shared speed-floor data directory; loads go to this quest's scratch.

## May land early

None.

## Tasks

None: one contributor (performance, strong tier, high effort).
