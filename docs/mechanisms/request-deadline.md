# A request's deadline

A request has one deadline, `request_budget` (8 s, src/cluster/deadline.h) from when its body is
complete, and every wait it causes takes a share of what remains (shard-groups.md, "One request
deadline", has the shares and the four `WaitBound` makers). This note says when that deadline
starts and lists every wait on a request's path with the source of its time.

## When the deadline starts

`deadline_of(request)` (src/server/search_views.cc) is `max(Request::begins, Request::received) +
request_budget`, and a relayed request's is its relay's (below). `received` is set when the request's body is complete:

| Body | `received` | So the deadline is |
|---|---|---|
| none, or buffered (the http library reads it whole before the handler) | at dispatch, just after `begins` | from its arrival |
| streamed (a blob past the buffered cap, a RESTORE or bulk stream) | at dispatch, then again at the stream's end (`Request::read_chunk` meets eof) | from its arrival until the body ends, from the body's end after |

The transfer of a streamed body is the client's time, not the server's: a 40 MiB blob that takes
8 s to arrive still has the whole budget for the work after its body. That work reads the
index's record from the root (`ShardMap::stamped`, the schema check in `index_uploaded`) when a
change of the record erased the node's cached copy mid-body (`ShardMap::changed`); with a
deadline from the arrival that read would start past it and answer 503 "The root's record of
... is not available".

A view computes `deadline_of` where it needs a bound, so a value taken before a streamed body ends
bounds the waits before it, and one taken after bounds the rest:

- `index_streamed_blob` re-bounds its handler after `upload_stored` returns
  (`db_handler.part(bound_of(request))`): the record read and the indexing of the uploaded blob
  take the deadline from the body's end.
- A relayed request's serving node builds its own Request when the relay arrives and runs it by the relay's
  deadline (`relayed_deadline`, src/server/http_relay.h), never a fresh budget: at a peer, the forward's call
  deadline less `reply_allowance` (250 ms, src/cluster/write_route.h: the reply's serialization and one hop back);
  in process, the relayer's own. Every wait at the serving node so ends before its relayer stops waiting, and its
  answer, 2xx or 503 busy, reaches the relayer within the forward's share. A forward that arrives, or whose body
  ends, with less than the allowance left is refused busy (`unavailable`) before it runs (`serve_forward_write`).
- The forwarder's call that carries a stream (`RpcWritePeers::forward_stream`,
  src/cluster/write_route.cc) has the request's deadline plus 1 s per MiB, fixed when the call
  starts: the transport sends a call's deadline in its first frame. A relayed stream that arrives
  slower than about 1 MiB/s past the budget answers 504 at the forwarder.
- A RESTORE's or bulk's parts each take `part_of(request)`, a budget from where the part starts.

Tests: tests/cluster/test_request_deadline.py streams a blob over 11 s while a document with a new
field changes the index's record 3 s in, at the copy's node (served in place) and at a node with
no copy (relayed); both answer 2xx within the budget of the body's end.

tests/test_relay_deadline_http.py: three nodes, one shard at three copies; a relayed write whose serving node waits
past its forward's share (XAPIAND_RELAYED_WRITE_DELAY) answers 2xx with the document stored, or 503 busy inside the
share with it absent, never 504; a forward routed 100 ms before its deadline (XAPIAND_ROUTED_WRITE_LEFT) is refused
busy at once, its document absent.

## Who states a bound

Every API that waits on the cluster takes its caller's `cluster::WaitBound`, with no default:
the caller says which deadline it waits under, and an API never makes its own.
`XapiandManager::resolve_index_endpoints(endpoint, bound, ...)` is one; its call sites:

| Call site | Bound | Why |
|---|---|---|
| search_views.cc `resolve_index_endpoints(request, ...)`, the `.xapiand/indexes` resolve of a settings view | `bound_of(request)` | a request's path |
| wide_search.cc `resolve` | the search's bound | a request's path |
| schemas_lru.cc, a foreign schema's read and save | the handler's bound | a request's path |
| lua/processor.cc `read_foreign_script` | the request's bound | a request's path |
| manager.cc `follow_record_impl` | the resolve's bound | a request's path |
| index_delete.cc `run`, a node-local index's delete | the delete's bound | a request's path |
| index_delete.cc `drop_rest`, the settings deletion | `unrequested` | the local steps past the first drop, unrequested |
| index_resolver_lru.cc `save_shards`, `save_settings`, `load_settings` | `unrequested` | detached work no one request owns (below); `.xapiand/indexes` is node-local and asks no root |
| manager.cc `resolve_index_endpoints_impl`, `follow_record_impl`, `checked_settings`, into `IndexResolverLRU::resolve_index_settings(path, bound, ...)` | the resolve's bound | a request's path: its waits on the settings' read and save |
| manager.cc `SchemaMoves::attributes` | `unrequested` | the schema move of a first token |
| handler.cc `restore_documents`, main.cc `resolve_index_endpoints` | `unrequested` | the command line's dump and restore |

tests/test_request_deadline.cc checks that a call naming no bound does not compile.

## Waits a request reaches

| Wait | Source of its time |
|---|---|
| `wide_search::Pins::take`, a wide search's batch in the pins' line and at its head waiting for room | the request's deadline (`DatabaseHandler::search_batch` arms it as a token; past it the search answers 503) |
| `ShardMap::found_here`, a placement's local founds one after another | the create's deadline: settled or past it, the rest answer unfounded at once |
| `RpcWritePeers::forward_stream`, a streamed body forwarded to the leader | the request's deadline plus 1 s per MiB; a body that yields other than its length cancels the call |
| `ShardEndpoint::take_turn`, an index's turn (src/database/pool.cc) | the pool's turn timeout (DB_TIMEOUT, 30 s) or the request's deadline, the earlier; past it `busy` (a 503). `unrequested` work (the autocommit, the shutdown's close, FLUSH) takes the timeout alone. Every caller names its bound and token: a `Shard`'s are its request's |
| `ShardEndpoint::caught_up`, the group's quorum probe of a linearizable read, a refresh, and the turn after an ack=none write | the request's deadline, as a token into `read_applied` (`driver().read`): past it `not_available` (a 503). The apply that follows the probe never parks: see "The apply after a read's probe" below |
| `nudge`, this node's leave of a tombstone a write meets | one leave runs per path (`leaves`, a SingleFlight); a write that meets the tombstone while it runs joins it by the request's deadline, then reads the root. A peer's ask to leave (a relayed DELETE) runs its own leave: the ack's stamp orders the two |
| `nudge`, a peer holder's ask to leave | min(the request's deadline, 5 s) |
| `checkpoint_in_turn`, the turn a pinned proposer (an upload's chunks) takes for a checkpoint of a full log | the turn timeout and the request's token: the chunks stream in the client's time, before the deadline starts |
| `ShardEndpoint::commit` joining another holder's commit flight (the autocommit's, `unrequested`) | as a turn: `turn_deadline(bound)` and the request's token; past it `busy` (a 503), the flight going on (D208) |
| a write's proposal through the shard's group (`propose_entry`) | the placement is a local append on the leader's loop (an exclusion); the turn holder's token (`turn_cancel_`, set by `take_turn`, empty on a document write) may end it, and a cancelled placement may still land, so the turn's next holder catches up first (`unapplied_`). strata's quorum wait after the placement takes no token: it ends when the replica applies the entry or the group closes |

