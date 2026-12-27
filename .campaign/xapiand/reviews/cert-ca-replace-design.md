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

## Re-check (revision 2, 8203997c6)

Commit: 8203997c6
Verdict: CHANGES
Date: 2026-12-23

Revision 2 closes D1, D4, D5 and D6, and fixes D3's runtime events. Two blocking findings remain,
each in a class an earlier round had, so they open a converge item:

1. D7: the consensus brief's make-before-break rotation cannot be built as specified on the pinned
   transport, and C2 does not test it.
2. D8: the start condition N3 asked for leaves a node cut when it restarts after `settled(B)` with
   [B, A] and an A leaf. Decision D1's table and D10 row 2 promise that node needs no token.

Q8 and Q9 are sound as ruled.

### Evidence I relied on

None. This is a design round with no jobs. The only paths changed between d0d04c164 and 8203997c6
are the note and the journal. Everything below comes from reading Xapiand at 8203997c6 and
consensus at bc89f1a (the `CMakeLists.txt:753` pin, copied under
`.scratch/xapiand/review-cert-ca-replace-design/consensus/`).

### What I checked myself

- **D1.** Decision D1 waits for every non-retired member, down ones included, until `ca_since` +
  10 min. Only up nodes count for `resigning`. "A member behind at a deadline" names each cut, with a
  warning and in `cluster ca`, so no member is cut silently. The only way an up node can end up
  trusting neither CA is that table's rows 1 and 2, and both are named. Row 4 ("resigning's
  deadline, down: at restart its start round renews it under B") depends on D10 row 2, which D8
  breaks.
- **D2.** The diagnosis and the Drain contract match the code. `start_drain` and `Lane::drain` are
  at host_transport.h:1540-1549 and rpc.h:462-472. A received Drain makes the peer's lane
  `draining()` (rpc.h:472, :851-857), so the peer's new calls go to `pending`
  (host_transport.h:1477-1481). Control retire also holds: `feed` returns while the connection is
  draining (host_transport.h:1101), `ended` rebuilds the rings from what is queued and pumps a new
  dial (:1200-1217, `reset` :990-1010), so Raft frames reach the redial. `join` over a set of pins
  is a local change at admission_join.h:944-970. Bulk's item 1 is not buildable as written: D7.
- **D3.** I walked the Renewal invariant against every row of decision D8: armed, due, saving,
  backoff and stopped, under trust, save, load, a round's `ca` answer and start. A late save at
  `resigning`, a stale voter and a node cut at settle are covered. Start is not: D8.
- **D4.** Decision D7 gives one bundle-source order for every path. At a cold start the copy path
  takes row 2, the saved `ca.pem`, and A3 `cold` has its mutant.
- **D5.** The pair check runs over every ordered pair of up nodes every 100 ms, on loaded state, via
  `cluster ca --local`, with `unverified` 0 until settle. It catches finding D1's counterexample.
- **D6.** W = max(10 s, members × 2 / r₁₀₀ₖ) spreads one replacement over W at half the measured
  rate. The 111 per second floor is 2 × 100k / 1800 s, consistent. The scan it cites is real
  (membership_root.cc:196-208, a full `nodes_begin..nodes_end` decode for each admission). The
  progress deadline counts from the last progress, which removes the cluster-wide cut. Sound.
- **Earlier properties.**
  - K1 to K6 are unchanged and still hold. The `ca.key`-first, `node.pem`-last row is new and
    consistent with N4.
  - One decoder per format holds. The record derives its step. The directory carries `s`
    explicitly, because the keys stay at the root, and its one decoder refuses a step the count
    contradicts.
  - One admission holds. D10's token rejoin goes through the exchange's `admit`, and every save
    goes through `save_joined`.
- **Q8 (persist, then load).** No hazard. A crash between the erase, the write and the load
  restarts from the persisted bundle. A disk-full node is named, and it costs at most `trusting`'s
  10 min.
- **Q9 (derived step).** No hazard. The three shapes are disjoint, and the decoder refuses the other
  two (one CA without a key, two CAs with the first key empty). The directory is built from
  `step()`, so the two cannot disagree. The cost is that a CA with no key can never be in the
  record, and nothing in this quest needs one.

### Status of round 1's findings

| ID | Status | Where |
|---|---|---|
| D1 | closed | decision D1, its bullets, "A member behind at a deadline", A2 `blip` with its mutant. Row 4's promise is carried by D8 below. |
| D2 | partially closed | decision D9 and the Drain contract are right; "Consensus quest" item 1 and C2 are not (D7) |
| D3 | closed for runtime events, regressed at start | decision D8's invariant, A2 `late-save`; the start condition (D8 below) |
| D4 | closed | decision D7 "Its source, in order"; A3 `cold` |
| D5 | closed | decision D11 `--local`; §Tests, the pair check |
| D6 | closed | "Renewal rate at the root leader"; decision D1 deadlines |

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D7 | yes | gap | this branch | "Consensus quest" item 1 says the drained Bulk link leaves its slot at once, "as a retired link stops counting", so the redial takes the slot while old calls finish. On the pinned code that fails three ways. (1) Only a connection that is closing stops counting (`find`, links.h:165-168; `retire` is `connection->close()`, :418-421). A lane Drain leaves the connection open until `feed` sees the lane drained (host_transport.h:1149-1152). (2) The peer still holds the old link undrained, so `wins` refuses the redial's hello (links.h:497-499). The peer's own new calls wait in `pending` behind its received Drain (rpc.h:472; host_transport.h:1477-1481). Neither end gets a new link until the old one ends. (3) If the slot were freed anyway, `established` sets the one group `Lane` to the new link and calls `reset` on it (:1183-1188). `open_rpc` then calls `close_rpc` on the draining lane (:1512-1514, :1643-1649), which ends every started call `connection_aborted` (rpc.h:474-493), exactly what finding D2 removed. That happens because `RpcPeer` holds one lane per peer, and frames reach it only while `peer.link == &link` (:1429-1432). As specified, the rotation is break-before-make: calls placed at either end wait for the slowest started call, up to `drain_by` (30 s for Xapiand). C2 passes under that, since it checks only `ok` on another wire id, so the claim in the journal's rulings has no test. | consensus files cited, at bc89f1a; design "Consensus quest" items 1 and 3, C2 | Choose one and specify it. (a) Make-before-break: name the changes. Each link gets its own rpc lane and its own group-lane state, frames are routed by link, and a link whose lane sent or received Drain stops counting at both ends (in `find` and `wins`). C2 then holds a started call on the old link and requires that a call placed meanwhile is answered `ok` on the new link before the held call ends. Mutant: with one `RpcPeer` lane, C1 ends `connection_aborted`. (b) Keep break-before-make and state its bound: a call placed during a rotation waits up to the slowest started call. Report A1's p99 with a streaming write of 16 MiB or more in flight across a rotation. Either way, add a criterion that a group transfer on Bulk across a rotation completes. Idle drain skips grouped lanes (`lane_idle`, :1551-1557), and rotation does not. | link rotation without aborts | round 1 (finding D2's fix) |
| D8 | yes | defect | this branch | The start condition is defined by membership (decision D8, N3): "a restart at `trusting` with [B, A] and leaf A runs no round". The invariant needs an applied step, which a restarted process has only once it applies a directory. A node down through `resigning` and restarted after `settled(B)` holds [B, A] and an A leaf. Every peer now trusts only [B] and refuses that leaf (`Links::reload` and `reserve` → `current`, links.h:149-156, :517-526). So the node never applies a directory and the invariant never fires. The start condition is false (A is in the bundle), so the Renewal arms at R (cert_renewal.cc has no trigger for having no links). The node is cut until R or a token. That breaks decision D1's table row 4, D10 row 2 and A2 `down-during`, the common restart at 100k nodes, since `resigning` lasts at least W. Round 1's start row ("not under the first CA") did catch this. N3's fix removed it, my suggestion included. | design decision D8 "The start condition…", decision D1 "A member behind", D10 rows 2-3; links.h cited; cert_renewal.cc:126-171 | At start, a two-CA bundle whose loaded leaf is not under its first CA makes a round due within [0, W) by the generation's draw. At `trusting` that round re-signs under A, which is harmless and paced. Alternatively, persist the applied generation and step beside `ca.pem`, which is a new format. The unit test is the invariant's start cell ([B, A], leaf A, no directory applied: due within W). A2 `down-during` is the cluster test. Mutant: the start condition by membership alone; node 4 stays cut, with `unverified` above 0 at its peers. | Renewal answers every step | round 1 (finding D3 and N3's fix) |
| N11 | no | defect | this branch | Decision D7 row 2 adds "the offer's CA whose key pin is the token's, placed first", justified by "a token is minted only when settled, so its CA is the newest". A deployment restarts with its original run command (decision D10), so the token often predates the replacement, and its CA (A) is already in the saved [B, A]. Read literally, that writes [A, B, A]. `read_bundle` refuses more than 2 at the next start, or at best the bundle comes out oldest-first. | design decision D7 row 2; decision D5 (`read_bundle` bound) | Add the token's CA only when its pin is outside the saved bundle, and never reorder. Unit test: row 2 with a token whose CA is in the bundle leaves it byte-equal. | one bundle source per save | round 1 (finding D4's fix) |
| N12 | no | nit | this branch | `trusting`'s deadline and `ca_since` use the leader's wall clock. A new leader whose clock runs ahead commits `resigning` early, which cuts members that are not yet trusting. | design decision D1 "Deadlines" | Count the deadline from the leader's own steady clock from `full_at`, as `resigning` already does, or name the skew bound. | which nodes a step waits for | |

### Not run

No job and no executable model ran. D7 and D8 both follow from the cited code, so neither is a
dispute that reading could not settle. Still not checked: `NodePins::verifies` under the second CA
of a same-subject pair (now consensus C9), and strata's own consensus pin.

## Re-check (revision 3, bc2f7d31d)

Commit: bc2f7d31d
Verdict: APPROVE
Date: 2026-12-23

This is the converge round. Revision 3 closes D7, D8, N11 and N12, and it breaks nothing approved
earlier. Four non-blocking notes remain, N13 to N16. Two of them are test specifications the
consensus quest must carry: C2's mutant is equivalent (N13), and C11 needs a forced interleaving
(N14). The other two settle by unit tests or by the lead's wording (N15, N16). None is a defect
that cuts a node or aborts a call.

### Evidence I relied on

