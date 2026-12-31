# turn-deadline-under-load: A write whose turn waits past the request budget answers what happened to it

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status turn-deadline-under-load`.

## Outcome

Under load, a write whose turn on its index waits past the request budget answers what happened to it, and the
model of acknowledged writes equals the index's dump. Today arm64's `t7_asan` row (harness/engine_mixed_load.py,
ASan, 600 s, SIGTERM at 300 s; passes only with failures == 0 and model_equals_dump) fails at every master push
since request-deadline landed (Xapiand:1be150219): 24, 35 and 28 failures with model_equals_dump false in runs
52688482811, 52705781280, 52748894864; green at 8bdfae7a7. The answers are 503 "The index is busy: its turn did not
come in time" and, on restore, "the commit it joined did not end in time". The landed change: `ShardEndpoint::
turn_deadline` (src/database/pool.cc:378) caps a turn's wait at the 8 s request budget instead of DB_TIMEOUT's 30 s.
The question that decides the fix: does any answered 503 (retry-safe, "not applied") belong to a write that did
apply (a joined commit that ended after its waiter gave up)? If so, that answer is wrong and is the defect; if every
503 is truly unapplied, the harness must count them as unacknowledged and the row passes.

## Acceptance criteria

- A1 [artifact] The mismatch explained: which writes differ between the model and the dump in a failing t7_asan run (the
  rows-logs artifact or a local ASan repro), and for each, the answer it got and whether it applied.
- A2 No answer claims less than what happened: a write that joined a commit that later ends is never answered as a
  retry-safe 503 (it is a 504 unknown outcome, or it waits for its commit), with a test that fails without the fix
  (a FAIL line); or, if A1 shows every 503 unapplied, the harness counts busy 503s as unacknowledged, stated with
  A1's evidence.
- A3 t7 as CI runs it (ASan+UBSan, 600 s, SIGTERM at 300 s) shows zero writes where the model and the dump differ,
  locally at the head, and the same with the turn timeout cut to 0.3 s (a probe build that never lands): jobs
  tagged `--for A3`. arm64's t7_asan row runs only on master, so its first master run after the landing is the
  lead's post-landing check (hunt.md), not landing evidence.
- A4 [ci] CI green at the landed commit.

## Contracts

The HTTP answer for a write that waited past its budget (503 retry-safe vs 504 unknown outcome), per
docs/mechanisms/request-deadline.md and shard-groups.md "One request deadline". The 8 s budget stays (D-request-deadline).

## Decisions

The lead: the request budget is not raised to hide this; the answer must be truthful.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high); correctness review.
