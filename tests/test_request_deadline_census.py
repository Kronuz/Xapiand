#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""The compiler's census of task's wait primitives in src (A4, A8; docs/mechanisms/request-deadline.md).

Copies the pinned task library from the build's include path, marks each wait primitive and each maker of an empty
token `[[deprecated("CENSUS:<kind>")]]`, and compiles every src translation unit with -fsyntax-only against that copy,
from the build tree's own commands: each use is a warning at its file and line, in any spelling. Prints FAIL when a
file's count of a kind differs from EXPECTED, when a wait it lists lies on no line of the note's table that one row
names (the wait gate's rows, tests/test_request_deadline_waits.py), when a unit does not compile, or when its control
(each kind in the spellings the text gate misses) is not reported as written. A new site updates EXPECTED, and a new
wait takes a row with its source of time. A site is a file, line and column. It cannot see a use inside a standard
template, a library's own waits, the standard library's blocking waits (harness/async_check.py), a time point built
by hand, a src function's defaulted token (seen at the default, not at the call: pool.h, index_delete.h:211,
single_flight.h:164), code in a preprocessor branch the build drops, or a use under a deprecation pragma.

  test_request_deadline_census.py [ROOT [BUILD]] [--jobs N]      BUILD (default ROOT/build) is configured with Ninja
