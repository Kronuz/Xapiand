# strata-refound: journal

State: ready for review
Quest: .campaign/xapiand/quests/strata-refound.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 2 done: design review CHANGES (F1-F11) folded at strata:f833f5ef.

## Next

1. Design re-review of strata:f833f5ef.

## Blocked on

Detent's lead, for building (not for the review). Two asks, shapes in refound.md's Contracts:

1. consensus:create-from-capture:
   `task::task<void> create_from_capture(GroupId, journal::Identity, Capture source, Term term, task::cancel_token = {});`
   Founds as `create` does, base at the capture's (through, term), hard state {term (>= the
   capture's), no vote, commit = through}, applied = through, epoch 0, the capture's bytes the
   base artifact. Completes once the group (table entry, base checkpoint, artifact, hard state) is
   durable; a crash before leaves it absent or whole. Start campaigns at term + 1 (strata passes
   T_b + 2^32).
2. completion:flush-device: `virtual void IO::flush_device();` a device-cache flush under the IO's
   directory now, whatever the flush mode (macOS F_FULLFSYNC; Linux/FreeBSD the directory fsync),
   and `journal::Host::flush_device()` forwarding to its IO.

Recommendation: both as Detent quests in parallel with strata's step 2.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] strata `docs/design/refound.md` at strata:f833f5ef: D1 identity, D2 marker, D3 flushes, D4 ids, Lifecycle (states x exit events, restart findings), old copies, Contracts |
| A2 | [artifact] strata `docs/design/refound.md`, Checks C1-C6, each mutant named with its case; model job 261201-170029-f845b6 (passed at strata:f833f5ef): the design passes plain and full modes on one and two devices, and the nine mutants the Model paragraph names die (they are the future tests' names, not code at this commit) |
| A3 | pending: the design re-review's acceptance (lead) |

Suite at strata:f833f5ef: 261201-170550-4c89df (queued; docs-only change). Model rev 3: 261201-170029-f845b6 (queued; passed locally under quiet light).
Examined: the review's probes 261201-164042-151b15, 261201-164356-2c71a5 (strata:645cbac7; the
design then failed plain mode, F1). The model is `.scratch/xapiand/strata-refound/refound_model.py`
in the strata worktree (ignored; the review's switch model extended with F3 and F4 parts).

Review findings, by id (review at .campaign/xapiand/reviews/strata-refound-design.md):
- F1: D3's table, journal flush before the close's strata commit and before the unlink; ask 2.
  Class: every write on the journal's device the marker's unlink depends on (close tail, delete,
  found): `close-unbarriered`, `unlink-unbarriered`, `unlink-before-found`.
- F2: the ask's durability clause; C5, `unlink-before-found`.
- F3: D2 writes the marker only over a close at the bundle; C3, `marker-on-released`.
- F4: D4, R, delete by incarnation; C1 trading ids, C4; `target-unchecked`, `id-only`.
- F5: `plain-capture` dropped with the index's first barrier (the marker's flush settles it).
- F6: `refound_finish` is `Driver::leave`; the marker carries no old configuration.
- F7: Closing's failures, the lost/bounded old group, rule 3's H check: Lifecycle rows and text.
- F8: C2(c) after the unlink, distinct and equal ids; rule 2 in C4; Serving new's row.
- F9: hard term T_b + 2^32, margin stated (D1); old Q1 answered and removed.
- F10: no closed record at the target's open; epoch 0.
- F11: "before the join commits", journal-binding D4 named, `STRF` v1 marker, batching per phase.

## Result

Design only, no measurements. Chosen: a new group whose base is the old group's close checkpoint
(P_b, T_b), new id/identity/incarnation; the marker (with the bundle) is the commit point. Rejected:
rebase the index to (0, 0) under a fresh group (a no-bundle open unlinks the set and empties state,
group.hh:1289-1325; core must move the position back); re-identify in place (id must change anyway,
rewrites immutable records). Round 2: per-device flushes in every mode, close-at-bundle check,
id/incarnation rules, term shift 2^32. Open: Q1 (reuse for M9 salvage).

## Rulings I made

- Terms continue from T_b (base term at the bundle's), not restarted: H stays the new base.
- Old group deleted before the new one is founded: ids from two roots may be equal; the marker's
  host-table incarnation tells old from new.
- Full device flushes in every mode (lead's F1 ruling): journal device before the close's strata
  commit and before the unlink; the marker's own flush on the index device covers strata's commit.
- Term margin 2^32: 2^32 elections (over a century at one a second) for an old copy to reach it;
  room for 2^32 re-founds in 64-bit terms.
- Line references checked at strata:58dca8ef, consensus:6f7d92d, journal:0163834, Xapiand:14eda2c05.

Re-check notes N1-N4 (approve at strata:c10202cb), folded at strata:f833f5ef, doc and model only:
N1 Closing row and the marker's flush after its rename; N2 C1 writes in flight and
close-flush-early (killed by the model); N3 the model's marker-after-delete message, ids part
kills only; N4 C1 chained ids, C4 swap refused by D4.
