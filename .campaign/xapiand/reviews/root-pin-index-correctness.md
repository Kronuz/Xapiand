# root-pin-index review: correctness

Commit: a05d5aae2
Verdict: CHANGES
Date: 2026-12-24

One reviewer covers this quest and root-pin-aliases (strata:956915bb, the same change as the pinned
strata:b3c20365). Two blocking findings on that side, strata F1 and F2 in
`root-pin-aliases-correctness.md`, hold this quest too: it lands after that one and repins. The
branch head 56a940950 adds only the journal to a05d5aae2 (`git diff a05d5aae2 -- src tests
CMakeLists.txt` is empty).

## Evidence I relied on

None passed yet. When I wrote this, A1 155f6f, the model ad7e90, the four mutants (0f841b, 9025fa,
324185, ca6091), the suite c56231 and A3's after-run 08db89 were queued, and A3's before-run 52bf7a
was running. I read the mutant commits (refs/mutants/root-pin-index/{record,admit,retired,erase}).
Each drops one command's alias writes or `index_into`'s erase loop. That is what A2's
`identical()` after every command must catch.

## What I checked myself

Scripts are under `.scratch/xapiand/review-root-pin-index-correctness/` in the home checkout. I
built in the worktree's `.scratch/review-build` (quiet light, -G Ninja, Release, `probe.cmake` via
CMAKE_PROJECT_xapiand_INCLUDE). `probe.sh build|run`. `probe.cc` reuses test_root_pin_index.cc's
fixtures. Its run printed `probes: ok`:

- R1, the ruling's first exemption. A node re-records its own pin and name, with a new address and
  its name in other case. The command is prepared with no alias write, applies, and leaves
  index == rebuild. A renewal under its own pin answers node 2.
- R2, the second exemption. A retired node's name is taken by a rename, by a new record at its own
  id and (freed by a rename) by a join. Each applies and leaves index == rebuild. A retired node's
  pin stays held (`version_conflict`).
- O1, the leader's pending overlay, which the model never exercises. A join prepared over a pending
  rename that frees its name is prepared. When the rename never applies, the join's alias put
  (expected absent) conflicts at apply and the index is unchanged. A second join under a pending
  join's name hears `name`. A second join with a pending join's pin answers the pending node.
- L1: a 64 KiB name is admitted and indexed. `max_alias` = 4,294,967,294 bytes.
- U1, a root written before the index (INFO, below). A renewal under an unindexed pin is admitted
  as a new node, and a join under an unindexed name is admitted.
- `xapiand_cluster_test_root_pin_index model 7 10000` and `commands` (quiet light): OK, 2,422 of
  10,000 applied, 1,007 aliases.
- duplicate-boot-clock: job 261224-000120-a02707 (`dbc.sh`). It merges quest/xapiand/duplicate-boot-clock
  (b5b4aa14a; `git merge-tree` is clean, and the file sets are disjoint), then runs the membership
  (duplicate, hello, cold, retry, admission), node, server (root, join, joincap, first_token,
  root_leave, departure_voters) and pin-index tests. It was queued at review time. By reading:
  its change is node-side (`DuplicateClock::ends`, membership_admission.cc:94-107). The root's boot
  path `admit_boot` (membership_root.cc:1028-1057) now writes through `node_into` over its own
  record with its pin and name unchanged, so `index_into` writes no alias. It refuses only if
  another node holds that pin or name, which the identity A2 checks rules out.
- By reading, every node-record writer in src/ (`git grep` for node_key, update_node, add_node,
  remove_node, drain) is covered:
  - `prepare_record`, `prepare_admit`, `prepare_retired` (retire and remove) and `admit_boot` go
    through `node_into`.
  - `sp::drain` (leave) sets `leaving`, which changes no alias.
  - Nothing in Xapiand erases a node record (removal retires it).
  - `prepare_retired`'s `sp::update_node` at :417 runs only when the record is absent, and is
    refused there.
