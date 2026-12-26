# delete-unknown-reread review: correctness

Commit: c275cb274
Verdict: CHANGES
Date: 2026-12-26

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- 261226-004401-fbfbae (done, exit 0, a targeted build of the tree at T1): the five new node cases pass with the
  values its log prints (tombstone sends [0] committed / [0,1] lost and 204; every send lost [0,1] and 503 with the
  outcome-unknown text; the 300 ms bound [0]; ack [0,1] lost, leave true [0] committed; schema [0] / [0,1], PUT 204).
  I read these as the values the tests assert, not as proof for any criterion.
- Every evidence job at c275cb274 and the mutant branches (261226-030118-81aed2 through 261226-030220-f31e6d) was
  still queued when I wrote this. They are the lead's to read; I did not wait on them and did not rerun them.

## What I checked myself

All by reading the code at c275cb274. I submitted no probe jobs: the blocking findings are missing tests, shown by
`file:line`. The scratch directory `.scratch/xapiand/review-delete-unknown-reread-correctness/` holds only its `.purpose`.

1. `run` after an unknown answer (src/database/index_delete.cc:759-796). A tombstone, no record, or another group
   answers true. The record at the stamp sent, or the same group at a newer version with no tombstone, is sent again at
   the stamp read. The tombstone is a replace at that stamp, versions only grow, a tombstone stays one until it is
   erased (`ClusterSchemas::of`, src/manager.cc:253-265, keeps a schema save off a tombstone), and the group changes
   only through an erase and a create (`replace_index` is called only from tests). So a second send applies only if
   the first did not, and it never applies to a newer index. R1 is correct and needed: a re-send at another group
   would delete an index created after this delete took effect. A send still in the log that commits after the
   re-read makes the second send conflict, and the next read finds the tombstone and answers 204.
2. `leave` (index_delete.cc:638-694). Every return: an unknown read raises; absent, not a tombstone, or not named
   while others are returns `left`; a second unknown raises; applied returns `mine`; after 16 conflicts it raises.
   Moving the `!mine && !holders.empty()` return inside the gate block changes nothing at `unknowns == 0`. It returns
   `left` (false) as before and releases the gate just the same. The callers: `run(coordinator=false)` maps the value
   to 204 or 404 for a relayed DELETE. `nudge`'s self-leave (:705), `met` (:852) and `reconcile` (:895) ignore the
   value, and the asking side of a relayed DELETE only logs a transport failure. No caller's behavior depends on more
   than the status of a relayed DELETE.
3. Bounds. `send_root_write` (index_delete.h:131-142) makes no send after the first at or past its deadline and
   answers unknown there. Unknown is `Answer{}`'s default for both answer types, so that answer is never applied
   (`AttributesAnswer` membership_root.h:125-126, `Replaced` schemas_lru.h:67-68). `run` and `leave` raise at the
   third read when two unknowns were not read back. `record_schema` sends at most twice (`for send != 2`). The 16
   conflict attempts count every send, and the deadline guard covers them. The client's text after a second unknown
   is 503 "The root did not answer the delete (its outcome is unknown: a retry deletes it or finds it deleted) of
   index '…'" (the job log above). A retry that finds the record deleted answers 404, which agrees with the text.
4. Captures. Each loop iteration builds a fresh lambda and a fresh `holders`. `send_root_write` calls `send()` at most
   once, and `std::move(holders)` runs inside that call. No moved-from value reaches a later send. `run` copies its
   const `holders`. The schema save captures `attributes` by reference, and `replace` takes a copy. `fault` is
   initialized dynamically in index_delete.cc and read only by coroutines after `main`, so static-init order is not
   a concern. Production never writes it, so concurrent requests only read it.
