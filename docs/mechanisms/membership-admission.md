# The duplicate clock

A starting boot that the root leader answers `duplicate` before its admission retries, and exits
`duplicate` once `DuplicateClock` (src/cluster/membership_admission.h) says the retry ran out. The
leader answers `duplicate` while the node's admitted boot was heard within its 2 s window (a new
leader counts that boot as heard at its election; docs/mechanisms/cluster-membership.md, M7). The
clock's 2.5 s retry outlasts one window, so a supervisor's restart of a crashed or stopped node is
admitted and a hot copy of a running one exits.

## What an answer names

Each `duplicate` answer names its leader (`from`) and, when it is a keepalive answer, the leader's
election (`window`). A transport hello's refusal names no election (window 0): the hello carries no
such field, and adding one is a wire change.

| Clock | Answer | Effect |
|---|---|---|
| none | any | starts at now, with the answer's leader and election |
| started | another leader | starts again |
| started, election E | names election E, or none | keeps its start |
| started, election E | names another election | starts again |
| provisional (window 0) | names none | keeps its start |
| provisional (window 0) | names an election | starts again, named |

The boot is refused when the answer comes `duplicate_retry` (2.5 s) or more after the start. An offer
resets the clock. A start's recheck timer, set when the clock starts, asks once more exactly at its
end, so a restart moves the recheck too.

## Why a provisional start

A start from a hello's refusal cannot tell which of the leader's elections refused it. When the same
node loses and regains the root around that refusal, its new election's window for the old boot
starts at the new election; a clock kept from the hello would end inside it and refuse a clean
restart (process_three, cert_renewal_process_crash). The first named answer starts the clock again,
so the 2.5 s run from an answer of the election that ends it.

## Bounds

- A hot copy exits 2.5 s after the first answer of the election it ends in: 2.5 s after its first
  keepalive answer under one election, or after the new election's first answer when the leader
  changes. A copy refused only at hellos exits 2.5 s after the first.
- A provisional start still ends at 2.5 s when no answer names an election.
- The clock decides only when a refused boot gives up. Admission is the leader's: it offers only after
  its table holds the admitted boot silent for 2 s, so a longer retry never admits a boot beside a
  live one's keepalives.

Not covered: the same node re-elected while the boot meets only hello refusals (its connection to the
leader redialed inside the new window). Those name no election, so the provisional start runs on and
can end inside that window; closing it needs the refusing hello to name its election.

Tests: tests/cluster/test_membership.cc, `retry`.
