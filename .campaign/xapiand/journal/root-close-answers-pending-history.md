# root-close-answers-pending: journal history

Doing entries trimmed from the journal, oldest first.

- Round 1 code done at Xapiand:12859fef2 (from Xapiand:0c0eea2bf and 202a45581, re-done on master after
  request-deadline). Evidence queued (below).

- Fix round 1 (correctness review CHANGES, F1 blocking) at Xapiand:6a1869a9f: F1, N2 (D245), N3, N4 fixed; N1
  answered below; a suite break the review missed fixed (Rulings 8). Evidence re-queued at the fixed head.

- Suite b0842c at 585904e15 failed 3: request_deadline_waits (failed at 139023fc9's 71257d too: on_loop's waits
  unnamed) fixed at Xapiand:e26b3cd50 with Server::unbind's unbounded quiesce (Rulings 10, 11); master merged
  (Xapiand:a9ad1603f). The two ca_replace failures: attribution jobs 1a617e (head), 5dc350 (139023fc9), 306f9c
  (master 710ede62d), each rotate-stall/slow-stream/stall-control/quorum-loss-trusting x8 at -j4 (Rulings 12).

- CI 52761171144 failed harness/async_check: node.cc's on_loop/drain waits (779, 785, 822, 850)
  unclassified, row 103's sleep count stale. Classifying them in harness/async_allowlist.tsv (lead's
  assignment; allowlist added to the file set).

- Classified (Rulings 13): row 103's sleep count 2 -> 1 (drain()'s one sleep_for); a new [wait] allow row,
  count 4, for on_loop's wait_until and drain's declaration and two calls. Local `async_check.sh --strict`
  and `--strict --owed` (CI's commands): 608 hits, unclassified 0, owed 0, no stale row.

- For the lead, seen in `campaign brief`, not examined (outside this assignment): 261230-083308-288abb
  (seed-rejoin x100 at the head, A4) failed and is in no journal; 261230-073837-c58d59 (teardown tests,
  A1-A3) failed at a00e4c9d7; the brief names 261230-083304-aa77ae for A1-A3.

- Fix round 2 (re-review CHANGES at ef1a2307d, F2 blocking): the stop's bound keeps unbind's slice
  (`Server::unbind_reserve`, `Server::before_unbind`), every step before unbind ends by it (Rulings 14, 15); test
  unbind-reserve; N6, N7 fixed; docs. Code at Xapiand:e15ef5331, master merged at Xapiand:4a9b40b93. Mutant
  branch mutant/root-close-answers-pending/unbind-reserve-reverted (Xapiand:de041755c: `before_unbind` returns
  `deadline`). Sizing: local runs below; ASan probes 261230-133437-c23963 (closed_unbind at 4bbb1b7d8, fast path).
