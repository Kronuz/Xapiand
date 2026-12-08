# strata-index-attributes review: correctness

Commit: strata:e39d4223
Verdict: CHANGES
Date: 2026-12-08

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

- 261208-044232-d9b526 (mutant at strata:ec3e5584, `--fails-without`, done exit 1): with
  `if (!cur || cur->version != read_version)` reduced to `if (!cur)`, root_group_test `0` fails
  on "exactly one of two replaces at one version applies". The line is unchanged at e39d4223, so
  it kills the prepare-time condition. It does not touch the apply-time expectation (my M2 below).
- 261208-044215-2835ef and 261208-044223-82c13f (A1, A3 at ec3e5584, passed) and
  261208-043806-9fa792 (iteration, passed): the tests run green on the codec, which
  e39d4223 leaves unchanged. Not evidence at the head.
- Still queued when I wrote this, so not relied on: 261208-044219-a89263 (A2 under ASan),
  261208-044447-346e21 (A1+A3 at e39d4223), 261208-044456-62e1eb (build-test gate). My probe job
  reruns both tests under ASan+UBSan at e39d4223.

## What I checked myself

Read `git diff 7c6f95e2..e39d4223` (records.hh, root.hh, both tests, the mechanism doc), and
`index_apply.hh`, `submit.hh`, `answer.hh` and `repair.hh` for how a put's expected version and
`leader_chose` act at apply.

Probe job **261208-044928-012aaf** (queued at the time of writing; result pending). Scripts are in
`/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/review-strata-index-attributes-correctness/`
(`run.sh`, `patch.py`, `probe_cases.inc`). It makes one ASan+UBSan Debug build at e39d4223 in a
fresh checkout and prints `RESULT` lines:

1. Head: `placement_root_records_test` (A1, A2 under ASan) and `placement_root_group_test 0` (A3).
2. P1 (`review_aba`): create `twitter` with attributes, read it (v1), delete it, create it again
   with other attributes (v1 again), then `replace_attributes(twitter, 1, ...)` with the version
   read from the deleted index. Expected to FAIL P1a and P1b, which demonstrates F1.
3. P4: `root_group_test 6 1` with half the minority-loss schedules' creates carrying 1 to 3000
   bytes of attributes (format 2) through minority loss, power cuts and restarts. The existing
   oracle requires every survivor to hold each acknowledged record, the survivors to agree, and
   each survivor to equal a replay of its log. Expected to pass.
4. M2: `replace_attributes`' put with no expected version, so apply checks nothing. Expected to be
   killed by "the second is refused at apply".

Answers to the lead's questions:

1. **Encoding.** `encode` writes format 1 when the attributes are empty and format 2 otherwise
   (`records.hh:338`, `:351`). The decoder refuses format 2 with empty attributes (`:388`),
   format 1 with bytes after the shards (`r.end()`), and any format other than 1 or 2 with
   `corrupt_record` "unknown format" (`:357`). So no record has two encodings. The length is
   shortest-form LEB128, checked as `n > left()` before `substr` (`:219-223`, no overflow), so
   truncation cannot read past the end. The A2 test copies every prefix into an exact-size heap
   buffer, so ASan would catch an over-read, and XORs every byte of a 51-byte record with 1..255,
   asserting refusal or a canonical re-encode. That is exhaustive over single-byte corruption of
   one record, not over all inputs; the fuzzer covers the rest, except that its corpus has no
   format-2 seed (F4).
2. **Compare-and-set.** Prepare checks `read_version` against the view, which includes the
   leader's pending commands. The put carries `expected = cur->version`, which equals
   `read_version`, and `index_apply.hh:473` refuses a mismatch at apply with the version it
   found. The "two commands prepared from one view" case proves it with values (`current_version
   == v0 + 3`), and M2 checks that this case kills the condition. A refusal names the current
   version, and 0 for an absent path (tested). With `leader_chose = false`, an apply-time conflict
   is answered to the caller. Even if it were re-prepared, prepare re-checks the caller's
   `read_version` and refuses, so no silent apply is possible either way.
3. **Repair and attributes.** `replace_namespace` copies `cur->record.attributes` at prepare
   (`root.hh:294`) and is `leader_chose`, so if it loses a race with an attributes replace it is
   re-prepared and copies the new attributes. If an attributes replace loses to a repair, its
   caller hears `version_conflict`. Every put bumps the version (`exists ? current + 1 : 1`).
   `set_rf` and the other repair paths go through `replace_namespace` (`repair.hh:51`, `:78`).
   The test covers repair after replace in sequence, not the apply-time race (F3).
