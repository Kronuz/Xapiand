# consensus-graceful-close: journal

State: waiting on CI: consensus run 51581154263 at 2aa14c6, macos-x86_64 rerun (its one failure, connection_test read_slowly vacuity assert at connection_test.cc:1090, is a hunt row, not this quest's file); then the lead re-accepts correctness (--fix-scope, test model only) and lands
Quest: .campaign/xapiand/quests/consensus-graceful-close.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 (implementation; option (a)), code worktree consensus-wt/xapiand/consensus-graceful-close. `HostTransport::ended`: a Control end `closed` (close_notify) starts `Lane::confirm_until` = now + dead_after and `confirm(k, node)`: dial (pump) at once and each `redial` tick (asio timer `Lane::confirm`), cleared by `established`; at the deadline with no link, `node_gone(node)` (the old per-loop report, extracted). `failed`/`dead` report at once as before; `stop()` cancels the ticks. `Connection`: `ERR_clear_error()` before SSL_do_handshake, SSL_read, SSL_write, SSL_shutdown. Tests: new test/transport/graceful_test.cc (`rotate` A1, `stopped` and `back` A2), connection_test `queued_error` (A3). docs/mechanisms/host-transport.md: Node gone gains the rule, its lifecycle table, the edges, the cases.

- Fix round 1 (correctness review CHANGES: G1; N1-N4), consensus:6dce38a. graceful_test `hang` (G1); connection_test `queued_error_write`, `queued_error_handshake` (N1); CMakeLists rotate comment back on its target and `hang` ctest entry (N2); host-transport.md cases table gains `hang`, rotate's row says why the term check holds under `graceful-gone` (N3). Mutants regenerated at 6dce38a, one site each (~/.scratch/xapiand/consensus-graceful-close/r1/mutants.py): graceful-gone 3b57935, graceful-never-gone 978d1fd, dialing-stops-confirm 8ceba30, read-clear-kept 3ee6b32, handshake-clear-kept 3860a45, write-clear-kept ace479b (branches `mutant/xapiand/consensus-graceful-close/NAME`). Pushed.

- CI fix round (CI run 51502331901 at 6dce38a: `back` FAIL on linux-asan-ubsan and linux-arm64-gcc, "node gone 2 at host 1", links 1 -> 4; `hang` FAIL on macos-arm64, gone 6 ms after the close). Cause, a test model, not a product race: `Linked` refused hellos at host 2 alone. Each end checks its peer's hello (links.h offer:234, adopt:372) and the acceptor starts its link before the dialer checks the reply, so host 2's own confirm redials, accepted by host 1, became links at host 1 that host 2 then aborted (refusing host 1's reply): a `failed` Control end, reported gone at once (the designed rule). It happens whenever host 1 has no offered dial to win the tie-break (lower node wins), i.e. on the hosts' redial phase: slower hosts drift into it. Fix consensus:b78d29d: both hosts refuse while `refusing` holds; `back` checks "no Control link while the hosts refuse" (stats.links unchanged over the window), which fails under the old model; host-transport.md says why. Bounds unchanged (dead_after, redial, measured lag). Local ASan under 2 busy loops, fixed: back 0/24, hang 0/24, stopped 0/24. Class: "no Control link forms while the hosts refuse" (the premise of every bound in the refusing cases); sites stopped, back, hang: consensus:2aa14c6 checks it at each (`Linked::none_up`, host 1's stats.links unchanged since the close). Local at 2aa14c6 under load: stopped, back, hang, rotate 0/16 each; the old one-sided model with the check, back 0/60 locally (a ~2.5% rate: too few runs to show it firing; the before probe's every failure shows the extra links, below).

## Next

1. The reruns, the probes (Evidence) and CI at 2aa14c6 end; the correctness review's acceptance at 6dce38a predates the graceful_test change (the lead's call).

## Blocked on

Nothing blocks. For the lead (files held by consensus-snapshot-progress):

- CMakeLists.txt: built ahead on this branch (the lead's brief allowed it for an unavoidable new target), 8 lines before `add_executable(consensus_transport_rotate_test ...)`: the `consensus_transport_graceful_test` target and `foreach(c rotate stopped back)` ctest entries `consensus_transport_graceful_${c}` (FIXTURES_REQUIRED consensus_tls, TIMEOUT 60). Why not links_test.cc: its anonymous-namespace `Loop`/`Host`/`fixture`/`context` collide with rpc_hosts.h's host harness, and its one ctest entry runs every case under TIMEOUT 30, too short beside A1's 3 s hold and A2's dead_after waits under TSan.
- CHANGELOG.md entry (not edited): "Transport: a Control link closed gracefully (close_notify, as a rotating reload closes it) is no node gone: the host redials and reports the node gone only when no Control link is up `dead_after` after the close; a failed or dead link reports at once as before. `Connection` clears the loop thread's OpenSSL error queue before every SSL call, so a stale error from other code no longer ends a link."
- Detent (LIBRARY_BOUNDARIES.md, its lead): behavior change: `on_node_gone` after a graceful Control close comes at dead_after (5 s) when the redial fails, instead of at the close. Review N4: a Control link that closes gracefully again within each dead_after (a rotation storm) is never reported gone; the peer answers TLS and hellos each time.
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
| A1 | 261224-060433-55efe1 (graceful_rotate at 2aa14c6, rerun of 261223-213802-ff77af); fails-without 261223-213808-b5ee5a at `graceful-gone` (3b57935) |
| A2 | 261224-060437-177b2e (graceful_stopped, _back, _hang at 2aa14c6, rerun of 261223-213812-048b97); fails-without 261223-213817-e014b6 at `graceful-gone` (3b57935), 261223-213823-2d0039 at `graceful-never-gone` (978d1fd), 261223-213828-31e47b (graceful_hang) at `dialing-stops-confirm` (8ceba30) |
| A3 | 261224-060440-b0901c (connection_test, every case, OpenSSL 3, at 2aa14c6, rerun of 261223-213840-0b86b5); fails-without 261223-213845-9f5e0f (queued_error) at `read-clear-kept` (3ee6b32), 261223-213850-032502 (queued_error_write) at `write-clear-kept` (ace479b), OpenSSL 3 |
| A4 | CI on the pushed branch at 2aa14c6 (pushed; 6dce38a's run 51502331901 failed: back, hang, cause above) |

Probes, CI fix round (ASan+UBSan RelWithDebInfo, loop.sh in ~/.scratch/xapiand/consensus-graceful-close: 200 runs, 2 at once, beside 2 busy loops, `--cpus 4`): before, at 7514053: `back` 261224-053248-5fb614 (pending); `hang` 261224-053249-6af061 cancelled as superseded (head moved before it was cited), `back` 261224-053248-5fb614: 5 of 200 failed, each "Control links 1 -> 3; node gone 1 at host 1" (one link formed and aborted while host 2 refused). `hang` 261224-054011-977dab: 0 of 200 (rarer here than on CI's macOS row). After, at b78d29d: `back` 261224-054013-d6fdf6 0 of 200; `hang` 261224-054014-cb3a46 0 of 200. Reruns at b78d29d passed: 261224-054223-a22881 (A1), 261224-054226-8d3ca2 (A2), 261224-054229-5cb7a7 (A3); superseded by the reruns at 2aa14c6. At 2aa14c6: `back` 261224-060449-9b2d6f, `hang` 261224-060450-69278b (pending).

Round 0's jobs (261223-204911-4940b5 ... -204939-7fc224, at 890eba0 and its mutants) are superseded by round 1's.

Local, round 1 at 6dce38a's code (quiet light; OpenSSL 4.1 unless named): graceful `hang` passed (listener up 13 ms after the close; host 1 reported host 2 gone once, 1,501 ms after the close; dead_after 1,500, redial 200, lag 2 ms), `stopped` passed (once, 1,501 ms); connection queued_error, queued_error_handshake, queued_error_write passed under 4.1 and 3 (write: 1 frame of 1,048,576 bytes, both ends open). Mutants (local): dialing-stops-confirm `hang` FAIL "A2: host 1 reports host 2 gone" (0 reports at 3.5 s); write-clear-kept (OpenSSL 3) queued_error_write FAIL (0 frames, both ends failed); handshake-clear-kept (OpenSSL 3) queued_error_handshake passes (an equivalent mutant: Review findings, N1).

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
- **Per-site mutants** (round 1): the clears are one mutant each (read-clear-kept, handshake-clear-kept, write-clear-kept) instead of round 0's all-four `error-queue-kept`, so each fails-without job names the clear it proves; A3's fails-without jobs run their one case after the certificates fixture.
- **"Stops cleanly" in A2**: both hosts refuse every hello (check_boot; one end alone makes the other's redials links it then aborts, CI fix round), closes by a rotating reload, then stops (no listener): host 1's redials meet a refusal, then ECONNREFUSED. A pure "stop" aborts (failed) and is reported at once, covered by groups_test driver/quiescent.

## Review findings (correctness, round 0 at 890eba0)

- **G1** (blocking), fixed in 6dce38a: graceful_test `hang` as the probe does it: after the close host 2 stops and `silent_listener` binds its port (listen, never accept), so host 1's redial connects and hangs in the TLS handshake; every wait stays under the 5 s handshake deadline. Checks values: one report, at >= dead_after and <= dead_after + redial + lag + 500 ms past the close, the listener up a redial before the deadline. Fails-without 261223-213828-31e47b at `dialing-stops-confirm` (`|| lane.dialing` in confirm's early return). Class: "gone is reported at dead_after past a graceful close on every redial outcome"; sites: redial refused (`stopped`), refused then back (`back`), connect refused (`stopped`, after host 2 stops), handshake hangs (`hang`, new), the link up again (`rotate`, `back`), a fresh failure after a re-link (probe `flapfail`) and a second close (probe `reclose`): the last two are the reviewer's probes, head passing; the outcome they check (failed reports at once; a new close restarts the deadline) is the base rule for `failed` and the documented N4 behavior, not a redial outcome, so no new test.
- **N1**, done for the write; the handshake one cannot fail; the shutdown one cannot be driven. `queued_error_write` (16 KiB send and receive buffers, one 1 MiB frame: the writer's SSL_write meets WANT_WRITE with the error queued) fails under `write-clear-kept` with OpenSSL 3 (job 261223-213850-032502). `queued_error_handshake` passes under `handshake-clear-kept` with OpenSSL 3.6.5 and 4.1: the handshake state machine clears the queue on entry (ssl/statem/statem.c, `state_machine`), so that clear is redundant on these versions; the test stays as the rule's value check for a library that does not, no fails-without job. SSL_shutdown consults SSL_get_error only when it returns < 0, which needs the close_notify's write to block right after a flush that completed (the writer reaches SSL_shutdown only once every queued byte was taken); the socket's free space at that instant is not controllable from the test without raw writes that corrupt the stream or racing the peer's reads, so no deterministic test.
- **N2**, done: the rotate comment is back on `add_executable(consensus_transport_rotate_test ...)`.
- **N3**, stated, not changed: under `graceful-gone` host 1's report calls `leader_gone(2)`; the follower's pre-vote reaches a live, resting leader, which answers and stays leader (core.h:1548-1555), and a pre-vote does not bump the term, so GroupState (role, term, leader, resting) after 3 s is the same as without the report: the round leaves no state the Driver exposes. Only the gone count discriminates; host-transport.md's rotate row says so.
- **N4**, no change: a rotation storm within each dead_after keeps the peer live at TLS and hello level, which is the rule's intent; listed for Detent's lead under Blocked on.

## Reviewer's questions

- **Graceful close, then a partition (the redial hangs)**: the deadline is a tick, not a dial outcome: at dead_after past the close the tick reports the node gone with the dial still in flight (connect race 5 s, handshake 5 s). A partitioned peer costs dead_after past the close, as a silent link costs dead_after past its last byte. If the hung dial later completes, `established` makes it the link: a node that came back (a pre-vote round).
- **A close during an election**: the candidate's RequestVote/pre-vote frames and the voters' answers queue on the lane (64 control frames per group) while it redials, and go out on the new link; Raft resends what was dropped. No report arrives mid-election to call `leader_gone` again. If the peer was the leader at rest and does not come back, the report at dead_after starts the election, as at base it started at the close (the A2 cost).
- **The gone / redial / dead_after race**: one deadline per lane, on one loop. A link up before the deadline clears `confirm_until`; the tick after it returns (lane.link set or confirm_until 0). A link up after the report is a returned node. A new link that closes gracefully again restarts the deadline (the timer re-armed: the old wait is cancelled); one that fails reports at once, once. Simultaneous dials from both ends (both confirm) settle to one link in Links (T6), so each end's `established` clears its own deadline. `stop()` cancels each tick and `confirm` checks `stopping`. Lanes are never erased, so a tick never outlives its lane.
