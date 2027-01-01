# token-join-multicast review: correctness

Commit: 7da2486baf8c50c79f67598b05342e044ac1353a
Verdict: APPROVE
Date: 2027-01-01

## Evidence I relied on

- The code at Xapiand:7da2486ba (diff `origin/master...7da2486ba`; src and the test are unchanged since
  6de57bc84, so the A2 jobs built at 18eed49f1 and the mutant Xapiand:e656890d6, 6de57bc84 plus one line,
  stand for this head's code), consensus at its pin 1f288fc1a77c (`seeds.h`, `admission_join.h`).
- No job of this quest has ended yet: A2 270101-051159-7cf532 (join, off, forged) and its fails-without
  270101-051204-4afe61, A3 270101-052129-8c0bbc (async_check --strict and the request-deadline table),
  A4 270101-052037-6c497d then 270101-052124-18d8f0 (vm-check 3, node 3's launch carries no `--seed`),
  and CI at 9f4055fde7c2 are queued. `campaign status` holds the landing on every one of them; this
  verdict is the code's, and a failure among them is a new round. I did not read their logs (none exist).

## What I checked myself

Reading only, no probe job. Answers to the lead's questions:

4. Listener lifetime. `SeedListener` (seed_listen.h) owns its `io_context` and a work guard; the ctor
   opens the sockets synchronously (`Seeds::start`) and only arms the receive; the loop runs only in
   `listen()` (`run_one_until(until)`, seed_listen.h:68) and in the dtor, on the constructor's thread.
   No thread is made. It is a local `std::optional` in `join_cluster` (identity.cc:573), so every exit,
   return or throw (a `--seed`'s refusal, a member's refusal through a hint, `waiting` throwing "stopped
   while joining", the limit), runs `~SeedListener`: stop (both sockets closed, timers cancelled), drop
   the guard, `run()` until drained; every Seeds handler returns at once on `stopping_`/abort, so the
   drain cannot throw during unwinding. `join_cluster` returns inside `resolve_identity`, before
   `make_node` (server.cc:821, 834), so the UDP sockets close before the cluster port binds and no TCP
   socket exists meanwhile: torn-founding's order holds. Waits: `listen(due)` and `sleep_until(due)`
   with `due = min(until, now + pause)` (identity.cc:660-669); each attempt bounded by min(10 s, left)
   through consensus's `Bounded`, which closes the stream at its deadline. Past the limit the last pass
   asks each `--seed` and any just-offered seed once more at a 1 ms bound before the throw (C2).
5. Multicast off: `--no-multicast` leaves `multicast` empty and the join throws at once "no seed to ask
   (no --seed, and multicast is off)"; unavailable: Seeds reports the failing step and retries setup, the
   join waits to its limit and throws "no seed to ask: multicast heard no member within <limit> (multicast
   unavailable: ...)" (identity.cc:653-657), as the quest states; `off` asserts all three texts, the exit
   code, the timing window and no certificate saved. `--seed` joins: `ask(..., hint=false)` keeps the old
   classification (a `cluster`/`ca`/malformed refusal ends the join, `unavailable:` retries, name taken
   draws again), the round cadence is the same 100 ms doubling to 5 s; the old early give-up is gone
   (R2), so a `--seed` join now ends at its limit rather than one pause before it. With multicast on, a
   `--seed` join also asks heard seeds, as D141 intends.
6. The tests assert values: node4's `joined cluster <id>`, its `ca.pem` equal to the founder's, a
   directory of four, the write landing and read back on every node; `off`'s exact messages and window;
   `forged`'s skipped ports with their reasons (`join: connect`, `join: the member is another
   cluster's`), the state holding `node.key` alone, the per-target ask count bounded by the backoff
   (1 + log2(1 + elapsed), sound for 1 s doubling), and no forged port in `peers`. The mutant drops every
   offer (`heard->listen(due);`), so node4 has no seed and never joins: `join` must fail there; the job
   deciding it is queued.

Also checked: rename through a heard seed keeps it offered and re-asks with the new name (identity.cc:640,
647-649); `failed(id)` answers every other non-joining offer, as Seeds' contract requires; the test
switches compile only under `BUILD_TESTS`; the gate row (gate_vm.py `self.multicast`) drops `--seed` only
for node N with 3 or more nodes, and A4's job checks node 3's launch has none.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | no | nit | this branch | A CA-proven member's `unavailable:` answer through a heard seed goes to Seeds' backoff (1 s doubling to 60 s), so a multicast-only joiner behind a busy leader retries up to once a minute, not at the `--seed`'s 5 s cap, and logs each as "multicast seed skipped". The note's table says so. | identity.cc:610-612, 642-644 | Owner's call: keep, or retry a member's `unavailable:` on the `--seed` cadence | join retry cadence | "" |
| C2 | no | nit | this branch | Past the limit the final loop pass still asks every `--seed` and any seed offered by the last `listen` at a 1 ms bound before throwing; the overshoot is milliseconds plus a `--seed` hostname's blocking `system_resolver` (main). | identity.cc:628-645, 653-657 | Check `until` before the pass, or leave it | join limit | "" |
| C3 | no | gap | this branch | The `forged` case covers a dead port and another cluster's member, not a TLS server with the token's cluster id and an unpinned CA (`ca`, skipped) nor a hint whose member refuses the token (`refused by the member`, which must end the join); both go through the one branch at identity.cc:602, which the mutant does not exercise. | identity.cc:602-605 | A forged case with an unpinned CA, and an expired or used token joined through multicast exiting nonzero | hint classification | "" |

## Not run

No probe jobs (host queue at 31 jobs; each question settled by reading). Not run: the A2, A3 and A4 jobs
and CI (queued, not mine to rerun); a stop (SIGTERM) during a multicast wait; Linux SO_REUSEPORT delivery
between a member and a joiner on one host (the A2 job on macOS, CI's Linux rows decide it); a multi-NIC
guest where the default route is not the L2 (A4's job decides the gate's case).
