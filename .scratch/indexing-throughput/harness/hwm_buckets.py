#!/usr/bin/env python3
"""hwm_buckets.py FILE...: sums `malloc_history -highWaterMark -allBySize` rows into buckets by their stack's frames."""

from __future__ import annotations

import re
import sys

# First match wins, in this order.
BUCKETS: list[tuple[str, str]] = [
    ("merge (strata background)", r"merge_layout|inverted_plugin::merge|work_pool_executor"),
    ("write buffer (group::write into the index)", r"group<ShardApplication>::write\(|tuple_buffer|basic_index<.*>::apply"),
    ("group apply (apply_entry, append_write)", r"apply_entry|append_write|range_work"),
    ("consensus log (staged, persisted entries)", r"kronuz::consensus"),
    ("turn log (journal encode)", r"kronuz::journal"),
    ("segment build (flush)", r"flush|build_job|segment_writer|inverted_builder"),
    ("encode (Schema::index, terms)", r"Schema::|StrataDocument|GenerateTerms|engine::Document"),
    ("request bodies (decode)", r"Request::append|rapidjson|MsgPack::Body"),
    ("threads", r"_pthread_create"),
]


def bucket(stack: str) -> str:
    for name, pat in BUCKETS:
        if re.search(pat, stack):
            return name
    return "other"


def main() -> int:
    for path in sys.argv[1:]:
        sums: dict[str, int] = {}
        hwm = ""
        with open(path, errors="replace") as fh:
            for line in fh:
                if line.startswith("High water mark"):
                    hwm = line.strip()
                m = re.match(r"(\d+) calls? for (\d+) bytes: (.*)", line)
                if m:
                    b = bucket(m.group(3))
                    sums[b] = sums.get(b, 0) + int(m.group(2))
        print(f"== {path}\n{hwm}")
        for name, n in sorted(sums.items(), key=lambda kv: -kv[1]):
            print(f"{n / 1048576:8.1f} MiB  {name}")
        print(f"{sum(sums.values()) / 1048576:8.1f} MiB  total")
    return 0


if __name__ == "__main__":
    sys.exit(main())
