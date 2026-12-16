# strata-close-join-now: journal

State: ready for review
Quest: .campaign/xapiand/quests/strata-close-join-now.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-15 Design (before code), group.hh only:
  - Joined close (A1). One helper, `close_row(mode)`, on the loop, is the only caller of
    `Driver::close` for a group (close() and a failed open's teardown). It passes `now` if the
    caller's mode is now or any close(now) asked (`close_now_`, an atomic set before the close
    takes the checkpoint serializer), and marks the row's close in flight (`row_closing_`,
    `row_mode_`, loop-only). A close(now) sets `close_now_`, then hops to the loop: if a row close
    is in flight in the deferred mode it joins it with its own `Driver::close(id, now)`, which
    consensus upgrades while the Store has not closed (consensus:ba2ab65, its join rule); then it
    waits for the serializer as before and returns at the teardown. So: a now request before the
    first close's mode read upgrades by the flag; one while that close's Driver call is pending
    joins consensus; one after the Store closed keeps the deferred record (consensus's own window,
    lazy-noop.md "Close modes": the host commits staged records only all at once). The join's
    error is the second close's answer, after the teardown.
  - Busy at once (A4). A checkpoint never waits on a flight once closing_ is set: close() sets
    closing_ then wakes the publication waiter; release_awaiter is done when closing_; the retry
    loop rethrows Busy instead of waiting. close() treats Busy from its checkpoints as the end of
    them: no closed record, the row closes uncovered (the Store releases, records stay in the
    log), and the reopen replays. Sites of the class "a closing group waits on a peer": (a) the
    close's own checkpoint refused Busy, (b) a host or pinning checkpoint already waiting in
    release_since when the close begins (it holds the serializer); (c) a learner's stage fetching
    from its source, which the teardown waits for (bounded by the fetch deadline): reported to
    the lead, not changed here (install mechanism, outside the file set's scope).
- 2026-12-15 Built as designed (one change from the note: the retry loop keeps its shape and adds
  `closing_` to the rethrow condition; release_awaiter is done once closing_). Tests in
  group_close_mode_test.cc: `joined` (two rows: the first close's capture held by close_app's
  hold_encode; the second started from `group::close_row_hook`, a static test hook, so the test
  compiles at the pre-fix header and skips that row there) and `busy` (world.hh: 3 voters + a
  learner whose pin fetch is never answered, 3 writes past the flight's bundle, close(now) on the
  leader; variants: own checkpoint, a host checkpoint already waiting; seeds 1, 2; a 60 s wall
  watchdog for a spinning loop). `modes` also runs both (CMakeLists is outside the file set).
  Local: fixed passes (close returns after 1 ms virtual); pre-fix header fails both (joined row 1:
  staged, then open after kill -9; busy: still waiting after 1000 ms virtual, all four). Mutants,
  local: flag, join (joined) and done, wake, catch (busy) FAIL; rethrow spins the loop forever
  (73,289 Busy retries in seconds), which the watchdog now turns into a FAIL line.

## Next

1. Implement close_row/join and the Busy rule in group.hh; tests `joined` and `busy` in
   group_close_mode_test.cc (world.hh for the learner flight); group-close.md.

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

1. A close whose checkpoint is refused Busy returns normally (not with the Busy): the row closes
   uncovered, the Store releases the group (no record, its log kept), and the reopen replays. Any
   Busy reason, not only a flight's: the Store writes a record only when the checkpoint covers
   the log, so going on is safe whatever refused it.
2. A host checkpoint() racing a close now answers Busy at once instead of waiting for the flight
   (it holds the serializer the close needs). Its only other answer was a later publication or
   `closed`; the host retries checkpoints anyway.
3. The joined close also covers a failed open's teardown: one `close_row`, the only caller of
   Driver::close in group.hh. A close(now) racing a failed open is not tested (pre-existing call
   order, not in the quest's contract).
4. The window after the Store closed deferred stays (consensus's own, lazy-noop.md "Close
   modes"): journal has no per-group commit of a staged close, and commit_closes() commits every
   loop's staged records with no loop running. Documented in group-close.md, Joined closes.
5. The join's own Driver::close error is the second close's answer, after the first tore down
   (it used to return at once with no error).
6. The test hook is a static member of group<App> (under STRATA_GROUP_TEST_HOOKS), unlike the
   namespace hooks, so the test detects it with a requires-expression and compiles at the
   pre-fix header for the --fails-without job.
7. `joined` and `busy` run under the `modes` ctest case: CMakeLists.txt is outside the file set.
   The lead may register them as their own cases.
