# deposed-turn-held: A deposed leader's index turn is released: a SIGSTOP never wedges an index

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status deposed-turn-held`.

## Outcome

cluster-gate's finding F5 (docs/gates/cluster-release.md on quest/xapiand/cluster-gate, Xapiand:ab8720dc6): after a
SIGSTOP of the node leading index `gate`'s group, with a `gate` request in flight, that node's `gate` turn is never
released. Every later request and autocommit on it answers "The index is busy: its turn did not come in time"
(src/database/pool.cc:411) for 10 minutes, and its SIGTERM shutdown hangs on "HTTP is busy" (src/manager.cc:1039).
Seen in SIGSTOP seeds 146 (job 261230-200103-e5223c) and 151 (261230-200104-f58831) at Xapiand:c5dcd6317 under
heavy host load; both pass on a quieter host. `take_turn`'s own waits are bounded (`turn_deadline`, `caught_up`'s
`WaitBound::deadline`), so the suspect is a turn taken before the pause whose await a step-down never wakes. No
acknowledged write is lost, but the node stops serving the index and cannot stop, and the full SIGSTOP tier that
`release` requires (A9, D247) cannot pass. After this quest, a node deposed while it holds a turn releases it within
the request's bound, serves the index again as a follower, and stops within its stop bound.

## Acceptance criteria

- A1 [artifact] The journal names the holder at file:line: which await holds the turn past its bound, why a
  step-down (or a lost lease) never wakes it, and every other await of the same class (a wait inside a held turn
  that only a leader-side event ends), each with its verdict.
- A2 A deterministic test reproduces the stuck turn without SIGSTOP timing luck (a test switch or a held step that
  pauses the leader inside the turn, then deposes it), and fails without the fix (a mutant job with a FAIL line).
  At the fix it passes: the deposed node answers the index's requests (200 or a bounded 503 that names not-leader,
  never "its turn did not come in time" past one bound) and stops within its stop bound.
- A3 The fix is at the mechanism: the holder's wait ends on step-down or at its deadline and releases the turn;
  no timeout is only widened. TSan of the new test and of the pool and shard tests, 25x in a loaded suite, clean.
- A4 cluster-gate's SIGSTOP seeds 146 and 151, and its gate sample's SIGSTOP seeds 1-24, pass at the fix (a job
  running gate_faults.py from cluster-gate's harness, `--ref` to its branch or master once it lands).
- A5 [ci] CI green at the landed commit.

## Contracts

None.

## Decisions

The lead, 2026-12-31 (D247): release-breaking. A replica that holds a turn forever is a crash in effect, and the
release's deferred SIGSTOP tier fails on it.

The lead: if the holder lives in a file outside the set (src/database/shard_group.cc is held by
blob-read-at-catchup, then tsan-unit-races; consensus code lives in its own repository), write it under Blocked on
with the diff and the lead adds the file or opens the cross-repository quest.

## May land early

The A2 test with its switch, if it is behind a disabled test switch and changes no behavior.
