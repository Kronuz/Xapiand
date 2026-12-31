# linearizable-get-rejected: A linearizable read the group rejects answers what the reject means, never 500

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status linearizable-get-rejected`.

## Outcome

A `read=linearizable` get or search whose read barrier the shard's consensus group rejects answers what the
reject means: a reject a retry can clear (NotLeader, NotReady, Busy, LogFull, LeaderMustTransfer) is a 503 with
Retry-After (or the routed answer of the leader it names), and one it cannot is a named error with a 4xx or 5xx
that says which; none reaches the client as a raw 500 "consensus call rejected". Found by cluster-gate (F1, job
261230-010240-48df13 at the gate head): 201 linearizable gets answered 500 in a 40 s kill9 run, the first at
6.6 s, before the first fault at 9.2 s. `read_caught_up` (src/database/shard_group.cc:813) maps only NotLeader and
NotReady and rethrows the rest; the other caller of the barrier (src/database/pool.cc:456, `caught_up`) is to be
checked too.

## Acceptance criteria

- A1 [artifact] The cause named at file:line: which RejectReason the 201 answers carried (log it or probe it) and the path
  that let it reach the client as 500. Evidence: the journal's diagnosis, from probe 261230-051020-bbdc01 at the reason-naming commit Xapiand:fee31f6cc (the head answers 503 there, so the probe cannot repeat at the landed code).
- A2 A test that drives a linearizable read into each reject a retry can clear and expects its 503 (or routed
  answer), failing without the fix (a mutant or the fix reverted, with a FAIL line).
- A3 F1's repro (the kill9 seed 1 run of 261230-010240-48df13, gate_faults.py) at the head: every
  linearizable get a 200, 404 or 503, none a 500. Other reads' 500s are printed, not judged here: a prefix read's
  "record ends before its locator's size" at a restarted replica is blob-read-at-catchup's.
- A4 [ci] CI green at the landed commit (build-test is CI's).

## Contracts

The HTTP status a linearizable read answers when its barrier is rejected. No wire or consensus change: the
mapping is Xapiand's.

## Decisions

The lead: a reject a retry can clear is a 503 with Retry-After, the same as NotLeader today.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high).
