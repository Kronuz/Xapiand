#!/bin/sh
# Applies one mutant of the field plan or its memo to the checkout, builds and runs the test that must FAIL: the
# identity test, test_node's D92 table for a mutant of Serialize::exact's identity cases, the replicas test for a
# settings record's version (index_resolver_lru.cc), the shards test for a new id's placement, test_loop_yield's
# restore case for the loop's per-object bound, or test_feed_cache_root_keys for the feed cache and the memo's
# root-key conjunct.
#   test_indexing_restructure_mutants.sh NAME     (XAPIAND_IR_CORPORA as for test_indexing_restructure.sh)
#   test_indexing_restructure_mutants.sh --equivalent NAME...
#                                                 each mutant in turn; every one must leave the identity test passing
# The source is restored on exit; a mutant that does not apply exits 3 with no FAIL line. The memo's accept set
# (docs/mechanisms/indexing-pipeline.md) has one mutant per conjunct: it drops that conjunct, widening the set.
set -eu
if [ "${1:-}" = --equivalent ]; then
	shift
	logs=${JOB_OUT:-${BUILD:-build}}
	status=0
	for m in "$@"; do
		if sh "$0" "$m" >"$logs/equivalent-$m.log" 2>&1; then
			echo "equivalent: $m leaves every identity digest unchanged"
		else
			echo "FAIL: $m changes the identity test's output or does not apply (exit $?, $logs/equivalent-$m.log)"
			status=1
		fi
	done
	exit $status
