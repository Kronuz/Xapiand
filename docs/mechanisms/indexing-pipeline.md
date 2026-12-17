# Indexing pipeline: the field plan

> Status: CURRENT for S2 steps 1-2 of docs/design/indexing-pipeline.md (quest indexing-restructure, phase 1). The
> general walk still takes what the plan does not cover; steps 3-7 move those kinds into the plan and delete it.

## What it does

`Schema::index` walks a document against its schema. For each field the general walk copies the root
specification, restarts it, feeds the field's properties (the feed cache), updates the prefixes and completes the
specification (`complete_specification`, which computes the partial index specifications), then indexes the value
and restores the root specification. All of that depends only on the schema snapshot and the field's name, not on
the document, so the field plan does it once per snapshot.

`IndexPlan` (src/database/schema/plan.h) is a tree of `FieldPlan` nodes, one per field the schema types at any
depth (and the root's `_id` and `_version`), each reached as the general walk reaches it: the parent's
specification, restarted, fed and its prefixes updated. A typed scalar holds its completed specification and one
emission specification per partial index specification (what `index_item_value` updates the specification to
before each `index_item`). A typed object holds its fed specification, the start of its children's, and its
children by name. Each node keeps its concrete type, its store flag and whether the schema marks it an array. A
field its parent ignores, and any field below a parent that does not recurse, is not planned (the general walk
stores it whole).

`Schema::plan_covers` decides on the raw object, before any root work, whether the plan takes the document whole:
the plan's root is a concrete, recursing, non-namespace object with no script, and every key (after comments) is
`_id` with a scalar or a planned field whose node takes its value (`plan_cover`): a scalar or null under a typed
scalar, a null or a map under an object (its keys planned the same way, recursively), an array under an array
node (its items each taken in place, nested arrays too). No key repeats: MsgPack's fill keeps a repeated key once,
with its last value, before any iteration reads it. It records the walk as a step list: each stored entry's key,
each map's and array's header with its entry count, and each item with its node and array position. The root's
keys come first in order, then `_id` if absent, then `_version` as null. An object entry that no stored field
writes into stays undefined and the general walk erases it, so its key and header become skips; a stored field
whose own entry is erased still makes its parent a map. An array item that would stay undefined (a non-empty map
with no stored field) is not covered. A covered document skips the root's `default_spc` copy, its feed,
`dispatch_process_properties` and the `Fields` strings; the id's specification is the plan's (`get_data_id` on the
snapshot). A plan needs `_id` with a concrete type, so the id's placement never changes the schema on the plan
walk; a new id with no shard to place it in is refused on both walks.

`Schema::plan_walk` then runs the steps in order: it packs each key and header, and for each item the stored
value (the form `stored_value` gives, which `store_item` also uses) into one reused buffer, and runs `index_item`
under each emission specification at the item's array position. A null is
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

The emitters are shared: `index_item(doc, spc, item, pos)` takes the specification to index under, so the general
walk passes its live one and the plan walk passes the plan's. There is one implementation of each type's terms and
values.

## Lifecycle

| State | Event | Effect |
|---|---|---|
| snapshot without a plan | a `Schema::index` with no mutable schema yet | `build_plan` feeds each field at any depth from the snapshot, completes each typed scalar, read-only, and stores the plan in the root's data slot (`SchemaCache` kind `plan`) |
| snapshot with a plan | another document on the snapshot | the plan is read; no schema work per field |
| snapshot with a plan | a document the plan does not cover (new field, cast or reserved key, an array where the schema has none) | the general walk takes it; if it changes the schema, the round offers the change and later documents get a new snapshot |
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
