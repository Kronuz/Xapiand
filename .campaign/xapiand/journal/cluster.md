# cluster: journal

State: waiting on jobs 261130-094104-6d4fd5 (A2 cluster_route_*), 261130-094109-029984 (A2 control: mutant/xapiand/cluster-route-redirects must fail cluster_route_election), 261130-094112-157d2a (A5 rpc and membership at the merge), 261130-094121-f2fa49 (cluster check, expected red: no shard map), 261130-094121-d623ae (no-walk, expected red: the walk is in search_views.cc); CI on the push of Xapiand:d0a3ab212
Quest: .campaign/xapiand/quests/cluster.md (the lead's; never edit it)

## Doing

2026-11-30: merged master (1314 commits: journal-replaces-wal, consensus-join-v2, consensus-recover-gate,
placement, group-heal, node-admission, multicast-seeds) at Xapiand:cc8f51ffe. One conflict,
`CMakeLists.txt`: master's task, completion and journal pins kept; consensus now comes from strata's pin
(consensus:6e1122cc, which has the RPC lane, transport admission and `Seeds`); `CONSENSUS_TRANSPORT` is set
before strata makes consensus available, with reactor declared ahead so Xapiand's reactor pin wins (R13).
Built A2's routing core: `src/cluster/write_route.*` (`route_write`, `serve_forward_write`, `LeaderHints`,
`RpcWritePeers`), `tests/cluster/test_route.cc` (7 cases over three TLS hosts), `docs/mechanisms/shard-groups.md`.

Local, under `quiet light` at Xapiand:d0a3ab212 (Ninja, build/): all 28 `cluster_*` tests pass
(rpc 9, rpc_methods 3, route 7, membership 5, search 4); route cases 11, 18, 11, 6, 10, 6, 12 checks.
Consensus at strata's pin needed two test fixes (Xapiand:d0a3ab212): `HostTransportOptions::open_of`
is required now, and OpenSSL's headers must come as user includes (R15).

Old jobs at Xapiand:ff4ca20e7, stale (master changed underneath: the shard path is now strata::group):
261121-172909-58037c (cluster_* tests) passed; 261121-172931-6d32fb (admission control) passed as required;
261121-172942-3f8c76 (cluster check) red on membership, read, search, aggregations, failover, replay (no
shard map yet: nodes 2 and 3 404 on node 1's index); 261121-172942-792d1c (no-walk) red: the walk is still
at `src/server/search_views.cc:2361`, which the search task takes once journal-replaces-wal freed it.

2026-11-21 (2): A5 closed: TSan x3 261121-085756-35e5b9 and plain 261121-054412-d9be07 green, CI
green at Xapiand:ff4098d0b (CI 44910406634, arm64 44910406427, FreeBSD 44910406369). Built what
waits on nothing: membership's M7 admission rule (`src/cluster/membership_admission.*`) and the
root leader's keepalive table (`src/cluster/membership_liveness.*`), pure code with unit tests
(`tests/cluster/test_membership.cc`: admission, the model's 4,000 random histories, cold check,
liveness, duplicate) and `docs/mechanisms/cluster-membership.md`. No master merge: these jobs need
nothing from it.

2026-11-21: read the 2026-11-20 jobs and CI at Xapiand:44c2ba5e4; fixed this quest's one red,
merged master (clean, Xapiand:4fa179c7c), pushed. Membership design is at revision 3
(`docs/design/cluster-membership.md`), waiting on the lead's design round; nothing of it is built.

Failures and whose they are:

| Failure | Cause | Owner |
|---|---|---|
| TSan `cluster_rpc_streams`: 261120-095830-2935c9 (exit 8), CI "Unit tests under TSan" | `test_streams`' forward_write handler ran `CHECK_EQ` on the loop thread, racing `testh::checks` | this quest; fixed at Xapiand:a2470c24a (the handler records an atomic, the main thread checks) |
| build-test 261120-104100-17872a (exit 1; ctest 89/89 green), CI "Blocking calls on reactor paths", arm64 and FreeBSD rows `t1_strict_owed` and `gate_tools` | `async_check --strict`: `async_allowlist.tsv:37` `src/engine/strata/shard.cc` 6 hits for 5 allowed, `pool.cc` row stale; files this branch never touched | master at the merge base Xapiand:b9de2ed42; fixed on master by Xapiand:bf593a759 and Xapiand:7290c10d8, in this branch by the merge |
| cluster 261120-104101-0779b2 (exit 2) | `harness/run_all.sh cluster`: "unknown layer: cluster" | the lead's; fixed 2026-11-21T05:54 (the check now runs the checklist on 3 and 5 nodes); expected red until `shard-map` |
| no-walk 261120-104101-65db6c (exit 1) | `expand(Endpoint::cwd` is still in `src`: removing it is task `search` (A3), not built | expected red until `search` |

Passed and standing: e2e 261120-104101-6fec3b; A5 tests 261120-104107-5a4591; fuzz smoke
261120-104118-187dc4 and seeds 1-3 261120-104125-6ca616, 261120-104127-4d45de,
261120-104128-564b3a (75 min, no crash); ASan+UBSan 261120-095833-f98de7.

## Next

1. Read this round's jobs (State) and CI at the pushed head.
2. The shard map over the root's placement records (`strata::placement::namespace_record`) replacing
   `StaticShardMap`, groups on `rf` nodes through `strata:group-install`, and the HTTP write path calling
   `route_write`: needs the lead's ruling on Blocked on B4 (the write path's files).
