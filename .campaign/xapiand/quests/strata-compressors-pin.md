# strata-compressors-pin: strata builds compressors at its pinned zstd 1.6.0 and LZ4 1.11.1, installing nothing into a consumer

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-compressors-pin`.

## Outcome

strata's compressors pin (strata CMakeLists.txt:20, today compressors:5c54128) is at compressors:4de3c20 or later: pinned zstd 1.6.0 and LZ4 1.11.1 (compressors:6adb7f5), honored pins (60161fd), the startup version check (edf675b) and nothing installed into a consumer's prefix (4de3c20). strata's tests pass; stored blocks written before the move decode after it.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 strata's suite passes at the new pin (the build-test check, --for A1).
- A2 [ci] strata's CI green at the landed commit.
- A3 Blocks written by strata at the old pin decode at the new one: an existing fixture or format test that reads committed bytes passes (name it in the journal), or a job that writes at the old commit and reads at the new.

## Contracts

Provides: a strata commit pinning compressors:4de3c20+, which one-zstd pins in Xapiand (CMakeLists.txt:764) together with Xapiand's own compressors pin (:453).

## Decisions

- Lead, 2026-12-17 (one-zstd's prerequisite; its Decisions: "Needs strata's compressors pin moved ... (lead moves it)"): a pin move only; any API change compressors needs in strata goes to the lead first.

## May land early

None.

## Tasks

None: one contributor (maintenance, economical, medium).
