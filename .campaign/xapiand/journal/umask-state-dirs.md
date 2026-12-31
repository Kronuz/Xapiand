# umask-state-dirs: journal

State: ready for review at a0e5a9100 (6abec1 passed; fails-without 000c46 and 85cd4e failed as required; CI running)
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
  moved; probe 261230-134955-39daec at the fix timed out in its first build (309/311 at 30 min);
  261230-145927-7c4adb finished the build: 3 FAIL lines (PUT answers 204, not 200/201; a 0775 data
  directory was not refused). Local runs against the slot's build (quiet light) after the fixes: 0
  failures. Probe ~/.scratch/xapiand/umask-state-dirs/which_refused.py (0775 user-made dirs, umask
  022): data, .xapiand and .xapiand/groups start; only .xapiand/root is refused (exit 78).
- Mutants (refs/mutants/umask-state-dirs/*): a1-a2 Xapiand:d882137e0 (the umask lines removed from
  main.cc); a3 Xapiand:8a3f59d35 (the root's two PosixIOOptions get allow_shared_directory).

## Next

1. When the round's jobs pass: State "ready for review".

## Blocked on

The lead, on A3's wording (the test proceeds on option 1; nothing else waits):
A3 says "a data directory the user made group-writable before the first start is still refused".
It never was, at master or here: the journal checks only `.xapiand/root` and its `records` with the
library's defaults (the groups' journal and the identity pass `allow_shared_directory`), so a 0775
data directory starts. Options: 1. read A3 as "a journal directory the user made group-writable
(`.xapiand/root` 0775, in a 0775 data directory) is still refused with the library's message, exit
78, modes kept" (what the test checks); 2. widen the check to the data directory (a contract
change, not this quest). Recommend 1.
Also for the lead: a data directory left by a build that exited 78 under umask 002 keeps its 0775
`.xapiand/root` and is still refused after this fix (nothing chmods it, per the contract); the
user removes it or makes it private. The note says so.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261230-152521-6abec1 (test_umask_http at a0e5a9100); fails-without 261230-152530-000c46 (mutant Xapiand:d882137e0: 8 FAIL lines) |
| A2 | 261230-152521-6abec1; fails-without 261230-152530-000c46 |
| A3 | 261230-152521-6abec1; fails-without 261230-152539-85cd4e (mutant Xapiand:8a3f59d35: 2 FAIL lines) |
| A4 | CI on the pushed quest branch |

Examined, not evidence: probes 261230-134458-7b66da (cancelled: head moved), 261230-134955-39daec
(timeout in the first build), 261230-145927-7c4adb (3 FAIL lines the test then fixed: see Doing).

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
- R3 A3 runs under umask 022, so the only shared-writable directory is the user's. Its mutant
  widens the refusal (allow_shared_directory on the root, the option the lead's decision rules out).
- Tool: `campaign brief umask-state-dirs` hangs (no output, killed at 100 s by timeout, exit 124),
  from the worktree and the home; the journal's Evidence is written from `campaign job show`.
