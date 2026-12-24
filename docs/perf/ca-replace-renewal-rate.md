# CA replacement: the renewal rate at the root leader

What sets W's per-member cost c (`Renewal::Options::per_member`, provisionally 20 ms) and whether
the root needs a pin index: the design's "Renewal rate at the root leader" (docs/design/ca-replace.md).

## The in-process bound

A renewal reaches the root leader as one admission command, prepared one at a time on the root's
writer: `prepare_admit` (src/cluster/membership_root.cc) scans every node record for the key's pin
and the name's owner, and a known pin prepares nothing. So 1 / t(prepare_admit) bounds the
leader's renewal rate from above, whatever the exchange, the TLS handshake and the signature cost
on top. `sign_renewal`, the issuer's certificate for one renewal, is timed beside it.

`xapiand_cluster_bench_ca_renewal_rate DIR [N ...]` (tests/cluster/test_ca_replace_rate.cc) builds a
root placement index on PosixIO, as the root's, with N synthesized node records shaped as the root
writes them (a name, the peer and HTTP addresses, a 32-byte pin, M7's admission attributes, a load
record), then times `prepare_admit` for a random member's pin, uncommitted (after the applies) and
committed (refresh and commit), and `sign_renewal`. Each call's answer is checked (the member
itself, nothing prepared). ctest `cluster_ca_replace_rate_smoke` runs it small.

Run: job 261223-213635-0a6916 at Xapiand:84867f733 (macOS arm64, `quiet strict`, Release,
ASSERTS off, LTO off), N = 1k, 10k, 100k. Results: pending.

| N | prepare_admit p50 (committed) | p99 | ns per record | 1 / p50 |
|---|---|---|---|---|
| 1,000 | pending | | | |
| 10,000 | pending | | | |
| 100,000 | pending | | | |

`sign_renewal` p50: pending.

## What it sets

- c = 2 / r₁₀₀ₖ, with r₁₀₀ₖ at most 1 / t(prepare_admit at 100k) (the design's factor 2 keeps a
  replacement at half the leader's capacity). The end-to-end run (3 voters, K = 8..64 raw renewal
  exchanges) lowers r further; it runs only if the bound leaves the floor's question open.
- If 1 / t(100k) is below 111 a second (100k renewals at twice the load in 30 min), the scan alone
  rules the floor out: the pin and name index (root keys `pin/`, `name/`) is needed before this
  quest lands, and the lead rules it.

Linux is not measured yet; the design asks for the slower platform.
