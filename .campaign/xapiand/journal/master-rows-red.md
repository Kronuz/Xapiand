# master-rows-red: journal

State: blocked on lead: file set for the fixes
Quest: .campaign/xapiand/quests/master-rows-red.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- 2026-12-24 A1: attributed every red row from `gh run list --branch master` and each run's failed log;
  wrote docs/dev/platform-rows-red.md. One fact reproduced locally (a left upload's volume goes at the next
  committed write) with Xapiand:c07956382's Release binary copied to .scratch, under `quiet light`.

## Next

1. Lead widens the file set for the fixes (A2). Files per row:
   - t1_census (harness: ALLOW lacks Xapiand:T, the transition pool of Xapiand:d8c7f219c):
     `harness/gate7c_rows.sh`. Gate change in D217's class: needs the owner's yes.
   - t2_stored_asan (harness: strata:74963c8 unlinks a retired volume one checkpoint later; the row counts
     with no write after the leaver): `harness/stored_stream.sh`. Optional product alternative
     `src/database/shard.cc` (a follow-up checkpoint for an idle node), lead's design call.
   - t10_lua (runner noise, p99 35.1 vs 33.5 ms once, passed 6 runs since): record in `docs/dev/flakes.md`,
     or repeat the flood slice in `harness/lua_bounds.py` (+ `docs/dev/t10-flood-limit.md`); lead's call.
   - FreeBSD cluster_process_single/_tokens/_removed (runner has no lsof; nobody gets EACCES from root's
     /root/bin on PATH): `tests/cluster/test_cluster_process.py` (sockets(): FreeBSD branch on base `sockstat`).
     Not recommended: `pkg install lsof` in `.github/workflows/freebsd.yml:71`, a workflow change (owner's yes).
   - FreeBSD's rows have not run since Xapiand:e2ac25970: after the lsof fix, expect t1_census and
     t2_stored_asan there too; fixes 1-2 cover them.
2. Then implement A2 in the widened set, one targeted test per fix.

## Blocked on

Lead: the file set for the fixes (Next 1). Owner (through the lead): the ALLOW addition of Xapiand:T.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | `docs/dev/platform-rows-red.md` (runs and log lines cited per row) |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |

Also examined, out of scope: arm64 ctest single-run failures cluster_process_admission (run 51233168105,
Xapiand:1ea51227f) and cluster_server_root_leave (run 51488494689, Xapiand:5bb1d531a); FreeBSD run 49899764934
(Xapiand:04ccb164d, root refusal, fixed at Xapiand:4a96ee389) and 49946172414 (build killed, ssh 137); info row
t2_restore_stream_asan exit 1 in 51197208722..51358162826 (no tail printed).

## Result

A1 written: docs/dev/platform-rows-red.md. No code changed.

## Rulings I made

- t10_lua classed as runner noise, not product: one run over by 1.6 ms, six later runs pass at the same code.
- The lsof EACCES is classed runner (no lsof in the VM), met by a harness assuming lsof off Linux; the
  /root/bin PATH entry explains EACCES over ENOENT (CPython reports the first non-ENOENT exec error).
- Session title: launched as a subagent, not a titled session.
