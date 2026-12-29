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

## Converge ruling check

Commit: Xapiand:4d3372c19 (code at Xapiand:f1e97a1f0; round 94 is uncommitted in the worktree, and I read only its
deadline.h diff for the intended shape)
Verdict: CHANGES
Date: 2026-12-15

Scope: the ruling of 2026-12-15 (deadline sourcing), against converge decisions 1-3, the twelfth and thirteenth
re-checks, deadline.h and the DatabaseHandler constructors. Round 94's code is not reviewed here.

**1. Does the one rule end the class? Not as written.** The rule is right in kind: it puts the time source in the
signature, so the compiler lists the sites. Round 93 shows this works for DatabaseHandler. But the ruling says "every
API that waits", and at this head several waiting APIs still take no bound and make their own `now + lookup_budget`:
- `IndexRecords::record_index`, `read_index` and `drop_index` (shard_map.cc:653, :665, :685, each `blocking(...,
  now + lookup_budget)` plus `late_answer`), and `ShardMap::lookup` (shard_map.cc:300).
- Two of them run inside a request:
  - A write's placement (manager.cc:1780, which carries the request's deadline) founds each replica through
    `found_at`. The RPC is served at manager.cc:306 by `DatabasePool::found_replica`, whose `read_index`
    (pool.cc:1284) waits a fresh 6 s. The node that serves it can keep working after the requester's deadline has
    passed. This is R1's serving-node leg (blocking in the thirteenth re-check) on a different call.
  - A create-open of a missing directory calls `found(path)` (pool.cc:799), which then calls
    `read_index`/`record_index` (pool.cc:1063, :1071) with a fresh 6 s.
  - `drop_record` (pool.cc:1763, from index_delete.cc:401) is N-b's class, which the tenth re-check accepted as
    non-blocking.
- The other hits are outside the class: the control socket's 5 s (server.cc:371), register_indexes' 30 s at start
  (manager.cc:1252), the pool's registration read (pool.cc:1951), move_schemas (server.cc:582-588), identity, and the
  engine's slices. replica_list has no timed wait. schemas_lru.cc:1224 is a debug print.
- `ShardEndpoint::take_turn` (pool.cc:370) waits `turn_timeout_` on every request's writable checkout. That is a local
  lock wait answering `busy`, not a cluster time source. The rule should say "every cluster wait" so this wait is not
  pulled in by accident.

Request-deadline's A4 ("no fixed or fresh bound on any request path", with a grep table) already owns these sites. So
the fix is the ruling's text, not more cluster rounds: name them as moved to request-deadline, the way the ruling moves
`resolve_index_endpoints` to A6, or close them in round 94. Otherwise the next re-check finds an instance of "the
class" that the ruling claims closed, and the converge count runs again.

**2. Moving `resolve_index_endpoints` to request-deadline A6: safe.** I re-read the thirteenth re-check's list of
callers against the head. Every request-path caller passes a deadline. The callers that pass none resolve a
node-local `.xapiand/indexes` (manager.cc:1757-1763 never reads the deadline), run only when `own`, or are background
or command-line work. There is one residual risk: until A6 lands, a new request-path caller compiles without a bound.
A6's required `WaitBound` closes that. A6 names two sources (`deadline_of(request)`, `unrequested`). It should name
whatever set this check settles on (item 3).

**3. The three sources: right in principle, but `each` is not "a fresh budget per relayed part".**
- `deadline_of(request)` and `cluster::unrequested` are the right sources.
- A fresh `request_budget` per relayed part is sound for a stream with no single client deadline (RESTORE, bulk, N-e):
  the relayer stops waiting for a part at 8 s, and the client's contract is per part. It is sound only if the node
  serving that part is bounded by the same part deadline. A relayed part arrives at its serving node as a request of
  its own (`relayed(*hreq)`). So `deadline_of(request)` at that node already is the part's fresh budget: its arrival
  plus 8 s, about the relayer's deadline plus transit. Request-deadline's A3 (carrying the forwarder's deadline) later
  tightens it to the relayer's exact instant.
- The mechanism at this head, and round 94's documented use of it, is `WaitBound::each(budget)` (deadline.h at head,
  `each`; round 94's comment: "`each`, a restore's stream"). `each` gives 8 s to each wait from that wait's own start.
  It is a bound per wait, not per part. A serving part's DocIndexer that waits in sequence (schema read, schema save,
  placement) can take k x 8 s against a relayer that gave it 8 s, the same work-outlives-requester shape as R1. It is
  also a fourth source that a call site makes itself: `each` is public with any duration, and the time-point
  constructor takes any `time_point`, explicit or not. So "no self-made bound" rests on grep, not on the type.