"""

from __future__ import annotations

import argparse
import concurrent.futures
import importlib.util
import json
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

MARKS = [
    # (file, exact text, the kind it marks)
    ("task/sync.hh", "\tawaiter operator co_await() noexcept {", "event-await"),
    ("task/sync.hh", "\t[[nodiscard]] lock_awaiter lock() noexcept {", "lock-no-token"),
    ("task/sync.hh", "\t[[nodiscard]] cancellable_lock_awaiter lock(cancel_token t) noexcept {", "lock-token"),
    ("task/timing.hh", "[[nodiscard]] inline detail::sleep_awaiter sleep_until(", "sleep"),
    ("task/timing.hh", "[[nodiscard]] inline detail::sleep_awaiter sleep_for(", "sleep"),
    ("task/cancel.hh", "\tcancel_token() = default;", "empty-token"),
    ("task/timing.hh", "\tdeadline(S& s, time_point at, const cancel_token& parent = {})", "deadline-armed"),
    ("task/timing.hh", "\tcancel_token token() const noexcept { return source_.token(); }", "deadline-token"),
    (
        "task/cancel.hh",
        "\tcancel_callback(const cancel_token& t, G&& f) noexcept(std::is_nothrow_constructible_v<F, G>) : f_(",
        "cancel-callback",
    ),
    (
        "task_asio.hh",
        "[[nodiscard]] detail::asio_awaiter<Sig, std::decay_t<Init>> await_asio(Init&& init) {",
        "await-asio-no-token",
    ),
    (
        "task_asio.hh",
        "[[nodiscard]] detail::cancellable_asio_awaiter<Sig, std::decay_t<Init>> await_asio(Init&& init, cancel_token token) {",
        "await-asio-token",
    ),
]
# The kinds that wait: each site takes a row of the note's table.
WAITS = ("event-await", "lock-no-token", "lock-token", "sleep", "await-asio-no-token", "await-asio-token")

# Every site by kind and file, at the code this quest lands (reviews/request-deadline-architecture.md, the census).
EXPECTED = {
    "await-asio-no-token": {
        "src/cluster/joins.cc": 2,
        "src/cluster/node.cc": 1,
        "src/cluster/shard_map.cc": 8,
        "src/manager.cc": 2,
    },
    "await-asio-token": {"src/cluster/membership_node.cc": 2},
    "cancel-callback": {
        "src/database/index_delete.cc": 1,
        "src/database/shard.cc": 1,
        "src/database/wide_search.cc": 1,
        "src/single_flight.h": 1,
    },
    "deadline-armed": {"src/cluster/membership_root.cc": 1, "src/database/pool.cc": 2},
    "deadline-token": {
        "src/cluster/membership_root.cc": 1,
        "src/database/handler.cc": 1,
        "src/database/index_delete.cc": 1,
        "src/database/pool.cc": 4,
        "src/database/shard.cc": 1,
        "src/index_resolver_lru.cc": 1,
    },
    "empty-token": {
        "src/cluster/search_host.cc": 1,
        "src/database/handler.h": 1,
        "src/database/index_delete.cc": 8,
        "src/database/index_delete.h": 1,
        "src/database/pool.cc": 1,
        "src/database/pool.h": 5,
        "src/database/schemas_lru.cc": 4,
        "src/database/shard.cc": 5,
        "src/index_resolver_lru.cc": 3,
        "src/lua/processor.cc": 2,
        "src/server/http_relay.cc": 1,
        "src/server/search_views.cc": 7,
        "src/single_flight.h": 1,
    },
    "event-await": {
        "src/cluster/node.cc": 1,
        "src/cluster/write_route.cc": 6,
        "src/control_plane.h": 2,
        "src/database/index_delete.cc": 1,
        "src/database/shard.cc": 1,
        "src/database/wide_search.cc": 1,
        "src/single_flight.h": 1,
    },
    "lock-token": {"src/database/pool.cc": 2, "src/database/wide_search.cc": 1, "src/lua/processor.cc": 2},
    "sleep": {"src/database/index_delete.cc": 1, "src/database/shard.cc": 2, "src/manager.cc": 1},
}

# Every marked primitive, in the spellings the text gate misses (a reference, parentheses, a stored awaitable).
CONTROL = r"""
#include "task.hh"
#include "task_asio.hh"
task::task<int> control_asio() { co_return co_await task::await_asio<void(int)>([](auto done) { done(1); }); }
task::task<void> control(task::event& e, std::shared_ptr<task::event> p, task::async_mutex& m) {
	co_await e;
	auto& r = *p;
	co_await r;
	co_await (*p);
	auto stored = m.lock();
	auto g = co_await
		stored;
	co_await e; co_await e;
	auto g2 = co_await m.lock(task::cancel_token{});
	(void)co_await task::sleep_for(std::chrono::seconds(5), {});
	task::cancel_callback leave(task::cancel_token{}, [] {});
	(void)g; (void)g2;
}
"""
CONTROL_WANTS = {
    "event-await": 5,
    "lock-no-token": 1,
    "lock-token": 1,
    "sleep": 1,
    "empty-token": 3,
    "cancel-callback": 1,
    "await-asio-no-token": 1,
}
WARN = re.compile(r"^(?P<file>[^:\s]+):(?P<line>\d+):(?P<col>\d+): (?:warning|error): .*CENSUS:(?P<kind>[\w-]+)")


def marked(task: Path, out: Path) -> Path:
    """A copy of the task library at `task` with every primitive of MARKS deprecated."""
    copy = out / "task"
    if copy.exists():
        shutil.rmtree(copy)
    shutil.copytree(task, copy, ignore=shutil.ignore_patterns(".git"))
    for rel, old, kind in MARKS:
        p = copy / rel
        text = p.read_text()
        if text.count(old) != 1:
            sys.exit(f"FAIL census setup: {rel} does not hold exactly one {old.strip()[:60]!r}")
        head = old[: len(old) - len(old.lstrip())]
        body = old.lstrip()
        if body.startswith("[[nodiscard]]"):
            new = head + f'[[nodiscard, deprecated("CENSUS:{kind}")]]' + body[len("[[nodiscard]]") :]
        else:
            new = head + f'[[deprecated("CENSUS:{kind}")]] ' + body
        p.write_text(text.replace(old, new))
    return copy


def task_dir(units: list[dict[str, str]]) -> Path:
    """The include directory of the pinned task library, from the build's commands."""
    for unit in units:
        for a in shlex.split(unit["command"]):
            if (
                a.startswith("-I")
                and (Path(a[2:]) / "task/sync.hh").is_file()
                and (Path(a[2:]) / "task_asio.hh").is_file()
            ):
                return Path(a[2:])
    sys.exit("FAIL census setup: no include directory of the build holds task/sync.hh")


def syntax_only(command: str, task: Path, file: str | None = None) -> list[str]:
    args = shlex.split(command)
    if args[0] == "ccache":
        args = args[1:]
    out, skip = [args[0], f"-I{task}", "-fsyntax-only", "-ferror-limit=0", "-fno-color-diagnostics"], 0
    for a in args[1:]:
        if skip:
            skip -= 1
        elif a in ("-o", "-MT", "-MF"):
            skip = 1
        elif not (
            a in ("-c", "-MD", "-MMD")
            or a.startswith(("-W", "-fdiagnostics-color"))
            or (file is not None and a == args[-1])
        ):
            out.append(a)
    out += ["-Wno-everything", "-Wdeprecated-declarations", "-Wno-error"]
    if file is not None:
        out.append(file)
    return out


def run(args: list[str], cwd: str) -> str:
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True, check=False).stderr


