# strata-refound-build: journal

State: waiting: the footprint fix round starts after the 2026-12-07 quota reset (lead rulings Xapiand:02bda324f and c6fd29806, msg-1 and msg-2; pins tip strata:cae2f8cf unpushed); A1's plain power rows and mutants wait on Detent. Jobs pending: A2/A3 probe 261202-102025-de48ad (passed); A5 261202-071947-07a404 (passed) 261202-071953-06310f 261202-072859-ca173f 261202-072905-d96711 261202-072910-dbf9b9 261202-072916-c8b3bf 261202-072922-ee3e71
Quest: .campaign/xapiand/quests/strata-refound-build.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Pin prefix

Branch quest/xapiand/strata-refound-build-pins from main strata:f833f5ef: strata:7b702687 the four
pins, strata:a1501e98 the PosixIO migration, strata:dada5300 reopen_damaged, strata:daa10de8 the
first warm-up, strata:dd7421c2 the group warm-up and view-table sweep (not pushed, not merged into
the quest branch yet). Not landable: group_footprint still fails at the tip.
- At strata:daa10de8 (probe 261202-071834-c35b27): ours 480 B, closed row -225 B. Cause 1, found
  and fixed in strata:dd7421c2: journal's view table (Host::group_io) keeps dead ranges (56 B
  multimap node, 112 B make_shared Range) until it doubles since its last sweep (sweep floor 64);
  the warm-up's 128 dead ranges were swept by the bare rows' opens, inside the rows' window, so the
  rows read -225 B and "ours" +480. Fix: warm a power of two at or past the peak (threshold equals
  the warm count), then a sentinel row whose open sweeps them all; 56 and 112 B now balance and the
  closed row reads +111 B.
- Left (local runs, 64 groups): ours 152 B, closed and destroyed +263 B. Owner (TRACE=72): 71
  TurnLog map nodes (72 B, `TurnLog::Nodes<map<seq, Live>>::put`, never-shrunk `spare`) in the
  groups' window against -64 in the rows'; warming with 128 groups instead of rows changes
  nothing (same 856 B retained per warmed group). A 2x warm of rows (256) cut it to 62 B, left
  by one 4096 B deque block of `TurnLog::reclaim` (reclaimed segment files) in the groups' window.
  Both are journal's turn-log capacity, not strata's; the warm-up does not yet reach their peak,
  and the -64 in the rows' window says some of those nodes are freed, so `spare` is not the only
  owner. Next: count TurnLog live records per phase (or ask Detent how Nodes and reclaim are
  bounded) before choosing the warm-up; the zero bound stays.
The obsolete build-test at strata:daa10de8 (261202-071828-6d434c) was cancelled.
- The lead's ruling (warm-up cycles until one adds no bytes, at most 8) at strata:cae2f8cf on the
  pins branch (not merged, not pushed, no build-test: it fails locally). COUNT fresh-id groups per
  cycle never settle (8 cycles: 54032, then about 1,000 B per cycle of 64 closed ids). Reopening
  the same groups, as many as the run's peak (64 rows + 64 groups), settles in 2 cycles (131040,
  -9216 B), but the measurement still fails, ours 624 B, closed row -225 B: the last cycle's 64
  dead view ranges are swept by the bare rows' opens (56 and 112 B, -64 in the rows' window, the
  view-table finding above), and 192 TurnLog map nodes (72 B) land in the groups' window.
  Options for the lead: (a) the cycle is the run's own sequence (rows then groups), measured on
  the settled cycle, so every sweep and pool falls where it fell before; (b) the ruling's cycle plus
  a sentinel row after it to sweep the dead ranges (the view-table fix), and TurnLog's nodes to
  Detent's journal-turnlog-shrink. Recommend (a): it needs no knowledge of journal's thresholds.

## Doing