## The index gate's waits end (A8 G1)

`IndexGates::write`, `enter`, `remove` and `pass` take the request's bound and token; past the
bound a waiter answers 503 with Retry-After (`busy`). `unrequested` waits (a detached leave, a
start's) arm no deadline: they wait out the writes, which end by their own bounds. The deadline's timer
runs on the pool's control loop (`IndexGates(timers)`), so a gate taken off any loop arms it. The table extends the gate's (index-delete.md, "The index gate") with one
column: a waiter's bound ends, by its deadline or its token.

| State \ event | a waiting write, entered write or pass ends | a waiting delete ends |
|---|---|---|
| free (no entry) | (none: nothing waits) | (none) |
| writing(n) | (none: nothing waits) | (none) |
| draining(n) | it leaves with a 503; still draining(n) | removers-1 and removes_-1; the last one: writing(n), the waiters wake and run |
| deleting | it leaves with a 503; still deleting | removers-1 and removes_-1; still deleting |

Each row mirrors `release`: under `mtx_`, a leaving delete lowers `removers` and `removes_`, takes
the entry's event to set once unlocked (a write and a pass wait on `removers == 0`: without the wake
they would sleep to their own deadlines and answer a false 503), and erases the entry when it is
idle, so an entry exists only while its path is held or awaited (`size()`). A leaving write, entered
write or pass changed no count before it acquired, so it only stops waiting. The waiter's token wakes
it through the entry's current event: its callback takes that event out under `mtx_` (when it is
still the entry's) and sets it, so the other waiters on it wake, find their state unchanged and wait
again on a fresh event, never on a set one. A 503 here never follows a committed tombstone: the gate
is taken before any step of a delete (index-delete.md, "The delete intent").

Tests (tests/test_index_delete.cc): a PUT behind a delete whose wait ends proceeds at once, not at
its own deadline; the same when the delete wakes past its deadline with no token callback run for it
(the test seam `index_delete::counted` holds it after its count, so only the leave's own wake can
wake the write); a write behind a held delete answers 503 at its deadline and leaves `size()` as
before; a pass the same.

## Shared settings loads and saves (A8 W2, D208's shape)

