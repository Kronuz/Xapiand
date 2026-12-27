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
