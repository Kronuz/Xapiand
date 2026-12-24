# CA replacement: the renewal rate at the root leader

What sets W's per-member cost c (`Renewal::Options::per_member`, 1.1 ms) and whether
the root needs a pin index: the design's "Renewal rate at the root leader" (docs/design/ca-replace.md).

## The in-process bound

A renewal reaches the root leader as one admission command, prepared one at a time on the root's
writer: `prepare_admit` (src/cluster/membership_root.cc) scans every node record for the key's pin
and the name's owner, and a known pin prepares nothing. So 1 / t(prepare_admit) bounds the
leader's renewal rate from above, whatever the exchange, the TLS handshake and the signature cost
on top. `sign_renewal`, the issuer's certificate for one renewal, is timed beside it.

`xapiand_cluster_bench_ca_renewal_rate DIR [N ...]` (tests/cluster/test_ca_replace_rate.cc, at Xapiand:84867f733; the bench now lives in `tests/cluster/test_root_admit_rate.cc`) built a
root placement index on PosixIO, as the root's, with N synthesized node records shaped as the root
writes them (a name, the peer and HTTP addresses, a 32-byte pin, M7's admission attributes, a load
record), then times `prepare_admit` for a random member's pin, uncommitted (after the applies) and
committed (refresh and commit), and `sign_renewal`. Each call's answer is checked (the member
itself, nothing prepared). ctest `cluster_ca_replace_rate_smoke` runs it small.

Run: job 261223-213635-0a6916 at Xapiand:84867f733 (macOS arm64, `quiet strict`, Release,
ASSERTS off, LTO off), N = 1k, 10k, 100k; 2,000 calls per point (200 at 100k).

| N | p50 uncommitted | p99 | p50 committed | p99 | ns per record (committed) | 1 / p50 (committed) |
|---|---|---|---|---|---|---|
| 1,000 | 363 us | 450 us | 418 us | 521 us | 418 | 2,393 /s |
| 10,000 | 3.24 ms | 4.39 ms | 4.31 ms | 4.80 ms | 431 | 232 /s |
| 100,000 | 38.4 ms | 46.6 ms | 41.2 ms | 58.5 ms | 412 | 24 /s (26 /s uncommitted) |

`sign_renewal` p50 538 us, p99 796 us (500 calls): with the scan gone it bounds the rate near
1,860 a second.

The scan is linear at about 0.4 us per record from 1k to 100k, so 1 / t(100k) is 24 to 26 a second,
4.3 to 4.6 times below the 111 floor. The bound alone rules the floor out: the end-to-end run is not made.

## What it sets

- c = 2 / r₁₀₀ₖ, with r₁₀₀ₖ at most 1 / t(prepare_admit at 100k) (the design's factor 2 keeps a
  replacement at half the leader's capacity). The end-to-end run (3 voters, K = 8..64 raw renewal
  exchanges) lowers r further; it runs only if the bound leaves the floor's question open.
- If 1 / t(100k) is below 111 a second (100k renewals at twice the load in 30 min), the scan alone
  rules the floor out: the pin and name index (root keys `pin/`, `name/`) is needed before this
  quest lands, and the lead rules it.

The ruling (the lead, 2026-12-23): the index is a predecessor, quest root-pin-index (`prepare_admit`
in O(log N), its bench `tests/cluster/test_root_admit_rate.cc`).

## The rate with the index

`docs/perf/root-admit-rate.md` (macOS x86_64, quiet strict, Release): a renewal at the leader,
`prepare_admit` with the refresh rule, is 10.5 us p50 at N = 100k (95,247 a second). With the scan
gone, the issuer's signature is the larger term: `sign_renewal` above, 538 us p50 (macOS arm64). So
t(100k) = 10.5 + 538 = 549 us, r₁₀₀ₖ = 1 / t = 1,823 a second (16x the 111 floor), and
c = 2 / r₁₀₀ₖ = 1.1 ms. W = max(10 s, members x 1.1 ms): the floor up to 9,100 members, 110 s at
100k, at half the leader's signing rate. The two terms come from two hosts (x86_64, arm64); the
exchange's TLS cost is not in either, so r₁₀₀ₖ is still an upper bound.

Linux is not measured yet; the design asks for the slower platform.
