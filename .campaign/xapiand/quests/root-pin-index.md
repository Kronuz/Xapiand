# root-pin-index: The root finds a node by its key's pin and by its name in O(log N): renewals and joins stop scanning every node record

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status root-pin-index`.

## Outcome

The root leader's `prepare_admit` (src/cluster/membership_root.cc:189) scans every node record
(`v.scan(sp::nodes_begin(), sp::nodes_end(), ...)`, :196) to find the key's pin and the name's
owner, so a renewal or join costs O(N) and a whole CA replacement O(N^2). Measured (job
261223-213635-0a6916, quiet strict, macOS, cert-ca-replace's bench at Xapiand:84867f733):
p50 363 us at N=1k, 3.2 ms at 10k, 38-41 ms at 100k, 384-431 ns per record: 24-26 renewals a
second at 100k against the design's floor of 111 (docs/design/ca-replace.md, "Renewal rate at the
root leader", item 2). This quest adds the pin-to-node and name-to-node index that design names
(root keys for the pin's 32 bytes and the lowercase name -> node id), written by every command
that writes, renames, re-keys or removes a node record, in the same commit, so `prepare_admit`
and the other lookups that scan for a pin or a name are O(log N). A root recovered from a
snapshot or a journal holds an index identical to one rebuilt from its node records.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 Every lookup by pin or name in src/cluster/membership_root.cc uses the index; no node-record scan remains on the admit, renew or join paths (a scan left for listing is named in the journal). Unit tests in tests/cluster/test_root_pin_index.cc check values after each writing command (admit, renew with a new key, rename, removal, re-join under an old name, a refused duplicate pin): the index's entries equal the ones rebuilt from the node records.
- A2 The index never disagrees with the records: a randomized command sequence (at least 10k commands, seeded, the seed printed) checks index == rebuild after every commit and after a snapshot restore and a journal replay; a mutant that skips one index write (one per writing command) is killed on a FAIL line.
- A3 The cost is flat in N: tests/cluster/test_root_admit_rate.cc (cert-ca-replace's bench moved here) under quiet strict on macOS and on a local Linux VM reports `prepare_admit` p50 at N = 1k, 10k and 100k; the 100k p50 is at most 2x the 1k p50, and 1/p50 at 100k is at least 1,110 a second (10x the floor). Before and after at named commits in docs/perf/root-admit-rate.md.
- A4 [artifact] `docs/mechanisms/root-pin-index.md`: the keys, which commands write them, and the identity with the records.
- A5 The suite passes at the landed code; A6 [ci] CI green.

## Contracts

Provides the root's index keys (a persistent root-state format, open until release). cert-ca-replace lands after this quest and calls the index through `prepare_admit` unchanged in signature.

## Decisions

- Lead, 2026-12-23: ruled a predecessor of cert-ca-replace, as its design's item 2 directs when r at 100k is below 111 a second (measured 24-26). src/cluster/membership_root.* moved here from cert-ca-replace; cert-ca-replace merges main after this lands. tests/cluster/CMakeLists.txt (lent to stop-registry-task) and the key definitions in strata's placement keys, if needed there, are listed in the journal for the lead.

## May land early

None.

## Tasks

One contributor: implementation, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
- Lead, 2026-12-23, on the contributor's question: recording a pin, or an unretired node's name, that another node already holds is refused at the write (before, it was written and admission's scan refused the duplicate later). Accepted: the index makes the uniqueness admission already required structural. The same node re-recording its own pin or name is never refused, and a retired node's name may be taken; the review checks both, and duplicate-boot-clock's admission paths against it.
- Lead, 2026-12-23: the alias family lives in strata (quest root-pin-aliases, strata:10c63236, a cherry-pick of b3c20365); this quest lands after it and repins to strata main. tests/cluster/CMakeLists.txt (lent to stop-registry-task) is returned to the quest that lands second.
- Lead, 2026-12-23, on review F1: fix the cause, not the note. `RootRecords::admit` refreshes only when the admission applied a write; a renewal that wrote nothing runs no `collect` or `nodes_of`, with a test counting the scans per renewal and a mutant. This is the renewal rate's own question (the 111/s floor), so A3's after-run must time a whole renewal at the leader (prepare_admit plus the apply chore's refresh), not `prepare_admit` alone.
