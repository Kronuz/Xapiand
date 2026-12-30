# merges-settle-at-stop review: correctness

Commit: strata:b0d2321f3dc5347ebfedc64b4fe65547766ede58
Verdict: APPROVE
Date: 2026-12-25

Scope: `git diff 159c2ff68208 b0d2321f3` (11 files), with the durability questions the lead named.

## Evidence I relied on

- Round 1 at strata:2190d29e: every job passed. merges_settle 261225-025425-efc1b8 printed
  "shutdown crash: 15 cut points: ok" and "open crash: 7 commit cuts, 192 cut opens: ok". The three
  mutants (025427-be861f, 025430-3478eb, 025433-8c59f0) failed as meant, and TSan 025435-cb17ff
  passed. Round 2 changes only the tests, the docs and the open's guard placement already present
  in round 1's code (diff 2190d29e..b0d2321f).
- Round 2 jobs at this head were still queued or running when I wrote this: suite
  261225-031102-9e093d, merges_settle 031105-9d877e, mutants 031107-ae8407, 031110-1fc35a and
  031112-86f456, and TSan 031125-fc0a03, 031127-666e7f and 031456-45c64c. The tool holds the landing
  on them. My verdict assumes they pass; a red one reopens this review.

## What I checked myself

Probe scripts are in
`strata-wt/xapiand/merges-settle-at-stop/.scratch/xapiand/merges-settle-at-stop-review/`. Each
patches a fresh checkout, builds and checks that the mutant is caught.

- P1 `p1-d4-gate.sh`, job 261225-032231-096019 (passed, 92 s): this removes the inherited
  ordering point (`sync_inherited` returns before `durable()`), then runs `merges_settle_test
  open_crash`. Result: 8 FAIL lines, for example "open_crash (posted deletes): cut at 5006, seed 1:
  the head names seg-1.sx missing". So the open's cut sweep lands between D4's sync and the removal
  it gates (commit cut 5, open cut 6), in both inline and posted-delete mode. The A4 cut coverage is
  real.
- P2 `p2-open-guard.sh`, job 261225-032232-8a5464 (passed, 117 s): this removes the open's
  clean-directory guard (`if (true || any_of...)`), then runs `index_test`. Only
  `index_test.cc:763` (`opens[0] > 0 && opens[1] == opens[0]`) fails, with no other check failing.
  The new clean-open test does fail without the guard.
- Read-through of the diff and of `retain()`, `kept_files()`, `order_reclaim()`,
  `sync_inherited()`, `publish_merges()`, `end_merges()`, `run_close()`, `run_open()` and
  `group::activate()`/`basic_index::install()`, with the answers below.

### Answers to the lead's questions

1. **Deletion safety: holds.** Retention decides what "no kept generation names" means
   (`index_checkpoint.hh:116-157`):
   - It keeps the head, every pin and `retained_predecessors` (`:121-124`).
   - It reads each kept generation's holder log (`kept_files`, `:160-176`). A pinned or unreadable
     log blocks the round, which removes nothing (`:129-132`) and stays owed (`index_open.hh:408`).
   - It also keeps `segs_`, pending merges' sources and every view's segments (`:136-144`).
   - The open runs the same `retain()` and `reclaim_files()` as every round (`index_open.hh:406-410`).

   At the open, no view or pending merge exists yet, and the exclusive owner lock
   (`index_open.hh:283`) excludes a concurrent opener. The open keeps generation g-k, one more than
   the first commit's round used to keep, so it keeps a superset. A replica install copies
   (`write_new`, `index_checkpoint.hh:51`) and never renames staged files: an open that removes a
   killed install's unnamed copies leaves `group::resume` able to copy again from the `is.` staging
   names, which `parse_name` does not match. `end_merges` removes only jobs still in `pending_`
   (`index_merge.hh:415-426`). `publish_merges` erases a job from `pending_` before it installs the
   job (`index_merge.hh:264-265`), and `job->id` is a fresh `cur_.next_segment++`
   (`index_merge.hh:163`). No generation ever names such an output.
2. **Crash safety: holds.**
   - The shutdown adds no new mutation ordering. `check_in()` publishes in memory; the
     `commit_merge_output` commit is the ordinary commit (append, sync, `order_reclaim`, row 16); and
     `end_merges`' removal deletes a never-named file.
   - At the open, every removable file is either inherited (every manifest, and every segment below
     `inherited_below_`, which covers every segment on disk at open) or a never-named spill or
     scratch file. `order_reclaim` runs `sync_inherited` while `inherited_owed_` holds, ahead of
     inline and posted deletes alike (`index_storage.hh:134-146, 159-160`).
   - P1 shows that the cut sweep catches the missing gate. The 15 shutdown cut points cover the
     commit's mutations. I did not mutate the commit's own row-16 gate there, since that gate is
     pre-existing and has its own mutant.
