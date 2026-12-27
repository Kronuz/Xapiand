# CA replacement

How a node follows a replacement of the cluster CA: the design is `docs/design/ca-replace.md`
(decisions D1 to D13); this note is how the code does it: the bundle, the node's side, the root
leader's driver, the routes, and the failure rows.

## The bundle

The cluster record holds one CA when settled and two mid-replacement, newest first
(`ClusterRecord::cas`, `src/cluster/tokens.h`); its step is derived: two CAs with both keys is
`trusting` (signing with the older), two with the newer's key alone is `resigning`. The directory
answer carries the certificates, the generation G and the step (`DirectoryCa`,
`src/cluster/rpc_methods.h`); `ca.pem` holds the same bundle. Every decoder (`bundle_pins`,
`src/cluster/ca_replace.h`) refuses past two CAs and one CA twice.

With two CAs, a leaf fails every check against the CA that did not sign it before it passes its
own: `issuer_index` tries each CA, `save_joined` chains to each. Each such check, and every
bundle primitive that may refuse its input, runs under `OpensslErrors`, which pops what it pushed
onto the thread's OpenSSL error queue. These run on transport loops, and OpenSSL's `SSL_get_error`
reads any queued error as fatal: one left behind turns the loop's next would-block `SSL_read` into
a failed link, its peer reported gone, and every follower under that peer electing. Test:
`xapiand_cluster_test_ca_replace errors`.

## The node: Renewal owns ca.pem

`Renewal` (`src/cluster/cert_renewal.*`) is the one writer of the identity files at runtime, on the
node's writer thread, so a trust write and a renewal's save are ordered.

| Event | What it does |
|---|---|
| `start()` | reads the saved bundle (`Options::bundle`), the leaf and the token's pin (`Options::token_pin`); the start cells set the first due time |
| `trust(ca, members)`, a bundle other than ca.pem's | the writer runs `save_trust`: erases `ca.key` (a failed erase fails the write), publishes `ca.pem`, loads the identity; then a plain reload; once every loop applied it, `trusts` = G and the invariant runs |
| `trust`, the same bundle | `trusts` = G at once; the invariant runs |
| a trust write throws | a warning; retried 1 s doubling to 5 min while the held bundle differs from the file; `trusts` keeps the old value |
| a round's certificate saved | the bundle is D7's source (`save_source`); a reload, rotating (D9, `drain_by` 30 s) when the leaf's issuer changed; `signed` once applied; the invariant runs with the save as its event |
| every target answered `ca` | a warning naming the pins this node holds and its token's; at a root voter hearing no leader, the copy path (an expired member leaf answers `ca` too: a cold start after every leaf expired), else backoff at the cap |

**The invariant** (`invariant_due`): with a directory applied, the step `resigning` or settled and
the leaf not under the bundle's first CA, a round is due u x W after the event that made it true
(at once when settled); otherwise the Renewal is armed at R. The event is kept while the step and
generation stay, so later directories do not push the round back. W = max(10 s, members x c)
(`renewal_window`); c = 1.1 ms, twice the leader's cost of one renewal (`docs/perf/ca-replace-renewal-rate.md`).

**The draw** u in [0, 1) is made once per signer pin (the bundle's first CA), so a start and its
first directory share it.

**At start** (`start_due`), with no directory applied:

| Cell | Due |
|---|---|
| the leaf under no CA of the bundle | at once |
| the token's pin outside the bundle (N15), or two CAs and the leaf not under the first | u x W0 after the start (W0 = 10 s) |
| else | armed at R |

The first applied directory's invariant replaces a start due time that has not fired.

**The report** (`ca_report`): each keepalive carries `trusts`, the generation of the loaded
directory bundle (0 before one), and `signed`, G when the loaded leaf is under its first CA, G - 1
under its second, else 0. Both change only in the consensus reload's `applied`, once every loop
uses the context.

**Link rotation** (D9): a reload after a save whose issuer changed passes `Reload{rotate,
drain_by}` to `HostTransport::reload`, make-before-break (consensus 9093b49, its rpc-lane.md
"Rotation: make-before-break"): each Bulk link's call table drains (started calls finish on the old
link, aborted at `drain_by`) while its replacement dials under the new leaf at once, and calls placed
during the rotation wait only for the replacement's hellos; Control links close gracefully and
redial (its D5). A call already started with more than `drain_by` (30 s) left at the rotation is
aborted there and its client retries: `drain_by` is a fixed bound, not the longest deadline a call
can hold (D236; failure rows).
A trust write's reload does not rotate: adding a CA leaves every link verifying, and the settle
reload aborts only links whose peer never renewed.

