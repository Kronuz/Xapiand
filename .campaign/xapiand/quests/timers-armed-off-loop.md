# timers-armed-off-loop: A host timer armed or cancelled off its loop's thread runs on the loop

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status timers-armed-off-loop`.

## Outcome

`engine::AsioHost::arm` (src/engine/host_asio.h:68) builds an `asio::steady_timer` on the loop's executor and calls
`async_wait` on the calling thread; `Armed`'s destructor sets `cancelled` and calls `timer.cancel()` on whichever thread
drops it. Both are the loop's thread only (host_asio.h:84), but IndexGates' Expiry (src/database/index_delete.cc:72,
armed from :175) arms the control loop's timer (pool.cc:965, manager.cc:548) from an HTTP reactor thread. TSan
reports the race in asio's wait_handler (job 270101-185534-84bc3c at Xapiand:2c992a64; master probe 270101-214529-8afc3c);
a race on asio's timer queue can corrupt it and crash the server. Separately, `engine::Counted` (host_asio.h:102-207,
debug builds) forwards posts but not `arm`/`cancel`, so any `task::sleep_for` on a request's task in a debug build
throws "task::sleep_until on a scheduler without timers" (deposed-turn-held round 3). After this quest a timer may be
armed and dropped from any thread: the host does the asio work on its loop (one mechanism in the host, not per
caller), and Counted forwards timers to the host it wraps.

## Acceptance criteria

- A1 A test arms and drops AsioHost timers from threads other than the loop's, concurrently with the loop firing and
  cancelling them (fires, early drops, drops racing the fire), under TSan: no report, each live timer fires once at or
  after its deadline, a dropped timer never fires after its drop returns (or the documented bound); fails without the
  fix (TSan report at the base).
- A2 The index-delete gate's Expiry test (or a new one) arms from a non-loop thread and passes under TSan; the
  existing tests/test_index_delete* pass.
- A3 A debug-build test sleeps with `task::sleep_for` on a request's task under Counted and it wakes; fails without
  the fix.
- A4 [artifact] a sweep in the journal: every `arm`/Timer creation and drop in src/ with its thread, each with a
  verdict; a how-it-works note in docs/mechanisms/ names the rule.
- A5 [ci] branch CI green.

## Contracts

engine::Host's timer API is unchanged for callers. pool.cc and manager.cc stay untouched (deposed-turn-held holds
pool.cc): the fix is in the host.

## Decisions

- Lead, 2027-01-01 (D247): release-breaking (a data race on the timer queue of the control loop; crash risk).

- Lead, 2027-01-02: branch CI at 4cba5e014 fails async_check: `async_allowlist.tsv:50: src/engine/host.h [wait] covers 3 hit(s), the row allows 2` (the drop that waits out a running fire, off-loop only). harness/async_allowlist.tsv joins the set when deposed-turn-held lands (it holds the file); the row goes to 3 naming that wait.

## May land early

Nothing.

## Tasks

One contributor (implementation; strong tier, high effort).