3. `membership` wiring: every consensus piece is at strata's pin now (transport admission, `Seeds`); the
   keepalive handler feeding `LivenessTable`, admission over the hello, the join exchange.
4. Streamed `forward_write` bodies (uploads past 16 MiB) through the router; `linearizable` reads.

## Dependencies at 2026-11-30

| Contract | State | What it gates here |
|---|---|---|
| `consensus:rpc-lane` | landed; at strata's consensus pin 6e1122cc, which this build uses | everything over the RPC |
| `consensus` node admission, `Seeds` | landed (`node-admission`, `multicast-seeds`); at consensus:6e1122cc | `membership`, multicast (A4) |
| `consensus` join v2, recover gate | landed (consensus:deb12f7b, newer than strata's pin) | joins after the root's recovery (A4); waits on strata's next consensus pin |
| `strata:group`, `strata:group-install` | landed (`group-core`, `group-heal`) | groups on `rf` nodes (A1, A2, A6) |
| `strata:placement-records`, `placement-repair` | landed (`placement`) | the shard map, patterns, drain, replicas |
| `xapiand:command` | landed (`journal-replaces-wal`, Xapiand:9c3ee442a) | what a forwarded write proposes at the leader |
| `prospect:supplied-stats` | landed | `search` (A3, met) |
| master's 7c rows | `master-rows-after-jrw` active | this quest lands after it |

## Blocked on

- B4 (lead): A2's wiring. The router is built and tested (`src/cluster/write_route.*`); calling it
  from the HTTP write path needs `src/database/handler.*` (or `src/server/*_views.cc`) to resolve a
  write's shard to a group and call `route_write`, and `ShardEndpoint::write_document`'s propose to
  answer `not_leader`/`unavailable` as `LocalWrites`. The lead said not to touch `handler.*`,
  `pool.*` or `shard_group.*` unless a criterion needs it: A1 and A2 need it. Options:
  (a) widen the file set to `src/database/handler.*`, `src/database/shard_group.*` and
      `src/server/document_views.cc` (or wherever the write route sits) once master-rows-after-jrw lands;
  (b) a seam master owns: one hook in `handler.cc` that a cluster build fills, the rest in `src/cluster`.
  Recommendation: (b), a hook of a few lines plus (a) for `shard_group.*`'s leader answer, after
  master-rows-after-jrw lands, so the two never edit the same file at once.
- B3 (owner via lead, open since 2026-11-21): how a joiner's pin reaches the cluster; recommendation
  (b) the cluster CA as trust anchor, pinned at first join. The membership design (revision 3, D157,
  D158) uses tokens with the CA fingerprint, which may answer it: lead, confirm.
- B1 and B2 closed: B1 answered (CMake in the file set); B2 landed as consensus `node-admission`.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | none yet |
| A2 | at Xapiand:d0a3ab212: routing core only (statuses, hop counts over three TLS hosts, a fake group): 261130-094104-6d4fd5; control 261130-094109-029984 (mutant/xapiand/cluster-route-redirects). Not met: the HTTP write path does not call the router (B4) |
| A3 | none yet |
| A4 | none yet |
| A5 | at Xapiand:4fa179c7c: plain 261121-054412-d9be07 and TSan x3 261121-085756-35e5b9 (at Xapiand:ff4098d0b, same code) green; CI green at Xapiand:ff4098d0b; control 261120-095855-16a31d (mutant/xapiand/cluster-version fails `cluster_rpc_versions`); rerun at Xapiand:ff4ca20e7 in 261121-172909-58037c. Earlier: at Xapiand:f49d0e0f7: tests 261120-104107-5a4591, fuzz 261120-104118-187dc4 (smoke) and 261120-104125-6ca616, 261120-104127-4d45de, 261120-104128-564b3a (seeds 1-3, 25 min each, no crash); at Xapiand:37f0c5a5f: ASan+UBSan 261120-095833-f98de7 green, TSan 261120-095830-2935c9 red (test race, fixed at Xapiand:a2470c24a); control 261120-095855-16a31d fails as required; at Xapiand:4fa179c7c: e6cd96 never built (wrong build dir). |
| A6 | none yet |

## Tasks for other agents

Parallel writers pay only once the strata contracts exist. Once `group-core` and
`journal-replaces-wal` land, `shard-map` and then `search` (after `shard-map`'s contract) are the
two worth their own agents; `migration` and `api` follow. `membership` waits on B2 and B3.

## Result

Not yet.

## Rulings I made

- R15: `tests/cluster` sets `CMAKE_NO_SYSTEM_FROM_IMPORTED`: on this host the compiler adds
  `-I/usr/local/include` (Homebrew's OpenSSL 4.1 headers) ahead of every `-isystem`, so OpenSSL::SSL's
  3.6 headers lost and consensus's `admission.h` called `ASN1_STRING_get_length` (4.1 only), which
  libcrypto 3.6 lacks. Hazard for the lead, not this quest's: master's `XAPIAND_OBJ` compiles its TLS
  code against the same 4.1 headers while linking 3.6 on this host; it links today only because it
  calls nothing version-gated.

- R13: one consensus in the build, strata's pin (consensus:6e1122cc), replacing this branch's
  consensus:e1f249d declaration (which came after strata's and was ignored). `CONSENSUS_TRANSPORT` is set
  before `FetchContent_MakeAvailable(prospect)`, and reactor's declaration moved ahead of it, so
  consensus's own reactor pin (ab69cf26) never wins over Xapiand's (886131ba). The branch's completion
  and journal pins are dropped for master's newer ones; strata sets `COMPLETION_TASK`.
- R14: the router counts attempts, not redirects: two at most, whether the first miss is a redirect or
  a node that never started the call (no connection, expired, drained, overloaded), which tries the
  record's next replica up. A node already asked is never asked again. `unavailable` and
  `unknown_group` answer 503 with no second attempt (an election cannot fix them within one hop). A
  failure after the server may have run is never resent (504, `unknown_outcome`). Every 503 carries
  Retry-After 1 s, the minimum election timeout. The hint table drops its lowest group when full
  (a dropped hint costs one redirect), rather than an LRU, since hints are an optimization.

- R12: membership's admission and liveness are built ahead of their wiring as pure code (no
  transport, no msgpack, their own static library), so they are tested now and the wiring only
  calls them. Timing: `suspect` at two silent 500 ms intervals and `down` at three (D6's "500 ms x
  3 misses"), so a 250 ms sweep logs `down` within 2 s (A4). The largest u64 number is `stale`
  (no offer above it). The admission control is an inverted job (`! ctest`), since `--fails-without`
  needs a criterion and M7's (A11) is not in the quest's A1-A6.

- R11: the cluster-check and no-walk reds are not this quest's code to fix now (the first is the
  check's command, outside the file set; the second is task `search`); the master merge is a plain
  `git merge master`, not `campaign land --merge-main`, which may land.

- R3: application failures ride the lane's `Error` frame (code 256 + Status, text), never a
  response body, so a stream that fails midway and one refused up front look the same to the
  caller; `not_leader`'s hint and `version_refused`'s range are decimal text.
- R4: an envelope is at most 16 MiB (Xapiand's largest buffered body, `search_service.h`);
  bodies and blobs are payloads, streamed, so the bound never caps a document.
- R5: `forward_write` and `get` relay the HTTP request itself (`Relayed`/`Answer`), so the
  serving node runs the handler a local request runs and `hops` carries D8's bound.
- R6: payload bytes that arrive before a handler sets its sink stay unconsumed, holding the
  caller's credit instead of extra memory.

- R1: the shard RPC carries its own version in every call's header (u16, the range `[1, 1]` now)
  instead of riding the lane's hello version (`Link::rpc`), which selects the lane's frame magic
  and is consensus's. A call outside the server's range is answered `version_refused` with the
  server's range, which the client names `PeerVersionRefused`.
- R2: method ids are `0x58530000 + n` ("XS"), so other users of the same host transport
  (consensus's own methods, Detent's fetch) never collide with Xapiand's.
- R7: completion is pinned in Xapiand too (d8b538c67, newer than strata's e49f288): journal 9e11713ed
  needs it, and its `completion::task` needs `COMPLETION_TASK` on before strata makes completion
  available, so the root sets it. journal is declared with no Xapiand include site, so
  `harness/pins_check.py` A1 now also lists journal (varint was already listed); the lead may
  prefer journal declared by strata at its next pin and the declaration dropped then.
- R8: `tests/cluster/CMakeLists.txt` drops the root's `MSGPACK_EXCEPTION_HEADER` and
  `RAPIDJSON_PARSE_DEFAULT_FLAGS` definitions in its directory, so the cluster code builds against
  `msgpack::msgpack` exactly as the library ships it (the build that was green standalone); linking
  `XAPIAND_OBJ` instead would pull the whole server into a decoder fuzz target.
- R9: the fuzz target adds `-fno-sanitize-recover=all` to the other targets' flags, so a UBSan
  report stops the run and leaves a crash file. Its oracle: a decoder returns a value whose
  re-encoding decodes to the same value, or throws `Malformed` (MsgPack-holding messages are
  re-decoded only: NaN never equals itself).
- R10: the hour is three 25-minute runs (75 minutes, seeds 1 to 3) behind a 60-second smoke: a
  light fuzz job is capped at 30 minutes including the run.
