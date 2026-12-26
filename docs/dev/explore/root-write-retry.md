# A root write's non-answer under suite load

Question (docs/dev/explore/loaded-suite-flakes.md item 5 and its table row N1; hunt rows "cluster_parity_delete_writers"
and "Cluster tests fail only inside a loaded suite"): under suite load, cluster_parity_delete_leader_down, _writers,
_removed and _twice get a DELETE answered 503 "The root did not answer the delete" in 0.4-5.5 s, inside the 8 s
budget. Why does a root write come back without an answer, and what single change makes the DELETE land, or answer a
truthful outcome, within its deadline?

## Answer

The cause N1 names is fixed on master already: root-write-not-leader (landed at Xapiand:5bb1d531a, 2026-12-23) answers
a root write refused before it was proposed as `unplaced`, serves it as `not_leader`, and the coordinator asks again.
Every DELETE 503 in the flakes note's table came from a job at a commit without that landing (c17166, 0d1457, 0aa6e6,
0bfcc8, 0f27b1, fbc84a; 0aa6e6 was root-write-not-leader's own fix round 1, the delete_twice regression its round 2
fixed). The lines the note cites (`serve` at shard_map.cc:415, membership_root.cc:710-714) are the code before that
landing (Xapiand:59a2e9705); at the note's own E1 commit 65772c6ae, shard_map.cc:415 is in `again`.

The job logs agree. Of 109 suites since 12-10 that ran the four cases at a commit without root-write-not-leader, 8
logged the DELETE 503; of 63 at a commit with it, none did. At the old rate, 0 of 63 has a chance under 1%.

What master still answers as 503 is one outcome: a tombstone write that was proposed and whose outcome the root
cannot read back, `unknown`. index_delete answers it at once (src/database/index_delete.cc:751-753), though the
tombstone is a compare-and-set at the stamp read, so it can be read and, if absent, sent again. The prototype does
that (Xapiand:5a959dc24, one function). Under the suite load the reproduction saw no DELETE 503 at master in 48 rounds (26 traced: no
unknown outcome came; 22 more at about twice the load); the prototype's loaded run passed the four cases in 15 of 15 rounds with no
DELETE 503; the control at master before root-write-not-leader timed out before it reported. With an unknown answer injected into each delete's first send, master
failed 48 of 48 case runs with the 503 and the prototype passed 48 of 48.

The fix changes no consensus or cluster wire message and no message's meaning: it is local to the coordinator's
`index_delete::run`, reading with the existing placement `record` op and sending the existing `attributes` op again.

## The DELETE's path

1. `delete_database_view` (src/server/search_views.cc:1907) calls `index_delete::run` with the request's bound,
   8 s from arrival (`request_budget`, src/cluster/deadline.h:42).
2. `run` (src/database/index_delete.cc:721-761) reads the record at the root leader (`Server::read`, the placement
   `record` op), then writes the tombstone with `Server::replace_attributes` (src/cluster/server.cc:837-843) at the
   stamp it read, then nudges the holders.
