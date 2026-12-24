# cert-ca-replace review: architecture

Commit: Xapiand:6620153dc (consensus:2aa14c6 as pinned)
Verdict: delete the node-side narrowing timer (the F4 table and its rule, D10 to D13) and rule instead that CaDriver commits settle one rotation bound after the last progress, so a node narrows at apply as approved at Xapiand:bc2f7d31d; F4 cause 2 is root-caused before another round
Date: 2026-12-24

A fresh agent on the strongest model writes this when a converge item opens again after a decision.
It reads the whole history: the quest file, every review round, the journal, the rulings and their
design checks. The lead's next `campaign converge` cites this file's commit.

Read: the quest file with every Lead note, the five rounds of `cert-ca-replace-design.md`, the
journal and its history, `docs/mechanisms/ca-replace.md` and `docs/design/ca-replace.md` at
Xapiand:6620153dc, `src/cluster/cert_renewal.cc`, `ca_replace.{h,cc}` and `node.cc` there, and
consensus:2aa14c6 `links.h` and `host_transport.h`. Everything below is by reading. No build and
no job ran. One fact reading cannot settle is named in section 3 (F4 cause 2).

## 1. The blocking rows

The last rounds' blocking rows, one line per round, counted by cause:

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| 1, design (Xapiand:d0d04c164, CHANGES) | 0 | 0 | 4 (D1 to D4) | 2 (D5, D6) | 0 |
| 2, re-check (Xapiand:8203997c6, CHANGES) | 2 (D7 by D2's fix, D8 by D3 and N3's fix) | 0 | 0 | 0 | 0 |
| 3, the converge round (Xapiand:bc2f7d31d, APPROVE) | 0 | 0 | 0 | 0 | 0 |
| 4, F2 the cut cell (Xapiand:c058c0b9a, CHANGES) | 0 | 1 (D9: the third trigger of D3 and D8's invariant, after runtime and start) | 0 | 0 | 0 |
| 5, F4 the narrowing write (Xapiand:6620153dc, CHANGES) | 3 (D10 and D11 are rows the table added, D13 is the timer the ruling added) | 1 (D12) | 0 | 0 | 0 |

After round 1, seven blocking rows: five made by the fix before them, two more sites of a class
already found, none new, none on main. Two probe failures drove rounds 4 and 5 and are not review
rows: F2 (a node cut through settle) and F4 (rotate-stall's stream). F4 is itself made by an
earlier fix: round 2's ruling for D7 lets an old link drain up to `drain_by`, and the design still
says the settle reload "finds nothing to abort" (section 2).

## 2. The invariant the current shape cannot hold

A CA leaves a node's trust only after every live link that carries a leaf under it, from a member
that has renewed, has ended. The record steps on the loaded leaf, the links lag it, and the ruling
makes each node guess its peers' lag from its own apply time.

1. **Settle steps on `signed`, which is the loaded leaf.** A save's rotating reload reports once
   every loop applied it (`cert_renewal.cc:500-504`, consensus `host_transport.h:552-568`), and
   `CaClock::decide` settles as soon as no up member is behind (`ca_replace.cc:59-68`).
2. **The link carries the old leaf for longer.** The rotation only starts the drain
   (`host_transport.h:1276-1286`); the link ends when its started calls end, or at `drain_by`
   (`:1671`, `:1949-1953`), 30 s for Xapiand. A handshake in flight at the reload becomes a link
   that drains from its own start (`:1258-1262`).
3. **The design states the opposite.** `docs/design/ca-replace.md:338-341`: "once every up node
   reports `signed = G` every link is B-signed at both ends and the settle reload finds nothing to
   abort". That held for round 1's `retire`, which closed at once. It stopped holding when D2's
   fix and D7's ruling made the link drain, and round 3 approved it unwalked.
4. **So the narrow meets a draining link.** Settle commits 0.36 to 0.72 s after the last save (the
   journal's pin round), each node writes the applied bundle at once (`cert_renewal.cc:196-198`),
   and `Links::reload` aborts the link whose peer chain no longer verifies (consensus
   `links.h:155-163`). That is F4 cause 1.

The ruling holds the invariant at each node, with an in-memory timer counted from that node's
apply. Its timing argument is right for a trust write: a peer's rotation precedes its report, the
commit and this node's apply, so apply + `drain_by` is past the peer's drain. But a node does not
know when its peers rotated, and it loads a bundle by more paths than the rule names:

| Path that loads a bundle | Where | Under the one rule |
|---|---|---|
| a directory applies at runtime | `cert_renewal.cc:196-198` | covered |
| the first directory after a start | same, after `node.cc:246` | D10: the table's own exception broke it |
| a directory replaces a pending narrow | same | D11: the table's own exception broke it |
| a directory after a missed settle | same | D12: no row |
| a restart rereads `ca.pem` | `start()` | D13: the timer is gone |
| a trust write ends, or a save ends, and the applied bundle is not the file's | `cert_renewal.cc:312-313`, `:521-522` | no row: each writes at once today |
| a round's save | `cert_renewal.cc:474-484`, loaded at `:504` | no row, and outside the rule: its bundle is the applied directory's, so a round saved while a narrow is pending loads [B] at once |

The save path is reachable when a leaf's R falls inside the 30 s (the tests' 12 s and 30 s
lifetimes) or a node renews at settled with a leaf under A. The rule says "a trust write", so the
next check would add that row, and the one after it the two rewrite sites. The fix does not end
the class, because the class is "every path by which a node loads a bundle", times every node
state. The fact the paths need, when the peers' links ended, exists in one place: the root leader's
`progress_`, the last time an up member was first seen `signed = G` (`ca_replace.cc:64-65`).

## 3. The design that ends it

Delete the node-side timer and hold the order where the step is decided.

**Delete.** "The narrowing trust write (F4)" (`docs/mechanisms/ca-replace.md:68-89`), the one rule,
D13's row, and journal Next 1's build. Nothing of it is committed at Xapiand:6620153dc, so the
revert costs the table and whatever the contributor has drafted since. The node's rule returns to
the one approved at Xapiand:bc2f7d31d: `ca.pem` follows the directory's bundle, at apply, by every
path in the table above.

**Rule.** `resigning` advances when every up member reports `signed = G` and the rotation bound has
passed since the last progress; the deadline path is unchanged. The bound is the life of a stale
link, `drain_by` plus one handshake deadline (30 s + 5 s; `docs/design/ca-replace.md:672`,
consensus `connection.h:58`), from the same constants the node passes to `Reload`. It is one clause
at `ca_replace.cc:67`, on state that exists: `progress_`, the leader's steady clock, and `signed_`,
which each election clears, so a new leader counts the bound again from its own first sight of
each report. An election only lengthens the step, as N12 ruled. No format, no consensus change, no
node state, and nothing to persist or lose.

Why it holds: a report follows its rotation's start on every loop, the leader sees it later still,
and every node applies settle after the commit. So at every apply, by any path, each renewed
member's old links ended or were aborted at `drain_by` by the end that sent Drain, counted in
`rotate_aborted`. Settle then means "no live link of a renewed member carries a leaf under A",
which is what the design's sentence claimed.

| Finding | Under this rule |
|---|---|
| D10, a restart mid-`resigning` | the node's first directory is settled only after the bound: nothing drains |
| D11, `ca replace` right after settle | [C, B] drops A after settle(G), so after the bound |
| D12, a missed settle, then `trusting` G+1 | the same order: G+1 follows settle(G) |
| D13, the timer lost on restart | no timer. A node that hears no directory trusts A until it hears one, as approved before F4; A's key is erased at `resigning` |
| N23, N24 | no row to add; the bound names its consensus constants |
| the save path, the rewrite sites | they load the record's bundle, which already waited |

**What it costs.**

1. Every replacement's `resigning` lasts 35 s longer, and A, its key erased, is trusted that long
   by every node (the ruling: 30 s per node). `cluster ca` should name the wait.
2. Every process case that settles runs 35 s longer unless a test switch shortens the bound;
   `rotate-stall` and `live` keep the real one.
3. A member the leader judges down is not waited for. If it rotated and can still reach a peer, its
   draining calls abort at settle, counted in `unverified`. The ruling covered that case; here it
   is one failure row beside the deadline's cuts.

**The alternatives, and why not.**

| Design | Cost |
|---|---|
| the ruling's one rule, at each node | holds for trust writes; needs the save path, the two rewrite sites, start and restart as rows, each with a unit row and a mutant; `trusts` lags the applied directory by 30 s, which G+1's `trusting` then waits on |
| a node reports `signed` once its drain ended (journal option b) | the same order as the driver's clause, but needs a consensus callback and a pin round |
| consensus spares a draining link at reload | a consensus quest and a third pin round (the first two each surfaced a finding: F1 cause 2, F4); the peer end has no drain deadline (`host_transport.h:1671` arms it only where Drain was sent), so it needs a new timer there; it weakens "after a reload no link has an unverified chain", the deadline cut's backstop |
| a record with a retiring CA and a due time | record v4, a directory key, and a due time compared across nodes' clocks (N12's class) or a fourth step. `resigning` with every up member signed already is that state (`cluster ca` prints `trusted until settled`), and the leader's steady clock holds the due time |

**The tests that prove it.**

1. Unit `driver` (`tests/cluster/test_ca_replace.cc`, `test_driver`, fake steady clock): every up
   member signed at t gives no advance at t + bound - 1 ms and settle at t + bound; a member first
   seen later moves the bound; after `observe` with a new start the bound counts from that
   leader's first sight; the deadline row is unchanged.
2. Mutant `settle-on-reports` (the clause removed, which is `decide` at Xapiand:6620153dc): it
   fails the unit rows and `rotate-stall`. The local pin round already shows the head failing
   `rotate-stall` with `unverified` 0 to 1 at the abort; job 261224-090753-089e16 at
   Xapiand:4ad153c22 is the record, still queued.
3. Process `rotate-stall`: the stream lands at both generations, with `unverified` 0 at every node
   read before and after each settle (N25) and `rotate_aborted` 0.

**The fact reading cannot settle: F4 cause 2.** `rotate-stall` has never passed, under any shape.
The one run that held settle past the stream, which is what both this rule and the ruling do,
failed differently: `not_leader: 1` at the receiver's rotation, and a stream that did not finish
its drain in 30 s at the sender's (`docs/perf/ca-replace-rotation-stall.md`). Its holds stopped
the driver, so it is confounded. With the clause no hold is needed: the first `rotate-stall` run
at it is the clean experiment. Until it passes or cause 2 is attributed to a `file:line`, no
design here is proven, the ruling's included.

## 4. What lands now and what splits

Lands now, in this order, on the quest's branch:

1. Stop the node-side narrow build; drop the F4 section from the mechanisms note and correct
   `docs/design/ca-replace.md:338-341`.
2. The driver's clause, its unit rows and the mutant; CaDriver's `resigning` row in the note; the
   down-member failure row.
3. `rotate-stall` with no settle hold and the `unverified` gate. If it passes, cause 1 is closed
   and cause 2 was the load's, fixed at consensus:2aa14c6.
4. If it fails, cause 2 is root-caused (the journal's Next 1: the group, the term, the
   `file:line`) before any fix or ruling. A failing probe blocks until then.
5. The remaining A1 to A3 cases with `--for`, the mutants with `--fails-without`, and the code
   review, which is the first round to check F2's built cell (D9's unit rows exist; their probe
   jobs carry no `--for`).

