# torn-founding: journal

State: blocked on lead: A4's Linux binary is not the fix's (gate_linux.sh reused cluster-gate's stale objects; "## A4 seed 1 failure"): delete ~/.scratch/xapiand/cluster-gate/linux/1ef8b711b34d/xapiand, rebuild with fresh mtimes (cluster-gate msg-1), then rerun A4 seed 1. No code change: the failing cut is resolve_torn's torn4, which A2 75a6bf passes.
Quest: .campaign/xapiand/quests/torn-founding.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 code done at 7eba57695 (fix 37b858c76, test vectors 7eba57695); A2 passed, review accepted;
  A4 waits on a Linux build that holds the fix.

## Next

1. The lead: delete the stale cached binary, rebuild the Linux xapiand of this branch with the tree's mtimes
   refreshed (gate_linux.sh's `tar -xf` to `tar -xmf`, cluster-gate's file, msg-1 to it), rerun A4 seed 1.
2. When A4 and CI (A5) pass: ready to land (durability review accepted).

## Blocked on

- The lead: A4 needs a Linux build that holds the fix (see "## A4 seed 1 failure"). Options: (1) cluster-gate
  fixes gate_linux.sh (`tar -xmf`) and A4 reruns with --ref GATE at that commit (recommended: every gate
  binary has the same hazard); (2) the lead deletes 1ef8b711b34d/xapiand and reruns the build after a
  `rm -rf ~/cg/build` in document-gate's VM (full rebuild, ccache-assisted), the harness unchanged.

## A4 seed 1 failure (261231-183715-bbaeb9): the binary lacks the fix

- Local run of power_loss_check.sh seed 1 (cluster-gate's, patched in the worktree only, not committed) under
  `quiet light`, replaying every entry from mkfs (111) to a1 (1163) and listing .xapiand/cluster; log
  ~/.scratch/xapiand/torn-founding/pl1/run.log. The job's random sample is [149, 203, 216, 230, ...]; the
  failing replay was 216.
- The founding, entry by entry (name:size): 189 ca.key.new; 194 ca.key; 205 ca.key + node.key.new, ca.pem.new,
  node.pem.new; **212 ca.key, ca.pem, node.key, node.pem.new: exit 78 "refused: token"**; 217 all four (starts);
  374-379 admission; 388 ca.key erased (on_founded). This is review item 1's crash model exactly, and 212 is
  resolve_torn's torn4 ({ca.key, node.key, ca.pem, node.pem.new}), which passes with the fix (A2 75a6bf).
- After the refused start the directory still held ca.key, node.key and ca.pem: discard_torn_founding never
  ran. The binary (~/.scratch/xapiand/cluster-gate/linux/1ef8b711b34d/xapiand, build 261231-183711-aaef8b)
  has no `discard_torn_founding` in its DWARF (identity_io, hex_digit of the same anonymous namespace are
  there) and differs in 28 bytes from cluster-gate's b3180706 build (b600bea670e7, 01:09 UTC).
- Cause: gate_linux.sh extracts `git archive HEAD` (mtimes = commit time, b1198a42d at 23:35 UTC) into a
  persistent ninja build; cluster-gate's builds at 00:32-01:09 UTC left newer objects, so the 01:16 build
  (2 minutes for a 628 MB binary) recompiled nothing. Neither (a) nor (b) of the assignment: no review claim
  is contradicted, and the node in this harness founds without a token. Finding sent to cluster-gate (msg-1).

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
| A2 | 261231-173453-75a6bf; fails without: 261231-161107-a06b42 |
| A3 | `.campaign/xapiand/journal/torn-founding.md`: "## A3: no peer holds the cluster id before founding completes" (identity.cc:317, server.cc:817-850) |
| A4 | 261231-183715-bbaeb9 failed at b1198a42d on a binary without the fix (build 261231-183711-aaef8b reused cluster-gate's objects: "## A4 seed 1 failure"); 261231-173454-922a4c (build at fda176918) ran out of memory at -j4. Rerun after a correct build |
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
- A4's failure is the harness's build, not the fix: no code change this round (entry 212's directory is
  torn4 of resolve_torn, already covered and passing).
- Suggested to the lead, outside the file set: a row for the torn founding in
  docs/mechanisms/cluster-membership.md's "Joiner's directory" table, pointing to
  docs/mechanisms/cluster-identity.md.
