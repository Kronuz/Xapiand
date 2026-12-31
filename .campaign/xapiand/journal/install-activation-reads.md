# install-activation-reads: journal

State: waiting on jobs (evidence round at bc08e088; A1-A4 passed) CI run 52903992092 (A5)
Quest: .campaign/xapiand/quests/install-activation-reads.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1 note strata:cdf040c1 docs/mechanisms/install-activation.md: volumes first (chosen), unreadable-for-the-activation
  and a two-step strata install rejected; crash cases per step.
- Fix strata:d670303c: activate() renames ia.* over app.* before ix.install; no barrier of its own (strata's commit is an
  ordering point over the directory's entries so far). Test test/group/install_activation_test.cc (reads, crash, plain),
  mutants test/group/install_activation_mutants.py (index-first kills reads: 813 FAILs locally; index-first-crash kills
  crash: 832). Local: all three cases pass; group_install*/group_repair* ctest 10/10 pass; every existing mutant text in
  install/repair/refound/mutants.py still applies once.

## Next

1. CI run 52903992092 at bc08e088 green: State ready for review (correctness review next, the lead's).
2. main moved 4 files disjoint from this quest (sim gate docs, sim_test.cc, sim/CMakeLists.txt); not merged, so the
   running CI is not cancelled; the lead merges at landing or asks me to.

## Blocked on

Lead (not blocking the round): the file set lacks paths this change touches or makes stale.
1. CMakeLists.txt: two lines register group_install_activation_test (edited; a new test binary needs them).
2. docs/mechanisms/group-install.md "Activation and recovery" steps 1-2 and group-close.md's install-path table rows
   (install.hh:665-688 order) now describe the old order; not edited. Recommendation: extend the file set to both
   docs and I swap the steps, or the lead does it at landing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | docs/mechanisms/install-activation.md (strata:cdf040c1, updated at strata:d670303c) |
| A2 | 261230-224800-c7c251 (reads: 24 steps, 14 old, 10 new, no FAIL); fails without: 261231-001919-9825dd (index-first: 813 FAIL lines) |
| A3 | 261231-001855-738879 (crash: 150 cuts over 29 ops), 261231-001905-1286ec (plain: 248 cuts), 261231-001911-b36e75 (group_install*/group_repair* 10/10 at the new order); fails without: 261231-001926-0e076c (index-first-crash: 832 FAIL lines) |
| A4 | 261230-224848-445a05 (TSan, fresh checkout: 37/37 ^group_ tests, footprint skipped by design) |
| A5 | CI run 52903992092 at bc08e088 (running) |

Examined, not evidence: 261230-224810-cc42ac, 261230-224817-d16d63, 261230-224824-6451db (exit 125: refused to run, the
slot's build dir built 4 targets only, not whole); 261230-224832-13ad98, 261230-224837-a65b99 (skipped behind them);
261230-234426-39b1d9 (cancelled: its build dir would be stale after the first mutant's edit; replaced by
261230-234450-4c5e6c, which rebuilds whole first). 261230-234350-0f17e1 timed out: a whole strata build passes the
30-minute --build cap (98/323 steps); its four dependents skipped. Each job now carries its own targeted --build, chained.

## Result

strata activate() now renames the staged set files over the replica's own before ix.install publishes the image's
view, so a reader sees the old view over volumes that extend its bytes, then the new view over the pin's: never an
entry past its volume (A2 reads: 0 FAIL at the fix, 813 at the old order). Every cut of the activation leaves the index
on the device naming held bytes and a repeat finding the whole stage or strata at G (A3). No format or wire change.
How it works: strata docs/mechanisms/install-activation.md. Open: group-install.md and group-close.md still describe the
old step order (outside the file set, Blocked on).

## Rulings I made

- R1 No barrier after the renames: strata's install commits through IO::order_files_and_directory, which stages the
  directory's entries so far (the renames) ahead of its manifest; an explicit point survived its mutant (plain case
  passed without it), so it was an unkillable guard and went.
- R2 group.hh unchanged: readable() needs no change once the order holds.
- R3 Names the bundle omits (adopt's files_.recover) are left to the retire contract the live path already relies on:
  neither blob_app nor Xapiand retires a file an index entry names (stagings, aborted uploads only). In the note.
- R4 The new test carries its own compact replica harness (install_test.cc is outside the file set) plus hooked_io.
- R5 A4 scope: TSan of every ctest ^group_ test except the refound cut matrices (heavy single-process crash models;
  CI's TSan shards cover them under A5).