def census(root: Path, build: Path, jobs: int) -> tuple[dict[tuple[str, int, int], set[str]], list[str]]:
    """Each site of src by (file, line, column) with its kinds, and the census's own failures."""
    compdb = json.loads(
        subprocess.run(["ninja", "-C", str(build), "-t", "compdb"], capture_output=True, text=True, check=True).stdout
    )
    units = [e for e in compdb if e["file"].startswith(str(root / "src") + "/") and e["file"].endswith(".cc")]
    print(f"{len(units)} translation units of src")
    out = build / "request_deadline_census"
    out.mkdir(exist_ok=True)
    task = marked(task_dir(units), out)
    failures = []

    control = out / "census_control.cc"
    control.write_text(CONTROL)
    pool_unit = next(e for e in units if e["file"].endswith("src/database/pool.cc"))
    err = run(syntax_only(pool_unit["command"], task, str(control)), pool_unit["directory"])
    sites = {
        (m.group("kind"), m.group("line"), m.group("col"))
        for line in err.splitlines()
        if (m := WARN.match(line)) and m.group("file").endswith("census_control.cc")
    }
    got: dict[str, int] = {}
    for kind, _, _ in sites:
        got[kind] = got.get(kind, 0) + 1
    if got != CONTROL_WANTS:
        failures.append(f"FAIL census control: the compiler reported {got}, not {CONTROL_WANTS}")

    found: dict[tuple[str, int, int], set[str]] = {}
    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        futures = {pool.submit(run, syntax_only(e["command"], task), e["directory"]): e for e in units}
        for f in concurrent.futures.as_completed(futures):
            err, unit = f.result(), futures[f]
            hard = [line for line in err.splitlines() if " error: " in line and "CENSUS:" not in line]
            if hard:
                failures.append(f"FAIL census: {unit['file']} did not compile: {hard[0]}")
            for line in err.splitlines():
                if m := WARN.match(line):
                    try:
                        rel = (Path(unit["directory"]) / m.group("file")).resolve().relative_to(root).as_posix()
                    except ValueError:
                        continue
                    if rel.startswith("src/"):
                        found.setdefault((rel, int(m.group("line")), int(m.group("col"))), set()).add(m.group("kind"))
    return found, failures


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("root", nargs="?", default=".")
    parser.add_argument("build", nargs="?")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    root = Path(args.root).resolve()
    build = Path(args.build).resolve() if args.build else root / "build"
    found, failures = census(root, build, args.jobs)
    text = {rel: (root / rel).read_text(errors="replace").splitlines() for rel, _, _ in found}

    by_kind: dict[str, dict[str, list[int]]] = {}
    for (rel, n, _), kinds in sorted(found.items()):
        for kind in kinds:
            by_kind.setdefault(kind, {}).setdefault(rel, []).append(n)
    for kind in sorted(set(by_kind) | set(EXPECTED)):
        files = by_kind.get(kind, {})
        print(f"== {kind}: {sum(map(len, files.values()))} sites in {len(files)} files")
        for rel in sorted(set(files) | set(EXPECTED.get(kind, {}))):
            lines = files.get(rel, [])
            want = EXPECTED.get(kind, {}).get(rel, 0)
            for n in lines:
                print(f"  {rel}:{n}: {text[rel][n - 1].strip()[:140]}")
            if len(lines) != want:
                failures.append(f"FAIL census: {rel} has {len(lines)} {kind} sites, EXPECTED {want}: lines {lines}")

    # Each wait lies on a line of the wait gate's table that exactly one row names.
    spec = importlib.util.spec_from_file_location(
        "request_deadline_waits", Path(__file__).resolve().parent / "test_request_deadline_waits.py"
    )
    assert spec is not None and spec.loader is not None
    gate = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(gate)
    matched, table, note_failures = gate.named(gate.sources(root), gate.note_of(root))
    failures += note_failures
    rows_of = {(rel, n): by for rel, n, _, by in matched}
    waits = 0
    for (rel, n, _), kinds in sorted(found.items()):
        for kind in sorted(kinds & set(WAITS)):
            waits += 1
            by = rows_of.get((rel, n))
            if by is None:
                failures.append(
                    f"FAIL census: {rel}:{n} {kind}: a wait on no line the gate matches: {text[rel][n - 1].strip()[:120]}"
                )
            elif len(by) != 1:
                failures.append(
                    f"FAIL census: {rel}:{n} {kind}: a wait named by {len(by)} rows of the table: {text[rel][n - 1].strip()[:120]}"
                )
    for failure in failures:
        print(failure)
    print(
        f"{waits} task waits, {sum(len(k) for k in found.values())} uses, {len(table)} rows, {len(failures)} failures"
    )
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
