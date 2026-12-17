#!/bin/sh
# Applies one mutant of the field plan or its memo to the checkout, builds and runs the test that must FAIL: the
# identity test, test_node's D92 table for a mutant of Serialize::exact's identity cases, the replicas test for a
# settings record's version (index_resolver_lru.cc), the shards test for a new id's placement, or test_loop_yield's
# restore case for the loop's per-object bound.
#   test_indexing_restructure_mutants.sh NAME     (XAPIAND_IR_CORPORA as for test_indexing_restructure.sh)
# The source is restored on exit; a mutant that does not apply exits 3 with no FAIL line.
set -eu
name=${1:?usage: $0 NAME}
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
    # The memo read under a root reserved key the walk processed (H1); edge 68's root `_store: false` must differ.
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
elif [ "$path" = src/index_resolver_lru.cc ] || [ "$name" = shards-unchecked ]; then
	if [ "$name" = shards-unchecked ]; then t=shards; else t=replicas; fi
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	cmake --build "$B" --target "xapiand_test_indexing_restructure_$t"
	"$(find "$B" -name "xapiand_test_indexing_restructure_$t" -type f -perm -u+x | head -1)"
else
	sh tests/test_indexing_restructure.sh build
	sh tests/test_indexing_restructure.sh check
fi
