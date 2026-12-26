# query-fixed-cost: journal history

Doing entries trimmed from the journal, oldest first.

- T1 r1 (2026-12-24): the stage probe. Stamps (CLOCK_MONOTONIC, a mapped array, `XAPIAND_QFC_STAMPS`) at every stage
  boundary of the reply's path, in S and in X alike, joined with latstamp's per-request start (latclient plus the
  start's ns). S's points: probe branch `probe/query-fixed-cost-stamps` at Xapiand:992171d02 (src/qfc_probe.h,
  search_views.cc, handler.cc) plus `probe/http_lib-S.patch` (http_lib's connection loop); X's: `probe/x-probe.patch`
  over v1.0.0-alpha.11 (Xapiand:cfc2a5b80) and its http_lib. Scripts in `.scratch/xapiand/query-fixed-cost/`:
  `qfc_build.sh` (s, sp, xp), `stamp.sh` (load, four arms s/sp/x/xp in four rotated passes), `stamprun.py`,
  `stampread.py`, `latstamp.c`.

- r1 jobs: builds 261224-193614-609c6b (S at 639b81c20), 261224-193615-fb99ff (XP), 261224-193624-3bf0e1 (SP);
  strict stage probe 261224-193625-6f1c97 -> `.scratch/xapiand/query-fixed-cost/r1/table.md`.

- r1 read: the stage split and the design's first draft written (docs/perf, docs/design).

- r2 (2026-12-24, design revision per D231, review Xapiand:8908f7b79 F1-F6): master merged (Xapiand:78ffdecb2).
  `median.py` (r1 at the p40-p60 band, light 261224-204943-106a59 done); `stamp2.sh` (named arms; sp0 = SP, stamps
  off); `idcross.py`, `mutant.py`, `idproof.sh` (A2's cross-build identity). Strict: F2 s/sp/sp0 C-wiki
  261224-205457-8abc11; F6 agg cells S side 261224-205458-4210d3, X side 261224-205459-7816df. Light: F4 proof
  261224-205404-11cdfa. First submissions 261224-205018-4b5613, -205019-6724ac, -205021-3d2643 failed (exit 1:
  zsh passed the four binaries as one word); resubmitted.

- r2 read: F1 the split at the band (r1 and r2 agree within 1-2 us on fixed-cost rows); F2 the probe is not the
  overhead (r2: sp 6-42 us below s, sp0 between); F6 agg cells 99.5% engine, fixed cost 142-146 us; F4 proof failed
  once on MessagePack `took` (261224-205404-11cdfa), fixed, passed (261224-210820-5b1c3a). Docs rewritten.


- r3 (2026-12-24, implementation): master merged (Xapiand:55d7c63b2). Changes, one commit each:
  1 Xapiand:b19a26307 (Accept set), 3 Xapiand:70dab7cec (summary child), 2 Xapiand:f1f598b32 (gates, condition 1),
  4 Xapiand:e002c3c99 (resolver hit). tests/test_query_fixed_cost.cc (118 checks, local pass). Mutants (head with one
  mechanism undone, `.scratch/.../mutants.py`): mutant/query-fixed-cost/accept Xapiand:a1940d7aa, gates
  Xapiand:bc4473318 (the fast path without its quiet() load, N12), summary Xapiand:e313cd20c, resolver
  Xapiand:c650a28be. Probes: probe/query-fixed-cost/before Xapiand:dfa7a4cb0 (base + stamps + N11's sub-steps),
  probe/query-fixed-cost/after Xapiand:9495bb984 (head's code + the same). Harness: stamp3.sh, delta.py, idpair.sh,
  qfc_build.sh at=/sp=.

- r3 jobs: builds 261224-220943-66e39a (release chain), 261224-220944-d19fac (probes); test 261224-220956-4fb73b;
  fails-without 261224-220959-618c74 (accept), 261224-221002-51af26 (gates), 261224-221005-4fcd4a (summary),
  261224-221009-a1fb74 (resolver); identity (wiki, logs) change 1 261224-221019-7b170d, 261224-221022-3f6d9c;
  change 3 261224-221024-9080d1, 261224-221027-700a3c; change 2 261224-221029-8443e3, 261224-221032-d87f0c; change 4
  261224-221034-5519a8, 261224-221036-c5eea8; strict stage deltas 261224-221107-36efdb, wall 261224-221108-5fc4d6;
  TSan 261224-221134-54a972; suite 261224-221142-b7a5d3. Test 261224-220956-4fb73b passed (exit 0). The dev build
  (build/, RelWithDebInfo with tests) is kept for review fixes.


- r4 (2026-12-25, after retired-segments-linger and indexing-allocations landed): master merged with no conflict
  (Xapiand:b2ed679ab, pushed). Change 5 Xapiand:c32a96a89 (a read shares the Schema its thread built over the same
  cached schema version, by index; handler.cc get_schema, was :374-386). Change 6 Xapiand:e0a942c58 (find_docid_term
  answers 0; get_docid by value; the GET and HEAD views write the 404 without the throw; handler.cc, was :2054).
  CI's async_check --strict had failed at 7eb86c3de (index_resolver_lru.cc's fifth mutex hit, change 4; the r3
  seam's lock in index_delete.h): classified, Xapiand:32ac762d0. stamp3.sh refuses a dirty load (loadstate.sh,
  Xapiand:bc1ddfe5e); qfc_build.sh rebuilds at the checkout's pins (Xapiand:5e571c4d3: the merge moved strata,
  prospect, msgpack, and the at= builds kept stale clones). Mutants: mutant/query-fixed-cost/schema
  Xapiand:d7c9608d2, mutant/query-fixed-cost/missing Xapiand:d485d816e. Probes: probe/query-fixed-cost/before-r4
  Xapiand:2070cacf8 (master 3f22590d2 + the r3 stamps), probe/query-fixed-cost/after-r4 Xapiand:a27610137 (changes
  1-6 + the stamps; D_THROW before the by-value miss).


- r4 jobs (code at Xapiand:e0a942c58, head Xapiand:ef286820f): test 261226-001831-7135dc; fails-without
  261226-001848-c5cc3d (schema), 261226-001902-6699a2 (missing); release builds 261226-001913-be8d73 (S-3f22590d2,
  S-b2ed679ab), 261226-001917-02664b (S-c32a96a89, S-e0a942c58); probes 261226-001920-5a7b35 (SP-2070cacf8,
  SP-a27610137); identity (wiki, logs) change 5 261226-001936-b82227, 261226-001940-22bf5f; change 6
  261226-001943-c488eb, 261226-001947-5cfde3; master against head (changes 1-6) 261226-001951-56f02e,
  261226-001954-b9b7fa; exclusive stage deltas 261226-002014-3ee809 (pb, pb2 A/A, pa), wall 261226-002017-294cbf
  (sb = master, sb2 A/A, sa = head), each refusing a dirty load; TSan 261226-002027-dbffbc; suite
  261226-002033-00b862.


- r4b (2026-12-26, resumed after the previous contributor stopped): r4's results. Passed: test 261226-001831-7135dc,
  mutants 261226-001848-c5cc3d (schema) and 261226-001902-6699a2 (missing), both with FAIL lines; release builds
  261226-001913-be8d73, 261226-001917-02664b; suite 261226-032734-bc0cc4 at 4b14c36dd. Failed: wall
  261226-002017-294cbf exit 3 (the guard refused the load: 209.6 MB, `wiki/strata` seg-18.sx 27.4 MB left by a
  merge that never committed; 209.6 - 27.4 = 182.2 MB, the clean size); probes build 261226-001920-5a7b35 and TSan
  261226-002027-dbffbc exit 125 (slot moved: 294cbf, refs CH/SF, re-stamped the slot after 02664b, refs none);
  stage deltas 261226-002014-3ee809 skipped (after 5a7b35). The six identity jobs ran or run --after 02664b, so the
  tool marks each raced (b82227 and 22bf5f passed, raced; c488eb, 5cfde3, 56f02e, b9b7fa queued, will be too).
  Suites 261226-002033-00b862, 261226-010238-44c144, 261226-021555-87c86b timed out (bc0cc4 replaces them). CI run
  51908207384 at ef286820f failed on a runner shutdown signal mid-build (exit 143), not the code.

- r4b harness, in ~/.scratch/xapiand/query-fixed-cost/ (see Rulings): stamp4.sh (stamp3.sh plus up to QFC_LOADS=5
  fresh loads until loadstate.sh exits 0; every load's size and verdict in load.txt; exit 3 with none clean or any
  other loadstate exit), qfc_build4.sh (at= and sp= as qfc_build.sh, one build dir per ref, each binary's sha256
  printed), delta4.py (delta.py's tables, change 5's schema row added, then every stampread stage so change 6's
  floor rows show; checked on r3/stamps-wiki).

- r4b jobs at 4b14c36dd, each building its own binaries (`--build`, no `--after`): wall 261226-070426-cd48af
  (exclusive; sb = master 3f22590d2, sb2 A/A, sa = head e0a942c58), stage deltas 261226-070428-396160 (exclusive;
  pb = probe before-r4 2070cacf8, pb2 A/A, pa = after-r4 a27610137); identity change 5 261226-070440-4111be (wiki),
  261226-070442-d7cca0 (logs); change 6 261226-070445-8d0929, 261226-070448-bca538; master against head
  261226-070451-ff5190, 261226-070454-daec40. The lead's TSan rerun: build 261226-043010-4fe758 passed, TSan
  261226-043010-c15cc3 queued.

- r4b: r3's per-change identity jobs (changes 1-4) passed at b52842584 but count nowhere (raced, and other code).
  Rerun at 4b14c36dd with r3's binaries (pre-merge pins, so not rebuildable here; their sha256 in the new logs must
  equal r3's: 55d7c63b2 f4593025, b19a26307 59922c70, 70dab7cec 0c5e842f, f1f598b32 2e76a671, e002c3c99 d97b838a),
  no `--after`: change 1 261226-070642-c6f0e8 (wiki), 261226-070645-0084e6 (logs); change 3 261226-070647-4c7cdd,
  261226-070650-b30582; change 2 261226-070653-f7fac3, 261226-070655-77e5df; change 4 261226-070658-e7bf4d,
  261226-070700-d12232.

- r4b results: wall 261226-070426-cd48af and stage deltas 261226-070428-396160 both exit 3: 5 of 5 loads dirty
  each (seg-18.sx 25.8-29.4 MB, id 18 uncommitted; 208.0-211.3 MB), 12 of 12 C-wiki loads at master over S and SP.
  Probes (no --for): H1 261226-071506-4c0893, an idle reopen (15 s, 60 s) changes nothing (the index is never
  opened): false. H2 261226-073322-dc22d8, a reopen with one missing-id GET: the open reclaims seg-18.sx and reruns
  the merge; stopped after 5 s it leaves seg-20.sx; after 90 s it commits (head seg-1, 10, 21; 182.6 MB; no file
  left) but ids 18 and 20 stay uncommitted, so loadstate.sh exits 1 for good. Written in docs/perf/query-fixed-cost.md
  ("The C-wiki load state at master (r4)").

- Lead's converge ruling (2026-12-26, message): A2's stamp deltas and wall, and A3's gating agg cells, on C-logs
  loads that pass the check unchanged; C-wiki rows stated, not gating, on the dirty load with its size and leftover
  named; each measurement builds in its own job, no --after across jobs of different --env; the suite once at the
  landing head. No submission until the design re-check approves. Done for it: stamp4.sh takes --loads N,
  --dirty-ok (runs on the last load and heads delta.md with "DIRTY ... rows stated, not gating" and its leftovers)
  and --classes LIST (stamprun's classes without --env); every delta.md starts with its load's verdict.
  submit-r4c.sh holds the four jobs: C-logs wall and stage deltas (--for A2, clean load, up to 5 loads), C-wiki wall
  and stage deltas (no --for, --loads 1 --dirty-ok). Scripts (sha256 prefix): stamp4.sh af688841f937, qfc_build4.sh
  e8f6b9eab2be, delta4.py f2617dc0da9f, settle.py 11840c4412f0, settleprobe.sh 2c0ebb65365a, submit-r4c.sh
  2faa5e1be492. Not submitted. Still queued from before the ruling: the r4b and r3 identity jobs and TSan c15cc3.


- r5 (lead's second converge ruling, architecture review Xapiand:6b77e9b8d): no code change. Reverted the r4c
  harness: stamp4.sh's reload loop, --dirty-ok, the C-logs gate and settle.py are not used (kept in ~/.scratch only
  as r4's record). New: ~/.scratch/xapiand/query-fixed-cost/stamp5.sh. `load` (in each job's --build, light): loads
  through the checkout's docs/perf/retired-segments-linger/stopdelay.py with the stop held QFC_STOPDELAY=60 s (the
  review's bound), at most 3 loads, gated by loadstate.sh unchanged at exit 0 on the whole data directory; none
  clean: exit 3, no run. `run` (at the job's level): checks the load again, then every arm on an APFS clone of it;
  after each arm's stop the clone must pass loadstate.sh with the load's generation and head (per strata
  directory) or the job ends exit 4. delta.md heads with the load's verdict and each arm's binary sha256.
  delta4.py prints the pre-stated readings below.

