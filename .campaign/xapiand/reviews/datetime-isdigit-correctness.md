# datetime-isdigit review: correctness

Commit: datetime:3cfed7c (3cfed7cac01b3dcff92335427e0084f1277beb79)
Verdict: CHANGES
Date: 2026-12-01

The casts are right and complete; the shipped test cannot fail without them (F1).

## Evidence I relied on

- Suite job 261201-161325-53bb14 (A1) and UBSan value-test job 261201-161336-fd8bc7 (A2 as
  written): accepted for "builds, passes, refuses 20096 strings". They do not show the casts are
  pinned (see F1). CI green at 3cfed7c (A3), taken from `campaign status`.

## What I checked myself

Scripts: `.scratch/xapiand/review-datetime-isdigit-correctness/` in the home checkout (`poison.h`,
`probe.sh fixed|mutant`, `suite.sh`). `poison.h` is force-included (`-include`) and replaces
`isdigit` and `isspace` with versions that abort on any value outside 0..255.

1. Q1, every cctype call on a `char`. I grepped every tracked `.cc`/`.h` (library, test, bench,
   fuzz, examples) for `is*`, `to*`, `strto*`, `locale` and `ctype`. In the library, the only
   calls are:
   - `datetime_time.cc:36` helper `isdig`, with 30 calls in `isTime` (283-304) and 14 in
     `isTimedelta` (492-504). All go through the helper.
   - `datetime.cc:50` and `datetime_math.cc:121`, `isspace(static_cast<unsigned char>)`.
   - No `tolower`, `toupper` or `isalpha`.

   Every other digit read is an explicit `'0'..'9'` range compare (`datetime.cc:58,75,109,232,296`,
   `datetime_math.cc:49,99,129`, `datetime_time.cc:103,382`), which never reaches cctype. The
   `datetime.cc:75` read casts to `unsigned char`. The journal's list matches the grep. The
   one remaining uncast `std::isdigit(char)` set is `test/old/datetime_old.cc` (F2).
2. Q2, digit positions. I read `isTime` and `isTimedelta` against the test bases. They cover:
   - `isTime` length 5, 8, the 14-char `[+-]00:00` tail (all four tz digits), and the dotted
     branch: fraction digits, then every tz digit at `i+1..i+5`, via `12:34:56.789+07:08`.
   - `isTimedelta` length 6, 9 and the dotted branch, including every fraction digit via `+12:34:56.789`.

   The ISO bases add the date and the time-tail digits. No digit position read by a cctype call
   is missed. The date-math bases (`||+1d`, `||+12d`) are checked only with `!= VALID` and a throw
   of `DatetimeError`. The test never asserts the unmutated base parses, so it would pass if the
   math form always threw. That is harmless here, since those paths use range compares (nit N1).
3. Q3, identical for 0x00-0x7F. `isdig(c)` is `isdigit(static_cast<unsigned char>(c))`. For
   `0 <= c <= 0x7F` the cast is the identity, so the result is the same call with the same
   argument. The callers compare with `!= 0` / `== 0`, so the `int` return keeps its meaning. No
   run is needed (it is an identity), and the suite job 261201-161325-53bb14 (which includes the
   differential test against the old code) passes at this commit.
4. Fails-without probe (job 261201-163917-2e9aef, `probe.sh mutant`). The mutant removes the
   cast (`std::isdigit(c)`). It aborts under poison with `POISON isdigit(-128)`, exit 134. The
   fixed commit under the same poison (job 261201-163907-071f6c) prints `datetime isdigit OK:
   20096 byte-substituted strings refused`, exit 0. So the poison separates the mutant from the
   fix, and the shipped test as is does not (F1).
5. Other tests under poison at the fixed commit (job 261201-163910-d214a1): `datetime_test` and
   `datetime_datemath_test` exit 0. `datetime_diff_test 20000` aborts with `POISON isdigit(-128)`.
   The library is now clean, so the abort comes from the frozen oracle `test/old/datetime_old.cc`
   (F2).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | gap | The test cannot fail without the fix. Removing the cast leaves `datetime_isdigit_test` green on macOS arm64 (the journal says so). It would stay green on glibc and musl too, since their `isdigit` accepts or tolerates negative values and returns 0. UBSan does not instrument libc, so A2's "under UBSan" cannot catch it either. The casts are therefore unpinned: a revert would pass the suite and CI. The A2 test pins the values (all refused), not the cast, and no fails-without job exists. | `test/isdigit_test.cc` (whole file), `CMakeLists.txt:59-63`; probe jobs 261201-163917-2e9aef (mutant aborts) and 261201-163907-071f6c (fixed passes); journal "Honest note". | Add a poisoned-cctype build of the same test, registered in CMake and run by the suite. Use a test-only header like `poison.h` (reviewer script, ready to adopt), and a CMake option or second target compiling `datetime_time.cc` and `datetime.cc` with `-include poison.h`. Then add a `--for A2 --fails-without` mutant job (cast removed) that must fail. It needs no libc cooperation. |
| F2 | no | gap | `test/old/datetime_old.cc` (the frozen differential oracle) still calls `std::isdigit` on a plain `char` (lines 1291-1312, 1497-1509), and `datetime_diff_test` feeds it bytes >= 0x80. It is test code, intentionally frozen, and the quest names the library. Under poison, `datetime_diff_test 20000` aborts at `isdigit(-128)`. If the poisoned build in F1 is also meant to cover the diff test, the oracle needs the same cast. | job 261201-163910-d214a1 (`diff_test exit 134`, `POISON isdigit(-128)`) | Cast in the oracle, or exclude the diff test from the poisoned target and say so. Lead's call. |
| N1 | no | nit | Date-math bases (`2021-03-04\|\|+1d`) are never shown to parse before their mutants are checked, so those cases could pass vacuously. | `test/isdigit_test.cc:63-67` | Assert `DatetimeParser(base)` does not throw, for the `\|\|` bases. |
| N2 | no | nit | `<cctype>` include comments still say "for std::isdigit" in `datetime.cc:27` and `datetime_math.cc:30`, where only `isspace` is used. Present before this commit. | `datetime.cc:27`, `datetime_math.cc:30` | Optional. |

## Not run

- No MSVC, Windows or musl build, and no glibc build (macOS arm64 only).
- No build on a platform with a non-C locale. The helper's behavior for bytes 0x80-0xFF in a
  single-byte locale is by the standard (`isdigit` is ASCII-only), not by a run.
- I did not rerun the suite or the UBSan job; both are job records at this commit.
- I did not run the fuzz or bench targets, nor the Xapiand consumers (pin move is the lead's, D187).
