# stale-journal-refusal: A stale journal's refusal names the stale journal, not the pre-D2 layout

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status stale-journal-refusal`.

## Outcome

A node whose group journal is stale (restored from an older copy of `.xapiand/groups`) refuses to start with a
message that names what it found and the remedy for it. Today the `group_fenced` handler at
src/cluster/membership_root.cc:1307-1313 tests `groups_.holds(Groups::legacy_root_group)`, which every current data
directory with an index satisfies (an index is group 1), so a stale journal is refused with the pre-D2 layout text
and its DUMP/RESTORE remedy. Found by cluster-gate (F3, the A13 stale-journal probe, gate_stalejournal_probe.py at
Xapiand:2be9db932). The refusal itself is right and stays: the node exits 65 and no index file changes.

## Acceptance criteria

- A1 The legacy-layout message only for a directory that really holds the pre-D2 layout (the root's records at
  group 1 with no row for group 0, or whatever test tells the two apart exactly), and a stale journal refused with
  its own message: a test for each, failing without the fix (a FAIL line).
- A2 The stale-journal probe at the head: exit 65, every file outside the journal byte-equal, the new message.
- A3 [ci] CI green at the landed commit (build-test is CI's).

## Contracts

The refusal's text and exit status (65) are user-visible; the status stays.

## Decisions

The lead: wording only plus the test that tells the two cases apart; no change to what is refused.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Sonnet or Opus, medium).