5. Tests (tests/test_index_delete_node.cc:1001-1195) assert values: status codes, the send numbers, the record's state
   at the root afterwards, and GETs of the document and the schema. The mutants: `tombstone` →
   test_an_unknown_tombstone_is_read_back (503, not 204); `ack` → test_an_unknown_ack_is_read_back (the DELETE still
   answers 204 because `nudge` logs the leave's raise, but sends [0] and the record present fail it); `schema` →
   test_an_unknown_schema_save_is_read_back (the PUT 503); `once-more` → test_an_unknown_tombstone_is_sent_once_more
   (sends past [0,1]); `deadline` → test_an_unknown_tombstone_is_not_sent_past_the_deadline. That last case fails
   without the guard only if the read after the expired 300 ms bound still answers `present`. If the read answers
   unknown, the case raises before send 1 and the mutant survives. Its message is the same either way, so only job
   261226-030209-23bc07 settles it (see Not run).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | Two of the delete's read-back answers have no test that fails without them. (a) No record after an unknown tombstone answers 204, a case A1 names. (b) R1: a record of another group answers 204 and sends nothing, the branch that keeps a re-send from deleting a newer index. No node case reaches either: every case re-reads at once and finds the tombstone or the stamp. The parity cases accept 204 or 404, so a mutant passes them. | index_delete.cc:769, :775-777; tests/test_index_delete_node.cc:1084-1195 (no erase or create between the unknown answer and the re-read) | Add a step point after an unknown answer, beside the existing hook (e.g. `co_await at("unknown")` after `++unknowns`). Add two node cases: (a) `committed`, the step runs the leave so the record is erased: DELETE 204, sends [0]; (b) `committed`, the step erases and re-creates the index (PUT): DELETE 204, sends [0], the new index's document still served. Each case needs a mutant (`absent` → `co_return false`; R1 branch removed) tagged `--fails-without`. | an unknown root write is read back before answering | |
| F2 | yes | gap | this branch | A3's bound (at most once more) is proven only at the tombstone. No ack case loses every send, and no mutant removes the leave's `unknowns == 2` raise. Without it, an ack that always answers unknown re-runs the drop and the ack up to 16 times inside the deadline. | index_delete.cc:667-669; the `once-more` mutant touches only :778 | Add a node case: `Faults("ack", idx, lost, 100)`: ack sends [0,1], the leave raises "did not answer the leave's ack", and the tombstone still names the node. Add a mutant without :667-669, tagged `--fails-without`. | sends bounded per write | |
| F3 | no | defect | main | The root reports a committed write as a conflict. A `failed` submit (placed, outcome unknown) whose read at the leader finds the record moved answers `conflict`, and the move may be this write's own commit. `run` then retries, finds the tombstone and answers 404 for the delete it made: the symptom this quest closes, through the conflict answer. `leave` returns false for an ack it made (only a relayed DELETE's status). The schema save gets a retry, which is harmless. | membership_root.cc:953, :959-962 | Hunt candidate. Option, in this quest's file under the lead's 2026-12-25 racing-deletes ruling: treat a tombstone or absent read after any tombstone send, a conflict included, as 204. Or the root answers unknown for a `failed` write whose record moved (a wire meaning: the owner's call). | an unknown root write is read back before answering | |
| F4 | no | gap | this branch | The leave's "tombstone no longer naming this node, others still named → left" branch (A2's wording) is untested. A single-node case cannot reach it. A wrong value there changes only a relayed DELETE's status. | index_delete.cc:664-666 | A two-node case, or accept the gap as it stands. | an unknown root write is read back before answering | |
| F5 | no | nit | this branch | The schema save's `made` test also counts a concurrent writer's identical bytes as this save, and calls this save's own commit a conflict when another write followed it before the read. Both are harmless: the record holds the wanted bytes, and the caller's conflict path re-merges idempotently. | schemas_lru.cc:454 | None needed; say so in the comment if wanted. | | |
| F6 | no | nit | this branch | The header comment of `run` omits R1: it says a tombstone or no record is the delete made, but not a record of another group. | index_delete.h:149 | Add "or a record made anew". | | |
| F7 | no | nit | this branch | Tests assign `index_delete::fault` from the test thread while background leaves on the node's reactors may read it, the same pattern as `step`. `Faults` captures `this`. Both are test-only data races. | tests/test_index_delete_node.cc:1008, :1021 | None for this quest. | | |

## Not run

- Every evidence job at c275cb274 was queued when I wrote this. Each must end as tagged. The deadline mutant
  261226-030209-23bc07 in particular must fail its case. If it passes, the guard at index_delete.h:134-136 has no
  test: the read after the expired bound answers unknown first. That makes a third blocking gap, and the case needs a
  read that answers past its bound (e.g. a longer bound with the hold placed on send 0 only).
- The parity cases under XAPIAND_ROOT_WRITE_FAULT (A1's F1 rerun, 261226-030123-1ea58f, 261226-030128-7ca4d4) and
  their tombstone mutants: queued, not examined.
- No TSan or ASan run, no multi-node probe, and nothing on Linux or FreeBSD: those are CI's.
- R1 narrows A1 ("a re-send at the stamp it read otherwise"). I agree with it on correctness grounds (item 1), but
  the lead confirms it.
- This review ran as a subagent, not as a session titled `xapiand · reviewer delete-unknown-reread correctness`.
