# strata-refound-build: journal

State: waiting on jobs 261202-065214-63185c 261202-065217-22393c 261202-065219-4cd190 261202-065221-37a45e 261202-065224-93146c 261202-065226-c4f283 261202-065228-c9f09a 261202-065231-de008a 261202-065234-e3df8c 261202-065236-ac8ebe 261202-065239-e9acf4 261202-065241-614e9f 261202-065248-bb635f (T2 round 1 at strata:c43ae091; Blocked on lead: the plain-mode found, group_footprint's leftover, A5's job length)
Quest: .campaign/xapiand/quests/strata-refound-build.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T2 (design step 3) round 1 at strata:c7bf2221, pushed:
- strata:d7e4e353 Left, `refound_pending`, `refound_finish`; the marker's codec in refound_marker.hh.
- strata:f59bd586 the three device flushes (D3) and the open's rules 1-3 in group.hh.
- strata:cb7bc445 tests: C1 sweep (ctest `group_refound_crash_full`/`_plain`), chained ids,
  open-rules, old-open (its abort fixed, Findings); the seven C1 mutants.
- strata:cff9d804 docs/mechanisms/refound.md (A6).
- strata:fed2e8f9 the sweep made non-vacuous (Findings); plain mutants on a passing case.
- strata:c7bf2221 bench/refound/refound_cost.cc (C6).
- strata:c43ae091 reopen_damaged fixed after the pin move (msg from the lead; Findings).
Commits 1 and 2 each built `group_refound_test` in a scratch worktree (commit 2's build was cut
short when I removed that worktree; its headers equal HEAD's, which builds whole).

Local (quiet light, strata:c7bf2221 tree): the seven C1 mutants each killed (exit 1); `group_refound_test` 45 cases ok; `crash full` 16
configurations ok; `crash plain` 15 of 16 ok, `plain two power distinct` fails at journal cuts
53-74 (Blocked on); bench smoke, 8 groups, ok.

## Next

1. Local C1 mutants (seven), then queue the round's evidence once (A1 sweep and mutants, A4
   cases and mutants, A5 at exclusive) and `campaign verify strata-refound-build`.
2. A2 (C2 (a), (b), mutant `identity-kept`) and A3 (C3 digests, learners, lifetime points,
   mutants `found-empty`, `marker-on-released`): tests not built; the next round.
3. A5's ext4 half is owed (the Linux VM; never Detent's VMs).
4. Job 261202-045707-176f47 (build and ctest at strata:2163bb2f): record its result.

## Findings

- The old-open abort (process 66237, 3 h 17 min): a use after free in the test, not a throw in
  strata's shutdown. `old_open` handed the live target group to `open_refused`, which destroyed
  it (`x.p->g.reset()`) with its `drain()` still queued on the chore scheduler; `~group`'s
  contract (group.hh:230) allows destruction only after `close()`, a failed `open()`, or fenced
  and drained. The queued drain then ran on freed memory, `std::mutex::lock` on a null mutex
  threw, and `task::spawn`'s handler called `std::terminate` (lldb, breaking on every throw:
  `group::drain` at group.hh:875 with `__m=0x0`). At strata:2163bb2f's tree it aborts in the
  distinct-ids case under `world::step`; the earlier trace caught it under `world::shut`. Fix
  (strata:cb7bc445): the case closes the target before the old configuration's open replaces it.
  Without the fix `group_refound_test old-open` exits 134 (abort); with it, 4 cases pass, rule
  refusals named ("holds no group under strata's durable head", "fixed configuration mismatch").
- The C1 sweep as first written was vacuous: its uncut run's re-found was always refused (the
  write in flight lands past the close's checkpoint, D2's released case), so the cuts covered 2
  journal writes and 0 index writes, never the marker, Left, the found or the unlink. Fixed: on
  that refusal the run reopens the old group, settles it and re-founds again inside the cut
  window (as the host does); the uncut run must now serve the target, and the sweep checks the
  index is written. Per configuration: 75 journal and 20 index writes, 97 cuts (two disks); 95
  index writes, 96 cuts (one disk).
