# consensus-make-before-break review: correctness

Commit: consensus:ed94b96174b911cb5fa179129de59b59c92a1dac
Verdict: CHANGES
Date: 2026-12-25

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

- A1/A2 261225-131225-7f1431, A3 261225-131228-440d7d, at this head; the six fails-without jobs
  (b5e2ec, 20a9a4, 3a32e4, 8976c7, 499766, beb2bb, prefix 261225-1312) and 515fef, 041740 still hold.
  I read the cases they run (rotate_test held-caller/held-server/peer-calls/drain-by, rpc_test
  uncalled-, raced-, closed-requeued, groups-window): they check values (bytes, `total`, outcomes,
  counts), not only completion.
- The design reviewer's probe 261225-132248-5f1e02 (drain_by with echoes, 12 runs).
- GitHub CI run 51834452312 at this head: linux-tsan, linux-x86_64-clang, linux-arm64-gcc,
  freebsd-x86_64 passed when written; macOS, ASan/UBSan and gcc still running (A5 is the lead's gate).

## What I checked myself

Reading, at ed94b96 (code against rpc-lane.md "Lifecycle" and "A call at each event"):

1. A handed-back Call's lifetime. `hand_back` (rpc.h:914-922) moves the events out, finishes the
   call with an empty `Events` (no `done`, no outcome counted, ticket cancelled, `index_` and
   `chunks_` erased), then calls `requeue_`. `sendable` is 0 before credit (rpc.h:393-394), so an
   uncalled call's only chunk is the one `pending` entry and a called one's is `retained`; `total`
   and the window travel in `Requeued.options`. A Call frame still in `small_` after its hand-back
   is written and discarded by the drained peer (rpc.h:825-826). No call is answered twice.
2. Table lifetimes. Every hand-back reaches `requeued` with the old table still alive and already
   out of `current` (start_drain retires before `drain()`, host_transport.h:1856-1858; close_table
   moves the table out before `close()`, 1958-1969; at the peer's Drain, `current` is draining, so
   the call goes to `pending`, 1833). `~Lane` clears `requeue_` (rpc.h:374-377). `Placed::on` is
   re-pointed or erased at every hand-back and end; vector moves of `retired` keep `Lane` addresses.
   `start_drain` saves the lane pointer before `retire` invalidates `t` (1854-1857).
3. Strands. Every table, `RpcPeer`, `Lane` (group and later links) and the D3 wait run on the
   node's bulk loop (`bulk_loop_of_node`; accepted connections are rehomed before `adopt`,
   links.h:327-336); pool grants re-enter through `post_` guarded by `alive_` (rpc.h:697-704).
   No table is touched from two strands; TSan passed in CI.
4. drain_by and link loss racing a hand-back: a retired table holds only called calls (all uncalled
   ones were handed back at its drain, and nothing is placed on a draining table), so its abort and
   close end calls `connection_aborted` and hand back none; `rotate_aborted` counts only calls on
   that table (2167-2169).
5. N5's callers (below).

Probe, `.scratch/xapiand/review-consensus-make-before-break-correctness/run_peer_drain.sh` with
`peer_drain.cc` (a case patched into rpc_host_test in the job's checkout, restored after): host 2
calls host 1 (3 s deadline) 300 ms after host 1's `drain()`, three runs.

- Head, job 261225-133953-f7955d: every run the call ends `timed_out` at 3000 ms; host 2 makes
  929-972 links in those 3 s, `requeued` 928-971; host 1 drains 930-973 tables.
- consensus main 2a594ac, job 261225-133954-e58c7f: every run the call ends `not_processed` in
  3 ms; host 2 makes 1 link.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | yes | defect | this branch | A call to a peer that runs `HostTransport::drain()` (graceful shutdown, T8) is handed back at every Drain the peer sends and placed again forever: the draining peer accepts each new link and drains its table at once (`open_rpc`, host_transport.h:1812), its `Drain` (id 0) hands the call back (rpc.h:889-892, 914-922), `requeued` puts it in `pending` (1833-1836) and `rpc_arrived` retires the link and dials at once (2093-2097), with no spacing after an `up` dial. The call ends `timed_out` at its deadline instead of `not_processed` in 3 ms, and the caller's host makes about 320 TLS links per second to the leaving node for as long as calls wait. D7 rules what the draining host's own calls end with, not what its peers' calls end with. Xapiand does not call `drain()` today; the library's documented shutdown path is broken for every peer. | probe 261225-133953-f7955d (head) against 261225-133954-e58c7f (main) | Bound the re-placement so a call the peer's Drain keeps refusing ends `not_processed` (for example: a call handed back by a peer's Drain a second time, or from a table the peer drained before serving any call, ends `not_processed`), choosing a bound that keeps D6's three-link case and `stream-both` ok. Test: rpc_host_test `peer-shutdown` (this probe's shape): host 2's call after host 1's `drain()` ends `not_processed` within 1 s, host 2 makes at most 2 links; a mutant that removes the bound, which fails it (it fails at this head). | a hand-back is placed again only where it can run | |
