#!/usr/bin/env python3
"""query-fixed-cost A2: the identity check across builds (docs/design/query-fixed-cost.md, "Identity").

  idcross.py HARNESS SF CORPUS QUERIES RUNS WORKDIR OUT BEFORE AFTER [--self-test]

BEFORE and AFTER (two binaries) each serve a clone of WORKDIR (a driver load left it; `cp -c`, so neither sees the
other's writes) and answer the same requests in the same order on one keep-alive connection:

1. Reads: the latency phase's plan (floor_c.latency_plan: every kept query as search and count at RUNS range draws,
   the floor's missing-id GETs), then each kept query again under other Accept values.
2. Mutations: a sequence over `twitter` and its nested `twitter/user` that every cache on the read path must follow:
   create both, read; a schema change (a new field), read; a settings change on the live index, read; delete `twitter`, read both; recreate `twitter` with two
   shards and another type for `user`, read; delete `twitter/user`, read both. Every read runs twice (the second is
   a cache's hit).

Per response, status, headers and body bytes must be equal. Excluded, by name: Response-Time, Operation-Time and Date
(timing); Server's `(rev:...)` and `(git:...)` (the build's identity). Masked in the body: the value of the top-level
object's "took" (timing), in JSON and in MessagePack; a "took" nested deeper is compared. Content-Length is checked against the body read (a HEAD's is compared as is), then compared with the
masked body. Exit 1 on any
difference, 2 when nothing compared; OUT gets the counts and the first differences. --self-test also flips one header
byte and one body byte of the compared responses and requires the comparison to fail on each (exit 3 if not).
"""

from __future__ import annotations

import http.client
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent.parent.parent.parent / "harness" / "latency"))
PORT = 18993
EXCLUDED = {"response-time", "operation-time", "date"}
BUILD_ID = re.compile(rb" ?\((?:rev|git):[^)]*\)")
TOOK_VALUE = re.compile(rb'\s*:\s*("[^"]*"|-?[0-9][0-9.eE+-]*)')
ACCEPTS = ("application/json", "application/x-msgpack", "application/json; indent=4", "text/html")

Response = tuple[int, list[tuple[str, bytes]], bytes]


class Req:
    def __init__(self, method: str, path: str, body: bytes | None = None, headers: dict[str, str] | None = None):
        self.method, self.path, self.body = method, path, body
        self.headers = headers or ({"Content-Type": "application/json"} if body is not None else {})


def mutations() -> list[Req]:
    def j(v: Any) -> bytes:
        return json.dumps(v).encode()

    def reads(*extra: Req) -> list[Req]:
        once = [
            Req("GET", "/twitter/1"),
            Req("HEAD", "/twitter/1"),
            Req("SEARCH", "/twitter/", j({"_query": {"user": "kimchy"}})),
            Req("COUNT", "/twitter/"),
            Req("GET", "/twitter/"),
            Req("GET", "/twitter/user/1"),
            Req("SEARCH", "/twitter/user/", j({"_query": {"name": "kimchy"}})),
            Req("GET", "/twitter/user/"),
            *extra,
        ]
        return once + once

    seq = [
        Req("PUT", "/twitter/", j({"_settings": {"number_of_shards": 1}})),
        Req("PUT", "/twitter/1?commit", j({"user": "kimchy", "n": 1})),
        Req("PUT", "/twitter/user/", j({"_settings": {"number_of_shards": 1}})),
        Req("PUT", "/twitter/user/1?commit", j({"name": "kimchy"})),
        *reads(),
        Req("PUT", "/twitter/2?commit", j({"user": "bob", "born": "2020-01-01"})),   # the schema changes
        *reads(Req("SEARCH", "/twitter/", j({"_query": {"born": "2020-01-01"}}))),
        Req("PUT", "/twitter/", j({"_settings": {"number_of_replicas": 2}})),   # a live index's settings change
        *reads(),
        Req("DELETE", "/twitter/"),
        *reads(),
        Req("PUT", "/twitter/", j({"_settings": {"number_of_shards": 2}})),   # recreated: two shards
        Req("PUT", "/twitter/1?commit", j({"user": 7})),   # `user` takes another type
        *reads(Req("SEARCH", "/twitter/", j({"_query": {"user": 7}}))),
        Req("DELETE", "/twitter/user/"),
        *reads(),
    ]
    return seq


def plan(harness: str, sf: str, corpus: str, qpath: str, runs: int) -> tuple[list[Req], int]:
    import floor_c  # pyrefly: ignore[missing-import]  # harness/latency

    cf = floor_c.driver(sf)
    sy = cf.adapt(Path(harness))
    system = sy.make("xapiand", f"127.0.0.1:{PORT}")
    schema = sy.Schema.load(corpus)
    queries = sy.load_queries(qpath)
    lp, _, _ = floor_c.latency_plan(system, corpus, schema, queries, runs, 7)

    def of(r: Any, accept: str | None = None) -> Req:
        h = {"Content-Type": r.content_type} if r.body else {}
        if accept:
            h["Accept"] = accept
        return Req(r.method, r.path, r.body or None, h)

    reqs = [of(r) for kind, r in lp if kind != "P"]
    for q in queries:
        for accept in ACCEPTS:
            reqs.append(of(system.search_request(corpus, schema, q.as_command("search")), accept))
    n_reads = len(reqs)
    return reqs + mutations(), n_reads


