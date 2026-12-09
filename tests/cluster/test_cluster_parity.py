"""The v0.4.0 surface on indexes whose shards live on other nodes (the correctness review's F1, F2, F4, F5): three
nodes and a closed cluster of one (`solo`) holding the same shards, every answer compared by value.

  test_cluster_parity.py XAPIAND_BINARY CASE

Cases:
  views   every index view (info, document info, HEAD, COMMIT, DUMP, document DUMP, CHECK), ?nearest, ?fuzzy and
          more_like_this, and metadata (PUT at a node lacking the first shard, GET at every node) from every node, on
          a 5-shard and a 1-shard index, equal to solo's; then a node killed: a count over its shards answers at
          once, naming them.
  blob    a 20 MiB stored blob PUT at every node, on a 5-shard index and a 1-shard index only one node holds, read
          back by digest at every node: a body past the buffered bound is routed while it streams; one declared past
          the stored blob's limit is refused 413 at every node, as solo refuses it.
  delete  DELETE /i/ at one node, on a 5-shard index at one and two copies and a 1-shard index: every node answers
          solo's answer for a deleted index, no node keeps a shard directory, a re-create at a follower and at the root's
          leader lands placed as asked and counts 0, and no deleted document returns.
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import socket
import sys
import tempfile
import time
import urllib.error
import urllib.request
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_cluster_process as t

check = t.check


def call(port: int, method: str, path: str, body: str | None = None, timeout: float = 60.0) -> tuple[int, str]:
    data = body.encode() if body is not None else None
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=data, method=method,
                                 headers={"Content-Type": "application/json", "Accept": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.read().decode(errors="replace")
    except urllib.error.HTTPError as e:
        return e.code, e.read().decode(errors="replace")
    except OSError as e:
        return 0, f"{type(e).__name__}: {e}"


def value(text: str, drop: tuple[str, ...] = ()) -> object:
    """The answer as JSON, without the timing keys (and `drop`'s) at any depth; the text when it is no JSON."""
    def clean(obj: object) -> object:
        if isinstance(obj, dict):
            return {k: clean(v) for k, v in obj.items() if k not in ("#took", "took", *drop)}
        if isinstance(obj, list):
            return [clean(v) for v in obj]
        return obj
    try:
        return clean(json.loads(text))
    except ValueError:
        return text


def total(p: t.Process, index: str) -> object:
    st, text = call(p.http, "GET", f"/{index}/:count")
    obj = value(text)
    return obj.get("total") if st == 200 and isinstance(obj, dict) else st


def cluster3(binary: str, root: Path) -> tuple[list[t.Process], t.Process, bytes]:
    port1 = t.free_port()
    one = t.Process(binary, root, "node1", ["--cluster-port", str(port1), "--no-multicast"])
    solo = t.Process(binary, root, "solo", ["--cluster-port", str(t.free_port()), "--no-multicast"])
    nodes = [one]
    check(one.ready(), "node1 founds")
    check(solo.ready(), "solo (a closed cluster of one) answers")
    m = t.CLUSTER_ID.search(one.text())
    cluster = bytes.fromhex(m.group(1)) if m else b""
    token = one.create("--uses", "2")
    for i in (2, 3):
        nodes.append(t.Process(binary, root, f"node{i}",
                               ["--cluster-port", str(t.free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
                               token=token))
    for p in nodes[1:]:
        check(p.ready(), f"{p.name} joins")
    check(t.root_grown(nodes, 3, 60.0), "the root has three voters")
    return nodes, solo, cluster


def create(nodes: list[t.Process], cluster: bytes, at: t.Process, index: str, shards: int, copies: int) -> dict:
    settings = {"number_of_shards": shards}
    if copies > 1:
        settings["number_of_replicas"] = copies - 1
    st, said = t.landed(partial(t.http_put, at.http, f"/{index}/", json.dumps({"_settings": settings})))
    check(200 <= st < 300, f"{index}: create at {at.name} lands ({st} {said[:150]})")
    markers: dict = {}

    def placed() -> bool:
        markers.clear()
        markers.update(t.shard_markers(nodes, index))
        if shards == 1:  # a one-shard index keeps its group at its path, no `.__N`
            return any((p.data / index / "group").exists() for p in nodes)
        return t.placed_as(markers, shards, copies, cluster) == ""

    check(t.until(placed, 15.0, 0.25), f"{index}: {shards} shard(s) x {copies} placed")
    return markers


def holders(nodes: list[t.Process], index: str) -> list[str]:
    """The nodes keeping any directory of `index`: a shard's marker, or the one-shard index's group."""
    return sorted(p.name for p in nodes if (p.data / index).exists() and any((p.data / index).iterdir()))


def test_views(binary: str, root: Path) -> None:
    nodes, solo, cluster = cluster3(binary, root)
    try:
        markers = create(nodes, cluster, nodes[0], "pa", 5, 1)
        create(nodes, cluster, nodes[0], "p1", 1, 1)
        for index in ("pa", "p1"):
            st, said = t.landed(partial(t.http_put, solo.http, f"/{index}/",
                                        json.dumps({"_settings": {"number_of_shards": 5 if index == "pa" else 1}})))
            check(200 <= st < 300, f"{index}: create at solo lands ({st} {said[:150]})")
        lacks = {p.name: sorted(s for s, held in markers.items() if p.name not in held) for p in nodes}
        check(all(lacks.values()), f"pa: every node lacks some shard ({lacks})")
        p1_at = [p.name for p in nodes if (p.data / "p1" / "group").exists()]
        check(len(p1_at) == 1, f"p1: one node holds it ({p1_at})")
        for index, n in (("pa", 40), ("p1", 6)):
            for k in range(n):
                doc = json.dumps(t.fan_doc(k))
                for at in (nodes[k % 3], solo):
                    st, said = t.landed(partial(t.http_put, at.http, f"/{index}/d{k}", doc))
                    check(200 <= st < 300, f"{index}: PUT d{k} at {at.name} ({st} {said[:150]})")
            for p in [solo, *nodes]:
                check(t.until(lambda p=p, index=index, n=n: total(p, index) == n, 15.0, 0.25),
                      f"{index}: {p.name} counts {n} ({total(p, index)})")

        # COMMIT first, so the infos and dumps read committed shards on both sides.
        for index in ("pa", "p1"):
            want = call(solo.http, "COMMIT", f"/{index}/")
            for p in nodes:
                got = call(p.http, "COMMIT", f"/{index}/")
                check(got[0] == want[0] == 200, f"COMMIT /{index}/ at {p.name} answers as solo ({got[0]} {got[1][:200]} vs {want[0]})")

        # The 1-shard index's info names its index's uuid and revision: equal across the cluster, not to solo's.
        views = [
            ("GET", "/{i}/:info", ("uuid", "revision")),
            ("GET", "/{i}/d3:info", ("endpoint",)),  # xapiand://<node name>/...
            ("HEAD", "/{i}/", ()),
            ("CHECK", "/{i}/", ()),
            ("DUMP", "/{i}/", ()),
            ("DUMP", "/{i}/d3", ()),
        ]
        for index in ("pa", "p1"):
            for method, shape, drop in views:
                path = shape.format(i=index)
                want_st, want_text = call(solo.http, method, path)
                want = value(want_text, drop)
                print(f"  solo {method} {path}: {want_st} {want_text[:200]}", flush=True)
                seen = []
                for p in nodes:
                    st, text = call(p.http, method, path)
                    got = value(text, drop)
                    seen.append(value(text))
                    check(st == want_st and got == want,
                          f"{method} {path} at {p.name} equals solo's ({st} {text[:300]} vs {want_st} {want_text[:300]})")
                if drop:
                    check(all(s == seen[0] for s in seen), f"{method} {path}: every node answers the same ({seen})")

        # F1's term statistics: ?nearest and a more_like_this of d3 weigh terms over every shard, and the liked
        # documents are read where they live (most nodes lack d3's shard).
        mlt = {"_more_like_this": {"_like": [{"_id": "d3"}], "_fields": ["text"], "_min_term_freq": 1, "_min_doc_freq": 1}}
        similar = [
            ("nearest", "/{i}/:search?nearest&nearest.n_rset=3", {"_query": {"text": "alpha"}, "_limit": 20}),
            ("fuzzy", "/{i}/:search?fuzzy&fuzzy.n_rset=3", {"_query": {"text": "beta"}, "_limit": 20}),
            ("more_like_this", "/{i}/:search", {"_query": mlt, "_limit": 20}),
        ]
        for index in ("pa", "p1"):
            for name, shape, body in similar:
                path = shape.format(i=index)
                want_status, want = t.fan_answer(solo.http, path, body)
                hits = want.get("hits") if isinstance(want, dict) else None
                check(want_status == 200 and bool(hits), f"{index} {name}: solo answers 200 with hits ({want_status} {str(want)[:160]})")
                for p in nodes:
                    status, got = t.fan_answer(p.http, path, body)
                    diff: list[str] = []
                    t.fan_diff(want, got, "", diff)
                    check(status == 200 and not diff, f"{index} {name} at {p.name} answers as solo ({status}; {len(diff)} differ: {diff[:3]})")

        # F5: metadata written at a node lacking the first shard, read at every node.
        first = ".__1"
        writer = next((p for p in nodes if p.name not in markers.get(first, {})), nodes[1])
        for at in (writer, solo):
            st, text = call(at.http, "PUT", "/pa/:probe_key", '{"v": 7}')
            check(200 <= st < 300, f"metadata PUT /pa/:probe_key at {at.name} ({st} {text[:200]})")
        want = call(solo.http, "GET", "/pa/:probe_key")
        for p in nodes:
            check(p.process.poll() is None, f"{p.name} still runs after the metadata write")
            st, text = call(p.http, "GET", "/pa/:probe_key")
            check(st == want[0] == 200 and value(text) == value(want[1]) == {"v": 7},
                  f"metadata GET /pa/:probe_key at {p.name} reads it ({st} {text[:200]})")

        # F4: node3 killed; a count over its shards answers at once (every replica down), naming them.
        held3 = sorted(s for s, held in markers.items() if "node3" in held)
        nodes[2].process.kill()
        nodes[2].process.wait()
        fast: list[object] = []

        def answers_fast() -> bool:
            began = time.monotonic()
            st, text = call(nodes[0].http, "POST", "/pa/:count", '{"_query": "*"}')
            took = time.monotonic() - began
            obj = value(text)
            shards = obj.get("_shards") if isinstance(obj, dict) else None
            failed = shards.get("failed") if isinstance(shards, dict) else None
            fast[:] = [st, round(took, 2), shards]
            return st == 200 and took < 3.0 and isinstance(failed, list) and len(failed) == len(held3)

        check(t.until(answers_fast, 40.0, 0.5), f"node3 down: a count at node1 answers in under 3 s naming {len(held3)} shards ({fast})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def test_delete(binary: str, root: Path) -> None:
    nodes, solo, cluster = cluster3(binary, root)
    try:
        # Re-created at a follower (its cached record and placement stale until the root's change reaches it) and at
        # the root's leader (node1, whose placement it never hears a change of).
        for index, shards, copies, again in (("d5", 5, 1, nodes[2]), ("d52", 5, 2, nodes[0]), ("d1", 1, 1, nodes[2])):
            create(nodes, cluster, nodes[0], index, shards, copies)
            for k in range(12):
                st, said = t.landed(partial(t.http_put, nodes[k % 3].http, f"/{index}/d{k}", json.dumps({"x": k})))
                check(200 <= st < 300, f"{index}: PUT d{k} ({st} {said[:150]})")
            check(t.until(lambda index=index: all(total(p, index) == 12 for p in nodes), 15.0, 0.25),
                  f"{index}: every node counts 12 ({[total(p, index) for p in nodes]})")
            before = holders(nodes, index)
            st, said = t.landed(partial(t.http_put, solo.http, f"/{index}/d0", '{"x": 0}'))
            check(200 <= st < 300 and call(solo.http, "DELETE", f"/{index}/")[0] == 204, f"{index}: solo deletes it too")
            gone = total(solo, index)  # what one node answers for a deleted index's count
            at = nodes[1]
            st, text = call(at.http, "DELETE", f"/{index}/")
            check(st == 204, f"{index}: DELETE at {at.name} answers 204 ({st} {text[:200]})")
            for p in nodes:
                check(t.until(lambda p=p, index=index, gone=gone: total(p, index) == gone, 10.0, 0.25),
                      f"{index}: after the delete {p.name} answers /{index}/:count as solo ({total(p, index)} vs {gone})")
            check(t.until(lambda index=index: not holders(nodes, index), 10.0, 0.25),
                  f"{index}: no node keeps a directory of it (before {before}, after {holders(nodes, index)})")
            create(nodes, cluster, again, index, shards, copies)  # re-created: lands, and placed as asked
            for p in nodes:
                check(t.until(lambda p=p, index=index: total(p, index) == 0, 10.0, 0.25),
                      f"{index}: re-created, {p.name} counts 0 ({total(p, index)})")
            st, said = t.landed(partial(t.http_put, nodes[0].http, f"/{index}/z1", '{"x": 99}'), 10.0)
            check(200 <= st < 300, f"{index}: a write into the re-created index lands ({st} {said[:150]})")
            for p in nodes:
                check(t.until(lambda p=p, index=index: total(p, index) == 1, 10.0, 0.25),
                      f"{index}: {p.name} counts 1, no deleted document back ({total(p, index)})")
                st, _ = call(p.http, "GET", f"/{index}/d3")
                check(st == 404, f"{index}: {p.name} answers the deleted d3 404 ({st})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def blob_call(port: int, method: str, path: str, body: bytes | None = None, timeout: float = 120.0) -> tuple[int, bytes]:
    """A stored blob's PUT (sent whole, Content-Length set) or GET, as bytes; status 0 when the connection broke."""
    headers = {"Accept": "application/octet-stream"}
    if body is not None:
        headers["Content-Type"] = "application/octet-stream"
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=body, method=method, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()
    except OSError as e:
        return 0, f"{type(e).__name__}: {e}".encode()


def declared_past_the_limit(port: int, path: str) -> int:
    """A stored blob's PUT declaring 4 GiB, past STORED_UPLOAD_LIMIT, of which 64 KiB are sent: the answer's status,
    0 when none came within 15 s (a node that routes the body waits for all of it)."""
    head = b""
    with socket.create_connection(("127.0.0.1", port), timeout=15.0) as s:
        s.sendall(f"PUT {path} HTTP/1.1\r\nHost: x\r\nContent-Type: application/octet-stream\r\n"
                  f"Content-Length: {1 << 32}\r\nConnection: close\r\n\r\n".encode())
        try:
            s.sendall(b"\0" * (64 << 10))
            head = s.recv(64)
        except OSError:
            pass
    return int(head[9:12]) if head.startswith(b"HTTP/1.1 ") and head[9:12].isdigit() else 0


def test_blob(binary: str, root: Path) -> None:
    nodes, solo, cluster = cluster3(binary, root)
    try:
        create(nodes, cluster, nodes[0], "blobs", 5, 1)
        create(nodes, cluster, nodes[0], "blob1", 1, 1)
        holder = next(p for p in nodes if (p.data / "blob1" / "group").exists())
        size = 20 * 1024 * 1024  # past BUFFERED_BODY_CAP (16 MiB): the view streams it
        sent: dict[tuple[str, str], str] = {}
        for i, at in enumerate(nodes):
            for index in ("blobs", "blob1"):
                blob = hashlib.sha256(f"{index}{i}".encode()).digest() * (size // 32)
                st, text = blob_call(at.http, "PUT", f"/{index}/big{i}", blob)
                check(200 <= st < 300, f"{index}: a {size >> 20} MiB PUT at {at.name}{'' if at is holder or index != 'blob1' else ' (lacking its shard)'} lands, no broken pipe ({st} {text[:150]!r})")
                sent[(index, f"big{i}")] = hashlib.sha256(blob).hexdigest()
        for (index, doc), digest in sent.items():
            for p in nodes:
                st, got = blob_call(p.http, "GET", f"/{index}/{doc}")
                check(st == 200 and hashlib.sha256(got).hexdigest() == digest,
                      f"{index}/{doc} at {p.name} reads back by value ({st}, {len(got)} bytes)")
        # The streamed bound is the stored blob's, at the node the client sent it to: past it, every node answers
        # solo's 413 at once, before it routes a byte.
        want = declared_past_the_limit(solo.http, "/blobs/huge")
        check(want == 413, f"solo answers a blob declared past the limit 413 ({want})")
        for p in nodes:
            for index in ("blobs", "blob1"):
                got = declared_past_the_limit(p.http, f"/{index}/huge")
                check(got == want, f"{index}: {p.name} answers a blob declared past the limit as solo ({got} vs {want})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def main() -> int:
    binary, case = sys.argv[1], sys.argv[2]
    cases = {"views": test_views, "delete": test_delete, "blob": test_blob}
    root = Path(tempfile.mkdtemp(prefix=f"cluster_parity.{case}.", dir=os.getcwd()))
    print(case, flush=True)
    try:
        cases[case](binary, root)
    finally:
        if t.FAILURES:
            for log in sorted(root.glob("*.log")):
                print(f"--- {log.name} (last 40 lines)")
                print("\n".join(log.read_text(errors="replace").splitlines()[-40:]))
        if "CLUSTER_PROCESS_KEEP" not in os.environ:
            shutil.rmtree(root, ignore_errors=True)
    if t.FAILURES:
        print(f"{len(t.FAILURES)} checks FAILED", file=sys.stderr)
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
