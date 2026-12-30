# group-read-token: strata group::read_applied's apply wait ends by its token

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status group-read-token`.

## Outcome

`strata::group::read_applied(fn, token)` hands its token to both of its waits: the Driver's quorum probe (already) and `applied_at(ready.index)` (include/strata/group/group.hh:416, the replica's apply up to the read index), which today waits with none. A cancelled token wakes an `applied_waiter` parked in `readers_`: under `mu_` it leaves `readers_` (only its own entry) and resumes on its home scheduler with `task::cancelled`, the same error the probe gives, never running `fn`. A wake that races the cancel resumes exactly once. At a follower this wait is for entries from the leader, so without it a request past its deadline holds the read. xapiand's request-deadline (A8 W1) consumes it: its `caught_up` passes the request's token.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 A cancelled apply wait ends: `applied_at(index, token)` parked through the `wait_applied` test hook (a read behind a held apply waits in the Driver's probe, which already ends by its token: consensus driver.h:1156 settles a read only at `applied_index() >= read_index`, so `read_applied`'s own `applied_at` does not park today), cancelled, ends with `task::cancelled` within 100 ms, `reads_waiting() == 0`; with a mutant (the token not passed) it fails. The wait keeps its token so a later change to that ordering cannot leave a read unbounded (lead ruling 2026-12-27, option 1).
- A2 Exactly once: a case that cancels while the apply reaches the index (both orders, repeated) checks each read resumes once, with either its answer or the cancelled error, and no waiter is left; TSan in CI shows no race (the suite and `ci:linux-tsan`).
- A3 [ci] CI green at the landed commit on every platform strata runs.

## Contracts

Provides `strata:group`: `read_applied(F, task::cancel_token = {})` unchanged in signature; its token now also ends the apply wait. `applied_at(cs::Index, task::cancel_token = {})` gains the token. Additive: no format or wire change.

## Decisions

Lead 2026-12-27: request-deadline's A8 requires every request-reachable wait to end by its bound; a follower's apply wait is not a bounded local holder, so it cannot be an exclusion row.

## May land early

None.

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
