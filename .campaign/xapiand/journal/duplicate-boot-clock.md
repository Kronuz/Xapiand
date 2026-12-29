# duplicate-boot-clock: journal

State: ready for review at 3f7761d5771b25471f061cdf815bf56445263cbf (lead 2026-12-25: master merged again; cluster_process_single's token DELETE 503 is a loaded-suite flake, hunt row; the suite reruns here)
Quest: .campaign/xapiand/quests/duplicate-boot-clock.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 (2026-12-23): option (b) in `DuplicateClock::ends` (src/cluster/membership_admission.cc): one
  condition, `election != 0 && election != window`, restarts a provisional (window 0) start at the
  first named answer and a named start at another election; the base's "adopt the election into the
  hello's start" branch is gone. test_retry rewritten (tests/cluster/test_membership.cc): unit steps
  (since moves to the named answer's time) plus `ask()`, a boot asking node 1 through its elections
  against real LivenessTables: two clean restarts across a re-election (the repro's sequence, and
  E7 named then E8) admitted at the window's end; three hot copies refused at exact times.
  docs/mechanisms/membership-admission.md (new). Local (quiet light, direct c++ build): 253 checks
  pass at the fix; at the base test_retry fails 6 (lines 419-422, 432 the repro sequence, 441);
  the mutant fails 8 (422, 423, 432, 436, 441, 443, 455 x2). The scratch repro prints "ok" at the fix.

## Next

1. Read the jobs under Evidence; on a failure, fix and queue the round again.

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
| A1 | 261223-195514-4b566e (cluster_membership_* at ac4007320, pending); fails without: 261223-195522-d008a7 (`mutant/duplicate-boot-clock/base` fba86fedf: the base clock under the new test_retry, pending) |
| A2 | 261223-195514-4b566e (pending); mutant 261223-195527-91aed0 (`mutant/duplicate-boot-clock/named-restart` 88231a666: `election != 0`, every named answer restarts; pending) |
| A3 | 261223-195536-6ba547 (~/.scratch/xapiand/duplicate-boot-clock/a3.sh 10 2: suite at -j4 beside process_three and cert_renewal_process_crash 10 runs each, 2 at a time, `--cpus 8`, pending); build-test 261223-195545-72f503 (`campaign verify`, pending) |
| A4 | [ci] CI on the pushed quest branch at ac4007320 |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- A provisional start still ends the boot at 2.5 s when no answer names an election. A hot copy whose
  every hello the leader refuses (the original heard) never gets a keepalive answer, so a clock
  that waited for a named one would keep it forever (leader_changes' copy path).
- An unnamed refusal after a named start keeps it (it cannot say which election refused it).
- docs/mechanisms/cluster-membership.md:284 (the `duplicate` row) is outside the file set; it stays
  true but does not mention the provisional start: the new note covers it. Lead: link it there if wanted.
- Mutants live on `mutant/duplicate-boot-clock/*` branches, one commit each over the quest head.

## Reviewer's questions

1. Can a duplicate escape refusal by riding re-elections (a leader flapping every 2 s)? It can
   postpone its exit, never be admitted. Every election change restarts the clock at the base too
   (`election != window`); (b) adds one restart per leader, at its first named answer, never more:
   after it the window is named and unnamed refusals keep it. While it retries the copy is unadmitted:
   each leader answers `duplicate` while its table heard the original within 2 s (or since its
   election), and it opens no group before admission. It exits 2.5 s into the first election that
   lasts 2.5 s. Test: `ask(e78early, true, ...)` refused at 4.0 s, 2.5 s after election 8's first answer.
2. Can a restart's admission overlap a live copy's keepalives? No: the clock decides only when the
   refused boot gives up. The leader offers only when `LivenessTable::duplicate` is false, i.e. its
   table holds the admitted boot silent for 2 s and 2 s since its election; a live original's
   keepalives reset that. A boot that retries longer gets more `duplicate` answers, not an offer. The
   overlap left is C1's (an original cut off from the leader 2 s while running), unchanged here:
   that original gets `duplicate` on its next keepalive and ends.
3. Residual (not this quest's): the same node re-elected while the boot meets only hello refusals
   (its connection redialed inside the new window) still ends a provisional clock inside that
   window; closing it is option (a)'s wire change. Documented in the note.
