# replica-missing-prefix: A replica never serves later writes while missing earlier acknowledged ones

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status replica-missing-prefix`.

## Outcome

`stop_quorum_frozen` (tests/test_stop_quorum.py:136-150) failed in CI run 53153239849 (job 164597076469, unit tests
under ASan + UBSan, at Xapiand:99f294065, token-join-multicast's branch whose code is master's plus the multicast
join): after node3 and node2 restart beside node1, node3 answered 404 "Document not found" for `kept/d0` and
`kept/d1` while node1 answered 200 (`_version` 1), and the check read d2-d19 at node3 fine. So node3's replica of
`kept` served later acknowledged writes while missing the first two: a wrong answer now, and an acknowledged loss if
that replica ever leads. node3's log says its `kept` group closed twice with "0 bytes and 0 entries applied past its
last checkpoint". The failure log is kept at ~/.scratch/xapiand/lead/stop_quorum_frozen-53153239849.log. It was seen
before (hunt.md:694, job 261224-100151-db8e20 at Xapiand:78bf2f21a, 1 round of 4 beside 4 busy loops; 0 of 16
elsewhere), with a candidate there (design check F2: since root-pin-index an admission for a known pin writes nothing
and no longer refreshes the root copy, membership_root.cc). After this quest, a replica answers a read of an
acknowledged write with the write, or with a bounded refusal (503 naming that it has not caught up), never 404, and
a replica never applies an entry past a gap.

## Acceptance criteria

- A1 [artifact] The journal names the cause at file:line: how node3's replica came to hold d2-d19 without d0 and d1
  (which group, log or snapshot step skipped them, and when: the index's creation, node3's admission, the stop, the
  restart), and whether it is a gap in the replica's log or a read served from a state that is not the replica's
  applied log; every other path of the same class, each with its verdict.
- A2 A deterministic test reproduces the missing prefix (a test switch or held step at the moment A1 names, not
  load luck) and fails without the fix (a mutant or the base, a job with a FAIL line); at the fix it passes: every
  acknowledged write reads back at the restarted replica, or the read is refused with a bounded 503, never 404.
- A3 stop_quorum_frozen and its siblings in tests/test_stop_quorum.py pass 20x in a loaded suite at the fix (beside
  busy loops, as the hunt row's run), with no missing write.
- A4 If the cause is in strata, consensus or another library (its own repository), the finding goes to its lead
  with `campaign message` and a quest there; this quest then bumps the pin and carries A2-A3 at it.
- A5 [ci] CI green at the landed commit.

## Contracts

None.

## Decisions

- Lead, 2027-01-01 (D247): release-breaking. A replica serving 404 for an acknowledged write is a wrong answer, and
  one that can lead without that prefix loses acknowledged writes.
- Lead: the file set starts at the tests and docs; the first step is the cause (A1). When it names source files,
  write them under Blocked on with the planned diff, and the lead widens the set (src/database/shard*.cc are held by
  deposed-turn-held; src/cluster/identity* and server* by token-join-multicast).

## May land early

The A2 test behind a disabled test switch, if it changes no behavior.

## Tasks

One contributor (implementation; strong tier, high effort).
