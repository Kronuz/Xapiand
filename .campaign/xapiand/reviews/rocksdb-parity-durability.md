# rocksdb-parity review: durability

Commit: strata:f564509486
Verdict: APPROVE
Date: 2026-11-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Scope: task 7 step 2 (runs at any size, `cap_runs`, `key_ranges`) and the per-layout run cap
(`segment_policy<Layout>::max_runs`), strata main...f564509486, 23 non-doc files.

## Evidence I relied on

- Suite 261125-064610-50f941 at strata:5f3ec344, 139 of 139. Everything after it is docs only
  (`git diff 5f3ec344 f5645094 -- include test bench` is empty), so it stands for the head.
- Mutant 261125-043931-f778e3 (`layout-cap`): fails at exactly index_test.cc:1862 and 1889, so the
  layout default and its override are tested.
- Step-2 A/Bs 261125-020727-610311 and 261125-064621-f029b4, search A/B 261130-082027-ed2478: read
  for context only (the same get digest on A and B after fillseq is an identity check of reads over
  62 runs). The fillrandom row is the lead's, not judged here.
- The existing crash and merge tests (`background_merge` carry_over, sorted_runs, random_schedules;
  `index_test` power-loss cases) cover the publish path, which this increment does not change.

## What I checked myself

Probes under the strata worktree's `.scratch/xapiand/review-rocksdb-parity-durability/`
(`runs_probe.cc`, built beside `background_merge_test.cc` with its fixtures; asserts on and ASan on
the probe's translation unit, which holds the header-only core). `run.sh` runs it as a job;
`local.sh` runs it against a build directory. It ran locally under `quiet light` at
strata:f5645094 (log `probe.log` there): the job slot was held by the lead's exclusive A/B
261130-083235-1ce080 for over an hour, so jobs 261130-085228-9d5f2f and 261130-100251-c02bb6 were
cancelled unrun; 261130-084038-345aa0 hung on a bug in my probe's gate (the flush blocked on it) and
was cancelled.

1. Crash safety (question 1). P1, 72 seeded runs (inline, one and two merge threads; caps 0, 2, 64;
   auto_merge on and off), 600 steps each: sequential appends (runs), rewrites and deletes of older
   keys (overlaps), flushes, tier and cap merges, commits, crashes (about 1,800 `fs.crash` + reopen)
   and power cuts inside a commit with merges running (about 1,800 `power_off_after(0..47)` + crash +
   reopen). After every crash the index answers exactly the last acknowledged commit for every key
   (get and find_key), holds one live copy per key, and passes `check()`; an unacknowledged commit
   leaves the old state or the new one whole (both seen). No mismatch, no ASan report, no failed
   open. The diff touches no manifest, log or segment byte: runs are ordinary segments, a cap merge
   is an ordinary merge through `install_merge`, so a run is named only after its file is synced by
   the commit, as before.
2. Read correctness (question 2). P1 checks get and find_key against the newest-wins model every
   four steps, over 0 to 64 runs plus tiers. P2: six runs, cap 2, a cap merge held after reading its
   sources (worker-only gate); while it runs, deletes and replaces of keys in its sources, a new key
   in a gap, a flush overlapping the merging runs, a second merge round seeing the busy ranges; then
   publish, commit, crash, reopen; and the same with a crash while the merge still runs. Every check
   passes. By reading: `key_ranges::finish` and `find` keep oldest-first positions and skip only
   segments whose mapped range cannot hold the key (the same min/max `may_hold` already trusts);
   unmapped segments are always probed; ranges are rebuilt after every `segs_` change except one
   (F2), where the length guard makes lookups probe everything; string views point into bodies that
   live until the record is dropped (`open_segment` maps once, frees in its destructor); `ranges_` is
   read and written only under the write lease (`lease_.check_read()`), so no TSan question arises.
3. The cap (question 3). P3: 200 one-key commits in key order on `document_layout`'s default: peak 64
   segments, 60 after, 60 runs; on `layout<keys_plugin>` (default segment policy, cap 0): peak 8
   segments. No path takes runs on a cap-0 layout: `find_merges` sets no run when `max_runs` is 0,
   and `cap_runs` then does nothing. P4: `max_runs` is an open-time option, not on disk; reopening
   the 60-run index at 0, then 64, then 2 merges or keeps runs per the cap given, with the same
   contents and one live copy per key each time. The cap does not always bind: F1.
4. Landing as an increment (question 4). No format change: no bytes of segments, manifest or log
   differ; the on-disk shape differs only in segment count (up to 64 runs plus the tiers on the
   document layout), which every reader already handles and P4 reopens at any cap. Nothing for
   `format-freeze` or the later record-format tasks (3, 5) to carry. The journal's A2 row says so.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | no | gap | The run cap is soft: `cap_runs` merges only windows of key-adjacent runs, so runs separated in key order by overlapping non-run segments the tiers leave alone stay past `max_runs`. At cap 2, P1 settled at 3 or 4 runs in 17 of 24 runs (the probe's only failing CHECK, runs_probe.cc:155); `cap_gaps.cc` reproduces it on `merge_policy` alone (3 runs, cap 2, 0 merges). The count is bounded by max(cap, gaps + 1) with gaps under half the tier budget's non-runs, so at the default 64 it did not trip (P3, P1 cap 64 peaked at 14). sorted-runs.md says "repeated down to the cap". No data at risk. | `.scratch/xapiand/review-rocksdb-parity-durability/probe.log`, `cap_gaps.cc` (exits 1 today) | Owner's call: keep the soft cap and state its bound in sorted-runs.md "The rule"/Limits, with `cap_gaps.cc`'s case in merge_policy_test as the bound's test; or let `cap_runs` merge across a gap (its output is then no run) with that case as the fails-without test. |
| F2 | no | nit | `commit` drops fully dead segments (`std::erase_if(segs_, ...)`, index_commit.hh:185) without `index_ranges()`, against index.hh:2594's "called right after every change to segs_". Safe: `find`'s length guard then probes every segment until the next rebuild; the cost is lost skipping. | index_commit.hh:185, key_ranges.hh `find` | Call `index_ranges()` when the erase removes any, or narrow the comment. |
| F3 | no | nit | Outside the lens: every merge decision now maps every candidate (`run_merges`, index_merge.hh:63-75), so a warm or cold index's first merge decision after a commit maps all its segments (maps and vnodes, the many-indexes budget). sorted-runs.md states it; the journal's step-1 ruling ("never maps a cold segment just to decide") reads as superseded. | index_merge.hh:63-75 | None needed here; worth a line in the journal's rulings. |

## Not run

- TSan: no concurrency question found (`ranges_` is owner-only under the lease).
- The probes as campaign jobs (slot blocked; see above); the result is the local run's `probe.log`.
- Linux and FreeBSD, real disks, faultfs sector-tear policies other than `crash(seed)`'s default.
- Cold-tier eviction paths with runs (catalog demote/promote under load) beyond `demote()`'s rebuild
  by reading; scans over many runs (their correctness is unchanged code).
- The throughput rows (lead's).
