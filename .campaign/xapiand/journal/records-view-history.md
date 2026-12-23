# records-view: journal history

Doing entries trimmed from the journal, oldest first.

- 2026-12-21 A1: wrote docs/design/records-view.md from the code at Xapiand:ac882fcf5 (shard_map.*, membership_root.*,
  node.cc, server.cc, manager.cc, schemas_lru.cc; consensus f6bc278, strata 85c64fb). D1-D10, lifecycle table, Q1-Q2.

- 2026-12-21 design review (reviews/records-view-design.md, CHANGES): revision 2 of the doc, 186 lines (was 187).
  F1 (a) damaged clear at the refresh (D4, row, `view_damaged`/M10); (b) writes erase, never insert (D3, row,
  `view_write_answer`/M11); (c) `read` folded into the miss row (D7). F5 `take` is the one role clear, `Whole::lead`
  kept for `placed_` and the epoch (D6). F6 both window sentences corrected. F8 `ViewKey` seeded XXH64; `placed_`
  stays the home loop's (D1, D2). F2 stripe generations, F7 counted clear and release outside the lock: in scope of
  the library quest. F3 in scope via D3's write erase. D2's "as today" replaced by today's rule (shard_map.cc:143,
  :162-170) and the hit cost (72.9-125 ns against 76-91 us).


