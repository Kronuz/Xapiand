# blob-read-at-catchup review: correctness (re-check of the delta)

Commit: 18afbd4148742c39be71c0fe1abd78435552d144
Verdict: APPROVE
Date: 2026-12-31

This review covers only the delta 165a8564d..18afbd414 (code at 8b19723e3). The previous review's
findings and evidence stay valid for 165a8564d.

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. A re-check after an APPROVE covers the diff
since that APPROVE's commit; a new class outside the diff is a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

No jobs. The evidence round at 8b19723e3 (768cb8, 612bde, 277d41, 3ec45f, d6bef0, 092325, 62e25f,
3a89ea, fdd9f2, 9137d7, d1098f) and CI at 18afbd414 were still queued or running when I read
`campaign status`. They gate the landing, not this review.

## What I checked myself

1. Allowlist rows. I ran `harness/async_check.sh --strict --list --extern strata=...` in the worktree at
   18afbd414 (output kept in ~/.scratch/xapiand/review-blob-read/async_list.txt). It exits 0 with 610
   hits, unclassified 0 and owed 0. Each new row covers exactly one hit, the intended line:
   src/database/shard_group.cc:278 (`std::this_thread::sleep_for(std::chrono::milliseconds(1))`) and
   :1220 (`co_await engine::sleep_for(poll)`). The older `sleep_for\(delay\)` row still covers only :423.
   For both new rows, count 1 equals matched 1. A stale count is only reported and never fails the
   check, so I read the list rather than trusting the exit code.
   - hold_apply (shard_group.cc:270-290) returns at its first statement when
     `apply_hold().count() == 0`. apply_hold (:257-264) parses XAPIAND_GROUP_APPLY_HOLD once into a
     static and gives 0 when it is unset. The one caller (:359) runs it only for a command with blobs.
     The poll is unreachable unless the variable is set. True.
   - readable() (shard_group.cc:1202-1222) calls `engine::sleep_for`, which is SleepFor
     (src/engine/host.h:167-191). SleepFor arms `host->start_timer` and suspends whenever
     `Host::current()` is set. Reactor loop threads bind their host before they serve
     (src/manager.cc:1436 -> host_asio.h:62), and the control thread binds it at manager.cc:852 and
     manager.cc:1502. The only caller is Shard::storage_get_stored (src/database/shard.cc:2494), reached
     from request handlers (handler.cc:2610 via handler.cc:1019, and search_views.cc:2614). True for the
     server path. N2 covers the no-host fallback.
2. token_ids (tests/cluster/test_root_close.py:44-54, 76, 103-111) retries only on a non-zero exit. A
   list that answers (exit 0) returns at once, so an answer with fewer ids, or with different ids,
   reaches `len(tokens) == 2 and after == tokens` and fails. A list that never answers returns None and
   fails the new "token list answers" check. Only in that case does the second check pass vacuously, and
   the run still fails through t.check's FAILURES. The old `[]` conflated the two cases. The new code
   separates them and keeps both able to fail. The retry cannot hide a loss. After the stop, the most it
   can hide is a root list outage shorter than 60 s after root_grown, which this test does not claim to
   judge. N1 covers the call before the stop.
3. Merges. There are two master merges past 165a8564d, not one: 179f95ce7 and 46b04fc0c. On the quest's
   paths (src/database/shard_group.cc, shard_group.h, shard.cc, CMakeLists.txt,
   tests/test_blob_visibility.cc, tests/test_blob_visibility_http.py), both have an empty combined diff
   (`git show --cc`).
   - 46b04fc0c: master changed none of these paths since the merge base b646821d8, and the merge equals
     its quest parent on them. Master's side touches src/cluster, src/manager.* and tests only, none of
     the quest's read or apply path.
   - 179f95ce7: the only change from its quest parent is master's msgpack pin (CMakeLists.txt:629, from
     5565920c8), taken verbatim. The quest's strata pin line (CMakeLists.txt:752) is intact.

   Both merges resolved cleanly.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | this branch | The before-stop `token_ids(nodes)` now retries for up to 60 s, plus at_leader's own 10 s. That retry sits between held_install's check that node1 names node3's install and node1's SIGTERM. If the list fails for a while and the leader drops the stalled flight in that time, A1's "exits 0 at once" passes without a held flight. Before this change, such a list failure failed the run. It is reachable only on a pre-stop list outage. | tests/cluster/test_root_close.py:76, 44-54; held_install's flight check at tests/cluster/test_cluster_process.py:3763-3770 | Pass a short `seconds` to the before-stop call, or recheck that `installing(one.text())` names node3 just before SIGTERM | test judges only a held state | "" |
| N2 | no | nit | main | SleepFor falls back to `std::this_thread::sleep_for` on a thread with no host (host.h:173-176). The readable() row's "suspends on its host's timer" holds for every caller in src today (one, shard.cc:2494, on a request loop), but not for an inline caller added later. | src/engine/host.h:173-176 | None needed; optionally say "on a loop" in the row's note | async classification note | "" |
| N3 | no | nit | this branch | The lead's brief names one master merge past 165a8564d. There are two (179f95ce7 and 46b04fc0c), and both are clean on the quest's paths (check 3). | `git log 165a8564d..18afbd414` | None | brief accuracy | "" |

## Not run

- No build or test jobs: the lead's round at 8b19723e3 is queued.
- No run of held_learner, so N1's flight lapse is reasoned from the test's code, not observed.
- Unchecked whether the root leader abandons an install flight to a SIGSTOPped learner, which would
  make N1 reachable: the consensus sources are not under .deps.
