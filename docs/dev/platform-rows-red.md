# Master's red platform rows: arm64 and FreeBSD (2026-12-24)

Attribution of each red row on master's `arm64` and `FreeBSD` workflows, from `gh run list --branch master` and each
run's failed log, at Xapiand:973056022 (run 51612011836 for arm64, 51612011826 for FreeBSD). Line numbers are at
Xapiand:973056022 unless a commit is named.

| Row | Workflow | First red master commit (run) | Cause | Class |
|---|---|---|---|---|
| `t10_lua` | arm64 | Xapiand:19bb39afc (51197208722); not red again in the 6 later runs that reached it | light GET p99 35.1 ms beside the flood against a limit of 33.5 ms, `harness/lua_bounds.py:556,582-583` | runner noise against the row's harness margin |
| `t1_census` | arm64 | Xapiand:d8c7f219c (51216585271); red in every run since | the transition pool's threads `Xapiand:T00..` (`src/database/pool.cc:888`) are outside the census `ALLOW` (`harness/gate7c_rows.sh:31`) | row's harness (its allow list) |
| `t2_stored_asan` | arm64 | Xapiand:d8c7f219c (51216585271); red in every run since | a left upload's volume is unlinked one checkpoint later (strata:74963c8), and the row counts volumes 3 s after the client leaves with no write after it (`harness/stored_stream.sh:83-93`) | row's harness |
| `cluster_process_single`, `_tokens`, `_removed` (ctest) | FreeBSD | Xapiand:3590e8599 (49949176618); the cause landed at Xapiand:4a96ee389, whose run died building | `sockets()` runs `lsof` off Linux (`tests/cluster/test_cluster_process.py:443-444`) as `nobody`; the VM has no `lsof` and root's PATH ends in `/root/bin` | runner (no `lsof`), met by a harness that assumes it; fixed: `sockets()` reads `sockstat` on FreeBSD (Xapiand:8168a082f), its parsing checked from a captured listing (Xapiand:17cb50970) |

## arm64 history

`arm64` ran green through Xapiand:2e1af0004 (run 51152053068). Runs since, newest first:

| Run | Commit | Failed |
|---|---|---|
| 51612011836 | Xapiand:973056022 | `t1_census`, `t2_stored_asan` |
| 51577923898 | Xapiand:e5864abe0 | `t1_census`, `t2_stored_asan` |
| 51488494689 | Xapiand:5bb1d531a | ctest `cluster_server_root_leave` (1 of 279); rows not run |
| 51358162826 | Xapiand:786a85c76 | `t1_census`, `t2_stored_asan` |
| 51298894851 | Xapiand:323a72792 | `t1_census`, `t2_stored_asan` |
| 51247084592 | Xapiand:1f8359a43 | `t1_census`, `t2_stored_asan` |
| 51233168105 | Xapiand:1ea51227f | ctest `cluster_process_admission` (1 of 248); rows not run |
| 51216585271 | Xapiand:d8c7f219c | `t1_census`, `t2_stored_asan` |
| 51197208722 | Xapiand:19bb39afc | `t10_lua` |

The workflow runs `harness/gate7c_rows.sh` on the Release and the ASan+UBSan binaries
(`.github/workflows/arm64.yml:84-92`) after ctest passes. The info row `t2_restore_stream_asan` also exited 1 in runs
51197208722 through 51358162826; info rows gate nothing and print no tail, so its cause is not in these logs.

The two ctest failures stop the step before the rows. They are single-run failures of cluster tests that pass in the
other runs, so they are outside this attribution: `cluster_server_root_leave` belongs to the root-leave work, and
`cluster_process_admission` failed at "Stop 4: the journal host1 checks FAILED".

### t10_lua: the flood row's p99, once

Run 51197208722 at Xapiand:19bb39afc, `t10_lua` (`harness/gate7c_rows.sh:96`):

```
t10_lua| light GET beside 16 clients flooding the per-call cap: n=546 p50=8.18 ms p99=35.05 ms max=300.00 ms; 1646 requests answered, [400]
t10_lua| one flood call alone: 11.2 ms; p99 limit 33.5 ms (3 calls)
t10_lua| FAILED:
t10_lua|   light GET p99 35.1 ms beside the flood (limit 33.5)
```

Every other check of the row passed. The limit is `(FLOOD_STRETCHES + 1) x` the median of nine flood calls timed
alone (`harness/lua_bounds.py:551-556`, `FLOOD_STRETCHES = 2` at `:141`). The p99 of 546 samples is the sixth
slowest. One sample of the flood slice is checked against the limit, and nothing repeats it. The row passed (rc 0) in
all six later runs that reached it, at the same product code (Xapiand:19bb39afc's `src/database/handler.cc` change
is in every one). So this is runner noise at a margin of 1.6 ms, not a regression. A slowdown in the lane would push
the p99 past the limit in every run. The `max=300.00 ms` is one light GET stalled for 300 ms. It does not change the
p99 and does not repeat in the logs. `docs/dev/t10-flood-limit.md` describes what the limit measures.