None. This is a design round with no jobs (`campaign status cert-ca-replace`: 0 of 4 criteria).
Between 8203997c6 and bc2f7d31d only the note and the journal changed. I read consensus at
bc89f1a, the pin at `CMakeLists.txt:753`. The copies under
`.scratch/xapiand/review-cert-ca-replace-design/consensus/` match `git show bc89f1a:` byte for
byte (cmp).

### What I checked myself

- **D7, the break-before-make walk (note D9 "The stall"; "Consensus quest" item 1, steps 1-5).**
  Each step matches the pinned code.
  1. `Lane::drain` sends Drain and ends only own calls not yet sent (`not_processed(~0)`,
     rpc.h:462-469). At the peer, `drained_by_peer` sets `peer_drained_` and ends its calls above
     the id (rpc.h:851-868), so `draining()` is true at both ends (rpc.h:472).
  2. A call placed while the lane drains goes to `pending` (host_transport.h:1477-1481). The old
     link keeps the slot: `pump` only feeds while the host lane's `link` is set and never dials
     (:1045-1047), and `find` and `wins` still count the open connection (links.h:165-168,
     :497-499).
  3. `drained()` needs this end's Drain and an empty call table, served calls included
     (rpc.h:470). `feed` then calls `connection.close()` (host_transport.h:1146-1148), and the
     peer answers close_notify with its own once its queue is out (connection.h:167-173, :348).
  4. `ended` clears the host lane, closes the now-empty rpc lane (:1207-1213, :1643-1649) and
     pumps a redial when calls are pending (:1214-1217). `open_rpc` hands the pending calls to the
     new lane (:1529-1533).
  5. `drain_by` is armed only at the end that sent Drain (`start_drain`, :1546). `expire_rpc`
     aborts the connection at that time (:1823-1824), and the peer then ends on the failed
     connection. A call queued past its own deadline ends `timed_out` (:1806-1818).

  The bound is right: `drain_by` (30 s) + `dial` (5 s, links.h:22) + `redial` (200 ms, :345), plus
  one handshake. The `redial` term is reached exactly when this end's dial reaches a peer that
  still counts its old link: `wins` refuses it, the dial is `lost`, and `dial_after` is set
  (:1065-1068). After a graceful close the peer has already ended, so no spacing is added. Xapiand's
  30 s has its reason (write deadlines grow by a second per MiB, note D9), and rotate-stall's mutant
  at 5 s makes it load-bearing.

  C2's checks (answered after the held call, the new link after the old one ended) test the
  ordering. Its mutant does not (N13). C11's checks (byte-equal snapshot, matched frame counts,
  `refused` 0, no term change) are values, and its `abort()` mutant loses the frames of the last
  `feed`. Its claim that "the old link's frames are never refused" is not exact at the end that sent
  Drain (N14). rotate-stall checks values and has a load-bearing mutant. Its pass condition overlaps
  the lead's trigger (N16).
- **D8, the start cells (note D8 "At start", decision D1 row 4, D10 row 2).**
  - I walked [B, A] with an A leaf through a restart at each step. At `trusting` and `resigning`
    the node links, since peers trust [B, A]. Its first directory replaces the unfired due time:
    armed at R, or apply + u × W with the same draw. If the start round fires first, it re-signs
    under A, which is harmless.
  - After `settled(B)` no peer accepts the A leaf (`Links::reload`, `reserve` → `current`,
    links.h:149-156, :519-528), so no directory arrives. Cell 2 fires at start + u × W₀. The round
    pins [B, A] (D6), and a member under B answers by key pin, since the join exchange authenticates
    neither end in TLS (admission_join.h:30-34). `save_joined` takes D7's row 2, the saved [B, A],
    so the leaf under B is in the bundle. The node reloads and links, and its first directory
    writes [B]. Row 4 and D10 row 2 hold, with no token.
  - A2 `down-during` keeps node 4 down through `resigning` and restarts it after settle. Its mutant
    (the membership-only start) leaves node 4 cut. Both match round 2's counterexample.
  - Keying the draw by signer pin is sound. It is known at start, and a later reuse of an old pin
    only reuses one node's uniform u.
  - A whole-cluster restart mid-`resigning` fires most rounds within W₀, before any directory. The
    join pool's refusals and the backoff bound that load, as the note states (slower, not wrong).
