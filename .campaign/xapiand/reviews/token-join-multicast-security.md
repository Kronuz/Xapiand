# token-join-multicast review: security

Commit: 7da2486baf8c50c79f67598b05342e044ac1353a
Verdict: APPROVE
Date: 2027-01-01

Attacker: an unauthenticated host on the joiner's LAN that can send multicast datagrams (and, with raw
sockets on its own machine, spoof their source address), and can run TCP/TLS listeners. Goal: get the
token's secret, get a forged identity saved, crash or exhaust the joiner, or keep it from joining.

## Evidence I relied on

- The code at Xapiand:7da2486ba (diff `origin/master...7da2486ba`, src unchanged since 6de57bc84) and
  consensus at its pin 1f288fc1a77c (`include/consensus/transport/seeds.h`, `seeds_codec.h`,
  `admission_join.h`), read in full where the join and the listener use them.
- No job of this quest has ended yet. A2's 270101-051159-7cf532 (join, off, forged) and its
  fails-without 270101-051204-4afe61 (mutant Xapiand:e656890d6), A3's 270101-052129-8c0bbc (async_check
  --strict, request-deadline table) and A4's 270101-052037-6c497d then 270101-052124-18d8f0 are queued;
  `campaign status` already holds the landing on them and on CI at 9f4055fde7c2. This verdict is the
  code's; a failure among them is a new round.

## What I checked myself

Reading only, no probe job (see Not run). Answers to the lead's questions:

1. Parsing is bounded. `decode_announcement` (seeds_codec.h) drops anything over 512 bytes (the receive
   buffer is 513, so oversize is detected), any magic/version other than DTSD0001, more than 8 services,
   names outside 1..32 bytes of `[a-z0-9._-]`, port 0, repeated names, trailing bytes; every bound is
   checked before a read, and it is fuzzed upstream (fuzz/seeds_fuzz.cc). A well-formed datagram keeps
   only the wanted `xapiand` service. The set is bounded at 256 entries and 16 per source address
   (seeds.h:41-42, 390-392), `offered_` holds at most one copy per entry (offered only when idle and past
   its backoff), and the logs grow at most one "skipped" line per entry per backoff step. No allocation
   scales with the datagram rate.
2. The secret never goes to a non-member. `ct::join` writes the fixed magic, completes a TLS handshake
   (verify_none skips only chain validation; the handshake still proves the peer holds its leaf's key),
   reads the offer, checks the offer's cluster id, then requires the leaf to chain to an offered CA whose
   key pin is the token's (admission_join.h:934-955); only then does the request with the secret and CSR
   go out (admission_join.h:956). So the joiner verifies first, the member second. Announcement content
   reaches the logs only as the parsed source IP (`address::to_string`) and the 16-bit port
   (identity.cc:637, 644), and the failure text there is consensus's fixed strings and numbers (peer bytes
   never reach a `what()` before the CA check). The identity directory gets only `node.key` (made locally)
   before `save_joined` verifies an answer from a CA-proven member (identity.cc:596-599); the test's
   `forged` case asserts `files == ["node.key"]` and no forged port in `peers`.
3. A flood can delay or starve a multicast-only join, never admit a forger: S1 (starvation by
   source-address spoofing, Seeds' own design) and S2 (a 10 s stall per forged entry, this branch's bound).
   Neither breaks a criterion the quest states (no admission, bounded by the limit), and `--seed` still
   joins beside them, so both are non-blocking with options.

Also checked: the test switches (`XAPIAND_CLUSTER_MULTICAST`, `XAPIAND_CLUSTER_JOIN_LIMIT_MS`) compile only
under `BUILD_TESTS` (src/cluster/CMakeLists.txt:41-43), so a release binary reads no environment here; a
hint's failure ends the join only for `issued` or a `join: refused by the member: ` answer
(identity.cc:602), prefixes a forger cannot produce because they are written only after the CA check.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| S1 | no | gap | main | Seeds admits entries first-come: a LAN host spoofing UDP source addresses can fill a real member's 16 per-address slots with bogus ports (or the whole 256-entry set from 16 addresses) before the member's announcement, and keep them by re-announcing within `expire`; the member is then dropped as `address_full`/`full` and never offered, so a multicast-only joiner waits to its limit (a year by default). Availability only, no admission; `--seed` still works. Hunt candidate for consensus (e.g. evict entries whose dials failed before refusing a new target). | consensus seeds.h:390-392, 41-42 | Owner's call: keep (trusted-perimeter model), or a consensus quest | multicast seeds' availability under forgery | "" |
| S2 | no | gap | this branch | Each heard seed's attempt is bounded by min(10 s, time left) (identity.cc:594) and heard seeds are asked one at a time in heard order (identity.cc:635-645); a forger whose announced port accepts TCP and never finishes TLS costs 10 s per entry, 16 entries per source address, so one unspoofed host delays each pass to a real member by up to ~160 s, refilled as the backoff (to 60 s) lets them back in. docs/mechanisms/cluster-discovery.md says a forgery "costs a failed attempt" without its cost. | identity.cc:594, 635-645 | Options: keep and state the cost in the note; a shorter handshake bound for hints (1-2 s on a LAN); ask heard seeds concurrently | multicast seeds' availability under forgery | "" |
| S3 | no | nit | main | A heard seed is dialed at the datagram's source address, so a spoofer can make the joiner open TCP to any address:port it names and send the fixed join magic and a ClientHello (one per target per backoff step). No secret or key material leaves; a reflection note only. | identity.cc:637; seeds.h key by `from_.address()` | None needed | multicast seeds' availability under forgery | "" |

## Not run

No probe jobs: the host had 31 jobs queued, and no question above needed a run to settle. Not run: a
stalling-TLS forger timing S2's delay; a spoofed-source flood for S1 (needs raw sockets); the A2/A3/A4
jobs and CI (queued, not mine to rerun); sanitizers (CI's).
