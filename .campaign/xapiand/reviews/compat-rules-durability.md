# compat-rules review: durability

Commit: Xapiand:83ba99668
Verdict: CHANGES
Date: 2026-12-14

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Subject: `docs/design/compatibility.md` on quest/xapiand/compat-rules. The design lens (the cluster
level, Detent's level, ordering) is in `compat-rules-design.md`.

## Evidence I relied on

No jobs: the subject is a design. The suite job 261214-005923-5cb92b covers a docs-only diff and
proves nothing here. I read the code at the design's commits: strata 4fdfaa23, journal c0e0e75,
consensus f6bc278, Xapiand master 8bdb5e002 and cluster c4c152363, and Detent release-candidate.md D5
and D9 (91ab11c0).

## What I checked myself

No probe jobs and no script directory: each question was settled by reading the recovery code.

1. **The window rule on each recovery path (Q2).**
   - Segments: `read_version` judges the version under the prefix CRC before anything else
     (format.hh:269-276), and `classify_structures` refuses unknown bits (:414-419). The manifest
     log names the segments' version range and mask, so `check_readable` refuses before any segment
     opens (manifest_log.hh:596-607, index.hh readable()). Install rethrows non-damage unchanged
     (install.hh:664-667), so unsupported never becomes `replica_damaged`. This holds.
   - Manifest log: `decode_snapshot` refuses an unknown files version before decoding the rest
     (manifest_log.hh:793), and edits decode under the snapshot's version (:840). It sits inside
     journal's framing (`STRLOG01` block headers), whose own changes the design does not cover (U1).
     A torn tail is dropped and the next commit rolls over (docs/mechanisms/manifest-log-file.md
     step 5).
   - Turn log: today a wrong magic on a current sector is a gap (turn_log_format.h:448-453), as the
     design says. R1 asks for the refusal, but it depends on bytes the design never freezes (U3).
   - Journal (the replica list's) and Host (layout, group table): not covered (U1).
2. **Rollback with no stamp (Q5).** Past the window, each covered format refuses before writing.
   Inside the window, D2 says what each release writes but not what it does when it appends to, or
   rewrites, bytes a newer release wrote (U2).
3. **F16.** Forward replay across versions is the right rule; "restart 1.0 to drain" is correctly
   refused, given consensus's DRIVER.md:191 and crash leftovers.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| U1 | yes | gap | **The journal's formats other than the turn log have no unsupported rule, and one truncates before the host can refuse.** F2, F16 and R1 cover `RFTW0002` only. Xapiand also persists through Kronuz/journal: the `Journal` the replica list runs on (manifest `KRNZJMC1/2`, data `KNZJDTA1/2`, batch `KTB1`, artifacts `KRNZART1/2`), the `Host` that its shard groups and strata's turn sealer run on (layout `RJHL0001`, group table `RJGT0001`), and the framing under strata's manifest log (`STRLOG01` block headers). A newer magic in any of them is `Corruption` ("foreign host layout", "foreign group table", "invalid batch magic", "journal identity or header mismatch"). The replica list turns that into `Damaged` with its `rebuild` advice, and in the manifest log a block that fails the framing check reads as a torn tail, which is dropped before a rollover. `Journal::recover` also truncates the data file past the frontier (journal.h:336-339) before it returns. With no checkpoint the replica list checks its identity only after `recover` returns (replica_list.cc:367), so the truncation comes first. This is the truncation Detent's D5 names for one-barrier: the design's F3 attributes it to the turn log, but it is the `Journal`'s. Detent's D5 also plans a host-layout change (`detent-on-drivers`: `RJHL0001`, `RJGT0001`) after release 1. | journal c0e0e75 `include/journal/journal.h:283-295`, :336-339, :505-509; `host_table.h:86`, :193-194, :221-222; `artifact.h:83-85`; `framing.h:224`, :303; Xapiand c4c152363 `src/database/replica_list.cc:339-367`, `src/cluster/groups.h:197`, `shard_group.h:50`; strata `turn_seal.hh:60`; Detent release-candidate.md:255-266; design :175-176, :346-351, :491-511 | List each journal format in the design's Records table and in R1, with D1's rule: magic and version read apart, unknown version unsupported, judged before any truncate, replay or rollover (`Journal::recover` decodes the manifest and file header before it truncates; the framing reads a block's version before the tail rule). Correct F3's attribution. Test: T2 gains one fixture per format (`KRNZJMC3`, `KNZJDTA3`, a `KTB2` batch past the frontier, `RJHL0002`, `RJGT0002`, an `STRLOG02` block in the middle of a manifest log), each with valid checks, each answering unsupported with the directory byte-identical. |
| U2 | yes | gap | **D2 does not say what a writer does with bytes a newer release wrote, so a one-release rollback can misdecode or drop data.** D2: "K reads F and F' and writes F." Two shapes break under that alone. (1) *Appending to a stream whose version is declared at its head.* The manifest log decodes every edit under its snapshot's version (`decode_edit(..., v)`), and the replica list decodes its tail batches under the frontier's identity. K appending F edits after K+1's F' snapshot, or format-2 batches after an `XRPL` 3 checkpoint, writes records that K itself, and later K+1, decode as F'. strata handles one case by hand: a `pre_term_version` log "owes a rollover" (manifest_log.hh:371-374), so no rule exists. (2) *Rewriting a record K reads but does not write.* The cluster record always encodes `record_version` (tokens.cc:74-75). After a raise, K (`write_level` below the level, D3) rewriting a newer cluster record drops its newer fields, such as the API tokens F17 waits on. The same holds for admission records, namespace attributes (F9's bucket table) and any decode, modify and encode. The design names this hazard for trailing bytes only (Records, admission record). | strata 4fdfaa23 `manifest_log.hh:371-374`, :840; Xapiand c4c152363 `src/database/replica_list.cc:355-367`, `src/cluster/tokens.cc:38`, :74-75, :99-104; design :61-70, :127-129, :215-216 | Add two rules to D2: (1) a writer appends only to a stream whose declared version is its own write version, and otherwise rolls it over (new snapshot, checkpoint or segment) first; (2) a writer that modifies an existing record either keeps the version it read, carrying every field it decoded (so K's reader of F' also encodes F'), or refuses the change by name. It never writes the record back at a lower version. Test: T3 backward gains a round trip. PREV appends to and modifies HEAD's fixtures (manifest log, replica list, cluster record with a later-level field, admission record, a Data record), then HEAD reopens them and reads every record and field it wrote. |
| U3 | yes | gap | **D1 never freezes the bytes a reader needs to reach the version, so a later change can still read as damage or a gap.** D1 classifies by magic, version and checks, but nothing keeps where they sit. strata's segments freeze theirs ("Bytes 0-15, frozen in every version", format.hh:80). The turn log does not: it judges a block "shaped" only when the magic, identity, segment, block number and a header size computed from the count at offset 56 all match (turn_log_format.h:448-451), and the geometry (512-byte sectors with a 504-byte payload, `block_bytes`) locates them. A later version that moves the count or changes the sector or block size fails `shaped` or the sector CRC on a 1.0 reader. That reads as a gap and is truncated, the exact outcome F2 exists to prevent, and nothing in the design forbids such a change. The same applies to every other format's envelope (journal framing, the hello's first 8 bytes, the Data record's header byte). | journal c0e0e75 `turn_log_format.h:112-118`, :448-453; strata `format.hh:80`; design :31-47, :495-499 | D1 states, per format, the envelope frozen for the major: the family, the version, the check that covers them, and everything that locates them (offsets, sector and block geometry). A version change may move anything after it. R1 item 1 names the turn log's (sector layout, block size, the header's magic, identity, segment and block fields), and format-freeze A1 lists each format's. Test: T2's turn-log fixture is an `RFTW0003` block whose header past the envelope is laid out differently (the count moved), and it answers unsupported, never a gap. |
| U4 | no | nit | The manifest log drops a torn tail and the next commit rolls over. That is right for a tear, but the rollover is a write. U1's framing rule must classify a newer framing before the tail rule runs, or an unsupported tail is discarded silently. | strata docs/mechanisms/manifest-log-file.md step 5 | Covered by U1's fix and its `STRLOG02` fixture. Named so the fixture lands mid-log, not only at block 0. |
| U5 | no | gap | The replica list's row says "older versions read and are rewritten at the next checkpoint". Under U2's rule that holds only if the rewrite is a checkpoint (rollover), never an append, and only at the writer's own version. | design :216 | Word the row with U2's rule. |
| U6 | no | nit | The Data record's version is its header byte `0x11`, with no separate family and no check of its own. F4 calls any other byte unsupported, so a flipped header reads as unsupported, not corrupt. That is acceptable, because the stored field sits under the segment's CRCs, but D1's table implies otherwise. | Xapiand 8bdb5e002 `src/database/data.h:39-40`, `data.cc:416-422`; design :177 | Say in F4 that the segment's checks stand for the record's. |

## Not run

- No crash model or probe job. The design defers models to the implementing quests, and each
  blocking fix above names the T2 or T3 case that proves it.
- I did not read consensus storage's full recovery for truncation ahead of the magic check. R2
  item 6 asks for the refusal, and T2's byte-identical directory check would catch it.
- I did not trace Xapiand's handling of a group-open `Corruption` (whether anything marks a replica
  for repair). T2's tree hash covers it.
- This review ran as a subagent of the lead's session, not a session titled
  `xapiand · reviewer compat-rules durability`.

## Re-check (Commit: Xapiand:c0ffd7d3e)

Commit: Xapiand:c0ffd7d3e
Verdict: APPROVE
Date: 2026-12-14

Scope: U1, U2 and U3 from round 1, and anything the revision (d3ea5f44d) breaks. I read the whole
revised design against 83ba99668 and checked its new citations: journal c0e0e75 `journal.h:283-295`
(manifest and header decoded before the truncate at :336-339), `host_table.h:86`, :194, :222, and
`framing.h:224`; Xapiand c4c152363 `replica_list.cc:367`. No probe jobs.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| U1 | no | gap | **Closed.** Records lists the `Journal` (KRNZJMC, KNZJDTA, KTB, KRNZART), the `Host` (RJHL, RJGT) and the framing, each with D1's rule judged before any truncate, replay or rollover. R1 is widened to all four formats. Its item 2 asks `recover` to judge versions, a batch past the frontier included, before the truncate, and to let the caller refuse the frontier's identity first, which is the replica list's `:367` hole. F3's attribution is corrected to the `Journal`. T2 and R1's tests carry one fixture per format, `STRLOG02` mid-log included (U4). | design c0ffd7d3e :253, :293-296, :437-450, :602-657, :547-550 | none |
| U2 | no | gap | **Closed.** D2 gains W1 (append only at a stream's declared version; roll an older stream over first; continue a newer one with K's F' encoder, never rolled back), W2 (a modified record keeps the version it read with every field, or the change is refused by name) and W3 (new bytes at the write version, capped by the level). D2 step 1 now says "reads F'" includes encoding F', which W1 and W2 need. W2's exemption from D3's writer cap is sound: the record's version is at most the active level, which every member reads. T3 gains the PREV-modifies, HEAD-rereads round trip. | design :87-112, :293, :562-564; R1 item 5 :637-639 | none |
| U3 | no | gap | **Closed.** D1 freezes each format's envelope (family, version, their check, and the offsets and geometry that locate them) in a per-format table. R1 item 1 names the turn log's: sectors with their trailer, the block size, and header bytes 0-35, with the count at 56 free to move. T2's `RFTW0003` fixture moves the count. | design :49-64, :610-620, :551-552 | none |
| U5 | no | gap | **Closed.** The replica-list row now follows W1: roll over to a checkpoint at the writer's version before the first append, never older batches under a newer frontier. | design :293 | none |
| U6 | no | nit | **Closed.** F4 and D1's envelope table say the segment's CRCs stand for the Data record's own check. | design :62, :254 | none |
| U7 | no | nit | New and minor: W1's "continue a newer stream at the declared version" applies to the turn log per block, because each block header declares its version. R1 item 5 could say so, so that journal does not read W1 as "roll the host log over", which a shared host log cannot do per group. | design :97-105, :637-639; journal `turn_log_format.h:112-118` | One clause in R1 item 5: for the turn log, the declared version is the block's. |

Not run: no crash model. Each fix's proof is the T2 or T3 case it names, run by the implementing quests.
