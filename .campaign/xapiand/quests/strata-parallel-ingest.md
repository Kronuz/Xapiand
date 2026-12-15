# strata-parallel-ingest: strata ingests in parallel: inversion and segment build off the group's serial apply

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-parallel-ingest`.

## Outcome

A shard group's ingest is no longer one serial thread. Today the group's journal-commit thread (JC) applies each entry, inverts its documents into the write buffer and builds the segment at commit, one entry after another: 41%/54% busy on speed-floor's corpora before Xapiand's restructure and the cap after it (indexing-restructure's design review, Q4; reviews/indexing-restructure-design.md). Inversion and segment build move off JC, so a group indexes on several cores while its log order, durability and reads stay exactly as they are.

## Acceptance criteria

- A1 [artifact] `docs/design/parallel-ingest.md`: the mechanism, chosen on evidence among (a) pre-inverted entries (the writer inverts before proposing; JC applies postings in log order), (b) per-thread write buffers ordered by log position and merged at freeze (Lucene's DocumentsWriterPerThread), (c) segment build on a frozen buffer swapped off JC. Read Lucene's and Tantivy's ingest paths; never Xapian's. It states the invariants (log order per key, deletes and updates against earlier entries, read-your-writes at the read index, crash recovery from the journal, the commit row) and the memory bound. One mechanism, not one per mode. Reviewed by the design lens before code.
- A2 Identity: for any entry sequence, the index (postings, values, stored data, deletes) equals today's serial apply, byte for byte at commit; a model test over random interleavings with updates and deletes of the same keys.
- A3 Durability: crash at every step of the new path recovers the same index as serial apply (faultlab).
- A4 Concurrency: TSan clean; a mutant per invariant with a FAIL line.
- A5 Measurement: ingest throughput per group with 1, 2, 4 and 8 cores, on Linux and macOS, exclusive, A/A beside A/B, in `docs/perf/parallel-ingest.md`; the final table shows JC no longer the cap on speed-floor's corpora, or names the next limit.

## Contracts

strata's group API is unchanged for hosts unless the design names a change; Detent is told before any change it consumes. Formats stay open until release.

## Decisions

D200 (indexing restructure as soon as possible), D198, D196. Detent shares strata: its lead hears of this quest when it starts and of every contract change.

Lead, 2026-12-15 (converge): ruling: D206: the class is JC claiming work a worker was meant to take (checkpoint item 2's settle_builds claim, plus every site in close, freeze and settle found by the sweep). One mechanism ends it: the checkpoint leaves the chore's front, applies continue, and the sealed commit runs when the worker's build lands; a lifecycle table covers each state against build end, apply, next checkpoint, close and a failed build; A5 rerun decides.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-15 (converge): ruling: D206/D207, simplest form of (b): checkpoint_held waits off the chore queue for the build notifier (no lost wakeup), then queues item 2 at the back; item 2 never claims. JC claims only at rule 4, in the one-item form, at resume's retry and for synchronous callers (the five-site sweep in the design ruling check). build_done is the one trigger for installs and item 2, fired on every build end, failures included. Fence, damage and close reach the waiting item 2 (DR1): a lifecycle table of item 2's states x every event, each cell with a fails-without test. The design's Waits section and D5 items 2-3 restate the bounds (commit latency includes queueing, log lag, bits copies, held merges).; the count resets after a design-lens APPROVE reviewed after it.

## May land early

The design once reviewed. Behavior-preserving refactors of JC's apply path with their identity tests.

## Tasks

T0 design (strong tier, high effort); then implementation by the design's phases.

- Lead (2026-12-09, from Detent's lead, msg-787): the new path keeps docs/mechanisms/group-close.md's rule table (the device flush or barrier ordering at every commit site, D197/D199); A3's evidence includes refound_mutants.py and group_refound_test's rule-table and cut cases run on the new commit path. The group host API stays stable for Detent's release: any change waits for Detent's yes.
- Lead (2026-12-09, msg-793): Detent's lead cleared phase 2. Detent doesn't link strata; its only stake is the flush/barrier rule table, which the design keeps at every commit site. The seven host-observable changes are Xapiand's to judge.