## Settle waits for the old links (F4)

A trust write that drops a CA aborts every link whose peer's chain no longer verifies (consensus
`Links::reload`, links.h:155-163), and a rotation's old link drains under the peer's old leaf: a
`signed` = G report follows the rotation's start, not its end. So the guard is where the step is
decided, not at the node: CaDriver advances `resigning` to settled only once every up member
reports `signed` = G **and** the rotation bound has passed since the last progress (`CaClock::decide`).

- **The bound** is the life of a stale link: `drain_by` (30 s, `Renewal::Options::drain_by`) plus one
  handshake deadline (5 s, consensus `ConnectionOptions::handshake`, connection.h:58), so 35 s
  (`CaDriver::Options::drained`). Consensus aborts a drain at `drain_by`: `start_drain` arms
  `drain_by` on the retired table (host_transport.h:1857), the sweep wakes at it (:2126) and aborts the link,
  counted in `rotate_aborted` (:2168-2177). A handshake in flight at the rotation drains from its
  own start, hence the handshake term.
- **Why it holds**: a report follows its rotation's start on every loop, the leader first sees it
  later still (progress), and every node applies settle after the commit. So at every apply, by any
  path (a directory, a start's first directory, a round's save, a rewrite after a write), each
  renewed member's old links ended or were aborted at `drain_by`. A node narrows at apply.
- **On the leader's steady clock**: `progress_` and `signed_` are cleared at each election, so a new
  leader counts the bound from its own first sight of each report; an election only lengthens the
  step (N12). Nothing persists, no format changes.
- **The cost**: every `resigning` lasts 35 s longer, and A, its key erased at `resigning`, stays
  trusted that long. `cluster ca` prints `settles in N s` while only the bound holds it. Test builds
  shorten it with `XAPIAND_CLUSTER_CA_DRAINED_MS`; `rotate-stall` and `live` keep 35 s.

Tests: unit `driver` (fake steady clock: every up member signed at t gives no advance at t + bound
- 1 ms and settle at t + bound; a member first seen later moves it; a new leader's `observe` counts
it from its own sight; the deadline row unchanged), mutant `settle-on-reports` (the clause removed).
Process `rotate-stall`, with no settle hold: the stream lands across either end's rotation,
`unverified` 0 at every node before each replacement and after its settle, `rotate_aborted` 0.
`stall-control` runs the same streams with no replacement. Each case runs only the generations its
parameters name (rotate-stall 2, slow-stream 1), and every measured stream is sent once: any non-2xx
fails the case at once (N16), `rotate_aborted`, `not_connected` and any refusal included. A 503
carrying Retry-After from the record read (`record_schema`, schemas_lru.cc, which answers any root
non-answer) fails it too, named in the check as request-deadline's A9 with its Retry-After and
every node's `xapiand_cluster_cache_drops_total` before and after the stream (a rise is a view
drop, not A9's lost record); until A9 lands, such a run is attributed and waived, never resent
(docs/dev/flakes.md, the `resent` rule). Each stream finds `/stall/`'s leader anew.
Process `slow-stream` is D236's limit: rotate-stall's receiver generation with the stream paced over
40 s, so more than `drain_by` is left at the rotation; the stream answers 504 `aborted`, leaves no
blob and counts `rotate_aborted` 1 at the receiver (0 elsewhere), and the client's retry of the
same stream, unmeasured and through master's `resent` (a second 503 fails), lands and reads back by
value.

## The cut cell: a node that hears no root leader (F2)

A node stopped or partitioned through `resigning` and settle resumes holding [B, A] with leaf A and
its last applied directory still `trusting`; its peers hold [B] and refuse its links, so no
directory reaches it, the invariant reads `trusting` (armed at R), and the start cells run only at a
start. The cut cell is the Renewal's one event for this: the node's own standing, which Membership
already judges (`judge`, `on_standing`).

