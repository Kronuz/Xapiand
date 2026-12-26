#!/usr/bin/env python3
"""query-fixed-cost A2: each change's mutant, its mechanism undone at the head with its counter kept.

  mutants.py TREE CHANGE

Rewrites TREE's sources in place for CHANGE (accept, gates, summary, resolver, schema, missing); exit 1 when the text to undo is not
found once. The test that must fail at each: tests/test_query_fixed_cost.cc.
"""

from __future__ import annotations

import sys
from pathlib import Path

MUTANTS: dict[str, list[tuple[str, str, str]]] = {
    # Every Accept value built again: the set is never found.
    "accept": [("src/server/search_views.cc",
                "\tif (const auto it = sets.find(header_value); it != sets.end()) {\n\t\treturn it->second;\n\t}\n",
                "")],
    # The fast path without its load (N12): a read passes while a delete is pending.
    "gates": [("src/server/search_views.cc", "\tif (!writes && gates.quiet()) {\n", "\tif (!writes) {\n")],
    # Every response finds its summary child in the family again.
    "summary": [("src/server/search_views.cc",
                 "\t\tif (child.status == status && child.method == method) {\n",
                 "\t\tif (false && child.status == status && child.method == method) {\n")],
    # No read hit: every read takes the resolver's coroutines.
    "resolver": [("src/index_resolver_lru.cc",
                  "\t\tif (it == resolve_index_lru.end()) {\n\t\t\treturn std::nullopt;\n\t\t}\n\t\tindex_settings = it->second;\n",
                  "\t\tif (true || it == resolve_index_lru.end()) {\n\t\t\treturn std::nullopt;\n\t\t}\n\t\tindex_settings = it->second;\n")],
    # The read Schema found by index alone: a new version, or a recreated index, is read with the old one.
    "schema": [("src/database/handler.cc",
                "\t\tif (it != built.end() && it->second.schema->get_const_schema() == schema && it->second.origin == origin) {\n",
                "\t\tif (it != built.end()) {\n")],
    # A miss thrown again: the GET and HEAD answer through the error mapping.
    "missing": [("src/database/handler.cc",
                 "\tco_return 0;   // no shard holds it: a miss is a value, not a throw\n",
                 "\tthrow engine::Error(engine::errc::doc_not_found, \"Document not found\");\n")],
}


def main() -> int:
    tree, change = Path(sys.argv[1]), sys.argv[2]
    for rel, old, new in MUTANTS[change]:
        p = tree / rel
        s = p.read_text()
        if s.count(old) != 1:
            print(f"{change}: {rel}: the text to undo is found {s.count(old)} times")
            return 1
        p.write_text(s.replace(old, new))
    return 0


if __name__ == "__main__":
    sys.exit(main())
