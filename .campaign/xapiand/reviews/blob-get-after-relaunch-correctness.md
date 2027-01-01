# blob-get-after-relaunch review: correctness

Commit: de6fb547da9c8f8f805e0ec470ca213cc1cd42c0
Verdict: APPROVE
Date: 2027-01-01

Round 2, a re-check after round 1's APPROVE at Xapiand:3203b466b. Scope: `git diff 3203b466b de6fb547d`
(CMakeLists.txt, src/database/shard_group.cc, tests/test_blob_replaced.cc, docs/mechanisms/blob-volume-reads.md),
plus completion 40da064..e6e2d9c, which the pin brings in. The journal head 0b62563df adds only journal commits.

## Evidence I relied on

- Probe P1, job 270101-030911-cea661 (done, exit 0, at 3203b466b). The log at
  ~/.scratch/campaign/jobs/270101-030911-cea661/a1/log has completion at c4d6fab (its line 1). Its test FAILs at
  tests/test_blob_replaced.cc:142 and :265. It shows "20000 reads under 1665 replacements: 1145 refused" and "20000
  marker reads under 1457 rewrites: 1012 refused", and it ends with "PROBE: reproduced at c4d6fab". So the race tests
  fail without the pin's reopen. e6e2d9c only changes what the reopen does when it gives up, so the probe still
  stands at de6fb547d.
- completion e6e2d9c is on completion main, and its GitHub CI is green (both CI runs at the commit: success).
- This round's jobs at de6fb547d are queued: the test 270101-045940-e0bc91, the mutants 270101-045945-c5da37 and
  270101-045950-ab126a, and the kill9 rows 270101-050013-1dbb01 .. 270101-050018-b70e16. CI at 0b62563df is running.
  I relied on none of them. The criteria land only when they pass, and the verdict assumes they do.

## Re-check

- F1, closed at file:line. src/database/shard_group.cc:201-206 maps exactly one code,
  `std::error_condition(ESTALE, std::generic_category())`, to `engine::Error(errc::not_available)`, and rethrows
  everything else unchanged. completion throws its give-up in generic_category (completion
  include/completion/posix.h:518 at e6e2d9c), so the condition matches. An absent name throws ENOENT
  (posix.h:486-489 `throw std::system_error(error, ...)`), which is not mapped. The ENOENT `std::system_error` skips
  the `engine::Error` branch and reaches `catch_http_errors`' `std::exception` branch
  (src/server/http_utils.h:143-146): 500 and `L_EXC("ERROR: Dispatching HTTP request")` at LOG_CRIT
  (src/logger_fwd.h:109-110). A breach (`std::runtime_error`) still reaches the same branch. No other errno or
  exception type is remapped.
- F2, closed by P1's log (above).
- F3, the `read_file` change. The code is unchanged (shard_group.cc:748-756, ENOENT gives nullopt). Its behavior
  changes through the pin:
  1. At c4d6fab, before the quest, a marker moved under the open was a breach (`runtime_error`).
  2. At 40da064 (round 1), 17 moves gave ENOENT, which read as "no marker".
  3. At e6e2d9c (this round), 17 moves give ESTALE, a `system_error` and so a `runtime_error`, which propagates
     like the old breach.

  I checked every `read_marker` caller:
  - `placed_here` (pool.cc:1176) and `live_group` (:1188): the open fails closed.
  - The drop paths (:1661, :1728): the drop throws and does not continue with member 0, and it does not skip the
    marker's removal.
  - The pending-entry restart scan (:1805): it catches only `engine::Error` corrupt, so ESTALE propagates.
  - The replica list's directory scan (replica_list.cc:822): it catches only `engine::Error`, so ESTALE propagates.
  - `held.marker` (:1286, :1328, :1354): it throws, as the comments say.

  In round 1, each of these could read a marker that kept moving as "no replica here" and silently skip or
  mis-drop it. Each now fails the same way it did before the quest, and no caller treats ESTALE as absence.
  pool.cc:1584-1598 (the marker sync) warns on anything but ENOENT and keeps the entry pending, which is correct.
  A reopen during install cannot reach `read_file`: install renames volumes (the `ia.` names), not the marker.
  The marker race test (test_blob_replaced.cc:294-297: 0 refused, 0 none, 0 wrong) covers reads beside
  `write_file`'s rename. I found no other `open_existing` or `open_existing_read_only` caller in src/
  (shard_group.cc:199 and :752, pool.cc:1584).
- The libraries under the one-copy pin. They build against Xapiand's completion e6e2d9c, so their "absent" catches
  now see ESTALE, not ENOENT, for a name that kept moving:
  - strata b0e267e install.hh:105 and :113.
  - file_set.hh:173 (open_named).
  - repair.hh:35.
  - refound_marker.hh:89.
  - index_open.hh:523, which throws `corrupt_index("missing file")` on ENOENT.
  - index_storage.hh:56 and :184.

  Each now answers an error where it used to answer "absent" or a false corruption verdict, so each is safer.
  index_storage.hh:184 keeps the file queued, not forgotten. See N1.

  completion 40da064..e6e2d9c also carries 3649fe9 and c4e84dd, the reclaim path. A reclaim candidate is now opened
  before it is checked, and its descriptor is checked with `reclaimable_file` (posix.h:320-349, :476-520). A refused
  candidate or a vanished name gives -1, then false or nullptr, and never a throw. Only the outcome of a race changes,
  never the outcome outside one. completion's CI at e6e2d9c covers it.
