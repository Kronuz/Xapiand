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