- A plain-mode power cut also lost the history before the re-found (the index's commit at 5 from
  `prepared`, or the old group itself at cut 0): the ordinary checkpoint's plain-mode hazard,
  pre-existing and outside the re-found. The sweep settles both devices before its cut window.
- Build-test 261202-045707-176f47 at strata:2163bb2f: 2 of 149 failed, both from the pin move.
  (1) reopen_damaged aborted, "faultfs: name must be a single component": not a path. journal
  dbd0dc4's turn log writes 512-byte sectors of 504 data bytes and an 8-byte trailer
  (turn_log_format.h:111), so the test's 600-byte commands are no longer contiguous (longest runs
  504/382/360 B); `find` returned no segment and `flip` passed "" to faultlab, which 0d1d33d
  rightly refuses (types.h:241). Fixed at strata:c43ae091 (first and last 64-byte pieces, both in
  the damaged block); locally the test passes, 0 failures. (2) group_footprint, "a destroyed
  group leaves nothing of ours: 359.875 B": live blocks by size and their stacks
  (GROUP_FOOTPRINT_TRACE) name the owners. Journal's TurnLog: two 6144 B vectors (`TurnLog::Copy`
  and `TurnLog::Note`, grown in `TurnLog::stage` from `TurnDriver::start`) and an 8192 B vector of
  `TurnLog::Live` map node handles (`TurnLog::Nodes::give`, from `TurnLog::note` in `completed`):
  host-wide pools sized to the peak live groups (64 rows + 64 groups) and kept after the groups
  are gone. Also two 1576 B rehashes: strata's loop member table (group::open) and consensus's
  Driver group table (Driver::open), growth at the peak count past the test's 16 B gone_slack.
  Net 23,032 B over 64 groups. Not ours, so no strata fix: Blocked on.
- journal:dbd0dc4 / completion:9ca83cc made `PosixIOOptions::flush_mode` required and moved
  the options before the mode (`PosixIO(dir, options, mode)`): the pin commit alone did not
  build (probe 261202-032529-3a4548, footprint_test.cc:199). The benches and tests that build
  a PosixIO migrate with the pins, in `FlushMode::full` (the old default synced files in full).

## Blocked on

Lead: the found under a plain-mode power cut (C1, the consumed `consensus:create-from-capture`
contract). `group_refound_test crash plain two power distinct` fails at journal cuts 53-74 of 75
(both ack levels; equal ids, one disk, kill and full mode all pass): a power cut while the
target's `create_from_capture` runs leaves the target id `lost` in the host's table (cuts 53-55;
the open then falls to D4, "the journal holds no group under strata's durable head P_H = 7") or
a journal store that fences on recover ("storage fenced outside worker", cuts 56-74), with the
marker durable and the old group left. The contract says a cut found leaves the host without the
group or with it whole; under plain mode's barriers it does neither. Options:
(a) Detent's lane makes `create_from_capture` all-or-nothing under plain-mode power cuts (its C5
    asks only for cuts at each write; add a plain power cut row); strata unchanged.
(b) strata's rule 3 drops a remnant under the marker (the target `lost` or refused at recover
    while the marker names it: `Driver::leave` of the target, then found again); a design change
    to rule 3 and the Lifecycle's Left row.
Recommend (a): the found's atomicity is the journal's promise, and (b) would hide a torn store
the journal should not produce. Until then `group_refound_crash_plain` fails on main's contract,
and the plain mutants run against `crash plain two power equal`, which passes.

Lead: group_footprint's leftover (Findings) is journal's TurnLog pools and two hash tables'
capacity, kept past the groups. Options: (a) Detent's journal releases or bounds the TurnLog
node pool and stage vectors as groups leave (the bound stays zero); (b) the test warms the host
first with 2x COUNT rows opened, closed and destroyed, as it warms the schedulers, so the windows
compare like with like. Recommend (a) for the 8192 B node pool (it grows with live groups, a
many-indexes cost), (b) for the two rehashes. No change made; the build-test fails on it until
then.

