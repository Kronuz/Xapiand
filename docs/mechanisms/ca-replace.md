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
(`renewal_window`); c is provisional (20 ms) until `docs/perf/ca-replace-renewal-rate.md`.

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
drain_by}` to `HostTransport::reload`: each Bulk link drains (started calls finish, queued ones
wait for the redial), Control links close gracefully, and each dials again under the new leaf.
A trust write's reload does not rotate: adding a CA leaves every link verifying, and the settle
reload aborts only links whose peer never renewed.

## The cut cell: a node that hears no root leader (F2, designed, not built)

A node stopped or partitioned through `resigning` and settle resumes holding [B, A] with leaf A and
its last applied directory still `trusting`; its peers hold [B] and refuse its links, so no
directory reaches it, the invariant reads `trusting` (armed at R), and the start cells run only at a
start. The cut cell is the Renewal's one event for this: the node's own standing, which Membership
already judges (`judge`, `on_standing`).

- **S** = `Timing::down_after` x `Timing::interval` (3 x 500 ms = 1.5 s at the defaults): no root
  leader answered this node for S turns its standing `down`. It is the threshold the root
  leader's table judges a member down by, and no new clock: `answered_at_` is the leader's last
  answer.
- **Unheard** (standing turns `down`): when the Renewal is armed at R (state `armed`, no round
  due), its loaded bundle holds two CAs and the loaded leaf is not under the first, a round is due
  u x W after the transition, marked as a cut round. W is `renewal_window` over the last applied
  directory's member count (W0 when none), u the signer pin's draw: a whole cluster that hears no
  leader spreads its rounds at members / W, at most the leader's rate (1 / c).
- **Heard** (standing turns `up`): a cut round not yet started is dropped, and a backoff whose
  round started as a cut round ends; either re-arms at what the invariant says over the applied
  directory, else at R. A round in flight (`due`, `saving`) runs to its end.
- **One per episode**: the cell fires on the transition only; a cut round that fails backs off as
  any round while the standing stays `down`, and the cell fires again only after the standing was
  `up`.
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

What each event does there, what it may race, and the test that holds the row (unit cases in
`tests/cluster/test_ca_replace.cc` case `cut`, frozen clock as `renewal`; process cases in
`test_ca_replace.py`):

| State | Event | Fires | May race | Test |
|---|---|---|---|---|
| steady, one CA | Unheard | nothing (one CA) | a root failover: nothing to drop on Heard | unit `cut`: one CA, Unheard, until() = R |
| trusting | Unheard | cut round due u x W | a root failover shorter than S + u x W: Heard drops it; longer: one renewal under A (the leader signs with A while trusting), issuer unchanged, no rotation | unit `cut`: due in [S, S + W); Heard before it: R. Mutant `cut-kept` (Heard keeps the due) |
| trusting, every node | Unheard (root quorum lost, or a whole-cluster partition) | every node's cut round, spread over W | rounds find no leader and back off; at the leader's return Heard drops every unstarted round and every cut backoff; rounds in flight renew under A | process `quorum-loss-trusting`: two of three voters SIGSTOPped 20 s at trusting (W 2 s by switch); settled(B) after, at most one renewal under A per node in the outage, none after settle |
| resigning | Unheard | nothing new: a round is already due (min, never later) | a node resuming mid-settle: its due round fires on resume (the wall clock passed) and renews under B | `partition-K5` (as designed); unit `cut`: due unchanged by Unheard |
| signed | Unheard | nothing (leaf under the first) | the settle reaches it later: its links verify under [B] | unit `cut`: [B, A], leaf B, until() = R. Mutant `cut-no-leaf-check` |
| settle | Unheard | nothing new (due at once, or written) | the trust write and a round's save are ordered on the writer | `crash-save`, `late-save` (as built) |
| two CAs, steady | Unheard, any number of episodes | nothing: it must not keep renewing | the settled directory, once heard, writes [B] | unit `cut`: three Unheard/Heard episodes, `renewed()` 0. Mutant `cut-no-leaf-check` |
| cut | Unheard | cut round due u x W | a resume: Unheard comes within one sweep, since `answered_at_` predates the stop | process `partition-through-settle` |
| cut | the cut round's issue | save [B, A] from the stale directory, rotate; Heard; the settled directory writes [B] | a settled directory arriving mid-round: its trust write ([B]) and the save are ordered; the request pinned [B, A] before it | process `partition-through-settle`; mutant `cut-ignored` (Unheard does nothing) fails it as `r4/f2-paused-through-settle.log` shows |
| cut | the cut round fails | backoff (1 s doubling to the cap), while `down` | Heard ends the backoff; a voter's copy path still needs every target answering `ca` with no leader in its replica (F3) | unit `cut`: failure, then Heard: R |
| cut | Heard during its round | the round runs to its end; the save's invariant decides | issued under A (cluster still trusting, stale leader): leaf A, dir trusting, armed at R, no repeat until a new episode | unit `cut`: Heard while `due`, then the issue: R |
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
| resigning | every up member | each reports `signed` = G, or the deadline (10 min) after the last progress | `ca_advance`: A dropped (settled) |

- **The start** of a step is its commit when this leader committed it (`committed()`), else this
  leader's `full_at` (its election plus `down_after` intervals). Nothing is decided before
  `full_at`, so a new leader never advances on an empty table. An election only lengthens a step.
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
behind), 503 off the leader, 400 for the file, 409 at a closed cluster of one.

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
| a call outliving `drain_by` (30 s) during a rotation | `rotate_aborted` above 0 in `--local` | none in normal load; the caller's deadline |
| a node's rotation closes its Control links | its peers report it gone; groups it leads elect; writes there answer 503 `not_leader` for about a second | none in Xapiand: consensus reports a graceful Control close as a node gone |
