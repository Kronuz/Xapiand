# CA replacement

How a node follows a replacement of the cluster CA: the design is `docs/design/ca-replace.md`
(decisions D1 to D13); this note is how the code does it. The root leader's driver (D1) and the
CLI (D11) are described in their own section once they land.

## The bundle

The cluster record holds one CA when settled and two mid-replacement, newest first
(`ClusterRecord::cas`, `src/cluster/tokens.h`); its step is derived: two CAs with both keys is
`trusting` (signing with the older), two with the newer's key alone is `resigning`. The directory
answer carries the certificates, the generation G and the step (`DirectoryCa`,
`src/cluster/rpc_methods.h`); `ca.pem` holds the same bundle. Every decoder (`bundle_pins`,
`src/cluster/ca_replace.h`) refuses past two CAs and one CA twice.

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
| every target answered `ca` | backoff at the cap, a warning naming the pins this node holds and its token's |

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
