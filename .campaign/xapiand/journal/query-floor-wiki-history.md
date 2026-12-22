# query-floor-wiki: journal history

Doing entries trimmed from the journal, oldest first.

- Setup: scratch `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor-wiki` : bin/ holds S-444ba0a3d
  (fix 2), S-b8ba49455 (the bump) and X, copied from query-floor's scratch; q/ holds C-wiki's term+and (80) and phrase
  (26) subsets of `wiki.kept.jsonl`. `profwiki.sh OUT QUERIES ROLE BIN [RUNS]` loads C-wiki 50k and samples the server
  25 s over RUNS passes (speed-floor's driver Xapiand:37f4fec42, harness Xapiand:ec4e6d937, refs SF and CH, port 18997);
  `profpair.sh OUTDIR QUERIES NAME=ROLE:BIN ...` runs several arms in one job.

- Master's src/, CMakeLists.txt and cmake/ equal the bump's (Xapiand:b8ba49455; master differs in tests only), so the
  bump binary is current master's code.

- The bump arm holds more than the pins: Xapiand:3ecd513b2 merged master (src: `_boost`, sort `icase`, id ranges in
  search_views.cc, cluster naming; url_parser def41f8 -> fcf2dc3) beside prospect eef601d -> 4e676ab, termdict
  d7f5954 -> 3f13708, automata a289a07.

- p1 (261221-130004-163c61, strict, done): A1 located. The bump's +0.065 ms per request is 70% `madvise` from
  libmalloc's medium frees (401 -> 2,217 samples of 7,239 -> 9,821 busy), the rest mostly page faults at the next
  touch (stored frame decode's string growth); prospect's own search_task grew +148 samples (6%). Medium frees per
  request: Request's msgpack unpacker (64 KiB, only read by a msgpack RESTORE) and Shard::get's whole-frame decode
  per hit (strata stored(ordinal), a fresh frame per call). docs/perf/query-floor-wiki.md "A1".

