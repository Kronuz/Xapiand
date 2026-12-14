#!/bin/sh
# Applies one mutant of the field plan to the checkout, builds and runs the test that must FAIL: the identity test,
# test_node's D92 table for a mutant of Serialize::exact's identity cases, or the record test for `_version` (D203 O1).
#   test_indexing_restructure_mutants.sh NAME     (XAPIAND_IR_CORPORA as for test_indexing_restructure.sh)
# The source is restored on exit; a mutant that does not apply exits 3 with no FAIL line.
set -eu
name=${1:?usage: $0 NAME}
spec=$(python3 - "$name" <<'PY'
import sys
name = sys.argv[1]
mutants = {
    # D1: the plan builder leaves a field's specification uncompleted; the coverage check must fail.
    "uncompleted": ("src/database/schema/plan.cc",
        "\t\t\tcomplete_specification(MsgPack());\n",
        "\t\t\tcomplete_specification(MsgPack());\n\t\t\tspecification.flags.complete = false;\n", "identity"),
    # A plan node emits under a wrong prefix; the identity check must fail.
    "wrong-prefix": ("src/database/schema/plan.cc",
        "\t\t\t\t\temit.update(index_spc);\n",
        "\t\t\t\t\temit.update(index_spc);\n\t\t\t\t\temit.prefix.field.push_back('x');\n", "identity"),
    # Scalars read in place: an integral float counts as an integer field's own; test_node's D92 table must fail.
    "float-as-integer": ("src/serialize_exact.h",
        "\t\t\t\t\treturn type == FieldType::floating && !std::isnan(value.f64());\n",
        "\t\t\t\t\treturn !std::isnan(value.f64());\n", "node"),
    # O1: the general walk stores `_version` again; the record test must fail.
    "version-stored-general": ("src/database/schema/index.cc",
        "index_fields(properties, doc, data_ptr, fields, version_field);",
        "index_fields(properties, doc, data_ptr, fields);", "version"),
    # O1: the plan walk stores `_version` (null) again; the record test must fail.
    "version-stored-plan": ("src/database/schema/plan.cc",
        "\treturn has_id || add(plan.id, nullptr);\n",
        "\tstatic const MsgPack nil = MsgPack::NIL();\n\treturn (has_id || add(plan.id, nullptr)) && add(plan.version, &nil);\n", "version"),
}
if name not in mutants:
    print(f"unknown mutant {name}; known: {', '.join(mutants)}", file=sys.stderr)
    sys.exit(3)
path, old, new, test = mutants[name]
src = open(path).read()
if src.count(old) != 1:
    print(f"mutant {name} does not apply to {path}", file=sys.stderr)
    sys.exit(3)
open(path + ".orig", "w").write(src)
open(path, "w").write(src.replace(old, new))
print(f"mutant {name} applied to {path}", file=sys.stderr)
print(path, test)
PY
)
path=${spec% *}
test=${spec#* }
trap 'mv -f "$path.orig" "$path"' EXIT
B=${BUILD:-build}
if [ "$test" = node ]; then
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	cmake --build "$B" --target xapiand_test_node
	"$(find "$B" -name xapiand_test_node -type f -perm -u+x | head -1)" test_exact_reads_a_value_as_its_type
elif [ "$test" = version ]; then
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	cmake --build "$B" --target xapiand_test_indexing_restructure_version
	"$(find "$B" -name xapiand_test_indexing_restructure_version -type f -perm -u+x | head -1)"
else
	sh tests/test_indexing_restructure.sh build
	sh tests/test_indexing_restructure.sh check
fi
