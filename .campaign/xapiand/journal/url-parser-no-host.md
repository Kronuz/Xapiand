# url-parser-no-host: journal

State: ready for review
Quest: .campaign/xapiand/quests/url-parser-no-host.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Code done in url-parser worktree (/Users/kronuz/code/Kronuz/url-parser-wt/xapiand/url-parser-no-host): HST/INVALID_HST/off_hst/len_hst/get_hst and the '@' cases deleted; next() is a plain scan to '\0' or ',' (find_byte3<'\0', ',', ','> fast path); model, tests, fuzz, demo, docs, SVG, tools/mutants.py anchors (S3 now skips ',', S5 anchor) updated. test.cc now #undef NDEBUG (its asserts were dead in Release).
- Local ninja Release build + ctest running under quiet light.

## Next

1. Commit; push branch; submit A1/A2 jobs (see brief).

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

- test/test.cc gets `#undef NDEBUG`: its asserts compiled out in Release, so A1's by-value check could not fail there.
- next() simplified to a single scan (no state variable): with no host there is one state.
- tools/mutants.py S3/S5 anchors follow the scan's new text; S3 now removes ',' from the scan.
