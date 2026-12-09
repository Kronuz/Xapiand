#!/bin/sh
# Applies one mutant of the field plan to the checkout, builds and runs the identity test, which must FAIL.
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
    # A plan node emits under a wrong prefix; the identity check must fail.
    "wrong-prefix": ("src/database/schema/plan.cc",
        "\t\t\t\t\temit.update(index_spc);\n",
        "\t\t\t\t\temit.update(index_spc);\n\t\t\t\t\temit.prefix.field.push_back('x');\n"),
    # Flat values: a slot's values in arrival order, not std::set's; the identity check must fail.
    "values-unsorted": ("src/database/schema/value.cc",
        "\tstd::sort(doc_values.begin(), doc_values.end());\n",
        ""),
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
trap 'mv -f "$path.orig" "$path"' EXIT
sh tests/test_indexing_restructure.sh build
sh tests/test_indexing_restructure.sh check
