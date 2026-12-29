# url-parser-no-host: journal

State: waiting on jobs 261216-140920-207d6a 261216-140929-70b43c 261216-140936-62ec10 261216-140947-7bf0a5
Quest: .campaign/xapiand/quests/url-parser-no-host.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Code done in url-parser worktree (/Users/kronuz/code/Kronuz/url-parser-wt/xapiand/url-parser-no-host): HST/INVALID_HST/off_hst/len_hst/get_hst and the '@' cases deleted; next() is a plain scan to '\0' or ',' (find_byte3<'\0', ',', ','> fast path); model, tests, fuzz, demo, docs, SVG, tools/mutants.py anchors (S3 now skips ',', S5 anchor) updated. test.cc now #undef NDEBUG (its asserts were dead in Release).
- Local ninja Release build + ctest: 9/9 passed (incl. next_model, perf_guard, mutants anchors). Committed url-parser:fcf2dc3, pushed quest branch.
- Jobs: A1 fails-without at base 657f7fe with the new test.cc (261216-140920-207d6a); A1 suite verify build-test (261216-140929-70b43c); A2 fuzz 60 s (261216-140936-62ec10); A3 grep (261216-140947-7bf0a5).

## Next

1. `campaign wait` the four jobs; paste `campaign brief` Evidence table; A4 is CI on the pushed branch.

## Blocked on

Nothing blocks the jobs. For landing: the quest's file set (url_parser.cc/.h, test/**, README.md, docs/**) omits files A3 forces me to change: AGENTS.md, ARCHITECTURE.md, examples/demo.cc, fuzz/fuzz_parse.cc, fuzz/url.dict, tools/mutants.py (their host/get_hst text or the scan anchor). Lead: extend the file set or rule on it.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | jobs 261216-140920-207d6a (fails at base), 261216-140929-70b43c (suite) |
| A2 | job 261216-140936-62ec10 (fuzz 60 s); next_model in the suite |
| A3 | job 261216-140947-7bf0a5; `git grep -niE 'hst|host'` leaves only a base64 font line in docs/url-parser.svg:7 |
| A4 | CI on url-parser:fcf2dc3 |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- test/test.cc gets `#undef NDEBUG`: its asserts compiled out in Release, so A1's by-value check could not fail there.
- next() simplified to a single scan (no state variable): with no host there is one state.
- tools/mutants.py S3/S5 anchors follow the scan's new text; S3 now removes ',' from the scan.
