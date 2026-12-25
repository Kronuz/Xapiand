# shutdown-applies-race: The pool's shutdown catches grouped applies up before its close chore runs

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status shutdown-applies-race`.

## Outcome

When the pool shuts down, no write placed in a group (ack=none included) is still applying when the shutdown's close chore runs: `DatabasePool::begin_shutdown` (src/database/pool.cc:1882) catches each grouped index up, or stops its applies (`close_group`), before `catalog::run_close(close_mode::shutdown)` takes the chore bit (strata catalog_transitions.hh:493). Today a group's chore thread (`Xapiand:JC01`) reads off the lease in `ShardApplication::transaction` (`index_->find_key`, src/database/shard_group.cc:386, from `group::apply_entry`) while a pool worker runs the close's chores, against the contract at strata index.hh:998-1003; strata's `write_lease::check_read` (owner.hh:100) aborts on it under TSan. `unapplied_` (pool.cc:390) only makes the next turn holder wait, and the shutdown takes no turn. Found as indexing-throughput's C2 (CI 51409928867), root-caused at master: 6 of 6 runs of the old crash-test shape break at Xapiand:79410fdd2 (repro, logs and patches in Xapiand-wt/xapiand/indexing-throughput/.scratch/indexing-throughput/c2/: probe_crash_old.cc, owner-probe.diff, master-test-plumbing.patch, runs-master-old/hit-*.log).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 The shutdown never runs a close chore while a group's applies run: a TSan test in the old crash-test shape (Shard destroyed after the power cut, ack=none arms, strata's abort left on) passes 50 of 50 at the landed code and fails at master (a fails-without job on its FAIL or the owner_break abort).
- A2 Every write acknowledged before the shutdown, at every ack level, is readable after the restart: the crash test's arms pass at the landed code.
- A3 The fix names its rule in one place (who catches a group up before a close, and why), and a mutant that skips the catch-up is killed by A1's test.
- A4 [artifact] `docs/mechanisms/pool-shutdown.md`: the shutdown's order (turns, group catch-up, close_group, the close chore) and the rule.
- A5 The suite passes at the landed code; [ci] CI green (TSan included).

## Contracts

Consumes strata's write lease and catalog close contract (index.hh:998-1003); changes no format or wire.

## Decisions

- Lead, 2026-12-24: a master defect, in the release (a shutdown data race). It lands after stop-registry-task, which holds src/database/pool.cc. The fix is the catch-up's order, not a lease taken around the read.

- Lead, 2026-12-25: option B, the order A4 names: turns, group catch-up, close_group, then the close
  chore; a catch-up alone leaves a follower racing its remote leader's appends through Stop 3
  (manager.cc:1517). src/database/shard.cc joins the file set (close_group run once, commit_blocking on a
  closed group); the faultlab link for tests/test_shutdown_applies* is on master (one guarded list in
  CMakeLists.txt). The early close while other pins are live (the group_chores_off swap) is the lifecycle
  table's first row. The other chore-scope transitions off the group's chore (run_wake, run_demote, the
  sweep and bound closes, run_replace, run_stuck_retry) are a hunt row, not this quest.

## May land early

The A1 test alone (it fails at master, so it lands with the fix).

## Tasks

T1 the fix and its test (all files; implementation, strong, high).
