#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""The wait gate (A8, docs/mechanisms/request-deadline.md "Every wait the gate matches").

Every line of src that the gate's patterns match must be named by a row of the note's table, and every row must
name a line: a row is `| file | `key` | ... |`, and it names each line of `file` that the gate matches and that
contains `key`. A new wait, or a row whose wait moved or went, prints FAIL.

  test_request_deadline_waits.py [ROOT]
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

# The gate (reviews/cluster-design.md, "Converge ruling fourth check", W4): event awaits, async_mutex locks,
# condition-variable and future waits, SingleFlight joins, catalog pins, read_applied and driver calls, take_turn,
# and deadlines built as `now() +`.
PATTERNS = [
    r"co_await \*",
    r"co_await (done|wake)\b",
    r"\.lock\([^)]",
    r"\.wait\(|\.wait_for\(|\.wait_until\(",
    r"pin_request\(|pin_chore\(|pool_?(\.|->)pin\(",
    r"read_applied\(",
    r"driver\(\)\.",
    r"take_turn\(",
    r"now\(\) \+",
]
# SingleFlight joins: `NAME.run(` and `NAME.join(` for every SingleFlight that src declares, found from the type.
FLIGHT = re.compile(r"SingleFlight<.*>\s+(\w+)\s*;")
COMMENT = re.compile(r"^\s*(//|\*|/\*)")
# A declaration or a definition's head names a wait without waiting; a log line names one in its text.
NOT_A_WAIT = re.compile(r"^\s*(task::task<[^>]*>\s+\w+\(|\w+::\w+\(.*\)\s*$|L_CALL\()")
SECTION = "## Every wait the gate matches"
ROW = re.compile(r"^\|\s*`?(src/[^|`]+?)`?\s*\|\s*`([^`]+)`\s*\|")


def sources(root: Path) -> list[Path]:
    return [p for p in sorted((root / "src").rglob("*")) if p.suffix in (".cc", ".h", ".hh") and p.is_file()]


def matches(root: Path) -> list[tuple[str, int, str]]:
    flights = sorted({m.group(1) for p in sources(root) for m in FLIGHT.finditer(p.read_text(errors="replace"))})
    joins = [rf"\b({'|'.join(flights)})\.(run|join)\("] if flights else []
    gate = re.compile("|".join(f"(?:{p})" for p in PATTERNS + joins))
    found = []
    for path in sources(root):
        rel = path.relative_to(root).as_posix()
        for n, line in enumerate(path.read_text(errors="replace").splitlines(), 1):
            if COMMENT.match(line) or NOT_A_WAIT.match(line) or "#include" in line:
                continue
            if gate.search(line.split("//")[0]):
                found.append((rel, n, line.strip()))
    return found


def rows(root: Path) -> list[tuple[str, str]]:
    text = (root / "docs/mechanisms/request-deadline.md").read_text()
    if SECTION not in text:
        print(f"FAIL the note has no section {SECTION!r}")
        return []
    body = text.split(SECTION, 1)[1].split("\n## ", 1)[0]
    return [(m.group(1).strip(), m.group(2)) for line in body.splitlines() if (m := ROW.match(line))]


def main() -> int:
    root = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
    found = matches(root)
    table = rows(root)
    failures = 0
    used = set()
    for rel, n, line in found:
        named = [i for i, (file, key) in enumerate(table) if file == rel and key in line]
        if not named:
            print(f"FAIL {rel}:{n}: a wait the table does not name: {line}")
            failures += 1
        used.update(named)
    for i, (file, key) in enumerate(table):
        if i not in used:
            print(f"FAIL row {file} `{key}` names no wait the gate matches")
            failures += 1
    print(f"{len(found)} matches, {len(table)} rows, {failures} failures")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
