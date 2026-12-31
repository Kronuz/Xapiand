# torn-founding: journal

State: waiting on jobs 261231-173453-75a6bf 261231-173454-922a4c 261231-173454-0f17e2 (evidence round at fda176918): the lead's reruns of A2 456b9b, the Linux build d438e3 and A4 seed 1 69bf21 after the master merges and the allowlist row (harness/async_allowlist.tsv joins the file set once put-fresh-409, its holder, lands); fails-without a06b42 at mutant cea346a77 failed as it must; durability review running.
Quest: .campaign/xapiand/quests/torn-founding.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 code done at 7eba57695 (fix 37b858c76, test vectors 7eba57695); the local build stayed
  queued (load 47-79 on 16 CPUs), so the round's jobs build it.

## Next

1. Read the four jobs; on a compile or test failure, fix, cancel what it supersedes, resubmit.
2. When they pass: State "ready for review" (durability lens), with CI (A5) green on the push.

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

| Criterion | Evidence |
|---|---|
| A1 | the "A1" section above (identity.cc and consensus 1f288fc1 admission_join.h at file:line); docs/mechanisms/cluster-identity.md |
| A2 | 261231-152852-f6c231 (cluster_server_resolve runs resolve_torn, with state_files, join, clusters, at 36e0fd2cb, pending); fails-without 261231-152901-bc022e (the same at mutant `torn-founding-no-discard` cea346a77: the call removed, pending) |
| A3 | `.campaign/xapiand/journal/torn-founding.md`: "## A3: no peer holds the cluster id before founding completes" (identity.cc:317, server.cc:817-850) |
| A4 | 261231-152925-8aad68 (power_loss_check.sh seed 1 from cluster-gate's branch ba9d5fa29, `--ref GATE`, copying its gate.sh, gate_linux.sh and power_loss_check.sh into the checkout), after the Linux build 261231-152913-39a438 of this commit (pending) |
| A5 | CI on the pushed branch |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The mark is ca.key (the quest's first option): founding publishes it, synced, before node.key
  exists; no join writes it. No new marker file.
- A torn founding is discarded (node.key, ca.pem, then ca.key last) before either path, so a
  token start on one joins cleanly instead of carrying a foreign ca.key into founder_record; one
  rule for both paths rather than a founding-only overwrite.
- The tests run inside case `resolve` (`resolve_torn`), since registering a new ctest case needs
  tests/cluster/CMakeLists.txt, outside the file set.
- A4 runs at this quest's commit with cluster-gate's harness copied in from `--ref GATE`
  (gate.sh/gate_linux.sh are not on master), so the Linux build is of this commit's src.
- Suggested to the lead, outside the file set: a row for the torn founding in
  docs/mechanisms/cluster-membership.md's "Joiner's directory" table, pointing to
  docs/mechanisms/cluster-identity.md.
