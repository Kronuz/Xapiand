# indexing-throughput: Indexing is our specialty: restructure the per-document pipeline (split from indexing-restructure)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status indexing-throughput`.

## Outcome

Indexing a document costs a fraction of today's CPU and allocations, and documents for different shards index concurrently, so Xapiand indexes at least twice X's documents per second on C-wiki and C-logs on macOS and Linux, measured on speed-floor's driver. The baseline is docs/perf/indexing-restructure.md (465 allocations per C-logs document, `MsgPack::_init_map` and the per-document msgpack zone on top) plus a fresh profile on master; each step is kept only on its own before/after.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A4 One encode: each document is encoded once on its way to strata; output identical.
- A5 Parallel per-shard write (after cluster lands): documents for different shards index concurrently; one shard's order, durability and the commit row are unchanged. A TSan run, a crash test and a mutant.

## Contracts

Changes no wire, disk or public API format: documents, ids, terms and index bytes are identical (the identity checks of indexing-restructure). Consumes strata's segment builds through the database pool (src/database/pool.cc).

## Decisions

- Lead, 2026-12-22 (T3 ruling): option 1. The deferred writes' encode and zstd run as K parallel chores inside the turn (lookup, docid, version and numeric id stay serial under it); bytes identical on every success path. The two failure edges (a finalise_write throw, teardown cancelling a chore) may leave the id counter higher, never lower: an id gap on a failed write is accepted, an id reused or lowered is not. Required: the turn awaits the chores without blocking a loop thread; identity checks on both corpora; a test per failure edge showing no id is reused and the slice reports the failure; TSan on the turn tests; exclusive A/B with A/A. The quest's review covers this concurrency.
- Lead, 2026-12-22 (A6 rows): A6 is the final table only, at the code that lands, on macOS and Linux. Step jobs (T2's test, mutant, suite, A/B and A/A, ids ending 7c6673, a39fa6, 027dae, 5529ec, 74f737, daed1c, 9e43ba) are step evidence cited by suffix in the perf doc, never A6's row. T3 is the stored record finished outside the write turn (finalise_write's encoding and zstd off the turn), covering most of A4; same proof shape as T2.
- Lead, 2026-12-22 (T2): T1 names the serial stage: the index's write turn (`Shard::restore_slice`, shard.cc:1355) holds `take_turn` through the slice's prepare and each proposal; per-write leadership() hops are 25% of C-logs' wall. T2 is one leadership check per RESTORE slice, with one term comparison before proposing (a changed term fails the slice not_leader). src/database/shard.cc and src/database/pool.h join the set. Proof: identity checks, a value test counting leadership() calls per slice with a fails-without job, a term-change test, and the exclusive A/B with A/A. The correctness review covers leadership loss mid-slice.
- Lead, 2026-12-22: starts after numeric-id-collision (landed 1ea51227f; it held tests/test_loop_yield.cc). First step is measurement: a fresh profile of master on both corpora (CPU per phase, allocations per site, pool lane occupancy), then steps in order of measured cost. The PoolExecutor open_for hunt row (pool.cc:742: flush-class segment builds run merge-class, one at a time per index) and the Linux VM rate (S at 0.645 of X on C-logs, memory-floor-linux) are the first suspects for A5 and A6; src/database/pool.* joins the file set when that step starts. msgpack-zone-decode has landed, so A3's msgpack work starts from it; a Kronuz/msgpack change is its own quest there. A5's cluster dependency is met (cluster landed).
- Lead, 2026-12-23 (after group-commit-flush's design review, B1/B2): sharing flushes gains
  about 1.000x on C-logs (the review's model, job ending 27fcc2: 4 in flight rarely overlap), so
  the 14% commit flush is attacked at its cause. First answer, with file:line: why does each
  restore request checkpoint, when journal-replaces-wal made the journal the WAL? If an
  acknowledged write is durable through the log, the per-request checkpoint is redundant and the
  group's own checkpoint schedule covers the index; that change is a durability change: a design
  note and the lead's check before building, with a crash test that every acknowledged write
  survives replay. Releasing the turn before `checkpoint()` is not built until B2's three hazards
  (shard.cc:674 `modified`, pool.h:219 `committed_`, :647 the single `commit_flight_`) each have a
  fix and a test.
- Lead, 2026-12-23 (S7 design check, approved with conditions): a RESTORE without `?commit` ends
  without its checkpoint and leaves it to the autocommit, so every write, PUT or RESTORE, is
  acknowledged at the log's durability and `?commit` is the one opt-in to a checkpoint. Conditions:
  1. The note states per platform what the log's sync gives an acknowledged write (macOS plain
     syncs with F_BARRIERFSYNC, the checkpoint with F_FULLFSYNC; Linux and FreeBSD fdatasync), so
     the durability change against today's RESTORE is stated honestly, not argued away.
  2. The crash test is a power-loss model that drops unsynced writes (faultlab's faultfs), not only
     SIGKILL, which the page cache survives: every acknowledged document is there at its version
     after reopen, at ack=none and ack=quorum; the mutant skips replay past the checkpoint.
  3. A failed RESTORE still answers its error; what it wrote is replayed or rolled back as a PUT's.
  Build it on the branch now; src/server/search_views.cc joins the set when query-floor-wiki,
  which holds it, lands or releases it. The note lands in docs/design with the T4 rows.
- Lead, 2026-12-23 (T4 measured, reverted): the speculative encode before the turn gains 1.006x
  docs/s on C-logs (job ending a6dd25; CPU per document 1.005, peak memory 0.989) and 1.031x on
  C-wiki (041a4a) at 7.8% more CPU per document and 2.3% more peak memory: the load is bound by
  request latency, and redone encodes on misses cost CPU. Per-index CPU decides (many-indexes
  workload), so T4's code is reverted on the branch; its rows stay in docs/perf as a measured
  loser. S7 (drop the per-RESTORE checkpoint) is the next step.
- Lead, 2026-12-23 (S7 files and sync): search_views.cc (query-floor-wiki never changed it),
  src/database/handler.*, src/cluster/groups.* (`set_journal_io`, a test seam) and CMakeLists.txt
  (faultlab) join the set. S7's crash test: full flush and Linux syncs keep all 250 acknowledged
  writes past the checkpoint at both ack levels; macOS plain keeps 0 of 250 with the checkpoint
  whole. That is the journal's barrier ordering every PUT already has under D10 (owner), so a
  RESTORE now answers like a PUT; the full-flush switch is the durable choice on macOS.
- Lead, 2026-12-23 (S7 memory): land S7 as measured. Its peak rise (1.335 C-logs, 1.114 C-wiki) is a
  transient in the first 0.30-0.35 s, before the first pressure checkpoint, bounded by the group log's
  existing pressure point (8 MiB placed or 32,768 entries per shard, shared with PUT), so it scales
  with shards written at once, not with a RESTORE's size; steady state is ~80 MiB against T3's 95-100.
  A lower point trades the throughput back (probe 68add0d80: C-wiki 0.907 docs/s at 2 MiB). A strata
  budget that releases the write buffer without a checkpoint is a hunt row, not this quest.

Lead, 2026-12-23 (converge): split A3 into indexing-allocations.

- Lead, 2026-12-23 (A5, A6, CI): A5 means its text. Master already writes different shards at once,
  one child per shard (handler.cc:3349-3397), and the two-shard crash arm, TSan and the
  one-child mutant prove it. The design's S5 pipelining is not this quest's: it becomes a hunt row.
  harness/async_allowlist.tsv joins the file set for `seam_tap_mtx`'s row (shard.cc:1620, test-only,
  WorkPool worker). A6's Linux half runs on document-gate's qemu VM (D105) with
  memory-floor-linux's job.sh, after the landing code is fixed. The TSan crash-test abort (strata
  `owner_break`, plain_macos ack=none, 1 of 4 CI runs) blocks landing until its stack is read and
  attributed.

Lead, 2026-12-23 (converge): split A6 into indexing-table.

## May land early

Behavior-preserving steps with identical output and their own before/after (a step that is slower is reverted, not landed).

## Tasks

T1 Profile master: CPU per phase, allocations per site, pool lanes, both corpora, macOS (Linux in our VM for the lane question); a ranked list of steps with expected gains (performance, strong, high).
T2 onward: the ranked steps, one at a time, each with identity and a before/after.
- Lead, 2026-12-24: T4's mutants 261223-181906-1e871d and -7b3f9e are dropped from A4: they mutate T4's speculation, removed by T4's revert (Xapiand:16104062e); M2's pass was vacuous (its guard matched shard.cc:1555), not a survivor. A5 reads as written: different shards write concurrently with one shard's order, durability and commit row unchanged. Design S5 (pipelining one shard's chain past the quorum wait) is a separate mechanism, not this quest. C2 stays blocking until its CI TSan abort (owner_break, owner.hh:55) is root-caused from the CI stack.
- Lead, 2026-12-24: C2 is root-caused as master's (job journal Xapiand:0f4a2107d): a shutdown close chore runs while a group's ack=none applies still read off the lease (shard_group.cc:386 vs pool.cc:1882); 6 of 6 old-shape runs break at master, 2 of 53 at the branch. Filed as quest shutdown-applies-race. C2 stops blocking this quest: it is confirmed by that root cause, not by a fix here.