3. `ShardMap::replace_attributes` (src/cluster/shard_map.cc:607-627) sends the `attributes` op through `lookup_until`
   to the deadline: at the leader itself (`lookup_from`'s leader branch, :379-393) or by `ask` (:429-461), one ask
   bounded by `ask_bound`, 2 s (:286, :434).
4. At the leader, `serve` (:466-505) runs `answer` (:211-280), which calls `RootRecords::replace_attributes`
   (src/cluster/membership_root.cc:1514-1524), run on the root group's loop by `RootRecords::run` (:1478-1495), into
   `Group::replace_attributes` (:938-967): `submit` (:766-789) proposes the command, and the answer is read back from
   the records.

## Every outcome of the tombstone write

| Outcome | Made at | Answered to the coordinator as | Asked again on master | Safe to send again |
|---|---|---|---|---|
| applied | `submit` accepted (membership_root.cc:781), read back (:956-958) | the record | no need | - |
| conflict | refused at prepare or apply, the record read at another stamp (:959-962) | the record, `conflict` | yes: `run` reads again (index_delete.cc:754-756) | yes, at the new stamp |
| unplaced: refused before proposing | `cs::rejected` (:784); no placement and no reply (`placed`, :1170-1171); a refusal against this leader's write in flight, still at the stamp (:966) | `not_leader` (shard_map.cc:488-493) | yes (`again_after`, :308; leader branch, :388) | yes: nothing of it can commit |
| ask failed before the server ran it | `expired`, `not_connected`, `not_processed`, `overloaded`, `not_leader` | no answer | yes (`again_after`, :299-308) | yes |
| unknown: proposed, not read back | `submit` failed after a placement or a reply that did not accept (:781), and the read at the leader is unknown or still at the stamp (:966) | `Status::unavailable` (shard_map.cc:494-497) | no | only as a compare-and-set, or after reading the outcome |
| unknown: the ask's outcome lost | `timed_out` past the 2 s `ask_bound`, `aborted`, `handler_failed` (rpc.h:96-105) | no answer | no | the same |
| unknown: the deadline | `again` gives up (shard_map.cc:410-414), or the node quiesces (:362-368) | no answer | no | the request is over |
| unknown, though nothing was proposed | the root group closed or its task threw (`RootRecords::run`, membership_root.cc:1479-1481, :1487); `root()` unknown (server.cc:839-840) | no answer | no | yes, but answered unknown |

`run` answers the last four rows with `unanswered`, 503 "The root did not answer the delete (its outcome is unknown: a
retry deletes it or finds it deleted)" (index_delete.cc:751-753). Its message names the remedy a client would apply.

The tombstone write is idempotent by construction: `replace_attributes` replaces the record only at the stamp
(group and version) the delete read, and versions only grow. A second send after an unknown one applies only if the
first did not; if the first commits later, it is refused at its apply, since the version moved. A read at the leader
(`index_at` through `read_applied`, a read index) after an unknown send sees the first if it committed: a tombstone,
or no record once every holder acked.

## Reproduction

Both jobs run E1's set from the flakes note (the date tests, cluster_process single, admission and schema_deadline,
cluster_parity delete_down and delete_leader_down, cluster_root_close_in_flight) plus cluster_parity delete_writers,
delete_removed and delete_twice: 11 cases at `ctest -j4` in rounds for 24 minutes, beside E1's load (4 busy loops, the
stall probe, the fresh-node open probe), at `light`, `--cpus 4`. Every root write step is traced to a file by an
env switch (`XAPIAND_ROOT_WRITE_TRACE`, src/cluster/root_write_trace.h, at Xapiand:92d1040b6): the delete's read and
answer, the shard map's leader branch, ask and give-up, the root's submit and read-back. The scripts are under
`~/.scratch/xapiand/root-write-retry/` (`run_r.sh`, `load.py`, `opener.py`; `fault_job.sh` below).

