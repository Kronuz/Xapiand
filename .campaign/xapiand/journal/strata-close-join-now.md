# strata-close-join-now: journal

State: working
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

<Decisions inside the quest's scope, so the reviewer can check them.>
