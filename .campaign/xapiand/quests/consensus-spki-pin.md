# consensus-spki-pin: Xapiand on consensus's SPKI peer identity

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-spki-pin`.

## Outcome

Xapiand pins consensus at Detent's consensus-peers-spki landing (consensus:a02f17ee or later on main) and its cluster
authenticates peers by the SPKI of their certificate, through consensus's changed rpc-lane, with every cluster
test, gate and the transport-security design matching. The pin moves on the quest branch only: master keeps the
old pin until this quest's suite and gates pass (the pin-bump rule). Recorded in hunt.md (msg-797).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 The cluster suite and both cluster gates (3 and 5 nodes) pass at the new pin: the `cluster` check and the
  suite job, `--for A1`.
- A2 A node whose certificate's SPKI is not the one its membership records is refused at the hello, and an
  honest node with a renewed certificate of the same key joins: a cluster_process test each, with a
  `--fails-without` job at the old pin for the first.
- A3 [ci] CI is green at the landed commit on every platform, sanitizers included.
- A4 [artifact] docs/design/transport-security.md and docs/mechanisms/shard-rpc.md state the peer identity as built.

## Contracts

Consumes consensus:rpc-lane as changed by detent:consensus-peers-spki. Provides no new contract; the cluster's
peer identity becomes the certificate's SPKI. The hello stays inside compat-rules' D4 negotiation.

## Decisions

- Lead (2026-12-14): starts after cluster lands, so cluster's evidence is not invalidated mid-review.

## May land early

None: it changes the wire.

## Tasks

One contributor: implementation, strong tier, high effort.
