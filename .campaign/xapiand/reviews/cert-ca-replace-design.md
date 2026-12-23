# cert-ca-replace review: design

Commit: d0d04c164
Verdict: CHANGES
Date: 2026-12-23

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

The shape is right: four steps driven from the record and the keepalives, trust before signing, one
admission, and bundle formats with one decoder each. The design needs one text round. Its guard
skips nodes that are down only briefly (D1). It names the wrong consensus primitive for the drain
(D2). The Renewal lifecycle has a hole at `resigning` (D3). The copy path's bundle at cold start is
not defined (D4). The A3 "neither" check misses the failure it is there to catch (D5). And Q6's
measurement cannot set W (D6).

## Evidence I relied on

None. This is the design round: `campaign status cert-ca-replace` shows no jobs and 0 of 4 criteria
with evidence. The only change after d0d04c164 on the branch (0fa4c809a) is the journal.

## What I checked myself

All by reading; no probe jobs. The pinned consensus sources are extracted at bc89f1a under
`.scratch/xapiand/review-cert-ca-replace-design/consensus/` (`git -C ~/code/Kronuz/consensus show
bc89f1a:include/consensus/transport/<file>`), so the citations below can be reread.

- **Lifecycle (question 1).** I walked each transition with its guard against `full_at`
  (node.cc:278), down after 3 × 500 ms silent intervals (membership_liveness.h:50), the leader's
  Issuer rebuild (joins.cc:108), and `Links::reload` (links.h:149-156). I also checked the join
  exchange, which authenticates neither end in TLS (admission_join.h:30-34, :932), so a key-pin
  renewal works from any leaf.
  - K1 to K6 hold, and so do a restart of the driving leader and a leader change: every step is in
    the record, the table is rebuilt and waits `full_at`, and the leader that applied the record
    signs with `signer(record)`.
  - Counterexamples: D1 (a brief down across `trusting`) and D3 (a save of an A leaf at `resigning`).
    The deadline rows cut nodes, as the note states.
- **Formats (question 2).**
  - Record v3, the directory keys `c`/`g`/`s` and the keepalive keys `t`/`s` are each one decoder.
    The new keys do not collide with today's (rpc_methods.cc:309-316, :392-417).
  - `ca.pem` as a bundle needs no marker: reactor loads every certificate, and the join service
    offers every CA its context trusts (admission_join.h:526-540).
  - Join over a set of pins keeps DTJN0002 and DTJT0002. The leaf's AKID picks between two CAs of
    one subject: `found_ca` sets the SKID (consensus founding.h:104-107), and the issuer sets the
    SKID and AKID (admission_join.h:785-786).
  - Q4 is safe today. No tag contains tokens.cc's first commit (Xapiand:2a5129366), and tags
    alpha.9 to alpha.11 hold no `src/cluster/`.
  - The redundancies are N1 to N3.
- **One admission (question 3).** Every signing path goes through `prepare_admit`:
  - the exchange: `admit`, membership_root.cc:959;
  - the copy path: membership_root.cc:978, then node.cc:85.

  Founding (identity.cc:318) signs only node 1 under the cluster's own new CA and admits nobody. Each
  save goes through `save_joined`: the join at identity.cc:468 and the renewal at
  cert_renewal.cc:259. Founding's own save (identity.cc:322) is the CA's. So one check in
  `save_joined` closes C5 (cert-renewal-design.md:223), once D4 defines the bundle it checks against.
- **Q1 (question 4).** Read consensus's `Links::retire`, `Connection::close`, the rpc lane's Drain
  and HostTransport's drain at bc89f1a; the result is in D2.
