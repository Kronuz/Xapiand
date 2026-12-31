# dump-cli-hang: xapiand --dump of an existing index exports and exits

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state (status,
branch, checks, reviews) is in `state.json`: `campaign status dump-cli-hang`.

## Outcome

`xapiand -D DATA --out F --dump INDEX` on a data directory holding INDEX writes INDEX's documents to F and exits 0
within seconds, and `--restore` of that file into an empty data directory gives back the same documents. Today the
dump of an existing index hangs past 90 s at master, under umask 022 and 000 alike, leaving F empty (umask-state-dirs
review N2, probe 261230-163835-47bdfc; first seen as the 120 s timeout in 261230-160906-d73f54). The suite dumps only
an absent index (tests/test_clean_close_exit.py:122), so nothing caught it. DUMP/RESTORE is the stated remedy for
stale and pre-D2 data directories (src/main.cc:672, :680), so a hang there blocks that path. The CLI path is
`dump_documents()` (src/main.cc:873) through `DatabaseHandler::dump_documents` under `engine::sync_wait`.

## Acceptance criteria

- A1 [artifact] The hang's cause named in the journal at file:line, from a stack sample of the hung process (`sample`
  on macOS, or a debugger backtrace of every thread) at master.
- A2 A live test, tests/test_dump_cli_http.py (or extending an existing CLI test): index N documents through HTTP,
  stop the server, `--dump` the index to a file, `--restore` it into a new empty data directory, start a server on
  it and compare every document by value; also the dump of an index with zero documents, and of an absent index
  (its current answer kept). Each CLI call bounded (30 s). Fails without the fix (FAIL lines at a mutant ref).
- A3 [artifact] The fix is the cause's, not a timeout: no new wait bound or retry hides the hang.
- A4 [ci] CI green at the landed commit.

## Contracts

The dump file format is unchanged.

## Decisions

The lead: if the cause lies outside src/main.cc (DatabaseHandler, the engine), the contributor writes the file under
Blocked on and the lead widens the file set.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high: diagnosis first).
