# Indexing pipeline: the field plan, the walk's memo

> Status: CURRENT for S2 of docs/design/indexing-pipeline.md (quest indexing-restructure, phase 1): root fields
> with plain scalar values. Objects and arrays get plan entries in later increments of the same walk.

## What it does

`Schema::index` walks a document against its schema; it is the only indexing walk and the only code that writes
the schema from a document. For each field the walk copies the parent's specification, restarts it, feeds the
field's properties (the feed cache), updates the prefixes and completes the specification
(`complete_specification`, which computes the partial index specifications), then indexes the value and restores
the parent's specification. For a root field whose type the schema fixes, all of that depends only on the schema
snapshot and the field's name, not on the document, so the field plan does it once per snapshot and the walk reads
it as a memo.

`IndexPlan` (src/database/schema/plan.h) holds, for each root field the schema types (and `_id`, `_version`), a
`FieldPlan`: the completed specification, one emission specification per partial index specification (what
`index_item_value` updates the specification to before each `index_item`), the concrete type and the store flag.
A field is planned only when the walk indexes it as one emission per partial specification with nothing written
back to the schema: concrete and complete, not an object, foreign, namespace, partial-path, uuid-field or script
field. The plan feeds each root field fresh (`feed_subproperties(..., false)`): it neither reads nor fills the
feed cache, so the cache holds only what the walk fed under its own path. Fed by the plan, the `<uuid_field>` node
would cache a specification without the walk's uuid detection, and later documents' uuid-named fields would index
under `<uuid_field>.` instead of their own uuid's prefix (probe uuid-field, mutant `plan-feed-cached`).

The feed cache (`feed_subproperties`, walk.h) keeps on each field's properties node the specification the feed
left, and replays it instead of feeding again. That specification depends on the parent's, so the cache is read
and filled only under a parent specification that comes from the schema alone. A reserved key a document applies
to an object (`_store`, `_index`, `_weight`, ... at the root or on any object) sets `flags.document_keys` on its
specification (`dispatch_process_properties` and `dispatch_write_properties`, dispatch.h: some key of the object
did not become a field); the flag is inherited by every field below it, which is fed fresh and left uncached.
Fields beside the object keep the cache: the walk restores the parent's specification after each field
(tests/test_feed_cache_root_keys.cc, mutant `feed-cache-replay`).

