# install-activation-reads: journal

State: evidence round at bc08e088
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

1. Submit the round's jobs (A2 reads + fails-without, A3 crash/plain + existing install ctest + fails-without, A4 TSan); push for A5.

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
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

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