def serve(harness: str, sf: str, binary: str, workdir: str, reqs: list[Req]) -> list[Response]:
    import floor_c  # pyrefly: ignore[missing-import]

    cf = floor_c.driver(sf)
    sy = cf.adapt(Path(harness))
    system = sy.make("xapiand", f"127.0.0.1:{PORT}")
    system.start(sy.Launch(binary, workdir, PORT, cpus=4, shards=1, keep=True))
    out: list[Response] = []
    try:
        conn = http.client.HTTPConnection("127.0.0.1", PORT, timeout=120)
        for r in reqs:
            conn.request(r.method, r.path, body=r.body, headers=r.headers)
            resp = conn.getresponse()
            body = resp.read()
            out.append((resp.status, [(k, v.encode("latin-1")) for k, v in resp.getheaders()], body))
            if resp.will_close:
                conn.close()
                conn = http.client.HTTPConnection("127.0.0.1", PORT, timeout=120)
        conn.close()
    finally:
        system.stop()
    return out


def mask_took_json(body: bytes) -> bytes:
    """The value of the top-level object's "took" masked; a "took" nested deeper (a document's field) is kept."""
    depth, i, n = 0, 0, len(body)
    while i < n:
        c = body[i]
        if c == 0x22:   # a string: a key at depth 1 may be "took"
            j = i + 1
            while j < n and body[j] != 0x22:
                j += 2 if body[j] == 0x5C else 1
            if depth == 1 and body[i + 1 : j] == b"took":
                m = TOOK_VALUE.match(body, j + 1)
                if m:
                    return body[: m.start(1)] + b"<took>" + body[m.end(1) :]
            i = j + 1
            continue
        if c in b"{[":
            depth += 1
        elif c in b"}]":
            depth -= 1
        i += 1
    return body


def _mp_skip(b: bytes, i: int) -> int:
    """The offset past the MessagePack value at `i`."""
    c = b[i]
    if c <= 0x7F or c >= 0xE0 or c in (0xC0, 0xC2, 0xC3):
        return i + 1
    if 0x80 <= c <= 0x8F:
        return _mp_items(b, i + 1, 2 * (c & 0x0F))
    if 0x90 <= c <= 0x9F:
        return _mp_items(b, i + 1, c & 0x0F)
    if 0xA0 <= c <= 0xBF:
        return i + 1 + (c & 0x1F)
    fixed = {0xCC: 1, 0xCD: 2, 0xCE: 4, 0xCF: 8, 0xD0: 1, 0xD1: 2, 0xD2: 4, 0xD3: 8, 0xCA: 4, 0xCB: 8,
             0xD4: 2, 0xD5: 3, 0xD6: 5, 0xD7: 9, 0xD8: 17}  # fmt: skip
    if c in fixed:
        return i + 1 + fixed[c]
    if c in (0xC4, 0xC5, 0xC6, 0xD9, 0xDA, 0xDB):   # bin and str 8/16/32
        w = {0xC4: 1, 0xC5: 2, 0xC6: 4, 0xD9: 1, 0xDA: 2, 0xDB: 4}[c]
        return i + 1 + w + int.from_bytes(b[i + 1 : i + 1 + w], "big")
    if c in (0xC7, 0xC8, 0xC9):   # ext 8/16/32
        w = {0xC7: 1, 0xC8: 2, 0xC9: 4}[c]
        return i + 2 + w + int.from_bytes(b[i + 1 : i + 1 + w], "big")
    if c in (0xDC, 0xDD, 0xDE, 0xDF):   # array and map 16/32
        w = 2 if c in (0xDC, 0xDE) else 4
        k = int.from_bytes(b[i + 1 : i + 1 + w], "big")
        return _mp_items(b, i + 1 + w, 2 * k if c >= 0xDE else k)
    raise ValueError(f"MessagePack byte {c:#x} at {i}")


def _mp_items(b: bytes, i: int, k: int) -> int:
    for _ in range(k):
        i = _mp_skip(b, i)
    return i


def mask_took_msgpack(body: bytes) -> bytes:
    """The value of the top-level map's "took" masked, kept nowhere else; a body that is no map is kept."""
    if not body:
        return body
    c = body[0]
    try:
        if 0x80 <= c <= 0x8F:
            k, i = c & 0x0F, 1
        elif c in (0xDE, 0xDF):
            w = 2 if c == 0xDE else 4
            k, i = int.from_bytes(body[1 : 1 + w], "big"), 1 + w
        else:
            return body
        for _ in range(k):
            key_end = _mp_skip(body, i)
            value_end = _mp_skip(body, key_end)
            if body[i:key_end] == b"\xa4took":
                return body[:key_end] + b"<took>" + body[value_end:]
            i = value_end
    except (ValueError, IndexError):
        return body
    return body