Splits, or does not open:

- If cause 2 is a group leader's rotation with a call in flight, it is consensus's or the
  router's, and its own quest. Whether A1's stream gate (N16) then holds this quest or moves with
  that one by `--split` is the owner's call, since it narrows what A1 shows. Decide it after
  step 3's run, not before.
- The consensus exemption, the retiring-CA record and a persisted due time: not opened.
- Make-before-break: not opened. N16's trigger is not met (in-window p99 0.030 s and 0.007 s).
- `per_member` from root-pin-index stays its own item (journal Next 2).

## 5. Process causes

| Cause | Where it shows | The change that stops it |
|---|---|---|
| The ruling added mechanism before asking whether an existing one holds the invariant | F4's options in the journal were the node, the node plus consensus, and consensus; the driver, which owns the step's guard and already keeps `progress_`, was not among them | a ruling on a lifecycle first names the guard that decides the step and whether a clause there closes the finding; the converge questions are answered in the ruling's text |
| A fix was ruled and design-checked while its proving probe was half attributed | F4 cause 2 is open; `rotate-stall`, named as the fails-without test, has never passed, and the one run past cause 1 failed | no ruling and no design check on a failing probe until every cause has a `file:line` (review.md rule 3); the lead asks for the clean run first |
| The converge ruling's own stop was not applied | "a further finding of these classes is settled by an executable model, not a rewrite"; F2 and F4 each got a text table and a design check (rounds 4 and 5, both CHANGES, no job behind either) | a lifecycle goes to review as unit rows on the frozen clock with their mutants; the reviewer checks the rows that run |
| A claim that depended on a re-ruled primitive was not re-walked | `docs/design/ca-replace.md:338-341` outlived D2's fix and D7's ruling; round 3 walked the five drain steps, not the sentences that cite them | when a ruling changes a primitive's timing, the fix round greps the design for every claim that names it, and the re-check lists them |
| Rows beyond the ruling went into the checked table | the start exception and the supersede row were the contributor's, and were D10 and D11 | the journal flagged them, which is right; the lead rules on such rows before the check, or they go in marked as proposals |
