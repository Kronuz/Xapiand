# root-pin-aliases review: correctness

Commit: strata:956915bbd4edeff47b36cef57aecc7d8aeda7071
Verdict: CHANGES
Date: 2026-12-24

One reviewer covers this quest and root-pin-index (quest Decisions). Findings that span both are in
`root-pin-index-correctness.md`, and this file cites them.

## Evidence I relied on

None yet. Every job of this quest was still queued when I wrote this review: check build-test
261223-235131-8dd12e, A1 261223-235141-bb3b54 and A2 261223-235143-7913af. I read their specs. Both
A1 and the suite run `placement_root_records_test`, which F1 shows needs several 4 GiB allocations.

## What I checked myself

Scripts are under `.scratch/xapiand/review-root-pin-aliases-correctness/` in the home checkout. I
built them in the strata worktree's `.scratch/review-build` (quiet light, -G Ninja, Release).
`probe.sh build B` builds the records test. `alloc_cap.cc` and `corpus_probe.cc` compile with the
test's own command line, from `ninja -t commands placement_root_records_test`.

- `alloc_cap` is the records test with every allocation capped at 1 GiB. It printed `FAIL:
  root_records_test asks for one allocation of 4294967296 bytes (cap 1 GiB)`. `max_alias` is
  `format::max_term_bytes - 1` = termdict's `max_key_bytes` = fst's `max_key_length` = 2^32-1, so
  `max_alias` = 4,294,967,294 (the Xapiand probe prints it too).
- The corpus lookup: the built test embeds `__FILE__` = `../../test/placement/root_records_test.cc`.
  ccache's `base_dir = /Users/kronuz` rewrites absolute paths to paths relative to the build
  directory. `../../test/placement/root_corpus` resolves from the build directory (ctest's working
  directory) but not from the checkout root: "No such file or directory".
- By reading: the decoder (records.hh:600-623). An empty alias is refused both ways: "A" is a known
  family, `alias_of` gives nullopt, so a put fails `valid_record` and an erase fails the root-key
  check, each `corrupt_record`. A truncated key or record fails `r.bytes()`. An alias past
  `max_alias` fails `alias_of`. An unknown family is `unsupported_record` before anything else. The
  tests at root_records_test.cc:306-333 check each of these, and node 0 and trailing bytes in an
  alias record. The fuzz corpus gains `command-put-alias` and `command-erase-alias` (byte 0 % 8 == 5,
  the command decoder). `decode_alias` has no fuzz slot of its own, since all 8 are taken. The
  command seeds reach it through `valid_record`.
- `max_alias` is load-bearing. The index writer throws `invalid_argument` past `max_term_bytes`
  (core/writer.hh:177), so the decoder must refuse a longer alias key before apply. Otherwise apply
  would throw instead of answering `invalid`. It is strata's key limit, not a copied one. At 4 GiB,
  the bound that binds in practice is the root command bound.
- A2's test (`aliases_replayed`, :365-498) checks values: each alias, its node and its version on
  the live root, on a replay from empty, on a snapshot partway with the rest replayed, and on a
  snapshot at the end.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | The max_alias boundary checks build alias keys of 2^32-2 and 2^32-1 bytes. fixtures() makes three 4 GiB strings, each copied by `alias_key`. rules() holds two at once (`longest`, `past`) and copies each again into a write, a command, its encoding and the decoded key. Together that is tens of GiB: GitHub's hosted runners (7 GB macOS arm64, 16 GB Linux) cannot run it, and it swaps a shared host. A1 (bb3b54) and the suite (8dd12e) run it. | root_records_test.cc:127-130, :313-318; probe `alloc_cap` (first request 4,294,967,296 B) | Check the boundary without building the key. One option: `alias_of`/`known_family`/decode over a `std::string_view` of a reserved, never-written mapping. Another: a decoder test of the declared length alone. Keep the `max_alias == max_term_bytes - 1` identity. The fails-without test is `alloc_cap` passing under the 1 GiB cap. | test cost bounded | |
| F2 | yes | defect | this branch | The corpus lookup depends on the working directory. `corpus_dir` comes from `__FILE__`, which ccache's base_dir makes relative to the build directory, and `add_test` passes no corpus directory. A run from anywhere but ctest's cwd prints `FAIL: corpus seed ... opens`. A2's job (7913af) runs it a second time from the checkout root and pipes it into `grep`, which hides the exit status. | root_records_test.cc:139-147; test/placement/root.cmake:6 (compare :31, which passes `${placement_root_dir}/root_corpus`); probe `corpus path` above | Pass `"${placement_root_dir}/root_corpus"` in root.cmake:6, as the fuzz replay does, or compile in an absolute path. Fails-without: the test run from the checkout root. Rerun A2 without the pipe hiding the exit (`set -o pipefail`, or check `aliases replayed` inside the test). | test fixtures independent of cwd | |
| F3 | no | nit | this branch | `decode_alias` has no fuzz decoder slot of its own (all 8 are used). The command seeds reach it only through `valid_record`. | root_fuzz.cc:33-41 | Optional: an alias-record seed in a command whose node id uses a non-minimal LEB, if the codec is meant to refuse that. | | |

Cross-quest findings are in root-pin-index-correctness.md. None of them blocks this quest's code.

## Not run

- The evidence jobs (8dd12e, bb3b54, 7913af): queued at review time. bb3b54 and 8dd12e will hit F1.
- The real test under ctest: not run locally, on purpose (F1's memory). The corpus check ran
  through `corpus_probe` (`alias_corpus()` alone: ok, both seeds decode and re-encode).
- CI.
