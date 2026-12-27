# consensus-incoming-deadline: rpc::Incoming carries the served call's computed deadline

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-incoming-deadline`.

## Outcome

A method handler on the serving end reads the call's deadline from `rpc::Incoming` (include/consensus/transport/rpc.h:315): `Clock::time_point deadline`, set where the lane accepts the call (rpc.h:854) from `c.deadline`, which already caps the wire's `timeout_ms` by `LaneOptions::max_call_deadline` and anchors it at receipt. A handler never re-derives the cap or the clock. It is the deadline before any `LaneOptions::late` extension, and the field's comment says so. xapiand's request-deadline (A3 N-g) consumes it to bound the served call's work by its caller's deadline. Agreed with Detent's lead (msg-1623, msg-1498, 2026-12-27).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 `Incoming::deadline` equals the served call's capped, receipt-anchored deadline: a rpc_host test sends a call with `timeout_ms` below and above `max_call_deadline` and checks the handler sees `receipt + min(timeout_ms, max_call_deadline)` on the lane's clock (a fake clock), with a mutant (the raw `timeout_ms`, or `now()` at the handler) it fails.
- A2 No wire change: the frame layout and `timeout_ms` encoding are unchanged; the existing transport tests pass unmodified (the suite).
- A3 [ci] CI green at the landed commit on every platform consensus runs.

## Contracts

Provides `consensus:rpc`: `struct Incoming { ...; Clock::time_point deadline; }`, the lane's `Clock`, value before `LaneOptions::late`. Additive; every existing field and call stays.

## Decisions

Shape: Detent's lead (msg-1498): the computed deadline, not the raw `timeout_ms`. No wire change (a wire change is the owner's).

## May land early

None: it is a shared public API.

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