- **S** = `Timing::down_after` x `Timing::interval` (3 x 500 ms = 1.5 s at the defaults): no root
  leader answered this node for S turns its standing `down`. It is the threshold the root
  leader's table judges a member down by, and no new clock: `answered_at_` is the leader's last
  answer.
- **The condition**: the standing `down`, the Renewal armed at R (state `armed`, no round due),
  two CAs loaded and the loaded leaf not under the first. The cell fires once per `down` episode,
  at the first moment the whole condition holds: it is checked at Unheard (the standing turns
  `down`), and at each load (a trust write's, a save's) and each invariant run while `down`. A node
  already `down` when the rest becomes true (it applied `trusting` from a member, whose answers do
  not set `answered_at_`; or a start round pending at Unheard that the first `trusting` directory
  re-armed at R) fires then.
- **Firing**: a round due u x W after that moment, marked as a cut round. W is `renewal_window`
  over the last applied directory's member count (W0 when none), u the signer pin's draw: a whole
  cluster that hears no leader spreads its first rounds at members / W, at most the leader's rate
  (1 / c). Retries after a long outage run at the backoff cap with no jitter and can pass that
  rate briefly; join-pool refusals push them back, as in the failure row "renewals past the
  leader's rate" (cert-renewal.md).
- **The cut mark** lasts the episode: through every backoff retry of the cut round, until Heard or
  an issued round. An applied directory's invariant replaces a pending cut round as it replaces a
  start round (due at once at settled with leaf A, R at `trusting`); the mark never blocks it.
- **Heard** (standing turns `up`) ends the episode: a pending cut round is dropped and a cut
  backoff ends; either re-arms at what the invariant says over the applied directory, else at R. A
  round in flight (`due`, `saving`) runs to its end; if it then fails, it re-arms the same way
  instead of backing off.
