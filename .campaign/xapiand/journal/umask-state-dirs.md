# umask-state-dirs: journal

State: working: reading the creation sites, writing the umask fix and tests/test_umask_http.py
Quest: .campaign/xapiand/quests/umask-state-dirs.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Fix: `::umask(::umask(0) | 022)` first in `main()` (src/main.cc), Xapiand:0bc550680. Test
  tests/test_umask_http.py (glob-registered as test_umask_http; `--only started,private,refused`).
  Note docs/mechanisms/state-directories.md.
- Probe 261230-134458-7b66da (test at Xapiand:e345cbce9, no fix) cancelled by the tool when the head
  moved; probe 261230-134955-39daec at the fix builds the slot and runs the whole test.

## Next

1. When the probe passes: mutant commits (fix reverted; A3: usedir chmods the data directory),
   then the evidence round.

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

- R1 What else the process creates, checked: `--pidfile` and `--logfile` open 0644, `--dump`'s output
  0600, `control.sock` is chmod-ed 0600 and the state directory 0700: the umask changes none of them.
  Only `XAPIAND_ENGINE_CENSUS`'s file (fopen, a development aid) loses group write under 002. No docs
  name a group-writable path, so nothing is under Blocked on.
- R2 The umask ORs 022 into the inherited one (077 stays 077) rather than setting 022: it only removes
  what the journal refuses.
- R3 A3 runs under umask 022, so the refusal it sees is the user's 0775 directory alone. Its
  fails-without mutant chmods the data directory in `usedir` (the per-site widening the contract
  forbids): both A3 lines must FAIL there.
- Tool: `campaign brief umask-state-dirs` hangs (no output, killed at 100 s by timeout, exit 124),
  from the worktree and the home; the journal's Evidence is written from `campaign job show`.