A2/A3 probe 261202-071857-a0efcc at strata:7a820055 failed; both causes were the test's, fixed at
strata:1718157e:
- `records` segfaulted (139): it took oracle's digest of the closed old group, whose file set the
  close lets go of (`file_set::close` sets `io_ = nullptr`, group.hh:771). The digest is now taken
  before the re-found, the bundle's as a replay through P_b. Then two of my own checks were wrong:
  the write after was placed after a restart (which elects again: (P_b + 2 or 3, T_b + 2^32 + 2 or
  3)); placed before it, it lands at (P_b + 2, T_b + 2^32 + 1) as the design says; and the restart's
  digest was read before recovery applied the write (now waited for). Locally: 8 cases ok.
- `old-copy` aborted (134) on `journal::Corruption: foreign host layout`: the world booted the copy
  (world id 101) with host identity 'N'+101, so journal refused node 1's host directory. That is
  not C2's refusal: a byte copy restored as node 1 opens its own host. The outsider now opens its
  node's host as that node; then (a) is refused at recovery ("checkpoint fixed configuration
  mismatch") and (b) runs 20 elections with 573 and 599 frames refused at hello, 0 admitted.
  Locally: 2 cases ok.


T2 part 3 (this session): the pin prefix (above); A3 `records` and A2 `old-copy` with mutants
`found-empty`, `marker-on-released`, `identity-kept` at strata:7a820055 (not yet built: the host
sat at load 54, so the first build is probe 261202-071857-a0efcc, slot strata-refound-a23); A5's
four APFS jobs queued (exclusive, 250 groups per arm, full mode, `--inputs` the bench and headers):
261202-071937-4f5002, 261202-071942-4fdb74, 261202-071947-07a404, 261202-071953-06310f. Untagged:
`--for A5` is held until State is ready for review; they are measurements and carry by inputs.

Round 1 (part 2):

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

1. Read probe 261202-071857-a0efcc (records, old-copy); fix until both pass; then the three new
   mutants locally, and C3's `refound` at every lifetime `points` event (not written yet).
2. Read round 1's jobs at strata:c43ae091 as they end (a mutant counts only if it built: check
   for FAILED or error lines before calling it killed); record verdicts below the Evidence table.
3. Read the pin prefix's build-test and footprint probe; record the retained bytes per peak group.
4. When A2/A3 pass locally: State ready for review at the head, then the round's evidence once
   (A1-A4 tagged, `campaign verify`); A5's rows cite the four APFS jobs.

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

Resolved by ruling 2 (the warm-up, strata:daa10de8): Lead: group_footprint's leftover (Findings) is journal's TurnLog pools and two hash tables'
capacity, kept past the groups. Options: (a) Detent's journal releases or bounds the TurnLog
node pool and stage vectors as groups leave (the bound stays zero); (b) the test warms the host
first with 2x COUNT rows opened, closed and destroyed, as it warms the schedulers, so the windows
compare like with like. Recommend (a) for the 8192 B node pool (it grows with live groups, a
many-indexes cost), (b) for the two rehashes. No change made; the build-test fails on it until
then.

