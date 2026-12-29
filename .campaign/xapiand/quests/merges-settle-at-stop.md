# merges-settle-at-stop: A stopped or reopened index leaves no merge unpublished and no file no generation names

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status merges-settle-at-stop`.

## Outcome

No close or open of a strata index leaves a merge's output unpublished or a file that no kept
generation names. The cause is retired-segments-linger's (docs/perf/retired-segments-linger.md
in Xapiand): the shutdown close commits only `uncommitted()` (catalog_transitions.hh:505-517 at
strata:153f0d02), `close()` -> `end_merges()` (index_open.hh:94, index_merge.hh:410-417) resets a
finished job without reclaiming its file, and open defers retention to the first commit
(index_open.hh:395), so a read-only process never frees it and reruns the merge after every reopen
(Xapiand worker W14: 0.12-0.48 ms of CPU per request while it runs).

## Acceptance criteria

- A1 the shutdown close settles finished merges: an index with a finished, unpublished merge, closed
  by the catalog's shutdown, reopens with the merge's output in its head and no file the head does
  not name. A test that fails without the fix (a mutant job with its FAIL line).
- A2 open reclaims orphans: a directory holding a segment file that no kept generation names, opened,
  read and closed with no commit, holds no such file afterwards; a file a kept generation names is
  never removed (the durable-head rule, D4, still holds). A test that fails without the fix, and a
  test that a named file survives.
- A3 a merge still running at the shutdown is cancelled: no file left, its sources still the head;
  the stop does not wait for merges. A test.
- A4 crash safety: a crash (kill) at each new step of the shutdown close and of the open's reclaim
  leaves a directory that reopens to a head whose files all exist (the crash model the durability
  tests use). TSan on the close and open paths.
- A5 [artifact] `docs/mechanisms/` notes the close's and the open's rules (what a close publishes,
  what an open removes and why it is safe).

## Contracts

strata's on-disk directory: which files a close or an open may delete. No format change.

## Decisions

- Lead, 2026-12-25: open must reclaim, not only close: every data directory loaded before the fix
  holds an orphan (seg-10 in the C-wiki load, seg-18 and seg-26 in older ones), and reads alone
  never free it. Xapiand needs no code change once A1 holds; its pin bump follows the landing.

- Lead, 2026-12-25 (D60c, D6.6 amended): an open that finds a file its head does not name pays one
  ordering point (sync_inherited, the D4 rule) and reclaims it; an open whose head names the whole
  directory still issues no sync and reads no log, so per-open cost stays flat for the many-indexes
  workload. Rejected: reclaiming only never-named files (needs the log reader to list every id, misses
  files only an older log names) and moving the sync to the stop (same cost, later). The assertions
  that encode the old rule (test/index_test.cc, test/defer_io_test.cc) move to the open, and
  docs/mechanisms/index-on-the-log.md, docs/design/sync-at-first-commit.md and
  docs/mechanisms/group-close.md state the new one.

## May land early

Tests that pass before the change (the named-file survival test).
