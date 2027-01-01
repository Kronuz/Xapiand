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

- A1 [artifact] The journal names the cause at file:line (done at Xapiand:6f1090042: C1, a default read at a holder
  served from whatever its replica applied; C2, the install's lost Begin waiting `snapshot_timeout`), and every other
  path of the same class with its verdict.
- A2 A default read (no `read=` given) at a replica that does not lead takes the follower read barrier (D248): the
  leader's read index, then this replica applied through it; a barrier not reached by half the request's bound
  forwards the read to the leader once. A deterministic test holds a restarted replica's install (a test switch at
  the step A1 names, e.g. the fetch lane) and reads every acknowledged write there: each answers 200 with the write
  (served by the replica or by the forward), never 404, within the request's bound; with the leader unreachable the
  answer is a bounded 503, never 404. It fails without the fix (a job with a FAIL line at the base or a mutant).
  Get-by-id, exists, metadata, search and count take the barrier; `read=prefix` keeps today's stale read, and
  `read=linearizable` is the default's synonym.
- A3 stop_quorum_frozen and its siblings in tests/test_stop_quorum.py pass 20x in a loaded suite at the fix (beside
  busy loops, as the hunt row's run), with no missing write.
- A4 The consensus pin is at snapshot-begin-resend's landed commit (D249), and A1's probe rerun at the fix shows no
  install flight waiting `snapshot_timeout` (each restarted replica installs within seconds) in 30 rounds.
- A5 The barrier's cost against the speed floor (D198): follower get-by-id and search latency and throughput at a
  3-node cluster, before (the base) and after, an exclusive job at named commits, with the honest magnitude; a
  cost that breaks the floor goes to the lead before landing.
- A6 [artifact] The documented default says it: docs/design/cluster-release.md's `read` row (:230) and :1012,
  site/src/content/docs/basics.md and reference-guide/documents/get-api.md: a default read sees every write
  acknowledged before it; `read=prefix` is the explicit stale read; docs/mechanisms/shard-groups.md's routing rows.
- A7 [ci] CI green at the landed commit.

## Contracts

None.

## Decisions

- Lead, 2027-01-01 (D247): release-breaking. A replica serving 404 for an acknowledged write is a wrong answer, and
  one that can lead without that prefix loses acknowledged writes.
- Owner, 2027-01-01 (D248): the default read at a follower is the barrier with a forward to the leader;
  `read=prefix` stays opt-in; the barrier's cost is measured against D198 before landing.
- Owner, 2027-01-01 (D249): C2's fix is consensus's, quest snapshot-begin-resend; this quest bumps the pin (A4).
- Lead, 2027-01-01: `read=linearizable` becomes a synonym of the default read: the barrier takes the leader's read index
  (the leader confirms its term with a quorum), so a barrier read is linearizable, and the forward goes to the
  leader's read; one mechanism, no three-way setting. The docs say both names mean the same.
- Lead: src/database/shard*.cc and CMakeLists.txt are held by deposed-turn-held; this quest takes them once it
  lands (the lead widens the set). Start with the files already in the set: the views, the search host, the route,
  the test switch and the tests.

## May land early

The A2 test behind a disabled test switch, if it changes no behavior.

## Tasks

One contributor (implementation; strong tier, high effort).
