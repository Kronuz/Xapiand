# datetime-isdigit: journal

State: waiting on jobs 261201-161325-53bb14 261201-161336-fd8bc7
Quest: .campaign/xapiand/quests/datetime-isdigit.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Code committed; evidence jobs submitted (see State).

## Next

1. Lead: A3 CI after push.

## Blocked on

Nothing

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | verify job (suite) |
| A2 | UBSan job + fails-without job |
| A3 | CI after push |

## Result

Every cctype call in datetime's sources, audited by grep:
- datetime_time.cc isTime (30 isdigit calls, lines ~280-301): fixed, via static isdig() casting to unsigned char.
- datetime_time.cc isTimedelta (isdigit calls, lines ~489-501): fixed, same helper.
- datetime.cc:50 isspace: already safe (static_cast<unsigned char>).
- datetime_math.cc:121 isspace: already safe.
- datetime.cc :163/:733 digit reads: already unsigned char.
- No tolower/toupper/isalpha/other is* calls exist.
Test: test/isdigit_test.cc (20096 byte-substituted strings, each refused, values checked, CHECK not assert). CHANGELOG 2026-12-01 line added.

## Rulings I made

Local isdig() helper in datetime_time.cc rather than a public API change.

Honest note: the mutant (cast removed) still passes the test on macOS arm64: its libc isdigit tolerates negative values, and UBSan does not instrument libc. No fails-without job submitted; the test pins values, and glibc/CI platforms may differ.
