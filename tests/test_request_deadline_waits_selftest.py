#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""The wait gate's self-test: each shape the gate claims to catch, added to src in memory, fails it.

A case adds one unbounded wait to a copy of src (a new file, a second wait on a line an existing row names, or a wait
inside the lambda of a matched statement) or changes the note, and runs the gate's check: the case is caught when the check fails with a failure the tree as it is
does not have. A case the gate passes prints FAIL. Also checks that the gate matches the RPC completions it once
missed (reviews/request-deadline-correctness.md R1).

  test_request_deadline_waits_selftest.py [ROOT]
"""

from __future__ import annotations

import importlib.util
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("request_deadline_waits", HERE / "test_request_deadline_waits.py")
assert spec is not None and spec.loader is not None
gate = importlib.util.module_from_spec(spec)
spec.loader.exec_module(gate)

NEW = "src/probe_slip.cc"
# (case, file, the wait appended in a function body); the shapes of reviews/request-deadline-design.md D1 and D2.
CASES = [
    ("a new file: async_mutex lock() with no token", NEW, "\tauto g = co_await m.lock();\n"),
    ("a new file: an event awaited through a member", NEW, "\tco_await state->done;\n"),
    ("a new file: a condition variable through a pointer", NEW, "\tcv->wait(lk);\n"),
    ("a new file: a future's get()", NEW, "\tf.get();\n"),
    ("a new file: a lock( split over two lines", NEW, "\tauto g = co_await m.lock(\n\t\ttask::cancel_token{});\n"),
    (
        "a new file: a fixed 5 s sleep",
        NEW,
        "\tco_await task::sleep_for(std::chrono::seconds(5), task::cancel_token{});\n",
    ),
    (
        "a new file: a SingleFlight declared with an initializer, joined",
        NEW,
        "SingleFlight<std::string, int> probe_loads{};\n\tauto v = co_await probe_loads.run(key, load);\n",
    ),
    ("a new file: an event awaited through a pointer", NEW, "\tco_await *probe_event;\n"),
    (
        "pool.cc: a second turn.lock( with an empty token",
        "src/database/pool.cc",
        "\tauto g2 = co_await turn.lock(task::cancel_token{});\n",
    ),
    ("index_delete.cc: a second co_await *wait", "src/database/index_delete.cc", "\tco_await *wait;\n"),
    ("single_flight.h: a second co_await *wake", "src/single_flight.h", "\tco_await *wake;\n"),
    ("shard_group.cc: a second cv.wait(lk", "src/database/shard_group.cc", "\tcv.wait(lk);\n"),
    (
        "shard.cc: a second pool_->pin(",
        "src/database/shard.cc",
        "\tauto p = co_await pool_->pin(key, task::cancel_token{});\n",
    ),
    (
        "search_views.cc: a request's resolve under cluster::unrequested (D5)",
        "src/server/search_views.cc",
        "\tauto endpoints = co_await XapiandManager::resolve_index_endpoints(endpoint, cluster::unrequested);\n",
    ),
    (
        "a new file: an asio timer armed with a fixed 5 s (D5)",
        NEW,
        (
            "\tauto timer = std::make_shared<asio::steady_timer>(io, std::chrono::seconds(5));\n"
            "\ttimer->async_wait([timer](const std::error_code&) {});\n"
        ),
    ),
    (
        "a new file: an asio timer rearmed by expires_after (D5)",
        NEW,
        "\ttimer_.expires_after(std::chrono::seconds(5));\n",
    ),
    (
        "a new file: an asio completion awaited (D5)",
        NEW,
        "\tauto v = co_await task::await_asio<void(int)>([&](auto done) { post(done); });\n",
    ),
    ("a new file: a body's push awaited with an empty token", NEW, "\tco_await to->push(std::move(chunk), {});\n"),
]
# (case, file, the text of the line a wait goes after, the wait): a wait inside a matched statement's lambda (D4).
INSIDE = [
    (
        "membership_root.cc: a wait inside read_applied's lambda (D4)",
        "src/cluster/membership_root.cc",
        "auto records = co_await group->read_applied([this](index_type& ix) {",
        "\t\t\t\tco_await *probe_event;",
    ),
    (
        "groups.cc: a wait inside on_node_gone's lambda (D4)",
        "src/cluster/groups.cc",
        "t.on_node_gone(l->index, [this, l](NodeId node) {",
        "\t\t\t\tco_await *probe_event;",
    ),
]
# The RPC completions the gate must match (R1): a file and a text of the statement.
MATCHED = [
    ("src/cluster/node.cc", "co_await pending->done"),
    ("src/cluster/write_route.cc", "co_await pending->done"),
    ("src/cluster/write_route.cc", "co_await state->done"),
]


def with_wait(files: dict[str, str], rel: str, text: str) -> dict[str, str]:
    out = dict(files)
    body = out.get(rel, '#include "task.hh"\n')
    out[rel] = body + "\ntask::task<void>\nprobe_unbounded()\n{\n" + text + "}\n"
    return out


def inside(files: dict[str, str], rel: str, after: str, text: str) -> dict[str, str]:
    lines = files[rel].split("\n")
    at = [i for i, line in enumerate(lines) if after in line]
    assert len(at) == 1, f"{rel} holds {len(at)} lines with {after!r}"
    out = dict(files)
    out[rel] = "\n".join(lines[: at[0] + 1] + [text] + lines[at[0] + 1 :])
    return out


def opened(note: str) -> str:
    """The note with its first row that is not open made open."""
    lines = note.split("\n")
    at = note[: note.index(gate.SECTION)].count("\n")
    for i in range(at, len(lines)):
        m = gate.ROW.match(lines[i])
        if m and not m.group(4).startswith("open:"):
            cells = lines[i].split("|")
            cells[-2] = " open: a probe's "
            lines[i] = "|".join(cells)
            return "\n".join(lines)
    raise AssertionError("the note has no row to open")


def main() -> int:
    root = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
    files, note = gate.sources(root), gate.note_of(root)
    baseline = set(gate.check(files, note)[0])
    slipped = 0

    def caught(name: str, case_files: dict[str, str], case_note: str) -> None:
        nonlocal slipped
        new = [f for f in gate.check(case_files, case_note)[0] if f not in baseline]
        if new:
            print(f"ok   {name}: {new[0][:160]}")
        else:
            print(f"FAIL slipped past the gate: {name}")
            slipped += 1

    for name, rel, text in CASES:
        caught(name, with_wait(files, rel, text), note)
    for name, rel, after, text in INSIDE:
        caught(name, inside(files, rel, after, text), note)
    caught("the note: a row made open", files, opened(note))
    found = gate.matches(files)
    for rel, text in MATCHED:
        if any(r == rel and text in s for r, _, s in found):
            print(f"ok   matched: {rel} `{text}`")
        else:
            print(f"FAIL not matched by the gate: {rel} `{text}`")
            slipped += 1
    print(f"{len(CASES) + len(INSIDE) + 1 + len(MATCHED)} cases, {slipped} failures")
    return 1 if slipped else 0


if __name__ == "__main__":
    sys.exit(main())
