# one-zstd: Xapiand links compressors' pinned zstd, no system zstd

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status one-zstd`.

## Outcome

Xapiand links exactly one zstd and one LZ4: the pinned static releases compressors builds for
strata. The top-level `find_library(ZSTD_LIBRARY)`/`find_path(ZSTD_INCLUDE_DIR)` go; Xapiand's own zstd
users link `zstd::libzstd`. zstd leaves the Homebrew formula's runtime dependencies, the Dockerfile,
CI package lists and the building docs.

## Acceptance criteria

- A1 One zstd: `otool -L` (macOS) and `ldd` (Linux) of the built binary show no libzstd or liblz4,
  and the binary reports zstd 1.6.0 and LZ4 1.11.1; a job checks both (--for A1).
- A2 The suite passes (--for A2).
- A3 [ci] CI green on every platform, and a non-publishing bottles.yml dispatch builds all three
  bottles with a formula that lists only openssl@3 at runtime.
- A4 [artifact] contrib/homebrew/xapiand.rb has no `depends_on "zstd"`.

## Contracts

Consumes `compressors:pins` through strata's pin of compressors.

## Decisions

- Owner 2026-12-07 (D194 follow-up): bundle zstd in all builds; openssl@3 stays a runtime dependency.
- Needs strata's compressors pin moved to compressors-pins' landed commit first (lead moves it).

## May land early

None.

## Tasks

- T1 the whole quest (implementation, economical, medium).
- Lead (2026-12-07): from compressors-pins: Xapiand declares its own lz4 (v1.8.1) FetchContent, which collides with
  compressors' pinned LZ4 1.11.1 once the pin is on. one-zstd drops it along with the zstd find, so Xapiand gets both
  codecs only through compressors. compressors' startup version check (compressors:edf675b) turns any leftover second
  copy into a loud failure.
