# master-rows-after-jrw: journal

State: waiting on jobs 261130-132923-46b3a4 (mutant) and arm64 46517376114 at 8046fb3ca (t1_census fix 3a7b0fb7f); FreeBSD rows: see Blocked on
Quest: .campaign/xapiand/quests/master-rows-after-jrw.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Causes, reproduced locally on macOS (RelWithDebInfo+ASSERTS at master, `harness/gate7c_rows.sh` rows):
1. t1_census, t8_overload_heavy (light "other" errors): every one is `pair: HTTP 404`, a GET right after its own
   acknowledged PUT (local: 20 in t1, 11 in t8). Introduced by journal-replaces-wal: it moved `Core::refresh` and
   `Core::commit` to clear `dirty` before `index->refresh()` (so a group apply landing meanwhile is not lost), and
   `ShardEndpoint::fresh` checks `dirty()` with no turn, so a read finding it clean while another holder's
   refresh is in flight reads the old view. Fix: `applied`/`published` counters in `Core`
   (docs/mechanisms/journal-durability.md "A read's refresh"); with it, both rows have 0 other errors locally.
2. t2_stored_asan "client that left mid-upload: volumes N -> N+1" (local Release too): introduced by
   journal-replaces-wal. The abort retires the upload's volume, unlinked only when a checkpoint's bundle omits it,
   and nothing owes one (no write, `modified` false). Fix: `ShardApplication::freed` on the chore bumps the
   endpoint's `applied_`/`modified` and touches the autocommit (doc table under "The application").
3. t2_stored_asan "par3: PUT answered 503" (the log is full): introduced by journal-replaces-wal. par1-3 land
   in one shard, so three 20 MiB uploads share its 16 MiB log; a chunk refused LogFull checkpointed once, then
   retried a fixed 2 + bound/1 MiB times back to back while the other two refilled the log, and answered 503.
   Deterministic test: `test_concurrent_uploads_into_one_shard_all_stream` (bound shrunk to 4 MiB through the
   new `ShardGroups::log_bytes`, 3 x 20 MiB): at c60938ca5 it failed 3 of 3 locally, two uploads refused "the
   log is full"; at 8e309afaf it passed 3 of 3 (1.1 s each). Fix (8e309afaf): a full-log refusal waits on a
   checkpoint that cuts the log (in the turn, or taking it from a pin) and proposes again, as many times as it
   meets a full log; no count, no timeout. Ends placed or with the checkpoint's error.
4. t1_census on Linux arm64 (46496916416 at 2f3f7a6b0): `4 Xapiand:MAIN threads, want 1`. Introduced by
   journal-replaces-wal: `ShardGroups::Driven::begin` started the journal's group loop and its two chore threads
   unnamed, and a Linux thread inherits its creator's name, here the main thread's (the pool builds ShardGroups
   on it): 1 main + 1 loop + 2 chores = 4, equal to the reactor count only by chance. Fix (3a7b0fb7f): the loop
   is `Xapiand:JL`, each chore `Xapiand:JC<i>`; test `test_the_journal_threads_carry_their_names` reads each
   thread's OS name (pthread_getname_np). Fixed 261130-132918-150eae passed (JL, JC00, JC01; 131 checks); fails without at mutant
   mutant/mrj-unnamed-journal-threads (d9aaf89c4, `set_thread_name` removed) 261130-132923-46b3a4.

## Next

1. Read 150eae (passes) and 46b3a4 (must fail); arm64 46517376114 at 8046fb3ca: t1_census must PASS.
2. Read jobs 4be5bd, 7a3944, cfa808, 73b68a (the three fails-without must fail) and the probe 490300 (R2: if it
   fails, root-cause it first); CI, arm64 and FreeBSD at the pushed head (shard.cc changed, so both rows
   re-dispatched there). c8e906 (A1 at 5537c8206) was cancelled for 7a3944.

## Blocked on