D208: shared work is `unrequested`; each requester waits under its own token. An index's settings
are read and saved by work detached from every request (`SingleFlight::join`, src/single_flight.h):
the first requester posts the work to the pool's control loop and every requester, that one
included, waits for it by its own bound (`bounded` in index_resolver_lru.cc: a token at the bound's
deadline on the requester's host). Past its bound a requester answers 503 with Retry-After (`busy`);
the work goes on to its end and publishes into the cache. Three flights take this shape:

- `settings_loads`, keyed by the index: a first use's read, shared by every use that misses the cache
  meanwhile (D11's one read).
- `settings_saves`, keyed by the index: a save (`save_and_publish`: `save_settings` with its
  `save_shards`, then the cache). Saves of one index take turns: a requester joins the save in flight,
  then puts its own settings over the ones that save stored and saves again only if they change them.
  Concurrent first writes of a new index so make one save, not one each: their saves never race in
  the settings document's read-merge-write (put-fresh-409: that race's conflict escaped as a 409).
- `settings_own`, keyed by a number per flight: a request's own reload (after a version conflict). A
  reload is per request, so no other request joins it.

A requester answered 503 may still see its save land: the save runs to its end, stores the settings
in the cache (unless an invalidation ran after the request's read), and a retry finds them saved.
A token ends only its own requester's wait, never the shared work.

A save holds the index's gate for its own life (`save_gate`: an `enter`, taken by the requester before
it joins or posts the save and passed into the save's frame), as the request's own write held it before
the save was detached. So a delete waits for a save already in flight, by its own bound (G1, busy past
it), and runs after it: a request answered 503 never leaves a save that lands after a delete of its
index. The requester holds the path's write gate already, so its `enter` is taken at once; a caller
holding none waits only while a delete holds the path.

SingleFlight has two shapes. `join` (above) detaches the work because a settings read or save is no one
request's: a requester that leaves by its bound must not end it. `run` keeps the work inline under its
first caller's bound because its loads (schemas_lru's schema reads, `leaves`) take that caller's gates
and handler, which a detached frame would outlive; a joiner there still leaves by its own token.

| State \ event | a requester arrives | the work ends (value or error) | a requester's bound or token ends | the pool stops |
|---|---|---|---|---|
| none | `settings_loads`: the probe's cached value as the work's, else flying(1), the work posted detached (`unrequested`); `settings_saves`, `settings_own`: flying(1) | (none) | (none) | (none) |
| flying(k) | `settings_loads`, `settings_saves`: joins, flying(k+1) (a joined save's requester then saves its own settings over it if they differ) | the value published to the cache first, then every waiter wakes with it or its error; the flight is erased: none | that requester leaves with 503 (past its deadline) or cancelled: flying(k-1); the work goes on, and at 0 it still ends and publishes | the work's frame ends (run, or destroyed unrun): its `Lead`, the work's parameter, ends the flight as abandoned and every waiter runs it again, inline once no loop takes it |

What is watched: each waiter's own wake, set by the work's end or its token's callback. What a
lookup answers: the probe the cache; `flights_` the running work. With no control loop (the
shutdown, past `set_control(nullptr)`) the first requester runs the work inline, as `run`'s leader
does. Tests (tests/test_node.cc): a first use whose bound passes while its load is held answers 503
by its bound and a use that joined still gets the settings, read once; a save held past its
request's bound answers 503 by it and the settings are saved afterwards.

## Every wait the gate matches (A4, A8)

The waits of src are listed by the compiler, not by patterns. tests/test_request_deadline_census.py compiles every
src unit against a copy of the pinned task library whose wait primitives (an event's `co_await`, `async_mutex::lock`,
`sleep_for`, `sleep_until`, `await_asio`) and makers of an empty token, armed deadlines and cancel callbacks are marked
deprecated, so each use is a warning at its file and line, in any spelling. It fails when a file's count of a kind
differs from its expected counts, and when a wait it lists lies on no line that one row of this table names. An empty
token is counted, and the wait it feeds has a row. A site is a file, line and column, so two waits on one line are two
sites. It cannot see a use inside a standard template, a library's own waits (strata's `propose` and `read_applied`,
the catalog's pin, consensus's driver, http's `read` and `push`), the standard library's blocking waits
(harness/async_check.py, in CI) or a time point built by hand. It also cannot see:
- A call that leaves a src function's defaulted token (`pool.h`, `index_delete.h:211`, `single_flight.h:164`): the
  empty token is seen at the default, not at the call; the gate's patterns cover those callers.
- Code in a preprocessor branch the build drops: it is not compiled (none holds a wait today).
- A use under a deprecation pragma: the compiler reports nothing (src has none; the gate matches such a line).

The gate, tests/test_request_deadline_waits.py, is a regression net over this table: every line of src its patterns
match (event awaits, async_mutex locks, condition-variable and future waits, sleeps, SingleFlight joins, catalog pins,
read_applied and driver calls, proposals, take_turn, `now() +` deadlines, `unrequested`, `await_asio`, asio timers
armed, a body's awaited `push`) is named by exactly one row, a row names as many lines as it states, and a row whose
source reads `open:` fails. A statement is a line with its continuation lines while a parenthesis is open; each
pattern match counts on its own line, so a wait inside a lambda argument is a line of its own. A row names the matched
lines of its file whose statement, from that line on, contains its key, N of them when its key reads `` `key` ×N ``.
Event, future and SingleFlight names come from their declarations, in any declarator form. The gate says nothing
about a wait written another way: such a shape is a nit, and a wait in src with no row is blocking. Its patterns are
frozen; quest typed-waits replaces it with types (src/wait.h). tests/test_request_deadline_waits_selftest.py adds each
shape the gate claims to src in memory (a new file's shapes, a second wait on five rows' keys, a wait inside two
matched statements' lambdas, `unrequested` on a request's path, an asio timer and completion, a body's push, a row
made open) and fails when the gate passes one.

Each row's wait ends by a WaitBound or a token made from one (a shared load's joiner on a write has an empty token
of its own and ends with the leader's load, by the leader's bound); or is not on a request's or an RPC's path, its runner
named (a row for `unrequested` names who runs it); or is an exclusion, a holder doing bounded local CPU or I/O; or is
a library's own wait, ended by that library's mechanism, which the row names.

| File | Key | Wait | Source of its time |
|---|---|---|---|
| src/cluster/deadline.h | `now() + budget_` | `unrequested`'s deadline | 30 s from each wait's start: work no request waits on |
| src/cluster/deadline.h | `now() + request_budget` | `control_entry`, a control request's bound | request_budget from its head's arrival at the control socket; an RPC's bound, `rpc_entry` (rpc.cc), is the caller's deadline the call carries (`lane::Incoming::deadline`, A3 N-g) |
| src/cluster/deadline.h | `static const WaitBound unrequested;` | `unrequested`'s declaration | no wait: a declaration |
| src/cluster/deadline.h | `WaitBound WaitBound::unrequested{` | `unrequested`'s definition | no wait: 30 s from each wait's start (the row above) |
| src/cluster/deadline.h | `const WaitBound& unrequested =` | `cluster::unrequested`, its name | no wait: a name |
| src/server/search_views.cc | `now() + cluster::request_budget` | `part_of`, a relayed part's bound | request_budget from where the part starts |
| src/server/search_views.cc | `engine::sleep_for(delay.second)` | a test's switch (XAPIAND_PART_VIEW_DELAY) | no wait unset: a test's delay |
| src/server/search_views.cc | `engine::sleep_for(wait)` | a test's switch (XAPIAND_ROUTED_WRITE_LEFT) | no wait unset: a test's delay, to a given time before the request's deadline |
| src/server/search_views.cc | `engine::sleep_for(until - now)` | a test's switch (XAPIAND_RELAYED_WRITE_DELAY) | no wait unset: a test's delay, to the request's deadline at most (busy past it) |
| src/cluster/departure.cc | `rpc::Method::departure` | a departure notice | not a request's: the membership's, 4 intervals |
| src/cluster/departure.cc | `timer.expires_after(delay)` | the departures' driver and sweep steps | not a request's: the membership's departures |
| src/cluster/joins.cc | `rpc::Method::join` | a join's ask | not a request's: a joining node's, 10 s |
| src/cluster/joins.cc | `until = unrequested.deadline();` | a joiner's transport ask, its cluster record read at the leader (`request`) | not a request's: a joining node's handshake, which carries no deadline; 30 s, with the loop's stop |
| src/cluster/joins.cc | `await_asio<void(JoinAnswer)>` | a join's answer (`Joins::request`, the transport's join) | not a request's: a joining node's ask; its answer completes it, a relay by its call's 10 s or the root leader's record read and admission |
| src/cluster/joins.cc | `await_asio<void(Admission)>` | a join's admission at the root leader | not a request's: the join's; the root's `admit` answer completes it, at once when this node does not lead |
| src/cluster/node.cc | `rpc::Method::ping` | a peer probe | not a request's: the membership's probe interval |
| src/cluster/node.cc | `milliseconds(5)` | the pause between polls of the node's drains (`drain`: quiesce's seeds, unbind's transport per loop) | not a request's: the stop's deadline (D245), checked after each poll; 5 ms past it at most |
| src/cluster/node.cc | `answer.wait_until(deadline)` | a drain's poll on a loop (`on_loop`) | not a request's: the stop's deadline (D245), its slice ahead of the HTTP stop's graces for quiesce, whole for unbind; past it the poll is left to run there |
| src/cluster/node.cc | `return answer.get()` ×2 | a drain's poll on a loop (`on_loop`), its answer | no wait after `wait_until` answered ready; with no deadline (`stop()`, `~Node`), the caller's choice of none: in the process it runs only after the manager's bounded unbind answered true, where it polls nothing (docs/mechanisms/node-teardown.md) |
| src/cluster/node.cc | `p.get_future().get()` | the node's unbind, after its drains: two rounds on every loop before the parts go | not a request's: no deadline, the steps already queued on each loop, none waiting on the transport or a peer once the drains ended (docs/mechanisms/node-teardown.md, "the parts") |
| src/cluster/node.cc | `co_await pending->done` | an RPC's answer (`ask`) | the call's deadline, `ask`'s required argument |
| src/cluster/node.cc | `probe_timer_->expires_after(` | the probe's tick | not a request's: the probe interval |
| src/cluster/node.cc | `await_asio<void(std::uint32_t)>` | a peer's boot check (`check_boot`) | exclusion: local CPU, a post to the home loop that answers at once |
| src/cluster/membership_node.cc | `options_.timing.interval` ×3 | keepalives and probes, and the ticker's timer | not a request's: the membership's interval |
| src/cluster/membership_node.cc | `options_.dial` | a peer dial | not a request's: the dial timeout |
| src/cluster/membership_node.cc | `resolver::results_type)>(` | a seed's resolve (`dial_seed`) | not a request's: a seed dial, the dial limit as its token (`late_deadline`) |
| src/cluster/membership_node.cc | `await_asio<void(asio::error_code)>(` | a seed's connect (`dial_seed`) | not a request's: a seed dial, the dial limit as its token (`late_deadline`) |
| src/cluster/membership_node.cc | `recheck_.expires_after(` | a keepalive when a `duplicate` retry ends (M7) | not a request's: the membership's retry |
| src/cluster/membership_node.cc | `sweeper_.expires_after(` | the membership's sweep | not a request's: the sweep period |
| src/cluster/identity.cc | `certificate_lifetime()` | a certificate's expiry | no wait: a validity time |
| src/cluster/identity.cc | `steady_clock::now() +` | `join_cluster`'s limit | not a request's: the command line's join, its own limit |
| src/cluster/identity.cc | `sleep_until(due)` | `join_cluster`'s rounds with multicast off (with it on, the SeedListener's `listen(due)`, to the same `due`) | not a request's: the command line's join, each round ending at `due`, never past its limit |
| src/cluster/server.cc | `admission_changed.wait_for(` | a start waiting for admission | not a request's: the start's, 100 ms slices until it stops |
| src/cluster/server.cc | `map.paths("", 0, unrequested)` | the closed node's schema move, its index list (`move_schemas`) | not a request's: the closed node's own work, 30 s per lookup |
| src/cluster/server.cc | `unrequested.deadline())` ×3 | the schema move's record reads and attributes replace (`move_schema`) | not a request's: the closed node's own work, 30 s per lookup |
| src/cluster/groups.cc | `strata->driver().` ×5 | the consensus driver's state read and frame delivery | exclusion: local CPU, no wait |
| src/cluster/groups.cc | `driven.get()` | a group chore's start | not a request's: the node's start |
| src/cluster/groups.cc | `done.get()` | a call run on a group loop from off it (`on_loop`) | exclusion: local CPU on the loop (a status read, a registration) |
| src/cluster/groups.cc | `sleep_for(std::chrono::milliseconds(1))` | the groups' stop, each loop's driver | not a request's: the shutdown's, 10 s at most |
| src/cluster/membership_root.cc | `loop->driver().state(` ×6 | the membership group's state | exclusion: local CPU, no wait |
| src/cluster/membership_root.cc | `driver().dropped(` | the membership group's dropped frames | exclusion: local CPU, no wait |
| src/cluster/membership_root.cc | `driver().change_membership(` | the root's repair step | not a request's: the root's repair loop |
| src/cluster/membership_root.cc | `driver().transfer_leadership(` | the root's repair step | not a request's: the root's repair loop |
| src/cluster/membership_root.cc | `group->read_applied(std::move(fn), std::move(token))` | the root's records read at its leader (`read_by`) | its caller's token: `applied_until`'s deadline, the asker's (`ShardMap::answer`'s `until`: a lookup's own on the root leader, a served placement RPC's `rpc_entry`; the cluster record's (`cluster_record`): a control route's `ControlRequest::bound`, a served join RPC's `rpc_entry`, a joiner's transport ask and the CA driver's `unrequested`), with the loop's stop; the refresh's scan, the repair pass, a node record's re-read and the open's first read take the loop's stop alone (not a request's) |
| src/cluster/membership_root.cc | `f.wait()` | the root records' close | not a request's: the shutdown's, which has no deadline there |
| src/cluster/membership_root.cc | `f.wait_until(deadline)` | the root records' close | not a request's: the shutdown's deadline |
| src/cluster/membership_root.cc | `milliseconds(10)` | the root records' open, waiting for a leader | not a request's: the start's |
| src/cluster/membership_root.cc | `return f.get()` | the root replica's summary from the home loop (`replica`) | exclusion: local CPU on the home loop |
| src/cluster/membership_root.cc | `sleep_for(std::chrono::milliseconds(1))` ×3 | the root records' drop and close, waiting for a step under way | not a request's: the shutdown's deadline, the drop's work thread |
| src/cluster/membership_root.cc | `at_home.get()` | the root records' close, the home loop's step | not a request's: the shutdown's deadline (`in_time`) |
| src/cluster/membership_root.cc | `done.get()` | the root records' close of their group | not a request's: the shutdown's deadline |
| src/cluster/membership_root.cc | `timer_->expires_after(every_)` | the root records' refresh | not a request's: the refresh period |
| src/cluster/shard_map.cc | `now() + backoff >= until` | a placement's retry | the request's deadline (A1) |
| src/cluster/shard_map.cc | `now() + ask_bound, until` | a placement's ask | min(ask bound, the request's deadline) |
| src/cluster/shard_map.cc | `wait_until(until + late_answer)` | a blocking lookup's thread | the request's deadline, plus the answer's grace once it passed |
| src/cluster/shard_map.cc | `now() + backoff >= deadline` | a found's retry (S10) | the create's deadline |
| src/cluster/shard_map.cc | `future.get()` | a blocking lookup's answer | no wait: ready once `wait_until` answered |
| src/cluster/shard_map.cc | `make_shared<asio::steady_timer>(home_, backoff)` ×2 | a lookup's and a found's retry backoff (`again`, `found_at`) | the request's deadline: no retry is armed past it (`now() + backoff >=`) |
| src/cluster/shard_map.cc | `await_asio<void(std::optional<sp::namespace_record>)>` ×2 | a record's lookup (`record`) and a create's (`create`), on a request's path | the lookup's bound: `lookup(..., bound)` hands `bound.deadline()` to `lookup_until`, whose answer, unknown past the deadline or at the quiesce, completes it; that holds where a remote root answers. On the root leader `ShardMap::answer` takes the same deadline and arms the root's read with it (membership_root.cc `applied_until`); a create's and an attributes replace's quorum waits are strata's own |
| src/cluster/shard_map.cc | `await_asio<void(membership::RootRead)>` ×2 | a stamped record read (`stamped`) and a record read (`read`), on a request's path | `stamped`: its caller's deadline, handed to `lookup_until`, whose answer, unknown past it or at the quiesce, completes it; `read`: the lookup's bound: `lookup(..., bound)` hands `bound.deadline()` to `lookup_until`, whose answer, unknown past the deadline or at the quiesce, completes it; that holds where a remote root answers. On the root leader `ShardMap::answer` takes the same deadline and arms the root's read with it (membership_root.cc `applied_until`); a create's and an attributes replace's quorum waits are strata's own |
| src/cluster/shard_map.cc | `await_asio<void(membership::AttributesAnswer)>` | an attributes replace (`replace_attributes`), on a request's path | its caller's deadline, handed to `lookup_until`, whose answer, unknown past it or at the quiesce, completes it; that holds where a remote root answers. On the root leader `ShardMap::answer` takes the same deadline and arms the root's read with it (membership_root.cc `applied_until`); a create's and an attributes replace's quorum waits are strata's own |
| src/cluster/shard_map.cc | `await_asio<void(std::optional<std::vector<std::string>>)>` ×2 | a node's tombstones (`tombstones`) and an index list (`paths`), on a request's path | the lookup's bound: `lookup(..., bound)` hands `bound.deadline()` to `lookup_until`, whose answer, unknown past the deadline or at the quiesce, completes it; that holds where a remote root answers. On the root leader `ShardMap::answer` takes the same deadline and arms the root's read with it (membership_root.cc `applied_until`); a create's and an attributes replace's quorum waits are strata's own |
| src/cluster/shard_map.cc | `await_asio<void(IndexShards)>` | an index's shards (`shards`), on a request's path | its caller's deadline, handed to `lookup_until`, whose answer, unknown past it or at the quiesce, completes it; that holds where a remote root answers. On the root leader `ShardMap::answer` takes the same deadline and arms the root's read with it (membership_root.cc `applied_until`); a create's and an attributes replace's quorum waits are strata's own |
| src/cluster/write_route.cc | `co_await *ready` | the next chunk of a streamed body | the client's time (A9); no token: it ends when the body ends or its call fails (`body->fail()`), by the call's deadline at the latest |
| src/cluster/write_route.cc | `co_await *started` | a forward's call posted to its loop | exclusion: local CPU, a post |
| src/cluster/write_route.cc | `co_await *step` | a forward's credit from the leader | the call's deadline: the request's plus 1 s per MiB (S11) |
| src/cluster/write_route.cc | `co_await pending->done` | a forward's answer (`forward`) | the call's deadline, `forward`'s required argument |
| src/cluster/write_route.cc | `co_await state->done` ×2 | a streamed forward's end (`forward_stream`) | the call's deadline: the request's plus 1 s per MiB (S11) |
| src/control_plane.h | `now() + period_` | a control-plane task's period | not a request's: the control plane's loop |
| src/control_plane.h | `co_await wake` ×2 | a control-plane task's period | not a request's: the control plane's loop |
| src/database/handler.cc | `now() + PREPARE_SLICE` | a bulk prepare's slice | exclusion: local CPU, no wait |
| src/database/handler.cc | `resolve_index_endpoints(endpoint, cluster::unrequested, true, &batch.front(), true)` | the restore's resolve (`restore_documents`) | not a request's: the command line's restore |
| src/database/handler.cc | `indexer.emplace(endpoints, cluster::unrequested` | the restore's indexer | not a request's: the command line's restore |
| src/database/index_delete.cc | `co_await *wait` | an index gate's waiter (G1) | the request's deadline and token: busy past it; `unrequested` its token |
| src/database/index_delete.cc | `now() + nudge_deadline` | a nudge's peer ask (N1) | min(the request's deadline, 5 s) |
| src/database/index_delete.cc | `leaves.run(` | this node's leave of a path, joined (S13) | a joiner the request's deadline, as a token; the leave itself its starter's bound (a detached one `unrequested`) |
| src/database/index_delete.cc | `task::sleep_for(std::chrono::seconds(1), stopping)` | a start's leaves, retried | not a request's: the start's `reconcile`, each second for 30 s |
| src/database/index_delete.cc | `drop_local(Endpoint(intent.keys[k]), cluster::unrequested` | a delete's local drops past its first (`drop_rest`) | not a request's: `unrequested`, a delete past its first drop runs its local steps to their end |
| src/database/index_delete.cc | `Endpoint{".xapiand/indexes"}, cluster::unrequested` | the settings deletion's handler (`drop_rest`) | not a request's: `unrequested`; `.xapiand/indexes` is node-local and asks no root |
| src/database/index_delete.cc | `leave_once(pool, server, path, cluster::unrequested` | a met tombstone's leave (`met`) | not a request's: detached, the request has its answer |
| src/database/index_delete.cc | `server->tombstones(cluster::unrequested)` | a start's tombstone list (`reconcile`) | not a request's: the start's reconcile |
| src/database/index_delete.cc | `leave_once(pool, *server, path, cluster::unrequested` | a start's leaves (`reconcile`) | not a request's: the start's reconcile |
| src/database/index_delete.cc | `drop_intent(pool, intent, {}, cluster::unrequested` | a resumed delete intent (`finish`) | not a request's: a resumed intent |
| src/database/lock.h | `pool.pin(` | a handler's shard pin | the handler's bound, as the pin's token (D208) |
| src/database/shard.cc | `pool_->pin(` | a Shard's pin | the Shard's bound, as the pin's token (D208) |
| src/database/pool.cc | `pin_request(key, use, intent` | a request's catalog pin | the request's bound, as the pin's token (D208) |
| src/database/pool.cc | `strata::open_intent::resident, cancel)` | a request's resident pre-pin | the request's token |
| src/database/pool.cc | `strata::open_intent::resident, std::move(cancel))` | a chore's pin (`pin_chore`) | its caller's token: chores, FLUSH, the autocommit |
| src/database/pool.cc | `pin_chore(Endpoint(slot.key), cancel)` | FLUSH's pins | FLUSH's token |
| src/database/pool.cc | `pin_request(path, false` | a stored replica's wake | not a request's: a frame's wake, run detached |
| src/database/pool.cc | `pin_request(key, false` | a drop's end | not a request's: the intent's finisher, `unrequested`: a delete past its first drop runs its local steps to their end |
| src/database/pool.cc | `pin_chore(Endpoint(slot.key)))` | the shutdown's closes | not a request's: the shutdown's |
| src/database/pool.cc | `now() + CLOSE_TURN_TRY` | the shutdown's turn try | not a request's: the shutdown's |
| src/database/pool.cc | `state.cv.wait` ×4 | the pool's destruction and join | not a request's: the shutdown's |
| src/database/pool.h | `now() + timeout` | the pool's join | not a request's: the shutdown's |
| src/database/pool.cc | `now() + std::chrono::duration_cast` | `turn_deadline`, a turn's and a joined commit's wait (W4) | min(the turn timeout, the request's deadline); `unrequested` the timeout |
| src/database/pool.cc | `turn.lock(` ×2 | a turn's wait (W4) | the same, as a token; with no host, the caller's token |
| src/database/pool.cc | `take_turn(flags, bound` | a refresh's turn (`fresh`) | its request's bound and token |
| src/database/pool.cc | `nanoseconds(delay_ns)` | the catalog's timer | no wait: strata's timer, armed |
| src/database/pool.cc | `sleep_for(std::chrono::milliseconds(1))` | the chores' cancel at the shutdown | not a request's: the shutdown's limit |
| src/database/pool.cc | `sleep_for(hold)` | a test's switch (XAPIAND_CLOSE_COMMIT_HOLD_MS) | no wait unset: a test's hold |
| src/database/pool.cc | `bool sleep_until(` | an executor's sleep, strata's | no wait: a definition |
| src/database/pool.cc | `replica_work_->wait()` ×2 | the pool's destruction, its replica work | not a request's: the shutdown's |
| src/database/pool.cc | `found(path, cluster::unrequested)` | an open's found of its record (`make_host`) | not a request's: the open is shared work, each pin bounds its own wait (D208) |
| src/database/pool.cc | `drop_local(Endpoint(listed->path), cluster::unrequested)` | a group's leave (`leave_replica`) | not a request's: a group's leave |
| src/database/pool.cc | `index_paths("", 0, cluster::unrequested.deadline())` | the start's registration, the root's list | not a request's: the start's |
| src/database/pool.cc | `record_index(index, cluster::unrequested)` | the start's registration of an index | not a request's: the start's |
| src/database/pool.cc | `read_index(index, cluster::unrequested)` | the start's registration, a tombstone's check | not a request's: the start's |
| src/database/pool.cc | `pinned->commit(` | FLUSH's commits | FLUSH, a request with no deadline: its token (the client's), each turn the turn timeout |
| src/database/shard.cc | `endpoint().take_turn(flags, bound, cancel)` ×14 | a Shard's turn | the Shard's request bound and token |
| src/database/shard.cc | `take_turn(flags, bound, std::move(cancel), use)` | a commit's turn | its caller's bound and token |
| src/database/shard.cc | `TurnUse::shutdown` | the shutdown's close | not a request's: `unrequested`, the shutdown's token |
| src/database/shard.cc | `take_turn(DB_WRITABLE, cluster::unrequested, std::move(cancel))` | a pinned proposer's checkpoint turn | the turn timeout and the request's token (the chunks stream in the client's time) |
| src/database/shard.cc | `take_turn(flags, cluster::unrequested, {}, TurnUse::chore)` | the merges' settle | not a request's: the chore's, `unrequested` |
| src/database/shard.cc | `entry->commit(DB_OPEN` | the autocommit's commit | not a request's: the autocommit's, its turn the timeout |
| src/database/shard.cc | `database_pool.found(path, cluster::unrequested)` | an open's found of its record (`open_blocking`) | not a request's: the open is shared work, each pin bounds its own wait (D208) |
| src/database/shard.cc | `now() + slice` ×2 | an apply's or restore's slice | exclusion: local CPU, no wait |
| src/database/shard.cc | `pool.pin_chore(endpoint)` | the autocommit's pin | not a request's: the autocommit's |
| src/database/shard.cc | `co_await *wake` | a commit joining another holder's flight (R1) | `turn_deadline(bound)`, the request's deadline or the turn timeout, and the request's token: busy past it, the flight going on (D208) |
| src/main.cc | `resolve_index_endpoints(endpoint, cluster::unrequested))` | the command line's resolve | not a request's: the command line's dump and restore |
| src/main.cc | `DatabaseHandler db_handler(cluster::unrequested)` | the command line's dump | not a request's: the command line's dump |
| src/server/http_relay.cc | `co_await to->push(` | a relayed body's chunk into the view's BodyStream (`pump`) | the view's reads, with an empty token: it waits for room (4 chunks) until the view reads a chunk or is done with the body (push answers false); the view runs under its request's bound |
| src/database/shard.cc | `task::sleep_for(hold, task::cancel_token{})` | a test's switch (XAPIAND_SKIPPED_FLIGHT_HOLD_MS) | not a request's: the autocommit's flight |
| src/database/shard.cc | `task::sleep_for(delay, server` | the autocommit's debounce | not a request's: the autocommit's, until the server stops |
| src/database/shard_group.cc | `cv.wait(lk` | `run_blocking` off the loop | exclusion: the caller's thread waits for local work (reviews' W4 list) |
| src/database/shard_group.cc | `driver().state(` ×3 | a group's state read | exclusion: local CPU, no wait |
| src/database/shard_group.cc | `group.read_applied([&]` | an open's catch-up and ready point | not a request's: the catalog's open (D208), each requester's pin waits by its token |
| src/database/shard_group.cc | `read_applied([](prospect::index&)` | `caught_up` (W1) | the request's token into the probe; the apply after it never parks (below) |
| src/database/shard_group.cc | `sleep_for(delay)` | a test's switch (XAPIAND_GROUP_APPLY_DELAY_US) | not a request's: the group's chore |
| src/database/shard_group.cc | `now() + apply_hold()` | a test's switch (XAPIAND_GROUP_APPLY_HOLD) | not a request's: the group's apply, held for a bound until a read meets the replay; no wait unset |
| src/database/shard_group.cc | `sleep_for(std::chrono::milliseconds(1))` | `hold_apply`'s poll under the same switch | not a request's: the group's apply, one atomic load a millisecond within the hold |
| src/database/shard_group.cc | `engine::sleep_for(poll)` | `readable()`'s wait while a reopen replays (blob reads) | the request's deadline and token: throws `not_available` at the deadline, `cancelled` on the token |
| src/database/shard_group.cc | `encode_entry(CommandFinal{id, Command{}})` | an open's abort of uploads left open | not a request's: the catalog's open (D208), answered at placement (ack=none) |
| src/database/shard_group.cc | `group.propose(entry, level, cancel)` | a proposal's placement and quorum wait (R5, N9) | the placement: exclusion, a local append on the leader's loop. The proposer's token (the turn holder's, empty on a document write; a pinned proposer's request's) may end it (task::cancelled; the entry may still land, so the turn's next holder catches up). The quorum wait after it: a library's own wait, strata's, with no token; it ends when the replica applies the entry or the group closes |
| src/database/replica_list.cc | `cv_.wait(` ×4 | the replica list's writer and checkpoint | exclusion: bounded local I/O (reviews' W4 list) |
| src/database/schemas_lru.cc | `metadata_loads.run(` | a schema's shared read | the leader's load its request's bound; a joiner leaves by its turn's token, which is empty on a document write (as the script's lock), so there it ends with the leader's load, by the leader's bound |
| src/database/schemas_lru.cc | `foreign_loads.run(` | a foreign schema's shared read | the leader's load its request's bound; a joiner leaves by its turn's token, empty on a document write, so there it ends with the leader's load, by the leader's bound |
| src/database/schemas_lru.cc | `now() + 10s` | a schema dump's expiry mark | no wait: a debug listing |
| src/database/wide_search.cc | `line_.lock(token)` | the pins' line (W3) | the request's deadline, as a token |
| src/database/wide_search.cc | `co_await *room` | the line's head waiting for room (W3) | the request's deadline, as a token |
| src/engine/host.h | `now() + d_` | a task's sleep | its caller's duration |
| src/engine/host.h | `cv_.wait` ×2 | the blocking host's idle loop | not a request's: a scheduler thread with nothing to run |
| src/engine/host.h | `sleep_for(d_)` | a blocking host's sleep | its caller's duration |
| src/engine/host.h | `SleepFor sleep_for(` | the sleep's definition | no wait: a definition |
| src/engine/strata/shard.cc | `now() + core.drain_timeout` | a close's drain of reader views | exclusion: bounded local work, the drain timeout |
| src/engine/strata/shard.cc | `engine::sleep_for(pause)` | a close's drain of reader views, paced | exclusion: bounded local work, the drain timeout |
| src/index_resolver_lru.cc | `settings_loads.join(` | the shared settings load (W2) | detached `unrequested` work; each requester its own bound, as a token |
| src/index_resolver_lru.cc | `settings_saves.join(` | the shared settings save, by index (W2) | detached `unrequested` work; each requester its own bound, as a token. A save holds the index's gate to its end |
| src/index_resolver_lru.cc | `settings_own.join(` | a request's own settings reload (W2) | detached `unrequested` work; the requester its bound, as a token |
| src/index_resolver_lru.cc | `resolve_index_endpoints(endpoint, cluster::unrequested, true)` ×3 | `.xapiand/indexes`' resolve (`save_shards`, `save_settings`, `load_settings`) | not a request's: detached settings work (W2); `.xapiand/indexes` is node-local and asks no root |
| src/index_resolver_lru.cc | `db_handler(endpoints, cluster::unrequested, DB_CREATE_OR_OPEN` ×3 | their handler | not a request's: detached settings work (W2) |
| src/lua/processor.cc | `resident_lock.lock(token)` | a script's cached state | exclusion: its holder is a script under its instruction limit. The token is the turn's (`turn_token()`), and on every document write it is empty: the write views arm `script_budget` with `{}` (search_views.cc `task::budget script_budget(REQUEST_SLICE, {}`), so the holder's end ends the wait |
| src/lua/processor.cc | `resident_lock.lock(task::cancel_token{})` | a script's cached state, tried | no wait: a try |
| src/manager.cc | `task::current().now() +` | a schema save held by a first token's move | not a request's: the move's (SchemaMoves), the turn timeout plus 5 s |
| src/manager.cc | `now() + std::chrono::seconds(30)` | the start's index registration | not a request's: the start's |
| src/manager.cc | `task::sleep_until(until, token)` | a schema save held by a first token's move | not a request's: the move's (SchemaMoves), the turn timeout plus 5 s |
| src/manager.cc | `milliseconds(200)` | the start's index registration, retried | not a request's: the start's |
| src/manager.cc | `resolve_index_endpoints(Endpoint(index), cluster::unrequested)` | a schema move's resolve (`SchemaMoves::attributes`) | not a request's: the closed node's schema move |
| src/manager.cc | `DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN)` | a schema move's handler | not a request's: the closed node's schema move |
| src/manager.cc | `await_asio<void(asio::error_code, std::size_t)>` | the signal loop's pipe read | not a request's: the signal loop, until the pipe closes or the read is cancelled at the shutdown |
| src/manager.cc | `await_asio<void(cluster::Placement)>` | a create's placement (`place_index`), on a request's path | the create's bound, handed to `place_index` (`ShardMap::place`: one deadline for the placement, its retries included), whose answer completes it; that holds where a remote root answers. On the root leader `ShardMap::answer` takes the same deadline and arms the root's read with it (membership_root.cc `applied_until`); a create's and an attributes replace's quorum waits are strata's own |
| src/shutdown_wait.h | `cv.wait_until(` | the shutdown's waits | not a request's: the shutdown's deadline |
| src/single_flight.h | `co_await *wake` | a SingleFlight joiner | its own token |
| src/cluster/control.cc | `sleep_for(std::chrono::milliseconds(1))` | the control socket's stop, an answer handed in before it | not a request's: the stop's, 1 s at most |
| src/cluster/control.cc | `make_shared<asio::steady_timer>(impl_->io, delay)` | the control socket's delayed step (`after`): a control route's 50 ms retries for a leader, a leave's 10 s answer | not a request's timer: each retry stops at its route's `until`, the control request's deadline (`ControlRequest::bound`, `control_entry` at its arrival); the leave's answer its 10 s |
| src/cluster/node.h | `result.get()` | the identity's renewal from a copy | not a request's: the identity's renewal |
| src/cluster/cert_renewal.cc | `timer_.expires_after(` ×3 | the renewal's recheck timer, a trust retry's pause (`trust_timer_`) and a test build's save hold (`hold_timer_`) | not a request's: the identity's renewal, its recheck period, the trust backoff (to 5 min) and a 100 ms poll of a test's hold |
| src/cluster/cert_renewal.cc | `wait(std::min(times_->renew, options_.now() +` ×2 | the renewal's next round at a start or a cut (`wait`) | not a request's: the identity's renewal, at its renew time or sooner |
| src/cluster/ca_replace.cc | `sleep_for(std::chrono::milliseconds(50))` | `ca_wait`, a test build's hold at an identity save step (identity.cc) | not a request's: a test's hold (XAPIAND_CLUSTER_TEST_SWITCHES builds only), on the identity's writer, until the test releases it |
| src/cluster/ca_replace.cc | `timer_.expires_after(options_.interval)` | the CA driver's tick | not a request's: the driver's interval |
| src/cluster/node.cc | `.wait_for(wait)` ×2 | `ca_local`'s reads of the home loop and each transport loop (the control route `cluster ca --local`) | exclusion: local CPU on each loop (a status read), each bounded by 2 s against a loop that does not run; the control socket's thread waits |
| src/cluster/node.cc | `answered.get()` | `ca_local`'s home loop answer | no wait: ready once `wait_for` answered |
| src/cluster/node.cc | `got.get()` | `ca_local`'s loop answer | no wait: ready once `wait_for` answered |
| src/cluster/node.cc | `root_->cluster_record(unrequested.deadline()` | the CA driver's cluster record read (its `record` hook) | not a request's: the CA driver's tick, 30 s per read, with the loop's stop |

## A read ended unread is no answer

A root read that its deadline or the loop's stop ends answers nothing, never an empty or absent
answer: `applied_until` yields nullopt, and each read built on it keeps that apart from what the
records hold.

| Read | Unread answers | The caller's no answer |
|---|---|---|
| `index_at`, `replace_attributes` | `RootRead` unknown, `AttributesAnswer` unknown | `ShardMap::answer` nullopt: a lookup asks again until its bound, then unknown (503) |
| `paths` | nullopt (an empty list is a root with no index) | `ShardMap::answer` nullopt; a pattern search 503, `move_schemas` throws and keeps the port closed, the start's registration is not done |
| `tombstones` | nullopt | as `paths`; the start's reconcile asks again |
| `cluster_record` | nullopt | the control routes 503 (`ca_status`, `ca_replace`, `list_tokens`) or mint again before `until`; a join is refused as unavailable for the unread record, never as a root with no CA, and founds nothing; the CA driver decides nothing |

tests/cluster/test_cluster_node.cc `paths_deadline` and `join_record_unread` hold the root's reads
past their deadline and check that `paths` and a join answer no answer.

## The apply after a read's probe (A8 W1)

strata's `group::read_applied` hands the request's token to the quorum probe (`driver().read`), and
its `applied_at` (the replica's apply up to the read index) takes none. That apply is no wait: the
consensus driver settles a read only once `applied_index() >= read_index` (consensus
driver_waiters.h, the read's settle), and strata reports an entry applied only after its own apply, so `applied_at` finds
the index applied when the probe answers and never parks. strata's group-read-token adds a token
there as a guard only; W1 is met by the token `caught_up` passes.
