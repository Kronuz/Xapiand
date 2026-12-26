# delete-unknown-reread: A root write answered unknown is read back before its caller answers (the delete, the leave's ack, the schema save)

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status delete-unknown-reread`.

## Outcome

A root write that was conditioned on a stamp, and whose answer came back unknown (proposed, outcome not read), is read
back within its caller's deadline before the caller answers. Today a DELETE whose tombstone committed but answered
unknown replies 503 (src/database/index_delete.cc:751-753). A client that then sends it again gets 404 for the delete
it made (:740-743). After this quest the delete reads the record again and answers what happened. The same rule
covers the leave's ack (`leave`, index_delete.cc:672-676) and the schema save (`SchemasLRU`,
src/database/schemas_lru.cc:439-442). `move_schema` (src/cluster/server.cc:594-599) is background work that its
caller retries; it is listed and left unchanged. Source: docs/dev/explore/root-write-retry.md (explore/xapiand/root-write-retry,
prototype Xapiand:5a959dc24).

## Acceptance criteria

- A1 A delete whose tombstone answer is unknown answers from a read of the record: 204 when the read finds a tombstone
  or no record, and a re-send at the stamp it read otherwise. Evidence: a fault hook at the tombstone's answer, beside
  `index_delete::step`'s hook (index_delete.cc:376-381), injecting unknown on the first send, with committed and lost
  modes. The four parity delete cases pass under it (the explorer's F1: 48 of 48), and the same job fails without the
  fix (`--fails-without`; F0 at master: 0 of 48).
- A2 The leave's ack and the schema save follow the same rule. For the ack, a re-read whose tombstone no longer names
  this node is the ack applied. For the save, a re-read whose record holds the sent schema, at a newer version, is
  the save applied. Evidence: a test per site under the same hook, each failing without its fix.
- A3 No write is sent beyond the request's bound, and at most once more, at the stamp read. Evidence: the hook counts
  sends per request in A1's and A2's tests, and asserts at most two per write, all inside the deadline.
- A4 [artifact] `docs/mechanisms/index-delete.md` states the rule in its unknown row, and `docs/design/one-delete.md` no
  longer says "as today (503)". `docs/dev/explore/loaded-suite-flakes.md` items 5 and its table row say N1 was closed by
  root-write-not-leader (Xapiand:5bb1d531a) and cite root-write-retry.md.
- A5 The suite passes: the build-test check at the landed code.

## Contracts

None changes. No cluster or consensus message changes, nor its meaning. The write is the same compare-and-set.

## Decisions

- Lead, 2026-12-25: two racing deletes may both answer 204. DELETE is idempotent (RFC 9110, 9.2.2), and
  cluster_parity_delete_twice accepts it. Today one of them answers 404.
- Open, the owner's (not this quest's): `serve` answers an unknown placement write with `unavailable`
  (shard_map.cc:496), whose meaning is "not proposed" (rpc.h:79-85). That is a wire meaning, so it is the owner's call
  and stays out of this quest.

## May land early

None.

## Tasks

- T1 The rule at the three sites, the hook and the tests (the files above; implementation, Opus, high).
