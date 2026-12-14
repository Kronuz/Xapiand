# Indexing pipeline: the field plan

> Status: CURRENT for S2 step 1 of docs/design/indexing-pipeline.md (quest indexing-restructure, phase 1). The
> general walk still takes what the plan does not cover; steps 2-7 move those kinds into the plan and delete it.

## What it does

`Schema::index` walks a document against its schema. For each field the general walk copies the root
specification, restarts it, feeds the field's properties (the feed cache), updates the prefixes and completes the
specification (`complete_specification`, which computes the partial index specifications), then indexes the value
and restores the root specification. All of that depends only on the schema snapshot and the field's name, not on
the document, so the field plan does it once per snapshot.

`IndexPlan` (src/database/schema/plan.h) holds, for each root field the schema types (and `_id`, `_version`), a
`FieldPlan`: the completed specification, one emission specification per partial index specification (what
`index_item_value` updates the specification to before each `index_item`), the concrete type and the store flag.

`Schema::plan_covers` decides on the raw object, before any root work, whether the plan takes the document whole:
the plan's root is a concrete, recursing, non-namespace object with no script, and every key (after comments) is
`_id` or a planned field, with a scalar value (string, number, boolean or null), and no stored key repeats. It
records the walk order the general walk would build: the object's keys (`_id` in place, its value the converted
document id), then `_id` if absent, then `_version` as null. A covered document skips the root's `default_spc`
copy, its feed, `dispatch_process_properties` and the `Fields` strings; the id's specification is the plan's
(`get_data_id` on the snapshot). If the id's placement changes the schema (a new id type), the general walk takes
the document from the plan's root specification.

`Schema::plan_walk` then, per field in order, packs the stored value (the form `stored_value` gives, which
`store_item` also uses) into one reused buffer, and runs `index_item` under each emission specification. A null is
stored and indexes nothing, as the general walk's null case does. The packed bytes are the ones `MsgPack::serialize`
gives for the tree the general walk builds by inserts; they are unpacked into one zone, since `Schema::index`
still returns a `MsgPack`. The planned fields live in the `Schema`, not the thread: the id's placement may await
between `plan_covers` and `plan_walk`.

A scalar is read in place. Every `MsgPack` built, copied or default-constructed allocates a body, an object and a
zone with its 8 KB chunk, so the walks build one only to hold a converted value: `index_item` keeps an optional
holder for a cast map or a number `Serialize::exact` changes, and `exact_unchanged` (src/serialize_exact.h) names
the values exact gives back as they are (a number already of the field's kind, a string for a string type; D92),
which are read directly. It is exact's own identity check, inline: `Serialize::exact` returns the value when it
holds. `Schema::index` builds the id and version holders only for the general walk, takes the stored object
from `plan_walk`'s return, and converts the id only when exact would change it. A date's stored ISO 8601 text is
packed as a string (`stored_datetime`), not through a `MsgPack`.

A planned document reserves its engine fields: the plan keeps the most fields a document of it declared
(`IndexPlan::doc_fields`), and `Schema::index` calls `engine::Document::reserve_fields` with it before the walk, so the
document's field vector and its name table are allocated once instead of growing per field.

The emitters are shared: `index_item(doc, spc, item, pos)` takes the specification to index under, so the general
walk passes its live one and the plan walk passes the plan's. There is one implementation of each type's terms and
values.

## Lifecycle

| State | Event | Effect |
|---|---|---|
| snapshot without a plan | a `Schema::index` with no mutable schema yet | `build_plan` feeds and completes each root field from the snapshot, read-only, and stores the plan in the root's data slot (`SchemaCache` kind `plan`) |
| snapshot with a plan | another document on the snapshot | the plan is read; no schema work per field |
| snapshot with a plan | a document the plan does not cover (new field, map, array, reserved key) | the general walk takes it; if it changes the schema, the round offers the change and later documents get a new snapshot |
| new snapshot | its first `Schema::index` | a new plan is built for it; the old plan goes with the old snapshot |
| `Schema::index` with a mutable schema (a new id type) | - | the general walk, since the plan describes the snapshot, not the change |

Building is idempotent: two threads may build the same snapshot's plan, and the last one stored wins. A completion
that would write the schema leaves no plan for the snapshot (checked after the build).

## Proof

`exact_unchanged` is proven with `Serialize::exact` by test_node's D92 table
(`test_exact_reads_a_value_as_its_type`). tests/test_indexing_restructure.cc indexes the edge fixture and the speed-floor corpora (C-logs 200k, C-wiki 50k) as
a `RESTORE` prepares them, and compares each document's engine bytes (digests of the serialization, the terms and
the stored record) with golden files captured from the general walk at the branch base. It asserts that every
corpus document that leaves the schema unchanged takes the plan walk (`Schema::walk_counts`).
