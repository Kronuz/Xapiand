# compat-rules review: design

Commit: Xapiand:83ba99668
Verdict: CHANGES
Date: 2026-12-14

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Subject: `docs/design/compatibility.md` on quest/xapiand/compat-rules. The durability lens is in
`compat-rules-durability.md`; its blocking findings (journal formats beyond the turn log, the
writer's rule for newer bytes, the frozen envelope) also answer this lens's coverage question and
are not repeated here.

## Evidence I relied on

No jobs: the subject is a design whose claims are file:line citations. The suite job
261214-005923-5cb92b covers a docs-only diff and proves nothing this review needs. I relied on the
quest file, PLAN.md D202, `reviews/major-bump-audit.md`, and the code at the commits the design
names: Xapiand master 8bdb5e002 and cluster c4c152363, strata 4fdfaa23, journal c0e0e75, consensus
f6bc278, Detent `quest/detent/rc5-release-candidate` (91ab11c0) and Detent's quest files
`consensus-compat.md` and `journal-compat.md`.

## What I checked myself

No probe jobs and no script directory: reading settled every question below.

1. **Coverage (Q1).** Each F1-F20 row has a mechanism or a constraint, a file set and a test, or
   an owner question with options (F5, F12, F13, F15, F18). I spot-checked the load-bearing
   citations: strata format.hh:77-79, :269-276, :414-419; manifest_log.hh:371-374, :793; root.hh:43-55,
   :114-121, :291, :306; group.hh:929-944; repair.hh:43-56; install.hh:650-672 (rethrows non-damage,
   so unsupported stays unsupported); journal turn_log_format.h:110, :448-453, :467-469; consensus
   node_hello.h:27-28, :86-89, :99-107, :146-157, connection.h:136-143, storage.h:41-48, DRIVER.md:191;
   Xapiand tokens.cc:38, :74-75, :99-104, membership_admission.h/.cc, membership_root.cc:770-778,
   command.cc:51, :131-135, :320-322, :350, data.cc:329-347, :411-447, data.h:39-44,
   handler.cc:162-195, handler.h:95, utils.cc:92-98, rpc.h:61-77, node.cc:87, stopper.cc:181-194.
   All hold, within a line or two (N1). The gap is the journal's other formats (durability U1).
2. **The cluster level (Q3).** The raise's serialization holds: every write of a node record
   touches `D` at its expected version (strata root.hh:253-258 `touch_directory`, :293, :308;
   Xapiand membership_root.cc:148-149, :201-202, :778 via `update_node`), and the raise writes `D`'s
   attributes at the version it read, so a raise and any admission, join, retire or removal never
   both commit on one read. A partition during a raise is safe (writers use
   `min(active known, write_level)`); a down node holds the level by its record; a retired node is
   never admitted again (membership_root.cc:767-769) and returns only as a new, checked join. A
   one-release rollback passes by construction. The hole is that the refusal lives only in the
   root leader's admission (D2 below).
3. **F8 (Q4).** In a correct cluster no writer emits above the level, so the fence is reached
   only by a bug, which is the intended trade (divergence becomes a visible stop). Emitters: the
   root leader (root commands), shard leaders and coordinators (shard commands, Data records),
   each replica's merges and checkpoints (segments, bundles, pins shipped by install), consensus
   (Configuration entries, R2 item 5). All are named under D3. The fence keeps the entry unapplied
   (group.hh:937-944, fence_local at :1879 drops the queue, the throwing transaction commits
   nothing). D2's paths are where a correct cluster still reaches it.
4. **Detent's D209/D5 (Q6).** D2 is Detent's two-step table adopted for local formats, one rule.
   For replicated bytes Detent has a second mechanism (D1 below).
5. **R1, R2 (Q7).** R2 items 1-6 are right for Xapiand's rolling upgrade; they do not say what they
   replace in Detent's open quests (D1). R1 is short of the journal's other formats (durability U1)
   and its item 2 contradicts D1's kind rule (N5).
6. **Ordering (Q8).** format-freeze lands after compat-rules today (state.json); F11 names the rest
   for the lead's `campaign set`. compat-xapiand after cluster and compat-strata is right; its
   order against cluster-gate is unnamed (N4), and compat-strata's numbering sentence is circular
   (N3).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| D1 | yes | gap | **Two level mechanisms, and R2 does not name one.** Detent's D5 gates replicated commands by "the group's feature level, which a leader raises only when every voter advertises it", and D3 freezes "the group's feature level 1". Its open `consensus-compat` puts that level in consensus (A2: "the feature level is durable across restart and snapshot install; a member whose highest level is below `active_level` refuses to join or start"), and its A1 also asks consensus to "accept a longer hello and unknown flag bits". The design puts the level in Xapiand's cluster record (D3), keeps `DTHL0003` fixed and refuses flag bits (F6 items 1-2), and has consensus take write versions from the host (R2 item 5). Built as both quests read today, Xapiand gets a per-group consensus level beside its cluster level, and a hello rule that contradicts F6. Detent's D5 also lets the voter peer protocol change between releases "if a mixed group refuses at the hello" (voters restart together); Xapiand cannot restart every voter together, so consensus's `wire_min` and `rpc_min` must never rise within the major. R2 item 4 implies this but does not say it overrides D5's relaxation for the library. Detent's lead has ruled R2 the mechanism once approved (both quest files' 2026-12-14 decisions), so R2's text is what gets built. | Detent release-candidate.md:187, :231, :245-248, :253-255 (91ab11c0); Detent `.campaign/detent/quests/consensus-compat.md` Outcome, A1, A2; design D3 alternatives (:142-148), F6 (:232-246), R2 (:513-537) | State one mechanism: the level is the host's (Xapiand's cluster record; Detent's in its authority group's own state), and consensus carries no feature level, only R2 item 5's write-version knob. R2 says so, and says it replaces consensus-compat A1's longer hello and unknown flag bits and A2's consensus-held level; item 4 says `wire_min` and `rpc_min` stay at release 1's for the major, whatever D5 allows Detent's own Peers protocol. Test: consensus-compat's A1 tests assert that a 181-byte hello and an unknown flag bit are refused by name (the opposite of A1 today). |
| D2 | yes | defect | **The level refusal runs only in the root leader's admission, so a build below the level can open groups.** D3 says "Every process start is admitted by a root-leader command" and F7 "refused at admission, before it opens a group". With no root leader, root voters admit each other by `cold_check` against their own copies, which compares admission numbers only, and then open the root group; a leader admits them by the three steps only after it is elected. A voter rolled back two releases (`max_level` below the level in its copy) therefore opens the root group in a cold start, can be elected, and fences on the first committed root command it cannot read (F8), instead of exiting with D3's message. A root salvage with `--accept-loss` rebuilds the root from surviving copies and can lose the raise, as it loses refreshes and joins today; the level then goes down, contradicting "The level is never lowered", and a build below the lost level is admitted onto shard groups that already hold its bytes. | Xapiand c4c152363 `docs/design/cluster-membership.md:165-172` (cold check; "a root salvage lost a node's refresh"), :209-212 (M9 salvage); `src/cluster/membership_admission.h:78-81` (`cold_check`), `membership_root.cc:977-984`; design :104-125, :264-265 | (1) Every node checks its own `max_level` against the level in the directory copy it holds before opening any group, the root's included, and exits with D3's message; `cold_check` answers `refused` (a new answer, or `stale` with the level reason) for a voter whose presented `max_level` is below its copy's level. (2) A salvage never lowers the level: it takes the highest level among the copies it reads, and each node keeps the highest level it has applied. Tests: T2 gains a three-voter cold start with one voter built below its copy's level, which exits naming both levels and opens no group; compat-xapiand's executable model adds cold start and root salvage to raise, join, admission and rollback, with the invariant "no node below the highest level ever committed opens a group". |
| N1 | no | nit | Citations drift by a line or two: format.hh:117 is :121; manifest_log.hh:370-373 is :371-374 and :794 is :793; node_hello.h:107-108 is :106-107 and :143-150 is :146-150. | `git show` at the design's commits | Correct the line numbers. |
| N2 | no | gap | F9 freezes `ID_BUCKETS`, the prefix, fnv1ah64 and the modulo, but routing also depends on `numeric_id`'s classification (which strings are numeric ids) and `MAX_NUMERIC_ID`. | Xapiand c4c152363 `src/database/handler.cc:162-168`, :189 | Add both to F9's frozen list; T5's vectors include the edges (`"0"`, leading zeros, `MAX_NUMERIC_ID` and one past it, a negative). |
| N3 | no | nit | compat-strata's Order says "its release numbers are set with format-freeze A3's numbering", but format-freeze lands after compat-strata. Which quest replaces `pre_freeze` with the release numbers is unclear. | design :477; `quests/format-freeze.md` A3 | Say that compat-strata builds the window and format-freeze A3 writes the numbers, or the reverse. |
| N4 | no | gap | compat-xapiand changes admission (M7), the cluster record and the admission record, but its order against `cluster-gate` is unnamed, so the gate may measure a cluster whose admission the release does not ship. | design :480; state.json `cluster-gate` after `strata-journal-behind` only | Order compat-xapiand before cluster-gate, or have cluster-gate rerun its admission criteria after it. |
| N5 | no | nit | R1 item 2 proposes that an unknown fragment type on a current sector is damage, while D1 says an unknown kind inside a known version is unsupported. Both are safe only if stated as a rule. | design :36, :49-51, :500-502 | R1 item 2 says that fragment types and reserved bytes are closed within a turn-log version, so a new one raises the version (D1's kind rule does not apply to them). |
| N6 | no | gap | Xapiand's node-state files are left to format-freeze A1, which is a review, not an implementing quest. No implementation quest owns the rule. | design :217, :472-480 | Name compat-xapiand as the owner of their window rule (or "a change adds a new file", which the row already allows), with a T1 fixture. |
| N7 | no | gap | The raise's serialization rests on "every write of a node record rewrites `D`". It holds today, but nothing tests it. | strata root.hh:293, :308; Xapiand membership_root.cc:148-149, :201-202 | compat-xapiand's model or a unit test asserts it for every command that writes an `N` key. |

## Not run

- No probe jobs. The cold-start and salvage paths (D2) rest on the cluster branch's design text and
  `cold_check`'s signature, not on a run. The executable model that would show them is compat-xapiand's.
- I did not read Detent's `post-release-compat.md` or `release-compat-sketch`, nor the
  durability-modes, cold-tier or hybrid designs.
- I did not check F12-F15 and F17-F20's quest files beyond the audit's citations. Those rows are
  constraints or owner calls, and the lead copies them.
- This review ran as a subagent of the lead's session, not a session titled
  `xapiand · reviewer compat-rules design`.

## Re-check (Commit: Xapiand:c0ffd7d3e)

Commit: Xapiand:c0ffd7d3e
Verdict: APPROVE
Date: 2026-12-14

Scope: D1 and D2 from round 1, and anything the revision (d3ea5f44d, "fold in review round 1")
breaks. I read the whole revised design and diffed it against 83ba99668. No probe jobs: reading
settled both findings.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| D1 | no | gap | **Closed.** One mechanism is named: the host owns the level (Xapiand's cluster record; Detent's authority state), and consensus carries none, only R2 item 5's write-version knob. R2 says it replaces consensus-compat A1's longer hello and unknown flag bits and A2's per-group level. Its item 4 and D4 keep `wire_min`, `rpc_min` and `Versions::min` at release 1's for the major, whatever D5 allows. R2's tests assert the reverse of A1. | design c0ffd7d3e :214-220, :239-242, :310-311, :661-700 | none |
| D2 | no | defect | **Closed.** D3 now checks the level on every path that opens a group: (1) `seen_level`, a synced node-state file checked before any group opens; (2) leader admission and join; (3) `cold_check` with the presented `max_level` and a `refused` answer, so a refused voter neither opens the root group nor stands for election; (4) salvage, which takes the highest level among the copies and the salvager's `seen_level`. The one residue (a salvage that loses a raise when every node that saw it is gone) is stated, ends in F8's fence and not divergence, and is in the model's invariant. T2 gains the three-voter cold start, and the model adds cold start and salvage. | design :146-177, :345-363, :554-555 | none |
| N1-N7 | no | nit | Round 1's notes are folded in: citations corrected, F9 freezes `numeric_id` and `MAX_NUMERIC_ID` with edge vectors, compat-strata's numbering order is stated, compat-xapiand runs before `cluster-gate`, fragment types are closed within a version, compat-xapiand owns the node-state files, and the `N`-writes-`D` premise gets a unit test. | design :71-73, :413-417, :585, :588, :297, :187-188 | none |
| N8 | no | nit | New and minor: D1's envelope row "strata group, placement and Xapiand records: the magic and version bytes at offset 0" is wrong for the Xapiand shard command, which reads its kind at byte 0 and its version at byte 1. F9's edge vectors (leading zeros, a negative) are string forms, but `numeric_id` classifies the serialized `N` key, so T5 must name which form each vector is. | Xapiand c4c152363 `src/database/command.cc:318-322`, `src/database/handler.cc:144-151`; design :61, :413-417 | Say "the leading kind and version bytes (shard command: kind at 0, version at 1)". T5 lists each vector's raw and serialized key. |

Not run: no probe jobs. The model's cold-start and salvage cases are compat-xapiand's to run.
