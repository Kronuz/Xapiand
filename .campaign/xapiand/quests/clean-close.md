# clean-close: A clean shard's close costs no commit

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status clean-close`.

## Outcome

Closing a shard that holds nothing uncommitted writes nothing and syncs nothing: no commit, no
fsync. Only a shard with uncommitted state commits on close, as now. A node's graceful stop then
costs time in proportion to the shards with pending writes, not to every open shard. Today Stop 3
closes each catalog partition's shards one at a time (pool.cc:732 builds the catalog executor
with `work_pool_executor(*work_pool_, 1)`), and each close commits and fsyncs even when the
shard is clean. A t10 node with about 70 indexes × 5 shards then overran the stop's 35 s join
bound and exited 75 after 66.3 s (arm64-flakes, probe 261201-064221-aa8d90). The same per-close
cost applies to every catalog eviction, which matters at millions of indexes per host.

## Acceptance criteria

- A1 A close of a clean shard writes nothing: a test counts commits and syncs (or the engine's
  revision and the directory's mtime) across closing a shard that was opened and only read, and
  across one whose writes were all committed; zero for both. A fails-without job with the old
  close fails it.
- A2 Nothing is lost: a shard with each kind of uncommitted state (documents added, replaced or
  deleted; schema or settings changed; a write accepted with ack=none and not yet applied) still
  commits on close, and a kill -9 right after the close returns reopens with that state. A
  mutant that treats any of those as clean fails a test.
- A3 The stop is bounded by pending work: t10's node (about 70 indexes × 5 shards, all clean at
  the stop) stops gracefully with exit 0 in well under the 35 s bound, with the stop's phases
  timed in the log before and after, at named commits: six `SCENARIO=stop` t10 runs at the head
  (no flood) exit 0 inside the bound. t10 passing under the flood is arm64-flakes' A2 (D222).
- A4 [artifact] docs/mechanisms/clean-close.md: what "clean" means (the predicate and why it is
  complete), what a close does in each case, and the stop's cost model.

## Contracts

None outside the process. The commit a close performs keeps its current durability contract for
any shard that is not clean.

## Decisions

- Lead (2026-12-01): fix the cause (a pointless commit and fsync per clean close) rather than
  widening the catalog executor (arm64-flakes' option 1). Widening the executor parallelizes
  work that need not happen; revisit it only if A3's measurement with dirty shards at the stop
  still overruns, with numbers.
- Lead: `ShardEndpoint`'s `engine_->dirty()` means "needs a refresh", which isn't necessarily
  "holds uncommitted state". The contributor names the predicate the close uses and proves it
  complete (A2).

- Lead (2026-12-01): tests/test_pool.cc moves to `cluster` for its journal-pin fix (test_pool's refusal text at cf2bebb); clean-close's branch already changes it (137 lines), so the file returns to this quest when `cluster` lands, before any clean-close landing.

- Lead (2026-12-01): src/database/pool.* and shard_group.* move to `cluster` for B35 (B4, the pool's
  create and delete through the root); clean-close's branch hasn't changed them. They return when
  `cluster` lands; clean-close rebases on that.

- Lead (2026-12-01): src/database/shard.* moves to `cluster` (B41: the group host's open path);
  clean-close's branch hasn't changed it. It returns when `cluster` lands; clean-close rebases on that.

- Lead (2026-12-06), on the note's two gaps (Xapiand:16cec668f, (b) "What the landed form leaves"): option 1 for
  gap 2 (consensus closes over the initialization record when it is the options' own; a founding override keeps
  the release), in one consensus change with gap 1 (`Driver::close(id, Close mode)` carried to `close_store`).
  Asked of Detent's lead; strata's `group::close(mode)` and `close_blocking(mode)` follow in this campaign once
  consensus lands. Option 2 is rejected (a per-create cost the many-indexes workload pays on every create);
  option 3 leaves F1's class open for t10's shape. The design re-check runs on Detent's answer.

Lead, 2026-12-15 (converge): ruling: No open finding: design APPROVE at 16cec668f, durability accepted at 7a88800e20cf. It waits only on after=cluster; at cluster's landing it merges main and lands on its gates.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-17 (converge): ruling: D222 (architecture Xapiand:679d41ad5): land at fdf5f0215 on A1, A2, A4 and A3's stop bound after one evidence-only round (A1/A2, exit and status tests, six SCENARIO=stop t10 runs); t10 under the flood is pre-existing (base 2/6, head 1/6) and arm64-flakes' A2.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

None.

## Tasks

- T1 The predicate, the clean close, A1-A4 (files above; implementation, strong, high).

- Lead (2026-12-07), on T1's files (journal Xapiand:0815dde68): option 3, built ahead. Every file T1 needs (the pins in
  CMakeLists.txt, shard.cc's close_group, shard_group's commit_closes, pool.cc's Stop 3, tests/test_pool.cc) is
  cluster's, and cluster is changing pool.cc, shard.cc and shard_group now; carving them out would stall D5. Cluster
  moves the same pins anyway (strata 7c6f95e2 with completion 718aa37 and consensus 0951180), and master's next release
  follows cluster-gate (D117), so no user waits on clean-close reaching master first. So clean-close merges cluster's
  branch, builds T1 on it, merges cluster again before each evidence round, and lands right after cluster
  (`after=cluster`); its file set gains those files then. Cluster's contributors keep Stop 3 and commit_closes' shape.
- Lead: strata dropping RoleChanged (group.hh:87) is accepted and named for now: under the lazy NoOp a killed upload's
  staging file lingers until the group's first write, a disk cost with no data at risk. The forward is a strata
  follow-up after strata-refound-build releases group.hh (hunt.md).