### t1_census: Xapiand:T, the transition pool

Run 51216585271 at Xapiand:d8c7f219c, and the same line in every run since:

```
t1_census| loaded census {"Xapiand:T": 4, "Xapiand:W": 4, "reactor": 4, "Xapiand:JC": 3, "Xapiand:JL": 2, "iou-wrk": 2, "Xapiand:CS": 1, "Xapiand:CW": 1, "Xapiand:JB": 1, "Xapiand:LOG": 1, "Xapiand:MAIN": 1} total 24 reactors 4
t1_census| FAIL ['offender Xapiand:T']
```

Xapiand:d8c7f219c (the strata-pin-leave-rows landing, commit Xapiand:b42eb1fe1 "Run the catalogs' transitions on
threads of their own") adds a second `WorkPool` that is as wide as the work pool, with no reserve, and names its
threads `T{:02}` (`src/database/pool.cc:884-889`). `set_thread_name` prefixes them with `Xapiand:`, and the census
strips the index (`harness/thread_census.sh`), so they count as `Xapiand:T`. The check
`bad += [f"offender {t}" for t in threads if t not in allow]` (`harness/gate7c_rows.sh:57`) flags any name outside
`ALLOW` (`:31`), and `ALLOW` does not list `Xapiand:T`. At Xapiand:19bb39afc the census passed, and the diff
19bb39afc..d8c7f219c adds this pool and no other thread. The pool is a deliberate product change. Transitions block
their thread until a group's open or close ends, so they stay off the workers (`src/database/pool.h:492-496`). The
row's allow list did not follow it.

D217 made the last `ALLOW` change (`Xapiand:CW`, `Xapiand:CS`, `Xapiand:JB`, `iou-wrk`) as an owner gate decision,
so adding `Xapiand:T` needs the owner's yes.

### t2_stored_asan: a left upload's volume waits for the next checkpoint

Run 51216585271 at Xapiand:d8c7f219c, and the same line in every run since:

```
t2_stored_asan| ok   a big JSON body is a 413: 413
t2_stored_asan| FAIL: a client that left mid-upload: volumes 7 -> 8, GET 200
```

The row (`harness/stored_stream.sh:82-93`) counts `*vol-[0-9]*` files, has a raw client send 20 MiB of a 40 MiB
upload and close, sleeps 3 s, and counts again. The node answers, but the left upload's volume is still on disk.

The node does retire the volume. The abort retires the upload's volume (`src/database/shard_group.cc:316-321`,
`files.retire(volume_name(upload), e.index)`), and the freed hook marks the shard modified so that its commit chore
runs a group checkpoint (`src/database/shard.cc:583-590`, `:799-802`). The same landing bumped strata from
strata:85c64fba to strata:be39b21b, which includes strata:74963c8 "Unlink a retired set file only past a journal
flush". At strata:be39b21b, `unlink_through` stops at the last bundle published before a journal settle
(`include/strata/group/group.hh:2008-2009`, `settle_journal` at `:1558-1561`). So the file goes at the checkpoint
after the one that retired it (strata `docs/mechanisms/group-close.md`, the removals' row 1). The landing's own
comments state this: "it owes a checkpoint; the next write's, or the reopen, unlinks the file" (`src/database/shard.cc:587`).
An idle node therefore keeps the volume until the shard's next write.

A local probe on a Release binary built after Xapiand:d8c7f219c confirms it:

```
before: 1 volumes: up/.__4/strata/app.vol-2
leaver+3s: 2 volumes: up/.__1/strata/app.vol-2 up/.__4/strata/app.vol-2
leaver+13s: 2 volumes: up/.__1/strata/app.vol-2 up/.__4/strata/app.vol-2
small PUT same id 204
after 1 commit: 1 volumes: up/.__4/strata/app.vol-2
```

The binary was Xapiand:c07956382's Release build, run under `quiet light`. One committed write to the same id
removes the volume. The product's claim, that a left upload leaves no volume behind, still holds. The row checks it
before the checkpoint that would remove the volume.

## FreeBSD history

`FreeBSD` ran green through Xapiand:e2ac25970 (run 49514095297, 2026-12-15). Every master run since is red:

| Run | Commit | Failed |
|---|---|---|
| 49899764934 | Xapiand:04ccb164d (cluster landing) | 48 of 235 tests: the servers refused to start as root ("a server on an empty directory answers GET /" failed) |
| 49946172414 | Xapiand:4a96ee389 (deferred-red-cluster: tests run their nodes as `nobody`) | `ssh exited with code 137` during the Release build; no test ran |
| 49949176618 | Xapiand:3590e8599 | `cluster_process_single`, `_tokens`, `_removed`: `PermissionError: 'lsof'` |
| 50009125205 through 51612011826 (all 17 completed runs) | through Xapiand:973056022 | the same three, 3 of 236 to 3 of 285 |

The workflow runs ctest as root in the VM (`.github/workflows/freebsd.yml:80`), under `set -e`. The ctest failure
ends the step, so `gate7c_rows.sh` has not run on FreeBSD since Xapiand:e2ac25970. That commit predates both arm64
row causes above. Once ctest passes, `t1_census` and `t2_stored_asan` are expected to fail on FreeBSD for the same
reasons. Its census reads `procstat -t` names, so it also sees `Xapiand:T`.

### cluster_process_*: lsof as nobody

Run 51612011826, `cluster_process_single` (the other two fail the same way at `:616` and `:1690`):

```
  ok:   it exits 0 on SIGTERM
Traceback (most recent call last):
  File "/home/runner/work/Xapiand/Xapiand/tests/spawn_user.py", line 54, in as_node_user
  File "/home/runner/work/Xapiand/Xapiand/tests/cluster/test_cluster_process.py", line 528, in test_single
    listening, udp = sockets(node.process.pid)
  File "/home/runner/work/Xapiand/Xapiand/tests/cluster/test_cluster_process.py", line 443, in sockets
    out = subprocess.run(
PermissionError: [Errno 13] Permission denied: 'lsof'
```

`sockets()` reads `/proc` on Linux and runs `lsof -nP -a -p PID -i` everywhere else
(`tests/cluster/test_cluster_process.py:417-448`). macOS ships `lsof`. The FreeBSD VM does not: its package list is
`cmake ninja git pkgconf asio bash python3 curl node24 npm-node24` (`.github/workflows/freebsd.yml:71`), and the
FreeBSD base system has no `lsof`. Since Xapiand:4a96ee389, `tests/spawn_user.py:39-64` runs each case as `nobody`
under root and keeps root's environment. Root's PATH there includes `~/bin` (login.conf's default class), that is
`/root/bin`, which `nobody` cannot search. CPython's exec loop reports the first error that is neither ENOENT nor
ENOTDIR, so the missing command shows up as EACCES instead of FileNotFoundError. Either way the cause is the same:
the case needs a socket lister that the VM lacks. The test passes as root on Linux and macOS, and on FreeBSD it has
never reached this check. Before Xapiand:4a96ee389 the servers refused root and the case failed earlier.

## Fixes and the files they need

The quest's file set is `docs/dev/platform-rows-red.md` today. The fixes below need it widened.

1. `t1_census`: add `Xapiand:T` to `ALLOW` in `harness/gate7c_rows.sh:31`. A width check like the `reactor` one,
   with `Xapiand:T` equal to `Xapiand:W`, would keep the census bounding the pool. This is a gate change in the D217
   class and needs the owner's yes. File: `harness/gate7c_rows.sh`.
2. `t2_stored_asan`: after the leaver, send one committed write to the same id (`PUT /up/leaver?commit=true`), then
   count. The row then checks that the volume goes at the next checkpoint, as the mechanism promises. File:
   `harness/stored_stream.sh`. The alternative is a product change in `src/database/shard.cc`: a follow-up
   checkpoint when a freed file is still on disk, so that an idle node also removes it. That is a design choice for
   the lead. It is not needed for the row.
3. `t10_lua`: no product cause. Either record it as a flake (`docs/dev/flakes.md`), or repeat the flood slice and
   fail only when every try exceeds the limit (`harness/lua_bounds.py:551-583`, `docs/dev/t10-flood-limit.md`). The
   repeat changes the row's verdict rule, so it is the lead's call.
4. `cluster_process_*` on FreeBSD: give `sockets()` a FreeBSD branch on the base system's `sockstat` (listening TCP
   ports and UDP sockets of one PID). It runs as `nobody` and checks the same ports and UDP count. File:
   `tests/cluster/test_cluster_process.py`. The other option is to install `lsof` in the VM
   (`.github/workflows/freebsd.yml:71`). That is a workflow change and needs the owner's yes.

   Done: the FreeBSD branch of `sockets()` runs `sockstat -46 -l -P tcp` for the listening ports and `sockstat -46 -P udp`
   for the UDP count of the PID (Xapiand:8168a082f), the same ports and count the `lsof` branch reports; macOS keeps
   `lsof`. The parsing is `sockstat_rows` and `sockstat_ports`, and `test_single` runs `check_sockstat_parse` first, which
   reads a captured listing (tcp4, tcp6 with a colon-bearing host, udp, another PID's rows, unattributed rows) on every
   platform (Xapiand:17cb50970). The FreeBSD runner's own proof is the landing's master run.

None of the recommended fixes edits a workflow file. The FreeBSD rows run only on master pushes (`freebsd.yml:58`),
so the landing's master run is their proof.
