# cluster: Xapiand in a cluster: shard groups, membership, routing, search, API, migration

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status cluster`.

Whole feature (replan-2026-11-20, section 1 F5). Folds `shard-rpc`, `cluster-membership`,
`shard-groups`, `distributed-search`, `cluster-api`, `cluster-migration` and `phase7b`'s release
scope (its A1 to A3 and A7; A4 and A5 are the scale rows after the release, D91, D113 Q4). About
6,600 lines by `docs/design/cluster-release.md` section 5. None of the six ships alone: the RPC has
no caller without groups across nodes, membership is wired by the shard map, and the shard map
without fan-out search returns partial results.

## Outcome

An index's shards live as groups on `rf` nodes the root chooses, and any node serves any request.
Nodes join from `--join` seeds with one certificate each (D113 Q5 (b)), and keepalives to the root
leader mark a node `suspect` then `down`. A write reaches the group leader with at most one forward;
`linearizable` reads at the leader after its quorum probe, `prefix` at any replica. A search from any
node fans out over the shard RPC with exact statistics and merged aggregations, and patterns run over
the root's records instead of the local directory walk. Users set `number_of_replicas`, read
`/:cluster/health`, `:info`'s groups and `/:nodes`, drain a node, and grow one node with data into a
cluster and back. The docs and changelog describe it.

## Acceptance criteria

Gate: the suite (`build-test`), the process tier (`e2e`, `cluster`), `no-walk` and CI (`asan`, `tsan`).

- A1 `docs/design/cluster-release.md` section 1's parity checklist, items 1 to 6, passes on 3 and 5
  processes (the `cluster` check)
- A2 Writes from any node: one forward with a fresh hint and at most two with a stale one, the
  receiving node following the redirect; 503 with `Retry-After` under no quorum or on a second miss;
  a cancelled proposal answers an unknown outcome and its retry applies once: tests with statuses and
  hop counts
- A3 Search, count and every aggregation kind equal over one node and over 3, 5 and
  two-shards-per-node placements, replaces included, and a dropped partial fails it; a replica killed
  mid-search is retried or named in `_shards.failed`; wildcard, partial and fuzzy terms expand once at
  the coordinator and match one merged index (a mutant expanding per shard fails); patterns from the
  root return what master's walk returns for the glob set, and the walk is gone (the `no-walk` check: `git grep -n "expand(Endpoint::cwd" -- src` is empty)
- A4 Three nodes form from one seed; a node of another cluster and one whose certificate is not pinned
  are refused with named errors; every link is TLS, with no plaintext flag; a killed node is logged
  `down` within 2 s; with no `--seed`, three nodes on one L2 find each other by multicast
  announcements and join over TLS, and a forged or other-cluster announcement adds no member: tests
  and the `cluster` check
- A5 Each shard-RPC method round-trips with values, its error mapping, deadlines and cancellation;
  `get` and `forward_write` stream their bodies; a peer outside the hello's range is refused: tests,
  a suite-sized body
- A6 `number_of_replicas` in `_settings`, changed 0 to 2 and back on a live index with health green,
  yellow and red as it should be; `:info`, `GET /` and `/:nodes` match the directory; a node with
  data, stored blobs included, seeds three nodes and shrinks back with digests equal; every route and
  setting documented with docs E2E examples, `upgrade.md` and the changelog's `[Unreleased]` written:
  the `cluster` and `e2e` checks
- A7 Zero key configuration (D150, D154, D157, D158; docs/design/cluster-membership.md M1, M2, M4):
  plain `xapiand` on an empty directory founds a cluster of one, binds only the HTTP port and sends no
  datagram for 10 s; `xapiand token create` opens the cluster port and prints a token (24 h, reusable,
  `--ttl never` allowed); `token list` and `token revoke ID` manage them; membership routes answer
  only on a 0600 Unix socket; no flag disables authentication.
- A8 Each founding is a new cluster (D150, D157): two empty directories started without a token form
  two clusters with different ids, CAs and tokens on one multicast group; neither seeds from the
  other; a token for one is refused by the other; a joiner refuses a server whose CA fingerprint
  differs from its token's.
- A9 The token on the run command (D157): an empty directory with `--token` or `XAPIAND_TOKEN` never
  founds, waits with backoff naming the cluster id until a member answers, then joins; a member
  ignores the token; a member of another cluster is refused naming both ids; an expired, revoked or
  malformed token exits nonzero naming it; a never-peered solo node joins carrying its indexes (M3).
- A10 The founder is not special (D151): a 5-node cluster restarts with its founder's directory
  emptied, all five started with one live token; the four rejoin from their state, elect and serve,
  and the emptied node joins as a new node through any surviving member.
- A11 Admission (M7): a hot copy beside a running original exits `duplicate` within 3 s and opens no
  group, across 20 root leader changes; a backup older than one refresh exits `stale` on every
  restart; a cold whole-cluster start with one lagging voter copy admits every voter; after a root
  salvage, a node whose refresh was lost and one whose join was lost rejoin with their data; a
  supervisor's immediate restart is admitted; every crash point in the admission steps ends
  admitted. Each case also runs in `docs/design/cluster-membership/m7_admission.py` (job
  261120-132700-b74ba7).
- A12 Leaving and removal (M6, D154): `node leave` drains, hands off leaderships and any root replica,
  deletes the data and leaves a retired marker, so a restart with the token exits `retired`; two
  concurrent `node leave`s cannot both pass the size check; downsizing below `number_of_replicas`
  is refused naming the indexes; `node remove NODE` retires a dead node and revokes its pin.
- A13 Health and salvage (M9, D158): `xapiand cluster health` reports green, yellow or red, nodes up,
  down since, leaving or retired, and groups under-replicated, waiting on down nodes, or lost naming
  the salvage command; `index salvage PATTERN` and `cluster salvage` print the plan and, with
  `--accept-loss`, force each group to the survivor holding every entry any survivor heard committed,
  losing none of those (m9, job 261120-125810-f56d46).
- A14 Joins under load (M4): the join cap holds (64 at once, 8 per source, slowed past 10 a second
  from one source); a joiner killed after the root commits it comes back as the same node.
- A15 One group host (D190, docs/design/shard-group-host.md): each of the design's tests T1-T12
  passes at the landed code, and each one's mutant fails it (`--fails-without`); the layout refusal
  exits 65 in a process test. Step 5 (D192) adds start-store.md's L-T1 to L-T4 and join-leave.md's
  J-T1 to J-T3 on the same terms, D192's C2 as a test, and C1 as a measurement: founds per second,
  one at a time and 64 concurrent, `plain` and `full`, at master and at the landed code, under
  `strict`.

## Tasks

Parallel writers (`campaign start cluster --task T --files GLOBS`), one agent each, merged into the
quest branch on their own tests. Strong, high: wire, security and concurrency. Tasks that share a
file run in order, never together.

| Order | Task | Files | Assignment, tier, effort | Does |
|---|---|---|---|---|
| 1 | `rpc` | `src/cluster/rpc*`, `tests/cluster/test_rpc*`, `tests/cluster/fuzz_rpc*`, `docs/mechanisms/shard-rpc.md` | implementation, strong, high | Shard-RPC methods over consensus's request lane, streamed `get` and `forward_write`, error mapping, version range (A5). Needs `consensus-rpc-lane` landed |
| 1 | `membership` | `src/cluster/node*`, `src/cluster/membership*`, `tests/cluster/test_node*`, `tests/cluster/test_membership*`, `harness/cluster/membership*`, `docs/mechanisms/cluster-membership.md` | implementation, strong, high | `--join` seeds, one certificate per node, keepalives, `suspect` and `down`, node directory against the root's records (A4); builds on `rpc`'s contract |
| 2 | `shard-map` | `src/index_resolver_lru.*`, `src/database/{pool,shard,handler}.*`, `src/opts.*`, `src/manager.*`, rest of `src/cluster/**`, `tests/cluster/**`, `harness/cluster/groups*`, `harness/cluster/upload*`, `docs/mechanisms/shard-groups.md` | implementation, strong, high | Shards as groups on `rf` nodes, write routing with at most one forward, `linearizable` and `prefix` reads, options (A2, part of A1). Shares `shard`, `handler`, `pool`, `manager`, `opts` with `journal-replaces-wal`: starts when it lands, or narrowed to `src/cluster/**` before |
| 3 | `search` | `src/engine/search.*`, `src/engine/strata/search.*`, `src/database/handler.cc`, `src/index_pattern.*`, `src/walk_gate.h`, `tests/test_index_pattern.cc`, `tests/fuzz_index_{pattern,expand}.cc`, `tests/cluster/test_search*`, `harness/cluster/search*`, `docs/mechanisms/distributed-search.md` | implementation, strong, high | Fan-out search with exact statistics and merged aggregations, one coordinator expansion, patterns over the root's records, the walk removed (A3). Takes `handler.cc` after `shard-map` merged |
| 3 | `migration` | `harness/cluster/migration*`, `docs/src/content/docs/upgrade.md` | implementation, strong, high | One node with data seeds three nodes and shrinks back, stored blobs included (A6, last clause) |
| 4 | `api` | `src/server/search_views.cc`, `src/index_resolver_lru.cc`, `tests/cluster/test_api*`, `docs/src/content/docs/{options,installation,architecture,faq,changelog}.md`, `docs/src/content/docs/{reference-guide,tutorials}/**` | implementation, strong, high (documentation part economical, medium) | `number_of_replicas`, `/:cluster/health`, `:info` groups, `/:nodes`, drain, docs and changelog (A6). Takes `search_views.cc` and `index_resolver_lru.cc` after `search` and `shard-map` merged |

Order 1 runs together; each later order starts once the earlier contracts are merged. To start before
`journal-replaces-wal` lands, the lead opens the quest with its file set narrowed to `src/cluster/**`,
`tests/cluster/**`, `harness/cluster/**` and the mechanism notes, so `rpc` and `membership` run once
`consensus-rpc-lane` lands, and widens it to the shared files when `journal-replaces-wal` lands.

## Contracts

Provides `xapiand:shard-rpc`, `xapiand:node-directory`, `xapiand:shard-map`, `xapiand:search-fanout`
and `xapiand:cluster-routes`. Consumes `consensus:rpc-lane`, `strata:group-install`,
`strata:placement-records`, `strata:placement-repair`, `prospect:supplied-stats` and
`xapiand:command`. The shard RPC rides the transport's one connection per node pair (D9); no second
listener. `format-freeze` reviews these bytes.
`strata:placement-repair` carries one more duty for the binding since strata:ef1e91e2 (placement's
review F3): a new root leader sets `liveness.full_at` past its start, and a node counts as up for a
new learner only once it is known up after that.

## Decisions

- Lead, 2026-12-22: step 4 takes strata-pin-leave-rows' A2-A4: an index delete records each shard group's membership at its drop (D7's drop entry, whose apply records the membership in force; the erase carries those as at_drop), tested by values with an empty-at_drop mutant; a create or delete past `command_bound` is refused with a named error (a test at the bound and one byte past); reconcile.md says how at_drop is read. Analysis: strata-pin-leave-rows' journal, Blocked on 4.
- Lead, 2026-11-30: B7's async-check rows for Node's start and stop landed on master (Xapiand:71f521028);
  merge master. B8 (`GET /` listing the directory from `node_obj` in `src/server/search_views.cc`) waits for
  more-like-this, which holds that file: the lead adds it to this file set when more-like-this lands. B4 waits
  for master-rows-after-jrw the same way; M4 stays last.
- `docs/design/cluster-release.md` open questions on which this builds with the lead's defaults:
  Q6 as written (no node-local accepted level, `?commit` = `ack=quorum&refresh=true`), Q7 (b)
  multicast kept as a seed source only (owner, D141), from consensus's `multicast-seeds`, Q8 (a) the `:` routes with `COMMIT /idx/` as the checkpoint, Q9 (b)
  one shard by default, Q-F27 (a) read-your-writes kept on the leader's replica. The owner
  accepted them (D142).
- `needs consensus-rpc-lane` (F3, with its hello limits and version range); `after
  journal-replaces-wal, group-heal, placement` (the strata pin), so the early tasks can start before
  they land and only the last integration waits.
- Lead, 2026-11-23, on the search task's B1-B3: B2 and B3 are granted (`src/cluster/rpc_methods.*`,
  `src/engine/strata/expand.*` in its file set; expand.* added to the quest's). B1 is option (a): the
  task takes `src/server/search_views.cc` (expand_paths) once journal-replaces-wal and restore-stream,
  which hold it, land; the walk goes with its replacement.

- Owner, 2026-11-30 (B9): yes to a TSan suppression for the libcrypto race in
  `cluster_server_forged` (CI job 142234037893: both stacks end in libcrypto.so.3, the block
  is libcrypto's, the writer holds two OpenSSL locks; each test node builds its own TLS context,
  so no object of ours is shared). Scope it to the cluster test binaries, not the CI job: a
  `__tsan_default_suppressions()` in tests/cluster returning `called_from_lib:libcrypto.so`, so
  only libcrypto's own intercepted calls are ignored and our code called back from OpenSSL still
  reports. Proof: a mutant racing on our own state from two nodes' threads that TSan still fails
  with the suppression in place, and the forged test passing 20 of 20 under TSan.
- Lead B14 (2026-11-30): the admission wiring (docs/mechanisms/cluster-membership.md, "Wiring the
  admission", Xapiand:e59cd52b2) passes, with one condition. C1: an original whose boot was
  replaced while it was cut off (silent past the 2 s window, a copy admitted) learns it from the
  first keepalive answer after the cut heals, closes its groups and exits `duplicate`; peers'
  `check_boot` already refuses its hellos meanwhile. Test: cut the original for more than 2 s,
  admit a copy, heal; the original exits and no group ever has both boots as members. A mutant
  that ignores the answer fails it.
- Lead B15 (2026-11-30): A11's clauses that need root replicas (20 root leader changes, a cold start
  with a lagging voter copy, rejoin after a root salvage) stay in this quest. A10 needs root
  replicas anyway (the founder is not special), so they are built after A10's root replicas, with
  A13's salvage for the last clause. A11's single-root clauses go first.
- Lead B13 (2026-11-30): carrying a never-peered node's indexes into a cluster (A9's last clause,
  M3) needs strata to re-found a group from its checkpoint as a lone voter of another cluster. That
  is its own strata quest, run in parallel; A9's clause stays here and waits on it. Until then a
  founder given another cluster's token is refused `cluster`, naming both ids, as today.
- Lead B17 (2026-11-30): rows (1), (2), (4) and (5) as worded. (3) no: no file write or fsync runs
  on a loop (every file row in the allowlist is a worker, startup or the CLI). `save_admission` runs on
  a WorkPool worker (or the start thread), and the offer is presented when it completes, which keeps
  M7's save-before-present order; `load_admission` on the start thread is fine.
- Lead B18 (2026-11-30): A11's 3 s is the process exit, as worded. A refusal before serving exits at
  once: nothing was opened, so it skips the serving teardown (option b). The retry stays 2.5 s.
- Lead B19 (2026-11-30): the `full-teardown` control cannot fail, since a refusal before serving
  tears down in about 10 ms. `tick-paced` replaces it and is killed (261130-230419-adec5f), but only
  about 10 ms past the 3 s bound: a thin control. The bound's margin is the hot copy's 2.63 s exit;
  the security review names it. No change for A11.
- Lead B20-B23 (2026-12-01): A12 lands in parts. Moving a leaving node's replicas and leaderships
  is proven with B4 (repair over running groups); until then a node holding groups stays `leaving`.
  The root-replica handoff is proven with A10; until then the founder's leave is refused `root`.
  `--cancel` and a removed running node learning it is retired are not in A12's words: a
  follow-up row, not blocking. The concurrent-leave size check stays in A12 and needs its own test.

- **Converge decision (lead, 2026-12-14, campaign-v3 interim rule 1; correctness review round 7).**
  Class: a caller decides root state (open node, own root, unknown, and the record's presence)
  from something other than the root itself (`running_`, serving(), the port, an empty answer).
  Rounds 80-85 each closed one instance and the next review found another. The one mechanism
  that owns it: `Impl::root()`, answering open node, own root or unknown under one hold; every
  reader (serving(), Records::at_node, Records::place_index, Server::read, record, shards,
  tombstones, cluster::open, the control socket's routes) goes through it, and no other
  derivation remains. A closed node's root group stays open until `unbind` (option (a)), so a
  drained request on a cluster of one completes. The next review checks this closure first:
  the contributor's list of every site searched and a test per site, then the diff; a mutant
  where one caller bypasses root() must fail. If that review still finds an instance of the
  class, the quest splits: what is proven lands, the rest moves to a new quest.

- **Second converge decision (lead, 2026-12-14; eighth re-check N24, N25; the second round in a row
  whose blocker the previous fix introduced).** Two invariants, one mechanism each, design-reviewed
  before code:
  1. *A node's root state and its lifetime are one published value.* `root()` reads an
     `std::atomic<std::shared_ptr<const RootView>>` (or the equivalent single atomic word) that holds the
     node handle and its open/own state together; the writer (`open_port`, the stop, unbind) publishes a
     new view and the old node lives until its last reader drops it. No reader dereferences a raw node
     pointer it loaded separately; place_index's older window closes with it. (N25)
  2. *An RPC answered from a detached task answers every failure.* One wrapper, the one every cluster
     RPC handler's detached run goes through (`PoolReplicas::answer` / `run_detached`), converts any
     exception (`catch (...)`, engine::Error included) into an `internal` answer and logs it. Host::spawn
     keeps its terminate for unowned tasks, where an escaped error is a bug that must be loud. (N24,
     and the class swept in the eighth re-check)
  Design check (reviews/cluster-design.md, "Converge 2 design check") fixed the shapes, which this
  decision adopts: (1) libc++ has no lock-free atomic<shared_ptr>, so root() reads one acquire-loaded
  `atomic<Node*>`-sized word carrying the own/open state (a tag bit, or one of at most two immutable
  never-freed views), never dereferencing the node; `own` yields no node unless the caller holds the
  swap; `place_index` resolves the root on the home loop and counts closed-node placements, and
  `open_port` clears the word, waits (bounded, 503 at the bound) for that count to reach zero, then
  stops the closed node; the count joins SchemaMoves' hold as one gate. (2) The catch-all goes in
  `run_detached`'s posted `counted` path as well as `PoolReplicas::answer`; Host::spawn keeps
  terminate since both its callers then catch everything; `task::cancelled` stays distinguishable from
  `internal`. Ruling 2 lands first. One implementation round carries the design check's seven listed
  items; then one closure-first re-check. If that re-check finds a blocker in either class, the quest
  splits.

- **Third converge decision (lead, 2026-12-15; tenth re-check T1-T3).** *A request carries one
  deadline, from its arrival, and every wait on any request path takes its share of it.* One
  `cluster::request_budget` deadline object is created where a request arrives (HTTP handler or RPC
  entry) and passed down, never re-created (`now + request_budget` inside a callee is the defect);
  root lookups, pass_gates' record reads, schema reads, placement, write forwards and search fan-out
  attempts all take a share of what remains. No fixed bound on a request path (FanoutOptions'
  30 s attempt, pass_gates' per-path 6 s) survives. Past the deadline: 503 Retry-After when nothing
  was sent, 504 unknown outcome when a write may have applied, and a search answers its parts' state
  per its contract. Background work (elections, reconcile, ticks) keeps its own bounds. The round
  lists every request-path wait it found (grep for `steady_clock::now() +`, `seconds(`, `Options`
  timeouts on request paths) with its verdict; tests cover a dead-but-routed hint on a write (T2)
  and on a search (T1), and a multi-index read with the root unreachable (T3), each with a mutant.
  Failing fast on a failed dial belongs to the consensus transport (shared with Detent): a follow-up,
  not this quest. One round, then one closure-first re-check; a blocker in this class there splits
  the quest (the deadline work moves to its own quest; cluster lands without the read-path part).

Lead, 2026-12-15 (converge): ruling: Classes per the quest's converge decisions 1-3. The open class is deadline sourcing: every API that waits takes a required cluster::WaitBound naming its time source (deadline_of(request), a fresh request_budget per relayed part, or cluster::unrequested off request paths); no defaulted or self-made bound. Round 93 made DatabaseHandler's bound required (the compiler lists the sites); round 94 closes RESTORE's sites, the relay and the explicit-constructor gap; resolve_index_endpoints' default moves to request-deadline A6 (D204/D205).; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-15 (converge): ruling: Deadline sourcing closes by type. cluster::WaitBound's constructors are private; the only makers are bound_of(request) (a relayed part's serving node uses its own request's deadline), part_of(...) (one time point per relayed part, made once at the relayer) and unrequested (off request paths only). Every cluster wait takes a required WaitBound, including IndexRecords::{record_index, read_index, drop_index} and ShardMap::lookup (no now + lookup_budget inside a callee; placement via found_replica and create-open via pool found pass the request's bound). WaitBound::each is removed. Local lock waits (pool take_turn) are outside the class. resolve_index_endpoints' default moves to request-deadline A6 with these sources. Built in cluster's next round on top of round 94.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-15 (converge): ruling: Deadline sourcing closes by type. cluster::WaitBound's constructors are private; four makers: bound_of(request) (HTTP entry; a relayed part's serving node uses its own request's deadline), rpc_entry() (a fresh request_budget from the RPC's arrival, for waits served from an RPC such as FoundRequest's found_step -> found_replica -> read_index; carrying the caller's remaining budget in RPCs stays request-deadline A3), part_of(...) (one time point per relayed part, made once at the relayer) and unrequested (off request paths only; privately 30 s from each wait's start, stated in the mechanism note). Every cluster wait takes a required WaitBound, including IndexRecords::{record_index, read_index, drop_index} and ShardMap::lookup; the local node == self_ path passes the caller's bound. WaitBound::each is removed. Local lock waits (pool take_turn) are outside the class. The call-site table lists DELETE's drop_record inline (request bound) vs resumed intent (unrequested). resolve_index_endpoints' default moves to request-deadline A6 with these makers. Built in cluster's next round on top of round 94.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-15 (converge): ruling: D211 scope, D212 for its last defect class: cluster keeps only wrong-outcome fixes and CI green; every latency bound is request-deadline A8. The open class is index delete's outcome after a failure: the intent names exactly the groups it deletes (identity/generation per key), resume deletes only those, a pre-drop failure removes the intent, a post-drop failure keeps it and releases the gate; the detached finish holds the gate's exclusive hold and answers 504/500, never 503. Remaining non-class items: T1's real 'drops nothing' check, A1 async_check classification, C2 (cluster_process_three under TSan) root-caused.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-15 (converge): ruling: D211 scope, D212 for its last defect class: cluster keeps only wrong-outcome fixes and CI green; every latency bound is request-deadline A8. Index delete after a failure: the intent names exactly what it deletes, the incarnation as well as the groups: each key's group identity, the settings document's uuid/version and the record's identity; resume deletes each only if it still matches, so an index created again (at any keys) keeps its groups, settings and record. An intent with no recorded identities is refused like an unsealed one (warn, no resume; the operator deletes again) and the format drops the '0 means any' meaning. A pre-drop failure removes the intent; a post-drop failure keeps it and releases the gate; the detached finish holds the gate's exclusive hold and answers 504/500, never 503. --restore refuses a path with a pending intent. Remaining non-class items: T1's real 'drops nothing' check, A1 async_check classification, C2 root-caused.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-15 (converge): ruling: D211 scope, D212 for its last defect class: cluster keeps only wrong-outcome fixes and CI green; every latency bound is request-deadline A8. Index delete after a failure: a kept intent fences its path: writes and creates at it answer 503 'being deleted' (Retry-After) until a retry DELETE or the start's resume finishes the delete (X3: no write can reach a half-dropped index). The intent names exactly what it deletes, the incarnation and the groups (each key's group identity, the settings uuid/version, the record's identity); resume deletes each only if it still matches. An intent with no recorded identities is refused like an unsealed one (warn, no resume) and the format drops '0 means any'. A pre-drop failure removes the intent; a post-drop failure keeps it (fenced) and releases the gate; the detached finish holds the gate's exclusive hold and answers 504/500, never 503 after files are gone. --restore refuses a path with a pending intent. Remaining non-class items: T1, A1, C2.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-16 (converge): extended by 3 rounds: D213.

## When done

Runs once, when the feature is complete and before it lands.

- Review: one reviewer, lens `security`, carrying correctness (membership, certificates, the RPC's
  peer-refusal surface); findings fixed on the quest branch, each with a test that fails without it.
- The cluster gate (`cluster-gate`) is this feature's measurement and the milestone's review: it runs
  its rows R1 to R10 over `group-heal`, `placement`, `journal-replaces-wal` and this feature, once all
  have landed; its rows are not gates of this landing.
- Lead B32 (2026-12-01): tests/test_node.cc joins this quest's files. The taken-port case expects
  B31's exit 69 (the port is unavailable), not 70. The two client-leaves failures are attributed by
  a job at master's http pin against this branch's before any change; a cause in http goes to the
  lead with the trace.
- Lead B33 (2026-12-01): the cold restarts' suspect (the leader's link check refusing, as
  `duplicate`, boots its own cold gate admitted) changes M7's contract, so it waits for a failing
  trace that shows it. No change to cold code without one.
  Detent (msg-534): consensus-links-boot-tiebreak (consensus:ecc1e8f, in review; contract in consensus
  docs/mechanisms/host-connection.md at consensus:3062ed3) leaves the tie-break's refusal unchanged
  ('refused', reason 0, never 'duplicate'). 'duplicate' comes only from check_boot on the dialer's own
  hello. After it lands, a cold restart replaces a stale held link at once, but a held link whose boot
  our check wrongly refuses is dropped with no code: the cold x10 rerun at that pin must log every
  boot_refused with its boot, so a wrong refusal shows.
  Detent (msg-537): its review found the re-check calls our check_boot for the held boot after the
  newcomer's, leaving boots_[peer] and the root gate (membership_node.cc:331-335) on the refused boot.
  Their fix calls check_boot once more for the newcomer, so the last call per peer names the linked
  boot; hello.md will say check_boot may run more than once per hello. Our check_boot must hold
  that contract (last call wins, no one-call-per-hello assumption), tested at the re-pin; the pin
  waits for the landed hash, not consensus:3062ed3.

- Lead B34 (2026-12-01): if the attribution jobs confirm http 33c3f7f (a FIN is a half-close that
  keeps the response; a reset or failed write cancels), client_leaves models a leaving client with a
  reset (SO_LINGER 0), as http's 2026-11-18 changelog says, and a new case checks a half-closed
  client still gets its response. Not a weakened test: http's contract changed on purpose.

- Lead B35 (2026-12-01): the walk goes by building B4 now (master-rows-after-jrw landed). One path:
  (a) the pool's create and delete go through the root on every node (pool.*, shard_group.*,
  handler.* join this set; clean-close gives up pool.* and shard_group.*, which it hasn't changed);
  (b) `expand_paths` asks the root for the glob's literal prefix and filters with index_pattern's
  matcher; the walk, WalkGate, its two options and names() are deleted; (d) indexes already on disk
  register with the root once at start, idempotently, with a crash mid-registration tested.
  Parity test against master's walk over a fixture tree with nested paths, `root-drops-nested` mutant.
  (c) TLS required for the build waits on the owner (it removes the TLS-off single-node build);
  build (a), (b), (d) meanwhile; landing waits on the answer.
  The `cluster` check (job 261201-170100-e0fd28, red at f819295e2) is B35's end-to-end proof:
  HTTP writes on node 1 never reach nodes 2 and 3 (membership, read, search, aggregations,
  failover, replay red; history green). B35 is done only when that check is green.
- Lead B36 (2026-12-01): name_index.*, tests/name_index_mutants.sh and every file still naming the
  name index or the walk join this set (the async allowlist, wide-search, name-index design, testing,
  index-delete and reader-views docs, and the site's api, changelog, internals and coverage pages).
  The name-index design is labelled superseded by B35, not deleted; the others say what is true now.

- Lead B38 (2026-12-01): the HTTP write and read paths route through the shard map in this quest
  (B4's remaining wiring: write_route, forward_write and get, from search_views and handler.* to the
  owning group). No `--expect-fail` on the cluster check: B35's done condition stands, and read,
  search, aggregations and replay go green by routing, not by expecting red.
- Lead B39 (2026-12-01): failover regressed with B35. Since then the root's learner is never made a
  voter (NotReady about 77 times in 20 s); at 6fe2018c2 all three nodes hold a root replica. Find the
  B35 commit by bisecting 6fe2018c2..e966655ce with jobs, fix it at the cause, and add a test that
  fails without the fix. This comes before B38: no building on a regression.
- Lead (2026-12-01): docs/design/cluster-release.md joins the set (its :591 names the walk). The
  docs/status pages are dated records and stay as written.

- Lead B40 (2026-12-01): B38's step 1, one group host (shard groups on `cluster::Groups` with the
  record's voters, snapshots on, rf 1 on the same host for a cluster of one), is a durability
  mechanism: it gets a design first, as task `group-host` (docs/design/shard-group-host.md: a
  lifecycle table of shard-group states x events, open, join as learner, install, promote, drop and
  close, crash points, what replaces `.xapiand/journal`, migration of existing lone-voter groups, and
  the tests with their mutants), and one design review before any code. Steps 2-7 (placement from
  `_settings`, LocalWrites, write routing, reads, search fan-out, the cluster check) follow on the
  quest branch. The 3 s install flight stays until Detent fixes consensus's first-flight close
  (msg-587), then goes.

- Lead B37 (2026-12-01, owner yes, D189): TLS is required. Delete the `TLS` option and every
  `XAPIAND_TLS` guard (src/tls.*, main.cc, manager.cc, opts.cc), make OpenSSL 3 and the consensus
  transport unconditional, always add tests/cluster, and say so in building.md, transport-security.md
  and the changelog. `--tls-cert` stays a runtime choice for the REST API. Evidence: the full build
  and suite at the change, and B35's (c) closes. Task `tls-required`.

- Lead B41 (2026-12-01), on docs/design/shard-group-host.md at Xapiand:e107ed565 (task group-host):
  Q1 is settled (D189: TLS required; no TLS-off host). Q2: D177 applies, plain flush with
  `--full-flush-ordering` for full, and the root's own `full` goes. Q3 yes: D7's order (the group
  commits the drop before the root erases the record) replaces B35 (a)'s. Q4 yes: D8's marker
  reconcile replaces B35 (d)'s registration, with its crash test carried over. Q5: src/database/shard.*
  and command.* join this set (clean-close hasn't changed shard.*; it returns after cluster lands).
  Q6: step 3's gate is RESTORE wall time and single-write p50 and p99 at named commits before and
  after, under a strict hold with an A/A; a loss beyond the A/A noise comes to the lead with numbers.
  The design gets one durability review (D7, D5's founding guard, D6's per-open-index cost at
  millions of indexes per host) before step 1 is built.

- Lead B42 (2026-12-01): B39's fix is flaky: job 261201-211518-39cf0e ran root_grow_reopened 4
  times, and the 4th ended at voters 1v 2v 3l (test_cluster_node.cc:510, CHECK(grown)). Root-cause it
  before anything else on the quest branch: is the learner's install still failing past the 3 s
  flight (consensus's first-flight close, msg-587), a promotion that never fires, or the test's own
  deadline? No longer deadline and no retry loop without a named cause. Evidence: the cause shown in
  a failing run's logs, the fix, root_grow_reopened x50 passing, and a mutant.

- Lead B43 (2026-12-01), on the group-host durability review (CHANGES, reviews/cluster-group-host-durability.md
  at Xapiand:e107ed565): one rule answers R1 and R2. Deleting a replica needs positive evidence, never
  absence: a committed drop (the group's `drop` entry or a tombstone the root recorded), or the
  group's committed membership excluding this member. A record read that returns nothing, times out
  or finds no leader is "unknown" and changes nothing on disk (R1; the root read API returns three
  outcomes: present, absent-at-a-named-root-index, unknown). A live replica that no record names
  stays closed and is reported, never deleted, until a drop, a membership change or M9's rebuild
  settles it (R2, option (a), with (c): M9's rebuild re-creates its record and it reopens).
  The owner may override (a) for (b), a salvage epoch. R3: a removed member learns it from the
  group's membership at the next contact, which is positive evidence; a partitioned member waits.
  R4: the marker names the group id and incarnation; a new group at a reused path never adopts an
  old marker. R5: a join from a newer incarnation of a node is a `leave` of the old member first
  (consensus's rule). R6: the marker's directory chain is synced to the root before the host row.
  N1-N4 are taken as written. The fix round settles every finding with the model, extended to the
  reads, the record's lag, path reuse and the leave calls (N3); one fix round, then build.

- Lead B44 (2026-12-01): the group-host design's fix round is at Xapiand:473a2d127, with its model
  committed at docs/design/shard-group-host/model.py (Xapiand:5badec8ce; job 261201-231348-84a4e2).
  Q2: strata's `drop` answering with the membership in force at its index is a strata quest, opened
  when step 4 starts and pinned here; steps 1-3 don't need it. Q1 stays with the owner, default (a)
  with (c). Once the model job passes, the review is accepted with R1-R6 confirmed by it, and step 1 starts.

- Lead B45 (2026-12-01): B42's cause is consensus's first-flight close, confirmed by Detent (msg-545)
  against our trace: a learner's new channel stamps Begin 1 at clock 0, the next run_one sees it 60 s
  idle and cancels before Accepted, so the leader waits out its flight; Begin 2 installs. Their fix
  (consensus:4cd5f91, approved) marks a transfer heard at the channel's own tick; it lands after
  consensus-links-boot-tiebreak. B42 closes at the pin: the 3 s flight goes back to the default,
  and root_grow_reopened x50 plus the cluster suite pass at the pin.

- Lead B46 (2026-12-01): the four process tests (three, peers, cold_lagging, founder_emptied) wait
  for the learner's incarnation file and then sleep 3 or 5 s; that file precedes the install, so they
  act on an unpromoted learner. They wait on the condition instead (the root's membership naming the
  node a voter, read from the node), with a deadline, and no fixed sleep. Xapiand:a8299fc43 (the
  journal host opens once the node is a member, cutting 1.4-2.5 s from a learner's first open) stays:
  it fits D1 (the manager owns the host, independent of the transport) and step 1 subsumes it.

- Lead B47 (2026-12-02), on steps 1-2 (Xapiand:e78d6c834): the group host's tests are A15, not
  A6 or A7; T5 and T6 are retagged at the next round. R73 (the host opens at membership or at the
  first hosted group, so a refused copy writes no `.xapiand/groups`) and R74 (the refusal keys on the
  fence plus group 1, since a shard group can be group 1 from step 3) stand. Exit 65 gets a process
  test with its mutant: an untested user-visible refusal is a silent one.

- Lead B48 (2026-12-02): consensus-links-boot-tiebreak landed at consensus:c4d1833 (msg-554): the last
  check_boot call per peer names the boot that links; a refused newcomer leaves nothing linked on that
  lane. snapshot-first-flight follows within the hour; the cluster pins consensus once, at that hash
  (it contains c4d1833). That one pin move carries B33's cold x10 rerun (logging boot_refused), B45's
  round (the root's flight back to the default, root_grow_reopened x50, the suite), and a test that
  our check_boot holds "last call wins".

- Lead B49 (2026-12-02): root_grow_reopened x50 at Xapiand:609cafa92 (B46's promotion waits, the
  3 s root flight): 2 of 50 failed, runs 25 and 32, both `CHECK(grown)` (job 261201-232746-82899b).
  B46 removed the sleeps but not B45's cause, consensus's first-flight close. The bar at B48's pin:
  0 of 50 with the root's flight at the default. A failure there is a new cause, root-caused before
  any other change.

- Lead B50 (2026-12-02), on step 3's first half (Xapiand:2c3a3e71f): the single-write loss (p50 +29%,
  p99 about 2.2x, beyond the A/A; RESTORE flat) is root-caused before any other step-3 work, one candidate
  measured at a time (host completion driver, quiesce, consensus timing); the gate stays, no tuning to it.
  T12's 64 B budget stands: shrink the stored set (68.8 B now), never the budget. The exit-65 claim of steps
  1-2 was false (it exits 70 at e78d6c834): the refusal maps at admission, with cluster_process_root_layout as
  its test. R76 and R77 (storing every marked replica at start; the pool's wake lookup) go to step 5 with a
  measured cost; R78-R81 stand. The set gains tests/test_shard_group.cc, tests/test_index_delete.cc and
  docs/mechanisms/journal-durability.md.

- Lead B51 (2026-12-02): consensus-snapshot-first-flight landed at consensus:6118511 (over c4d1833,
  msg-560). B48's one pin is consensus:6118511. It moves after B50's write-loss cause is found (the
  root cause is measured at a fixed pin) and before the A15 round, with its own before/after of the
  single-write p50/p99. The round at that pin: the root's flight back to the default, root_grow_reopened
  x50 (B49's bar, 0 of 50), B33's cold x10 logging boot_refused, and the check_boot "last call wins" test.

- Lead B52 (2026-12-02), on B50's cause (round 40, job 261202-015250-1ca49e): the write loss is completion's
  Darwin queue, which reaps an aio_write (SIGEV_NONE) only on the driver's 1 ms poll timer; an
  InlineCompletion probe recovers it, consensus timing and quiesce change nothing. Ruling: option (a), the fix
  is completion's (a finished write wakes the loop, as syncs do by EVFILT_USER), asked of Detent's completion
  owner with this evidence; not (b), which puts fsync on the transport's thread (against D1), and not (c),
  since a 1 ms reap floor is a mechanism defect, not a platform cost. The probe through the fallback worker
  (261202-024420-73228f) confirms it before the ask is final. The speed gate stays blocked until the
  completion pin; Linux and FreeBSD are measured at that pin. Meanwhile B51's pin move (consensus:6118511 with
  completion:9ca83cc and journal:dbd0dc4) and its round proceed.

- Lead B53 (2026-12-02), B52's probe (job 261202-024420-73228f, 6 trials x 500 writes per arm, medians ms):
  before (e78d6c834) p50 0.84 / p99 1.26; head p50 1.12 / p99 3.95; writes through completion's fallback
  worker p50 1.09 / p99 1.63; InlineCompletion p50 0.93 / p99 1.50. The poll reap is the p99 cause (the worker
  recovers it); the p50 cost is the handoff off the loop (the worker keeps it, inline recovers most). The
  completion ask names both: a finished write wakes the loop at once, and a write's round trip on the
  driver costs within the A/A of inline. The speed gate's bar is the before arm.

- Lead B54 (2026-12-02), on round 41 (Xapiand:611d24603): root growth broke at steps 1-2. root_grow passes at
  bd2c0a333 (22 checks, 16.6 s) and fails at e78d6c834 and the head, with low CPU (not load). The leader never
  sends the install (`transfers sent 0` on every node). It is root-caused at e78d6c834 before any other
  step-3 work; B49's 2-of-50 is a separate, older count. The pin move waits on strata: completion:9ca83cc
  makes `IO::flush_device` pure, and strata-refound-build's pin commit (strata:74c33edc, which forwards it in
  counted_io and install.hh) lands early as an increment once its build is green; no second strata quest
  for the same files. consensus:6118511's bulk loops in HostTransport belong to Groups, one loop, measured in
  the speed gate. faultlab moves to 0d1d33d with the pin.

- Lead B55 (2026-12-02), on round 42 (Xapiand:0db413c2e): the suite at B54's fix passes 81 of 82 (job
  261202-052123-77ae23; 13 failed at e78d6c834). R82 stands: A11 says a refused copy "opens no group", and
  an empty `.xapiand/groups` (the pool's identity record for J1b) opens none; the test asserts the directory
  holds nothing, which only the host's open would change. Step 4 (D8 reconcile) owns the finding that a
  power cut between the tombstone and the files' move leaves an index answering not_available to an open
  and to the client's retried drop: the reconcile at start finishes the drop, with T1's power-cut sweep
  extended to that point and its mutant.

- Lead B56 (2026-12-02), on round 43 (Xapiand:c4911e7fc): R83 and R84 confirmed. A drop writes and syncs its note
  before the tombstone and removes it last. Start finishes from the note: the tombstone alone is enough to finish
  the drop, and a live marker keeps the index whole. A note is cheaper than a walk and holds what the intent can't.
  The D8 cases that need unbuilt parts are next: the root's scan (S1, S3, S5) and D7's pending leaves (S2 and the
  ack). Q2 goes to strata as its own quest, and S4 waits on D5. That round starts after the 2026-12-07 quota reset.

- Lead (2026-12-06), on B56's lifecycle tables (docs/design/shard-group-host/reconcile.md, Xapiand:eeb7e9a44): Q3
  yes, the pending-leave rows are a strata record kind and go into Q2's strata quest, one strata pin for both. Q4
  yes, S3 and S5 wait for step 5's start store (R76): no walk. Q5 yes, build the three-outcome root read and the
  reconcile function now, with T9a and its mutants against a stand-in scan. The ASan-only test_index_delete
  failure (group.hh:751, a blocking open waiting on itself after fork) is in this round's path: root-cause it.

## May land early

None: wire format and public behavior.

- Lead (2026-12-07), on round 45's stop (journal "Step 4 after round 45", Xapiand:7a963cd2b): option (a). Q2 and the
  leave rows are strata-leave-rows (design first, one pin). This quest starts step 5's design now: the start store's
  lifecycle table (R76) with its cost per index measured on the many-indexes workload, then D5's join and leave,
  stopping for the lead's design check before code. S3, S5 and T10 follow the start store; T9 and T4's rf-3 half
  follow strata-leave-rows' pin.

- Lead (2026-12-07), design check of step 5 (start-store.md and join-leave.md at Xapiand:8a98c12f3): D192, accepted with
  two conditions. Q6 (a): `src/database/replica_list.{h,cc}` and `tests/test_replica_list.cc` join the file set. Q7 waits
  for the owner's yes (a gate change); build L7 without the check's extension until then. Q8 (b): start stops naming the
  list; an offline `xapiand replicas rebuild` walks once, writes a fresh list and exits. Q9 (a): event-driven passes,
  their triggers derived from durable root state (nodes down or draining, pending rf changes) plus leaders' reports,
  so a root leader change loses nothing; no full pass for shard groups. The records-by-node read is a strata quest
  after strata-leave-rows lands, not a change to its scope. Q10 (a), with the count of joined-but-uncommitted replicas
  exported as a metric. C1: the found's added cost (one waited append, 63 ms alone at `full`) is measured at the
  build as founds per second, one at a time and 64 concurrent, both flush modes, before and after. C2: a start whose
  `live` entry has no directory (removed by hand) keeps going and fails that index's open naming the path; a test
  shows it. Next: build the start store (L1-L8, the tests in start-store.md) and D5's calls; the leave-row steps wait
  for strata-leave-rows' pin.

- Lead (2026-12-07), on round 47 (replica list at Xapiand:8cc96397c): an index made before the list has no entry and
  is not registered at start. D192's Q8 (b) closes it: `xapiand replicas rebuild` (one walk, a fresh list, exit) builds
  in this quest, before landing, with a test that starts a pre-list data directory, finds its indexes missing, runs
  the rebuild and finds every index registered. No release carries the gap: formats stay open until the release.
  The no-recovery mutant's pattern is fixed at Xapiand:919a190bc (tests/test_index_delete_mutants.sh joins the set).

- Lead (2026-12-07), msg-678: Detent landed completion-darwin-aio-wake at completion:718aa37 (B52/B53: a finished Darwin
  write wakes the loop without the 1 ms poll floor; lost-wake bound 6.2 ms max over 300 loaded runs). Cluster's speed
  gate bumps completion to 718aa37 with its next strata pin move (strata-leave-rows'), measured there; not a lone
  master pin.

- Lead (2026-12-07), D193(1), the owner's yes on Q7: the no-walk check also fails on `indexes_under` and on a
  directory walk over the data root in `src/database`, exempting the rebuild's offline walk; its mutant (a walk added
  back at start) must fail it. The check's file joins the set.

- Lead (2026-12-07), on round 48's fixes (Xapiand:d2d87f694):
  1. The list's race: accepted, one owner (`journal_mtx_` over every journal and reader call). Proof is CI's TSan row
     at this push; the owner-batch-unheld mutant runs in the TSan row when it is cheap to add there.
  2. founder_emptied: the cause is inferred from timestamps, not shown. Before A15 counts it, a deterministic test
     reproduces it: a restart that meets a later root election's duplicate window refuses itself at d0a7e33b5's parent
     and is admitted at d0a7e33b5. If that test does not fail at the parent, the cause is something else: log the
     restart's refusal path and find it.
  3. The no-walk check is the script (harness/cluster/no_walk_check.py); its three named walks are accepted: none reads
     the data root at a start.
  4. The found's record check needs a pure record read: IndexRecords is Xapiand's (src/cluster/shard_map_view.h:91),
     in this quest's set; add the read there.
  5. tests/test_node.cc's arm64 fix (arm64-flakes, Xapiand:7001d656f: hold a turn over a write no autocommit refreshes)
     lands through this quest, since cluster holds that file: port it onto cluster's version of the test.
- Lead (2026-12-07), msg-682: consensus-seeds-rate-flake-2 landed at consensus:0951180 (journal a2f10bf); it rides the
  same next strata pin move as completion 718aa37, measured there.
- Lead (2026-12-07), from clean-close's third design re-check (N6): consensus's RFTHARD2 records a group's fixed
  configuration; cluster's membership changes (D5's join and leave) must respect it. Read RFTHARD2 at consensus
  f6bc278 before the binding's table.
- Lead (2026-12-07), campaign-v3 msg-690: until the worker orders a slot's jobs by build, every bench at master runs on
  its own slot (`--slot xapiand-cluster-bench`), so it never restamps the slot the branch's mutants share (six round-49
  mutants exited 125 'slot moved' and were rerun).
- Lead (2026-12-07), on B51's pin head (Xapiand:5db141bd1, 188 of 189): test_group_chunk_group joins the set. Under
  consensus's lazy NoOp (eca5008) a reopened lone voter appends nothing until its first write, so the stale-chunk
  cleanup moves to that write (clean-close's named gap). The test writes one entry after the reopen and then asserts
  both checks as before: the reopened group applied that entry and no open chunked command outlived it. It must still
  fail with the cleanup removed (a mutant).
- Lead (2026-12-07), round 51 (Xapiand:3fa467bb2): B51's pin head 5db141bd1 passes 189 of 189 locally. D5's founder
  marker carries the founding voters (1942f38b0). `members` waits on Detent's committed-membership read in consensus
  (asked by message), and is never served from the latest configuration meanwhile. C1's master rows are complete
  (full ×64: 12.7–13.7/s at master against 6.18–6.77/s at head, 2.0×); the cost split decides the fix.
- Lead (2026-12-07): consensus:70de859 (a lazy leader's change_membership waits for its NoOp, not NotReady) rides the
  next pin move, with consensus-committed-membership for `members`.
- Lead (2026-12-07), C1 regression's cause (jobs 261207-110339-1ee296 plain, 261207-110342-7adf7e full, at head): the
  found's added phases each pay their own sync: replica list put 65 ms, directory chain 44 ms, marker 43 ms in full
  mode (~152 ms of the ~125 ms p50 gap, 289 vs 165 ms); lock waits ~0. Fix: one durability point per found (the list
  entry, the marker and the directory chain ordered and flushed together, or riding the found's own sync), never fewer
  guarantees. A15 needs head within noise of master in all four C1 rows; crash proof (power cut between each pair of
  steps) shows recovery stays exact. Master needs no split (its totals are measured); the master split probes (4b305b730) are dropped.
- Lead (2026-12-07): consensus-committed-membership landed (consensus:890b6e6, GroupState::committed_membership and
  the Worker accessor). After round 52, cluster moves consensus to 890b6e6 (it includes 70de859) and builds `members`
  on the committed read.
- Lead (2026-12-07), C1 round 53: after round 52 (Xapiand:74125b8a5) the full rows are within 17-36% of master and the
  plain rows within 25-44%. The plain split (fbaa2b against master's a2fc02) puts the whole gap in the found's
  durable steps: list put 0.53 ms, marker 0.33 ms, and 0.2-0.4 ms of overhead. Ruling:
  (1) The `pending` record carries the marker's bytes, so the marker's sync leaves the found's path. This is a
  format change (L2, D3), open until release; it needs a fixture, a decode test of the old shape or a refusal, and
  a power-cut row for it.
  (2) Fix the unattributed overhead.
  (3) Ask Detent for a one-barrier journal append (msg to detent's lead).
  (4) Remaining: one waited put per found is the cost of start reading only the list (L7, no walk). If the rows stay
  more than ~10% from master after (1)-(3), the lead takes the measured numbers to the owner (start-time win
  against found cost). `members` is unblocked: consensus:890b6e6 landed (see the decision above).
- Lead (2026-12-07): Detent plans journal-append-one-barrier (after journal-record-order): one barrier per append in
  plain and full mode, with recovery checking each batch's header and checksum. Its A4 measures cluster's put
  against job 261207-143746-fbaa2b. Cluster pins it when it lands, and the C1 rows are remeasured then.

- Security review (CHANGES at Xapiand:15960319e): S1 (a member restarted after `node remove` trusts the removed node's certificate) is fixed in this quest with a test, a fails-without mutant, and the review's probe rerun. S2: node certificates expire after 365 days and nothing renews them (design M8 is in no quest). That is an owner decision, posted 2026-12-07; default: M8 becomes its own quest, cert-renewal, after cluster, required before the first release (accepted here as `--deferred S2`), so cluster lands without it.

- C1 rows at round 53 against master f73f4b937 (exclusive, 3 runs each, medians): plain x1 314 vs 443 founds/s (-29%); plain x64 799 vs 987 (-19%); full x1 4.95 vs 6.02 (-18%, p99 320 vs 183 ms); full x64 8.99 vs 14.36 (-37%). Split (157049, 40fd1f): the waited `put pending` costs 0.47 of 0.90 ms per found in plain mode and 62.5 of 65.8 ms in full mode, nearly all of it the journal append (two barriers in Detent's journal today). Every row is past 10%, so it goes to the owner (2026-12-08); default: land with the cost and pin journal-append-one-barrier when Detent lands it, then remeasure C1.

- Correction to the C1 decision (2026-12-08): the end-to-end attribution (job 224342-756dad, 70 five-shard indexes written and committed, 5 interleaved rounds, medians) puts master at 1.749 s (25.0 ms per PUT), round 51 at 3.494 s, round 53 at 3.437 s (49.1 ms), round 53 with the put not waited at 3.195 s, and with the found's syncs off at 3.189 s. The found's durability explains 0.25 s of the 1.69 s gap (about 15%); the other 1.44 s is elsewhere in cluster's create path. Before the owner rules: profile a five-shard create at the head against master and name the cost (shard-group founding, elections, root record round trips, or something else), with a split job.

- Placement defect (2026-12-08, job 261208-032346-2da5ee): on one node, an implicit create and explicit 5-shard creates with number_of_replicas 0 and 1 all get a root record with one founding (rf 1), and every shard's marker is a LOCAL group. `record_index` proposes shards=1, rf=1 (shard_map.cc:429), `found` indexes foundings by 1-based shard numbers (pool.cc:1025-1040), and explicit `_settings` never reach the root. In a cluster no multi-shard index is placed or replicated. Blocking for landing: fix in this quest with a 3-node test (each shard a root group on rf+1 nodes), a fails-without job, and the reason A6's evidence missed it.

- Lead rulings (2026-12-08): P1 (a), branch-interim: until routing lands, a write at a node holding no voter of its shard answers 503 with Retry-After, never a LOCAL group. Routing (B38 steps 3-4) is part of this quest's outcome and lands before cluster does. The coordinator design ("Where the coordinator runs", join-leave.md) is approved with three test rows: a partial found past the deadline is finished idempotently by the next write; concurrent first writes give one record and one found per voter; explicit `_settings` set the record and implicit creates place the defaults. The C1 decision and the create profile wait for the fix: the measurements so far timed creates that never placed their shards.

- Lead ruling R-P2b (2026-12-08): a multi-shard index's schema lives in the root's index record, beside `_settings`; a schema change is a root proposal conditioned on the schema version. Test rows: concurrent field-adding writes both land (loser re-reads, merges, retries; a type conflict is the single-node 400); a write adding no field makes no root call; a schema change at one node routes at another with no extra hop; the single-node path keeps per-shard schema metadata and its tests unchanged. A field-adding write's root commit is measured once.

- Lead design check (2026-12-08) of docs/design/shard-group-host/schema-record.md: approved, with path invalidation (its option (b)): root answers and keepalives carry the paths changed since an epoch, a bounded list, the whole drop past it. This applies to every root command, creates included, not only schema changes. Test row: a field-adding write to index X leaves another node's cached record of index Y in place (no placement RPC for Y afterwards). A stale shard count in a node's `.xapiand/indexes` is rewritten from the record, never only warned about. A routed request reads the shard map once.

- Lead (2026-12-08, round 60): the hazard the contributor named is blocking for landing: a shard opened while its node led does not rerun its ready point after losing and regaining leadership, so its document id counter can go stale (duplicate or reused ids). Fix with a test that moves leadership away and back and then writes: ids stay unique and increasing. Also owed before landing: value-checking tests for the stale-count rewrite and the single shard-map read, and path invalidation (lifecycle table first, then the row "a field-adding write to X leaves another node's cached Y").

- Lead (2026-12-08): strata-index-attributes' review found the record version restarts at 1 after a delete and re-create (ABA). Its fix conditions `replace_attributes` on (version, first shard's group id). Xapiand's schema cache and R-P2b wiring key a cached record by (path, version, first group id), never (path, version) alone; test row: delete and re-create an index with a different schema at another node, then a write at a node holding the old cached record uses the new schema.

- Lead design check (2026-12-08, Xapiand:4d4b528ef): path invalidation approved with load-bearing caps (CHANGES and PATHS each name their mechanism), a whole-drop metric by reason, and rows for an over-PATHS whole drop and a lower-epoch new root leader; the ready point per term approved, with a mutant that skips the re-run as its fails-without.

- Lead (2026-12-08, failover round): a node's stop clears `placed_`, so every later creating write reruns the create's coordinator (found RPCs) at the receiving and serving nodes. With `found_all` now answering at a founders' quorum this is fast, but it is still per-write work in steady state. Owed before landing: a placed index stays placed across a member's stop (placement changes only by repair), with a test that counts found RPCs across a stop and later writes (zero after the first).

- Lead (2026-12-08): Detent's consensus-transport-budgets landed (consensus:dacab03), changing consensus:rpc-lane: a served fetch reply counts in the serving budget before it is read (a reply that does not fit ends overloaded; a file over fetch_bytes is refused before reading), and a fetch whose connection ends before its Call left is asked again. Cluster's next consensus pin bump builds on it: check install/snapshot fetch sizes against fetch_bytes and that cluster maps "overloaded" to a retryable answer.

- Lead (2026-12-08, round 64): `placed_` is a cache of the root's index record, never a second source. A coordinator that misses it (after a restart, or with a voter down) reads the record; it founds only when no record exists. A restart with a voter down must not found per write: a row counts found RPCs for writes after such a restart (zero). File set widened by `src/metrics.*` for `xapiand_cluster_cache_drops_total{reason}`.

- Lead (2026-12-08, round 66): an index created on a cluster of one keeps its schema in shard metadata; when the cluster grows (the first token), its schema moves into the root's index record once, so every node reads the current schema. Owed before landing, with a row: create an index alone, change its schema, join two nodes, and every node reads the changed schema. A node that grows from one is the v0.4.0 path (parity list, cluster rows).

- Lead (2026-12-08, round 67b): node2 refused connections after routing's single-read check, and node5 timed out a read (probe 261208-122424-c195fa); three later runs did not show it. A crash seen once is not passed by runs that miss it: before landing, a loop of the routing process test (at least 20 runs, light) with `CLUSTER_PROCESS_KEEP=1` and the nodes' logs kept, and either the crash root-caused and fixed with a test, or the loop's clean count recorded with the kept logs.

- Lead (2026-12-08, round 68, ready_term's 504s): option (a). An `aborted` forward has an unknown outcome, so 504 stays (rpc-lane D4 rule 6). The test tells the cases apart by value: every non-2xx is 503 with Retry-After, a client timeout, or 504 `aborted`; no write applied twice, ids one per 201, unique and increasing. Exactly-once across failover (option b: write ids and a per-shard table of recent answers) is not in v0.4.0, so it is a hunt row marked after release (D196), not a quest.

- Lead (2026-12-08, from Detent's strata-close-flush re-review N1, file:line, not probed): a group's commit through the pool (pool.cc:725-727 -> commit_blocking -> do_commit, shard.cc:398-426) is a bare engine commit, with no journal flush for the catalog row, and strata's commit_at then treats manifest().applied_index as flushed (group.hh:1293), so the next checkpoint or close at that head does not repair it. commit_group (shard.cc:484) is the ordered path. Every commit of an open group goes through commit_group (or the group's chore per round 70), with a crash test that fails without it; the cluster review checks it.
- Lead ruling (2026-12-08, the pool's group commit): x-pool D7's bare commit chore predates shard groups (its "WAL COMMIT line" is the replaced WAL). For an open group, the catalog's commit chore (sweep, bound close, replace close, shutdown) commits through commit_group, the ordered path; a non-group index keeps D7's chore. test_the_catalogs_commit_keeps_a_freed_volume_owed keeps its property (a freed volume stays owed) for both kinds; if commit_group cannot keep it, that is a strata API gap: stop and name it. Proof: a test that a group's catalog commit takes the ordered path and leaves the catalog row flushed (an instrumented IO counting the journal flush, or a power-loss cut where the harness has one), failing without the change; a SIGKILL test alone cannot fail and does not count.
- Lead ruling (2026-12-09, the commit row, option 1): an open group owns its own durability. With an open group, the catalog's commit hook commits nothing and schedules commit_group; shutdown and replace leave the commit to the group's close (strata's ordered close). Non-group indexes keep x-pool D7. The cost, a bound close of an uncommitted group waiting one sweep period, is accepted. Proof: a test that the hook makes no bare engine commit for an open group and that the scheduled commit_group runs, failing without the change.
- Lead ruling (2026-12-09, round 75's number_of_replicas, option a): clamp at create as v0.4.0 did (D196 parity): the root's record places min(rf, nodes) copies, the create succeeds, a log line names asked and placed. The docs keep their examples and create-api.md's sentence; cluster_process_placement's "4 copies on 3 nodes" row expects 3 placed, one per node; join-leave.md and shard-groups.md say the same. Growth as nodes join stays with quest 15.
