# State directories are private

> Status: CURRENT (2026-12-30).

The journal's `PosixIO` (completion, `completion/posix.h`) opens each directory it writes through and refuses one
that another user can write to: a foreign owner or a group or other write bit (`st_mode & 0022`) throws
"journal directory requires exclusive ownership". Xapiand does not widen that refusal (`allow_shared_directory`
stays off); it makes what it creates private instead.

## One umask, set first

`main()` (`src/main.cc`) starts with `umask(umask(0) | 022)`, before options are parsed and before anything is
created. The inherited umask keeps its bits and gains group and other write, so a umask of 002 (Ubuntu's default
for users) or 000 becomes 022, and a stricter one such as 077 stays 077. Every creation in the process goes
through it: `mkdir` and `mkdirs` in `usedir`, `std::filesystem::create_directories` across `src/cluster` and
`src/database`, files opened with `O_CREAT` and `std::ofstream`, and the processes `detach()` forks.

So everything a node makes under its data directory (the data directory itself when the node creates it,
`.xapiand`, `groups`, `root`, `groups.replicas`, an index's `strata`, its volumes and logs) has no group or other
write bit, whatever the umask it was started with. The state directory is made 0700 and `control.sock` 0600 on top
of this (`src/cluster/server.cc`, `src/cluster/control.cc`).

## What it does not touch

- A directory the user made is theirs: nothing chmods it. A data directory created 0775 before the first start is
  refused by the journal as before, with the library's message.
- Files named on the command line already had fixed modes: `--pidfile` and `--logfile` 0644, `--dump`'s output
  0600, so the umask leaves them as they were. `XAPIAND_ENGINE_CENSUS`'s file (a development aid) loses group
  write under a 002 umask.
- Nothing xapiand creates is documented as group-writable, so no path needs a wider mode.

## Tests

`tests/test_umask_http.py` (registered by the `test_*_http.py` glob): under umask 002 and 000 a node creates its
data directory, serves a PUT and a GET, and exits 0 on SIGTERM; every path under the data directory, that
directory included, has no group or other write bit after the stop; a user-made 0775 data directory is refused
with the library's message and keeps its mode.