- By reading: `prepare_admit` reads the pin's alias, then the name's (:261, :274). `prepare_record`
  and the boot path read through `index_into` (:146, :158). The scans left are `collect` (:194),
  `usable_without`'s `view::active` (:342) and repair's `nodes_of` (:1125). F1 is about the last two.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | The mechanism note says of the scans left: "None runs per renewal or join". Two run after every renewal and join. `RootRecords::admit` calls `refresh()` whenever the admission names a node, and a renewal names one even though it writes nothing (`skipped`). `refresh` runs `Group::read`, which runs `collect` over every node record on the chore. Its completion runs `repair()`, which runs `nodes_of` over every record. Both are coalesced, one in flight at a time. The quest's outcome ("renewals and joins stop scanning every node record") and A1's journal row rest on that sentence. | membership_root.cc:1624-1631 (refresh on `a.node`), :1313, :743 (`collect` via `read_applied`, on the chore between entries, strata group.hh:404-423), :1322 then :1125 (`nodes_of`); docs/mechanisms/root-pin-index.md "Lookups" | Lead's choice. (a) Refresh only when the admission applied: a renewal changes no record, and admit_boot's own refresh already covers boots. Test: a renewal over N records runs no `collect` (a counter or hook), failing without the fix. (b) Keep the behavior, correct the note and the journal, and name the per-renewal refresh as the O(N) left for cert-ca-replace (F2). | no O(N) per renewal | |
| F2 | no | gap | main | The cost under F1: about 400 ns per record (the quest's own measure) for `collect`, plus `nodes_of`, each on the apply chore, at 100k is about 40 ms per refresh cycle. That cycle repeats for as long as renewals arrive. A3 measures `prepare_admit` alone, so the end-to-end renewal rate at 100k (the design's 111/s floor) is unmeasured. Hunt candidate, or cert-ca-replace's measurement. | membership_root.cc:1627, :743, :1125 (main:1561 has the same refresh) | Measure renewals end to end at 100k in cert-ca-replace, or fix (a) above. | no O(N) per renewal | |
| F3 | no | gap | this branch | Under the duplicate-refusal ruling, a record whose new name another unretired node holds is refused whole. Its new addresses and new pin are not recorded either. `Membership::heard` asks again on every keepalive whose peer differs, which costs a prepare and no consensus write. Owner's call. | membership_root.cc:216-248, membership_node.cc:856-864 | Options: keep it as ruled; record the other fields and keep the old name; or report the collision to the node. Not blocking. | ruling consequences | |
| F4 | no | gap | this branch | A root written before the index (no aliases) silently admits a renewal as a new node with a duplicate pin, and admits a join under a taken name (probe U1). D30 covers it (formats open until release, no backfill), but any development data directory from before the index misbehaves instead of failing. | probe U1; docs/mechanisms/root-pin-index.md "Format" | Optional: the leader refuses to serve a root holding node records and no `A` keys. Or keep it as D30 rules. | upgrade without backfill | |
| F5 | no | nit | this branch | Because `max_alias` is 2^32-2, `index_into`'s length refusal and `prepare_admit`'s "name: longer than ..." are unreachable: names arrive in messages far below 4 GiB. The message also prints `max_alias - 1`. | membership_root.cc:143-145, :296-299; probe L1 | Keep the check as the key-limit guard. Optionally drop the custom message. | | |
| F6 | no | nit | this branch | The model never prepares over pending commands, the view the leader actually uses. Probe O1 covers it. | test_root_pin_index.cc model(); probe O1 | Optional: O1's cases as a `pending` test. | | |

## Not run

- The quest's evidence jobs, all still queued (or running, 52bf7a) at review time. The next round
  reads them, and must show each mutant dying on a FAIL line and A3's bars.
- The duplicate-boot-clock merge job 261224-000120-a02707: queued.
- The cluster process tests (test_cluster_process.py: admission, rejoin, name_recovery): left to
  the suite job c56231.
- A3 on a Linux VM (the journal leaves that to the lead); CI.