Lead: A5's jobs. `campaign job submit --level exclusive` caps a job at 10 minutes, and `--long`
defers it and proves no criterion before landing. 1,000 groups per arm (an 8-group smoke on the
loaded host: 720 ms per group re-found plus 400 ms open, serial, full mode) may exceed 10
minutes. Options: (a) `--long` and accept A5 after landing; (b) run it myself under `quiet
exclusive` (30 minutes) and record the numbers; (c) 10-minute rows of fewer groups. Recommend (b),
as the assignment said; not started this session (budget). ext4 is still owed.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | sweep 261202-065214-63185c (full), 261202-065217-22393c (plain, passing configurations); mutants 261202-065219-4cd190 close-unbarriered, 261202-065221-37a45e close-flush-early, 261202-065224-93146c unlink-unbarriered, 261202-065226-c4f283 marker-unsynced, 261202-065228-c9f09a marker-after-delete, 261202-065231-de008a unlink-before-found, 261202-065234-e3df8c id-only; partial: plain two power distinct Blocked on |
| A2 | not built (C2 (a), (b), identity-kept) |
| A3 | not built (C3, found-empty, marker-on-released) |
| A4 | 261202-065236-ac8ebe (cases incl. open-rules 2 and 3); mutants 261202-065239-e9acf4 voters-unchecked, 261202-065241-614e9f target-unchecked |
| A5 | not run (Blocked on: job length); bench strata:c7bf2221 |
| A6 | docs/mechanisms/refound.md (strata:cff9d804, strata:c7bf2221) |

Build-test at strata:c43ae091: 261202-065248-bb635f (expected to fail group_refound_crash_plain
and group_footprint, both Blocked on).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R's identity check refuses a target whose configuration identity or journal identity equals
  the old group's; an equal cluster identity alone is not refused (the configuration identity
  binds the group in hello and Recovery).
- A lone voter: the Driver's membership is one Voter whose incarnation is the configuration's
  `local`, or, with no membership change made, the fixed voters are exactly `{local}`. The
  target: voters exactly `{local}`, and a founding membership, if any, one Voter at `local`.
- D4's held check counts the host's status (not `none`) and the loop's table.
- "Holds a stage" is a complete stage (`staged()`), the one the open's binding reads.
- A marker naming the same target does not refuse (the design refuses only another target).
- The marker is written on the loop after the close (blocking IO there, once per re-found), to
  the directory `refound` takes before the close: the close's teardown lets go of `files().io()`.
- The marker's magic and version are "STRF" and a 4-byte version; `encode(refound_marker)`
  beside the bundle's and pin's `encode`, `decode_marker` as the pin's `decode_pin`.
- C4's open-rule refusals (rule 2's identities, rule 3's H off the bundle) are T2's: they test
  the open's rules, which T2 builds.

- The old-open abort is fixed in the test, not in `~group`: the case broke `~group`'s documented
  contract (group.hh:230); the target now closes before the old configuration's open replaces it.
- C1's write in flight makes the first re-found refused by design (D2); the sweep then re-founds
  again inside the cut window, so the completing re-found runs with no write in flight. The
  in-flight write's ack levels are covered on the refused path and its reopen.
- The sweep settles both devices before its cut window: plain mode's loss of history written
  before the re-found is the ordinary checkpoint's, not a re-found crash point.
- The plain mutants (`close-unbarriered`, `close-flush-early`, `unlink-unbarriered`,
  `marker-unsynced`) run `crash plain two power equal` until the found's plain power cut is ruled
  (Blocked on): a case that fails without a mutant proves nothing with one.
- C6's bench (`bench/refound/refound_cost.cc`) has two arms: `serial` (one group's phase at a
  time) and `batched` (each phase for all groups at once, the turns and flushes shared); it
  counts file syncs and device flushes (F_FULLFSYNC) apart.
<Decisions inside the quest's scope, so the reviewer can check them.>

## Jobs that never started (tool)

- Model job (`python3 -I docs/design/refound/refound_model.py` at strata:fe19630e): 261202-000300-88a2a5,
  261202-001420-6428e6 (--fresh, runner lost), 261202-002126-6820fa (after the slot fix: the
  slot's gitfile still points at a pruned worktree, `.../strata/.git/worktrees/xapiand-strata-refound-build`).
  261202-002402-82b347 (after the second slot reset) passed. Locally under quiet light the model prints "all cases pass, every
  mutant dies" (iteration only, not evidence).
