# consensus-graceful-close: A Control link closed gracefully (rotation's close_notify) is not a node gone; SSL I/O starts with a clear error queue

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-graceful-close`.

## Outcome

A host whose Control link to a peer ends by the peer's graceful close (close_notify,
`ConnectionEnd::closed`, as a certificate rotation's `rotate` -> `link.connection->close()` does)
does not report that peer gone: it redials, and reports gone only if the redial fails within
`dead_after`. So a rotation does not drop the leaders on the rotating node, and Xapiand's
cert-ca-replace writes see no `not_leader` from it (F1 cause 2: 2 writes refused 0.06 s and 0.7 s
after node2's renewal rotated its links). A peer that stops cleanly is still reported gone, at its
failed redial. Separately, `Connection` clears the loop thread's OpenSSL error queue before every
SSL call (handshake, read, write, shutdown), so a stale error from other code on the loop no longer
fails a would-block read and ends the link (F1 cause 1's path, fixed in Xapiand at its source).
Found by cert-ca-replace (journal "Blocked on", Xapiand-wt/xapiand/cert-ca-replace).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 Two hosts, a group led on host 2 with a follower on host 1, quiet; `reload(own context, Reload{rotate = true})` at host 2: host 1's `stats.gone` stays 0 and the follower's term and leader are unchanged 3 s later. Fails at the base (gone 1, the follower elects).
- A2 A peer that stops cleanly (graceful close, then no listener) is reported gone at its failed redial, within a bound the test derives from `dead_after` and the redial's backoff; a peer that closes and comes back within `dead_after` is never reported gone. A mutant (treat every graceful close as gone) and one (never report gone on a graceful close) are each killed on a FAIL line.
- A3 An established idle Control link whose loop thread has a queued OpenSSL error (`ERR_raise(ERR_LIB_X509, X509_R_CERT_ALREADY_IN_HASH_TABLE)`) delivers the peer's next frame; fails at the base (the link ends `failed`).
- A4 [ci] CI green on all rows at the landed commit (suite, ASan/UBSan, TSan).

## Contracts

Provides to Xapiand (cert-ca-replace pins it): a graceful Control close is not a node gone. No wire change. Detent consumes consensus: its lead hears of the behavior change (LIBRARY_BOUNDARIES.md).

## Decisions

- Lead, 2026-12-23: option (a) of cert-ca-replace's three (a graceful end is no node gone; the redial decides), over (b), a "moving" frame before the close (a wire change), and (c), make-before-break rotation (the design's follow-up). The cost of (a): a clean stop's peers learn it at the failed redial instead of at the close; A2 bounds that. CHANGELOG.md and CMakeLists.txt are held by consensus-snapshot-progress: the contributor lists its entries in the journal, and they join when that quest lands. Correctness review: a graceful close followed by a partition (redial hangs rather than fails), a close during an election, and the gone/redial race with `dead_after`.

## May land early

A3's error-queue clearing, with its test, once its test and CI pass.

## Tasks

One contributor: implementation, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
