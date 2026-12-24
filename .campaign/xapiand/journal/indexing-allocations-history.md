# indexing-allocations: journal history

Doing entries trimmed from the journal, oldest first.

- Design step (strong, high): docs/design/indexing-allocations.md. Full by-layer count at the A3 baseline
  (Xapiand:fda5726eb) queued as job 261223-142415-3b03b8 (probe, .scratch/xapiand/indexing-allocations/:
  counts_all.sh, sites_all.py classify every count_interpose site, not the top 60).

- Job 261223-142415-3b03b8 done: 306.3 / 438.5 per document (merges vary by run: 28.6 vs 14.2 on C-logs); layers in
  the design's table (reclassified on the job's binary with the fixed layer order). Design written: class = every
  layer owns a per-document copy (node per element, grown from empty, copy at hand-off); mechanism = four scopes
  (batch region, thread scratch, entry views, write buffer) and flat structures; steps S0-S6 reach about 29 / 46.

- Design review CHANGES (B1-B4, N1-N10; .campaign/xapiand/reviews/indexing-allocations-design.md). Revision 1 of
  docs/design/indexing-allocations.md: region per pending generation (L1, peak 2 x (P + R + width x B), test in S3);
  msgpack in-block links borrowed (L4); strata's contract for the write buffer, hooks, replay, core key/stored (D4,
  L5); `Fields` in the frame, L2 table; N1-N10 folded; recount: about 55 / 83 after S6 (not 29 / 46). Mapping in the
  design's "Revision 1".

- Re-check 1 CHANGES (B5, N11-N14). Revision 2: the bound charges region growth once per round in `pend_range`
  (tails, stragglers, re-prepares), chores hand tails back, swap with nothing pending; S3 peak test at
  `objects_per_prepare = 1` and a schema change every round; `_parent` from the block's owning alias (N11);
  `_region` declared first (N12); 8-key first block, margin uncertainties, conditional S7 (post, `take`) (N13);
  `finalise_write`'s map in S0 (N14): S0 274.0 / 412.0 ... S6 53.6 / 81.8. Mapping in "Revision 2".

- Re-check 2 CHANGES (B6), re-check 3 CHANGES (B6's test, B7, N15, N16); lead's converge ruling 2026-12-24.
  Revision 3 (master merged first, Xapiand:ff9d382fc): Limits' class table, one row per allocation a pended
  `Admitted` holds; one rule, `outside(one)` for every pended object plus `held_bytes()` off the region, checked
  against `pend_range` (:3664, :3685) and `take_one` (:3741); the term stays a heap string charged on both paths;
  the whole `engine::Document` moves to the document's resource (D3.1). Sweep found two more sites: apply-time changes
  (finalise's record shard.cc:330/:489, issued key :492 and strata/shard.cc:961, `stamp_version` :963) grew the
  applying region uncharged, so D3.3 writes them into the command's log form (shard_group.cc:126) and L1.5 seals a
  region at its swap; `_pending_terms` views point at the native's key, not the tuple's SSO term (D3.5). S3 tests:
  the identity (4 mutants), the seal, the count cell. Step counts unchanged (wrapper sites already in S3's row).


