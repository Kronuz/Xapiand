# root-close-answers-pending: A closing root answers every call still in progress, and a node's teardown never throws

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status root-close-answers-pending`.

## Outcome

A root that closes answers every call it still holds (a join being admitted, a record or run in
progress) with a defined failure, so no caller waits forever on a closed root. `Node::quiesce`
and `Node::unbind` take a deadline and return false past it instead of throwing; `~Node` never
throws and never destroys the transport under a live task; the manager gives `unbind` a bound and
past it leaves through its abandoned-exit path. Cause and prototype: the explore note
docs/dev/explore/seed-rejoin-expiry.md on branch explore/xapiand/seed-rejoin-expiry
(Xapiand:c7483bbc5; fix Xapiand:0c0eea2bf, test fix Xapiand:202a45581).

## Acceptance criteria

- A1 A root closed while a join's admission is in progress answers the join and the stop ends
  within its bound: the close-join test in test_cert_renewal.cc, failing without the fix (the
  explore run 261225-111527-85750f aborted with exit 134 at the parent), passing with it.
- A2 Every call the root holds at close (run, record, the join hook) gets its fallback answer: a
  test per kind, or one mutant per kind (drop that kind's fallback) killed with a FAIL line.
- A3 `unbind(deadline)` past its deadline returns false and the process leaves through the
  abandoned path, never `std::terminate`: a test that holds a Links task past the bound.
- A4 The seed-rejoin test no longer races the next renewal's save-to-reload window: 100 runs
  pass at the landed code, and the 500 ms mutant fails it on the parent.
- A5 The suite passes at the landed code; the teardown suites (cert_renewal, server, stop_quorum,
  root_close, cluster_process_*) 25x under TSan; [ci] CI green.
- A6 [artifact] `docs/mechanisms/node-teardown.md`: who answers a closing root's calls, the
  teardown order and each bound.

## Contracts

None outside Xapiand. `Node::quiesce`/`unbind` change signature (a deadline, bool result); every
caller is in this file set.

## Decisions

- Lead, 2026-12-25: its own quest, after cert-ca-replace, which changes membership_root.*, node.*
  and joins.cc heavily (304 lines). Start from the explore commits rebased onto master after
  cert-ca-replace lands, never by merging the explore branch.
- Lead, 2026-12-25: release-blocking: `~Node` throwing terminates the process on a stop.

Lead, 2026-12-30 (converge): ruling: Class: the D16 stop bound shared by eight steps, each either going on at its end or abandoning the stop. Rounds 1-2 moved time between them; e15ef5331's reserve applied to every step, so the abandoning steps ended 1.5 s early (both test_node failures). Design that ends it (journal 'Round 3' lifecycle table, Rulings 19, fix 96698255b): the reserve shapes only the steps that go on (the control's first drain, Stop 1's graces, the chores' cancel end by S = D - unbind_reserve); every step that abandons (quiesce, Stop 1's wait, Stop 2's drains, Stop 3's join, unbind) keeps D, as on master. Tests assert the table's rows (abandon at D, never earlier; unbind has at least the reserve when the abandoning steps finished by S). This changes Rulings 14's Stop 3 line, confirmed here.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

None.

## Tasks

- T1 Port the explore fix and test onto master after cert-ca-replace; A1-A6 (these files;
  implementation, opus, high).