- **N11.** D7 row 2 adds the token's CA only when its pin is outside the saved bundle and the offer
  holds it: the result is [token's CA, saved first], at most two CAs, none repeated. The saved
  bundle is otherwise byte-equal. The record, the directory and `read_bundle` each refuse two CAs
  with one SPKI pin, `ca replace` refuses a key already in the bundle (D11), and D13's same-key
  reissue stays refused (N6). One decoder per format still holds, each with one more refusal and
  its unit test.
- **N12.** Both deadlines run on the driving leader's steady clock. They count from its own commit,
  or from its `full_at` after an election. A new leader therefore starts fresh, and each election
  lengthens a step by at most one 10 min term. Steps never end early, and a leader whose wall
  clock runs ahead cuts nobody. When a leader regains the lead without restarting, it counts from
  its own commit, which is real elapsed time and so still safe. The total is bounded only by the
  number of elections. A root that changes leader more than once every 10 min has a larger
  problem, and the operator can retire a down member, which removes it from `trusting`'s wait.
  This is acceptable as Q3 ruled. There is a fake-steady-clock unit test, and the election case is
  A3 `partition-K3` and `partition-K5`.
- **Earlier properties.**
  - K1 to K6 are unchanged.
  - One admission: rev 3 adds no signing or saving path. D7 row 2 still goes through `save_joined`,
    and the start round goes through the exchange's `admit`.
  - D1 to D6 stay closed. Decision D1's wait sets, D7's source order, the pair check and W's
    measurement are untouched.
  - The Renewal invariant now excludes start, which the cells answer. Every other event (trust,
    save, load, the first directory) is still covered.

### Status of re-check 2's findings

| ID | Status | Where |
|---|---|---|
| D7 | closed | note D9 "Break-before-make", "The stall"; consensus item 1 steps 1-5; C2, C11; A1 `rotate-stall`. Test notes N13, N14 |
| D8 | closed | note D8 "At start", cells 1-3; D1 behind-table row 4; D10 row 2; A2 `down-during` and its mutant; unit start cells |
| N11 | closed | D7 row 2; D5 `read_bundle`; the D2 and D3 decoders; unit tests |
| N12 | closed | decision D1 "Deadlines"; `ca_since` display only; fake-steady-clock unit test |

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N13 | no | gap | this branch | C2's mutant is equivalent: "the draining link stops counting in `find` at Drain". Every Bulk dial goes through `pump`, which only feeds while the host lane's `link` is set (host_transport.h:1045-1047, :1061). `lane.link` clears only in `ended` (:1207-1209). With `find` mutated, nobody dials, the held call is answered `ok`, and C2 passes, so its fails-without job would not fail. | host_transport.h:1042-1061, :1085-1087, :1207-1217 | The mutant also has to make the redial: at Drain, the rotation pumps a dial while the old link drains (`pump` ignores a draining `lane.link`, and `find` and `wins` skip it). `established` then resets the lane, and `open_rpc` closes the draining lane (:1184-1189, :1512-1514), so the held call ends `connection_aborted`. Carry it into the consensus quest's C2. | link rotation without aborts | round 2 (finding D7's fix) |
| N14 | no | gap | this branch | At the end that sent Drain, `find` stops counting the old link at `feed`'s `close()` (`draining()` is `closing_`, connection.h:94; links.h:165-168), not at `ended`. From step 3 on, `wins` there admits the peer's redial. The peer dials once its own connection ends, right after it sends close_notify (:1214-1217), while this end still reads the old stream up to that close_notify. If the new link is established first, frames the peer put before its close_notify are refused as stale (:1264-1266). Consensus item 1 claims the opposite ("never refused as stale, since the new link exists only after the old one ended"). The race is narrow (a TCP and TLS handshake against reading at most the credit window), so reading cannot settle it. | connection.h:94, :348; links.h:165-168, :497-499; host_transport.h:1146-1148, :1214-1217, :1264-1266 | Settle it by test as a criterion: C11's receiver-side run with a hook that holds the old connection's reads at the end that sent Drain until the redial's hellos complete. Checks: `refused` 0 and the frame counts match. If it fails, `wins` refuses a hello while the slot's old link has not ended, which keeps break-before-make, and that hooked run is the fails-without test. | link rotation without aborts | round 2 (finding D7's fix) |
| N15 | no | gap | this branch | Start cell 1's token clause ("the token's pin outside the bundle: at once") also fires for a node renewed and settled under B, holding [B], whose run command still carries a token from before the replacement (pin A). D7 row 2 itself calls that run command the common case. Every such restart, at every node after every replacement, runs one needless renewal at the leader (an O(N) `prepare_admit` scan, finding D6), or, per failure row "a token older than the node's CA", backs off at the cap with a warning while linked. The node is never cut. | note D8 cell 1; D10 "The token flow" (`... answer ca: backoff at the cap`); failure rows | Make cell 1's token clause due within [0, W₀) like cell 2, and let the first applied directory replace it. The token-flow node ([A], leaf A, token B) cannot link, so its round still fires, and the old-token node links and skips the round. Unit start cell: [B], leaf B, token pin A, then a settled directory: armed at R, no round, no warning. Alternatively keep it and state its cost. | Renewal answers every step | round 1 (N3's fix) |
| N16 | no | nit | this branch | A1 `rotate-stall` fails on any `timed_out` or refused call, and the lead's trigger opens make-before-break on the same observation. One result cannot both fail A1, so the quest does not land, and open a follow-up. Also, the p99 clause (above twice the outside p99) fires by construction once 1% of in-window calls queue behind a 64 MiB stream. | quest file Decisions (make-before-break trigger); note §Tests A1 `rotate-stall` | The lead's call. Either a `timed_out` or refused call fails A1, which makes make-before-break a prerequisite (say so), or rotate-stall drops it from its checks and leaves it to the trigger. Define the p99 sample (calls to the rotating pair only, or all pairs) so the trigger measures cost, not the queue. | link rotation without aborts | round 2 (finding D7's ruling) |

### Not run

No job and no executable model ran. N13 and N15 follow from the cited code. N14 is a timing race,
settled by the hooked C11 run named above, as an implementation criterion and not as another text
round. Still not checked: `NodePins::verifies` under the second CA of a same-subject pair
(consensus C9); the cap of the renewal backoff under a whole-cluster restart mid-`resigning`
(cert_renewal.cc:286-292); strata's own consensus pin.

## Re-check (F2: the cut cell, Xapiand:c058c0b9a)

Commit: c058c0b9a
Verdict: CHANGES

Scope: the design-only change F2 (docs/mechanisms/ca-replace.md "The cut cell", the journal's F2
entry and ruling, msg-3). Nothing is built, so no job covers it. I read the table against
cert_renewal.{h,cc}, membership_node.cc (judge, answered, missed, nobody, cold, admit_here,
admission_step), membership_root.cc prepare_admit, node.cc's wiring, consensus core.h
(CheckQuorum), and r4/f2-paused-through-settle.log.

### Evidence I relied on

- r4/f2-paused-through-settle.log. It shows the cut (node1 resumes with [B, A], leaf A, `trusts`
  2, `signed` 1, unverified at its peers) and the stale leader's step-down: its table judges every
  peer down at 20:20:53.078, and its own standing goes `down` at :53.330. CheckQuorum explains the
  step-down (consensus core.h:1867-1868: a leader whose voters have not answered within an election
  timeout steps down). So the "cut node still leading" paragraph holds without a new rule.
- The round the cell fires is start cell 2's round: the same `renewal_request` pins of ca.pem, the
  same exchange, and the same `save_source`. The journal records that A2 `down-during` renews a
  [B, A]/leaf-A node under B at members holding [B]. The cut round inherits that path. No new
  signing or admission path is added.

### What I checked myself

1. **Trigger, false fires.**
   - One CA (steady): it never fires.
   - Steady with two CAs after a replacement ([B, A], leaf B): the leaf is under the first CA, so it
     does not fire.
   - The cell can fire outside the cut only in `trusting`, at every node with [B, A] and leaf A:
     after a whole-cluster partition, a root quorum loss, a root failover, or a load gap longer than
     S. The cost is bounded. Rounds fire at Unheard + u x W, and Heard drops the unstarted ones and
     the cut backoffs. While there is no leader, rounds are refused `unavailable` at members
     (cert-renewal.md row "no root leader"), so they cost little. Only rounds that issue between a
     new leader's election and each node's Heard (about one keepalive) re-sign under A. That is one
     extra signature, at most members / W ≤ 1/c. Harmless, as for start cell 2.
   - A joining or just-started node: `start()` sets `answered_at_` (membership_node.cc:413), and
     start cell 2's due round makes the cell's precondition ("armed at R, no round due") false. A
     first applied `trusting` directory re-arms it at R. Token joins are refused mid-replacement
     (D12).
2. **Trigger, misses.** The edge fires only at the standing transition, so it misses one ordering:
   the precondition becomes true while the node is already `down`. See D9.
3. **Loop and storm.**
   - No loop. Episodes alternate only through Heard, and a cut node hears no root leader: every
     Control link to it fails verification. A stale cut leader steps down by CheckQuorum.
   - A renewal under A from a stale leader leaves the node `armed` at R. The next episode starts at
     the stale leader's step-down, and its round goes to members under B.
   - A leader still holding [B, A] after settle answers the cut node. That answer brings the
     settled directory (`fetch`, membership_node.cc:648), and the invariant then makes a round due
     at once.
   - Storm: first rounds are spread at members / W, which is the renewal window, the limiter. Their
     retries are not spread by W. After a long partition of many cut nodes, the backoff cap
     (min(5 min, L/24), no jitter) bounds the rate, and join-pool refusals push them back. This is
     the existing failure row "renewals past the leader's rate", the same as `resigning`'s-deadline
     down nodes before F2 (N22).
4. **Races.**
   - Resume mid-settle: the due round fires on the wall clock, and a written [B] pins B.
   - Heard while `due` or `saving`: the round runs to its end.
   - A directory that applies while a cut round is pending (fetched from a member, :648): the
     current code (`evaluate`, cert_renewal.cc:205-221) replaces the pending round by the
     invariant's answer, which is the right outcome but has no row (N18).
   - Duplicate-boot clock: `answered` sets `answered_at_` before `admission_step` (:634, :641), and
     a resumed node keeps its boot. `admit_here`'s `mine` holds (:197-199), so no `duplicate` is
     answered, and a refresh is admitted normally.
   - A replacement starting again (G+1) while a node is cut: `trusting` waits for every member, a
     down one included, for up to 10 min. The cut round, or its backoff (cap ≤ 5 min), renews under
     B while `trusting(G+1)` still signs with B, and the peers hold [C, B]. That path ends well, but
     it has no row (N19). From `resigning(G+1)` on, the node pins neither C nor a member leaf under
     C, so it is the token flow, as D1's behind rows already say.
5. **Security.** The cell changes when a round fires, not what the leader admits.
   - `prepare_admit` refuses a retired identity before the token check (membership_root.cc:211-221).
     An unknown key gets `token`. A routine renewal at R and start cell 2 already offer the same
     exchange to the same key.
   - A removed member is refused `retired`, and its Renewal stops (cert_renewal.cc:368-370).
   - A node that pins only A (behind at `trusting`'s deadline) fails the cell's two-CA condition,
     and its exchange answers `ca`. It stays on the token flow.
   - No node gains a B leaf it could not get by restarting before F2.
6. **A test per row.** Most rows hold.
   - The `trusting` (`cut-kept`), `signed` and two-CAs-steady (`cut-no-leaf-check`) rows are held.
   - The cut rows (`partition-through-settle`, `cut-ignored`) are held.
   - The unit failure, Heard and Heard-while-due cases are held.
   - Weak: the `settle` row's named tests (`crash-save`, `late-save`) do not exercise Unheard (N20).
   - Weak: `quorum-loss-trusting`'s "at most one renewal under A per node" also passes when Heard
     keeps the cut backoffs, since the retry then renews under `resigning`'s B. The unit `cut`
     "failure, then Heard: R" holds that rule (N21).

### Findings

| ID | Blocking | Kind | Introduced | Where | How checked | Finding | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| D9 | yes | gap | this branch | ca-replace.md "The cut cell", **Unheard** and **One per episode**; membership_node.cc:634, :648, :714-724, :531-541 | read: walked the sequence through the cited code | The cell fires only on the standing's transition to `down`, with its other conditions read at that instant. A node already `down` when they become true never fires. Path: the node cannot reach the root leader but can reach members. `missed` moves to the next member (:714-724) or `nobody` (:531-541), whose answer starts `fetch` (:648) without setting `answered_at_` (:634 sets it only for `answer.leader == from`). The node applies `trusting` and loads [B, A] while `down`, then is stopped or fully partitioned before `resigning` reaches it. It resumes cut after settle, standing still `down`: no transition, so no round, and it stays cut until R. The same miss happens when Unheard arrives while a start-cell-2 round is pending, and the first `trusting` directory then re-arms the node at R while it is still `down`. The table's `cut` state holds both nodes, but its events assume Unheard came last. | The cell fires once per `down` episode, at the first moment its whole condition holds: two CAs loaded, leaf not under the first, armed at R, standing `down`. Evaluate it at Unheard and at each `loaded`/save while `down`. Heard still ends the episode, so one-per-episode keeps the no-loop property. Add the row and a unit `cut` case: Unheard at settled(A) with one CA, then `trusting` [B, A] loads while `down`, so the cut round is due within u x W of the load. Also the pending-start-round variant. Mutant `cut-edge-only` (fires only at the transition) fails it. | the Renewal's input is stale while the node is cut | "" |
| N17 | no | nit | this branch | **Heard**, row "cut, the cut round fails" | read | "A backoff whose round started as a cut round" can be read as covering only the first failure's backoff. The second retry is a backoff round. | State that the cut mark lasts for the episode, until Heard or an issued round. The unit case fails twice, then Heard: R. | the Renewal's input is stale while the node is cut | "" |
| N18 | no | gap | this branch | the table; cert_renewal.cc:205-221 | read | A directory that applies while a cut round is pending has no row. Today's `evaluate` replaces the round with the invariant's answer: due at once at settled with leaf A, R at a real `trusting`. That answer is correct. The implementation must keep it, and it must not let the cut mark block `evaluate`. | Add the row: "the applied directory's invariant replaces a pending cut round, as it replaces a start round". Add the unit: Unheard, then settled [B] applies, so the round is due at once. | the Renewal's input is stale while the node is cut | "" |
| N19 | no | gap | this branch | the table, races | read: D1's wait sets, the backoff cap at cert_renewal.cc:480-492 | "A CA replacement starting again" (one of msg-3's races) has no row. The outcome is benign: `trusting(G+1)` waits on the down member, the cut round or its capped backoff renews under B within that wait, and from `resigning(G+1)` on it is the token flow. | Add the row with that reasoning. A test is optional (no new mechanism). | Renewal answers every step | "" |
| N20 | no | nit | this branch | row "settle" | read | `crash-save` and `late-save` test the writer's ordering, not "Unheard does nothing at settle". | Name the unit `cut` case instead: Unheard with a round due at once leaves `until()` unchanged. | the Renewal's input is stale while the node is cut | "" |
| N21 | no | nit | this branch | row "trusting, every node" | read | The process check "at most one renewal under A per node" passes even when Heard keeps the cut backoffs. Only the unit case holds that rule. | Keep the unit as the row's holder. In the process case, count the renewals under A against the rounds in flight at the heal, as a reported number, not as a gate. | the Renewal's input is stale while the node is cut | "" |
| N22 | no | nit | main | **Unheard**'s rate sentence | read | "Spreads its rounds at members / W" holds for first rounds only. Retries after a long outage of many cut nodes run at the backoff cap, with no jitter, and can exceed the leader's rate briefly. Join-pool refusals bound this, the same as before F2. | Say so, and cite failure row "renewals past the leader's rate". | Renewal answers every step | "" |

### Not run

No job. The cell is unbuilt, and D9 is a sequence through the cited code. Its fix is the unit case
and mutant named above, and it needs no further text round. I did not check the following:

- The join port's acceptance of a leaf-A client at a member holding [B]. I rely on A2
  `down-during` as the journal records it, at no job of this commit.
- The node's `on_admission` stop of the Renewal on `duplicate` (server.cc:285).
- `partition-through-settle`'s timing at a CheckQuorum longer than the test's.

## Design check: narrowing trust write (Commit 6620153dc)

Commit: 6620153dc
Verdict: CHANGES

Scope: the table in docs/mechanisms/ca-replace.md "The narrowing trust write (F4)" (:68-89), the
journal's F4 entry and the lead's ruling (a), checked against consensus 2aa14c6 `Links::reload`
(links.h:155-163: it aborts every established or offered link whose peer's chain no longer
verifies), node.cc's wiring (:243-259), and CaDriver's table (ca-replace.md:186-190). Nothing is
built, so no job covers it. The runtime row is sound. The narrow lands after every draining link:
the rotation starts before the rotating node reports `signed` = G, settle commits after that
report, and the node applies settle after the commit, so apply + `drain_by` > rotation +
`drain_by`. Both durations are local to one clock each, so no cross-node clock is compared.

The ruling's rule is right. The table breaks it in three places. Two of them are the
contributor's own rows, and each one drops A while a link can still be draining. The third is a
missing row. One rule closes all three: "a trust write that drops a CA of the loaded bundle is due
`drain_by` after the apply that asks for it, or at the pending due time if one is set; the bundle
written is the latest one held." That gives one mechanism with no start exception and no
supersede exception.

### Answers to the four questions

1. **Every state has a row?** No. Present: the runtime apply, the fire, a throw, the same settled
   directory again, Unheard/Heard/save/invariant, and stop. Missing: a node that misses settled,
   loads [B, A], and next hears `trusting` G+1 [C, B] (D12 below). A node that rejoins after
   settle with [A] or [B, A] and leaf A is also missing. That row is benign: peers abort its A
   leaf anyway, and its invariant renews it at once. It still needs the row (N23). Restart with no
   directory heard is also missing (D13).
2. **The contributor's two rows:** both unsound (D10, D11).
3. **A trusted past `drain_by` after settled?** Yes, after a restart: until the first directory,
   and without bound in the cut cell (D13). **A dropped before a draining link ends?** Yes, on the
   start row (D10) and the supersede row (D11), and on the missing missed-settled row (D12).
4. **The fails-without test** is named: rotate-stall's stream lands with `unverified` 0 at every
   node at every generation, and its mutant is "narrow at once". Today's code is that mutant, and
   it fails rotate-stall (the journal's pin round, job 261224-090753-089e16). rotate-stall cannot
   catch D10 or D11. It restarts no node, and it starts generation 2 only after generation 1's
   stream has landed and its draining link has ended (test_ca_replace.py:1246-1286). The unit
   `trust` rows as written hold the unsound behavior. Each fix below names its own unit row and
   mutant.

### Findings

| ID | Blocking | Kind | Introduced | Where | How checked | Finding | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| D10 | yes | bug | this branch | ca-replace.md:79; node.cc:243-247, :251-259 | read: a sequence through the wiring | "No link predates the start" is true, but it does not imply that no link is draining. The host opens at admission (node.cc:246), before the first directory applies (:259). Sequence: node Y restarts mid-`resigning`, is admitted, and dials node X. X, the held node, then saves and rotates, and its link to Y drains under X's old A leaf. Settle commits. Y's first directory is settled [B], so Y writes [B] at once and aborts X's draining link: F4 again, at Y. | Drop the start exception. The narrow is due at apply + `drain_by` for every apply. This costs at most 30 s more trust in A after a restart, the same 30 s the ruling accepts at runtime. Unit `trust`: start, host open, then settled [B] applies, so the narrow is due at apply + `drain_by`. Mutant "narrow at once on a start" fails it. | a trust write drops a CA under a draining link | "" |
| D11 | yes | bug | this branch | ca-replace.md:82; ca-replace.md:186 (`ca replace` is accepted at settled, with no wait) | read | Writing [C, B] at once drops A at once. So a `ca replace` issued within `drain_by` of settle (a script, or the CLI run twice) aborts the previous rotation's draining links, the same abort as F4. The record cannot hold three CAs (`bundle_pins` refuses past two), so the new bundle cannot keep A either. | The replacing bundle is held and written at the pending due time (apply_settled + `drain_by`). It goes straight from [B, A] to [C, B], skipping [B]. `trusts` stays G until then. CaDriver's `trusting` step waits at most 30 s more, well inside its 10 min deadline, and no node signs with C before every node reports `trusts` = G+1. Unit `trust`: a narrow is pending, then `trusting` [C, B] applies, so [C, B] is written at the original due time and `trusts` is G until then. Mutant "supersede at once" fails it. Optional process case: `ca replace` right after settle while the stream still drains. | a trust write drops a CA under a draining link | "" |
| D12 | yes | gap | this branch | the table (no row) | read | A node that misses settled has [B, A] loaded and no narrow pending. It can be the held node itself: it saves, rotates, is cut before settle reaches it, and then hears `trusting` G+1 [C, B]. That write drops A while the node's own links drain under its A leaf. The table gives no due time for this case. | The one rule above covers it: due at apply(G+1) + `drain_by`. Add the row. Its unit is the D11 unit with no settled directory applied first. | a trust write drops a CA under a draining link | "" |
| D13 | yes | gap | this branch | ca-replace.md:85 | read | The stop row says nothing persists. So a node that crashes inside the 30 s rereads [B, A] and trusts A until its first directory. In the cut cell (F2) that can last without bound, which is past `drain_by` after the settle it applied. The table does not state this. Question 3 asks for that bound. | Owner's/lead's choice. (a) Recommended: state the row: "restart before the narrow: trusts [B, A] until the first directory, then `drain_by`; in the cut cell, until it hears one". This fits the trusted-cluster model, since A's key is erased at `resigning`. (b) Persist the due time beside `ca.pem`: one more file and a start cell. (a) needs no test beyond D10's unit. | the trust write's timer is lost on restart | "" |
| N23 | no | gap | this branch | the table | read | A node that rejoins after settle with leaf A and [A] or [B, A] has no row. Under the one rule its narrow is due at apply + `drain_by`. That is harmless: peers that hold [B] refuse its A leaf, and its invariant renews it at once. | Add the row with that reasoning. | Renewal answers every step | "" |
| N24 | no | nit | this branch | ca-replace.md:72-73 | read | "By then every draining link has ended or was aborted at `drain_by`": the margin over the drain bound is only the settle latency (0.36-0.72 s in the journal). That holds while consensus aborts the drain at exactly `drain_by`. | Name the consensus line that enforces `drain_by`, so a later pin that loosens it is caught. | a trust write drops a CA under a draining link | "" |
| N25 | no | nit | this branch | journal Next 1 | read: test_ca_replace.py:1246-1300 | rotate-stall does not read `unverified` yet. The check named as its fails-without condition has still to be written. | Read `unverified` at every node before and after each generation's settle, and gate on 0. | a trust write drops a CA under a draining link | "" |

### Not run

No job: the table is unbuilt, and each finding is a sequence through the cited lines. I did not
check that consensus 2aa14c6 aborts a draining link at `drain_by` and not later (N24). I did not
check that admission and the first directory are never delivered together; if they were, D10
would narrow only, not close. The replacing write's effect on CaDriver's `trusting` deadline
accounting was checked only by reading ca-replace.md:186-190.

## Re-check (the merged-head decider, Xapiand:c3587e0c9)

Commit: c3587e0c9dc1
Verdict: CHANGES
Date: 2026-12-25

Scope: the lead's converge ruling of 2026-12-25 (architecture review Xapiand:df3abb825), which
said rotate-stall and the no-rotation control at the merged head decide F4. The code reviewed is
d5dc0c700's: c3587e0c9 and be60710a7 only touch the journal. Read: the quest file, the design note
and the mechanism note at the head, every earlier round, both architecture reviews, the journal,
the two decider jobs' logs, consensus 2aa14c6's `host_transport.h` (the pinned source in the
quest's slot), and the Xapiand callers on the rpc lane.

### Evidence I relied on

- 261225-100508-03b6db (stall-control, d5dc0c700): passed. Two 64 MiB streams land and read back
  with no rotation, and the load sees no refusal. With the A9 re-cache in the test, master's stall
  and master's record 503 do not show without a rotation.
- 261225-100509-606c5e (rotate-stall, d5dc0c700, run 1): failed 3 checks. Generation 2's stream
  answered 503 "The root's record of 'stall' is not available" after 12.56 s, and the blob read
  back 404. Two load writes at node3 answered 503 `not_leader: 2`. In-window p99 was 7.04 s
  (generation 2) and 7.31 s (generation 3). `rotate_aborted` and `unverified` were 0 everywhere.

### What I checked myself

One rerun at d5dc0c700 with every node log kept: job 261225-104247-87c8cf, from
`.scratch/xapiand/review-cert-ca-replace-design/rotate-stall-logs.sh` (`CLUSTER_PROCESS_KEEP=1`,
`CA_STALL_REPORT`). Its outputs are under the job's `out/`: node1-4.log, stall-report.json with
each in-window call, and the host load before and after. The host load was 4.1 on 16 CPUs at the
start, against about 9 for run 1. The run failed 1 check:

- Both streams landed (204) and read back by value. Every settle had `unverified` 0, every node
  loaded one CA after settle, `rotate_aborted` was 0, and both windows stayed within the bound.
- Three load writes at node3 were refused: doc135 503 `not_leader: 2` (generation 2), doc479 503
  `not_leader: 2` and doc483 503 `expired` (generation 3).
- In-window p99 was 4.01 s (generation 2) and 8.01 s (generation 3). Out-of-window p99 was 0.26 s
  and 0.31 s. Every in-window call over 1 s was at node3, and node3 is the end that reaches
  node2's `/ca/` shard (`ca/.__3`) across the draining link:
  - Generation 2: counts of 2.00 s, 2.06 s and 2.00 s, and a write of 4.01 s (the 503).
  - Generation 3: writes of 4.00 s (503) and 8.01 s (503 `expired`).
- Generation 3, clean liveness evidence. node2 led the root (node2.log 10:56:55.16, "it leads the
  root") and rotated at 10:56:59.00 with the stream to node3 started on that link. node2 then
  judged node 3 `up -> suspect` at 10:56:59.75 and `-> down` at 10:57:00.26, and `down -> up` at
  10:57:11.83, just after the stream ended. node3's own standing went down from 10:57:00.07 to
  10:57:11.89.
- Generation 2: node1 led the root (node1.log 10:55:52.55), off the draining node2-node3 link.
  No node was judged down, and the stream's record read did not fail.

### Answers to the four risks

1. **Neither F4's class nor A9.** F4's class is "a call that cannot end, held on a draining link",
   that is, the fate of the started call. Here the started call ends: the stream landed across both
   rotations in the rerun, and across the sender's rotation in run 1, with `rotate_aborted` 0. What
   fails is every call queued behind it. The design names this as break-before-make's priced cost:
   design ca-replace.md:366-370 says "a queued call whose own deadline comes first ends `timed_out`
   unsent", and failure row :532. Its gap is which calls those are.
   - The cluster's own traffic rides the drained rpc lane with deadlines far shorter than a stream:
     the keepalive at 500 ms (`membership_node.cc:612`), a root ask at 2 s (`shard_map.cc:286`,
     `:434`), and a forward's share at half the write deadline (`write_route.cc:247-258`, `:298`).
     Raft is not on that lane: it goes on Control, which a rotation closes and redials at once
     (consensus `host_transport.h:1276-1290`, `:1973-1981`).
   - A9 is ruled out. The control passed at the same head with the same re-cache. In run 1, nodes
     1 and 4 log no transitions in generation 2, while node2 judged itself down from 10:34:53.0 to
     10:35:03.97. So node3, the rotating end, led the root (inferred), and node2's post-body record
     ask queued on the same draining link as its own stream. It answered 503 at the stream's end.
     In the rerun the root leader was off that link, and the record read succeeded.
2. **A design gap, not load.** The rerun at load 4.1 shows the same shape as run 1 at load 9. Any
   started call on a link between a node and the root leader that outlives `interval x down_after`
   (1.5 s) makes the non-leader end go silent at the root for the rest of that call:
   - The leader's sweep judges it at `membership_liveness.cc:42-46` (in `sweep`, :78-89).
   - The node's own standing is judged at `membership_node.cc:508-525`.
   - The node is alive and serving throughout. Liveness then drives routing (`pickable`,
     `write_route.cc:213-217`), `resigning`'s up set, and the settle reload's "judged down" row
     (mechanisms ca-replace.md:271).

   The design says nothing about liveness during a rotation. Its only rows are a member down for
   other reasons. It needs to say that, under break-before-make, a rotation can make an up node
   look down. The fix is not "liveness excuses a draining link": that would be a second mechanism,
   and it hides a real death for up to `drain_by`. The fix is to stop queueing that traffic behind
   the drain (D14).
3. **The acceptance is right; rule it as follows.** A1's parenthetical is the gate ("writes and
   searches between nodes never refused during it"). The title's "cluster-wide outage" is the
   motivation, not a looser gate.

   A1 allows:
   - a call that waits on the drain and then answers 2xx, whatever its latency (N16's 1 s in-window
     p99 opens make-before-break but does not fail A1);
   - an internal `never_ran` resend that ends 2xx;
   - a transport `timed_out` only for a call whose own client deadline is shorter than the stall.
     No call in rotate-stall's load qualifies: its client timeout is 30 s.

   A1 forbids any client-visible non-2xx answer to a write or search during the replacement:
   - 503 with any text (`not_leader`, `expired`, the record's "not available", `unavailable`);
   - 504, `aborted` or a closed connection;
   - the stream failing.

   A `not_leader` 503 that the route makes from an expired forward share (`write_route.cc:313-316`,
   `:329-334`: the follower names the leader already tried) is a refusal, even with Retry-After 1.
   So the test's check (test_ca_replace.py:1404-1407) is right. All five refusals across the two
   runs fail A1.
4. **The ruling stands on F4 and fails on A1.** F4 is closed: across 4 generations in 2 runs,
   `unverified` was 0 across every settle and `rotate_aborted` was 0. So is the settle clause:
   every node loaded one CA after settle, and each window was inside its bound. The decider found
   something new, and N16 decides it, as the lead ruled on 2026-12-23:
   - In-window p99 was 7.04 s, 7.31 s, 4.01 s and 8.01 s, every one above 1 s, so the
     make-before-break follow-up opens.
   - Five calls were refused, so A1 fails until that follow-up lands.

   Amendment: open the D7 consensus follow-up now. It needs an rpc lane per link, with the redial
   taking the slot while old calls finish (design :372-381). Bump its pin here, and make A1
   `rotate-stall` wait for it. The bundle, the driver, the settle and the cut are ready for their
   evidence round. A1 `live` and `live-file`, A2, A3 and every mutant can run at the head now. None
   of them puts a long call on a rotating link (`live` had 0 of 720 refused).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D14 | yes | defect | this branch | Break-before-make cannot meet A1. A rotation's drain queues every call to that peer behind the slowest started call on the link (consensus 2aa14c6, `host_transport.h:1276-1290`), and the cluster's own traffic has the shortest deadlines: keepalive 500 ms (`membership_node.cc:612`), root ask 2 s (`shard_map.cc:286`), a forward's half share (`write_route.cc:247-258`). With a 12 s stream on the link, writes are refused (503 `not_leader: 2`, `expired`), the root's record read fails, and the non-leader end is judged down for the stream's rest. The design's stall section (design :352-370) and row :532 price latency only. | Jobs 261225-100509-606c5e and 261225-104247-87c8cf. Rerun node2.log 10:56:59.00 rotate, 10:56:59.75 node 3 suspect, 10:57:00.26 down, 10:57:11.83 up. 5 refused writes, all at node3 across the draining link. In-window p99 4.0-8.0 s at load 4.1. | Open D7's follow-up per N16: make-before-break in consensus (an rpc lane per link, design :372-381), then bump the pin. Test: rotate-stall unchanged, plus a check that no node is judged down in a window (node logs) and that the root leader stays put (D15). It must pass at the new pin. Fails-without: these two jobs at 2aa14c6. The design note and the mechanism note state that under the current pin a rotation with a started call longer than 1.5 s on a link to the root leader makes the other end look down. | break-before-make's queued calls (D7's trade) | "" (D7, round 2, priced latency only) |
| D15 | yes | gap | this branch | The root leader moved at the drain's end in both runs, unattributed. Run 1: node3 lost the lead at about 10:35:03.7 (node3 standing down 10:35:03.78) when the generation 2 stream ended, and node2 led at generation 3. Rerun: node1, which was off the draining link, stood down at 10:56:08.99, the stream's end (`up -> suspect -> down` in one tick, `membership_node.cc:519-525`), and node2 led at generation 3. Raft rides Control, which rotated 13 s earlier, so the drain should not touch it. | Rerun node1.log 10:56:08.99, node2.log 10:56:55.16. Run 1 node3/node2 tails. | Attribute it from the kept logs plus one diagnostic run (root group term and vote lines). If it is D14's class, D14's test closes it. If not, add a test: rotate-stall's check that the root leader is unchanged across each window. | root leadership across a rotation | "" |
| N26 | no | nit | this branch | The mechanism note's row (mechanisms ca-replace.md:273, "a rotation's Control close deposes groups, `not_leader` for about a second") does not match the runs. Every `not_leader` here is the route's own refusal after an expired forward share, not a deposition (no shard group changed leader in the rerun's windows). | Rerun node logs, `write_route.cc:313-334`. | Rewrite the row as D14's case. | | |
| N27 | no | nit | this branch | Timed's load is serial across nodes (test_ca_replace.py:1197-1212). One 4-8 s call stalls every node's next call, so a window holds 28-51 calls against 448-630 before, and the refused count is a lower bound. | stall-report.json in the rerun's job out | A thread per node. Report the in-window calls per node. | | |
| N28 | no | nit | this branch | docs/perf/ca-replace-rotation-stall.md's earlier rows (in-window p99 0.007-0.12 s) were measured while F4's causes cut or stalled the drain, so the stall was never really measured. The architecture review's "N16's trigger is unmet" rests on them. | perf note :27-34 | Replace them with the four merged-head rows above. | | |

### Not run

- No make-before-break build exists, so D14's fix is unproven.
- D15 is not attributed: no root group term or vote lines were captured.
- The mutant `settle-on-reports` against rotate-stall (architecture review section 3, item 3) was
  not run.
- I did not check whether the route's half share for a follower that can only redirect
  (`possible`, `write_route.cc:247-258`) is a master defect. It turns a slow leader into a 503
  with or without a CA (a hunt candidate).
- The session is a subagent of the lead, not a session titled `xapiand · reviewer cert-ca-replace
  design`.

## Re-check (the converge ruling of 2026-12-25 and the resend rule, Xapiand:0cb089d42)

Commit: 0cb089d42
Verdict: CHANGES
Date: 2026-12-25

### Evidence I relied on

- Consensus pinned at 9093b49 (Xapiand:8fe3d75e1): make-before-break Bulk rotation. Old links are
  aborted at `drain_by` (host_transport.h:1857 arms it, :2164-2177 aborts and counts
  `rotate_aborted`). Each pending or retired call still ends at its own deadline (:2160-2166).
- rotate-stall passed 2 of 2 in each of 261225-170035-15e08b (d40379329), 261225-165821-32450e and
  261225-163731-9769f7 (8fe3d75e1), and 1 of 1 in 261225-171545-9f47e3 (dc515c86b, the A1 job).
  Across the 8 reported rotations: in-window p99 0.036-0.244 s, 0 load calls refused, `rotate_aborted`
  0, `unverified` 0, `stream_resends` 0. stall-control passed in 501c4f and 32450e.
- The fails-without for D14 (break-before-make) is 261225-100509-606c5e and 261225-104247-87c8cf at
  consensus 2aa14c6, with in-window p99 4.0-8.0 s and 5 refused writes.
- The unit `driver` passed at the head (66105c). At mutant `settle-on-reports-at-head` it failed
  (de8106), and at `key-check-head` the unit `bundle` failed (75ef37). That is the settle clause's
  unit proof (cause 1). 15d350 (rotate-stall at the mutant) is still queued and is not needed for
  this lens.

### What I checked myself

Scripts are under `.scratch/xapiand/review-cert-ca-replace-design/`:

- `rotate-stall-logs.sh`, job 261225-172243-af12ee at 0cb089d42. It passed, and the node logs are in
  its out dir. The root leader was node1 through both generations, so it never moved. No node was
  judged down in either window: there was one 0.2 s `up -> suspect -> up` at node3 at 17:38:28.6,
  inside generation 2's window. The `down` lines at 17:39:46-47 are the cluster's stop. In-window
  p99 was 0.36 s and 0.20 s at load 4.9. The job's ctest.log (`--output-on-failure`, a pass) is
  286 bytes, with no generation line and no resend count.
- `slow-stream-abort.sh`, job 261225-172219-7a1a70 at 0cb089d42. It runs the same cases with the
  stream paced over 40 s (0.625 s/MiB), and rotate-stall's generation 2 only. The stream's own
  forward deadline is 8 s plus 1 s/MiB, so 72 s (`request_budget`, deadline.h:42;
  write_route.cc:540):
  - With no rotation (stall-control), both streams answered 204 (41.1 s and 40.1 s) and read back by
    value, with 0 of 888 load calls refused.
  - Across node3's rotation (the receiver), the stream answered 504 `shard rpc: aborted`. node3 had
    `rotate_aborted` 1 and the blob was 404. The load had 0 of 1612 refused, and in-window p99 was
    0.146 s.

  The job "failed" as designed: those are the 3 FAIL lines.

### Answers to the four risks

1. **F4 is closed, and nothing but `drain_by` itself stalls a call past `drain_by`.**
   - Cause 1 is closed by the settle clause, shown by `unverified` 0 across every settle in 9 runs,
     plus the unit `driver` and its mutant.
   - Cause 2 is closed by log-full-turn: stall-control passes, and the 2aa14c6-era 504s are gone.
   - Under make-before-break, calls placed during a rotation wait only for the replacement's hellos,
     bounded by their own deadlines (consensus rpc-lane.md "Rotation: make-before-break", the
     `pending` row).
   - The liveness class of my last round (D14, D15) does not reproduce at 9093b49 (af12ee): the root
     leader stayed put and no node was judged down.
   - The one remaining path is a started call still running `drain_by` (30 s) after the rotation.
     It is aborted there whatever its own deadline. That is risk 3.
2. **Yes, the resend rule can mask a rotation defect, and it is not visible where A1 is proven
   (D16).**
   - The 503 is the record read's answer for any root non-answer: `unknown` means "the root did not
     answer" (schemas_lru.h:59, schemas_lru.cc:396). A 503 from a rotation and one from A9 carry the
     same text.
   - The CA replacement writes no namespace key: the cluster record is not a `path_of` key (strata
     records.hh:134). So a rotation can cause the cache erase that A9 needs only through a whole-view
     drop (an install's decode, or the epoch floor). `xapiand_cluster_cache_drops_total` counts
     those drops (shard_map.cc:174), so the two cases can be told apart.
   - On a resend, the test takes the window, its load set and its bound from the second answer
     (test_ca_replace.py:1401, :1403, :1409). That stretches the window past the rotation by the
     Retry-After plus a second 12 s body, and dilutes the in-window p99 that N16 gates with calls
     placed after the rotation ended. The resent stream crossed no rotation, but it still passes the
     check "lands across the rotation" (:1372-1373). A resent generation therefore proves neither
     F4's claim nor N16's number.
   - The resend is counted and printed, but only under `-V` or `CA_STALL_REPORT`. The A1 job
     (9f47e3, `--output-on-failure`) records nothing on a pass.
3. **Leaving the behavior to the owner is right, but the boundary is misstated, and A1 has a gap
   until the owner rules (D17).**
   - The ruling's "a stream slower than 1 s/MiB" and the row at mechanisms ca-replace.md:281 ("none
     in normal load; the caller's deadline") both say the abort only takes calls that would miss
     their own deadline anyway. Probe 7a1a70 shows otherwise: a 64 MiB upload at 0.625 s/MiB lands
     without a rotation and is aborted across one.
   - The real set is every call with more than 30 s left at the rotation. For an S MiB stream that
     arrives in T s, the call is aborted when T is above 30 s and lands otherwise when T is below
     8 + S s. That covers every stream over 22 MiB slower than 30/S s/MiB, which is 0.47 s/MiB at
     64 MiB.
   - A1's text, "writes ... never refused during it", is broken by that run. Only an owner's
     recorded Decision can narrow it.
4. **The docs match the code with two exceptions.**
   - D17's row is wrong.
   - The consensus line citations at mechanisms ca-replace.md:81-83 are stale (N29).
   - The perf note's table matches the jobs' reports value for value (15e08b, 32450e, 606c5e), as do
     its load totals (5538, 5384, 3191, 3856) and its trigger text.
   - The Link rotation paragraph (:61-67) and the Control-close row (:282) match 9093b49 and the
     runs.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D14 | no | defect | this branch | Closed: make-before-break at 9093b49. | fails-without 606c5e, 87c8cf (2aa14c6); passes 15e08b, 32450e, 9769f7, 9f47e3, af12ee | none | break-before-make's queued calls | |
| D15 | no | gap | this branch | Closed. The root leader moves no more across a rotation, so it was D14's class. | af12ee node logs: node1 leads throughout, no `down` in either window | none | root leadership across a rotation | |
| D16 | yes | defect | this branch | rotate-stall's resend voids the generation it rescues and hides itself. (a) The window, its load set and its bound come from the resent answer (test_ca_replace.py:1401, :1403, :1409), which dilutes N16's in-window p99 with post-rotation calls. (b) A stream that crossed no rotation passes "lands across the rotation" (:1372). (c) The 503 is any root non-answer (schemas_lru.h:59), not A9's alone. (d) The A1 job's log shows no resend count. | test_ca_replace.py:1166-1183, :1368-1411; job 9f47e3's log and af12ee's ctest.log (286 bytes) | 1. Take the window, the in-window set and the bound from the first answer; report the resent stream's latency apart. 2. A resent generation does not count: run one more replacement with the same end rotating (fail if it resends too), or fail the case. The lead picks; the lead's rule allows the resend, not the counting. 3. Optionally allow the resend only when the sender's `xapiand_cluster_cache_drops_total` did not rise during the first send. 4. The A1 job keeps `CA_STALL_REPORT` in `$JOB_OUT`, and the journal's A1 row quotes `stream_resends` per generation. Test: the helper's fake-server check, committed: 503 then 204 gives a window ending at the first answer and a rerun generation. It fails at the current code. | a resend counted as the rotation's proof | round 9 (d40379329) |
| D17 | yes | gap | this branch | The `drain_by` abort takes calls inside their own deadline. A 64 MiB stream paced over 40 s (deadline 72 s) lands with no rotation and is aborted (504 `shard rpc: aborted`, `rotate_aborted` 1, blob 404) across the receiver's rotation. The ruling's "slower than 1 s/MiB" and row :281's "the caller's deadline" are wrong, and A1's "never refused" fails for such a write. | job 261225-172219-7a1a70 (`slow-stream-abort.sh`); cert_renewal.h:76 (30 s); consensus host_transport.h:2168-2177; deadline.h:42; write_route.cc:540 | Text, at once: row :281 and the perf note's last paragraph state the boundary (more than 30 s left at the rotation; a 64 MiB upload slower than 0.47 s/MiB) and cite 7a1a70. Behavior is the owner's call, never blocking. Options: (1) keep it and record an owner Decision narrowing A1 to it; (2) Xapiand's `drain_by` at least the longest started call's own deadline (consensus already ends each call at its deadline), with settle's 35 s bound growing to match; (3) bound a stream's body so 8 s + 1 s/MiB stays within 30 s. Until a Decision or a fix, A1 has this gap. | calls outliving `drain_by` | |
| N29 | no | nit | this branch | mechanisms ca-replace.md:81-83 cites host_transport.h:1671, :1908-1910 and :1949-1953. At 9093b49 those lines are a limits report and fetch retries. | `git show 9093b49:include/consensus/transport/host_transport.h` | :1857 (`start_drain` arms `drain_by`), :2126 (the sweep wakes), :2168-2177 (abort, `rotate_aborted`). | | |
| N30 | no | nit | this branch | docs/design/ca-replace.md:532 and :644 still state break-before-make as the decision. | design :532, :644 | One line each: superseded by consensus 9093b49 (N16's follow-up). | | |
| N27 | no | nit | this branch | Unchanged: Timed's load is serial across nodes, so in-window call counts vary (184-1309). | af12ee, 32450e reports | As before. | | |

### Not run

- No run of D16's case: none of the 9 runs at 9093b49 resent, so the dilution is shown from the
  code alone.
- I did not check whether a whole-view cache drop can happen during a rotation at 9093b49. The
  cache-drop counter was not read in any run.
- The rotating sender's side of D17 was not run (generation 3 at a 40 s pace). The abort is the
  same table's, at either end.
- Linux was not run, as in the perf note.
- The session is a subagent of the lead, not a session titled `xapiand · reviewer cert-ca-replace
  design`.

## Re-check (round 11, D236, Xapiand:10f7e8548)

Commit: 10f7e8548
Verdict: CHANGES
Date: 2026-12-27

### Evidence I relied on

- The branch's own changes are 2e06141c4 and 10f7e8548, diffed against the master merge
  fcd899e50. The settle clause in `CaClock::decide` (ca_replace.cc:48-75) is unchanged this round:
  the ca_replace.cc diff touches only `ca_wait` and `new_ca`.
- slow-stream passed in 261227-033433-c4b03f (with stall-control and retry-rule). It failed at
  mutant drain-by-long, which sets `drain_by` to 120 s (261227-033526-a222cf, commit 1edbc4fb9),
  with `node1 counts the stream's abort (0 -> 0)`, `unverified` 1 at node2 across settle, and the
  final `rotate_aborted` check failing.
- rotate-stall x2 is 261227-033614-8e0696. Its `$JOB_OUT/stall-report-{1,2}.json[.txt]` show
  retries 0, no voided generation, every stream 204, in-window p99 0.029-0.047 s and cache drops
  empty before and after each stream. retry-rule passed in c4b03f and failed at
  no-unit-retry-r11 (261227-033522-25a447).
- The four driver mutants failed on the rows they target:
  - trusting-up-only (34db1d) at test_ca_replace.cc:795-800.
  - settle-without-signed (12a673) at :821, :824 and :857-858.
  - deadline-from-start (0e6b60) at :821.
  - settle-on-reports-r11 (9b7b35) at :831, :834, :844 and :846.
- save-due-from-r (a3257c976, 261227-061555-4cc8e2) failed late-save: node3's leaf was still
  under A at settled(B), signed 1, and node1 had `unverified` 2.
- live-file passed in 9c74d3. That is the `--ca FILE` path end to end through `read_ca_file`.
- CI at the branch head 947cf8e0e, run 52089115010, is red. In job "Build + unit + smoke" (ID
  161063421221), ctest failed `cluster_ca_replace_process_slow-stream`, the only failure of
  334 tests. That is D18 below. The log is kept at
  `.scratch/xapiand/review-cert-ca-replace-design/ci-52089115010.log`.

### What I checked myself

No new probe jobs. I read the diffs, the round-11 job logs and the CI run's failed-job log. The
test file as reviewed is kept at
`.scratch/xapiand/review-cert-ca-replace-design/test_ca_replace.py.10f7e8548`.

### Answers to the five risks

1. **D17 under D236: the limit is tested and stated, but the case fails on CI (D18).**
   - slow-stream checks the four things D236 accepts, at test_ca_replace.py:1444-1471: the 504
     `aborted`, the blob's 404, `rotate_aborted` +1 at the receiver, and the client's one retry
     landing and reading back by value.
   - At drain-by-long the stream still answers 504 `aborted` at 40 s, but by a different path:
     settle's narrowing cuts the old link at 35 s, giving node2 `unverified` 1. The 504 check alone
     therefore does not tell the two apart. The `rotate_aborted` delta does, and it fails at the
     mutant, so the case catches it.
   - The limit is stated plainly in all three docs:
     - mechanisms ca-replace.md: the Link rotation paragraph (:67-69), the tests paragraph
       (:113-116) and failure row :292.
     - perf ca-replace-rotation-stall.md: "The limit: calls that outlive `drain_by` (D236)".
     - design ca-replace.md: row :531.
   - The case-level check is wrong when a generation is voided, which is D18. On Linux CI the
     client's retry in generation 2 answered the record-read 503. The generation was voided and
     generation 3 reran, and its own per-generation check passed (`node1 counts the stream's abort
     (1 -> 2)`). The final check then wants node1 = 1 (test_ca_replace.py:1549-1555) and got 2.
2. **D16 is closed at the head.**
   - The unit is the generation. A record-read 503 voids it and a fresh replacement runs with its
     own window, load set and bound (:1382-1471, one_retry :1182-1197).
   - The retry count is printed on every run and written to `CA_STALL_REPORT`.
   - retry-rule's rows "503 then 204" and "503 twice" fail at no-unit-retry.
   - 8e0696: 4 generations, 0 voided, 0 retries.
3. **The settle clause, its rows and its mutants are right.**
   - resigning waits for every up member's `signed` and `drained` (35 s) after the last first
     sighting (`progress_`), or `resigning` after `progress_`.
   - The rows cover each branch:
     - trusting waits for down members.
     - A stale report holds trusting.
     - Down members are skipped in resigning.
     - Progress moves the deadline once per node.
     - The bound counts from the last first sighting.
     - A new leader counts the bound from its own sighting.
     - A deadline shorter than the bound settles at the deadline.
   - Each mutant fails on its own rows (see Evidence).
   - The deadline-settle path ignores `drained`, which is safe only because `resigning` (10 min)
     is above `drained`. That holds by value, not by code (N32).
4. **`read_ca_file`'s handoff is safe.**
   - The bytes are owned by value (`std::optional<CaFile>`). They are moved through `ca_hold`'s
     retries on the control thread (`control->after`) and through `at_home` into
     `Node::ca_replace`, and the answer posts back via `control->post` (server.cc:431-447).
   - The unreadable case answers 400 before any hold or loop, with the same text as before.
   - A concurrent command reads its own file on the same socket thread, so the reads are serial.
     It is then refused at Node::ca_replace's step check (409 `in progress`) or at the root's
     `ca_begin`, as before this round. The move does not change that race.
   - `node` is captured raw as in every other route.
   - Non-blocking: the read is unbounded (ca_replace.cc:308-317, `text << in.rdbuf()`), so a FIFO or
     a huge path stalls the control socket, though not a loop (N33).
5. **The late-save reasoning is right.**
   - The deleted callback `evaluate` (cert_renewal.cc:509, mutant 81903350d) runs `invariant` and
     then `cut`.
   - `invariant` (:212-228) reads `applied_`, `leaf_`, `state_` and `times_`, never
     `loaded_bundle_`. `cut` (:232) returns unless `down_`, and late-save's victim is never down.
   - The handler's own `evaluate` at :524 runs after `leaf_` (:517) and `arm` (:519), in the same
     post. Deleting :509 is therefore equivalent for late-save.
   - save-due-from-r replaces :518's reset with `true_since_ = times_->renew` after `arm`, where
     `times_` is already the new leaf's (arm sets it, :336). So `at = min(R + due, R) = R`. Every
     later `invariant` keeps `true_since_`, which only a not-due result resets (:218), so no
     invariant run brings the round earlier. It is cut at the invariant's event, the right site, and
     4cc8e2 fails as it should.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D16 | no | defect | this branch | Closed. The generation is the measured unit, and a record-read 503 voids it and reruns a fresh replacement. Retries are printed on every run. | test_ca_replace.py:1382-1471, :1182-1197; 8e0696 (retries 0, 0 voided); retry-rule c4b03f and 25a447 at no-unit-retry-r11 | none | a resend counted as the rotation's proof | round 9 (d40379329) |
| D17 | no | gap | this branch | Closed by D236. A1 states the limit, slow-stream asserts it (504 `aborted`, blob 404, `rotate_aborted` +1 at the receiver, the retry lands and reads back) and fails at drain-by-long. The three docs state it plainly. | c4b03f; a222cf (1edbc4fb9); mechanisms ca-replace.md:67-69, :113-116, :292; perf note "The limit"; design :531 | none | calls outliving `drain_by` | |
| D18 | yes | defect | this branch | slow-stream's case-level check counts only one abort, so a voided generation fails the case. With `aborts` each generation aborts its stream once at the receiver, voided ones included. The final check wants exactly 1 at the receiver (test_ca_replace.py:1551). On CI, generation 2's client retry answered the record-read 503 (voided at :1464), generation 3 reran and passed its own check (`1 -> 2`), and the case failed `rotate_aborted 1 at node1 and 0 elsewhere ({'node1': 2, ...})`. CI is red at the head. | CI run 52089115010, job 161063421221 (`.scratch/xapiand/review-cert-ca-replace-design/ci-52089115010.log`, slow-stream at line 5844 on); test_ca_replace.py:1444-1471, :1549-1555 | Count the expected aborts per generation. Each generation that reached the abort check adds 1 at its rotating node, voided ones included, and the final check is `aborted == expected`. Alternatively, check "+1 at the rotating node, +0 elsewhere" per generation and drop the case total for `aborts`. Test: factor the expectation into a pure helper and add a retry-rule row "aborted generation voided at its retry, then a counted one", which wants 2 at the receiver. It fails at the current rule (want 1). | per-case totals across a voided generation (the void rule's accounting; D16's mechanism, a different invariant) | round 11 (10f7e8548) |
| N29 | no | nit | this branch | Closed. mechanisms ca-replace.md:84 cites host_transport.h:1857 and :2126. | mechanisms :84 | none | | |
| N30 | no | nit | this branch | Closed. design :532 and :644 are marked superseded by make-before-break at 9093b49. | design :532, :644 | none | | |
| N31 | no | nit | this branch | When the client's retry voids a slow-stream generation, the voided record's `drops` were measured before the retry (`drops_after` at :1431; record at :1468). On CI, node1's `lead` drop happened during the retry, and the voided record shows none. | ci-52089115010.log: generation 3's drops before = `{'node1': {'lead': 1}}`; test_ca_replace.py:1431, :1459-1468 | Measure the drops again after the retry, for the voided record. | | |
| N32 | no | nit | this branch | Settle's bound `CaDriver::Options::drained` is a literal 30 s + 5 s (ca_replace.h:307), not derived from `Renewal::Options::drain_by` (cert_renewal.h:76). Nothing enforces `resigning` ≥ `drained` either. a222cf shows the coupling: raising `drain_by` alone turns the drain abort into a settle cut (node2 `unverified` 1). | ca_replace.h:305-307; cert_renewal.h:76; a222cf log | One source: derive `drained` from `drain_by` plus the handshake deadline where Node builds both options (node.cc:340-350). | | |
| N33 | no | nit | this branch | `read_ca_file` reads the whole file with no bound on the control socket's thread. A FIFO or a huge path stalls the control socket, though no loop. The route's 400 `does not read` is checked only at unit level (test_ca_replace.cc:941). | ca_replace.cc:308-317; server.cc:431-435 | Optional: cap the read (a CA file is a few KiB) and refuse past it. The operator is trusted. | | |
| N34 | no | nit | this branch | stall-control (no rotation) failed in suite d6b746: both streams 503 `not_leader`, with `/stall/`'s leader off node1 before the first stream (`lead` 1 at node1 and node3). The control assumes the shard's leader stays put under suite load. | 261227-033619-d6b746 log, Test #310 | Re-find the shard's leader before each stream, or count it as the void rule does. The lead's waive covers this run. | | |
| N27 | no | nit | this branch | Unchanged: Timed's load is serial across nodes. | 8e0696 reports (704-743 in-window calls) | As before. | | |

### Not run

- No probe job ran. D18 is root-caused from the CI log and the code at :1549-1555: the generation's
  own check passed and the case total failed, so no rerun is needed to show it.
- CI's root-leader move in run 52089115010 is not attributed. Generation 2 was led by node1 and
  generation 3 by node2. node1 logged `this node (1) up -> suspect -> down -> up` at 11:41:48, 14 s
  after generation 2 settled (11:41:34.8) and during the client's retry. The 40-line log tails
  cannot attribute it. The load refused none of its 12576 calls through the case, so A1 held in
  that run. The next CI or slow-stream run shows whether it repeats near a settle.
- CI's other two red jobs were not examined:
  - "Unit tests under ASan + UBSan" hit the 2 h cap, as at 5c4b66424. Master's run 52097737254 had
    the same job still running past 2 h.
  - "Functional E2E (docs)" ended its Build step with exit 143 after 4 minutes. Master's E2E passed.
- Linux was not run locally. CI is the only Linux evidence, as above.
- The session is a subagent of the lead, not a session titled `xapiand · reviewer cert-ca-replace
  design`.

## Re-check (the void-and-rerun ruling, Xapiand:1a52ffe93)

Commit: 1a52ffe93
Verdict: APPROVE
Date: 2026-12-27

### Evidence I relied on

- Scope. `git diff 10f7e8548 1a52ffe93` is the ruling's commit 71ab66c3c plus a master merge.
  - 71ab66c3c touches only tests/cluster/test_ca_replace.py, tests/cluster/CMakeLists.txt and the
    three docs.
  - `git diff --stat 10f7e8548 1a52ffe93 -- src/cluster` is empty, so the product code is round 11's.
  - The merge is clean: `git merge-tree --write-tree 71ab66c3c 54a3e5269` gives tree 2949e2ae9,
    which is 1a52ffe93's own tree.
  - The evidence commit 662de5d77 and the head 61151bfb4 differ from 1a52ffe93 only in the journal.
- Round 12 jobs at 662de5d77 (code 1a52ffe93). All 13 have ended.
  - Passed: slow-stream 4a6518, rotate-stall x2 0207e5, stall-control a77bab, units fa1823, live and
    live-file 930033, A2 2356b6, A3 c2dcd7, 3452ee and 0ac9b6.
  - The suite 36eef5 passed 333 of 333 tests (334 less retry-rule), including rotate-stall (121.6 s),
    slow-stream (120.0 s) and stall-control (52.0 s).
- 0207e5's reports (`$JOB_OUT/stall-report-{1,2}.json`). In both runs generation 2 rotated node3 and
  streamed to leader node3, and generation 3 rotated node2 (the sender) into node3. Every stream got
  204, in-window p99 was 0.039-0.052 s, cache drops were empty, and outside p99 was 0.026 and 0.031 s.
- The three re-cut mutants are one-line commits whose parent is 1a52ffe93. Each fails on its own rows
  (risk 4).
- `ruff check` and `ruff format --check` are clean on test_ca_replace.py at the head.

### What I checked myself

No probe jobs. The checks were the diffs, the mutant and pass logs under
`~/.scratch/campaign/jobs/<id>/a1/`, master's `resent` (test_cluster_process.py:3114-3123) and the
CI run at the head. The E2E job log is kept at
`.scratch/xapiand/review-cert-ca-replace-design/ci-52113412843-e2e.log`.

### Answers to the four risks

1. **All 8 class sites are closed, and the case total holds.** `grep -n "one_retry\|record_retry\|voided"`
   on the file finds nothing. tests/cluster/CMakeLists.txt:154 no longer lists retry-rule, and
   nothing under docs/ names retry-rule or no-unit-retry. Each site at the head
   (test_ca_replace.py):
   1. **`rotate_aborted` against `want` (:1506-1511) is exact.**
      - rotate-stall runs `one(2)` then `one(3)` (:1494-1496), and slow-stream runs `one(2)` only.
      - Nothing calls `one` again, so `want` (1 at `rotated_ends[0]` for slow-stream, else 0) counts
        every abort the case can make.
      - The final check fails at drain-by-long (cdc274 log :1039) and at stall-drain-5s (727ebe
        :1063), and holds in 4a6518 and 0207e5.
   2. **No early return is left in `one` (:1355-1492).** Every generation runs the rest of its
      checks:
      - rotated (:1443-1447);
      - the blob read back by value;
      - settle, and one CA after it;
      - `unverified` 0 across settle;
      - the window bound.
   3. **`outside` (:1499)** now excludes every recorded stream span (`spans`, :1401) and is one set
      per case. The perf note says the rows at 10f7e8548 and earlier used each generation's own span.
      One remainder is a reported number with no gate (N35).
   4. **`load.failures` (:1501-1504)** holds, as before. No generation is voided.
   5. **TIMEOUT 400 (CMakeLists.txt:156)** has room: rotate-stall ran 120-122 s and slow-stream
      118-120 s locally, and no path adds a replacement.
   6. **The leader is found again.** `stall_leader` (:1254-1259) is called per generation (:1361,
      :1380) and per control stream (:1303). The sender is fixed and holds no copy (:1274). One gap
      in the receiver generation is non-blocking (N35).
   7. **stall-control (:1295-1330)** sends each stream once and checks it directly (:1315-1319).
   8. **`retry-rule`** is gone, with its CTest entry and its `cases` row.

   The only resend left is slow-stream's client retry, through `tcp.resent` (:1425-1435). The case
   does not measure it, and no case-wide oracle counts it:
   - It crosses no rotation, so it adds no `rotate_aborted`.
   - It is not a load call, so `load.failures` does not see it.
   - Its outcome is checked once, by value (:1436-1441, and the read-back).

   So no rerun path is left that adds a unit the oracle does not contain.
2. **No criterion's proof is weaker.**
   - Only the test's own retry machinery was deleted. retry-rule tested a helper that no longer
     exists, and its mutant 25a447 rightly leaves A1's row.
   - Sending each measured stream once makes rotate-stall and stall-control stricter: a 503 fails at
     :1436-1441 and :1315-1319.
   - Failing on a record-read 503 is the honest outcome. It is what docs/dev/flakes.md:262-276
     requires for a defect with its own quest: A9 is request-deadline's, narrowed to its own files
     (54a3e5269).
   - The check text carries `a9()`'s label (:1171-1177) with the Retry-After and both cache-drop
     samples (:1318, :1403).
   - The docs state it:
     - mechanisms ca-replace.md:103-110 ("sent once ... attributed and waived, never resent");
     - perf ca-replace-rotation-stall.md:6-8;
     - design ca-replace.md:562-563.
   - Non-blocking: the label names A9 outright, though rotate-stall is the one case where the
     rotation itself can cause a root non-answer (N36).
3. **slow-stream keeps D236's proof.** All four checks run, in order:
   - 504 `aborted` on the first answer (:1411-1416, `text` carries `a9()`);
   - the blob is 404 (:1417-1418);
   - `rotate_aborted` is +1 at the rotating receiver (:1419-1423), and the case total is exact (:1507);
   - the retry, through `resent`, answers 2xx (:1436-1442) and reads back by value.

   `resent` resends once after a 503 with Retry-After (test_cluster_process.py:3118-3123). `again`
   passes the Retry-After as `f"{r[3]:g}"`, and `put_streamed` gives None for a non-numeric value, so
   a bare 503 or a second 503 is the answer, and it fails :1436-1442. 4a6518 and the suite's slow-stream
   passed.

   At drain-by-long (cdc274) the first answer is still a 504 at 40 s, now from settle's cut. The
   delta rows tell it apart:
   - `node3 counts the stream's abort (0 -> 0)` (:1017);
   - `unverified` 1 at node2 across settle (:1034);
   - the case total `{'node3': 0, ...}` (:1039).

   The retry still landed (204), as it should.
4. **Each re-cut mutant fails on its own rows.**
   - drain-by-long-r12 (82d746027, cert_renewal.h:76 `drain_by` set to 120 s, job cdc274) prints
     3 FAIL lines: the abort count (:1017), `unverified` 1 at node2 across settle (:1034) and the
     final `rotate_aborted` (:1039).
   - stall-drain-5s-r12 (c64b79d5c, `drain_by` set to 5 s, job 727ebe) prints 5 FAIL lines. Both
     streams fail "lands ... sent once" with 504 `shard rpc: aborted` (:1015, :1043), both blobs
     read 404 (:1017, :1045), and `rotate_aborted` 0 fails with node1 1 and node2 1 (:1063).
   - settle-on-reports-r12 (99ad6e470, ca_replace.cc:69's clause removed, job 389e3e) prints
     7 FAIL lines. The target is `unverified` above 0 across settle: generation 2 has node2 1
     (:1031), generation 3 starts at node2 1 (:1034), and generation 3 has node2 1 and node3 1
     (:1059). Both streams are also aborted (:1016, :1044), since settle's narrowing cuts the
     draining link.

### Earlier findings, kept by ID

D16, D17, N29 and N30 stay closed as in round 11. D18 and N31 are closed this round. N32, N33 and
N27 are unchanged product or perf nits, which the ruling left alone. N34 is closed, with one
remainder (N35).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D18 | no | defect | this branch | Closed by deleting the rule. Each stall case runs only its named generations, so the case-wide `rotate_aborted` total is exact as written. No path reruns a generation or a measured stream. | test_ca_replace.py:1494-1496, :1506-1511; grep for `one_retry\|record_retry\|voided` finds nothing; 4a6518, 0207e5, suite 36eef5; fails at cdc274 (:1039) and 727ebe (:1063) | none | an oracle counts runs of a unit it does not contain | round 11 (10f7e8548) |
| N31 | no | nit | this branch | Closed. There are no voided records. Each stream's check and the per-generation record carry both drops samples, taken before and after the stream. | :1391, :1402-1403, :1484 | none | | |
| N32 | no | nit | this branch | Unchanged: `drained` is still a literal, not derived from `drain_by`. The ruling holds product code. | ca_replace.h:305-307; cert_renewal.h:76 | As in round 11. | | |
| N33 | no | nit | this branch | Unchanged: `read_ca_file`'s read is unbounded. | ca_replace.cc:308-317 | As in round 11 (optional). | | |
| N34 | no | nit | this branch | Closed. /stall/'s leader is found before each control stream and at each generation, and the control passed alone (a77bab) and in the suite (36eef5). | :1254-1259, :1303, :1361, :1380 | none | | |
| N35 | no | gap | this branch | rotate-stall's receiver generation picks `rotating` from the leader at its start (:1361) and finds `led` again before the stream (:1380), but never checks that they are the same node. If /stall/'s leader moves in between (N34's event, under suite load), the stream crosses no rotation, and "lands across {rotating}'s rotation" still passes. The same exposure existed before this round, through the leader fixed at setup. This round's evidence is not affected: 0207e5 shows node3 -> node3 in both runs. Also slow-stream's client retry (40 s) is not in `spans`, so its load calls count as "outside" (a printed number with no gate). | :1361, :1380, :1436-1441, :1401, :1499; 0207e5 reports | `check(led == rotating)` when `receiver`, plus an `led` read after the answer, so a move fails as a move. Add the retry's span to `spans`. | | |
| N36 | no | nit | this branch | `a9()` labels every record-read 503 "request-deadline's A9", though its docstring says "unless the rotation caused it". In rotate-stall the rotation can cause a root non-answer: the 12-27 architecture review attributes 606c5e's 503 to the rotation (D14). The perf note's table still marks 606c5e "503 (A9)". A waiver that reads only the label could waive a rotation-caused failure. | :1171-1177; docs/perf/ca-replace-rotation-stall.md, the 606c5e rows | Word it "a record-read 503 (A9 or the rotation: attribute before waiving)", and mark 606c5e's row "503 (the rotation's, D14)". | | |
| N27 | no | nit | this branch | Unchanged: Timed's load is serial across nodes. | 0207e5 reports | As before. | | |

### Not run

- CI at the head (run 52113412843, at 61151bfb4) was not terminal at 14:06Z.
  - ThreadSanitizer and AddressSanitizer + UBSan passed.
  - "Build + unit + smoke" was still in its Build step, so the Linux slow-stream, D18's original
    platform, has no result yet. "Unit tests under TSan" and "Unit tests under ASan + UBSan" were
    running.
  - "Functional E2E (docs)" failed in its Build step at 13:15:32Z, at [241/349] with no compile
    error: `The runner has received a shutdown signal` and exit 143. That is round 11's shape, and
    master's E2E passed in 52111441780 and 52097737254.

  The landing waits on CI. The lead attributes E2E's second runner shutdown on this branch.
- No Linux run of the stall cases locally. A record-read 503 on Linux now fails the case and is
  waived naming A9, by design.
- The session is a subagent of the lead, not a session titled `xapiand · reviewer cert-ca-replace
  design`.