- **The round** pins every CA of the bundle (`renewal_request`); the join exchange authenticates
  the node by its key's pin, not its leaf's CA (`docs/mechanisms/cert-renewal.md`), so a member
  under B answers and the root leader signs with its step's signer. Its save takes D7's source
  (the stale applied directory's [B, A]) and rotates (issuer A to B); its peers then verify it, it
  hears the leader, and the settled directory's trust write leaves [B].

Node states, newest CA B, old A; "dir" is the last applied directory's step:

| State | ca.pem, leaf, dir | Renewal |
|---|---|---|
| steady | [A], A, settled (or [B], B after a replacement) | armed at R |
| trusting | [B, A], A, trusting | armed at R |
| resigning | [B, A], A, resigning | due u x W after the directory (the invariant) |
| signed | [B, A], B, resigning | armed at R |
| settle | [B, A] loaded, dir settled [B] | trust write of [B] in flight; due at once if the leaf is A |
| two CAs, steady | [B, A], B, settled not yet written or not heard (a failing write, a node cut after it signed) | armed at R |
| cut | [B, A], A, trusting (stale) or none; no leader heard | due u x W after Unheard (the cut cell) |

A trusting node and a cut one hold the same files and the same directory: the cell cannot tell
them apart, so both fire on Unheard, and the trusting rows bound what that costs.

What each event does there, what it may race, and the test that holds the row (unit cases in
`tests/cluster/test_ca_replace.cc` case `cut`, frozen clock as `renewal`; process cases in
`test_ca_replace.py`):

| State | Event | Fires | May race | Test |
|---|---|---|---|---|
| steady, one CA | Unheard | nothing (one CA) | a root failover: nothing to drop on Heard | unit `cut`: one CA, Unheard, until() = R |
| trusting | Unheard | cut round due u x W | a root failover shorter than S + u x W: Heard drops it; longer: one renewal under A (the leader signs with A while trusting), issuer unchanged, no rotation | unit `cut`: due in [S, S + W); Heard before it: R. Mutant `cut-kept` (Heard keeps the due) |
| trusting, every node | Unheard (root quorum lost, or a whole-cluster partition) | every node's cut round, spread over W | rounds find no leader and back off; at the leader's return Heard drops every unstarted round and every cut backoff; rounds in flight renew under A | unit `cut`: two failures, then Heard: R (the mark lasts the episode, Heard ends it); six nodes Unheard at once, their rounds spread over [0, W), each backs off, Heard arms every one at R, none renewed. Process `quorum-loss-trusting` (two of three voters SIGSTOPped at trusting, W 2 s by switch, healed after at least 20 s right after the outside node's backoff schedules its retry 8 s or more ahead) gates that the retry is dropped (mutant `cut-kept` renews it under A), settled(B) and no renewal after settle, and reports the renewals under A against the rounds in flight at the heal |
| resigning | Unheard | nothing new: a round is already due (min, never later) | a node resuming mid-settle: its due round fires on resume (the wall clock passed) and renews under B | `partition-K5` (as designed); unit `cut`: due unchanged by Unheard |
| signed | Unheard | nothing (leaf under the first) | the settle reaches it later: its links verify under [B] | unit `cut`: [B, A], leaf B, until() = R. Mutant `cut-no-leaf-check` |
| settle | Unheard | nothing new (due at once, or written) | the trust write and a round's save are ordered on the writer | unit `cut`: Unheard with a round due at once leaves until() unchanged |
| two CAs, steady | Unheard, any number of episodes | nothing: it must not keep renewing | the settled directory, once heard, writes [B] | unit `cut`: three Unheard/Heard episodes, `renewed()` 0. Mutant `cut-no-leaf-check` |
| cut | Unheard | cut round due u x W | a resume: Unheard comes within one sweep, since `answered_at_` predates the stop | process `partition-through-settle` |
| cut, reached `down` | the condition completes while `down` (a `trusting` load from a member; a start round re-armed at R by the first directory) | cut round due u x W after that moment | Heard before it drops it | unit `cut`: Unheard at settled(A), one CA; `trusting` [B, A] loads while `down`: due within u x W of the load. Variant: Unheard with start cell 2's round pending, then `trusting` re-arms it at R: due within u x W. Mutant `cut-edge-only` (fires only at the transition) fails both |
| cut | a directory applies while a cut round is pending | the invariant replaces it: due at once at settled [B] with leaf A, R at `trusting` | its trust write and the round's save are ordered on the writer | unit `cut`: Unheard, then settled [B] applies: due at once |
| cut | a replacement starts again (G + 1) while it is cut | nothing new: its cut round, or a capped backoff (at most 5 min), renews under B while `trusting(G + 1)` still signs with B and waits up to 10 min for every member, the down one included | from `resigning(G + 1)` on it pins neither C nor a member under C: the token flow, as D1's behind rows say | none: no new mechanism |
| cut | the cut round's issue | save [B, A] from the stale directory, rotate; Heard; the settled directory writes [B] | a settled directory arriving mid-round: its trust write ([B]) and the save are ordered; the request pinned [B, A] before it | process `partition-through-settle`; mutant `cut-ignored` (Unheard does nothing) fails it as `r4/f2-paused-through-settle.log` shows |
| cut | the cut round fails | backoff (1 s doubling to the cap), while `down` | Heard ends the backoff; a voter's copy path still needs every target answering `ca` with no leader in its replica (F3) | unit `cut`: two failures (the mark kept), then Heard: R |
| cut | Heard during its round | the round runs to its end; the save's invariant decides | issued under A (the cluster still trusting): leaf A, dir trusting, armed at R, no repeat until a new episode | unit `cut`: Heard while `due`, then the issue: R |
| cut | Start (restart) | start cell 2, u x W0 | the restart's admission meets the duplicate-boot clock (below) | `down-during` (as built) |

**The duplicate-boot clock** (quest duplicate-boot-clock, `DuplicateClock` in
`membership_admission.cc`) runs on a new boot's admission; the cut cell on an admitted boot's
standing. Both read the root leader's answers: one naming the leader sets `answered_at_` (Heard)
before its admission step, so a `duplicate` refusal counts as heard, then stops the node and its
Renewal, dropping any cut round. A resumed node is the same boot: its keepalives carry the same
boot id, so the leader's table moves it `down` to `up` with no admission and no duplicate clock.
Before the cut cell, the heal was a restart, whose hello lands around the re-election the partition
caused: duplicate-boot-clock's flake. With it, no restart is on the heal path;
`partition-through-settle` checks the same pid before and after and no `duplicate` line.

A cut node that still leads its root replica judges no standing (`judge` skips the leader); the
root replica steps down once it loses quorum (`r4/f2-paused-through-settle.log`: node 1's table
judged every peer down, and 0.25 s later its own standing turned `down`), and the rows above apply.

## The root leader: CaDriver

`CaDriver` (`src/cluster/ca_replace.*`) runs on the home loop of every node with a root replica and
acts only while that node leads the root and its keepalive table exists. Each interval (500 ms) it
reads the committed cluster record and decides with `CaClock`, on the leader's steady clock:

| Step | Members it waits for | Advances when | Command |
|---|---|---|---|
| settled | none | `ca replace` (the route) | `ca_begin`: [B, A] with both keys, G + 1, every token revoked |
| trusting | every member of the applied directory not retired, down ones included | each reports `trusts` = G, or the deadline (10 min) after the step's start | `ca_advance`: A's key dropped (resigning) |
| resigning | every up member | each reports `signed` = G and the rotation bound (35 s, "Settle waits for the old links") passed since the last progress, or the deadline (10 min) after the last progress | `ca_advance`: A dropped (settled) |

- **The start** of a step is its commit when this leader committed it (`committed()`), else this
  leader's `full_at` (its election plus `down_after` intervals). Nothing is decided before
  `full_at`, so a new leader never advances on an empty table. An election only lengthens a step.
- **The term**: the clock belongs to one term, named by its `full_at` (the keepalive table's
  election). The guard (this node leads, its table exists, `full_at` passed) is checked at each
  tick and again when the record read answers: the read confirms the lead by a quorum probe and
  then waits for the chore, so it can answer after the lead moved and Membership dropped its table,
  when every other member reads as not up and `resigning` would wait for no one. An answer from an
  ended term decides nothing; a tick in a new term (off the lead, or re-elected between ticks)
  clears the clock first. Unit `driver` (`driver_terms`): a read answered after the lead moved,
  after a re-election before its `full_at`, and a re-election between ticks.
- **Progress** is the last time an up member was first seen with `signed` = G during the step.
- **Reports** come from the keepalive table (`Membership::ca_heard`, the last `trusts` and
  `signed` per node since this leader's election, cleared at each election); the leader counts
  itself from its own `Renewal::report()`. A member that reported `trusts` = G and then went down
  still counts as trusting: `trusts` is reported only after the trust write persisted (Q8).
- **Commands** are conditional on the record's generation and step (`ca_advance(G, from)`), so a
  deposed leader's late command commits nothing. A deadline commit logs a warning naming the
  members left behind; `cluster ca` lists them under `left` until the next settle.
- Minting is refused while the step is not settled (409 `in progress` at the route; the root
  command refuses it too), so every token pins the one CA every member holds (D12).

## The routes and the CLI (D11)

| CLI | Route | Answered by |
|---|---|---|
| `xapiand cluster ca` | `GET /:cluster/ca` | the root leader: generation, step, since (Unix ms), the last progress, each CA (SPKI SHA-256, subject, notAfter, `signs` or `trusted until settled`), each member's `up`, `trusts`, `signed`, `behind`, `left` |
| `xapiand cluster ca replace [--ca FILE]` | `POST /:cluster/ca/:replace[?ca=PATH]` | the root leader: commits trusting, answers the new CA's line |
| `xapiand cluster ca --local` | `GET /:cluster/ca/:local` | the node asked, from its loaded state: `bundle` pins, `issuer` (its leaf's), `trusts`, `signed`, Links' `unverified` (summed over loops), NodePins' `pins_unverified`, the transport's `rotated` and `rotate_aborted` |

`replace` generates a P-256 CA for ten years (`found_ca`), or reads FILE at the leader's process
(the CLI sends its absolute path percent-encoded): one certificate and its key, refused naming the
reason (`new_ca`): the key not the certificate's, not self-signed, not CA:TRUE with keyCertSign, no
subjectKeyIdentifier, not P-256, not valid now, notAfter less than one certificate lifetime away,
or the key of a CA in the bundle. Refusals: 409 `in progress` (naming G, the step and the members
behind), 503 off the leader, 400 for the file, 409 at a closed cluster of one. The leader's control
socket reads FILE (`read_ca_file`) only if it is a regular file of at most 64 KiB, opened
non-blocking: a FIFO, a device or a directory answers 400 `<path> is not a regular file`, a
larger file `<path> is larger than 64 KiB`, and one that does not open or read `<path> does not
read`.

**Test switches** (test builds only, `XAPIAND_CLUSTER_TEST_SWITCHES`):
`XAPIAND_CLUSTER_CA_DEADLINE` (seconds, both deadlines), `XAPIAND_CLUSTER_CA_WINDOW_MS` (W fixed,
per member 0), and the hold file `ca-hold` in a node's state directory, whose words each hold one
point: `begin` (before `replace` commits), `answer` (after it commits, before the answer),
`trusting` or `resigning` (the driver does not advance from that step), `save` (a renewal's issued
certificate waits on the home loop before its save), and on the writer thread `erased` (a trust
write after `ca.key`'s erase, before `ca.pem`), `published` (after `ca.pem`, before the identity
loads) and `saved` (a renewal's files written, before they load). A hold that stops a node writes
the point to `ca-at` in the same directory until it is released, so a test kills it there.

## The kill points (A3)

| Killed at | Record | Ends |
|---|---|---|
| K1, before `ca_begin` commits | settled(A), unchanged | settled(A); every `ca.pem` unchanged |
| K2, committed, before the answer | trusting | the next leader waits `full_at`, then drives to settled(B) |
| K3, trusting, some nodes trust G | trusting | as K2; the restarted node applies its directory and trusts G |
| K4, resigning committed | resigning | renewals go through the next leader; settled(B) |
| K5, resigning, some renewed | resigning | as K4 |
| K6, settled(B) committed | settled(B) | every node applies [B] |

No step rolls back once `ca_begin` commits (D13): every step's state is the replicated record.

A node killed inside its own identity writes restarts on old or new files, never a mix that does
not load: a trust write erases `ca.key` first, then publishes `ca.pem` ([B, A]); a renewal writes
`node.pem` under B last. Restarted, it runs the start cells over what it finds (`crash-save` kills
at `erased`, `published`, `save` and `saved`). A root leader cut from the other voters (SIGSTOP in
`partition-K3`, `-K5`) is deposed; the others elect, and its late `ca_advance`, conditional on the
generation and step, commits nothing. With every node down past its leaf's notAfter at `trusting` or
`resigning` (`cold-trusting`, `cold-resigning`), the voters renew from their copies (signer: A at
`trusting`, B at `resigning`) into their saved bundle [B, A], link, and the next leader settles.

## Failure rows

| What breaks | How it shows | The fix |
|---|---|---|
| a node cannot write `ca.pem` | warnings; it stays in `behind`; trusting advances at its deadline, naming it under `left` | free the disk; the token flow after settle if it was cut |
| a member down past trusting's deadline | `left` names it; its peers count it `unverified` after settle | mint a token after settle and restart it with it (D10) |
| an up node fails to renew | `signed` below G in `cluster ca`; resigning settles 10 min after the last progress | fix its clock; the invariant renews it under B |
| the root without quorum | `cluster ca` answers 503; the step holds | restore quorum; the next leader continues |
| the leader killed or deposed mid-step | the step holds until the next leader's `full_at` | none: the next leader continues from the record |
| a mint mid-replacement | 409 `in progress` | mint once settled |
| a member the leader judges down is not waited for | if it rotated and still reaches a peer, its draining calls abort at that peer's settle reload, counted in `unverified` | none: as a deadline's cut; it reconnects under B |
| a started call with more than `drain_by` (30 s, cert_renewal.h:76) left at a rotation | aborted on the old link: the caller gets 504 `shard rpc: aborted`, `rotate_aborted` above 0 in `--local`. A streamed write's deadline is 8 s plus 1 s per MiB (`request_budget`, deadline.h:42; write_route.cc:540), so an S MiB upload over T s is aborted when T > 30 s though it lands with no rotation while T < 8 + S: a 64 MiB upload slower than 0.47 s/MiB. `drain_by` is not derived from the longest deadline a call can hold | none: the accepted limit (D236); the client retries, and the retry crosses no rotation. Case `slow-stream`: 64 MiB over 40 s across the receiver's rotation answers 504 `aborted`, leaves no blob, counts `rotate_aborted` 1 there, and the retry lands |
| a node's rotation closes its Control links | a graceful close and a redial, no node gone (consensus 2aa14c6); in twelve rotations at 9093b49 (`rotate-stall`, the shard's leader and the sender each rotating) 0 load calls answered `not_leader` (jobs 261225-174726-a8ca8a, 261225-170035-15e08b, 261225-165821-32450e; docs/perf/ca-replace-rotation-stall.md) | none |
