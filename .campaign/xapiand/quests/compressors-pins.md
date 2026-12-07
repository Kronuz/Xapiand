# compressors-pins: compressors: honor the pinned zstd, bump zstd 1.6.0 and LZ4 1.11.1

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status compressors-pins`.

## Outcome

compressors' pins mean what they say, at current upstream releases. Under `COMPRESSORS_ZSTD_PINNED`
(and `COMPRESSORS_LZ4_PINNED`) the build fetches and statically links the pinned release even when a
consumer has already set `ZSTD_LIBRARY`/`ZSTD_INCLUDE_DIR` (or LZ4's) from the system. Today a pre-set
cache variable wins, so Xapiand links the system libzstd (`/usr/local/opt/zstd/lib/libzstd.1.dylib`
1.5.7) although strata forces the pin for byte-identical segments. The pins move by commit to
zstd v1.6.0 (facebook/zstd f51e6be603b4a801bff221f18929e93bd8d0eff5, released 2026-11-23) and LZ4
v1.11.1 (lz4/lz4 aa4647fad575d01a874aaaadcdbe8e6a40e072f5, released 2026-11-10).

## Acceptance criteria

- A1 The pin is honored: a consumer that sets `ZSTD_LIBRARY`/`ZSTD_INCLUDE_DIR` (and LZ4's) to a
  system library before adding compressors with the pin on links the fetched static release; a CMake
  test configures that way and checks the linked target and the reported version
  (`ZSTD_versionNumber() == 10600`, `LZ4_versionNumber() == 11101`). The test fails on the old logic (--for A1, fails-without).
- A2 Old bytes still decode: frames written by zstd 1.5.7 and LZ4 1.10.0 (committed fixtures, every
  codec and level compressors exposes) decode byte-exact with the new pins; the suite passes on macOS
  and Linux.
- A3 Same bytes everywhere: one input set compresses to identical bytes on macOS arm64, macOS x86_64
  and Linux with the pins (CI matrix job), and the new committed golden bytes replace the old ones
  where they changed. List which codecs and levels changed bytes.
- A4 Measured: compression ratio and compress/decompress speed per codec and level, old pins
  against new, on strata-shaped blocks (a strict job each, same host); honest magnitude, losses included.
- A5 [artifact] Notices name the new versions (`LICENSE` embedded third-party notice).

## Contracts

Provides `compressors:pins`: with the pin options on, the linked zstd is exactly v1.6.0 and LZ4
exactly v1.11.1, static, whatever the system has. Consumers: strata (forces both pins), and through
it prospect and Xapiand (one-zstd).

## Decisions

- Owner 2026-12-07: bundle zstd in all builds, and bump zstd and LZ4 while at it.
- Lead: strata's segment bytes may change with the bump; formats stay open until release, so byte
  changes land on proof (A2-A4), not as a format version bump.

## May land early

A1's honor-the-pin fix with its test, at the old versions.

## Tasks

- T1 the whole quest (implementation, strong, high).
