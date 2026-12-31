# torn-founding: journal

State: evidence round at 7eba57695814
Quest: .campaign/xapiand/quests/torn-founding.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1: fix (identity.cc `discard_torn_founding`, called at resolve_identity:595), tests
  (`resolve_torn`, run by case `resolve`), docs (docs/mechanisms/cluster-identity.md, the design
  table row). Building in the worktree under quiet light.

## Next

1. Targeted build + `cluster_server_resolve` in the worktree; commit; evidence round.
2. Evidence: A2 job (`ctest -R ^cluster_server_resolve$`), A2 fails-without at a mutant
   (identity.cc without the call), A4 power-loss seed 1 with the Linux build, `campaign verify --for A5`? (CI by push).

## Blocked on

Nothing.

## A1: the writes and each prefix a cut leaves

consensus pin 1f288fc1 (CMakeLists.txt:753), `include/consensus/transport/admission_join.h`:
`publish` (:457-479) stages every file as `<name>.new` and syncs it, renames each over its name,
the last only after `sync_directory`, and syncs the directory after; renames before one directory
sync may persist in either order. `save_join_key` (:884-887) publishes `node.key` alone;
`Joined::save` (:905-908) publishes node.key, ca.pem, node.pem (node.pem last).

Founding, `found_cluster` (identity.cc:316-335): (1) `publish(ca.key)` (:327): ca.key.new written,
synced, renamed, directory synced; (2) `joined.save` (:329): node.key.new, ca.pem.new, node.pem.new
written and synced, node.key and ca.pem renamed, directory synced, node.pem renamed, directory synced.

Joining, `join_cluster` (identity.cc:514): (1) `save_join_key` (:525) when no node.key; (2) after
the exchange, `save_joined` (:385) runs `checked.save` (:417), the same three-file publish.

| Prefix (files under their names; `.new` files may sit beside any) | Before the fix | After |
|---|---|---|
| nothing | founds | founds |
| F: ca.key | founds (overwrites) | discard, founds |
| F: ca.key, node.key | **refused: token (exit 78), the job's failure** | discard, founds |
| F: ca.key, ca.pem | founds | discard, founds |
| F: ca.key, node.key, ca.pem | **refused: token** | discard, founds |
| F: all four | loads | loads |
| F torn, with a token | joins; then founder_record (identity.cc:494) reads the torn ca.key beside the joined ca.pem and throws "damaged" (by reading) | discard, joins |
| J: node.key | refused: token | refused: token (unchanged) |
| J: node.key, ca.pem | refused: token | refused: token (unchanged) |
| J: node.key, ca.pem, node.pem | loads | loads |

The verdict is resolve_identity (identity.cc:573): `load_identity` (:588, node.pem present) loads;
then `discard_torn_founding` (:595): ca.key without node.pem is a founding (ca.key is durable
before founding's node.key is renamed; no join writes ca.key; node.pem is never removed but by
erase_retired, which a `retired` marker refuses first at :576); then node.key alone refuses (:597).
Discard removes node.key and ca.pem, syncs, then erase_ca_key (ca.key last, synced), so a cut while
discarding still reads as torn founding. Also in docs/mechanisms/cluster-identity.md.

## A3: no peer holds the cluster id before founding completes

- The id is made in memory (`ct::fresh_identity`, identity.cc:317) and first reaches disk in
  ca.pem/node.pem (ca.key is a bare key).
- `Server::Server` calls `resolve_identity` (server.cc:817) before `make_node` (server.cc:829, the
  only path that binds the cluster port, :172-174) and before the control socket is made
  (server.cc:832) and started (`Server::start`, server.cc:850), where `token create` is served; no
  token, so no join, can name the cluster before founding returns. Node 1 binds no port even after
  founding until a token exists (`closed`, server.cc:827-829).
- Founding again therefore discards only files this process wrote in this start.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
