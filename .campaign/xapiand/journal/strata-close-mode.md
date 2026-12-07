# strata-close-mode: journal

State: waiting on jobs 261207-013049-0894a8 (A3 suite) and CI at strata:faa121c9
Quest: .campaign/xapiand/quests/strata-close-mode.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 code done at strata:faa121c9 (pins 06a61d67, plumbing 04e9d330, test + doc faa121c9; merged the
pin prefix a851295b and its Linux fix 86a6fd0a per the lead's message). Submitting A1/A2 test, the
A1 mutant and A3 verify.

## Next

1. Wait on the round's jobs; fold any failure.
2. Merge strata main once the pin prefix lands (strata-refound-build-pins).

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
| A1 | 261207-013043-b7b976; fails without: 261207-013046-aa84d4 |
| A2 | 261207-013043-b7b976 |
| A3 | <261207-013049-0894a8 running> |
| A4 | <CI at faa121c9f48f: running> |
| A5 | `docs/mechanisms/group-close.md` (strata:faa121c9) |

Local iteration (not evidence): group_close_mode_test passed 3 of 3 runs at the round's code; the
mode-dropped mutant failed 10 checks locally before its job.

## Result

strata:04e9d330: `group::close(Close mode = now)`, `close_blocking(mode)`, `open(teardown)`,
`open_blocking(teardown)`, `witness::open(teardown)`, `witness::close(mode)` pass the mode to
`Driver::close(id, mode)`; strata:06a61d67 pins consensus ba2ab65 and task 477a7d3 (journal dbd0dc4,
completion 9ca83cc, faultlab 0d1d33d come from the pin prefix). Measured by group_close_mode_test on
faultfs (macOS): a clean group's (created, or checkpointed) deferred close writes and syncs nothing
(0/0 host, 0/0 directory); made now it costs the table record, 2 host syncs and 6 mutations; a dirty
close checkpoints the same in both modes (8 directory syncs) and adds 2 host syncs only when made
now (11 vs 9). One commit_closes() for 6 staged records: 7 host syncs, where 6 closes made now sync
12. A created, never-written group closes over its founding record (RFTHARD2 in the table record,
log forgotten); a reopen in-process resumes term T, a new process elects T+1 with the founding
membership, another configuration or cluster is refused ("stored fixed configuration does not
match"); the same after a kill -9 after the close in both modes. A failed open's teardown reaches
the Store only when strata's recovery fails after consensus recovered the group (tested with a
state that does not decode); a refused witness open writes no record in either mode.
Docs: strata docs/mechanisms/group-close.md.

## Rulings I made

- R1 The branch merges the re-found's pin prefix (strata:a851295b, not yet on main) instead of pinning
  journal/completion again: consensus ba2ab65 needs completion 9ca83cc, which needs the prefix's PosixIO
  and flush_device changes outside this file set. Merging main once the prefix lands is then a no-op.
  Until then `main..HEAD` shows the prefix's files too.
- R2 A failed open's teardown takes the mode as `open(Close teardown = now)` and
  `open_blocking(teardown)` (and the witness's open): the quest names the teardown as a close path
  whose mode is the caller's, and open is that caller. Defaults keep today's behavior.
- R3 The test checks exact zeros and relations (deferred clean = 0; now - deferred = one table
  record; dirty directory syncs equal in both modes; commit_closes <= records + 1 syncs), not the
  macOS sync counts themselves, which depend on the platform's flush calls; the doc gives the
  macOS numbers.
- R4 The witness's mode test hosts a lone-voter consensus group in strata's `witness` class: the
  path under test is the class's plumbing, whatever its role (a witness founding override would be
  released, never reaching the Store).
- Note: `campaign status` warned that detent:consensus-seeds-rate-flake-2 changes contract
  consensus:close-mode; its brief was not readable from here. The lead should check it before landing.
