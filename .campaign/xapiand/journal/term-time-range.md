# term-time-range: journal

State: ready for review
Quest: .campaign/xapiand/quests/term-time-range.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

<The current step, precisely enough for a fresh contributor to continue it.>

## Next

1. <step>

## Blocked on

<What, and who decides. "Nothing" when nothing.>

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261206-220901-098e9b (suite at 0f65009a2, passed) |
| A2 | 261207-002245-e3b26c (fails-without at 217582c0b, also 261206-220950-4d59ec at 0f65009a2: master's generate_terms.cc fails test_generate_terms.cc:392 CHECK(refused), 2 of 52 checks; the build itself succeeded) |
| A3 | CI run at 0f65009a2: success |

## Result

Datetime range ends are checked before the time_t cast in generate_terms: an end outside time_t's years
is refused instead of wrapping. The new test fails at master's generate_terms.cc (2 of 52 checks) and
passes with the fix (A1 suite). Lead-run fix branch from the 2026-12-06 sweep (origin/fix/term-time-range).

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
