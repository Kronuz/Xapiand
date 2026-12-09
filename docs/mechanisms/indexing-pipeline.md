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

`Schema::plan_walk` takes a document whole or not at all. It takes it when the root is a concrete, recursing,
non-namespace object and every field (after comments) is in the plan with a complete specification and a scalar
value (string, number, boolean or null). It then, per field in input order, inserts the stored value (the form
`stored_value` gives, which `store_item` also uses) and runs `index_item` under each emission specification. A null
is stored and indexes nothing, as the general walk's null case does. Otherwise it returns false having done nothing,
and the general walk takes the document.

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

tests/test_indexing_restructure.cc indexes the edge fixture and the speed-floor corpora (C-logs 200k, C-wiki 50k) as
a `RESTORE` prepares them, and compares each document's engine bytes (digests of the serialization, the terms and
the stored record) with golden files captured from the general walk at the branch base. It asserts that every
corpus document that leaves the schema unchanged takes the plan walk (`Schema::walk_counts`).
