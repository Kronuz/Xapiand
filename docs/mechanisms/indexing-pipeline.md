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
field.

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

## Proof

`exact_unchanged` is proven with `Serialize::exact` by test_node's D92 table
(`test_exact_reads_a_value_as_its_type`). tests/test_indexing_restructure.cc indexes the edge fixture and the
speed-floor corpora (C-logs 200k, C-wiki 50k) as a `RESTORE` prepares them, and compares each document's digests
with golden files captured from the walk at the branch base: its serialization up to the order of terms inside a
field (the one order the index erases; fields stay in arrival order) with the schema it writes, its terms, and its
stored record. The journal line's bytes are not pinned. It asserts that every root field of each corpus document
that leaves the schema unchanged takes the memo (`Schema::walk_counts`: fields taken and missed). Mutants (tests/test_indexing_restructure_mutants.sh):
`uncompleted` fails the coverage assertion; `wrong-prefix`, `memo-stored-raw`, `field-order` and
`root-spc-unfed` the identity.
