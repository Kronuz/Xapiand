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
