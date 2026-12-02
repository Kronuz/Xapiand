# docs-platform-drift: journal

State: ready for review
Quest: .campaign/xapiand/quests/docs-platform-drift.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Done: design doc `Commit cost` bullet (docs/design/xapiand-on-strata.md:353) rewritten with per-platform sync behavior.

## Next

1. Lead reads the diff (A2).

## Blocked on

The barrier warning text is wrong, and it is Xapiand's, not completion's: `src/engine/strata/io_options.h:34` says "commits stay durable, but their order after a crash is not"; plain mode never flushes the device on macOS, so a power loss can lose acknowledged commits (the audit's asymmetry 6; `options.md:276-280` says it right). Outside this quest's file set. Lead decides (audit item 8, Phase 8 `barrier-warning`). The warning is macOS-only (completion `posix.h:64-69`), so no platform wording is wrong there.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | docs/design/xapiand-on-strata.md:353-357. Cites: mode choice `src/engine/strata/io_options.h:41-42` (plain default, full under `--full-flush-ordering`, opts.cc:152); mode to call, `~/code/Kronuz/completion/include/completion/posix_sync.h:72-92` (macOS full `F_FULLFSYNC` at every site; macOS plain `fsync`, `F_BARRIERFSYNC` at `order`; Linux `fsync`, `fdatasync` for `data`, either mode; other `fsync`); barrier never flushes the device and warns only on macOS, `completion/include/completion/posix.h:64-69,260-264`; `DB_NO_SYNC` at shard.cc:79 is unchanged from the old text (not re-verified; the line has no match for it at this commit, lead to check). |
| A2 | lead reads the diff |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- docs/status/xapiand-on-strata.md has no copy of the passage (its lines 32 and 53 already say non-Apple keeps the barrier and only macOS on external drives is affected; accurate against posix.h:64-69). Unchanged.
- docs/mechanisms/reader-views.md has no sync statement: the audit's :72 is now the "Readers per index" limit; grep for fsync, flush, macOS, durab finds none. Unchanged. The only other doc with the claim, mechanisms/journal-durability.md:91, is already per-platform-accurate for macOS and outside the file set.