- **Tests (question 6).**
  - A1's checks are values: 0 refused of thousands, byte-equal files, the generation, tokens
    revoked, the 409, the raw dial closed after 0 bytes, an abort count of 0, and three mutants.
  - A2's checks are values too.
  - A3 has a test per kill point plus `crash-save`, but its "neither" check is too weak (D5). It has
    no cold start (D4) and no leader change without a kill (N10).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | yes | defect | this branch | `trusting` advances when every **up** node reports `trusts = G`, and nothing makes the step last. A node silent for 1.5 s (down_after 3 × 500 ms) is not up, and the leader can commit `resigning` about 1 s after `trusting`. The node keeps [A]. If it comes back once the root voters have renewed (within W of `resigning`), every peer and root member presents a B leaf. Its links and directory fetches fail verification, and its renewal targets answer `ca` (it pins only A). It is up and linked to nobody until the operator restarts it with a token. No deadline is involved. Trace: X restarts (5 s), `ca replace` commits, the 3 others report, `resigning` commits, voters renew in [0, 10 s), X returns: cut. At 100k nodes some members are always restarting, so every replacement makes token restarts. | design §D1 table, "Up" paragraph; §"Never trusting neither CA" premise; membership_liveness.h:50; node.cc:278 | `trusting` waits for every member not retired, down ones included, until its 10 min deadline. `resigning` keeps waiting on up nodes only: a node holding [B, A] survives a down through settle (D10 row 2). Test A2 `blip`: node 4 stopped just before `ca replace`, restarted 5 s later; it runs with no token, `node.pem` under B. Mutant: the guard on up nodes cuts it. | which nodes a step waits for | |
