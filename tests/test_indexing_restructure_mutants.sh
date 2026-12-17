#!/bin/sh
# Applies one mutant of the field plan to the checkout, builds and runs the test that must FAIL: the identity test,
# test_node's D92 table for a mutant of Serialize::exact's identity cases, the replicas test for a settings
# record's version (index_resolver_lru.cc), the shards test for a new id's placement, or test_loop_yield's restore
# case for the loop's per-object bound.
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
        "\t\tcomplete_specification(MsgPack());\n",
        "\t\tcomplete_specification(MsgPack());\n\t\tspecification.flags.complete = false;\n"),
    # A plan node emits under a wrong prefix; the identity check must fail.
    "wrong-prefix": ("src/database/schema/plan.cc",
        "\t\t\t\temit.update(index_spc);\n",
        "\t\t\t\temit.update(index_spc);\n\t\t\t\temit.prefix.field.push_back('x');\n"),
    # S2 step 2, objects: an object entry no stored field writes into is kept as an empty map, not erased.
    "nested-erase-kept": ("src/database/schema/plan.cc",
        "\t\tif (!touched && !value->empty()) {\n",
        "\t\tif (false) {\n"),
    # S2 step 2, arrays: an array's items after the first emit no terms or values.
    "array-items-unindexed": ("src/database/schema/plan.cc",
        "\t\t\t\tif (!value.is_null()) {\n",
        "\t\t\t\tif (!value.is_null() && step.n == 0) {\n"),
    # Scalars read in place: an integral float counts as an integer field's own; test_node's D92 table must fail.
    "float-as-integer": ("src/serialize_exact.h",
        "\t\t\t\t\treturn type == FieldType::floating && !std::isnan(value.f64());\n",
        "\t\t\t\t\treturn !std::isnan(value.f64());\n"),
    # The plan walk stores a uuid as given; the edges' non-canonical uuids must differ.
    "uuid-stored-raw": ("src/database/schema/plan.cc",
        "\treturn type == FieldType::uuid || type == FieldType::date || type == FieldType::datetime;\n",
        "\treturn type == FieldType::date || type == FieldType::datetime;\n"),
    # The plan walk stores a date as given; the edges' non-ISO dates (and C-logs' epochs) must differ.
    "date-stored-raw": ("src/database/schema/plan.cc",
        "\treturn type == FieldType::uuid || type == FieldType::date || type == FieldType::datetime;\n",
        "\treturn type == FieldType::uuid;\n"),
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
