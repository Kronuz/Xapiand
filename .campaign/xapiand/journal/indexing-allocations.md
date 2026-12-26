# indexing-allocations: journal

State: waiting on jobs 261225-204359-75e669 261225-204403-2d93aa 261225-204355-a223b2 261225-204357-6f795d 261225-204406-5924b2 261225-204410-9237f4 261225-204412-6c7121 (ready for review at Xapiand:ed4735726, the B9 round; jobs at Xapiand:1d76670e6, same code)
Quest: .campaign/xapiand/quests/indexing-allocations.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- B9 round (third fix round on the Debug seal guard, owner rule V5: the class, not the instance), Xapiand:ed4735726.
  Class: "nothing writes a sealed document; the seal follows its contents". Rule (one, in Native): a move carries
  the seal and unseals its source, a copy starts unsealed, every assignment (copy or move) asserts its target is not
  sealed; `Document::operator=` asserts `moved_from() || writable()` before it destroys. Lifecycle table (32 rows;
  "pended?" = can it run on a pended document; seal = what it does to it):

  | # | Member | Pended? | Seal | Assert, or why none |
  |---|---|---|---|---|
  | 1 | Document(), Document(resource) | no: new | unsealed | none: a new document |
  | 2 | Document(NativePtr) | adopts one | the native's | none: relocation (unserialize_document) |
  | 3 | Document(const Document&, resource) | source yes | copy unsealed (clone_into) | none: a new document |
  | 4 | Document(Document&&) | yes: objs growth, :3469/:3471 into SliceWrite | moves with the native pointer; source moved_from | none: relocation |
  | 5 | Document::operator=(Document&&) | target no (:3469, :3471, :3564 are unsealed or moved-from) | the source's native's | asserts moved_from or writable (B9) |
  | 6 | Document copy ctor / copy assignment | - | - | deleted (move members declared) |
  | 7 | ~Document | yes: region release after the flush | - | none: end of life, not a write |
  | 8 | std::swap(Document&, Document&) | yes | each seal stays with its contents | rows 4-5: both assignments target a moved-from document |
  | 9 | Document::seal() | at the swap | sets | idempotent |
  | 10 | Document::field() (and private rebuild) | no (D3.3) | - | asserts |
  | 11 | Document::clear() | no | - | asserts, then row 30's |
  | 12 | Document::add_term, add_boolean_term, add_posting, set_key | no | - | rows 28's asserts |
  | 13 | Document::add_value, set_data | no | - | row 29's asserts |
  | 14 | Document::native() (non-const) | yes, read | - | none: every Native mutator asserts |
  | 15 | Document const members, Document::unserialize (static) | yes | - | none: no write |
  | 16 | Native() | no: new | unsealed | none |
  | 17 | Native(const Native&) | source yes | unsealed (declared) | none: a copy is a new document |
  | 18 | Native(Native&&) | yes | taken, source unsealed (declared) | none: relocation |
  | 19 | Native::operator=(const Native&) | - | target's stays (unsealed) | asserts; unreachable: StrataDocument's copy assignment is deleted |
  | 20 | Native::operator=(Native&&) | target no | taken, source unsealed | asserts before StrataDocument's members move (B9) |
  | 21 | ~Native | yes | - | none |
  | 22 | Native::seal(), writable() | yes | sets / reads | - |
  | 23 | StrataDocument(alloc), new_native | no: new | unsealed | none |
  | 24 | StrataDocument(const&, alloc) (clone_into) | source yes | Native(): unsealed | none |
  | 25 | StrataDocument(StrataDocument&&) = default | yes | row 18 | none |
  | 26 | StrataDocument::operator=(StrataDocument&&) = default | target no | row 20 | row 20's assert |
  | 27 | StrataDocument copy ctor / copy assignment, ~StrataDocument | - | - | deleted / end of life |
  | 28 | add_term (add_boolean_term through it), set_key, add_posting | no | - | assert |
  | 29 | add_value, set_data | no | - | assert |
  | 30 | clear, unserialize_from, stamp | no | - | assert |
  | 31 | private term_of, field_of, intern, rebuild, push_position | no | - | reached only from 28 and 30 |
  | 32 | const members (get_value, get_data, serialize, serialize_into, terms, held_bytes, clone_into, key, data, fields, terms, group, field, find_term, positions_*, values, version, replayed) | yes | - | none: no write |

  Death cells (tests/test_engine_document.cc, Debug; each a forked child that must abort, SIGABRT turned into exit
  86): test_seal_assignment (rows 5, 20, 26; plus the into-moved-from and into-unsealed cases carry the source's
  seal), test_seal_move (rows 4, 18, 25: the moved-to document aborts on set_data, the StrataDocument source is
  writable; rows 3, 8: a copy is writable, a swap keeps each seal with its contents), test_seal_document_members
  (10, 11), test_seal_term_members (12/28), test_seal_value_members (13/29), test_seal_native_members (30).
  Mutant seal-assign-unguarded (Xapiand:a5d52dbfb, document.h before the fix): the assignment and move cells fail.
  Folded: N33 (Native's comment states the rule), N34 (seal_run checks `largest_range > 0`, the parallel apply),
  N35 (design's seal list: the failed push and the group-less write have no run, the guard holds them), N36
  (test_indexing_restructure_a3.py `complete`: a load of the head or master not `ok` or with other docs fails),
  N37 (91.06 in the script, the design and the perf doc), N39 (Evidence below). N38 left to the owner.

## Next

1. This round's jobs (Evidence), then the design lens's re-check of B9 and N33-N39 (the lead).

## Blocked on

- Nothing.

## Decisions

- Lead, 2026-12-24 (design check c2479a501): S3 is not closed and none of its rows moves to a later stage. Finish
  it: B2 (take `region` before `objs`, with a fails-without ASan test of a Chores seam that throws before running
  `fn` with writes pending, at a mutant keeping the old order and at the fix); the regions' peak test, its bound
  counting the D3.3 interim's uncharged record copies from `finalise_write` and `place_stored` (N24), stated in the
  design's interim paragraph too; the charge's identity at each swap and the count cell (the round-3 ruling's own
  test); N17's `Admitted::fail` charging `error_bytes`; the move's no-allocation count. S5's Steps row takes the
  strata DocField/DocValue 6.0, A3's C-logs margin depending on it (N22).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A3, the B9 round (Xapiand:ed4735726; jobs at 1d76670e6) | pending: 261225-204359-75e669 (the seal death cells, Debug test_engine_document), 261225-204403-2d93aa (`--fails-without` at mutant seal-assign-unguarded, Xapiand:a5d52dbfb: the assignment and move cells must FAIL), 261225-204355-a223b2 (Debug guard run, 254f0e's command; seal_run now checks the parallel apply), 261225-204357-6f795d (ASan, a8587a's), 261225-204406-5924b2 (A3 proof, fa7a05's, with the loads' `ok` check and the 91.06 bar), 261225-204410-9237f4 (its `--fails-without` at mutant a3-without-pins-2, Xapiand:1ab82e466: the head with 59d2f6a69's two pins), build-test 261225-204412-6c7121 (`campaign verify`) |
| A3, fails without (still hold: they revert code this round does not change) | 261224-120300-8a27c8, 261224-120314-c07542, 261224-120321-bc67d7, 261224-120331-6b3062, 261224-130344-8b42aa, 261224-130351-5cbe16, 261224-130358-457731, 261224-130405-c84b78, 261225-123703-6d3260, 261225-123709-52dbb6, 261225-133007-18204b, 261225-163737-fe8a45, 261225-191204-f4fbf0, 261225-192720-532263, 261225-192725-310a2a |
| S1 design, B1 (msgpack:4da816d; design at Xapiand:e77070809) | landed as msgpack-map-pool (msgpack:c3a7b36); its row's jobs: 261224-194342-a548d2, 261224-194344-8604d6, 261224-194345-453015, 261224-194346-bec0e6, 261224-162908-08eab6 |

Examined, not evidence (N39): counts_all.sh's measurements 261225-135502-561b50 and 261225-155811-b99835 (A3's
proof is the A3 job, ruling condition (2)); 261225-155817-565371 never ran ("slot moved", exit 125; ASan reran as
2577bf and a8587a). At the previous head Xapiand:70923f3aa, passed and superseded by this round's reruns: 254f0e
(Debug guard), a8587a (ASan), fa7a05 (A3 proof) with its fails-without 10dfbf, 31689d (build-test). The design
reviewer's probes 261225-202842-ed1f1c (ran nothing, its parse) and 261225-203034-e47004 (B9: "FAIL: 1 of 3 cases
abort"), and 261225-192742-128511 (build-test at Xapiand:4e1eeffb5: master's holders() race, rerun as 31689d). The
older rows are in indexing-allocations-history.md ("Moved from the journal, 2026-12-25").
Probes at Xapiand:f26cd00ee (the ruled count's commit): 261224-115641-14e836 (counted, Release), 261224-115642-3f6a4a, 261224-115644-b49fc9 (superseded by the rows above; not cancelled, the lead's rule).

