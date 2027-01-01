# blob-get-after-relaunch: A GET after a kill9 relaunch never answers 500 on a journal file

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status blob-get-after-relaunch`.

## Outcome

A GET on a blob (the cluster gate's `prefix` GET of `gate_blobs/b3`) at a node 0.5 to 4 s after its kill9
relaunch answers the stored bytes, or a retryable 503 while the shard catches up, never a 500. Finding F10 of the
cluster gate (docs/gates/cluster-release.md; kill9 seeds 1 and 14 at Xapiand:b2ad6664e, the correctness re-check
C9): the node logs "unhandled exception in GET /gate_blobs/b3" with completion's "journal file requires
exclusive ownership and a singly linked regular inode" (completion include/completion/posix.h:117-121,
`validate_file`: not a regular file, another owner, nlink != 1, or group/other writable). A 500 on a read of
acknowledged data breaks a release criterion (D247).

## Acceptance criteria

- A1 [artifact] The cause, with numbers: which journal file fails `validate_file` and which of its four
  conditions, what state the kill9 leaves it in, which code path opens it on the GET, and why the open is reached
  before the shard's recovery settles; `file:line` for each, in the journal; a how-it-works note in
  docs/mechanisms if the mechanism is not obvious from the code.
- A2 A test that reproduces the cut (the file in the state A1 names, or a kill at the window the gate hit) and
  shows the GET answers the bytes or 503, never 500; it fails without the fix (a job tagged `--for A2`, with a
  `--fails-without` at a mutant).
- A3 No acknowledged blob is lost or answered wrong across kill9: the gate's kill9 tier seeds 1 and 14 (the
  ones that hit F10) pass at the fix, on cluster-gate's harness (`--ref GATE` until it lands).
- A4 If the fix belongs in completion (a library, its own repository), the finding goes to its lead with
  `campaign message` and the Xapiand side maps the error to a retryable answer meanwhile; the journal says which.
- A5 [ci] CI green at the landed commit, every platform.

## Contracts

None changed. Consumes completion's journal files (posix.h `validate_file`).

## Decisions

- D247 (owner): a failure breaking a release criterion is release work. The cluster-gate architecture review
  (Xapiand:a6bd25bbb) splits F10 here.
- File set: the lead's guess before the root cause. The contributor names any file outside it under "Blocked
  on"; the lead widens the set.

- Lead, on the cause (journal A1: install activation renames ia.vol-1 over app.vol-1 between completion's
  openat and validate_file's fstat; nlink 0 on the old inode): one mechanism, in completion. completion:40da064
  (Detent, msg-1706) reopens a name whose opened inode shows nlink 0 (16 reopens, 65.5 ms) and then throws
  std::system_error(ENOENT, "the name kept moving"). Xapiand bumps its completion pin to it and maps that error
  to a retryable 503 at the read; no reopen of its own. The file set gains CMakeLists.txt (the pin) and
  src/database/shard_group.cc/.h once their holders land.

- Lead, on review F1 (2027-01-01): a lost volume must not answer 503 forever. Completion's give-up gets its own
  errno (ESTALE asked of Detent, msg to detent); Xapiand maps only that to 503 and keeps ENOENT (an absent
  volume) on its logged 500. Fallback if completion declines: the same split by the errno completion chooses.

## May land early

None.

## Tasks

None: one contributor (implementation, strong tier, high effort), root cause first.