`Schema::index` starts a document on a schema it has not written from the plan's `root_spc`, the root's
specification as the feed leaves it (built with the plan), so the root is fed once per snapshot, not per document.
It turns the memo on for the document (`memo_`) after `dispatch_process_properties`, when no schema has been
written yet, every root key became a field (none was a reserved key the walk processes, so the root's
specification is still the plan's), and the plan's
root is a concrete, recursing, non-namespace object with no script. The id's specification is then the plan's
(`get_data_id` on the snapshot). The memo is off again when the walk returns or throws.

`index_new_object` asks the memo (`Schema::index_memo`, plan.cc) after its comment and ignored-field checks and
before it copies the specification. The memo takes the field when the walk is at the snapshot's root (the parent's
properties are the snapshot's root, and no schema has been written by this document yet), the field has a
`FieldPlan`, and its value is a plain scalar (string, number, boolean or null). It inserts the field into the
stored object (refusing a duplicate as the walk does), stores the value as given or, when `stored_form` names
another form (a uuid string normalized, a date's ISO 8601 text; the one `store_item` uses), that form, built
straight into the stored object with no copy between; a null is stored as given. It then runs `index_item` under each emission specification; a null indexes
nothing, as the walk's null case does. Any other field takes the walk below, unchanged, so a document with one
array or one new field still gets the memo on its other root fields.

A scalar is read in place. Every `MsgPack` built, copied or default-constructed allocates a body, an object and a
zone with its 8 KB chunk, so the walk builds one only to hold a converted value: `index_item` keeps an optional
holder for a cast map or a number `Serialize::exact` changes, and `exact_unchanged` (src/serialize_exact.h) names
the values exact gives back as they are (a number already of the field's kind, a string for a string type; D92),
which are read directly. It is exact's own identity check, inline: `Serialize::exact` returns the value when it
holds. `Schema::index` converts the id only when exact would change it. A stored date's ISO 8601 text is parsed in
place (`stored_datetime`).

The emitters are shared: `index_item(doc, spc, item, pos)` takes the specification to index under, so the walk
passes its live one and the memo passes the plan's. There is one implementation of each type's terms and values.

## Lifecycle

| State | Event | Effect |
|---|---|---|
| snapshot without a plan | a document over a non-empty schema, no mutable schema yet | `build_plan` feeds the root and each root field from the snapshot, completes the fields, read-only, and stores the plan in the root's data slot (`SchemaCache` kind `plan`) |
| snapshot with a plan | another such document | the root starts from the plan's `root_spc`; with no root reserved key processed, the memo takes the typed root scalars |
| memo on | a root field with no `FieldPlan`, or a map or array value | the walk takes that field; a new field writes the schema, which turns the memo off for the document's remaining fields |
| memo on | the walk descends into an object or array | the memo is not read below the root |
| any | a document with a root reserved key the walk processes | the memo stays off for the document; the walk takes every field |
| new snapshot | its first eligible document | a new plan is built for it; the old plan goes with the old snapshot |
| `Schema::index` returns or throws | - | `memo_` is cleared |

Building is idempotent: two threads may build the same snapshot's plan, and the last one stored wins. A completion
that would write the schema leaves no plan entries for the snapshot (checked after the build).

## The accept set

The memo takes a field only where the walk below it does one store step and one `index_item` per emission
specification. Thirty conjuncts bound that set; each one dropped widens it. Each has one mutant in
tests/test_indexing_restructure_mutants.sh and one end: killed (an input in the identity harness, golden from the
base, fails the identity test under the mutant), equivalent (dropping it changes no digest of the harness; the
conjunct that implies it or the reason no input reaches it is named), or carried (masked by a defect on main, with
the quest that unmasks it).

| # | Where | Conjunct | Mutant | End |
|---|---|---|---|---|
| 1 | index.cc:130 | the schema is unwritten at entry | `entry-written` | equivalent: no `Schema` reaches `index` with a written schema (a prepare takes a fresh one per try; DocIndexer stops a pull at the first change) |
| 2 | index.cc:139 | `plan->usable` | `usable-ignored` | equivalent by the run, so rows 9-13 are too on these inputs: dropping all five changes no digest |
| 3 | index.cc:139 | `!mut_schema` after the root keys | `memo-after-root-write` | equivalent: implied by rows 1 and 4 (only a processed root key writes) |
| 4 | index.cc:139 | no root key was processed | `memo-under-root-key` | killed: tests/test_feed_cache_root_keys.cc (a root `_store: false` or `_index: "none"` after plain documents) |
| 5 | index.cc:582-593 | comments, unrecursed and ignored names return first | `memo-before-skips` | equivalent: no planned field reaches those returns. A comment name is never planned; an unrecursed root leaves no usable plan; the schema keeps no root `_ignore` beside a typed field it names (a write drops the named field's type, an update drops the `_ignore`; probe root-ignore) |
| 6 | plan.cc:179 | `mut_schema` (N2) | `guard-written` | equivalent: writing a new root field leaves the planned fields' specifications as they are; the root's fields are read from the snapshot either way |
| 7 | plan.cc:179 | only at the snapshot's root (G1) | `memo-below-root` | killed: probe typed 170, 171, 199 (a nested key equal to a planned root field of another type) |
| 8 | plan.cc:182 | `plain_scalar(object)` | `scalar-any` | killed: probe typed (arrays and maps on planned fields) and the edges |
| 9 | plan.cc:109 | the root is concrete | `usable-unconcrete` | equivalent by the run: no corpus root, written or dynamic, is unconcrete |
| 10 | plan.cc:109 | the root recurses | `usable-unrecursed` | equivalent: row 5's recurse check returns first (probe root-norecurse) |
| 11 | plan.cc:109 | the root is not a namespace | `usable-namespace` | equivalent: a namespace root plans no field (probe root-namespace) |
| 12 | plan.cc:110 | the root's type is object | `usable-any-type` | equivalent by the run: no corpus root has another type |
| 13 | plan.cc:112 | no root script | `usable-scripted` | equivalent: no input in process; a root script reads the stored document (`call_script`, `find_docid_term`), which needs a shard |
| 14 | plan.cc:123-124 | `_id`, `_version` or a valid name | `plan-reserved-names` | killed: feeding a reserved schema key throws, so every planned document fails (edges) |
| 15 | plan.cc:124 | no dot in the name | `plan-dotted-names` | equivalent: a schema keeps no dotted key (a dotted key is written nested) |
| 16 | plan.cc:131 | the field is found | `plan-unfound` | equivalent: the loop iterates the root's own keys |
| 17 | plan.cc:135 | concrete | `plan-unconcrete-completed` | killed: completing a field the schema gives no type, from no value, fails (edges, probe field-untyped) |
| 18 | plan.cc:48 | concrete | `plannable-unconcrete` | equivalent: implied by row 17 |
| 19 | plan.cc:48 | complete | `plannable-incomplete` | equivalent: implied by the completion at plan.cc:138; its narrowing mutant `uncompleted` fails coverage |
| 20 | plan.cc:49 | type is not empty | `plannable-empty-type` | equivalent: implied by row 17 |
| 21 | plan.cc:49 | type is not object | `plannable-object` | carried: a scalar for an object field asserts in both arms (N1); its hunt row |
| 22 | plan.cc:49 | type is not foreign | `plannable-foreign-type` | equivalent: no root field becomes foreign in process (a schema write refuses a foreign field's properties; a document's `_endpoint` is refused) |
| 23 | plan.cc:50 | the foreign slot is not foreign | `plannable-foreign-slot` | equivalent: as row 22 |
| 24 | plan.cc:50 | no endpoint | `plannable-endpoint` | equivalent: as row 22 |
| 25 | plan.cc:51 | not a namespace | `plannable-namespace` | equivalent by the run: probe field-namespace-flat (a typed namespace field, partial paths off, scalar values) and field-namespace |
| 26 | plan.cc:51 | no partial paths | `plannable-partial-paths` | equivalent: implied by row 25; a write refuses partial paths without a namespace |
| 27 | plan.cc:51 | not inside a namespace | `plannable-inside-namespace` | equivalent: implied by row 11; a namespace root's documents fail in both arms |
| 28 | plan.cc:52 | not a uuid field | `plannable-uuid-field` | equivalent by the run: probe uuid-field (a root key that is a uuid, typed by an earlier document) |
| 29 | plan.cc:54 | no script | `plannable-scripted` | equivalent: only the root's script runs (`call_script`, index.cc:324); probe field-script |
| 30 | plan.cc:159-163 | a build that wrote the schema leaves no fields | `plan-written-kept` | equivalent: implied by row 17 (a concrete field's completion writes nothing) |

A narrowing mutant needs no input of its own: the coverage check fails it. A later input that tells an
equivalent row apart makes it a killed row.

## Proof

`exact_unchanged` is proven with `Serialize::exact` by test_node's D92 table
(`test_exact_reads_a_value_as_its_type`). tests/test_indexing_restructure.cc indexes the edge fixture and the
speed-floor corpora (C-logs 200k, C-wiki 50k) as a `RESTORE` prepares them, and compares each document's digests
with golden files captured from the walk at the branch base: its serialization up to the order of terms inside a
field (the one order the index erases; fields stay in arrival order) with the schema it writes, its terms, and its
stored record. The journal line's bytes are not pinned. It asserts that every root field of each corpus document
that leaves the schema unchanged takes the memo (`Schema::walk_counts`: fields taken and missed). Mutants (tests/test_indexing_restructure_mutants.sh):
`uncompleted` fails the coverage assertion; `wrong-prefix`, `memo-stored-raw`, `field-order`,
`root-spc-unfed`, `null-unstored` and the accept set's killed rows the identity. The probe corpora are the
correctness review's base-against-head differential and the accept set's far sides, each on its own schema.

## The write turn of a RESTORE slice

`Shard::restore_slice` (src/database/shard.cc) holds the index's write turn for one RESTORE sub-run. The turn is
the serial stage of a RESTORE load, so the slice keeps in it only what must be decided in order, and runs the rest
in parallel inside it.

0. **Speculation, before the turn.** `speculate` finalises, in K chores like the encode's, the record of each write
   that placement found no document for, that issues no new numeric id and that names no stored blob: the writes
   whose record nothing changes until the encode finalises it. It assumes version 1, a new document's, and leaves
   the documents untouched. A write or chore that fails stays unspeculated.
1. **One leadership check per turn.** The slice runs `ensure_ready()` once and sets `ready_in_turn_`, so its
   writes skip their own `leadership()` hops. It clears the flag before proposing and compares the group's term
   once: a term that moved since the ready point fails every batch unproposed with NotLeader.
2. **Ordering pass.** Chores of `slice` each prepare writes in input order. Each write's key lookup, docid, version
   and new numeric id are decided here, and `do_replace_term` hands back a `DeferredWrite` (the prepared write and
   its blobs) with the record still raw: prepare gets no `finalise`.
3. **Encode.** The deferred writes split into K contiguous runs of at least 32 writes, K at most
   `ShardEndpoint::encode_chores` (4). Each run is a chore of the index's own WorkGroup (width 0, so any free worker
   under the pool's flush cap). It runs `finalise_write` (writes `_version`, re-packs the record, zstd) and
   `command_write`. A write prepare decided at version 1 takes its speculated record instead of `finalise_write`
   (`speculated_hits`); any other speculated write is finalised here (`speculated_misses`). The turn's coroutine awaits them with `task::when_all`, so no loop thread blocks.
4. **Batching.** One chore adds the encoded writes to `RestoreBatcher` in input order, closes the commands and
   encodes each entry. The proposals then run in input order, as before.

The bytes are those that encoding inside prepare made. The same two functions run on the same inputs, and the only
change in order touches disjoint fields: `finalise_write` (`data_`, slot DB_SLOT_SHARDS) now runs after the engine's
`set_key` and `stamp_version` (`key_`, `version_`, slot DB_SLOT_VERSION), and `StrataDocument::serialize` reads
`values_`, a std::map, in slot order. A write whose encode throws fails alone, and so does every write of a chore
that fails (a cancelled one at teardown). Their issued ids stay taken: a gap, never reused, and the slice's carried
or trailing id counter logs them. If the batching chore fails, no command is proposed and the trailing counter
still runs.

A kept speculation is `finalise_write`'s own output: `finalised_record` is a function of the record and the version,
the record is the one the encode would finalise (the turn changes a record only by issuing an id or staging a stored
blob, both never speculated), and the version is compared in the turn. The docid prepare decides is not in the
document's bytes: it is the command's own field, encoded with the entry.

Proof: tests/test_indexing_restructure_turn.cc. `once` and `moved` cover step 1. `entries` covers steps 2 to 4:
every batched write, encoded alone with its docid cleared, matches byte for byte with finalise in prepare, deferred
in 1 chore, deferred in 4 and speculated, on keys (replaces of existing keys are the speculated misses), numeric ids
and both corpora's first 2,000 lines. Whole entries are not compared: their bounds and prepare's docids follow the
slices' timing, and differ between two runs of the same arm. `guess` counts the speculations kept and redone.
`throws` and `cancelled` cover the failure edges.

Measured (docs/perf/indexing-restructure.md, T2 and T3): one check per turn gave 1.47x C-logs and 1.26x C-wiki
docs/s; the parallel encode another 1.16x and 1.17x, at 3.5% and 1.4% more CPU per document.