| C2 | no | gap | this branch | A call handed back to `pending` by the peer's Drain on an already retired table gets no dial: `requeued` only arms its deadline (host_transport.h:1836), and `rpc_arrived` dials only when it retires `current` (2093-2097). It waits until the old link ends or another dial runs. By reading, that is reachable only when this end's replacement dial already failed with nothing waiting and the peer drained without dialing (its idle drain, whose old link then closes within a round trip), so the delay is small. | host_transport.h:1836, 2093-2097 | Dial in `requeued`'s pending branch (`pump`), so every hand-back follows one rule. | a hand-back is placed again only where it can run | |
| C3 | no | nit | this branch | `retained` keeps a second copy of each inline request, or a stream's first chunk, from its Call until the peer's first frame, charged to no pool: a slow handler's inline calls each keep up to `chunk_bytes` outside `rpc_outgoing_bytes`. | rpc.h:802-803 | Name the bound in rpc-lane.md "Credit and pools", or charge it to `outgoing`. | limits load-bearing | |
| C4 | no | nit | this branch | `requeued` finds the call by a linear scan of `peer.calls`, so a drain handing back n calls costs O(n²); a miss returns silently and drops the call with its `done` unrun (unreachable by reading). | host_transport.h:1822-1825 | Key the lookup by (table, handle), and end a miss `not_processed` rather than dropping it. | - | |
| C5 | no | nit | this branch | A handed-back call carries its late-extended deadline (`c.deadline`, rpc.h:918), and `pending` and the new table reset `extended`, so it can take the late rule twice. | rpc.h:918; host_transport.h:1835 | Carry `extended`, or the original deadline and timeout. | - | |
| C6 | no | nit | this branch | `await_superseded` starts its own `handshake` period (links.h:590) beside the hello's `deadline`, already running; a wait to its end makes `write_hello` fail on the expired outer deadline, so the dialer sees an aborted hello, not the refusal rpc-lane.md's failure row says. | links.h:590-598, 351 | Wait until the hello's own deadline. | - | |

Non-blocking notes:

- N5, a placed-again fetch to a peer gone for good ends `timed_out` at `fetch_deadline` (30 s),
  not `connection_aborted` at the failed redial. Xapiand's one fetch caller is strata's install,
  `l->strata->fetch` (src/cluster/groups.cc:324-340), used by `fetch_pin` and `stage`
  (strata include/strata/group/group.hh:2029-2040, install.hh:461-466, 546-553). Any error,
  whatever its code, throws `install_failed` and answers `validation_failed`, and the leader
  retries, so no caller's correctness depends on the code. Latency: `stage` waits for its whole
  window of 4 fetches (`window_awaiter`), so one fetch that waited for `calling` credit when the
  source died holds the stage, and the learner's apply behind it, up to 30 s instead of a redial.
  That needs the 256 MiB calling pool exhausted at that moment, and a fetch placed fresh to a gone
  peer already waits the same 30 s on main. No Xapiand test sets `calling_bytes` or
  `fetch_deadline`, and none kills an install's source. Not blocking. Keep it, and say so in the
  first row of the fetch table (the design review's option a).
- F9 (the lifecycle's "up / it fails or dies" cell) and F10 (hunt row Xapiand:f226285ff) from the
  design review stand as written.
- Session: I ran as a subagent of the lead, not a session of my own, so the `claude -n` title rule
  does not apply.

## Not run

No local or TSan build of my own (CI's TSan passed at this head). macOS, ASan/UBSan and gcc CI were
still running when this was written. C2 was read, not run. The probe checks one shutdown shape
(host 1's `drain()` with no call in flight). It does not check a rotation racing a peer's
`drain()`, or a peer that `drain()`s and then `stop()`s, where calls should end `not_connected` or
`timed_out`. N5's 30 s was read, not run.
