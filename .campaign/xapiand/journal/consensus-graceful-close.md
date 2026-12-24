# consensus-graceful-close: journal

State: waiting on jobs 261223-204911-4940b5 261223-204914-20516b 261223-204917-0b578e 261223-204920-085e39 261223-204924-706389 261223-204926-7c4279 261223-204929-15a948 261223-204939-7fc224
Quest: .campaign/xapiand/quests/consensus-graceful-close.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 (implementation; option (a)), code worktree consensus-wt/xapiand/consensus-graceful-close. `HostTransport::ended`: a Control end `closed` (close_notify) starts `Lane::confirm_until` = now + dead_after and `confirm(k, node)`: dial (pump) at once and each `redial` tick (asio timer `Lane::confirm`), cleared by `established`; at the deadline with no link, `node_gone(node)` (the old per-loop report, extracted). `failed`/`dead` report at once as before; `stop()` cancels the ticks. `Connection`: `ERR_clear_error()` before SSL_do_handshake, SSL_read, SSL_write, SSL_shutdown. Tests: new test/transport/graceful_test.cc (`rotate` A1, `stopped` and `back` A2), connection_test `queued_error` (A3). docs/mechanisms/host-transport.md: Node gone gains the rule, its lifecycle table, the edges, the cases.

## Next

1. Read the round's jobs (Evidence); push done once they are queued; then the correctness review.

## Blocked on

Nothing blocks. For the lead (files held by consensus-snapshot-progress):