fi
name=${1:?usage: $0 NAME | --equivalent NAME...}
path=$(python3 - "$name" <<'PY'
import sys
name = sys.argv[1]
mutants = {
    # D1: the plan builder leaves a field's specification uncompleted; the coverage check must fail.
    "uncompleted": ("src/database/schema/plan.cc",
        "\t\t\tcomplete_specification(MsgPack());\n",
        "\t\t\tcomplete_specification(MsgPack());\n\t\t\tspecification.flags.complete = false;\n"),
    # A plan entry emits under a wrong prefix; the identity check must fail.
    "wrong-prefix": ("src/database/schema/plan.cc",
        "\t\t\t\t\temit.update(index_spc);\n",
        "\t\t\t\t\temit.update(index_spc);\n\t\t\t\t\temit.prefix.field.push_back('x');\n"),
    # Scalars read in place: an integral float counts as an integer field's own; test_node's D92 table must fail.
    "float-as-integer": ("src/serialize_exact.h",
        "\t\t\t\t\treturn type == FieldType::floating && !std::isnan(value.f64());\n",
        "\t\t\t\t\treturn !std::isnan(value.f64());\n"),
    # The memo stores a value as given; the edges' non-canonical uuids and non-ISO dates, and C-logs' epochs,
    # must differ.
    "memo-stored-raw": ("src/database/schema/plan.cc",
        "\t\tauto form = object.is_null() ? std::nullopt : stored_form(field->type, object);\n",
        "\t\tstd::optional<std::string> form;\n"),
    # The memo read under a root reserved key the walk processed (H1); test_feed_cache_root_keys must fail.
    "memo-under-root-key": ("src/database/schema/index.cc",
        "\t\t\tif (plan && plan->usable && !mut_schema && fields.size() == object.size()) {\n",
        "\t\t\tif (plan && plan->usable && !mut_schema) {\n"),
    # The memo's document declares its fields in reverse, its stored record kept in order (K1); the identity
    # check must fail on `all` and `terms` with the stored-record column equal.
    "field-order": ("src/database/schema/index.cc",
        "\t\tindex_fields(properties, doc, data_ptr, fields);\n\t\tmemo_ = nullptr;\n",
        "\t\tif (memo_ != nullptr) {\n"
        "\t\t\tFields reversed(fields.rbegin(), fields.rend());\n"
        "\t\t\tindex_fields(properties, doc, data_ptr, reversed);\n"
        "\t\t\tif (data_ptr->is_map()) {\n"
        "\t\t\t\tMsgPack ordered = MsgPack::MAP();\n"
        "\t\t\t\tfor (const auto& field : fields) {\n"
        "\t\t\t\t\tif (auto it = data_ptr->find(field.first); it != data_ptr->end()) { ordered[field.first] = it.value(); }\n"
        "\t\t\t\t}\n"
        "\t\t\t\tfor (auto it = data_ptr->begin(); it != data_ptr->end(); ++it) {\n"
        "\t\t\t\t\tif (ordered.find(it->str_view()) == ordered.end()) { ordered[it->str_view()] = it.value(); }\n"
        "\t\t\t\t}\n"
        "\t\t\t\t*data_ptr = std::move(ordered);\n"
        "\t\t\t}\n"
        "\t\t} else {\n"
        "\t\t\tindex_fields(properties, doc, data_ptr, fields);\n"
        "\t\t}\n"
        "\t\tmemo_ = nullptr;\n"),
    # e2: on an unwritten schema the root's specification is not the plan's but unfed; the identity check must fail.
    "root-spc-unfed": ("src/database/schema/index.cc",
        "\t\t\t\tspecification = plan->root_spc;\n",
        "\t\t\t\tspecification = default_spc;\n\t\t\t\tspecification.slot = DB_SLOT_ROOT;\n"),
    # The memo's accept set, one mutant per conjunct (architecture review, third opening, rows 1-30).
    # 1: the plan is read on entry even when this Schema already wrote the schema.
    "entry-written": ("src/database/schema/index.cc",
        "\t\t\tif (!mut_schema) {\n\t\t\t\tplan = get_plan();",
        "\t\t\tif (true) {\n\t\t\t\tplan = get_plan();"),
    # 2: the memo turns on whatever the plan's root is.
    "usable-ignored": ("src/database/schema/index.cc",
        "if (plan && plan->usable && !mut_schema && fields.size() == object.size()) {",
        "if (plan && !mut_schema && fields.size() == object.size()) {"),
    # 3: the memo turns on after the root keys wrote the schema.
    "memo-after-root-write": ("src/database/schema/index.cc",
        "if (plan && plan->usable && !mut_schema && fields.size() == object.size()) {",
        "if (plan && plan->usable && fields.size() == object.size()) {"),
    # 5: the memo is asked before the comment, unrecursed and ignored names return.
    "memo-before-skips": ("src/database/schema/index.cc",
        "\tif (is_comment(name)) {\n\t\treturn;  // skip comments",
        "\tif (index_memo(parent_properties, object, parent_data, doc, name)) {\n\t\treturn;\n\t}\n\n\tif (is_comment(name)) {\n\t\treturn;  // skip comments"),
    # 6 (N2): the memo is read after this document wrote the schema.
    "guard-written": ("src/database/schema/plan.cc",
        "\tif (memo_ == nullptr || mut_schema || parent_properties != schema.get()) {\n",
        "\tif (memo_ == nullptr || parent_properties != schema.get()) {\n"),
    # 7 (G1): the memo is read below the root: a nested key equal to a planned root field takes the root's entry.
    "memo-below-root": ("src/database/schema/plan.cc",
        "\tif (memo_ == nullptr || mut_schema || parent_properties != schema.get()) {\n",
        "\tif (memo_ == nullptr || mut_schema) {\n"),
    # 8: the memo takes maps and arrays as one item.
    "scalar-any": ("src/database/schema/plan.cc",
        "\tconst auto* field = plain_scalar(object) ? memo_->find(name) : nullptr;\n",
        "\tconst auto* field = memo_->find(name);\n"),
    # The memo stores nothing for a null (the walk stores it).
    "null-unstored": ("src/database/schema/plan.cc",
        "\tif (field->store) {\n\t\tauto form",
        "\tif (field->store && !object.is_null()) {\n\t\tauto form"),
    # 9-13: the plan is usable whatever the root's concreteness, recursion, namespace, type or script.
    "usable-unconcrete": ("src/database/schema/plan.cc",
        "plan->usable = root_spc.flags.concrete && root_spc.flags.recurse",
        "plan->usable = root_spc.flags.recurse"),
    "usable-unrecursed": ("src/database/schema/plan.cc",
        "plan->usable = root_spc.flags.concrete && root_spc.flags.recurse && ",
        "plan->usable = root_spc.flags.concrete && "),
    "usable-namespace": ("src/database/schema/plan.cc",
        "root_spc.flags.recurse && !root_spc.flags.is_namespace\n",
        "root_spc.flags.recurse\n"),
    "usable-any-type": ("src/database/schema/plan.cc",
        "\t\t&& root_spc.sep_types[SPC_CONCRETE_TYPE] == FieldType::object\n",
        ""),
    "usable-scripted": ("src/database/schema/plan.cc",
        "\t\t&& !root_spc.script\n",
        ""),
    # 14, 15: any root key is a plan candidate, reserved or dotted.
    "plan-reserved-names": ("src/database/schema/plan.cc",
        "name == ID_FIELD_NAME || name == VERSION_FIELD_NAME\n\t\t\t\t|| (is_valid(name) && name.find(DB_OFFSPRING_UNION) == std::string_view::npos);",
        "name.find(DB_OFFSPRING_UNION) == std::string_view::npos;"),
    "plan-dotted-names": ("src/database/schema/plan.cc",
        "|| (is_valid(name) && name.find(DB_OFFSPRING_UNION) == std::string_view::npos);",
        "|| is_valid(name);"),
    # 16: a field the feed does not find is planned.
    "plan-unfound": ("src/database/schema/plan.cc",
        "\t\t\tif (!feed_subproperties(properties, name, false)) {\n\t\t\t\tcontinue;\n\t\t\t}\n",
        "\t\t\tfeed_subproperties(properties, name, false);\n"),
    # 17: a root field with no type is completed.
    "plan-unconcrete-completed": ("src/database/schema/plan.cc",
        "\t\t\tif (!specification.flags.concrete) {\n\t\t\t\tcontinue;\n\t\t\t}\n\t\t\tcomplete_specification",
        "\t\t\tcomplete_specification"),
    # 18-29: `plannable` without one conjunct.
    "plannable-unconcrete": ("src/database/schema/plan.cc",
        "return spc.flags.concrete && spc.flags.complete\n",
        "return spc.flags.complete\n"),
    "plannable-incomplete": ("src/database/schema/plan.cc",
        "return spc.flags.concrete && spc.flags.complete\n",
        "return spc.flags.concrete\n"),
    "plannable-empty-type": ("src/database/schema/plan.cc",
        "\t\t&& type != FieldType::empty && type != FieldType::object",
        "\t\t&& type != FieldType::object"),
    "plannable-object": ("src/database/schema/plan.cc",
        "type != FieldType::empty && type != FieldType::object && type != FieldType::foreign",
        "type != FieldType::empty && type != FieldType::foreign"),
    "plannable-foreign-type": ("src/database/schema/plan.cc",
        "type != FieldType::object && type != FieldType::foreign\n",
        "type != FieldType::object\n"),
    "plannable-foreign-slot": ("src/database/schema/plan.cc",
        "\t\t&& spc.sep_types[SPC_FOREIGN_TYPE] != FieldType::foreign && spc.endpoint.empty()\n",
        "\t\t&& spc.endpoint.empty()\n"),
    "plannable-endpoint": ("src/database/schema/plan.cc",
        "\t\t&& spc.sep_types[SPC_FOREIGN_TYPE] != FieldType::foreign && spc.endpoint.empty()\n",
        "\t\t&& spc.sep_types[SPC_FOREIGN_TYPE] != FieldType::foreign\n"),
    "plannable-namespace": ("src/database/schema/plan.cc",
        "\t\t&& !spc.flags.is_namespace && !spc.flags.partial_paths",
        "\t\t&& !spc.flags.partial_paths"),
    "plannable-partial-paths": ("src/database/schema/plan.cc",
        "!spc.flags.is_namespace && !spc.flags.partial_paths && !spc.flags.inside_namespace",
        "!spc.flags.is_namespace && !spc.flags.inside_namespace"),
    "plannable-inside-namespace": ("src/database/schema/plan.cc",
        "!spc.flags.partial_paths && !spc.flags.inside_namespace\n",
        "!spc.flags.partial_paths\n"),
    "plannable-uuid-field": ("src/database/schema/plan.cc",
        "\t\t&& !spc.flags.uuid_field\n",
        "\n"),
    "plannable-scripted": ("src/database/schema/plan.cc",
        "\t\t&& !spc.script\n",
        ""),
    # 30: a build whose completion wrote the schema keeps its fields.
    "plan-written-kept": ("src/database/schema/plan.cc",
        "\t\tmut_schema.reset();\n\t\tplan->fields.clear();\n",
        "\t\tmut_schema.reset();\n"),
    # The plan build feeds through the feed cache (U1): the probe's uuid-field documents after the first must change.
    "plan-feed-cached": ("src/database/schema/plan.cc",
        "feed_subproperties(properties, name, false)",
        "feed_subproperties(properties, name)"),
    # The feed cache serves a field fed under a document's reserved keys (F-FC); test_feed_cache_root_keys must fail.
    "feed-cache-replay": ("src/database/schema/walk.h",
        "\tcached = cached && !specification.flags.document_keys;\n",
        ""),
    # A shard settings record without `_version` keeps no version (review F3); the replicas test must fail.
    "replicas-record-only": ("src/index_resolver_lru.cc",
        "\tshard.version = settings_version(endpoint, obj, version_ser);\n",
        "\tif (obj.find(VERSION_FIELD_NAME) != obj.end()) {\n\t\tshard.version = settings_version(endpoint, obj, version_ser);\n\t}\n"),
    # A new id is placed among zero shards (review F7, UBSan); the shards test must fail.
    "shards-unchecked": ("src/database/schema/index.cc",
        "\t\t\tif (n_shards == 0) {\n\t\t\t\tTHROW(Error, \"No shard to place a new '{}' in\", ID_FIELD_NAME);\n\t\t\t}\n",
        ""),
    # Every RESTORE write runs on the loop; test_loop_yield's per-object bound on the loop's allocations must fail.
    "loop-serial": ("src/database/handler.h",
        "\tstd::atomic<bool> serial{false};\n",
        "\tstd::atomic<bool> serial{true};\n"),
}
if name not in mutants:
    print(f"unknown mutant {name}; known: {', '.join(mutants)}", file=sys.stderr)
    sys.exit(3)
path, old, new = mutants[name]
src = open(path).read()
if src.count(old) != 1:
    print(f"mutant {name} does not apply to {path}", file=sys.stderr)
    sys.exit(3)
open(path + ".orig", "w").write(src)
open(path, "w").write(src.replace(old, new))
print(f"mutant {name} applied to {path}", file=sys.stderr)
print(path)
PY
)
# touch: mv keeps the original's older mtime, so the next build in a shared slot would keep the mutant's objects
trap 'mv -f "$path.orig" "$path" && touch "$path"' EXIT
B=${BUILD:-build}
if [ "$path" = src/serialize_exact.h ]; then
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	cmake --build "$B" --target xapiand_test_node
	"$(find "$B" -name xapiand_test_node -type f -perm -u+x | head -1)" test_exact_reads_a_value_as_its_type
elif [ "$name" = loop-serial ]; then
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	cmake --build "$B" --target xapiand_test_loop_yield
	(cd "$B" && "$(find . -name xapiand_test_loop_yield -type f -perm -u+x | head -1)" test_a_restore_prepares_and_writes_its_objects_off_its_loop)
elif [ "$name" = feed-cache-replay ] || [ "$name" = memo-under-root-key ]; then
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	cmake --build "$B" --target xapiand_test_feed_cache_root_keys
	"$(find "$B" -name xapiand_test_feed_cache_root_keys -type f -perm -u+x | head -1)"
elif [ "$path" = src/index_resolver_lru.cc ] || [ "$name" = shards-unchecked ]; then
	if [ "$name" = shards-unchecked ]; then t=shards; else t=replicas; fi
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	cmake --build "$B" --target "xapiand_test_indexing_restructure_$t"
	"$(find "$B" -name "xapiand_test_indexing_restructure_$t" -type f -perm -u+x | head -1)"
else
	sh tests/test_indexing_restructure.sh build
	sh tests/test_indexing_restructure.sh check
fi
