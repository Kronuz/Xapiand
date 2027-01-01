# Cluster identity on disk: the writes and what a cut leaves

A node's identity is `node.key`, `ca.pem` and `node.pem` in its state directory, and on a founder
`ca.key` until the root records the CA (`docs/mechanisms/cluster-membership.md`, "Joining with a
token"). This note lists the writes that make it, the directories a power cut can leave between
them, and what the next start does with each (`resolve_identity`, `src/cluster/identity.cc`).

## The writes

Every file goes through consensus's `transport::publish` (`admission_join.h` at Xapiand's consensus
pin): each file staged whole as `<name>.new` and synced, renamed over its name, the last one renamed
only after a directory sync, and the directory synced after it. A file is old or new, never part;
renames before one directory sync may land in either order.

Founding (`found_cluster`):

1. `publish(ca.key)`: `ca.key.new` written and synced, renamed, the directory synced.
2. `Joined::save`: `node.key.new`, `ca.pem.new`, `node.pem.new` written and synced; `node.key` and
   `ca.pem` renamed; the directory synced; `node.pem` renamed; the directory synced.

Joining (`join_cluster`, `save_joined`):

1. `save_join_key`: `node.key` published alone, before the first request (skipped when a retry
   finds it).
2. `Joined::save` as above, with the issued certificate and the offer's CAs.

So `ca.key` is durable before any founding `node.key` exists, no join writes `ca.key`, and
`node.pem` exists only beside its `node.key` and `ca.pem`.

## What a start does with each directory

`node.pem` loads first; without it, `ca.key` marks a torn founding, which is discarded
(`node.key` and `ca.pem` removed, the directory synced, then `ca.key` erased and synced), and the
start then reads the directory as empty. `ca.key` goes last, so a cut while discarding still reads as
a torn founding.

| Left by a cut | Without a token | With a token |
|---|---|---|
| nothing, or only `.new` files | founds | joins |
| `ca.key` | discards, founds | discards, joins |
| `ca.key`, `node.key` | discards, founds | discards, joins |
| `ca.key`, `ca.pem` | discards, founds | discards, joins |
| `ca.key`, `node.key`, `ca.pem` | discards, founds | discards, joins |
| `ca.key`, `node.key`, `ca.pem`, `node.pem` | loads, the root starts from `founder_record` | loads; another cluster's token refused |
| a join's `node.key` (`ca.pem` or not) | refused: `token` | joins again with the key |
| a join's three files | loads | loads; another cluster's token refused |

Founding again discards nothing another node can hold: the cluster id is first written in
`ca.pem` and `node.pem`, and the server binds no cluster port and serves no local socket, where
tokens are made, until `resolve_identity` returns (`src/cluster/server.cc`, `Server::Server`). A
token join's multicast listener, which runs inside `resolve_identity`, announces nothing and opens no
TCP port (`docs/mechanisms/cluster-discovery.md`).

The tests are `resolve_torn` in `tests/cluster/test_cluster_node.cc` (case `resolve`): each
founding prefix above, with and without staged `.new` files, founds a fresh cluster and loads as it
on the next start; a torn founding with a token is discarded before the join; both join prefixes
refuse; a whole founding loads.