4. **Replay.** The attributes case ends with "the root's records equal a replay of its log", and
   P4 runs format-2 records through loss and restart (pending). strata stores the record as an
   opaque stored value, so a group snapshot ships the same bytes whatever the format.
5. **Consumer.** See F1 (a version-keyed cache and the compare-and-set both break across a
   delete and a create) and F5 (size).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | The compare-and-set has an ABA across a delete and a create of one path. A path created again restarts its record's version at 1, because a put on a deleted key starts at 1. So `(path, version)` names two different attribute strings, and a `replace_attributes` at a version read from the deleted index applies to the new index. For Xapiand: a node reads `twitter`'s schema at v1 and adds a field. Meanwhile `twitter` is deleted and created again with another schema. The stale replace overwrites the new index's schema with the old schema plus the field. A cache keyed by `(path, version)`, as the quest's consumer would key it, serves the deleted index's schema. The quest's own contract ("applies only when the record's version is the one the caller read") does not hold as a compare-and-set. | `include/strata/core/index_apply.hh:504` (`exists ? current + 1 : 1`), `root.hh:105` (the overlay does the same), `root.hh:310`; probe 261208-044928-012aaf P1a/P1b (pending) | Make the condition name the incarnation as well as the version. Options: (a) `replace_attributes` also takes the first shard's group id the caller read and refuses on a mismatch (group ids are never reused, M1), and the doc tells consumers to key caches by `(group, version)`; (b) a namespace incarnation field (for example the groups counter at create) in the record, compared with the version; (c) versions that stay monotonic per key across a delete (a core change, larger). Test: P1's sequence in `root_group_test`'s attributes case, where the stale replace is refused and the new attributes survive, plus a mutant that drops the incarnation check. |
| F2 | no | nit | A prepare-time refusal names the version from the leader's view, which includes pending commands. So a caller can be told v+1 while every replica it reads from still shows v, and its retry at v+1 is then refused naming v until the pending command applies. If that pending command loses its race, v+1 never exists. This converges but can spin. | `root.hh:96-108`, `:310` | The doc's caller loop says "read again"; it could say the version named may be one not yet readable. Or leave it. |
| F3 | no | gap | No test forces the interleaving that R4 relies on: a repair prepared before an attributes replace applies, then applied after it, so that it conflicts, is re-prepared, and keeps the new attributes. The code does this (`leader_chose` plus the copy at prepare), but only the sequential order is tested. | `root_group_test.cc` attributes case ("replace_namespace keeps the attributes" runs after the replaces) | Propose a `replace_namespace` command prepared from a view taken before a `replace_attributes` applies, then submit the repair through the writer and check the final record holds both the repair and the attributes. |
| F4 | no | nit | The fuzz corpus has no format-2 record, so the corpus replay never feeds the format-2 decoder. The doc names the fuzzer's round trip as the one-encoding proof. | `test/placement/root_corpus/` (13 seeds, none starts with namespace format 2) | Add a `namespace-attributes` seed. |
| F5 | no | nit | The attributes have no cap of their own. They are bounded only by the 64 MiB command and stored-record ceiling, and checked only at apply (`decode_command` → `valid_record`), after a consensus placement. `replace_namespace` checks `valid_record` at prepare; `replace_attributes` and `create_namespace` do not. Every index's attributes also live in the one root group's state and snapshot, which matters with many indexes per cluster. | `root.hh:262-279`, `:308-316`, `records.hh:473`, `core/command.hh:51` | For the consumer: Xapiand's fields cap should bound the schema's bytes well below this. For a design or durability lens: the root's total size with many indexes. Optional: run `valid_record` at prepare for symmetry. |

## Not run

- Probe job 261208-044928-012aaf was queued when I wrote this and its result is pending. F1 stands on
  `index_apply.hh:504` and `root.hh:105` either way; P1 is its demonstration, and P4 and M2 confirm
  questions 4 and 2.
- No snapshot install to a new replica with format-2 records. The argument is that the bytes are
  opaque stored values; P4 covers journal replay and restart only.
- Other platforms, TSan, and the full suite: CI's and the build-test gate's.
- I did not check Xapiand's consumer side (the cluster quest), only what it would rely on here.