- Shape I recommend:
  - The serving side of a relayed part takes `deadline_of(request)`.
  - restore_routed's per-id reads at the relayer take a time point made once per part (`now + request_budget` where
    the part starts, the same instant the relay at search_views.cc:2148 uses), not `each`.
  - `WaitBound`'s constructors become private. The only ways to get one are `bound_of(request)`, one named
    per-part factory and `cluster::unrequested`. `each` stays internal to `unrequested`.

  Then the compiler, not a grep, enforces "no self-made bound".

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| C1 | yes | design | The ruling claims every waiting API takes a required bound. `IndexRecords::{record_index, read_index, drop_index}` and `ShardMap::lookup` still make a fresh `lookup_budget`. A write's placement reaches `read_index` through `found_replica` (manager.cc:306 → pool.cc:1284), and a create-open reaches it through `found` (pool.cc:799 → :1063/:1071). | shard_map.cc:300, :653, :665, :685; pool.cc:799, :1063, :1071, :1284, :1763; manager.cc:306, :1780 | Amend the ruling: name these sites as moved to request-deadline A4 (with N-b), or close them in round 94. Either way the class's boundary is a list, not "every API". | deadline sourcing | no (pre-existing; the ruling's scope) |
| C2 | yes | design | "A fresh request_budget per relayed part" is implemented as `WaitBound::each`, which bounds each wait and not the part. A part's sequential waits at its serving node can outlast the relayer's 8 s several times over. `each` and the public time-point constructor also let any site make its own bound, so the rule is not type-enforced. | deadline.h `WaitBound::each` and its constructor (head); round 94's deadline.h comment and search_views.cc restore sites (working tree) | Serving side: `deadline_of(request)` (a relayed part is its own request). Relayer: one time point per part. Make `WaitBound`'s constructors private and offer `bound_of(request)`, one per-part factory and `unrequested`; `each` becomes internal. | deadline sourcing | no (round 94 in progress; R1's suggested fix) |
| C3 | no | doc | Request-deadline A6 names two sources. The ruling names three. | request-deadline.md:42-45 | Align A6 with the set C2 settles on. | deadline sourcing | no |
| C4 | no | scope | `take_turn`'s `turn_timeout_` wait on every writable checkout is outside any `WaitBound`. It is a local lock wait answering `busy`, correctly outside the class, but "every API that waits" includes it. | pool.cc:370 | Word the rule as "every cluster wait". | n/a | no |

**Not run.** These are all grep and file:line readings at Xapiand:4d3372c19. I made no process probe of C1's
placement leg. Its reachability is the call chain cited (manager.cc:1780 → found_at → manager.cc:306 →
pool.cc:1284), not a run. The ruling's fix is a text change or a move to request-deadline, which needs no run.
Session: a subagent of the lead, not titled `xapiand · reviewer cluster design`.

## Converge ruling re-check

Commit: Xapiand:4d3372c19 (code at Xapiand:f1e97a1f0). This checks the re-ruling of 2026-12-15 ("Deadline sourcing
closes by type"), which comes before any code.
Verdict: CHANGES
Date: 2026-12-15

The re-ruling closes C2, C3 and C4 as written. Private constructors, `each` removed, a per-part point made once at the
relayer, take_turn out of the class, and A6 using the same sources together make "no self-made bound" a compile
error.

C1 still has one gap: an RPC entry has no source. The placement's found reaches another node as an RPC. Its route is
shard_map.cc `found_at` → manager.cc:306 `found_step` → pool.cc:1263 `found_replica` → :1284 `read_index`. The
ruling's three makers do not fit that serving side:
- `bound_of(request)` needs an HTTP `Request`.
- `part_of` is made only at the relayer.
- `unrequested` is for work off request paths only.

`FoundRequest` carries no deadline (rpc_methods.h:286-293). So the next round can do one of two things, and neither is
right:
1. Pass `unrequested`, which is 30 s, longer than today's 6 s.
2. Add a maker the ruling does not list.

Converge decision 3 already names the spot ("created where a request arrives (HTTP handler or RPC entry)"). The ruling
needs a fourth maker for it. Two shapes would work:
- The deadline travels in the RPC: `FoundRequest` gains the remaining budget, and the serving node calls
  `bound_of(rpc request)`. This is request-deadline A3's shape for forwards.
- A fresh `request_budget` from the RPC's arrival, which is the same shape as a relayed part.

I recommend the first, because the requester's deadline then bounds the serving node as well. The local `node ==
self_` leg (`local->found`) is a call inside the same process and can pass the caller's bound directly. I found no
other cluster RPC handler that reaches an `IndexRecords` wait. In pool.cc the only RPC-served caller is
`found_replica`.

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| E1 | yes | design | The ruling has no bound source for a cluster wait served from an RPC. found_replica's `read_index` at a remote holder is on a request's placement path, but none of `bound_of(request)`, `part_of` or `unrequested` legitimately applies there, and `FoundRequest` carries no deadline. | manager.cc:306; pool.cc:1263, :1284; rpc_methods.h:286-293; quests/cluster.md converge decision 3 ("HTTP handler or RPC entry") | Add an RPC-entry maker: the remaining budget carried in `FoundRequest`, read by `bound_of(rpc request)` (recommended, A3's shape), or a fresh `request_budget` from the RPC's arrival. Test: a placement whose remote found finds no root leader is answered by the placing request's deadline, with a fails-without using `unrequested`. | deadline sourcing | no (pre-existing; the ruling's maker set) |
| E2 | no | note | With `each` gone, `unrequested` still needs to mean "30 s from each wait's start", because a single constant cannot hold a time point. It stays a private mode of `WaitBound`, not something callers can build. | deadline.h `unrequested` | State it in the mechanism note. | deadline sourcing | no |
| E3 | no | note | Under a required bound, a DELETE's `drop_record` (index_delete.cc:401) takes `bound_of(request)` when it runs inline and `unrequested` when it resumes from its intent. That is N-b's split, which the next round's table should show. | index_delete.cc:401; pool.cc:1763 | A row in the call-site table. | deadline sourcing | no |

**Not run.** These readings are all at file:line. Session: a subagent of the lead, not titled `xapiand · reviewer
cluster design`.

## Converge ruling third check

Commit: Xapiand:4d3372c19 (code at Xapiand:f1e97a1f0). This checks the third re-ruling of 2026-12-15, which names four
makers. No code has been written for it yet.
Verdict: APPROVE
Date: 2026-12-15

The third re-ruling closes E1-E3. Four makers now cover every entry a cluster wait can sit behind, and none overlaps
another:
- `bound_of(request)` is for HTTP entries.
- `rpc_entry()` is for RPC entries.
- `part_of` is for the relayer's parts.
- `unrequested` is for work with no request.

The constructors are private and `each` is gone, so the compiler rejects a self-made bound. `rpc_entry()` gives
found_replica's `read_index` 8 s from the RPC's arrival. The placing request reads a timeout as unknown, and the found
is retry-safe (a held live marker is placed again without a read, pool.cc:1272-1278). So the work outlasts its
requester by at most one budget, the same shape N-e accepted for parts, until request-deadline A3 carries the
remaining budget over the wire. I find no remaining site.

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| F1 | no | design | `rpc_entry()` takes no argument, so any site can call it to get a fresh 8 s. That is a self-made bound with a name on it. | the ruling's maker list | Optional: have it take the RPC's arrival context (the handler's request or its arrival time), so only an RPC handler can make one. Or list its callers in the call-site table, with a grep gate. | deadline sourcing | no |
| F2 | no | note | At the serving node, found_replica's record read goes from 6 s (`lookup_budget`) to 8 s (`request_budget`). | pool.cc:1284; shard_map.cc:665 | None. It is bounded and documented in the table. | deadline sourcing | no |

**Not run.** These readings are against the ruling text and the file:line cited. Session: a subagent of the lead, not
titled `xapiand · reviewer cluster design`.

## Converge ruling fourth check

Commit: Xapiand:8e0ee6fac (D210; code at Xapiand:96f2048c2)
Verdict: CHANGES
Date: 2026-12-15

D210 is the right shape: one rule for every wait, local or cluster, checked by a grep gate rather than by the next
review. D1, G1 and the CI scope are sound (below). But the rule as written does not yet name every wait a request
reaches. I found three misses at 96f2048c2, and the gate has no stated definition, so it cannot be checked.

**1. The extended rule: three waits it misses, and a gate with no definition.** I grepped `co_await *`, `wait`,
`wait_for`, `wait_until`, condition variables, semaphores, `take_turn`, pins, `SingleFlight` and `read_applied` in
src.
- W1, consensus reads with no bound. `ShardEndpoint::caught_up` (pool.cc:399-403) calls `::caught_up`
  (shard_group.cc:1069-1075), which runs `group.read_applied` with no token. read_applied is a quorum probe
  (`driver().read(id, token)`, consensus driver.h:483). Three request paths reach it:
  - every read with read=linearizable (shard.cc:1236);
  - the refresh at shard.cc:1608;
  - the next turn holder after an ack=none write (pool.cc:390-391, set at shard.cc:901, 1463, 1496).
  This is a cluster wait outside WaitBound, so the type's closure in the fourteenth re-check did not cover it. The
  driver already takes a token, so the fix is cheap: `caught_up(token)` from the request's bound.
- W2, `unrequested` work run inline for a request.
  - Every first resolve of an index joins `settings_loads.run` with no token (index_resolver_lru.cc:650).
  - The flight's leader runs `load_settings`, whose DatabaseHandler is `cluster::unrequested` (index_resolver_lru.cc:326).
  - `save_shards` does the same on a PUT that places shards (index_resolver_lru.cc:186; called at :224, :264).
  - An unrequested pin arms no deadline (pool.cc:2006), so a held `.xapiand/indexes` open blocks these requests
    without bound. take_turn under them gives 30 s.

  The comment "no wait takes this bound" holds for cluster waits only. Under the extended rule these local waits
  count. D208's shape fixes it: the load stays unrequested shared work, and each requester, leader or joiner, waits
  under its own token. Or D210 names these sites as an exclusion and gives the reason.
- W3, the wide-search pin budget. `wide_search::Pins::take` passes its token to the line lock, but once at the head
  it awaits `room` with no token (wide_search.cc:56-65). The token is also empty when `budget` is null
  (handler.cc:1593). The head then waits as long as other requests' batches hold pins.
- W4, the gate has no definition. "A grep gate lists request-reachable waits" does not say what the gate matches or
  what it excludes. The gate needs both lists:
  - It matches: `task::event` awaits, `async_mutex::lock`, condition-variable waits, SingleFlight joins, catalog
    pins, `read_applied` and driver calls, and RPC deadlines built as time points (`now() +`; N1's shape).
  - It excludes, by a stated criterion: waits whose holder does only bounded local CPU and I/O. That covers the
    ReplicaList writer's condition variable (replica_list.cc:410, 453), `run_blocking` off the loop
    (shard_group.cc:760), and shutdown (pool.cc:1843, 2179; shutdown_wait.h).

  Each match must carry a WaitBound or a token made from one, or a row in the exclusion list. The same applies to
  take_turn: "bounded" must mean `min(turn_timeout, the request's deadline)`. Today it is bounded by DB_TIMEOUT, 30 s
  (pool.cc:370, pool.h:78), and two callers pass no cancel token (shard.cc:681, 691). As worded, today's code
  already meets "pool take_turn bounded".

**2. D1: sound, and better than a bounded retry of the record step.** The intent model already treats an `index.`
intent as work that any finisher completes:
- A start's `finish` resumes it (index-delete.md "The delete intent").
- Every step takes "not found" as done.
- A crash at any step leaves the intent for the next start.

Finishing detached with `unrequested` is the same finisher run sooner. It matches D208: the shared work is
unrequested, and the requester waits under its own bound. A 504 at the deadline tells the truth: the outcome is
unknown, and a retry answers 204.

The alternative, a record step with its own fresh bounded retry run inline, is a self-made bound on a request path.
The WaitBound class forbids that, and the request would answer past its deadline. Two conditions for the build:
1. The gate's exclusive hold moves into the detached task (as `run_detached` does for `met`, index_delete.cc:754).
   Requests on the path then wait at the gate, and under G1 they answer 503 Retry-After until the delete ends.
2. "Never 503 after files are gone" covers every failure once `dropping` is set, not only the record step:
   - a later key's `drop_local` (index_delete.cc:385);
   - the settings deletion.

   Any of these answers 504, or 500, with the intent kept.

The residual risk: if the detached finish fails too, it follows `finish`'s policy. It logs, keeps the intent and
releases the gate. GET then answers the settings with no data until a retry or the next start (non-blocking DN1).

**3. G1: safe to undo, if the undo mirrors `release`.**
- `write`, `enter` and `pass` change no count before they acquire (index_delete.cc:111-145, 193-210). A cancelled
  waiter only drops its shared event.
- `remove` raises `removers` and `removes_` before it waits (:160-164) and sets `removing` only at acquisition,
  under `mtx_` (:170-174). A cancelled remove that never acquired must do four things under `mtx_`:
  1. Decrement `removers`.
  2. Decrement `removes_`.
  3. Take `changed(e)` and set it after unlocking. `write` and `pass` wait on `removers == 0`, so without the wake
     they sleep to their own deadlines and answer a false 503.
  4. Erase the entry if it is idle. Otherwise `size()`'s invariant breaks: an entry exists only while its path is
     held or awaited.

  D210 says "undoing its counts" but omits the wake. The fails-without test should be a PUT waiting behind a
  cancelled remove that proceeds at once, not at its own deadline.

A 503 never follows a committed tombstone. The coordinator's own leave runs inside nudge, which catches every
failure (index_delete.cc:653-657), and a peer's 503 is only logged (:667-669). A single-node `drop_here` takes the
gate before its intent (:576), so a 503 there has done nothing.

G1 also adds an event to the gate's state machine. The table in index-delete.md "The index gate" gains a column,
"a waiting delete's wait ends (deadline or cancel)": draining(n) goes back to writing(n), and the waiters wake.

**4. CI.**
- C1 is a test bug: test_route.cc:553 writes `world.stall` outside `world.mutex`.
- C2's "used1 exits 0 on SIGTERM (got None)" and root_close_in_flight ("the root leader stops within 15 s") have
  one symptom: a node does not stop within its bound. root_close_in_flight has failed every completed CI since
  round 83, so it is deterministic on that runner, not timing noise. Until the cause is found, treat both as a
  possible stop-path design issue, a close that waits without a bound. Raising the 15 s or the 300 s CTest
  TIMEOUT does not close them. D210 already requires the root cause, so this adds no blocker beyond D210.

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| W1 | yes | design | Consensus read waits (`caught_up` → `read_applied` → `driver().read`) run with no token on request paths: linearizable reads, refresh, and the turn after an ack=none write. D210 and the WaitBound type do not name them. | pool.cc:390-403; shard_group.cc:1069-1075; shard.cc:1236, 1608, 901; consensus driver.h:483 | `caught_up` takes the request's token (from its WaitBound); D210 names it; test: a linearizable read on a group with no quorum answers by its deadline, with a fails-without. | every request wait ends by its bound | "" |
| W2 | yes | design | `unrequested` local work runs inline for requests with no request bound: the settings flight's joiner (no token) and leader (`load_settings`), and `save_shards`. An unrequested pin arms no deadline. | index_resolver_lru.cc:650, :326, :186; pool.cc:2006 | D208's shape: the load stays unrequested, and each requester waits under its own token (pass one to `settings_loads.run`; bound the leader's pin and turn). Or D210 lists these as an exclusion, with the reason. | every request wait ends by its bound | "" |
| W3 | yes | design | `wide_search::Pins::take` waits for room at the head of the line with no token, and its token is empty when `budget` is null. | wide_search.cc:56-65; handler.cc:1593 | Wait for `room` under the token; a wide search always carries a budget. D210 names it. | every request wait ends by its bound | "" |
| W4 | yes | design | The grep gate has no definition: it says neither what it matches nor what it excludes. take_turn's "bounded" is already true at 30 s, so it says nothing about the request's bound. | D210 text; pool.cc:370; pool.h:78; shard.cc:681, 691 | D210 lists the gate's matched primitives and its exclusion criterion (bounded local CPU and I/O only) with the excluded sites. take_turn waits `min(turn_timeout, bound)` with a token at every caller. | every request wait ends by its bound | "" |
| DN1 | no | note | If the detached finish of a D1 delete fails, the index answers GET 200 with its settings and no data until a retry or a restart. | index-delete.md "The delete intent" (`finish` keeps the intent) | Optional: a request that resolves a path with a pending `index.` intent finishes it, as a met tombstone does (index_delete.cc:744). Or keep this and state it in the note. | DELETE inline vs run-to-end | "" |
| GN1 | no | note | The G1 undo must also wake the gate's waiters and erase an idle entry. D210 says only "undoing its counts". | index_delete.cc:160-176, 213-232 | Mirror `release`. Test: a PUT behind a cancelled remove proceeds at once. Add the event's column to the gate table. | gate lifecycle | "" |
| SN1 | no | note | A streamed write extends its RPC deadline by 1 s per MiB, a time point made on a request path. | write_route.cc:540 | Name it in the call-site table, or derive it from the request's bound. | deadline sourcing | "" |
| SN2 | no | note | The schema flights' joiners get no token when `budget` is null. | schemas_lru.cc:549, :801 | Covered by W4's gate. | deadline sourcing | "" |
| CN1 | no | note | C2's SIGTERM miss and root_close_in_flight share one symptom: a node does not stop within its bound. That is deterministic since round 83. | test_cluster_process.py:44, :446; CI 49453413417 onward | Root-cause it before any timeout change; if a close waits without a bound, that is a design fix. | stop latency | unknown |

**Not run.** No jobs. The readings are from code at 96f2048c2 and the consensus and strata headers in .deps. I did not
show W1-W3 with a probe; each is shown by file:line. W1 depends on how long a leader that lost quorum keeps a read
pending, which I did not settle; the fix makes that question moot. Session: a subagent of the lead, not titled
`xapiand · reviewer cluster design`.

## Converge ruling fifth check

Commit: Xapiand:c004115ab (D211, D212; code at Xapiand:ef06dedf2; round 97's Xapiand:5aeb47510 read only to see how
the ruling is instantiated)
Verdict: CHANGES
Date: 2026-12-15

D212 is the right mechanism and the right place for it: the intent says what it deletes. It gives `drop_here`'s
`index.` intent the shape a `leave.` intent already has (index_delete.cc:676-680 at c004115ab, groups from the root
record). One intent shape and one resume rule cover both paths. The ruling has two gaps, though. It names only the
shards' groups, but a resume also deletes the record and the settings documents. And it does not say what a
groupless intent does. Round 97 fills both gaps with rules that can still lose an acknowledged write.

**1. Group identity at intent time, local and on peers.**
- Local (`drop_here`): the key's live marker is read under the exclusive gate (5aeb47510 `DatabasePool::live_group`,
  pool.cc:1041). Creators hold the gate shared, and the pool's resolve refuses a create while a delete holds the
  gate, so the marker is stable from the intent to the first pin.
  - A key with no live marker has nothing to name. Round 97 leaves it out of the intent, so a resume never touches it.
  - In process, its in-memory 0 lets the delete's own drop take what an in-flight open made under the gate. That is
    sound.
- Peers (leave, nudge): the groups come from the root record read at a stamp under the remove gate
  (index_delete.cc:676-680). The tombstone names this node until it acks, so the root refuses to create the path again
  before this leave is done. A kept `leave.` intent cannot meet a later placement's write.
- Re-creation with the same identity: a new local group is a random 63-bit draw (pool.cc:1104), redrawn only against
  groups the host holds. A repeat is a 2^-63 event, not a path. A cluster group comes from a new record's placement,
  which the tombstone blocks until every holder leaves. So group identity is enough for the shards.

**2. A resume racing a live PUT after a post-drop failure with the gate released.** No race at the next start.
`set_journal` claims each pending intent's gate in the manager's constructor, before the loop or any listener
(index-delete.md, "The delete's outcome"). A PUT reaches the path only after that start's finish ends, and then it
meets either no index or its own. In process, nothing resumes the kept intent. A retry DELETE replaces it (the same
`index.<fnv>` name) and names the groups that are live at that moment, so it deletes only what the client is deleting
now.

**3. An old intent with no recorded groups.** It cannot resume safely as "any". Round 97 documents exactly that rule:
"drops whatever is there, record and settings included" (index-delete.md:205-208 at 5aeb47510). The intent cannot
show how it was interrupted:
- A crash-interrupted intent is safe as "any", because the gate was never released.
- An intent kept by a failed finish whose process then served a PUT is D2's exact loss. Master's `finish_holding`
  keeps the intent and releases the gate the same way (master index_delete.cc:350-397, rethrow after a drop).

No tagged release carries `index.` intents (`git tag --contains 84334ce7b` is empty, and alpha.11 is the newest tag).
So only untagged dev builds can leave one, and formats are open until release. The unsealed-intent rule fits a
groupless `index.` key line: one warning, no resume, the file left as it is, and the existing remedy (delete again).
That removes the "0: any" meaning from intents altogether. A `leave.` intent has always recorded groups.

**4. One obvious mechanism, or "keep the path deleting and retry"?** D212 is the simpler one. Holding the path
deleting would add a state to the gate's table: a failed delete that creates answer 503 against and reads answer
404 for. It would also need a retry timer, and every gate waiter would need a bound under request-deadline A8's rule.
A restart drops all that in-memory state, so the start would still need a safe resume. That is safe only because the
start claims the gate, which is already true without option (b). D212 changes no gate state and reuses the leave's
keyed drop (`only_group`, pool.cc:1792). The pre-drop rule (remove the intent, answer 503) is option (c) from the
fifteenth re-check. Round 97 does this with `fresh` in `begin_holding`.

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| X1 | yes | design gap | D212 names each key's group. A resume also deletes the record (`drop_record`) and the settings documents (any version), which are not named. Round 97 infers "created again" from the intent's keys' markers (`created_again`), which misses a re-creation at other keys. Example: the deleted index had one shard at `<path>`, and a PUT after the failed finish creates it with two shards at `<path>/.__1`, `.__2`. `<path>` still holds the named group, so `created_again` is false, and the resume drops the new index's settings and record and leaves its shards orphaned. A settings save that lands before the new shard's marker exists is the same shape. | 5aeb47510 index_delete.cc `created_again` (checks only `intent.keys`); `finish_rest`'s `!again` guard on the record and settings; index-delete.md:191-204 | Amend D212: the intent names the index's incarnation too: the settings document's uuid or version, and for a closed root the record's identity. A resume deletes the record and the settings only when they are still that incarnation, compared at the delete. This replaces the `created_again` inference with one rule at the intent. Test: the D2 probe's case with a re-create at another shard count, with a fails-without. | an acknowledged write is never lost to a stale intent | "" |
| X2 | yes | design gap | D212 does not say what a groupless `index.` intent does. Round 97 resumes it as "any", record and settings included, which is D2's loss for any intent a failed finish kept on a dev build (master has the same keep-and-release shape). | index-delete.md:205-208 at 5aeb47510; master index_delete.cc:350-397; no tag contains 84334ce7b | Rule it: a groupless key line in an `index.` intent is refused like an unsealed intent (warning, no resume, delete again). Drop "0: any" from the intent format. Test: a groupless intent with a later index at its key survives the start. | an acknowledged write is never lost to a stale intent | "" |
| N1 | no | note | The ruling answers Q2 and Q4 as written. No race at the start (the gate is claimed in the constructor), and D212 is simpler than a deleting path held until a retry. | index-delete.md "The delete's outcome"; pool.cc:1792 | None. | | |
| N2 | no | note | `--restore` takes no gate (index-delete.md Limits). A restore of the deleted index's backup could bring the named group back before a resume. It is an operator action at start, outside the request path. | index-delete.md "Limits" | Optional: a restore refuses a path with a pending intent. | | |

**Not run.** No jobs (as asked). X1's shard-count case is a code reading, not a probe: the correctness re-check's
probe for D2 can add it. I wrote this review as a subagent, not a titled session.

## Converge ruling sixth check

Commit: Xapiand:6b3f15d45 (amended D212; code at Xapiand:b4b1b4fab)
Verdict: CHANGES
Date: 2026-12-15

The amendment closes X1, X2 and N2 as written: the intent names the incarnation (groups, settings uuid/version,
record), a groupless intent is refused, and `--restore` refuses a path with a pending intent. One gap remains, and
the identities alone cannot close it.

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| X3 | yes | design gap | After a post-drop failure the gate is released, but the old incarnation keeps its settings and record and stays writable. A failure in the shard loop leaves the record and settings in place, because they are deleted only after every shard (`finish_rest`: the `shard` steps, then `drop_record`, `dropped`, then the settings). Take a two-shard index that fails at the first `shard` step. A PUT routed to shard 1 opens key 1 with create: its open finishes the old drop and creates a new replica under the **old** settings (same uuid). On a closed root that replica even takes the **old group**, from the record's founding (pool.cc:1087-1092 at c004115ab). A write routed to shard 2 lands in the old G2. At the next start the resume compares identities that cannot tell these writes from the original incarnation. The settings uuid still matches, so the settings and record are deleted: shard 1's new replica is orphaned, or on a closed root, dropped as G1. G2 matches, so it is dropped with the write it acknowledged. An acknowledged write is lost to a stale intent, which is D212's own rationale. | index_delete.cc:433-474 at b4b1b4fab (order); pool.cc:1087-1092 at c004115ab (group from the record); D2 probe 261215-133711-a770b9 is the one-shard shape of this. Code reading, not probed. | Decide one rule for writes after the drop is decided: (a) fence the path while a kept intent exists: a write or create answers 503 "being deleted" (the pool's backstop already refuses creates while a delete holds the gate, pool.cc:793), lifted by a retry DELETE or the start's resume; no retry timer. Or (b) make the decision cover the whole incarnation before the gate can release: every key marked dropping and the record and settings deleted at the decision, so any later write is a new incarnation. (a) is smaller; (b) keeps the path writable. Test: the D2 probe on a two-shard index failing at `shard`, with writes to both shards after the 500, and a fails-without. | an acknowledged write is never lost to a stale intent | "" |

Not run: no jobs, as asked. I wrote this as a subagent, not a titled session.

## Converge ruling seventh check

Commit: Xapiand:6b3f15d45 plus the lead's X3 re-ruling (option 1: a kept intent fences its path); code at Xapiand:b4b1b4fab
Verdict: APPROVE
Date: 2026-12-15

The fence closes X3. It holds cluster-wide without a new mechanism, because an `index.` intent exists only where no
other node can reach the index:
- `drop_here` runs only for a node-local path, or when the root read is `closed`.
  - `cluster_of` answers no server for a node-local path (index_delete.cc:610-614; `node_local` is any segment
    starting with `.`, pool.cc:642).
  - Otherwise `run` reaches `drop_here` only on `Outcome::closed` (index_delete.cc:812-825), and it refuses any
    endpoint that is not local (:818-822).
- A node-local index has no root record and no pattern lists it (pool.cc:640). `pass_gates` skips it (search_views.cc,
  `node_local`), so no other node routes a write to its shards. A closed root is a cluster of one with its port
  closed: there is no other node.
- Every index another node can route to has a record, so its delete is the tombstone path. The tombstone is already the
  cluster-wide fence: `pass_gates` answers 503 to every write while it stays, and the root refuses to create the path
  again. A leave that fails past its drop keeps its `leave.` intent and sends no ack, so the tombstone keeps naming
  this node. A write routed through another node to shard 2 meets 503 there.

No blocking findings.

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| F1 | no | note | The fence must sit where every local writer passes, not only at the view. That covers `IndexGates::write` and `enter` (foreign schema saves), the pool's resolve with create (the current backstop, pool.cc:793), and a writable pin of an index already open, which never resolves (shard 2's old replica). `.xapiand` paths take no gate (`index_path::internal`), so they need the pool-side check. | index-delete.md "The index gate"; pool.cc:793 | Put the check in the pool's writable pin or resolve, beside the gate, and test a write to an index already open after a failed finish. | an acknowledged write is never lost to a stale intent | "" |
| F2 | no | note | The fence is in-process state derived from a kept intent, and it must not outlive the intent. A restart already claims the gate and resumes before serving. The fence lifts when that finish removes the intent, or when a retry DELETE does. A finish that fails at the start keeps the intent, so the fence must be set again there. | index-delete.md "The delete's outcome" (`set_journal`) | Derive the fence from the kept intent, the same way at both places it can be kept. | | |

Not run: no jobs, as asked. I wrote this as a subagent, not a titled session.
