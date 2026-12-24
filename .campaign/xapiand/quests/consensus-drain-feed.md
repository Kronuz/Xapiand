# consensus-drain-feed: A rotation's drain keeps feeding started calls, so none is aborted inside drain_by

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-drain-feed`.

## Outcome

A Bulk call started before a TLS rotation finishes on its old link within `drain_by`: the drain
keeps sending the call's remaining chunks and frames, new calls wait in `pending` for the new link,
and the old connection closes gracefully once its lane holds no started call. Only a call still
unfinished at `drain_by` is aborted, as `docs/mechanisms/rpc-lane.md` states. Found by Xapiand
cert-ca-replace's rotate-stall: a 64 MiB stream ends 504 `rotate_aborted` after about 31.5 s,
whichever end rotates; candidate cause, from reading only, `HostTransport::feed` returning on
`connection.draining()` (host_transport.h:1160-1161 at 2aa14c6).

## Acceptance criteria

- A1 The cause is attributed before any change: a test at the base names the line that stops a
  started call's chunks during a drain, and fails there (`--fails-without` at the base, journal
  section with its log lines).
- A2 A call started before a rotation, larger than one feed round and the connection's queue,
  completes whole and in order inside `drain_by`, from either end rotating, and the old link
  then closes gracefully (close_notify, no abort): a `rotate_test` case, with a mutant restoring
  the early return that the case kills.
- A3 A call still unfinished at `drain_by` is aborted and counted `rotate_aborted`, calls placed
  during the drain go to the new link, and no data frame is put on a connection whose close has
  begun: `rotate_test` cases (the bound, the pending hand-off, the close ordering).
- A4 [ci] CI green at the landed commit: suite, ASan/UBSan and TSan.
- A5 [artifact] `docs/mechanisms/rpc-lane.md` states which frames a draining Bulk lane still
  sends and when it closes.

## Contracts

Provides: rotation semantics of `HostTransport::reload(tls, Reload{.rotate = true, .drain_by})`
as rpc-lane.md documents them; no API or wire change. Consumed by Xapiand cert-ca-replace (A1's
stream gate), which repins consensus after this lands.

## Decisions

- Lead, 2026-12-24: a consensus fix, not a split of cert-ca-replace's stream gate; the drain's
  documented contract already promises it.
- If attribution (A1) shows the stall is elsewhere (credit, the peer's lane, the close ordering),
  the journal names it and the contributor stops for the lead before fixing.

## May land early

The A1 test, behind no switch: tests only.

## Tasks

None: one contributor.