| D2 | yes | defect | this branch | D9 and Q1 drain through `Links::retire`. That is a TLS close (`Connection::close`, connection.h:168-172: queued frames, then close_notify), not a drain. The peer ends at close_notify (connection.h:348), and its later sends throw "send after close" (connection.h:160). The link's end closes the rpc lane, which ends every started call `connection_aborted` (rpc.h:474-493). Xapiand maps that to `aborted` (rpc.cc:205), which is not retry-safe (rpc.cc:115-127), so a write in flight fails and A1 breaks. The contract D9 wants already exists as the rpc lane's Drain. `Lane::drain` (rpc.h:462-470) ends unstarted own calls `not_processed`. The peer's unstarted calls end `not_processed` (rpc.h:851-868), and Xapiand retries those (write_route.cc:197). Started calls finish, then feed closes gracefully (host_transport.h:1146-1148). Calls placed meanwhile queue for the redial (host_transport.h:1477-1481), so they are never refused. It is bounded by `drain_deadline` 5 s (host_transport.h:307), not the note's 10 s. It is reachable only through the private `start_drain` (host_transport.h:1540). The public `drain()` (host_transport.h:686-696) sets `loop.draining` and refuses every new call (host_transport.h:1471-1473). That is shutdown, unusable for rotation. Also, `Links::reload` walks established and offered slots only (links.h:151). A handshake in flight under the old context becomes a link carrying the old leaf, and that link is aborted at settle. | design §D9, Q1, §Tests consensus line; consensus files cited, at bc89f1a | Have D9 name the consensus addition. `reload(tls, rotate)` runs on each loop after `Links::reload`. It calls `start_drain` on every peer's Bulk lane without `loop.draining`, closes Control links gracefully, and makes a handshake begun under the old context never become a link (or drain once it does). Either state the bound as `drain_deadline` or raise it with a reason. Consensus tests (values): a call started before rotate is answered `ok`; a call placed after it succeeds on the new link; a handshake begun before it ends drained; aborted 0. Mutant: rotate via `retire` gives aborted > 0. | link rotation without aborts | |
| D3 | yes | defect | this branch | D8 has no row for a save of a leaf the signer did not sign at `resigning`. Take a round issued under A in `trusting`: a routine renewal, or the start row's round. Its save lands after `resigning` applied. D8's row "saving \| saved, loaded, at `resigning`" arms the node at the new R, 2/3 of the leaf's life away (months for a 1-year leaf). The node then reports `signed = G − 1` with nothing due. The leader settles after W + 10 min, the node's links abort, and nothing re-arms until R or a restart. The same happens when a voter one step behind (a stale copy) serves the round at `resigning`. | design §D8 table rows 4-5; §D4 `signed`; identity.cc:344-357 (R at 2/3 of life) | Replace the per-event rows with one Renewal invariant. After every trust, save, load and start: if the applied step is `resigning` or settled and the loaded leaf is not under `signer`, a round is due in [0, W) (at once when settled). This also makes a node cut at settle that holds B renew by itself. Test: a switch holds a round's save across the `resigning` commit; the node is renewed under B before settle. Mutant: arm at R; the node is cut. | Renewal answers every step | |
| D4 | yes | gap | this branch | D7 checks a save against "the applied directory's [bundle] when this process applied one, else `joined.ca`", and makes `sign_renewal` return "the certificate only". The copy path runs exactly when no root leader exists: the cold start (`cold_ready`, node.cc:320; cert_renewal.cc:212), where no directory has been applied. Its bundle is then empty (every save refused) or one CA. A voter renewing from its copy at `trusting` would rewrite `ca.pem` as [A] and drop B. D7's claim that "a cold start mid-replacement links" has no test. | design §D7 last paragraph; identity.cc:413; node.cc:85, :320 | The bundle is the applied directory's, else the saved `ca.pem`'s (`read_bundle`), else the offer's (a join). Test A3 `cold`: stop every node at `trusting` and at `resigning` with leaves expired, then start them all. Every node links, and `ca.pem` holds [B, A]. Mutant: the bundle from `joined.ca` leaves a node with no links. | one bundle source per save | |
| D5 | yes | gap | this branch | A3's "neither" check samples each `ca.pem` for "a CA of the record's bundle". It passes in D1's counterexample: the node holds [A], which is in the record's [B, A], while every peer presents B. The invariant A3 claims is pairwise and on loaded state: each up node's loaded bundle holds the issuer of every up peer's loaded leaf. | design §Tests A3 | Sample every pair of up nodes every 100 ms, through a test endpoint or `cluster ca` fields: the pin of j's leaf issuer is in i's loaded bundle. Also require Links `unverified` 0 before settle. Keep A1's refusal count. | which nodes a step waits for | |
| D6 | yes | gap | this branch | Q6 confirms W's 200 renewals a second on a four-node cluster with a 12 s lifetime. That measures latency, not the leader's throughput. A renewal at the leader also scans every node record (`prepare_admit`, membership_root.cc:196), so its cost grows with members and a replacement costs O(N²) at the leader. If the real rate at 100k is a tenth of 200/s, `resigning`'s fixed W + 10 min deadline (1,100 s) settles with most nodes unrenewed. That is a cluster-wide cut, against A1. | design §D1 W, Q6, §First steps 2; membership_root.cc:196 | Measure renewals/s at the root leader of a 3-voter root holding N = 1k, 10k and 100k synthesized node records. A load client runs K = 8 to 64 concurrent renewal exchanges under `quiet strict`, on Linux and macOS. Report the sustained rate, p99 and join-pool refusals; W's per-member cost comes from the 100k point. Count `resigning`'s deadline from the last progress (an up node's `signed` reaching G), not from `ca_since`. A pin-to-node index is a hunt row if the scan dominates. | limits load-bearing | |
| N1 | no | nit | this branch | Record v3 states the step three ways: `ca_step`, the count, and whether the second key is empty. Each pair needs a decoder refusal. The step can be derived: 1 CA is settled, 2 with both keys is trusting, 2 with the second key empty is resigning. Dropping `ca_step` gives one field and three refusals fewer. Keeping it explicit is the owner's call. | design §D2 | Derive the step, or keep it as is. | | |
| N2 | no | nit | this branch | `read_bundle` refuses more than 16 CAs (consensus's offer cap), while the record and the directory cap at 2, and only Xapiand writes the file. | design §D5 vs §D2, §D3 | One bound, 2, by the writer's mechanism. | limits load-bearing | |
| N3 | no | nit | this branch | D5 calls `ca.pem` newest first, but D6 makes `Joined.ca` issuer first, which gives [A, B] at `trusting`. D8's start row ("leaf not under the first CA") then fires a needless round under A at each restart during `trusting`, because the file is [B, A] with leaf A. | design §D5, §D6 item 3, §D8 start row | Define the start row by "the leaf not under any CA of the bundle, or the token's pin outside it". D3's invariant covers the rest. | | |
| N4 | no | defect | this branch | `founder_record` runs at every start while `ca.key` exists (server.cc:172). An `erase_ca_key` that fails is kept (node.cc:291-298). After a replacement, it reads the first PEM of `ca.pem` (B) against kA and throws "damaged", so that founder no longer starts. | identity.cc:420-434; server.cc:172; node.cc:291-298 | State in D2 or D5 that `ca.key` is erased once the record holds a CA, or that `founder_record` is read only when the root has no record. | | |
| N5 | no | nit | this branch | D12 says "a join admitted mid-replacement gets a certificate under that step's signer". With every token revoked and minting refused, only key-pin rejoins are admitted mid-replacement. | design §D12 | Reword. | | |
| N6 | no | nit | this branch | D13's reissue with B's key equal to A's is refused by D11 ("the key of a CA in the bundle"), and the two CAs share a SKID. This is consistent with Q7's "not built", but "this lifecycle carries it" needs both changed. | design §D13, §D11 | Say so in D13. | | |
| N7 | no | nit | this branch | Q4 holds only while no tag contains `src/cluster/tokens.cc`. | `git tag --contains 2a5129366` (none) | Land before any tag cut from master, or add the v2 decode. | | |
| N8 | no | nit | this branch | `trusts` is reported "after reload", but `HostTransport::reload` posts `Links::reload` to each loop (host_transport.h:541-542). | design §D8 row 1 | Report after the posts ran, or accept one keepalive of lag. | | |
| N9 | no | nit | this branch | A node whose `ca.pem` write fails keeps [A] in memory too and is cut at the deadline. Loading the bundle into the context first and persisting on retry would keep a disk-full node linked through settle. | design §D8 row 6, §Failure rows 1 | The owner's call: keep as is, or load first. | | |
| N10 | no | gap | this branch | A3 has no row for a leader change without a kill: the root leader partitioned from the other voters at `trusting` and at `resigning`. | design §Tests A3 | Add `partition-K3` and `partition-K5` with A1's file checks. | | |

## Rulings on the open questions

- Q1: not as written. `Links::retire` aborts started calls (D2). The pinned rpc lane Drain already
  gives the contract, plus queued calls carried to the redial instead of answered `not_processed`.
  Consensus must expose it as a rotating reload first, with D2's tests.
- Q2: agree. Refuse minting from `trusting` until settled, so every token pins the one CA every
  member holds.
- Q3: agree to deadlines and no `--finish`, since an unbounded wait never ends at 100k nodes. Two
  amendments: `trusting` waits for every member, down ones included, until 10 min (D1); `resigning`'s
  deadline counts from the last progress (D6).
- Q4: agree. No migration of version 2: verified that no tag holds `src/cluster/`. Landing must
  precede any tag (N7).
- Q5: agree. A closed cluster of one refuses `ca replace`, naming `token create`.
- Q6: not confirmable by a four-node measurement. Run D6's measurement (renewals/s at the root leader
  against 1k, 10k and 100k node records, 8 to 64 concurrent renewals, Linux and macOS) and set W's
  per-member cost from its 100k point.
- Q7: agree, not this quest (N6).

## Not run

- No job ran. Every finding is by reading at Xapiand:d0d04c164 and consensus:bc89f1a; none of
  D1-D6 is disputed behavior that reading could not settle.
- The kill-point model in First steps 2 was not written; it should include D1's brief down and D3's
  save race.
- Not checked: `NodePins::verifies` against a chain under the second CA of a same-subject pair
  (assumed from the AKID), the closed-node renewal path behind Q5, and strata's own consensus pin.
