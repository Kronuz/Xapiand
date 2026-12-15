# cluster review: design

## Converge 2 design check (Commit: Xapiand:0e4476988)

Commit: Xapiand:0e4476988 (quest/xapiand/cluster; the "Second converge decision" in quests/cluster.md)
Verdict: CHANGES
Date: 2026-12-14

A design check before code. It reviews the two rulings against the code they cite. The direction of both
rulings is right. Neither one, as written, closes its class, and ruling 1 names a type that does not build
on two of our three platforms.

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| C1 | yes | defect | **Ruling 1's named mechanism does not build with libc++ and is a lock on every request elsewhere.** With libc++, `std::atomic<std::shared_ptr<T>>` does not exist: `__cpp_lib_atomic_shared_ptr` is undefined under Apple clang 17 and Homebrew LLVM 23 (probe `.scratch/xapiand/review-cluster-design/run.sh`, run on this host). That covers macOS, and FreeBSD (its base libc++) by inference. The libc++ fallback, `std::atomic_load(shared_ptr*)`, is deprecated in C++20 and runs under a hashed global mutex (`atomic_is_lock_free` = 0, same probe). libstdc++'s `atomic<shared_ptr>` is not lock-free either: it spins on a lock bit and then does a refcount RMW. `root()` sits on every request's path (`serving()` for ask, route, route_stream, up and replace_attributes, server.cc:677-679, :776-833), so each request and each cluster ask would pay a lock plus a contended RMW on one cache line. An RCU or epoch scheme costs less, but it is not needed either (see the sound shape below). |
| C2 | yes | defect | **Keeping the old node's memory alive does not close place_index's window, and the closed node's in-flight placements outlive every root reader.** (a) `open_port` must stop the closed node before the open one starts on the same root replica (server.cc:573-583). `Node::stop` → `unbind` resets `shard_map_`, `membership_` and the rest (node.cc:526-533). A held, stopped Node therefore has a null `shard_map_`, and place_index's posted lambda calls `node->membership()` and `node->shard_map()` (server.cc:658-661; node.h:163, :168): a null dereference in place of the use-after-free. (b) The request thread dereferences the node before the post, in `node->groups()` (server.cc:658). (c) A closed-node placement keeps running after its reader returns. A local found ends on the pool's control loop and posts `heard` to `home_` with the ShardMap's `this` (shard_map.cc:936-937). `found_here`'s continuation calls `this->found_here` from the thread that answers (:922). The backoff timer captures `this` too (:946-947). `Node::unbind` drains the groups loops only (node.cc:498-525) and never waits for the pool's detached found. So a token create during a closed node's index create frees the ShardMap under those continuations. No published-view shape closes (c): the root view has no reader left by then, and the work is still running. This is N26's class, and it is reachable at `open_port`. |
| C3 | yes | defect | **A wrapper at `PoolReplicas::answer` alone closes N24, not the class.** `run_detached` behaves two ways. Its inline path catches `...` and logs (pool.cc:1970-1975). Its posted path wraps the task in `counted`, which has no catch (pool.cc:1897-1901), and goes to `Host::spawn`'s terminate (host.h:101-103). `control::Tasks::counted` catches everything (control_plane.h:85-93). The sweep found this class at five sites in a row (reconcile, wake_index, met, the nudge leave, N24), each one a caller that had to remember. Putting the catch-all in `run_detached`'s `counted`, logging as its inline path does, covers ClusterSchemas, PoolReplicas, reconcile, wake_index, met, autocommit_and_rearm and every future caller in one place. `answer`'s `catch (...)` stays: it is the one place a replica call is answered `internal`. Most of these failures are operational, not bugs (`engine::Error` for a corrupt, busy or closed index), so they are logged, not fatal. |
| C4 | no | gap | `Host::spawn` keeping its terminate is right. After C3, its only two callers (control_plane.h:62 and pool.cc:1913) both catch everything, so the terminate guards only a future direct caller that skips both, which is a bug and should be loud. |
| C5 | no | gap | Detached roots that stay outside the wrapper after C3: the `task::spawn` completion at membership_node.cc:561 catches `Refused` and `std::exception` only, and node.cc's writer posts (:175, :237, :254, :371, :393, :455) catch `std::exception` only. The sweep argued they never reach engine code; no run shows it. Each is a one-word change to `...`. Outside the cluster quest: `Detached` (pool.cc:551-557) terminates on any exception at catalog shutdown (:1866). |
| C6 | no | gap | `catch (...)` also turns `task::cancelled` into `internal`. A found destroyed unrun at teardown (the host's roots) is never answered, so its peer waits out its deadline. That is acceptable at shutdown, and worth a line in the wrapper's comment. |
| C7 | no | nit | The two rulings depend on each other. `open_port`'s wait for in-flight placements (C2) ends only if every local found answers, and only ruling 2 guarantees that. Land ruling 2 first in the round, and bound the wait anyway. |

**1. Ruling 1, the cheapest sound shape.** The two nodes have different lifetimes, and each needs its own
grace period. One published word covers both.

- *The word.* Keep `std::atomic<Node*>`, but put the state in the word: a tag bit for `own` (Node is at
  least 8-aligned). An equivalent is `std::atomic<const RootView*>`, where each view is immutable and never
  freed before `~Server`. There are at most two per process, because `open_port` runs only while `closed`
  (server.cc:373). `root()` is one acquire load and never dereferences the node. That closes N25. Without
  `keep`, `own` returns no node pointer at all, so no caller can use the closed node outside the hold.
- *The open node.* Its grace period stays the drain-before-unbind contract: `quiesce` clears the word, and
  `join()` drains requests and detached tasks before `unbind` (manager.cc:1400-1404). Every open-path reader
  holds a raw `Node*` across `co_await` (shards, record, read, tombstones, ask, route, route_stream,
  replace_attributes), and that is sound under this contract. A refcounted view would add an RMW to each of
  those reads and gain nothing.
- *The closed node.* Its only users outside the swap's shared hold are `root()` (fixed by the tag) and
  `place_index`. `place_index` posts to the groups host's `io(0)` through `options.groups`, with no node
  dereference on the request thread, and resolves `root()` on the home loop. An `own` resolution counts
  the placement as in flight there, until its `done`. `open_port` clears the word, waits for that count to
  reach 0, then stops and frees the node. The wait is bounded: on timeout it re-publishes the closed view
  and refuses the token with 503, as `moves.hold()` refuses a schema write that does not end
  (server.cc:551-552). The hold, the home-loop drain inside `Node::unbind`, and the count together form the
  grace period. The cleanest way to build it is one hold: fold the placement count into `SchemaMoves`' hold
  rather than add a second gate.
- *Readers that still need a raw pointer:* all the open-path coroutines above, by the drain contract;
  `place_index`'s home-loop body, by the count; and `at_node` under `keep`. No other reader uses the node.

**2. Ruling 2.** One catch-all closes the sweep's class only if it sits where every detached pool task
passes, which is `run_detached` (C3). `answer`'s `catch (...)` is still needed so a failure answers the
caller. Keep `Host::spawn`'s terminate (C4). After C3, the detached roots outside the wrapper are those in
C5. The sweep's other paths each catch `...` themselves: Tasks, work-pool chores, the search parts'
completion at node.cc:290-309, and write_route.

**3. What the one implementation round must include,** so the next re-check checks closure only. Each case
must fail without its fix, under ASan where a lifetime is involved:

1. N25: a seam in `root()` between the load and the decision parks a reader while a token create replaces
   the closed node. With the fix, the reader answers `own` or `unknown` and ASan is clean. Mutant: derive the
   state from `node->closed()` again → ASan use-after-free.
2. place_index: a seam between place_index's resolution and its use of the node, with a token create
   finishing in between. With the fix, the placement answers `unknown` (503) or completes before the swap.
   Mutant: capture the raw node on the request thread (today's server.cc:651-661) → ASan, or a null
   `shard_map_`.
3. A placement in flight across `open_port`: a closed node's index create whose local found is held (a
   `found_step` seam), and a token create issued meanwhile. With the fix, the token waits for the found,
   or refuses 503 at the bound, then opens, and the PUT gets its answer. Mutant: `open_port` without the
   wait → ASan in ShardMap's `heard` (shard_map.cc:936-937).
4. N24: one case over found, join and leave, each step throwing an `engine::Error` (for leave, a
   `drop_local` failure other than `not_found`). Each answers `internal` and the process lives. Mutant:
   `answer` catching `std::exception` only → SIGABRT.
5. C3: a `run_detached` task that throws `engine::Error` on the posted path is logged, the process lives,
   and the pool's detached count returns to 0. Mutant: `counted` without the catch → SIGABRT. This also
   carries N27's wake_index gap.
6. The two rulings' docs: a how-it-works note on the root view and its two grace periods, and one on the
   detached-answer wrapper.
7. The rerun of the parity copies and the cluster check at the fixed commit, as the eighth re-check
   requires.

**Evidence relied on.** The code at Xapiand:0e4476988 and the eighth re-check's file:line chains, which I
re-read at the lines cited above. No campaign job.

**What I checked myself.** `.scratch/xapiand/review-cluster-design/run.sh` (with `CXX=...` to pick a
compiler) shows that `__cpp_lib_atomic_shared_ptr` is undefined and that `atomic_is_lock_free(shared_ptr*)`
is 0, under Apple clang 17.0.0 and Homebrew clang 23.1.2 with libc++. It is a one-second local compile, not
a job.

**Not run.** libstdc++ on Linux: from its documented `_Sp_atomic` design, not a run. FreeBSD: inferred from
libc++. C2(c)'s race: shown from file:line, not with a run; test 3 is its proof. This file did not exist
before, so this section starts it. Session: a subagent of the lead, not titled
`xapiand · reviewer cluster design`.
