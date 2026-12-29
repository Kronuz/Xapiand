# deferred-red-cluster: Master's deferred checks green after cluster: FreeBSD as root, arm64 census

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status deferred-red-cluster`.

## Outcome

Master's two deferred workflows (D166), which cluster never ran before landing, are green again at
the cluster merge's successor. FreeBSD run 49899764934 (attempt 2) built and failed 48 of 235 tests:
the VM runs ctest as root and xapiand refuses root without `--uid` ("Can't run as root without the
--uid switch", src/main.cc:519), so every test that spawns the server fails (cluster_process_*,
cluster_parity_*, cluster_server_joincap, test_node's process cases, and others listed in the log).
The repository's pattern for this is in tests/test_index_delete_http.py:38-44: under euid 0 the
spawned server runs `--uid`/`--gid` of `nobody` in a directory `nobody` owns. arm64 run 49899765073
failed one gate row, `t1_census` (harness/gate7c_rows.sh:85): the loaded node's thread census holds
a thread outside `ALLOW` (gate7c_rows.sh:30), most likely one cluster added. Attempt 1 of the FreeBSD
run also had the VM's compiler killed (exit 137) on tests/test_pool.cc; attempt 2 built it.

## Acceptance criteria

- A1 Every test that spawns xapiand runs under euid 0 the way test_index_delete_http.py does, one
  shared helper, not a copy per test: a job tagged `--for A1` runs the affected tests as root is
  impossible on this host, so the job runs them normally (no regression) and the journal names each
  spawn site changed, by `file:line`, with a grep showing no spawn site left without the helper.
- A2 [artifact] The census offender is named by evidence (a census run on Linux or the code that starts the
  thread, `file:line`), and the thread is either removed, folded into an existing named pool, or
  named. Widening `ALLOW` is a gate change and goes to the lead with the evidence, not into the
  branch. Evidence: the naming commit on master (D217), quoted from `src/cluster/node.cc` and
  `src/cluster/control.cc`.
- A3 [ci] After landing, FreeBSD and arm64 are green on master (`campaign verify deferred-red-cluster
  --deferred`, or the workflows' master runs), and the regular CI is green at the landed commit.

## Contracts

None: tests and harness only, plus at most a thread name in src for A2 (the lead widens the set).

## Decisions

- Lead (2026-12-16): fix forward, not revert; cluster's own checks were green, these are its first
  runs of the master-only deferred workflows.

## May land early

The A1 helper and its call sites, before A2.
