# master-rows-red: journal

State: ready for review at 60e80dc02 (D237: freebsd.yml's .pkg ninja calls run -j 4; master merged at bf2e5c71b); A3 waits on CI here and the FreeBSD dispatch at this head (lead)
Quest: .campaign/xapiand/quests/master-rows-red.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- 2026-12-24 lead's message (file set: stored_stream.sh, flakes.md): stored_stream fix and its local
  with/without check done; flakes entry written; lsof and ALLOW left untouched as directed.

- 2026-12-24 A1: attributed every red row from `gh run list --branch master` and each run's failed log;
  wrote docs/dev/platform-rows-red.md. One fact reproduced locally (a left upload's volume goes at the next
  committed write) with Xapiand:c07956382's Release binary copied to .scratch, under `quiet light`.

## Next
- Lead, 2026-12-24: D225 (owner): ALLOW admits Xapiand:T, committed by the lead in harness/gate7c_rows.sh.

1. DONE: cluster-flakes landed with the `sockets()` sockstat branch (Xapiand:8168a082f); 17cb50970 adds its
   parsing as sockstat_rows/sockstat_ports with check_sockstat_parse (captured sample), run first by test_single.
   Local: standalone parse check passes; cluster_process_single/_tokens/_removed ctest job (A2) + suite queued.
   Then push, dispatch freebsd.yml and arm64 at the head, record run ids.
2. On the owner's yes: `Xapiand:T` in `ALLOW`, `harness/gate7c_rows.sh:31` (t1_census).
3. Then A3: the landing's master runs of arm64 and FreeBSD.

## Blocked on
- Lead, 2026-12-27: answered. D237 (owner): -j 4 on the .pkg job's two ninja calls, 60e80dc02. Next: dispatch freebsd.yml at this head for A3.
- Lead, 2026-12-24: A3's FreeBSD dispatch (run 51713803149) fails three times out of memory in the .pkg job: the compiler is killed (code 137) on src/cluster/membership_root.cc, because that job runs `ninja -C build` at ninja's default parallelism (freebsd.yml:137) while the test job's `--parallel 4` builds the same tree fine (master run 51713171756 at b2c81b478: the three lsof rows pass, 290 of 291, the one failure the known seed-rejoin flake). The fix is `-j 4` on that job's ninja: a workflow change, waiting on the owner's yes.

The cluster-flakes landing (test_cluster_process.py); the owner (ALLOW, a D217-class gate change).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | `docs/dev/platform-rows-red.md` (runs and log lines cited per row) |
| A2 | t2_stored_asan: `harness/stored_stream.sh` makes a committed write to the leaver's id before counting; local, `quiet light`, Release binary at strata:153f0d02 (master's pin, Xapiand:c07956382's build): fixed script passes (7 volumes), master's script fails `volumes 7 -> 8, GET 200`, the CI line. t10_lua: `docs/dev/flakes.md` entry (lead msg: no harness change). lsof and ALLOW: pending (Blocked on) |
| A3 | dispatched at dd713e0c5: FreeBSD run 51713803149 (builds only), arm64 run 51713809267; the rows' proof is the landing's master run |

Also examined, out of scope: arm64 ctest single-run failures cluster_process_admission (run 51233168105,
Xapiand:1ea51227f) and cluster_server_root_leave (run 51488494689, Xapiand:5bb1d531a); FreeBSD run 49899764934
(Xapiand:04ccb164d, root refusal, fixed at Xapiand:4a96ee389) and 49946172414 (build killed, ssh 137); info row
t2_restore_stream_asan exit 1 in 51197208722..51358162826 (no tail printed).

## Result

A1 written: docs/dev/platform-rows-red.md. A2 so far: harness/stored_stream.sh drives the checkpoint that
unlinks a left upload's volume; docs/dev/flakes.md records the t10_lua miss.

## Rulings I made

- t10_lua classed as runner noise, not product: one run over by 1.6 ms, six later runs pass at the same code.
- The lsof EACCES is classed runner (no lsof in the VM), met by a harness assuming lsof off Linux; the
  /root/bin PATH entry explains EACCES over ENOENT (CPython reports the first non-ENOENT exec error).
- Session title: launched as a subagent, not a titled session.
