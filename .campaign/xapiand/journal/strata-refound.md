# strata-refound: journal

State: ready for review
Quest: .campaign/xapiand/quests/strata-refound.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T1 done: strata docs/design/refound.md at strata:645cbac7 (quest/xapiand/strata-refound).

## Next

1. Design review (lens design; durability too). Fold findings by id.

## Blocked on

Detent's lead, for building (not for the review): `consensus:create-from-capture`, the smallest
shape strata needs:

    template <capture Capture>
    task::task<void> create_from_capture(GroupId, journal::Identity, Capture source, task::cancel_token = {});

It founds the group as `create` does (bootstrap, founding membership) with the log's base at the
capture's (through, term): hard state {term, no vote, commit = through}, applied = through, the
capture's bytes as the base checkpoint's application artifact. A crash leaves the host's table
without the group or with it whole (likely free if it all lands in the group's first durable turn,
host.h:259-262). Recover then restores the base as from any checkpoint; Start campaigns at term + 1.
Recommendation: a consensus quest in parallel with strata's step 2.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] strata `docs/design/refound.md` at strata:645cbac7: D1 identity table, D2 marker, Lifecycle table (states x exit events, restart findings), "Why an old copy never votes", Contracts (`refound`, `refound_pending`, `refound_finish`) |
| A2 | [artifact] same file, Checks C1-C6 with mutants: crash at every step (`marker-after-delete`, `marker-unsynced`, `id-only`, `plain-capture`), old copy refused (`identity-kept`), records identical (`found-empty`, `close-unwaited`), refusals (`voters-unchecked`) |
| A3 | pending: the design review's acceptance (lead) |

## Result

Design only, no measurements. Chosen: a new group whose base is the old group's close checkpoint
(P_b, T_b), new id/identity/incarnation; the marker (with the bundle) is the commit point. Rejected:
rebase the index to (0, 0) under a fresh group (a no-bundle open unlinks the set and empties state,
group.hh:1289-1325; core must move the position back); re-identify in place (id must change anyway,
rewrites immutable records). Open: Q1 (diverged index transplant, pre-existing binding limit), Q2
(reuse for M9 salvage).

## Rulings I made

- Terms continue from T_b (base term at the bundle's), not restarted: H stays the new base.
- Old group deleted before the new one is founded: ids from two roots may be equal; the marker's
  host-table incarnation tells old from new.
- Full barriers on the capture's commit and the marker even in plain mode: a lone voter cannot
  reinstall.
- Line references checked at strata:58dca8ef, consensus:6f7d92d, journal:0163834, Xapiand:14eda2c05.
