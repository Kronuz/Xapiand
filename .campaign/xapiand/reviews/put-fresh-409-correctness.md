# put-fresh-409 review: correctness

Commit: 2e6ea652ec51604eba06bd3caf217e9e29cf2267
Verdict: APPROVE
Date: 2026-12-31

This review covers only the delta since the approved Xapiand:ba1c1992b: the master merge Xapiand:d4bde5392
(blob-read-at-catchup, reviewed and landed separately) and Xapiand:d688ee8a5, which adds two rows to
harness/async_allowlist.tsv. The earlier rounds at f010e5830 and ba1c1992b (both APPROVE) covered everything else. There
is no blocking finding.

## Evidence I relied on

- The earlier rounds' APPROVEs and the job records they name, for the quest's code. That code is unchanged since then
  (below).
- The jobs queued at this head (the evidence round after blob-read) are the lead's to settle. I relied on none of them.

## What I checked myself

1. Xapiand:d688ee8a5 changes only harness/async_allowlist.tsv, adding exactly two rows. Both are for
   src/server/search_views.cc, kind `sleep`, count 1. The shard_group.cc rows in `git diff ba1c1992b..HEAD` come from
   master through the merge.
2. Each anchor matches exactly one line. `harness/async_check.sh --strict --extern strata=... --list` (run under
   `nice -n 19`; output kept at ~/.scratch/xapiand/review-put-fresh/async_check.out) shows:
   - `co_await engine::sleep_for\(wait\);` allows search_views.cc:1135 only.
   - `co_await engine::sleep_for\(until - now\)` allows search_views.cc:1152 only.
   - `engine::sleep_for\(delay\.second\)`, the existing row, keeps :1290. Neither new anchor matches it, because
     each names its own argument.
   - A grep of src finds each anchored text once, both in search_views.cc.
   - The run reports 612 hits, 0 owed, 0 unclassified.
3. Each row's claim is true of the code:
   - `routed_write_left` (search_views.cc:1128-1138). With XAPIAND_ROUTED_WRITE_LEFT unset, `entries` is empty, so
     `left` is nullopt and it never sleeps. Set, it suspends with `engine::sleep_for`, a timer suspension on the
     host's loop.
   - `relayed_write_delay` (search_views.cc:1140-1158). Unset, it returns before any sleep at :1144-1145. Set, it
     sleeps `min(now + delay, deadline) - now`, so it stays within the write's deadline (`bound_of`). Past the
     deadline it throws busy instead of sleeping on.
4. The merge left the quest's own files untouched. Across the quest's file set (src, tests and docs as listed by
   `campaign status`, plus harness/async_allowlist.tsv), master's side since the merge base Xapiand:5b22c3133 changed
   only async_allowlist.tsv, adding blob-read's two shard_group.cc rows. The merge's diff against its quest parent on
   that set is exactly those two lines, and `git show --remerge-diff d4bde5392` on the set is empty. Since the merge,
   `git diff d4bde5392 HEAD -- src tests harness docs` is only the two new rows.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|

No findings. The earlier nits (N1, the request-deadline.md wording about a late body end, which applies only to a
buffered body; N2, the parity tests' 503 that cannot be told from a busy one) stand as non-blocking notes from the
ba1c1992b round.

## Not run

No build or test job was run; the evidence round at this head is the lead's. CI's async_check job itself was not
waited on; its local equivalent (the `--strict --list` run above) is clean. I am a subagent, not a titled session.