| | R0 master (+trace) | R0b master, untraced | R1 prototype (+trace) | P0 control: master before root-write-not-leader |
|---|---|---|---|---|
| commit | Xapiand:92d1040b6 | Xapiand:4ce0082dc (master's code at 0919d49de) | Xapiand:5a959dc24 | Xapiand:59a2e9705, untraced |
| job | 261225-224256-0f7ead | 261225-224447-5a5a22 | 261225-235558-bf6be4 | 261225-231227-cfca26 (timed out, exit 124) |
| rounds | 26 | 22 | 15 | - |
| the four delete cases | 26 of 26 each | 22 of 22 each | 15 of 15 each | - |
| DELETE 503 "did not answer the delete" | 0 | 0 | 0 | - |
| other failures | cluster_root_close_in_flight 2 of 26 (node3's teardown deadline lines, the flakes note's H3) | cluster_root_close_in_flight 1 of 22 | cluster_process_schema_deadline 2 of 15 (503 at the record read, the flakes note's H3) | - |
| coordinator deletes traced; tombstone answers applied, conflict, unknown | 257; 208, 23, 0 | - | not tallied (raw trace totals in the job log) | - |
| asks answered `not_leader` and asked again (delete paths) | 27 (1 after the redirect) | - | 25 | - |
| leader-branch writes refused unplaced and asked again | 5 | - | 7 | - |
| refusals against a write in flight, answered unplaced (`at_stamp=1`) | 21 (c5 9, x5 8, w5 3, l5 1) | - | 14 | - |
| tombstone answer time p50, p99, max | 5 ms, 2.2 s, 2.3 s | - | not tallied | - |
| load (1 min) median, max; worst sleep lateness, barrier sync | 9.7, 22.8; 28 ms, 437 ms | 20.5, 55.1; 39 ms, 214 ms | 17.4, 60.1; 41 ms, 147 ms | - |
| open probe: runs, first PUT over 2 s, 503s, max | 327, 7, 0, 2.52 s | 264, 21, 0, 3.56 s | 148, 66, 6 non-2xx, 11.59 s | - |

R0b was submitted as R1 with `--commit HEAD`, which resolved in the home checkout (master), not the worktree: it is
a second master run, untraced, at about twice R0's load (other jobs ran beside it). R1 was submitted again at the
prototype's commit. R1 ran beside four check suites (load up to 60), so its open probe is slower than R0's; its
delete cases still passed every round. P0 reached its job deadline (exit 124) before it reported, so the control
column stays empty; the 109-suite count above is the before-and-after evidence instead.

At master under this load, the unknown outcome never came: every tombstone write that was not applied was a conflict
(23, the delete_twice race) or was asked again as unplaced. The 21 refusals against a write in flight are
root-write-not-leader's round 2 path (5 of them at the leader itself, the rest served as `not_leader`); before it, each
was an unknown answer, which `run` answers 503.
The 26 give-ups are cluster_process_schema_deadline's own writes to d0 and d1, whose deadline the case sets short
on purpose.

## The prototype

Xapiand:5a959dc24 changes `index_delete::run` only. A tombstone write answered unknown marks the delete `sent` and
reads the record again within the request's bound, instead of answering 503:

1. A tombstone, or no record: deleted, by this delete or a concurrent one. The holders are nudged, and it answers 204.
2. The record at the same stamp, no tombstone: the first send did not commit by that read, so the tombstone is sent
   again at the same stamp; at most one of the two applies.
3. Another stamp: sent at the new stamp, as a conflict is today.
4. The read itself unknown (the deadline passed): 503 with the outcome-unknown text, as today.

Two concurrent deletes can then both answer 204, which delete_twice accepts and HTTP's DELETE allows.

An unknown outcome is rare under the reproduction's load, so the mechanism is also driven directly: a probe
(`XAPIAND_ROOT_WRITE_FAULT`, Xapiand:550133519 on the prototype, Xapiand:5dedda317 on master's code) makes the first
tombstone send of each delete of a multi-node index answer unknown, after committing (`committed`) or without being
sent (`lost`). The four cases ran 6 rounds per mode (`fault_job.sh 6`).

| | F0 master's code (+trace, +fault) | F1 prototype (+trace, +fault) |
|---|---|---|
| commit; job | Xapiand:5dedda317; 261225-225611-de3608 | Xapiand:550133519; 261225-225612-c7b5a0 |
| `committed`: case runs passed | 0 of 24 (each case 0 of 6) | 24 of 24 |
| `lost`: case runs passed | 0 of 24 | 24 of 24 |
| DELETE 503 "did not answer the delete" | 48 | 0 |
| faults injected, `committed`; `lost` | 30; 30 | 29; 30 |
| after `committed`: the read again | - | 29 tombstones: 204 |
| after `lost`: the read again; the second send | - | 34 reads at the stamp; 24 applied, 4 conflicts (delete_twice's other delete won; read again, a tombstone) |

Master answers each injected unknown 503 within 0.0-3.6 s (the leader_down case waits for the next leader first),
and under `lost` the index then stays: the later checks find the deleted documents back. The prototype answers 204 in
every run. A `lost` delete in delete_twice whose second read finds the other delete's tombstone answers 204, not
404; the case accepts both.

## Wire

The fix changes no wire message. It sends the placement `record` and `attributes` ops the delete already sends,
again, within the same deadline.

A meaning mismatch exists on the wire today, which the fix does not need: `serve` answers an unknown write outcome
with `Status::unavailable` (shard_map.cc:496), whose meaning is "refused before proposing" (rpc.h:79), while
`Status::unknown_outcome` (rpc.h:85) is "proposed, then cancelled or timed out: it may apply". write_route treats
`unavailable` as safe to send again (src/cluster/write_route.cc:320, :461); the shard map's `again_after` does not,
so nothing retries a placement write on it today. Answering `unknown_outcome` there would make the status say what
happened; that changes what the placement method sends, so it is the owner's call, separate from this fix.

## Recommended quest

The hunt rows' N1 is closed by root-write-not-leader: the flakes note's item 5 and its table row should say so and
cite this note. What remains is one outcome, `unknown`, that no load here produced. It is a correctness gap, not a
flake: a delete that committed answers 503, and a client that sends it again gets 404 (`run` reads the tombstone,
index_delete.cc:740-743) for the delete it made.

One quest, `delete-unknown-reread`, risk normal:

1. Files: src/database/index_delete.cc (`run`, the prototype's change without the probes); docs/mechanisms/index-delete.md
   (its unknown row, :131) and docs/design/one-delete.md:25 ("Unknown after sending: as today (503)") say the delete
   reads the outcome within its deadline; a test.
2. Invariant (the class): a root write conditioned on a stamp and answered unknown is read back before its caller
   answers. Sites on master:
   - the delete's tombstone, `run` (index_delete.cc:749-753): the prototype;
   - the leave's ack, `leave` (index_delete.cc:672-676): it throws on unknown, though its loop reads the record again
     at the top; a re-read whose tombstone no longer names this node is the ack applied;
   - the schema save, `SchemasLRU` (src/database/schemas_lru.cc:439-442): unknown answers 503; a read whose record
     holds the schema it sent, at a newer version, is the save applied.
   - `move_schema` (src/cluster/server.cc:594-599) answers unknown as a refusal (false); it is background work whose
     caller tries again, so it is listed, not changed.
3. Test: a fault hook at the tombstone's answer, the probe's two modes, as the fails-without: at master's code 48 of
   48 case runs fail (F0), at the prototype none (F1). The existing `index_delete::step` hook (index_delete.cc:376-381)
   names steps, not answers; the hook belongs beside it.
4. Behavior that changes, for the lead to rule: a delete whose first send was unknown answers 204 when its read finds
   any tombstone or no record, so two racing deletes may both answer 204 (delete_twice accepts it; today one answers
   404). No durability change: the write is the same compare-and-set, sent at most again at the stamp read.

Open, outside the quest:

1. `Status::unavailable` for an unknown placement write (shard_map.cc:496) against its meaning (rpc.h:79-85): the
   owner's call (see Wire).
2. A proposed write whose read-back shows its own commit is answered `conflict` (membership_root.cc:959-962, the
   `failed` branch), so `run` answers 404 for its own delete. It never came here (no `failed` submit in R0); the
   decided-refusal hunt row (membership_root.cc:883-894 at root-write-not-leader's round 2) is its sibling.
3. Nothing unproposed should answer unknown: the closed root group (`RootRecords::run`, membership_root.cc:1479-1481)
   and `root()` unknown (server.cc:839-840) never proposed, so they are `unplaced`. None came here either.

## Jobs

| Job | What | Commit | Result |
|---|---|---|---|
| 261225-224256-0f7ead | R0: the loaded set, traced | Xapiand:92d1040b6 | 26 rounds; the four cases 26 of 26; 0 DELETE 503s |
| 261225-224447-5a5a22 | R0b: the same at master, untraced (submitted as R1, resolved to the home checkout's HEAD) | Xapiand:4ce0082dc | 22 rounds; the four cases 22 of 22; 0 DELETE 503s |
| 261225-235558-bf6be4 | R1: the same at the prototype | Xapiand:5a959dc24 | 15 rounds; the four cases 15 of 15; 0 DELETE 503s; schema_deadline 2 of 15 (H3) |
| 261225-231227-cfca26 | P0: the same at master before root-write-not-leader, untraced (control) | Xapiand:59a2e9705 | timed out (exit 124) before it reported |
| 261225-225611-de3608 | F0: the four cases, 6 rounds per injected unknown | Xapiand:5dedda317 | 0 of 48 passed, 48 DELETE 503s |
| 261225-225612-c7b5a0 | F1: the same at the prototype | Xapiand:550133519 | 48 of 48 passed |

The prototype and probes are on branch explore/xapiand/root-write-retry (the base probe at
explore/xapiand/root-write-retry-base-fault). Only this note lands.