- The tests check values:
  - The kept-moving case checks exactly 17 opens (:204), `errc::not_available` (:205), the 503 (:207), and the
    bytes after 16 moves (:210-211).
  - The missing volume checks ENOENT by value (:231), the 500 (:234), and exactly one more logged LOG_CRIT
    "ERROR: Dispatching HTTP request" line (:235-239).
  - The breach checks its type (:241-249) and the 500 (:250).
- The mutants are exact. `git diff de6fb547d 71db040c1` is the five ESTALE-mapping lines deleted, and nothing else.
  `git diff de6fb547d 5890debf9` is the one condition widened to `|| ENOENT`, and nothing else.
  1. 71db040c1: ESTALE reaches the std::exception branch. The kind stays unset (:205 FAILs), and the request
     answers 500 (:207 FAILs).
  2. 5890debf9: ENOENT becomes `engine::Error`. `missing` stays unset (:231 FAILs), the request answers 503 (:234
     FAILs), and the engine::Error branch logs no L_EXC (:239 FAILs).

  This is my reading of the code. The journal states the same failures from local runs, and the two jobs have not
  run yet.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | defect | this branch | Closed. Round 1 mapped every ENOENT, a missing volume included, to a silent 503. Now only ESTALE maps to 503 (shard_group.cc:201-206). ENOENT answers a logged 500 (http_utils.h:143-146). | test_blob_replaced.cc:231, :234, :239; mutant Xapiand:5890debf9 (job 270101-045950-ab126a, queued) | pinned completion:e6e2d9c (ESTALE give-up) plus the narrowed mapping | an answer that hides damage | "" |
| F2 | no | gap | this branch | Closed. The pin bump's fails-without is P1: at c4d6fab the race tests FAIL (1145 of 20000 reads and 1012 of 20000 marker reads refused). | job 270101-030911-cea661 (exit 0) | none | a fix without a fails-without job | "" |
| F3 | no | nit | this branch (completion's bound) | Closed. A marker moved under 17 opens now propagates ESTALE, as the pre-quest breach did. No `read_marker` caller treats it as "no marker" (pool.cc:1176, 1188, 1286, 1328, 1354, 1661, 1728, 1805; replica_list.cc:822). | code reading; test_blob_replaced.cc:294-297 | pinned completion:e6e2d9c | an answer that hides damage | round 1 |
| F4 | no | nit | main | Open, unchanged. The libraries' completion pins (strata and prospect at 9289796; journal, faultlab and consensus at c4d6fab) trail Xapiand's e6e2d9c, and they build only because Xapiand's declaration wins. The lead already has it (msg-1712). | CMakeLists of each library at its pin | a library pin bump when their leads move | one copy per dependency | "" |
| N1 | no | nit | this branch (via the pin) | strata's "absent" helpers now see ESTALE, not ENOENT, for a name moved under 17 opens in a row: install.hh:105 and :113, file_set.hh:173, repair.hh:35, refound_marker.hh:89, index_open.hh:523, index_storage.hh:56 and :184. Each changes from "absent" or "corrupt" to an error, which is safer. strata's own suite has not run against e6e2d9c, which is strata's pin bump (F4). | code reading at strata b0e267e | none here; strata's next completion bump runs its suite | one copy per dependency | "" |
| N2 | no | nit | this branch | An `openat` that itself fails with ESTALE (an NFS stale handle) now answers 503 and Retry-After 1. A handle that stays stale loops a retrying client. Network filesystems are a setup to warn about, not to defend against. Keep it. | shard_group.cc:203; completion posix.h:486-489 | none (or log the volume at the mapping, the owner's call) | an answer that hides damage | "" |

## Not run

- This round's jobs: the test 270101-045940-e0bc91, the mutants 270101-045945-c5da37 (must fail) and
  270101-045950-ab126a (must fail), and the kill9 rows 270101-050013-1dbb01 .. 270101-050018-b70e16. All were queued
  at review time; their failure turns this APPROVE into CHANGES. The L_EXC count at :239 depends on the logger's
  asynchronous handler actually running in the test binary. The test job is the first run of that on a job host.
- CI at 0b62563df (running). Linux, arm64 and FreeBSD rows of test_blob_replaced are CI's.
- strata's, journal's and consensus's own suites against completion e6e2d9c (N1, F4).
- No end-to-end HTTP GET of a missing volume. The tests call `read_stored` and `catch_http_errors` directly.

Notes: I ran as a subagent, so the session-title rule does not apply. I submitted no probe jobs this round.
