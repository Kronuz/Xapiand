#!/usr/bin/env python3
# The `no-walk` check (D193 (1), Q7; docs/design/shard-group-host/start-store.md): a start reads the replica list and
# never walks the data directory. Fails on any of:
#   - `expand(Endpoint::cwd` in src (a pattern expanded by walking the data root);
#   - `indexes_under` in src/database (the walk the list replaced);
#   - a directory walk in src/database (directory_iterator, opendir/readdir, fts, ftw/nftw, glob, scan_directory)
#     outside the functions below, each named with what it walks.
# Run from the checkout's root: python3 -I harness/cluster/no_walk_check.py
import re
import subprocess
import sys

# (file, enclosing function): what the walk reads. Only the rebuild walks the data root, offline.
WALKS = {
    ("src/database/replica_list.cc", "RebuildWalk::walk"):
        "`xapiand replicas rebuild`'s offline walk of the data directory (Q8 (b)): a process that serves nothing",
    ("src/database/index_delete.cc", "index_delete::intents"):
        "the deleted indexes' directory (`.deleted`), never the data root",
    ("src/database/shard.cc", "has_bundle_files"):
        "one index's own directory, at its open",
}

WALK = re.compile(r"directory_iterator|\bopendir\s*\(|\breaddir\s*\(|\bfts_open\s*\(|\bn?ftw\s*\(|\bglob\s*\(|scan_directory\s*\(")
FUNCTION = re.compile(r"^(\t?)(?:[\w:<>,*&~ ]+\s+)?([A-Za-z_~][\w:]*)\s*\([^;]*$")
TYPE = re.compile(r"^(?:struct|class)\s+(\w+)")
CONTROL = {"if", "for", "while", "switch", "catch", "return", "sizeof", "decltype"}


def grep(pattern, paths):
    out = subprocess.run(["git", "grep", "-n", "-E", pattern, "--", *paths], capture_output=True, text=True)
    if out.returncode not in (0, 1):
        sys.exit(f"no-walk: git grep failed: {out.stderr.strip()}")
    return [line for line in out.stdout.splitlines() if line]


def enclosing(path, number):
    """The function whose body holds line `number` (1-based): `Type::name` for a member defined in its type."""
    with open(path, encoding="utf-8", errors="replace") as f:
        lines = f.read().split("\n")[:number]
    name = None
    for k in range(len(lines) - 1, -1, -1):
        m = FUNCTION.match(lines[k])
        if m and m.group(2) not in CONTROL:
            name = m.group(2)
            if m.group(1):  # defined inside a type's body: qualify it
                for j in range(k - 1, -1, -1):
                    t = TYPE.match(lines[j])
                    if t:
                        return f"{t.group(1)}::{name}"
            return name
    return name


def main():
    found = []
    for line in grep(r"expand\(Endpoint::cwd", ["src"]):
        found.append(f"{line}: a pattern expanded by walking the data root")
    for line in grep(r"indexes_under", ["src/database"]):
        found.append(f"{line}: the start's walk the replica list replaced")
    for line in grep(WALK.pattern, ["src/database"]):
        path, number, _ = line.split(":", 2)
        function = enclosing(path, int(number))
        if (path, function) not in WALKS:
            found.append(f"{line}: a directory walk in {function or 'no function'}, not one the check names")
    for f in found:
        print(f"no-walk: {f}")
    if found:
        print(f"no-walk: {len(found)} walk(s); a start reads the replica list (start-store.md L2, D193 (1))")
        return 1
    print(f"no-walk: none; {len(WALKS)} named walks read no data root at a start")
    return 0


if __name__ == "__main__":
    sys.exit(main())