Resolved by the lead (2026-12-02: strata's own QEMU Linux VM, BENCHMARKS.md item 4): A5's ext4
half. bench/refound/vm.sh (strata:4ef693d0) drives document-gate's Linux VM (port 18782, never
Detent's 18762/18763): 8 vCPU, 16 GiB, HVF `-cpu host`, virtio disk `cache=none,discard=unmap,
detect-zeroes=unmap`; each run prints uname, the root mount's file system and options, and a 4
KiB fsync latency (median, p90, p99 of 200) before both arms. Jobs, all exclusive: the first
in-VM build 261202-072859-ca173f (`--long`, 30 min: strata's first build in that VM may pass 10),
then runs 261202-072905-d96711, 261202-072910-dbf9b9, 261202-072916-c8b3bf, 261202-072922-ee3e71
(250 groups per arm, full mode, after the build).

Detent: every plain-mode power configuration of `group_refound_crash_plain` waits on two Detent
quests, then one journal pin bump with the hashes Detent sends (lead, 2026-12-02):
1. The found's power cut (journal:1f719b0, in review): `crash plain one power distinct` (index
   cuts 72, 79-92; job 261202-065217-22393c) and `crash plain two power distinct` (journal cuts
   53-74).
2. journal-delete-power-atomic: `Host::delete_group` tears its table shard in plain mode, which
   fails the equal-id rows: `crash plain one power equal none, seed 1` at index cuts 53-67 and
   72-86 (job 261202-084446-7d3ddf at strata:f629edf5; it passed at strata:c43ae091 only because
   strata ends each cut one way), journal cuts 47-50 and index cut 17.
A1 mutants not yet killed: `close-unbarriered`, `close-flush-early`, `unlink-unbarriered`,
`marker-unsynced`. Each drops or moves a device flush, which shows only under a plain-mode power
cut (full mode's syncs are full barriers, a kill loses nothing), so no kill or full row can kill
any of them. On `crash plain one power equal`: marker-unsynced survived (261202-084526-1df151,
exit 0); the other three "killed" (261202-084509-27ff0f, -084518-3112fc, -084522-f2db78) on a
row that fails without them (the delete_group defect), which proves nothing. They stay on that
row (strata:b5bd40ab) and rerun once Detent's two fixes land. The determinism probes
261202-094150-6507a9 and 261202-094201-3e30db are moot (no bisect).

Superseded by ruling 3 (A5 runs as exclusive jobs under the cap): Lead: A5's jobs. `campaign job submit --level exclusive` caps a job at 10 minutes, and `--long`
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
| A1 | sweep 261202-065214-63185c (full), 261202-084446-7d3ddf (plain: one kill, one power equal, two kill, two power equal); mutants on `crash plain one power equal` 261202-084509-27ff0f close-unbarriered, 261202-084518-3112fc close-flush-early, 261202-084522-f2db78 unlink-unbarriered, 261202-084526-1df151 marker-unsynced, 261202-065228-c9f09a marker-after-delete, 261202-065231-de008a unlink-before-found, 261202-065234-e3df8c id-only; partial: plain two power distinct Blocked on |
| A2 | not built (C2 (a), (b), identity-kept) |
| A3 | not built (C3, found-empty, marker-on-released) |
| A4 | 261202-065236-ac8ebe (cases incl. open-rules 2 and 3); mutants 261202-065239-e9acf4 voters-unchecked, 261202-065241-614e9f target-unchecked |
| A5 | not run (Blocked on: job length); bench strata:c7bf2221 |
| A6 | docs/mechanisms/refound.md (strata:cff9d804, strata:c7bf2221) |

Examined: 261202-065217-22393c (plain sweep at strata:c43ae091) failed, `crash plain one power
distinct` (Blocked on); its plain mutants 261202-065219-4cd190 (stopped), -065221-37a45e,
-065224-93146c, -065226-c4f283 superseded by the one-power-equal runs.

Build-test at strata:c43ae091: 261202-065248-bb635f (expected to fail group_refound_crash_plain
and group_footprint, both Blocked on).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The pin prefix is a new branch from main with the pin commits cherry-picked and the warm-up on
  top, merged into the quest branch (no history rewritten); its jobs use their own slot so they do
  not queue behind the quest slot's round.
- group_footprint warms to the run's peak, min(COUNT, 256) rows + COUNT groups (2x COUNT at the
  default), with bare rows opened, written, closed and destroyed; the destroyed bound is 0 B.
- C2 (b) models the transport's hello in the world (`admits`, validate_hello on both ends'
  cluster and configuration identities), with the copy at node 1's address (`speaks_as`): the
  world has no transport of its own, and the design names the hello as what refuses the copy.
- C2 runs with equal ids: the world routes one group id, and equal ids are the case where the
  copy's frames reach the new group at all. C3's learners likewise run with equal ids.
- `marker-on-released` is killed by `released`, whose check "the marker's bundle covers the placed
  write" is the case the mutant breaks.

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
