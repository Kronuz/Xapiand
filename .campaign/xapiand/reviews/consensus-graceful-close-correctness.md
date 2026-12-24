# consensus-graceful-close review: correctness

Commit: consensus:890eba0519b8afa4abafa7c764b67d5142c44ee9
Verdict: CHANGES
Date: 2026-12-23

## Evidence I relied on

None of the quest's jobs had ended when this review was written: 261223-204911-4940b5,
-204914-20516b, -204917-0b578e, -204920-085e39, -204924-706389, -204926-7c4279, -204929-15a948 and
-204939-7fc224 were all `queued`, and CI run 51494932484 was queued. This verdict does not rest on
them. They decide A1-A4 on their own when they end. The one blocking finding below comes from my
own probes, not from a job that is still pending.

## What I checked myself

Scripts are in `.scratch/xapiand/review-consensus-graceful-close-correctness/` in the home checkout.
Run them as `run.sh <consensus checkout> <out>` and `mutant-suite.sh <checkout> <out>`. I ran them
locally under `quiet light`, against the worktree's build/_deps and tls-fixture (OpenSSL 4.1,
macOS arm64). The outputs are in the worktree's `.scratch/review-correctness/`.

- `probe.cc` runs four cases under ASan and UBSan at 890eba0. All passed, with no sanitizer reports.
  - `hang`: graceful close, then host 2 stops and a raw listener takes its port. The listener never
    accepts and never answers TLS, so host 1's redial hangs in the TLS handshake. Host 1 reports
    host 2 gone once, 1,503 ms after the close (dead_after is 1,500 ms).
  - `stopconf`: host 1 stops while confirming, and reports nothing (0 reports) after the deadline.
  - `flapfail`: after a close, host 2 comes back, then aborts. Host 1 reports once, 0 ms after the
    abort, and makes no second report at the first close's deadline.
  - `reclose`: after a close, host 2 comes back, closes again, then stops. Host 1 reports once,
    1,501 ms after the second close, so the deadline restarts.
- Mutant M-dialing: `confirm` returns early when `lane.dialing`, which ends the ticks while a dial
  is in flight (host_transport.h:1333, adding `|| lane.dialing`).
  - The probe's `hang` kills it: 0 reports at 4 s, on the FAIL line "one report while the redial
    hangs".
  - The quest's own `graceful_test` rotate, stopped and back all pass against it (`mutant-suite.sh`,
    output in `mutant-suite.log`).
- Classification, by reading the code:
  - `closed` needs the peer's close_notify (SSL_ERROR_ZERO_RETURN) and this end's shutdown
    (connection.h:367-405).
  - A truncated stream ends `failed`. No SSL_OP_IGNORE_UNEXPECTED_EOF is set anywhere, and
    connection_test `abort_truncates` covers this.
  - close_notify followed by an RST before this end's close_notify fails the writer, so the end is
    `failed` and reported at once.
  - This host's own `stop()` sets `stopping` before `ended` runs.
  - Stuck and dead ends report at once.
  - Control's loop is fixed per node (`loop_of_node`), so a redial cannot land on another loop's
    lane.
- The confirm timer has a single chain. `expires_after` cancels the wait still pending. A handler
  that had already completed re-arms the timer and cancels the newer wait, so one chain remains.
  `scheduler.now()` is steady_clock, the same clock as asio's steady_timer.
- A redial that reaches a new incarnation clears the deadline, so the transport makes no report. A
  restarted leader campaigns, and a follower at rest answers its leader's own pre-vote
  (core.h:1548-1555), so the group re-elects. This is by code reading; I did not run it.
- ERR_clear_error sits before every SSL I/O call: SSL_do_handshake (connection.h:133, inside the
  retry loop), SSL_read (:240), SSL_write (:259) and SSL_shutdown (:395, in each retry's condition).
  No other SSL_read, SSL_write, SSL_do_handshake, SSL_shutdown or SSL_get_error call exists in
  include/ or src/. Each clear runs right before a synchronous SSL call. No OpenSSL error can be
  pending for another caller across that point except one already held across a co_await, and
  `want` (:220) already cleared such errors at the base.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| G1 | yes | gap | this branch | The named risk "graceful close, then a partition where the redial hangs" has no test. A mutant whose `confirm` stops ticking while a dial is in flight never reports a dead peer, and it passes every case of `graceful_test`. The `stopped` redials fail fast with ECONNREFUSED, so no test ever reaches the deadline with a dial still in flight. The head itself is correct: the probe reports at 1,503 ms. | probe `hang` (head passes; mutant M-dialing fails "one report while the redial hangs"); `mutant-suite.log` (rotate, stopped and back pass under M-dialing); host_transport.h:1333 | Add a `hang` case to test/transport/graceful_test.cc as probe.cc does it: after the close, stop host 2 and listen on its port without accepting. Check one report at a time t with dead_after <= t <= dead_after + redial + lag, well under the 5 s handshake deadline. Its fails-without job runs against M-dialing. | Gone reported at dead_after past a graceful close on every redial outcome | "" |
| N1 | no | gap | this branch | Only the SSL_read clear has a fails-without test (A3). Mutants that remove the clear before SSL_do_handshake, SSL_write or SSL_shutdown would survive. The code is the same one-line rule at each site. | connection.h:133, :259, :395 | Optional: queue an error before a write that would block, or before close(), in connection_test. | Clear error queue before every SSL call | "" |
| N2 | no | nit | this branch | The new graceful block was inserted under the existing comment "# A rotating reload (rpc-lane.md, Rotation)". That comment now labels the graceful target, and rotate_test's target has no comment. | CMakeLists.txt:447-455 | Move the rotate comment down to `add_executable(consensus_transport_rotate_test ...)`. | | "" |
| N3 | no | nit | this branch | A1's "follower keeps its term and leader" check does not discriminate. Under `graceful-gone` the term and leader are also kept (journal: the pre-vote wakes the resting leader), so only the gone count kills that mutant. The quest's "fails at the base (gone 1, the follower elects)" holds only for its first half. | graceful_test.cc:199-201; journal Evidence | None required. The gone check is the A1 FAIL line. | | "" |
| N4 | no | nit | this branch | A Control link that closes gracefully again within each dead_after (a rotation storm) restarts the deadline every time, so it is never reported gone. The peer is live at TLS and hello level each time, which is the rule's intent; noted for Detent's lead. | host_transport.h:1306-1309; probe `reclose` | None. | | "" |

## Not run

- A TSan build of the probes. ASan and UBSan only, all locally. CI's linux-tsan row covers
  `graceful_test`.
- A close during an election, and a redial that reaches a restarted incarnation at the Core level.
  I settled these by reading core.h:678-745 and :1548-1555, without a run.
- The quest's evidence jobs and CI, which were all queued when I wrote this.
- Linux and OpenSSL 3 for the probes. A3's OpenSSL 3 discrimination is the job
  261223-204929-15a948's to show.
- Session note: I ran as a subagent, not as a session titled `xapiand · reviewer
  consensus-graceful-close correctness`.