3. **The open fences on a failed D4 gate: keep (recommended).** The pre-change handle fenced at
   its first reclaim, drain (`drain_pending` counted `retain_owed_`) or commit, so deferral bought
   only a short window. The catalog backs off and retries a failed open (`catalog_transitions.hh:212-215`).
   One rule ("a `durable()` failure fences what met it") stays simpler than a handle that opens
   fenced.

   The cost is real but narrow: a read-only process cannot open an index that has garbage to remove
   while the device's fsync fails, yet it can open a clean one over the same EIO. The alternative,
   if the owner wants reads to ride through, is open-succeeds-and-defers. The open would catch
   `index_fenced` from its own round and return a fenced handle. Reads do not check the fence
   (`index_read.hh:121`), and writes refuse with "reopen the index", as before the change. This is
   the owner's call (finding N2).
4. **Clean opens: true.** The only new I/O sits behind the `any_of` guard (`index_open.hh:406`). A
   pinned or retained generation that names a file the head does not is not a "head names the whole
   directory" case. The test covers two retained predecessors whose files are a subset of the head's,
   and P2 shows it fails without the guard. See N6 for what each half of the test proves.
5. **A3: no window.** Ending the group cancels it and waits for running work (`executor.hh:52-58`).
   `end_merges` then clears `pending_` under the writer scope (close) or the lease (the destructor),
   which every publisher needs: `check_in` takes a `chore_scope` and commit takes a `writer_scope`.
   `close()` then sets `fenced_`. A cancelled merge's partial file is removed in its own catch
   (`index_merge.hh:227-232`). A merge that finished after the cancel arrived has `done` and
   `output` set, and `end_merges` removes it. TSan covers the threaded case (`shutdown_threaded`).
6. **Moved assertions: they keep what each proved.**
   - The sync-at-first-commit A2 count moved its two syncs into the open.
   - The D4 sweep cuts across the open, and the `removed` check proves a cut reaches the removal.
   - F4 still proves fence-and-remove-nothing (the file count is unchanged).
   - The pinned-log EIO/EMFILE case now asserts `fired()` and `retention_blocked() == pinned` right
     after the open, so the 4th-open arming provably hits retention's read and not the replay, which
     `read_checked` would retry.
   - The failed truncate/unlink case covers the open's failure and then the drain's.
   - defer_io `retention_read_owed` covers the open's blocked round and the first commit's.

   The only assertions dropped are the ones that encoded D6.6's "the open runs no retention", which
   the 2026-12-25 Decision amends.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | main | "The next open pays the gate again" (docs/design/sync-at-first-commit.md, `merges-settle-at-stop.md` "Why it is safe") treats a retried fsync from a fresh open as proof. On Linux, the failed fsync consumes the writeback error (errseq), so the next open's gate can pass while the head is not durable, and the open then removes what the reverted head names. faultfs models a failed sync as dropping the unsynced head (`index_test.cc:851-869` relies on it), so the retry is never run. The old path (replace, then the first reclaim) had the same retry. | read: index_storage.hh:216-231, index_test.cc:851-869 | hunt row: model "failed sync keeps cached bytes" in faultfs and decide what a reopen after a fenced gate must prove | fsync retry after EIO | "" |
| N2 | no | gap | this branch | A failed D4 gate now fails the open (`index_fenced`). Before, the open succeeded and its first chore fenced. I recommend keeping it (Q3). The alternative is open-succeeds-and-defers: catch the round's fence in `recover` and return a fenced handle that serves reads. | read: index_open.hh:406-410, index_read.hh:121 | owner's call: keep, or defer | open availability under EIO | "" |
| N3 | no | nit | this branch | The open's reclaim is unpaced (`reclaim_files(max)`, index_open.hh:409). With no delete executor, a large inherited orphan set is truncated in `reclaim_step` steps and removed inside the open, on the request path, once after a crash. This is the intended trade (journal, Rulings), and it is unmeasured. | read | measure a first open over GBs of orphans if the many-indexes workload cares | open cost | "" |
| N4 | no | nit | this branch | In an unlocked directory (owner lock not supported, index_open.hh:283-287, warned), a read-only process now removes files at open, which before only a writer's first commit did. | read | none (warn, don't babysit) | unlocked directory | "" |
| N5 | no | nit | this branch | `named_files_survive` (merges_settle_test.cc:246) removes nothing at its open, so no test removes an orphan while keeping a pin- or predecessor-named file in the same open round. That case rests on `retain()` being the same function as every other round. | read | optional: add an orphan to that case | deletion safety | "" |
| N6 | no | nit | this branch | The clean-open test's no-sync half (`index_test.cc:761`) holds even without the guard, because a clean directory's round queues nothing. Only the log-open count (`:763`) depends on the guard (P2). The claim stays true. | P2 261225-032232-8a5464 | none | clean open | "" |

## Not run

- The round 2 evidence jobs listed above were not ended when I wrote this. I did not rerun them.
- No mutant of the commit's row-16 ordering point under `shutdown_crash`: it is pre-existing and
  has its own mutant (`reclaim-unordered`).
- Not checked on Linux or FreeBSD (CI's).
- No real-device EIO-retry experiment (N1).
- Session-title rule: I ran as a subagent, not a titled session.
