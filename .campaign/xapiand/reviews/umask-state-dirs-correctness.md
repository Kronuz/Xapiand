# umask-state-dirs review: correctness

Commit: Xapiand:a0e5a910035273893782f32c65a41e065b81a3ae
Verdict: APPROVE
Date: 2026-12-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- 261230-152521-6abec1 at 0e71645e5 (code identical to a0e5a9100: only the journal differs): 16 ok
  lines, 0 FAIL. A1 (umask 002 and 000: start, PUT 204, GET 200, SIGTERM exit 0), A2 (103 paths
  walked by mode value, `st_mode & 022` per path, the offenders printed with their mode; EXPECTED
  guards against an empty walk), A3 (user-made 0775 `.xapiand/root` refused with the library's
  message, exit 78, both modes kept 0775).
- Fails-without 261230-152530-000c46 (umask line removed: 8 FAIL lines, the walk naming `.`,
  `.xapiand`, `groups`, `root`, `groups.replicas` at 0775/0777) and 261230-152539-85cd4e (root's
  PosixIO admitting shared directories: the A3 lines fail). Both read from their logs.
- A4: CI at a0e5a9100 was queued when I looked; it is the lead's to see to terminal.

## What I checked myself

Scripts in `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/review-umask-state-dirs-correctness/`.

- Probe 261230-160906-d73f54 (`modes_walk.py`) and 261230-163835-47bdfc (`modes_walk2.py`), at
  a0e5a9100: a node with `--pidfile` and `--logfile` outside its data directory takes a JSON PUT, a
  binary blob PUT (204, GET 200) and a nested index `walk/sub`, then every created path is listed
  with its mode. Under umask 000: 147 paths, 38 directories 0755, one 0700 (`.xapiand/cluster`),
  107 files 0600, `.xapiand/node` 0644; logfile 0644; data directory 0755. Under umask 077: every
  directory 0700, every file 0600 except `.xapiand/node` 0644 (N1); logfile 0600. Covers blobs, a
  nested index, `indexes/.__N/strata` segments, groups and groups.replicas, beyond the test's walk.
- Q1, set first: `src/main.cc:1028` is the first statement after two locals, before
  `parseOptions` (:1040), `detach()`'s fork (:1047), `writepid` (:1050) and the first log handler
  (:1061). Nothing can be created earlier at a path that matters: every creation site in src takes
  its path from `opts` or runs from main (`O_CREAT` sites main.cc:649, :874, manager.cc:624; all
  `create_directories` in src/cluster and src/database), and the census file opens lazily on its
  first line (`src/engine/census.cc:138`). The LOG thread starts on the first queued line
  (logger.cc:1470) and writes only to handlers, none before main.cc:1061, so the momentary
  `umask(0)` in `umask(umask(0) | 022)` reaches no creation.
- Q2, files outside the data directory: pidfile `io::open(..., 0644)` main.cc:649, dump output
  0600 main.cc:874 (probe: 0600 under 022 and 000), logfile `::open(..., 0644)` (logger.cc:705),
  state directory chmod 0700 (src/cluster/server.cc:821), control.sock 0600
  (src/cluster/control.cc:197). None has a group or other write bit, so the umask changes none of
  them. Journal files are fchmod-ed 0600/0640/0644 by completion (pinned c4d6fab, posix.h:473),
  never group-writable. No chmod that widens anything exists in src or in the pinned completion,
  journal, strata, consensus or prospect production code. Group-shared deployments: the umask adds
  only write bits, so group read stays as each site set it; nothing in docs, site docs or contrib
  names a group-writable path. No user-visible behavior narrows beyond the documented census file.
- Q3, which directories the library checks: only `membership_root.cc:642` (`root/records`) and
  `:1286` (`save_incarnation` on the root's `directory_`, callers :1298, :1487) use the library's
  defaults; `engine::strata::posix_io_options()` (src/engine/strata/io_options.h) passes
  `{flush, true, true}` (allow_shared_directory on) for groups, shards and replica lists, and
  `identity_io` (src/cluster/identity.cc:60) likewise. So the A3 test's reading (a 0775
  `.xapiand/root` is refused; a 0775 data directory alone starts) matches the code.
- Q4, children: the only fork is `detach()` (main.cc:630), which must inherit the umask; the
  traceback library's `atos` helper (traceback.cc:115-122) is opt-in, off by default, and creates
  nothing; Lua scripts get no io/os library (src/lua/processor.cc:664). Inheritance is intended.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | The note says every creation goes through the umask and "077 stays 077"; `io::open` fchmods an empty file to its literal mode (`.deps/io-src/io.cc:80-84`), so `.xapiand/node`, the pidfile and the dump output get 0644/0600 whatever the umask. The contract holds (no literal mode has a write bit), but a future `io::open(..., 0664)` would bypass the one mechanism. | probe 261230-163835-47bdfc: `.xapiand/node` 0644 under umask 077 | One sentence in docs/mechanisms/state-directories.md naming `io::open`'s literal modes | creation modes | "" |
| N2 | no | gap | main | `xapiand -D DATA --out F --dump walk` on an existing index hung past 90 s (killed, F created 0600 and empty), identically under umask 022, where the new line is a no-op, and 000. The suite dumps only an absent index (tests/test_clean_close_exit.py:122). Not root-caused; hunt candidate. | probe 261230-163835-47bdfc; first seen as the 120 s timeout in 261230-160906-d73f54 | A hunt row: dump an existing index under the suite | CLI dump | "" |
| N3 | no | gap | this branch | The test's walk covers one JSON PUT on one node; blobs, a nested index and a cluster's replicas are not in it. The mechanism is process-wide and the probe covers blobs and nesting (147 paths), so this is coverage, not a defect. | probe 261230-163835-47bdfc | Optional: a blob PUT in `started_and_private` | creation modes | "" |

## Not run

Linux and FreeBSD (CI's rows); a multi-node cluster's replica directories under umask 002; root
with `--uid/--gid` (the test's root path); `--detach` under umask 002; the dump hang's root cause
(N2).
