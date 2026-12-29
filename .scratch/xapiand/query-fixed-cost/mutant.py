#!/usr/bin/env python3
"""query-fixed-cost A2: a one-byte mutant of a binary, for idcross.py's fails-without.

  mutant.py BINARY OUT LITERAL AT BYTE

Copies BINARY to OUT with byte AT of the NUL-delimited string LITERAL (it must occur exactly once) set to BYTE, then
signs OUT ad hoc (macOS). With LITERAL `aggregations` (the search response's key, RESPONSE_AGGREGATIONS, used once in
src/server/search_views.cc) every search with a body answers one byte differently, nothing else changes.
"""

from __future__ import annotations

import shutil
import subprocess
import sys


def main() -> int:
    binary, out, literal, at, byte = sys.argv[1:]
    data = bytearray(open(binary, "rb").read())
    needle = b"\0" + literal.encode() + b"\0"
    first = data.find(needle)
    if first < 0 or data.find(needle, first + 1) >= 0:
        raise SystemExit(f"{literal!r} must occur once as a string in {binary}")
    i = first + 1 + int(at)
    old = data[i]
    data[i] = ord(byte)
    with open(out, "wb") as fh:
        fh.write(data)
    shutil.copymode(binary, out)
    if sys.platform == "darwin":
        subprocess.run(["codesign", "-f", "-s", "-", out], check=True, capture_output=True)
    print(f"{out}: byte {i} ({literal!r}[{at}]) {chr(old)!r} -> {byte!r}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