- CMakeLists.txt: built ahead on this branch (the lead's brief allowed it for an unavoidable new target), 8 lines before `add_executable(consensus_transport_rotate_test ...)`: the `consensus_transport_graceful_test` target and `foreach(c rotate stopped back)` ctest entries `consensus_transport_graceful_${c}` (FIXTURES_REQUIRED consensus_tls, TIMEOUT 60). Why not links_test.cc: its anonymous-namespace `Loop`/`Host`/`fixture`/`context` collide with rpc_hosts.h's host harness, and its one ctest entry runs every case under TIMEOUT 30, too short beside A1's 3 s hold and A2's dead_after waits under TSan.
- CHANGELOG.md entry (not edited): "Transport: a Control link closed gracefully (close_notify, as a rotating reload closes it) is no node gone: the host redials and reports the node gone only when no Control link is up `dead_after` after the close; a failed or dead link reports at once as before. `Connection` clears the loop thread's OpenSSL error queue before every SSL call, so a stale error from other code no longer ends a link."
- Detent (LIBRARY_BOUNDARIES.md, its lead): behavior change: `on_node_gone` after a graceful Control close comes at dead_after (5 s) when the redial fails, instead of at the close.
- docs/mechanisms/host-connection.md (outside the file set) could name the error-queue rule; connection.h's header comment carries it.
- A3 discriminates only under OpenSSL 3: 4.1 (this host's default, /usr/local/include) reports a would-block SSL_read as WANT_READ with an error queued (probe below). Its jobs build against openssl@3 through an include shim (~/.scratch/xapiand/consensus-graceful-close/ssl3, a symlink to /usr/local/opt/openssl@3/include/openssl: clang keeps /usr/local/include ahead of `-isystem openssl@3` and drops a same-directory `-I`). Xapiand builds with openssl@3; CI's Linux rows run OpenSSL 3.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261223-204911-4940b5 (graceful_rotate at 890eba0); fails-without 261223-204914-20516b at `graceful-gone` (846c942) |
| A2 | 261223-204917-0b578e (graceful_stopped, graceful_back at 890eba0); fails-without 261223-204920-085e39 at `graceful-gone` (846c942), 261223-204924-706389 at `graceful-never-gone` (3912f93) |
| A3 | 261223-204926-7c4279 (connection_test, every case, OpenSSL 3, at 890eba0); fails-without 261223-204929-15a948 at `error-queue-kept` (3ad3ebb), OpenSSL 3 |
| A4 | CI on the pushed branch |

Probe 261223-204939-7fc224 (no `--for`): rotate_test, groups driver/rotate-*/reconnect/threads/identity/refill, rpc_host, links, hello, graceful, connection at 890eba0. Mutant branches `mutant/xapiand/consensus-graceful-close/{graceful-gone,graceful-never-gone,error-queue-kept}` (written by consensus build/mutants.py, not committed).

Local, at consensus:890eba0's code (quiet light, worktree build, OpenSSL 4.1 unless named): graceful_test `rotate` passed (node gone 0 at both hosts; follower term 2 -> 2, leader 2 -> 2; host 2 rotated 1), `stopped` passed (host 1 reported host 2 gone once, 1,502 ms after the close; dead_after 1,500, redial 200, lag 1 ms), `back` passed (2 of host 1's hellos refused, Control links 1 -> 2, node gone 0 at both); connection_test 21 cases passed; under OpenSSL 3 `queued_error` passed (2 frames, both open). Mutants (local): `graceful-gone` rotate FAIL "A1: no host reports the other gone" (gone 1 at both; term and leader kept: the pre-vote woke the resting leader), stopped FAIL "A2: not before dead_after past the close" (0 ms), back FAIL (link not redialed, gone 1); `graceful-never-gone` stopped FAIL "A2: host 1 reports host 2 gone", rotate and back pass; `error-queue-kept` under OpenSSL 3 queued_error FAIL (1 frame, both ends failed), under 4.1 passes. Probe (.scratch, OpenSSL alone, an established session over a socketpair, error raised before a would-block SSL_read): 3.6.5 SSL_get_error = SSL_ERROR_SSL, 4.1.0 = WANT_READ; a read that returns data clears the queue on both.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- **Where the tests live**: a new target, test/transport/graceful_test.cc on rpc_hosts.h, with a minimal Driver (InlineCompletion over PosixIO, one group loop) for A1; CMakeLists.txt built ahead (Blocked on). A3 is in connection_test.cc (its one ctest entry, TIMEOUT 120).
- **The deadline**: dead_after (`links.connection.dead_after`, 5 s default) from the close, on the connection's loop clock; ticks every `redial` (200 ms); the tick at the deadline reports whether or not a dial is in flight. No late rule (deadline.h): its 1 ms threshold against an asio timer would extend most deadlines under TSan load and double A2's bound; a loop that did not run past the deadline reports at its next turn, no worse than the base, which reported at the close.
- **Only `ConnectionEnd::closed` defers**: `failed` (truncated stream, TLS/socket error, abort; a peer's `stop()` aborts, so no close_notify), `dead` and `stuck` report at once. The local end's own graceful close (the rotating host) defers too, so the rotating host does not drop its peers' leaders either.
- **After the report** the lane dials on demand only (Raft's next send), as after a failed link: no endless redial of a gone node.
- **"Stops cleanly" in A2**: host 2 refuses every hello (check_boot), closes by a rotating reload, then stops (no listener): host 1's redials meet a refusal, then ECONNREFUSED. A pure "stop" aborts (failed) and is reported at once, covered by groups_test driver/quiescent.

## Reviewer's questions

- **Graceful close, then a partition (the redial hangs)**: the deadline is a tick, not a dial outcome: at dead_after past the close the tick reports the node gone with the dial still in flight (connect race 5 s, handshake 5 s). A partitioned peer costs dead_after past the close, as a silent link costs dead_after past its last byte. If the hung dial later completes, `established` makes it the link: a node that came back (a pre-vote round).
- **A close during an election**: the candidate's RequestVote/pre-vote frames and the voters' answers queue on the lane (64 control frames per group) while it redials, and go out on the new link; Raft resends what was dropped. No report arrives mid-election to call `leader_gone` again. If the peer was the leader at rest and does not come back, the report at dead_after starts the election, as at base it started at the close (the A2 cost).
- **The gone / redial / dead_after race**: one deadline per lane, on one loop. A link up before the deadline clears `confirm_until`; the tick after it returns (lane.link set or confirm_until 0). A link up after the report is a returned node. A new link that closes gracefully again restarts the deadline (the timer re-armed: the old wait is cancelled); one that fails reports at once, once. Simultaneous dials from both ends (both confirm) settle to one link in Links (T6), so each end's `established` clears its own deadline. `stop()` cancels each tick and `confirm` checks `stopping`. Lanes are never erased, so a tick never outlives its lane.