Lead: the FreeBSD 7c rows never run on a dispatch. freebsd.yml's rows job ("FreeBSD 14 Release + tests + 7c
rows") has `if: github.event_name == 'push' && github.ref_type == 'branch'` and push triggers only on master;
a dispatch runs only the .pkg job (46478108666: rows "skipped"). Options: (1) a gate change letting
workflow_dispatch run the rows job (needs the owner's yes; not my file set), (2) accept FreeBSD on master after
landing as D166's deferred check. Recommendation: (1). I did not dispatch FreeBSD at 2f3f7a6b0; a dispatch with
`publish` at its default (true) would attach a package to the tag's release.

Nothing. The lead's answers: stored_stream.sh joined the file set (now prints a failing par PUT's body and the
node log's last 60 lines); arm64/FreeBSD dispatched at 13608d700 (46477230695, 46477236758); the lifecycle
tables go to the quest's durability review, not a separate design round.

## Review findings (durability, APPROVE at 65e8b8b35)

- R1 (gap): left. A Core-level order test needs a hook inside engine::strata::Core between `target()` and
  `index->refresh()`, an engine seam, not a few lines; the rows prove the order (068009 vs 66fca4).
- R2 (gap): waits on the reviewer's crash probe 261130-111005-490300; if it fails, root-cause first.
- R3 (leak-only defect): fixed. `freed_`/`freed_covered_` on the endpoint: `commit_group` records the freed count
  its checkpoint covered; `commit_blocking` (the catalog's engine commit, a demotion) keeps `modified` and leaves
  `committed_` while a freed file is not yet covered, so the next request commit or autocommit checkpoints and
  unlinks it. Class (clears of `modified` without the group's checkpoint): `commit_blocking` (new test
  `test_the_catalogs_commit_keeps_a_freed_volume_owed`), `commit_group` (`covers` check,
  `test_an_aborted_upload_frees_its_volume_at_the_next_commit`), the open's reset before the group opens
  (replay re-fires `freed`: R2's probe). Mutant: branch mutant/mrj-demotion-drops-freed.
- R4 (nit): reworded "The log's bound" item 2: a proposal may meet a full log again right after a cut and
  proposes again after each checkpoint until it fits.
- R5: see Decisions.

## Decisions

- Lead, 2026-11-30: R5 kept; bounded by the in-flight cap, the turn deadline and consensus Busy.

## Invariants for the durability review

1. Freshness (docs/mechanisms/journal-durability.md, "A read's refresh"): whenever a read finds the shard clean,
   the published view holds every apply counted before it looked, so every acknowledged apply (`quorum` answers
   after `applied_by_group` counts it). A refresh raises the published count only after `index->refresh()`
   returns, to the count it read before starting, and never lowers it; a failed refresh changes nothing.
2. Freed volume (the table under "The application"): a file an abort or an earlier term's open command retires
   is deleted at the next checkpoint, which `ShardApplication::freed` now schedules (marks the shard modified,
   bumps its commit position, touches the autocommit); a checkpoint that ran while the mark moved keeps it, so
   the following one covers it. No acknowledged write changes: an abort carries none.
3. A full log (docs/mechanisms/journal-durability.md, "The log's bound" item 2): a writer refused for a full log
   waits on a checkpoint that cuts it, never on a count of attempts or a timeout, and proposes again; it ends
   placed or with the checkpoint's own error. Design point for the review (lead): it waits on the checkpoint that
   frees the log. Each consensus step retires 1 MiB of the cut log before it places, so a proposal fits right
   after its cut; a checkpoint the others' chunks overtook is followed by another. Why it ends (msg from the
   lead, the two cases):
   - Can never fit: impossible past the open. Consensus refuses an entry over `command_bytes` (1 MiB) as
     TooLarge before the LogFull check (.deps/consensus-src/include/consensus/core.h:1032, LogFull at
     :1036-1040), and its open refuses `rpc_bytes > log_bytes` or `command_bytes > rpc_bytes` (core.h:146-147;
     ours: command 1 MiB, rpc 2 MiB, src/database/shard_group.cc lone_voter_options), so the least bound is
     2 MiB and every entry that meets LogFull fits an empty log. Larger commands are chunked (D12).
   - Progress: a checkpoint cuts all applied before it began; each core step retires at least one cut entry
     (`RetirementBudget::consume` admits the first unit whatever its size, retirement.h:35-43; `step` calls
     `retire_log` first, core.h:398). The log empties unless others refill it, and then each refusal is their
     placement. No fairness among writers is promised.
   - Close or replace while waiting: `group::close` sets `closing_` first, so the next proposal throws
     `closed` (strata group.hh:300), and a checkpoint racing it answers `closed`; propose_entry and checkpoint()
     map both to 503 not_available. New test: `test_a_full_log_waiter_fails_when_its_group_closes` (2 MiB
     bound, the group closes from the waiter's own checkpoint; the upload ends 503).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A2 | `ci:arm64 Release + tests + 7c rows` (run 46517376114 at 8046fb3ca, every 7c row green, t1_census included) |

## Result

<When ready for review: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

1. t1_census on macOS also fails its census check (`unnamed 3 != reactors 16`): the darwin branch of
   gate7c_rows.sh's check expects unnamed loop threads, and loops are named now. macOS only; CI runs Linux and
   FreeBSD, so left alone.
2. The race test that drove PUT/GET pairs against refreshing threads never reproduced the 404 in-process (3+3
   runs pass fixed and mutant), so the mechanism's test is a unit test of `Freshness`'s values at each event,
   and the rows (a5899f vs 068009) carry the end-to-end check.
3. The log bound became a `ShardGroups` setting (`log_bytes`, LOG_BYTES by default) that each `ShardGroup` keeps
   as `bound_bytes`, so a test shrinks it; production never sets it. `pressed()` follows the group's bound.
4. The par3 pressure candidate (pinned proposers checkpoint at half) stays parked: the full-log wait alone makes
   the deterministic test pass, and the half-bound checkpoint for pins would add a turn per chunk past half.
5. The journal's loop and chore threads are designed parts of journal-replaces-wal (docs/mechanisms/
   journal-durability.md, "The process's journal"), so T1's census allow list (harness/gate7c_rows.sh) names
   them, `Xapiand:JL` and `Xapiand:JC`, in place of `Xapiand:WL` and `Xapiand:FS`, the WAL writer and fsync
   threads journal-replaces-wal deleted: the list only tightens. The Xapiand:MAIN <= 1 check is unchanged.
