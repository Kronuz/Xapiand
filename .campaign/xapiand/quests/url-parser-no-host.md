# url-parser-no-host: url-parser: the path parser's @host is deleted

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status url-parser-no-host`.

## Outcome

`PathParser` (github.com/Kronuz/url-parser) no longer has a host part: the `HST` and `INVALID_HST`
states, `off_hst`, `len_hst`, `get_hst()` and the `@` cases in `next()` and its byte scan are
deleted, with their tests, model rows and docs. A `@` in a path is an ordinary path byte. This is
R18 of Xapiand's v0.4.0 parity (`index@node`), removed under D196/D197 ("remove, not refuse"):
placement decides where an index lives. Xapiand is the only consumer and reads no host
(parity-rows A4 bumps the pin).

## Acceptance criteria

- A1 A path holding `@` parses as path bytes: `a@b/c` gives the same parts as any other byte in
  that position, checked by value in test/test.cc; a job tagged `--for A1` (the suite) passes, and
  the same test fails at the base (`--fails-without`).
- A2 The reference model (test/next_model.cc) and the fuzz target agree with the parser after the
  change: the suite job runs next_model; the fuzz target runs 60 s clean (`URL_PARSER_FUZZ=ON`,
  Homebrew clang), a job tagged `--for A2`.
- A3 No `hst`/`HST`/`@`-host mention is left in code, tests or docs: `git grep -niE 'hst|host'`
  over the repository shows only unrelated text, quoted in the journal.
- A4 [ci] The url-parser CI is green on every platform at the landed commit.

## Contracts

Provides: `PathParser` without `get_hst()` (a removed public method; the only caller, Xapiand,
calls none). Xapiand's parity-rows A4 consumes it by moving its pin.

## Decisions

- Lead (2026-12-16, from parity-rows A4): delete in the library rather than record R18 as removed
  by decision, because the parser still accepting `@` is the refusal-by-ignoring D197 rules out.

## May land early

None: one small change.
