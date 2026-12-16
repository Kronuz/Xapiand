# cluster review: security

Commit: Xapiand:15960319e
Verdict: CHANGES
Date: 2026-12-07

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Threat model (owner's ruling): cluster nodes are trusted, as in Raft. Compromised node out of scope.
This review covers the perimeter (TLS and PKI at join, untrusted HTTP input) and honest faults.

## Evidence I relied on

- The suite's process cases at the quest's earlier rounds, as tests, not as runs I repeated:
  `single` (0700 state directory, 0600 socket, membership routes 404 over HTTP), `tokens` and
  `leave` (no log holds a token secret; a removed node's restarted directory is never admitted).
  `leave` never restarts a member after the removal, which is the gap S1 found.
- The earlier fuzz runs of `fuzz_rpc_methods` (261120-104125-6ca616, -6ca616's siblings 4d45de and
  564b3a, 25 min each). They ran at Xapiand:f49d0e0f7, before the found, replica_join, leave,
  members, departure, cold and placement decoders existed, so I fuzzed again (below).
- consensus at its pin f6bc2785: `NodePins::authenticate` (`node_pins.h`) fails closed: it
  needs SSL_VERIFY_PEER, a verify result of OK, a chain valid now, and a pinned key or the trust
  policy's node. The join exchange (`admission_join.h:812-870`) checks the member's leaf against
  the token's CA pin, and TLS proves the member holds that leaf's key, before the secret goes out.

## What I checked myself

Scripts are in `.scratch/xapiand/review-cluster-security/`: `run.sh` and
`probe_cluster_security.py`. The probe drives the suite's own `test_cluster_process.py` harness.

- Job 261207-232810-9a57c3 (light, at Xapiand:15960319e): a three-node cluster over TLS on
  loopback, then 20 min of `fuzz_rpc_methods` built with ASan and UBSan. **The probe fails, which is
  S1.** Its checks:
  - A self-signed stranger is refused at TLS (`unknown ca`).
  - A member's identity gets a DTHL0003 hello back with flags 0. This shows the raw-hello probe
    works.
  - Node 3 was killed and then removed with `node remove 3` ("its pin is revoked on every node").
    Dialing with node 3's own node.pem and node.key, nodes 1 and 2 close the connection without a
    hello.
  - Node 2 was restarted from its state after the removal and applied the two-member directory.
    The same dial to it gets a hello with flags 0 and reason 0, so the removed node is linked.
  - Node 1, which did not restart, still refuses that dial.
  - Every file holding a PEM private key is mode 0600: node.key, and the root's log in
    `.xapiand/groups/...turns...`. `.xapiand/cluster` is 0700.
  - No log and no `GET /` holds a token, its secret or a private key.
  - The local socket answers a 5000-byte head with 400 and keeps serving.
  - Every node certificate's notBefore and notAfter are one year apart (S2).
  - Fuzz: 9,343,502 runs over all 25 decoders, seeded from `fuzz_rpc_seed`, with
    `-malloc_limit_mb=256 -rss_limit_mb=2048`. No crash, no leak, no oversized allocation.
- Job 261207-225408-b85fc3 is the same probe before two harness bugs in my script were fixed (an
  AF_UNIX path too long, and a missing corpus directory). It did the one build; its result is void.
- Code read, risk by risk:
  1. **Join and PKI.** `src/cluster/node.cc:76-78` builds NodePins with the ClusterCa policy, so a
     peer trusts first use. Removal lives only in memory: `src/cluster/membership_node.cc:763-769`
     removes only nodes that the previous in-memory directory named. Joins have a 64 KiB frame
     limit and the A14 caps. The secret is compared as a SHA-256 in constant time. A founder's
     cluster port stays closed until its first token (`server.cc:554`).
  2. **Untrusted HTTP input.**
     - Patterns (`index_pattern.h:44,126,136`; `index_pattern.cc:334-378`) allow at most 32
       patterns of 256 bytes each. Reads are bounded by `--max-search-indexes` names and by
       4096 steps per name, so one request reads the root at most 32 times.
     - `number_of_replicas` and `number_of_shards` are capped at 9999 (`index_resolver_lru.cc:667,684`,
       master's code), and placement refuses an rf larger than the nodes it has
       (`membership_root.cc:295`).
     - A client cannot set the hop count. The receiving node never relays again and refuses hops
       above 2 (`write_route.cc:146,191`). Write bodies are bounded (`write_route.cc:195-210`).
     - A peer's `found` founds only a path that the root records at that group
       (`pool.cc:1194-1222`).
     - There are no `:cluster` HTTP routes: membership commands run only on the socket.
  3. **Decoders.**
     - The replica list format 2 (`replica_list.cc:89-208`): every length is checked against the
       bytes that remain, and a zero-length marker is refused. Format 1 is refused by identity
       before any byte is decoded (`:349-354`). The journal's checksums come first.
     - The shard RPC: `strictly()` turns every decoder exception into Malformed
       (`rpc_methods.cc:79-90`), and envelopes are at most 16 MiB (`rpc.h:72`).
     - Delete intents (`index_delete.cc`) are unchanged on this branch.
  4. **Control endpoint** (`control.cc`). It fails closed when the peer uid is unknown, and it
     answers only the process's uid. It lives in a 0700 directory and caps a request at 4096 bytes.
     It can mint, list and revoke tokens, leave, and remove a node.
  5. **Secrets.** `token list` prints no secret (`server.cc:374-378`). The CA key goes to a 0600
     `ca.key` and to the root's files, which are 0600 by completion's default `artifact_mode`.
     `--token` is documented as visible in `ps`, with XAPIAND_TOKEN recommended instead
     (`opts.cc:242`).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| S1 | yes | defect | A removed node's certificate is linked by any member that restarted after the removal. Each start pins only its own key and lets the cluster CA admit any other key on first use (`src/cluster/node.cc:76-78`). Directory apply removes only nodes that the previous in-memory directory held (`src/cluster/membership_node.cc:763-769`), so a node retired while this process was down is never removed. Its certificate is valid for a year, so a retired machine's disk, or a node removed while it was cut off, keeps shard-RPC access (search, get, forward_write) to every member that restarts. This contradicts design M5 ("no peer trusts on first use"; "a retired node is refused ... everywhere", with "a mutant trusting first use fails") and the control answer "its pin is revoked on every node". | Probe job 261207-232810-9a57c3: `FAIL: S-remove the removed node 3 dials node2 restarted after its removal: hello flags=0 reason=0`, while node 1, which did not restart, closes the connection | A start must refuse a retired node before it serves: retired pins saved with the state, or the root's retired list, and a link from a node outside the applied directory removed when the directory is applied. Test: a process case in `test_cluster_process.py` (or in-process in `test_cluster_node.cc`): remove a down node, restart a member, dial it with the removed identity, and expect it refused (`removed`, no hello). The mutant restoring first-use trust (or the old apply loop) fails it. Rerun `run.sh` as the probe |
| S2 | yes | gap | Node certificates expire after 365 days (consensus `Issuer`'s default; the founder's and every join's issuer pass no lifetime: `identity.cc:311`, `joins.cc:112`), and nothing in Xapiand renews them. M8 (renewal at two thirds of the lifetime, CA reissue) is in no criterion of this quest and in no other quest. Once a certificate expires, `NodePins::verifies` refuses every new link, so a year after joining, any restart or reconnect cuts the node off. If the root voters also expire, the cluster cannot elect or mint a token. That is a whole-cluster outage from an honest fault (time) in a release that ships this feature. | Probe job 261207-232810-9a57c3: every `node.pem` has notAfter one year after notBefore. `git grep -i renew src/cluster` is empty | Either implement M8's renewal with its criteria (a 60 s lifetime renews under load with no link lost; a node stopped past expiry renews), or record an owner decision that moves M8 to a named quest or gate before the release (`campaign accept --deferred S2=D...`) |
| S3 | no | gap | The replica list's flipped-byte test flips only two bytes per file (`tests/test_replica_list.cc:253`, size/2 and the last byte). The decoder reads correctly to me (`replica_list.cc:89-208`), and the journal's CRC comes first. An exhaustive flip over a checkpoint with `pending` markers, under ASan, would make that a run rather than a reading. | `tests/test_replica_list.cc:243-277` | Optional: flip every byte of one small checkpoint and one batch |
| S4 | no | gap | Node 2 holds a PEM private key in its shared journal (`.xapiand/groups/l...-turns-...`, 0600) and no `.xapiand/root` directory. If that key is the CA key, M8's "on root replicas only" scan (`ca_key_scan` in `founder_emptied`) would count it as a stray. The file is owner-only, so this is no perimeter issue. | Probe job 261207-232810-9a57c3, `S-modes node2:` line | Confirm whether that is the root log of a replica whose records directory is not yet created, or a stray |
| S5 | no | nit | `GET /` lists every node's cluster address and name to any HTTP client (`src/server/search_views.cc:803-816`), and Xapiand's HTTP API has no authentication. This is topology disclosure only. It is the owner's call: keep it, or show it only on the socket. | `search_views.cc:803` | Owner's call; keeping it is fine |
| S6 | no | nit | The control socket gets its 0600 mode after `bind` (`control.cc:201-204`), so it briefly carries the umask's mode. The 0700 state directory and the SO_PEERCRED/getpeereid uid check already close this. | `control.cc:198-205` | None needed |

## Not run

- A peer of another uid on the control socket (it needs a second user). The uid check and the
  0700 directory were read only.
- Multicast announcements (consensus's `multicast-seeds`): read through `Node::multicast` only.
  The forged and other-cluster cases are A4's tests.
- An exhaustive flip of the replica list (S3), and the delete intents (unchanged on this branch).
- Fan-out memory for a client's large `offset` and `limit` across nodes: not measured.
- The cluster sanitizer runs, TSan, and the Linux and FreeBSD platforms: CI's.
- Certificate expiry was shown by the dates, not by running past them (no clock fault injection).
- This review ran as a subagent, not as a session titled `xapiand · reviewer cluster security`.

## Re-check (Commit: Xapiand:d4cc5cb14)

Commit: Xapiand:d4cc5cb14
Verdict: CHANGES. S1 is fixed. A new defect in the fix's saved list, S7, blocks. S2 stays open
and is the owner's call (implement M8, or defer it to a named quest or gate).
Date: 2026-12-08

Scope: `git diff 15960319e..d4cc5cb14 -- src tests docs`, the S1 part only (commit b18b34377 and
its test fix 33f8fcfb5). Round 55's create_step and its kill-during-create test are out of scope.
`src/cluster` is the same at e30bc9d48 and d4cc5cb14, so a probe run at e30bc9d48 holds for this
code.

### Evidence

- Job 261208-000350-8be45b (my `run.sh` at Xapiand:e30bc9d48) passed.
  - The removed node 3 is closed after 0 bytes by node 1, by node 2, and by node 2 restarted
    after the removal. That last case is the one that failed at 15960319e.
  - A self-signed stranger gets `unknown ca`.
  - `fuzz_rpc_methods` ran 9,439,680 runs in 20 min, with the new `x` key in the seed, and did not
    crash.
- Still queued at d4cc5cb14, not yet read by me:
  - 261208-021242-a62bb3: the process cases, `removed` among them.
  - The fails-without mutants s1-start-unremoved (261208-021242-b0325c) and s1-apply-known-only
    (261208-021242-e49975).
  - S1 closes on their passing. Their shape matches what the fix needs: `test_removed` covers a
    member down at the removal, and one restarted alone with no root to ask
    (`tests/cluster/test_cluster_process.py:1285-1382`).

### The lead's questions

1. **Decoding.** The wire list is safe; the `removed` file is not, which is S7.
   - The wire list `x` is decoded under `strictly()`. It must hold nonzero u64s in strictly
     ascending order (`rpc_methods.cc:420-425`), inside the 16 MiB envelope. It is a required key,
     which is fine before the release.
   - The `removed` file is decoded with `std::stoull` per line (`identity.cc:124-130`), which
     accepts `3x` as 3, `-1` as 2^64-1, and leading spaces. A non-digit line throws
     `invalid_argument("stoull")`. `manager.cc:1016-1018` catches it and exits EX_CONFIG with the
     bare message "stoull", which names no file. That is no crash.
   - A torn write cannot happen: `publish` is crash-whole by rename. A flipped digit, though, is
     accepted silently, since nothing checksums the file.
2. **Start order.** No start serves before the saved removals apply.
   - `Node::start` calls `pins.remove(node)` for each saved id before the HostTransport is built
     from those pins (`node.cc:79-84`, then `:101`). A founder opening its port builds a new Node
     through the same `start`.
   - One window is left, and the mechanism note documents it. A member that crashed after
     applying a retirement and before `save_removed` ran (it runs on the writer thread,
     `node.cc:281-295`) trusts that node on first use until its first directory applies. The
     apply then calls `remove_node`, which closes the link through the pins' removal epoch.
     Acceptable.
3. **Only growth.** The list only grows. A stale directory cannot un-retire a node, and neither
   can a stale root record.
   - `retired_` is a set that is only inserted into (`membership_node.cc:773-781`).
   - `fetch` applies only a newer version (`:721`).
   - Retired is terminal at the root: `prepare_record` refuses a retired record
     (`membership_root.cc:131-133`), `prepare_admit` refuses a retired key (`:168-183`), and no
     command deletes a node record.
   - `route()` calls `admit_node`, which lifts a removal, but only for directory members, and a
     retired node is never a member (`membership_root.cc:98-100`). The exception is S7's bogus id.
4. **Rejoin with a new identity.** Yes, a node re-added with a new identity still joins. A new key
   gets `next_node`, which only grows, so it never reuses the retired id
   (`membership_root.cc:145,193-194`). The old key is refused `retired`. The `leave` case covers an
   emptied directory joining as a new id. A removal reaches the same admit path.

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| S1 | no | defect | Fixed at d4cc5cb14: every member refuses a retired node, including one that restarted after the retirement and one restarted alone. It closes once a62bb3 and the two mutants pass at d4cc5cb14. | 261208-000350-8be45b; `node.cc:79-84`; `membership_node.cc:773-781` | Done |
| S7 | yes | defect | The saved `removed` list is trusted as if the root had written it, and the node serves it on. `load_removed` accepts a flipped digit (`identity.cc:124-130`, `stoull`, no checksum). `Membership` seeds `retired_` from the file (`membership_node.cc:100`) and answers every `directory` fetch with that set (`:177`), not with the root's list. If a byte flip in the root leader's file turns into the id of a live member, every node that fetches from the leader removes that member from its pins (`:773-779`). Their `directory_` already holds the member, so `route()` never admits it again (`:760-762`), and the member stays cut off from all of them until its member entry changes. The flipped node itself re-admits the member at its first apply, which hides the fault locally. A non-digit flip stops the start with the bare message "stoull". | Code reading at d4cc5cb14 (not run): `identity.cc:124-130`, `membership_node.cc:100,177,760-779` | Serve the root's retired list only: the leader's `root_->retired()`, and a follower's last applied `answer.retired`. Use the saved file only for this node's own pins. Parse it with `from_chars` per whole line and add a checksum line (like delete intents' seal), so a damaged file is refused naming it, or ignored in favor of the next directory. Test: start the root leader with `removed` naming a live member, and check that every other member keeps that member linked and serving; a mutant serving the saved set fails it. Also check that a line like `3x` or a bad checksum is refused naming `removed` |
| S2 | yes | gap | Unchanged: no certificate renewal (M8). This is the owner's call: implement it, or record a decision moving M8 to a named quest or gate. | as above | as above |

## Re-check (Commit: Xapiand:6e354b056)

Commit: Xapiand:6e354b056
Date: 2026-12-09

Scope: S7 and S2 only, plus a scan of `git diff d4cc5cb14..6e354b056 -- src/cluster src/server` for
new security surface: the shard RPC's `stats` and `search_partial`, the routing relays, and the
replicas clamp. Nothing beyond that. No new probe was needed; the evidence is existing jobs and
code reading.

### Evidence

- S7 set 261209-004128-387dd3 at Xapiand:0ff497303 passed (exit 0):
  `cluster_server_state_files` and `cluster_process_saved_removed`, plus `async_check --strict`.
  Between 0ff497303 and 6e354b056, only `shard_map.cc`, `shard_map_view.h`, `manager.cc`, the
  placement test and the mutant harness change, so nothing on S7's path moves.
- Mutant s7-serves-saved, job 261209-013436-6b518c at Xapiand:8b21728a1 (the S7 code is the same
  as at the head) exited 8 with `FAIL: node1 keeps node3 linked: node3's identity gets a hello
  (closed after 0 bytes)`. It also failed "node1 restarts with node2 as its only seed".
  - Its earlier run at 62fc4fde7 (261208-025002-f1ee7f) failed the same check.
  - The run at f44466cea (261209-011103-9e993c) exited 126 because the mutant no longer applied
    after the load moved into the constructor. ba63efd53 fixed it, and 6b518c is that fix's run.

### S7: closed

A damaged or flipped `removed` file can no longer reach a `directory` answer:

1. **What is served.** `Membership::retired_` is the only set a `directory` answer serves
   (`membership_node.cc:179`). Its only writer is `apply()` (`membership_node.cc:799-803`), which
   receives `root_->retired()` at the leader (`:455`, `:869`) or the fetched `answer->retired` at a
   follower (`:746`). The seeding from `Options::retired` is deleted with the option itself
   (91e05a409, `membership_node.h:246`).
2. **Where the file is used.** The Node reads it into `removed_` in its constructor
   (`node.cc:41-46`) and uses it only to drop this node's own pins before the transport serves
   (`node.cc:89-93`). A bogus id therefore cuts only the node holding the file, and that node's
   first directory re-admits any member through `route()`.
3. **The file itself.** It is sealed with crc32c, and a missing or wrong seal throws naming the
   file (`identity.cc:92-99`). Each line must be a whole u64 by `from_chars` (`:103-109`), nonzero
   and strictly ascending (`:155-170`). A damaged file stops the start with exit 78 before the node
   binds or admits, as the test checks.
4. **What is saved back.** `save_removed` stores the saved ids plus the applied retired ids, minus
   the applied members (`node.cc:343-362`), so a live member is dropped from the file at the first
   directory. The test checks this ("node2 saves `removed` again without node3").
5. **The test.** `test_saved_removed` (`tests/cluster/test_cluster_process.py:1415`) writes a
   correctly sealed `removed` that names the live node3. That is the one damage the seal cannot
   catch. node1 then restarts with node2 as its only seed and must keep node3 linked (`:1480`).
   The mutant that serves the saved set fails exactly there.

### S2: closed by D195

PLAN.md D195 (2026-12-08) makes node certificate renewal (M8) its own quest, `cert-renewal`. It is
built after cluster lands and is required before the first release. The row says it "closes
cluster's security finding S2 as deferred to that quest". The lead should record it with
`campaign accept --deferred S2=D195` if that has not been done.

### Scan of rounds 56-75 (new surface only)

Nothing here blocks. Under the threat model (a trusted cluster, honest faults, a perimeter):

- **`stats` and `search_partial`.**
  - They are served on the cluster's mTLS RPC service (`node.cc:274-301`), so no unauthenticated
    caller reaches them.
  - The envelope is decoded with bounds-checked `item()` and answers a refusal as `bad_request`
    (`search_host.cc:57-63`). A part's index position is checked against its names
    (`search.cc:56-57`). An unknown source, sorter or spy is refused (`search_host.cc:91-109`).
  - A hit's document is read from the shard the local engine found it in, so no wire value
    indexes memory there (`search_host.cc:527-533`).
- **Routing relays.**
  - `X-Xapiand-Group` is trusted only on a request the relay built in-process, which carries a
    marker no client can set (`http_relay.cc:69-83`). A client's own copy of that header is never
    copied into a relayed request (`:124-138`).
  - A relayed request is never relayed again (`search_views.cc:1008`). `route_write` stops at
    `max_attempts` and never retries a node it already tried (`write_route.cc:210`).
- **Replicas clamp.**
  - `rf` is clamped to the coordinator's node count, and the change is logged
    (`shard_map.cc:646-655`, `manager.cc:1742-1744`).
  - The client's `number_of_replicas` is still capped at 9999 before the clamp
    (`index_resolver_lru.cc:683-685`). The `uint32` cast in `manager.cc:1737` therefore cannot wrap.

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| S7 | no | defect | Fixed: the saved `removed` file drops only its own node's pins and is sealed. A `directory` answer serves only applied root lists. | `membership_node.cc:179,799-803`; `node.cc:41-46,89-93,343-362`; `identity.cc:92-109,155-170`; set 261209-004128-387dd3 passed; mutant 261209-013436-6b518c fails "node1 keeps node3 linked" | none |
| S2 | no | gap | Closed by D195: certificate renewal is the `cert-renewal` quest, required before the first release. | PLAN.md D195 | `campaign accept --deferred S2=D195` |
| S8 | no | note | A shard-RPC part opens local shards with the open flags the asking peer sends (`search_host.cc:568,576,492`). It also never checks that this node holds the group and incarnation it names: `PoolShards::shard` opens by path, so `held()`'s "does not hold group" branch (`search.cc:59-61`) cannot fire. Under honest faults, a stale map reads whatever copy is still on disk at that path. | code reading | Optional hardening: mask flags to read-only, and check the group and incarnation against this node's hosted groups. Correctness lens to weigh the second. |

Verdict: APPROVE

## Re-check (Commit: Xapiand:42ff25864)

Commit: Xapiand:42ff25864
Verdict: APPROVE
Date: 2026-12-15

Scope: only the security questions the delta 6e354b056..42ff25864 raises (src/, 47 files), for the
four risks the lead named. Threat model: a trusted cluster, an untrusted client, authenticated
peers that may be faulty. No probe was needed: each answer below is from the code at
Xapiand:42ff25864 and its pinned libraries (http Kronuz/http:ec273dd4, http_parser
Kronuz/http-parser:fcdad32f, consensus Kronuz/consensus:f6bc2785).

### 1. Client-reachable resource use past the request deadline

- **Slow streamed bodies (N-f).** The new streamed forward (`route_stream` and `forward_stream`)
  gives the forward call the request deadline plus 1 s per MiB of the declared length
  (write_route.cc:525). The length is capped at the receiving node before any byte is routed
  (search_views.cc:1218, `STORED_UPLOAD_LIMIT`). The lane clamps the serving side to
  `max_call_deadline`.
  - The receiving node reads the client's body to its end even after the forward ends
    (write_route.cc:530-560), at the client's pace. The 60 s inactivity timeout still bounds each
    gap (manager.cc:1347).
  - The leader holds at most 4 MiB in `StreamedBody`, and then pauses the call's credit.
  - A client could hold the same resources by uploading to the leader directly (D12's path, which
    predates this delta), so the relay adds no amplification. N-f itself stays the owner's call
    (request-deadline quest).
  - If the leader's view stops reading, the call does not stall: the server may end its response
    before it reads the whole request, and the caller then stops sending (consensus
    docs/design/rpc-lane.md, D4 "early end").
- **Placement counts and open_port's 15 s drain.** Many requests cannot stall it.
  - Once open_port sets `closing_bit`, `root()` refuses to count a new placement
    (server.cc:652). A placement counted concurrently re-reads the word and backs out
    (server.cc:660).
  - So only placements already in flight are drained, and each answers by its request deadline.
  - One request can still outlive the bound (S10 below).
- **Lua foreign reads.** `read_foreign_script` now takes the request deadline for both its resolve
  and its document read (processor.cc:534-544, handler.cc:463), so it holds nothing past the
  request.

### 2. Client-triggered aborts and the root view

- The detached paths in the delta all end in a catch-all that logs:
  - `counted` and `run_detached` (pool.cc).
  - `met`'s and `nudge`'s leaves (index_delete.cc:646, :746).
  - `reconcile`.
  - `pump`, whose completion ignores its exception (http_relay.cc:172).
- `wake_index` adds `engine::Error`, which is not a `std::exception`.
- One spot leans on an invariant instead (S11): `forward_stream` pushes chunks inside a lambda
  posted to the shard RPC loop (write_route.cc:552), and `Sender::push` throws `logic_error` if the
  bytes differ from the declared total. Today the totals always match:
  - http_parser rejects a non-digit, duplicate or chunked-plus-length `Content-Length`.
  - The http lib frames the body by it.
  - Only `write_document_view` and `restore_database_view` take a stream (search_views.cc:4134),
    and `write_document_view` reads nothing from it before `routed_elsewhere`.
- The root view's word is written only by start, open_port, quiesce and unbind. A client reaches
  only the placement count, which the closing re-check guards. No client input changes what
  `root()` reports.

### 3. Error answers and logs

The new client-visible texts are fixed strings:

- "the request's deadline passed before its forward"
- "streamed writes are not served here"
- "the cluster's node is stopping", and "starting or being replaced"
- "Index … is being deleted"
- the shard failure reasons "node down" and "the root did not answer the index's shards"

They carry node ids and index paths only, as earlier answers did. No peer address, token, or file
path is added. The new `on_installs` and leave logs name node ids and index paths.

### 4. New peer wire inputs

- `Relayed.streamed` must equal the call's own payload total, or the call is refused bad_request
  (write_route.cc:365). The view then bounds the body.
- `PlacementRequest.node` (tombstones) is a plain u64 filter. The op's decode bound now includes
  `tombstones` (rpc_methods.cc:470).
- `ReplicaResult`'s status is set locally. A peer's status still decodes through `failure_of`'s
  range check.
- `forward_stream` catches `Malformed` from the answer's decode.
- Statistics answers are checked against the asked count before they are indexed (search.cc:304).
- `tombstone_holders` rejects a length that is not 1 + 8k (tombstone.h:63).

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| S10 | no | defect | On a closed cluster of one, a single index create holds its placement count until its last local found returns. `found_here` chains the next local found on every `ok`, past the deadline and past `settled` (shard_map.cc:940, :958, :983). A client's create with many shards (up to 9999) keeps founding after its 503. While it runs, the operator's first token answers "try again", and each attempt makes other creates answer 503 for up to 15 s. The refusal is bounded and retryable, and the work past the deadline predates this delta. | code reading: shard_map.cc:930-985; server.cc:600, :664 | Stop chaining at the deadline or once settled (found_at: check `*settled` and the deadline before `local->found`). Test: with `replica_step` holding the second `found` past the deadline, a token create succeeds within `placement_bound`. A candidate for request-deadline's A4. |
| S11 | no | nit | `forward_stream` assumes the reader yields exactly `length()` bytes. A mismatch throws `logic_error` from `Sender::push` inside an asio handler on the shard RPC loop. That holds today only because of the http framing and the view order above. | write_route.cc:552; rpc.cc:230-236 | Count the bytes in `forward_stream` and cancel the call on a mismatch instead of pushing past or ending short. |
| S12 | no | nit | `StreamedBody::resume` is cleared at write_route.cc:388 without `mutex_`, while `read()` copies it under `mutex_` (:117). Today this is serialized: the pump runs on the view's reactor, and after `abandon()` its next push returns false. But the class claims to be thread-safe. | write_route.cc:117, :388; http_relay.cc:197; http_body_stream.h push | Clear it through a `StreamedBody` method that takes `mutex_`. |
| S13 | no | nit | A write that meets a tombstone runs `gone()`, which ignores the request deadline. It costs a fixed 5 s nudge (index_delete.cc:504), an inline leave of this node that the `leaving` set does not dedupe, and a root read. Each such request also sends one forward_write DELETE per holder. Both are bounded by the cluster size and the duration of the delete. | index_delete.cc:639-666, :757 | Belongs to request-deadline's A4 (no fixed bound on a request path). Optionally route the inline leave through `met`'s dedupe. |

S7 and S2 stand as closed at the previous re-check. S8 stays a note.

### Not run

- No probe job: none of the four risks needed one to settle.
- S10's founding time per shard is not measured. It is non-blocking whatever the time, because the
  refusal is retryable.
- Did not re-review the correctness of the root view or the converge (rulings 1 and 2). The
  correctness lens accepted them.
- Did not re-check certificate pinning or the TLS setup, which the delta does not touch.

## Closure review (D213)

Commit: Xapiand:838176f9a (code head; the CI head Xapiand:4a23a3500 and the branch head Xapiand:b17befcc9 add only .campaign/ commits)
Verdict: APPROVE
Date: 2026-12-16

Scope: the security questions that Xapiand:e7d8c50c6..838176f9a raises, with focus on the rounds after the freeze
(98h-98k).

Threat model: as at the previous re-check, a trusted cluster, an untrusted client, and authenticated peers that may be
faulty. Attribution: the mechanisms below (src/cluster/, the replica list, place_replica) do not exist on master
(Xapiand:718d47b2c) or at the merge base (Xapiand:448494acc), so each row is introduced by the branch unless it says
otherwise. The correctness lens's closure section lists the evidence relied on (CI 49824089270 green, the 98k jobs,
mutants 08e251 and bda920).

**What I checked** (code reading at 838176f9a; no probe job was needed):
- **New peer wire inputs: none.** No src/cluster/rpc* file and no decoder changed in the range: the full-range src diff
  has no new `decode`, `Malformed` or wire field.
  - The one peer-facing change is search parts' bound, `WaitBound::rpc_entry(*call)` (node.cc:290).
  - That bound is the local `request_budget` from arrival (deadline.h:88-92) and ignores any peer-supplied deadline,
    so a peer cannot stretch a part's waits.
- **Resource use, per-path placement lock** (pool.cc:1180-1184):
  - A founder holds one of 64 stripes across its marker, list and directory I/O, on a WorkPool worker only.
  - Concurrent founds that hash to one stripe queue, each for one found's I/O. The holder waits on nothing that needs
    another worker (the ReplicaList writer is elected among its callers, replica_list.cc:520-528), so a flood of
    creates slows founds but cannot wedge the pool.
  - A peer's `found` founds only when the root's record, read before the lock, names this node at that group and
    incarnation (pool.cc:1297-1307). A faulty peer cannot drive arbitrary founds.
- **Resource use, keepalive marking** (membership_node.cc:704-718, node.cc:337-353):
  - Any node a keepalive misses is now marked, and the probe pings each marked node once a second, at most one
    ping in flight per node.
  - Keepalives go only to the leader or to a member or seed-reached node (an authenticated, pinned peer), so the
    marked set stays within the nodes this node has met.
- **Error texts and logs:** the range adds one log line, created_again's (index_delete.cc, "was created again after
  its delete's intent"), naming only the index path. No new client-visible text carries a peer address, token or file
  path.
- **Build and CI:** `-gz` compresses debug sections in the ASan job only (ci.yml:100). The TSan-only
  `STARTUP_SNAPSHOT=false` (manager.cc:124-136) changes nothing in a release build.

| ID | Blocking | Kind | Attribution | Finding | Evidence |
|---|---|---|---|---|---|
| S14 | no | note | introduced by the branch | LeaderHints keeps a node's mark until that node answers a ping. It has no forget for a node that leaves the directory for good, so such a node is pinged once a second for the process's life. 0f21909e4 widens which nodes can be marked from the root leader to any keepalive target. The cost is bounded by the nodes this node has met (one ping in flight each), with no amplification. | write_route.h:126-140 (no node forget); node.cc:337-353; membership_node.cc:710-711 |
| S15 | no | note | introduced by the branch | Under a disk stall, founders on one stripe each hold a WorkPool worker while they wait for the stripe. Before the lock they waited on their own I/O, so they held a worker either way. The lock adds queueing per stripe, not new work, and no request wait sits under it (opens bound their own pins by WaitBound). | pool.cc:1182-1184, :799 |
| A5-r | no (pending: the land gate needs A5's evidence) | gap | already on master (the toolchain) | fuzz rpc_methods has no passing run at the head. Its build failed on master's Homebrew clang SDK issue (hunt Xapiand:b80da4c95), and rebuild 093704-3bdb08 is running. The decoders it fuzzes did not change in the range. | jobs 070113-acec54, 090617-eb42b5 |

S10-S13 stay as ruled (request-deadline's). No earlier row reopens.

**Not run.**
- No probe job and no fuzz run: the A5 rerun is the lead's.
- I did not measure founding under a stalled disk (S15).
- I did not re-check TLS or certificate pinning, which the range does not touch.
- I wrote this review as a subagent, not as a session titled `xapiand · reviewer cluster security`.
