# Exploration: test_indexing_restructure_crash's owner-check abort under TSan

Status: open, jobs pending (2026-12-25). Branch `explore/xapiand/restructure-owner-check`; its two code commits are
a probe and a prototype, not for landing.

## Question

Does the abort in `test_indexing_restructure_crash` under TSan mean a production read of a strata index off its
owning thread, or only a test driver that schedules work where production never does?

## Answer (from the code; experiments below confirm or refute the second site)

It is production code on both sides of the overlap. The test only drives the production `Shard`, pool and
`cluster::Groups`, with no scheduler of its own.

The aborting read is the group's apply. CI run 51623766157 (Xapiand:22ad6cdda, "full, ack=none" arm) aborts on
the `Groups` chore thread (`src/cluster/groups.cc:88`): strata `group::range_work::run` (group.hh:764), then
`apply_entry` (group.hh:1130) calls `ShardApplication::transaction` (src/database/shard_group.cc:386), which calls
`index_->find_key`. strata's `write_lease::check_read` (owner.hh:100) finds the chore bit held by another thread.

`find_key` is a read outside a view with no lease. strata allows that only while no other thread runs a check-in's
chores (index.hh, `check_in()`'s contract: "Off the owner's thread it is safe only while no thread reads the index
outside a writer call"). `group::apply_entry` takes no lease around `transaction()`; only strata's own `apply` in
`write()` (group.hh:1146) takes it. The read is reached only by an unconditional replace by key, which only RESTORE
writes (shard_group.cc:381-388), on every replica.

The chore bit can be taken on another thread while that read runs. Every site takes it with `chore_scope`:

1. `Turn::release` (src/database/pool.cc:352) checks the index in on the turn holder's thread. An `ack=none` write
   answers at placement and sets `unapplied_` (shard.cc:1217; RESTORE slices at shard.cc:1906 and :1939), then
   the turn ends and checks in while the chore applies the entries it placed. `unapplied_` only makes the next
   holder wait (pool.cc:404-420); the releasing holder does not wait. A replica that does not lead applies its
   leader's entries with no turn at all, so any turn's release there (the autocommit's turn, pool.cc:406-410) can
   overlap them at any ack level.
2. The pool's shutdown close: `catalog::run_close` on a work-pool worker (strata catalog_transitions.hh:493), from
   `DatabasePool::begin_shutdown`. This is quest shutdown-applies-race's site. indexing-throughput's C2 probe found
   only this holder, in the old test shape (6 of 6 runs at Xapiand:79410fdd2), and no hit in 406 runs of the
   current shape (its `runs-current-shape`, `runs-current-survive` and `runs-master-current`, unwidened).
3. The catalog's other transitions on workers (run_wake, run_demote, the sweep and bound closes, run_replace,
   run_stuck_retry): the hunt row the lead opened beside shutdown-applies-race.

`docs/mechanisms/journal-durability.md`, "Who writes the index", says of the check-in at a turn's end that "an
apply waits for it". That is true of strata's `apply`, but not of the application's `transaction()`, which reads
before strata's `apply` takes the lease. That row of the table is where the model is wrong.

User-visible paths: `?ack=none` on a write (src/server/search_views.cc:3157) and a RESTORE stream with ack=none
(search_views.cc:2280) at the leader; any RESTORE at a replica that does not lead. Release builds compile the check
out (`STRATA_LEASE_CHECKS` follows `NDEBUG`), so the overlap runs unreported: `lookup_key` walks the segments while
`run_chores` publishes merges and frees retired views.

## Experiments

| Id | Hypothesis | Change | Job | Result |
|---|---|---|---|---|
| E0 | The abort reproduces on master | none: the survive arm looped, 4 workers for 22 min, TSan, stock strata, at Xapiand:18100397e | 261225-100355-1d3350 | pending |
| E1 | The chore-bit holder that overlaps the apply's `find_key` is `Turn::release`'s check-in (site 1), not only the shutdown (site 2) | Xapiand:b6a89944c: sleep 3 ms before the check-in (`XAPIAND_PROBE_CHECKIN_DELAY_US`) and 200 µs before each apply read (`XAPIAND_PROBE_APPLY_DELAY_US`); strata at its pin with C2's holder probe (each break logs the holder's stack instead of aborting) | 261225-100407-53ef1e | pending |
| E2 | With the read under the lease, no break remains | Xapiand:496e4e62f: `ShardApplication::read_key` takes `strata::lease_scope` on `index_->lease()` around `find_key`; E1's knobs and probe | 261225-100520-08e191 | pending |

The scripts are in `~/.scratch/xapiand/explore-restructure-owner-check/`: `loop.sh`, which runs the arm in N loops
and prints a `FAIL` line naming each break's holder sites, `build-probe.sh`, and `strata-probe/` (strata
153f0d02 with indexing-throughput's `c2/owner-probe.diff` applied).

## Fix options

1. **The application reads under the lease** (prototype, Xapiand:496e4e62f). This is a 10-line change in one place,
   and it covers every `chore_scope` taker (sites 1 to 3) for this read. A check-in that meets the hold sets
   `chores_owed_` and returns. Under `defer_io` those chores wait for the next check-in, the same as a check-in that
   meets an apply today. It does not fix the shutdown's ordering, which the lead ruled must be order (the close
   must not run while applies run), not a lease.
2. **strata's group runs `transaction()` under the index's lease** (group.hh:1130). This is the same rule in the
   library, for every host, because the group is what calls the application off any turn. Hold the lease only
   around `transaction()`: `write()`'s `map_owed` path calls `promote()`, whose chore_scope must not meet a held
   lease. This is a strata change; this exploration does not commit it.
3. **Order: check in on the group's chore.** While a group is open, `Turn::release` posts its check-in to
   `index_chores()` (GroupChores) instead of running it on the holder's thread, as `settle_merges` already does
   (shard.cc:1017). That matches the table's model ("each host use of the index outside a view has one owner").
   It needs a fire-and-forget post from a synchronous `noexcept` destructor and the pin's lifetime across it, and
   it leaves sites 3 to their own order fixes.

Recommendation: option 2 in strata (one rule where the call is made), with Xapiand's table row corrected. Option 1
is its Xapiand-local twin if strata's change has to wait. Either way, shutdown-applies-race keeps its order fix.
