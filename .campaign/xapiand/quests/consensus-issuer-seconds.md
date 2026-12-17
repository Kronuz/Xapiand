# consensus-issuer-seconds: consensus's Issuer takes its lifetime and retry in seconds and backdates by min(300 s, valid/12)

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-issuer-seconds`.

## Outcome

consensus's admission `Issuer` (include/consensus/transport/admission_join.h:680) takes `valid` and `retry` as `std::chrono::seconds`, source compatible with callers passing hours or minutes, and backdates a certificate's notBefore by min(1 h, valid/12) (the clock skew a renewal tolerates; cert-renewal design review D1), so a certificate with a lifetime of seconds is born before its renewal point. No wire or disk change.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 An Issuer with a 30 s lifetime issues a certificate whose notBefore is valid/12 back in whole seconds (X509 time; 2 s) and whose renewal point (two thirds) lies after issue, and a 1-year lifetime is backdated exactly 1 h: a test in test/transport/ with a mutant (the fixed 300 s backdate restored) failing on a FAIL line.
- A2 Existing callers compile unchanged and the suite passes (the build-test check, --for A2).
- A3 [ci] consensus's CI green at the landed commit.

## Contracts

Provides: `Issuer`'s seconds-based `valid`/`retry` for cert-renewal (Xapiand), which repins consensus (Xapiand CMakeLists.txt:765). Detent also consumes consensus: the lead tells its lead when this lands.

## Decisions

- Lead, 2026-12-17 (cert-renewal B1 (a)): a seconds-granular Issuer is the mechanism a test lifetime needs; a 1-hour lifetime with a 4-hour test was rejected.

## May land early

None.

## Tasks

None: one contributor (implementation, economical, medium).
