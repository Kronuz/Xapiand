#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""The wait gate (A4, A8; docs/mechanisms/request-deadline.md "Every wait the gate matches").

Every statement of src that the gate's patterns match must be named by exactly one row of the note's table, and each
row must name as many statements as it states: a row is `| file | `key` | ... |` (one statement of `file` that
contains `key`) or `| file | `key` ×N | ... |` (N of them). A statement is a line joined with its continuation lines
while a parenthesis is open. A row whose source of time is `open:` fails: a wait no bound ends yet. A new wait, a
second wait on a row's key, or a row whose wait moved or went prints FAIL. tests/test_request_deadline_waits_selftest.py
checks that the gate catches each shape it claims.

  test_request_deadline_waits.py [ROOT]
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

# The gate (reviews/cluster-design.md, "Converge ruling fourth check", W4): event awaits, async_mutex locks,
# condition-variable and future waits, sleeps, SingleFlight joins, catalog pins, read_applied and driver calls,
# proposals, take_turn, and deadlines built as `now() +`.
PATTERNS = [
    r"co_await \*",  # an awaitable through a pointer
    r"co_await \*?\w+(?:(?:->|\.)\w+)+\s*;",  # an event through a member
    r"co_await .*(?:\.|->)lock\(",  # async_mutex's lock, with or without a token
    r"(?:\.|->)lock\([^)]",  # a lock that takes a token
    r"(?:\.|->)wait(?:_for|_until)?\(",  # condition variables and futures
    r"^\s*\w+(?:\.|->)get\(\);",  # a future's get, its value dropped
    r"get_future\(\)\.get\(\)",
    r"\bsleep_(?:for|until)\(",  # sleeps
    r"pin_request\(|pin_chore\(|pool_?(?:\.|->)pin\(",
    r"read_applied\(",
    r"driver\(\)\.",
    r"(?:\.|->)propose\(",
    r"take_turn\(",
    r"now\(\)\s*\+",
]
# Names src declares whose uses are waits, in every declarator form: events (`co_await NAME`), futures
# (`NAME.get()`), SingleFlights (`NAME.run(`, `NAME.join(`).
EVENT = re.compile(r"task::event>*\s+(\w+)\s*[;{=(,)]")
FUTURE = re.compile(r"std::(?:shared_)?future<[^;]*?>\s+(\w+)|(\w+)\s*=\s*[^;]*get_future\(\)")
FLIGHT = re.compile(r"SingleFlight<[^;]*?>\s+(\w+)\s*[;{=(]")
COMMENT = re.compile(r"^\s*(//|\*|/\*)")
# A declaration or a definition's head names a wait without waiting; a log line names one in its text.
NOT_A_WAIT = re.compile(r"^\s*(task::task<[^>]*>\s+\w+\(|\w+::\w+\(.*\)\s*$|L_CALL\()")
STRING = re.compile(r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])\'')
SECTION = "## Every wait the gate matches"
ROW = re.compile(r"^\|\s*`?(src/[^|`]+?)`?\s*\|\s*`([^`]+)`(?:\s*×(\d+))?\s*\|[^|]*\|\s*([^|]*?)\s*\|\s*$")
CONTINUED = 8  # lines a statement may run past its first


def sources(root: Path) -> dict[str, str]:
    return {
        p.relative_to(root).as_posix(): p.read_text(errors="replace")
        for p in sorted((root / "src").rglob("*"))
        if p.suffix in (".cc", ".h", ".hh") and p.is_file()
    }


def note_of(root: Path) -> str:
    return (root / "docs/mechanisms/request-deadline.md").read_text()


def code_of(line: str) -> str:
    """The line before its `//` comment, a `//` inside a string literal kept."""
    stripped = STRING.sub(lambda m: "_" * len(m.group(0)), line)
    at = stripped.find("//")
    return line if at < 0 else line[:at]


def depth_of(code: str) -> int:
    bare = STRING.sub('""', code)
    return bare.count("(") - bare.count(")")


def statements(text: str) -> list[tuple[int, str]]:
    """Each line that is not a comment, joined with its continuation lines while a parenthesis is open."""
    lines = text.splitlines()
    out = []
    i = 0
    while i < len(lines):
        first = i
        if COMMENT.match(lines[i]) or "#include" in lines[i]:
            i += 1
            continue
        code = code_of(lines[i])
        depth = depth_of(code)
        parts = [code.rstrip()]
        while depth > 0 and i + 1 < len(lines) and i - first < CONTINUED:
            i += 1
            more = code_of(lines[i])
            depth += depth_of(more)
            parts.append(more.strip())
        out.append((first + 1, " ".join(parts)))
        i += 1
    return out


def names(pattern: re.Pattern[str], texts: list[str]) -> list[str]:
    return sorted({n for text in texts for m in pattern.finditer(text) for n in m.groups() if n})


def gate_of(files: dict[str, str], text: str) -> re.Pattern[str]:
    """The gate for one file's `text`: events and SingleFlights any file declares, futures this one does."""
    named = []
    if events := names(EVENT, list(files.values())):
        named.append(rf"co_await \*?(?:\w+(?:->|\.))*(?:{'|'.join(events)})\b(?!\s*\()")
    if futures := names(FUTURE, [text]):
        named.append(rf"\b(?:{'|'.join(futures)})(?:\.|->)get\(\)")
    if flights := names(FLIGHT, list(files.values())):
        named.append(rf"\b(?:{'|'.join(flights)})(?:\.|->)(?:run|join)\(")
    return re.compile("|".join(f"(?:{p})" for p in PATTERNS + named))


def matches(files: dict[str, str]) -> list[tuple[str, int, str]]:
    found = []
    for rel, text in files.items():
        gate = gate_of(files, text)
        for n, statement in statements(text):
            if not NOT_A_WAIT.match(statement) and gate.search(statement):
                found.append((rel, n, statement.strip()))
    return found


def rows(note: str) -> tuple[list[tuple[str, str, int, str]], list[str]]:
    if SECTION not in note:
        return [], [f"FAIL the note has no section {SECTION!r}"]
    body = note.split(SECTION, 1)[1].split("\n## ", 1)[0]
    table = []
    for line in body.splitlines():
        if m := ROW.match(line):
            table.append((m.group(1).strip(), m.group(2), int(m.group(3) or 1), m.group(4)))
    return table, []


def check(files: dict[str, str], note: str) -> tuple[list[str], int, int]:
    """The gate's failures over `files` and `note`, with its count of matches and of rows."""
    found = matches(files)
    table, failures = rows(note)
    named_by = [0] * len(table)
    for rel, n, statement in found:
        named = [i for i, (file, key, _, _) in enumerate(table) if file == rel and key in statement]
        if not named:
            failures.append(f"FAIL {rel}:{n}: a wait the table does not name: {statement}")
        elif len(named) > 1:
            keys = ", ".join(f"`{table[i][1]}`" for i in named)
            failures.append(f"FAIL {rel}:{n}: named by {len(named)} rows ({keys}): {statement}")
        for i in named:
            named_by[i] += 1
    for i, (file, key, count, source) in enumerate(table):
        if named_by[i] != count:
            failures.append(f"FAIL row {file} `{key}` names {named_by[i]} waits, not {count}")
        if source.startswith("open:"):
            failures.append(f"FAIL row {file} `{key}` is open: {source}")
    return failures, len(found), len(table)


def main() -> int:
    root = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
    failures, found, table = check(sources(root), note_of(root))
    for failure in failures:
        print(failure)
    print(f"{found} matches, {table} rows, {len(failures)} failures")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
