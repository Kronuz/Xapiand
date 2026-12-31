# umask-state-dirs: a node starts under any umask: its state directories are private

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status umask-state-dirs`.

## Outcome

A node starts under any umask. Today a node started under umask 002 (Ubuntu's default for users) exits 78 at once:
xapiand creates its state directories (`.xapiand`, `groups`, `root`, `groups.replicas`) with umask-derived modes,
and completion's PosixIO (`completion/posix.h:646`, `shared_writable = st_mode & 0022`) refuses a group-writable
journal directory with "journal directory requires exclusive ownership". Found by cluster-gate on the VMs (probe
261230-132355-72ac60, node1/node.log: 7 launches, 7 exits; reproduced on the host: umask 022 starts, umask 002 exits
78). The library's refusal is right and stays; xapiand makes what it creates private.

## Acceptance criteria

- A1 A node started under umask 002 (and 000) starts, serves, and stops 0: a test that runs xapiand under that
  umask, failing without the fix (a FAIL line).
- A2 Every directory and file the node creates under its data directory has no group or other write bit, whatever
  the umask: the test walks the data directory after a start, a PUT and a stop, and checks each mode.
- A3 A root journal directory (`.xapiand/root`) the user made group-writable is still refused with the library's
  message and exit 78, and its mode is left as the user set it (the refusal is not widened): a test with a
  fails-without where the root's journal accepts shared directories.
- A4 [ci] CI green at the landed commit (build-test is CI's).

## Contracts

Modes of files xapiand creates in its data directory: no group or other write bit. Directories the user creates
are theirs and are not chmod-ed.

## Decisions

The lead: one mechanism at one place in src/main.cc, before anything is created (for example the process umask
gains 022 at startup, or one helper every creation goes through if a umask cannot cover a path); no per-site
`mkdir` modes spread over the tree, no `allow_shared_directory`. If a umask change reaches files that must stay
group-readable or writable for a documented reason, write it under Blocked on.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high).
