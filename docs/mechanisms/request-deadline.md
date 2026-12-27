# A request's deadline

A request has one deadline, `request_budget` (8 s, src/cluster/deadline.h) from when its body is
complete, and every wait it causes takes a share of what remains (shard-groups.md, "One request
deadline", has the shares and the four `WaitBound` makers). This note says when that deadline
starts and lists every wait on a request's path with the source of its time.

## When the deadline starts

`deadline_of(request)` (src/server/search_views.cc) is `max(Request::begins, Request::received) +
request_budget`. `received` is set when the request's body is complete:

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
- A relayed stream's serving node builds its own Request when the relay arrives; its `read_chunk`
  meets the end of the relayed body, so its work after the body has the same budget.
- The forwarder's call that carries a stream (`RpcWritePeers::forward_stream`,
  src/cluster/write_route.cc) has the request's deadline plus 1 s per MiB, fixed when the call
  starts: the transport sends a call's deadline in its first frame. A relayed stream that arrives
  slower than about 1 MiB/s past the budget answers 504 at the forwarder.
- A RESTORE's or bulk's parts each take `part_of(request)`, a budget from where the part starts.

Tests: tests/cluster/test_request_deadline.py streams a blob over 11 s while a document with a new
field changes the index's record 3 s in, at the copy's node (served in place) and at a node with
no copy (relayed); both answer 2xx within the budget of the body's end.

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
| index_resolver_lru.cc `save_shards`, `save_settings`, `load_settings` | `unrequested` | shared work under SingleFlight; `.xapiand/indexes` is node-local and asks no root |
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
| `ShardEndpoint::caught_up`, the group's quorum probe of a linearizable read, a refresh, and the turn after an ack=none write | the request's deadline, as a token into `read_applied` (`driver().read`): past it `not_available` (a 503). The apply that follows the probe (strata's `applied_at`) takes no token: see "Open" below |
| `checkpoint_in_turn`, the turn a pinned proposer (an upload's chunks) takes for a checkpoint of a full log | the turn timeout and the request's token: the chunks stream in the client's time, before the deadline starts |

## The index gate's waits end (A8 G1)

`IndexGates::write`, `enter`, `remove` and `pass` take the request's bound and token; past the
bound a waiter answers 503 with Retry-After (`busy`). `unrequested` waits (a start's pending delete,
a leave) arm no deadline. The table extends the gate's (index-delete.md, "The index gate") with one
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
its own deadline; a write behind a held delete answers 503 at its deadline and leaves `size()` as
before; a pass the same.

## Open

- strata's `group::read_applied` hands the token to the quorum probe only; its `applied_at` (the
  replica's apply up to the read index) waits with none. At a leader that is local apply work; at a
  follower it waits for entries from the leader. A token there is a strata change.
