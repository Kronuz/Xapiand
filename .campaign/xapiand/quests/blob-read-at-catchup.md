# blob-read-at-catchup: A stored blob is readable whenever the index that points at it is

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status blob-read-at-catchup`.

## Outcome

A read that finds a stored blob's locator in the index always finds the blob's bytes in its volume file: the bytes are
written (and visible to a reader) before the index entry that points at them is visible, on the leader, on a
replica applying, and on a replica catching up after a restart. Found by linearizable-get-rejected's A3 run
(261230-090203-8a2358's predecessor, F1 repro kill9 seed 1): a `read=prefix` GET /gate_blobs/b1 at node1, just
restarted after kill -9, answered 500 "A stored blob's record ends before its locator's size"
(src/database/shard_group.cc:200, `read_stored` hit EOF; read via src/database/shard.cc:1538); the same read
answered 200 76 ms later. The 500 for a really short record stays: it is corruption, and must not be mapped to 503.

## Acceptance criteria

- A1 [artifact] The ordering named at file:line in the journal: which write (volume bytes) and which publication (the index entry the
  read saw) raced, on which path (apply at a catching-up replica, or another), shown by a probe or a test.
- A2 The fix: the index entry is visible only after its blob's bytes are, with a test that drives that path
  (a replica catching up with blob writes in flight) and fails without the fix (a FAIL line).
- A3 F1's repro (gate_faults.py kill9, seeds 1-6) at the head: zero "ends before its locator's size" answers.
- A4 TSan: the new test and the blob read path's tests under TSan, 25x.
- A5 [ci] CI green at the landed commit.

## Contracts

The on-disk volume and index formats do not change; only the order in which a replica makes them visible.

## Decisions

The lead: a short record stays a 500 corrupt answer; the fix is ordering, not mapping.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high); a correctness review (lenses: correctness, durability questions).