Other jobs: 261225-134643-85da6f (probe at Xapiand:43078e009) was cancelled by the tool when the head moved to the
test commit; I ran no cancel. S2's (2dc1e3, f350c0, 66af43, c3eca3, 940a1b, b9a1cb) are explained in
indexing-allocations-history.md; 261224-120238-0007e8 (build-test at Xapiand:c359e8ba6) failed to compile
tests/test_engine_document.cc:199, fixed at Xapiand:de12a2285. Probes: 261224-071315-38c367 (server count at the
parent: 250.53 / 394.97), 261224-075321-832763 (server count at S2). ASan+UBSan and TSan: CI on the pushed head.

## Result

Design step: docs/design/indexing-allocations.md, revision 3 (Limits' class table and one charging rule; revision 1:
D1-D5, L1-L5, Limits, steps S0-S6 at 282.0 / 418.0,
233.0 / 377.9, 202.7 / 356.2, 146.3 / 303.5, unchanged, 77.3 / 171.9, 54.6 / 82.8 per C-logs document / C-wiki
article; the remainder; Decisions; Revision 1); no code.

## Rulings I made

- B9 round: the rule is "the seal follows the contents", not the reviewer's "an assignment keeps the target's
  seal": Document's move assignment rebuilds from the source's native, so its seal comes with the source; Native
  doing the same gives one rule at both levels, and a move unseals its source so a moved-from native can be
  reused like a moved-from Document. A move out of a sealed document stays allowed: it relocates the pended
  contents (objs' growth, :3469/:3471), it changes none of them.
- N35: the list edited, no runs added: the group-less write and the failed push need a node without groups or a
  failing volume, and their apply input is the heap log form (`logged`) or no write; the guard covers any path.
- Machine work as campaign jobs only (the lead's rule this round): no local build; the Debug guard job is the
  first compile of the cells.

- Converge, the second survival: ruling (a) of the first survival named the right site but rested on a 2-shard run
  that never had two shards; corrected by Xapiand:70923f3aa, the guard unchanged (it aborts at set_data once the
  path runs: f4fbf0's "Assertion failed: (writable()), function set_data, document.cc, line 516"). msg-2 (the
  full-build caller list): its probe 84c92f is in the S5b row; nothing more to do.

- Converge, the A3 fails-without: the tool refuses a fails-without at 59d2f6a69 itself (the script is not there; job
  94d80e cancelled, "its test changed"), so the mutant is the head with 59d2f6a69's CMakeLists.txt (msgpack 1e9aaaf,
  prospect 0113374; `git diff 59d2f6a69 mutant -- CMakeLists.txt` is empty). Its Release server differs from
  59d2f6a69's by master's merges and the B2 test only.

- Converge, the A3 proof: per corpus each load is closing_profile's (a plain server, then one under count_interpose),
  so three loads give three counts and three uninstrumented RSS peaks; master gets three plain loads. RSS is sampled
  with ps every 0.2 s (rss_load.sh's way): /usr/bin/time is a SIP binary, so DYLD_INSERT_LIBRARIES would not reach the
  counted server through it. The bound's R is four times the largest 1,000-document request (logs 136,545 bytes, wiki
  1,426,365), one open indexer per sender: 70 MiB on C-logs, 109 MiB on C-wiki. The regions' peak row stays the region
  tests' (the server does not expose region stats). The merges' row is sites_all.py's "merge (background)" layer.
- Older rulings (the fix round, revisions 1-4): indexing-allocations-history.md, "Rulings moved 2026-12-25".
