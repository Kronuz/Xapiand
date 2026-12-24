# log-full-turn: A write that fills a shard's log checkpoints without holding the shard's turn past the checkpoint

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status log-full-turn`.

## Outcome

A write that fills its shard's log (a 64 MiB streamed upload, or any burst past the log's bound)
checkpoints and goes on: the shard's turn is held for the checkpoint and released, and no wait
under the turn can depend on work that itself needs the turn. Found by cert-ca-replace (F4 cause
2, journal and .scratch/xapiand/cert-ca-replace/f4c2/): with no CA rotation, a 64 MiB stream into
one shard ends 504 `timed_out` after 72 s and the next write 503 "its turn did not come in
time". The chain: the upload's chunk proposals hit `LogFull`, propose_entry checkpoints in turn
(src/database/shard_group.cc:1042), `group.checkpoint()` returns in 70 ms (:876), then
`read_applied(on_checkpoint)` (:881) never returns, so the turn (src/database/shard.cc:908) is
never released; StreamedBody pauses at 4 MiB and the sender's credit freezes.

## Acceptance criteria

- A1 The wait is attributed before any change: a test at the base fills one shard's log with a
  streamed write and stalls there, with the journal naming what `read_applied` waits for and why
  it cannot come while the turn is held (file:line, log lines); `--fails-without` at the base.
- A2 The same test passes at the fix: the whole stream lands, every acknowledged chunk reads back,
  the shard's next write is served in its turn, and the checkpoint is published; a mutant
  restoring the wait under the turn fails it.
- A3 The class is swept: every `co_await` under a shard's turn in src/database/shard_group.cc
  and shard.cc is listed in docs/mechanisms/shard-checkpoint.md with why it cannot need the turn
  (a table), and any second instance found gets the same fix and a test.
- A4 The full suite (build-test, ASSERTS=ON) and TSan on the touched tests pass at the landed code.

## Contracts

None changed: checkpoint and turn semantics stay as documented. cert-ca-replace's rotate-stall
(its stream gate) waits on this landing and is rerun after it.

## Decisions

- Lead, 2026-12-24: a Xapiand database fix, not a cert-ca-replace change; consensus-drain-feed's
  premise is refuted (its five stream cases land as regression coverage, the rest is dropped).
- If A1 shows the wait is in prospect or consensus (`read_applied`'s own contract), the journal
  names it and the contributor stops for the lead before fixing.

## May land early

The A1 test, behind no switch: tests only.

## Tasks

None: one contributor.
