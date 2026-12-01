# journal-delete-released: Host::delete_group also deletes a released group

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status journal-delete-released`.

## Outcome

`journal::Host::delete_group(group)` deletes a released group as well as a closed one, with the
same signature and the same crash contract: a power cut keeps the whole group or none of it,
never half (docs/mechanisms/host-delete.md). A released group is one no Store holds any more whose
records stay in the shared turn log after its last checkpoint; consensus's `Driver::leave` releases
a replica removed from its group rather than closing it, and today delete_group refuses it, so the
removed replica's state is never deleted (Detent msg-463, for consensus-replica-delete and cluster
B4). The deleted entry's floor supersedes the group's records still in the log, as for a closed
group; a later create_group starts it empty.

## Acceptance criteria

- A1 A released group with records after its last checkpoint is deleted: after delete_group and a
  reopen of the host, create_group starts it empty, and none of its records is replayed to it or
  to any other group sharing the log: tests in test/host_delete_test.cc.
- A2 A crash at every disk operation of the delete of a released group recovers the whole group or
  none of it, never half, and the next open finishes a recorded delete: the faultfs sweep extended
  to the released case (both outcomes counted, as the closed case does).
- A3 A group with records staged or in flight, or still held, is refused with
  std::system_error(EWOULDBLOCK), a transient refusal the caller retries, as hold() treats the same
  state; a group whose loop's turn driver failed is refused with EIO until the host reopens: tests.
- A4 A mutant that keeps the released group's records live (floor not moved past them) fails A1,
  and one that skips the delete for released groups fails A1: `--fails-without` jobs.
- A5 [artifact] docs/mechanisms/host-delete.md states the released case and its crash contract.

## Contracts

Provides journal:host-delete: `void journal::Host::delete_group(std::uint64_t group)`, unchanged
signature; accepts a closed or released group; refuses staged, in-flight or held groups as now.
consensus's Driver::leave calls it right after releasing, in the same loop step.

## Decisions

- Lead (2026-12-01, after the durability review): staged or in-flight is transient (EWOULDBLOCK, so Driver::leave retries), not a logic_error; a failed delete commit marks the group in doubt; a failed turn driver refuses the delete (EIO).
- Lead (2026-12-01): delete the released group directly; no checkpoint written only to delete it
  (a write per leave, and the host would have to drive it).

## May land early

None: the crash contract is what the review is for.

## Tasks

One contributor.