def mask_took(body: bytes, content_type: bytes) -> bytes:
    return mask_took_msgpack(body) if b"msgpack" in content_type else mask_took_json(body)


def normal(resp: Response, head: bool = False) -> tuple[int, list[tuple[str, bytes]], bytes, list[str]]:
    status, headers, body = resp
    problems = []
    kept = []
    for k, v in headers:
        lk = k.lower()
        if lk in EXCLUDED:
            continue
        if lk == "server":
            v = BUILD_ID.sub(b"", v)
        if lk == "content-length" and not head:   # a HEAD names the GET's length
            if int(v) != len(body):
                problems.append(f"Content-Length {v!r} but {len(body)} body bytes")
            v = b"(the body's)"
        kept.append((lk, v))
    content_type = next((v for k, v in kept if k == "content-type"), b"")
    return status, kept, mask_took(body, content_type), problems


def first_diff(a: bytes, b: bytes) -> str:
    i = next((i for i, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
    return f"byte {i} of {len(a)}/{len(b)}: {a[max(0, i - 24) : i + 24]!r} | {b[max(0, i - 24) : i + 24]!r}"


def compare(reqs: list[Req], a: list[Response], b: list[Response]) -> list[str]:
    diffs: list[str] = []
    if len(a) != len(b):
        diffs.append(f"response count {len(a)} against {len(b)}")
    for i, (r, x, y) in enumerate(zip(reqs, a, b)):
        nx, ny = normal(x, r.method == "HEAD"), normal(y, r.method == "HEAD")
        what = f"#{i} {r.method} {r.path}" + (f" Accept {r.headers['Accept']}" if "Accept" in r.headers else "")
        for p in nx[3] + ny[3]:
            diffs.append(f"{what}: {p}")
        if nx[0] != ny[0]:
            diffs.append(f"{what}: status {nx[0]} against {ny[0]}")
        if nx[1] != ny[1]:
            hx = b"\n".join(k.encode() + b": " + v for k, v in nx[1])
            hy = b"\n".join(k.encode() + b": " + v for k, v in ny[1])
            diffs.append(f"{what}: headers differ at {first_diff(hx, hy)}")
        if nx[2] != ny[2]:
            diffs.append(f"{what}: body differs at {first_diff(nx[2], ny[2])}")
    return diffs


def flipped(resp: Response, where: str) -> Response:
    status, headers, body = resp
    if where == "body":
        i = len(body) // 2
        return status, headers, body[:i] + bytes([body[i] ^ 0x01]) + body[i + 1 :]
    k = next(n for n, (h, _) in enumerate(headers) if h.lower() == "content-type")
    h, v = headers[k]
    return status, [*headers[:k], (h, v[:-1] + bytes([v[-1] ^ 0x01])), *headers[k + 1 :]], body


def main() -> int:
    harness, sf, corpus, qpath, runs, workdir, out, before, after, *flags = sys.argv[1:]
    reqs, n_reads = plan(harness, sf, corpus, qpath, int(runs))
    got: dict[str, list[Response]] = {}
    for name, binary in (("before", before), ("after", after)):
        clone = f"{out}.{name}"
        shutil.rmtree(clone, ignore_errors=True)
        subprocess.run(["cp", "-cR", workdir, clone], check=True)
        try:
            got[name] = serve(harness, sf, binary, clone, reqs)
        finally:
            shutil.rmtree(clone, ignore_errors=True)
    a, b = got["before"], got["after"]
    diffs = compare(reqs, a, b)
    ok2xx = sum(1 for s, _, _ in a if s < 300)
    statuses: dict[int, int] = {}
    for s, _, _ in a[n_reads:]:
        statuses[s] = statuses.get(s, 0) + 1
    report: dict[str, Any] = {"before": before, "after": after, "responses": len(a), "reads": n_reads,
                              "mutations": len(a) - n_reads, "2xx": ok2xx, "mutation_statuses": statuses,
                              "differ": len(diffs), "first": diffs[:20]}  # fmt: skip
    print(f"{len(a)} responses ({n_reads} reads, {len(a) - n_reads} in the mutation sequence; {ok2xx} 2xx); "
          f"mutation statuses {statuses}; {len(diffs)} differ")  # fmt: skip
    for d in diffs[:10]:
        print("  " + d)
    rc = 1 if diffs else 0
    if ok2xx == 0:
        print("no 2xx answer: nothing compared")
        rc = 2
    if "--self-test" in flags and not diffs:
        i = next(n for n, (s, _, body) in enumerate(b) if s == 200 and len(body) > 2)
        for where in ("header", "body"):
            caught = compare(reqs, a, [*b[:i], flipped(b[i], where), *b[i + 1 :]])
            report[f"self_test_{where}"] = caught[:1]
            print(f"self-test, one {where} byte flipped in #{i}: {'caught: ' + caught[0] if caught else 'NOT caught'}")
            if not caught:
                rc = 3
    Path(out).write_text(json.dumps(report, indent=1) + "\n")
    return rc


if __name__ == "__main__":
    sys.exit(main())
