"""The v0.4.0 surface on indexes whose shards live on other nodes (the correctness review's F1, F2, F4, F5): three
nodes and a closed cluster of one (`solo`) holding the same shards, every answer compared by value.

  test_cluster_parity.py XAPIAND_BINARY CASE [ROUNDS [HOGS]]   (ROUNDS and HOGS: test_cluster_process.py's)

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
  delete_down     a holder killed, DELETE at another node: 204 within 10 s, the live nodes answer the deleted index at
                  once and keep no directory of it, a write answers 503 while the tombstone stays; the killed node drops
                  its replicas once it starts again, and the path is created anew.
  delete_refused  two of three nodes killed (the root has no quorum), DELETE at the third: 503 within 10 s, and once
                  they return every node counts every document.
  delete_twice    one index deleted at two nodes at once: 204 and 404 (or 204) within 10 s, then gone everywhere.
  delete_writers  a DELETE while every node writes: 204 within 10 s, no pre-delete document returns, every write acked
                  after the 204 reads back everywhere, and no shard directory of the deleted groups is left.
  (docs/design/shard-group-host/routed-write.md, "The cluster delete".)
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import socket
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from collections.abc import Callable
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
    one.args = ["--cluster-port", str(port1), "--no-multicast"]  # type: ignore[attr-defined]
    for i in (2, 3):
        args = ["--cluster-port", str(t.free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"]
        nodes.append(t.Process(binary, root, f"node{i}", args, token=token))
        nodes[-1].args = args  # type: ignore[attr-defined]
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
    why = [""]  # placed_as's reason at the last look, for the check's message

    def placed() -> bool:
        markers.clear()
        markers.update(t.shard_markers(nodes, index))
        if shards == 1:  # a one-shard index keeps its group at its path, no `.__N`
            why[0] = "" if any((p.data / index / "group").exists() for p in nodes) else "no node keeps its group"
        else:
            why[0] = t.placed_as(markers, shards, copies, cluster)
        return why[0] == ""

    check(t.until(placed, 15.0, 0.25), f"{index}: {shards} shard(s) x {copies} placed ({why[0] or 'as wanted'})")
    return markers


def holders(nodes: list[t.Process], index: str) -> list[str]:
    """The nodes keeping any directory of `index`: a shard's marker, or the one-shard index's group. A directory the
    node drops while it is listed is gone."""

    def keeps(p: t.Process) -> bool:
        try:
            return any((p.data / index).iterdir())
        except FileNotFoundError:
            return False

    return sorted(p.name for p in nodes if keeps(p))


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
            gone = deleted_answer(solo, index)  # what one node answers for a deleted index's count
            at = nodes[1]
            sts = delete(at, index)
            check(deleted(sts), f"{index}: DELETE at {at.name} answers 204, or 504 then 404 ({sts})")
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


def restart(binary: str, root: Path, p: t.Process) -> t.Process:
    """`p` started again on its data, ports and flags (a member: no token)."""
    again = t.Process(binary, root, p.name, p.args, http=p.http)  # type: ignore[attr-defined]
    again.args = p.args  # type: ignore[attr-defined]
    return again


def delete(p: t.Process, index: str, seconds: float = 60.0) -> list[int]:
    """DELETE /index/ at `p`, sent again on a 504 (the drop began and outlived the request's 8 s budget: a retry finds
    it deleted, docs/mechanisms/index-delete.md) or a 503 (nothing dropped) until `seconds` pass: every status."""
    sts: list[int] = []
    deadline = time.monotonic() + seconds
    while True:
        sts.append(call(p.http, "DELETE", f"/{index}/")[0])
        if sts[-1] not in (503, 504) or time.monotonic() >= deadline:
            return sts
        time.sleep(0.5)


def deleted(sts: list[int]) -> bool:
    """Whether a delete's statuses say it deleted the index: 204, or a 404 after a 504 whose drop finished."""
    return sts[-1] == 204 or (sts[-1] == 404 and 504 in sts)


def deleted_answer(solo: t.Process, index: str) -> object:
    """Solo's /:count answer for `index` once it is deleted."""
    st, said = t.landed(partial(t.http_put, solo.http, f"/{index}/d0", '{"x": 0}'))
    check(200 <= st < 300, f"{index}: solo writes d0 ({st} {said[:150]})")
    sts = delete(solo, index)
    check(deleted(sts), f"{index}: solo deletes it too ({sts})")
    return total(solo, index)


def fill(nodes: list[t.Process], index: str, n: int) -> None:
    for k in range(n):
        st, said = t.landed(partial(t.http_put, nodes[k % 3].http, f"/{index}/d{k}", json.dumps({"x": k})))
        check(200 <= st < 300, f"{index}: PUT d{k} ({st} {said[:150]})")
    check(t.until(lambda: all(total(p, index) == n for p in nodes), 15.0, 0.25),
          f"{index}: every node counts {n} ({[total(p, index) for p in nodes]})")


def timed_delete(p: t.Process, index: str) -> tuple[int, str, float]:
    t0 = time.monotonic()
    st, text = call(p.http, "DELETE", f"/{index}/", timeout=90.0)
    return st, text[:200], time.monotonic() - t0


def test_delete_down(binary: str, root: Path) -> None:
    nodes, solo, cluster = cluster3(binary, root)
    try:
        create(nodes, cluster, nodes[0], "x5", 5, 1)
        fill(nodes, "x5", 20)
        gone = deleted_answer(solo, "x5")
        held = holders(nodes, "x5")
        check("node3" in held, f"x5: node3 holds a shard ({held})")
        nodes[2].process.kill()
        nodes[2].process.wait()
        st, text, took = timed_delete(nodes[1], "x5")
        check(st == 204 and took < 10.0, f"down: DELETE at node2 with node3 down answers 204 within 10 s ({st} in {took:.1f} s: {text})")
        live = nodes[:2]
        for p in live:
            check(t.until(lambda p=p: total(p, "x5") == gone, 2.0, 0.1),
                  f"down: {p.name} answers the deleted index as solo at once ({total(p, 'x5')} vs {gone})")
        check(t.until(lambda: not holders(live, "x5"), 10.0, 0.25), f"down: no live node keeps a directory ({holders(live, 'x5')})")
        check((nodes[2].data / "x5").exists() and any((nodes[2].data / "x5").iterdir()), "down: node3's replicas stay while it is down")
        t0 = time.monotonic()
        st, _, said = t.http_put(nodes[0].http, "/x5/early", '{"x": 1}', timeout=30.0)
        took = time.monotonic() - t0
        check(st == 503 and took < 10.0, f"down: a write while node3 holds the tombstone answers 503 within 10 s ({st} in {took:.1f} s: {said[:150]})")
        nodes[2] = restart(binary, root, nodes[2])
        check(nodes[2].ready(), "down: node3 starts again")
        check(t.until(lambda: not holders(nodes, "x5"), 20.0, 0.25), f"down: node3 drops its replicas once back ({holders(nodes, 'x5')})")
        for p in nodes:
            check(t.until(lambda p=p: total(p, "x5") == gone, 10.0, 0.25), f"down: {p.name} answers it as solo ({total(p, 'x5')})")
        create(nodes, cluster, nodes[2], "x5", 5, 1)  # the path is free again
        st, said = t.landed(partial(t.http_put, nodes[0].http, "/x5/z1", '{"x": 99}'), 15.0)
        check(200 <= st < 300, f"down: a write into the re-created index lands ({st} {said[:150]})")
        check(t.until(lambda: all(total(p, "x5") == 1 for p in nodes), 15.0, 0.25),
              f"down: every node counts 1, no deleted document back ({[total(p, 'x5') for p in nodes]})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def test_delete_removed(binary: str, root: Path) -> None:
    # R5: a holder removed while the tombstone names it is acked by its retire, so the path is created again.
    import re
    nodes, solo, cluster = cluster3(binary, root)
    try:
        create(nodes, cluster, nodes[0], "x5", 5, 1)
        fill(nodes, "x5", 10)
        found = re.search(r"joined cluster [0-9a-f]+ as node (\d+)", nodes[2].text())
        id3 = found.group(1) if found else ""
        check(bool(id3), f"removed: node3's id ({id3})")
        nodes[2].process.kill()
        nodes[2].process.wait()
        st, text, took = timed_delete(nodes[1], "x5")
        check(st == 204 and took < 10.0, f"removed: DELETE with node3 down answers 204 within 10 s ({st} in {took:.1f} s: {text})")
        removed = None
        for _ in range(20):
            removed = nodes[0].call("node", "remove", id3)
            if removed.returncode == 0:
                break
            time.sleep(1.0)
        check(removed is not None and removed.returncode == 0,
              f"removed: node remove retires node3 ({(removed.stdout + removed.stderr).strip()[:200] if removed else ''})")
        t0 = time.monotonic()
        st, said = t.landed(partial(t.http_put, nodes[0].http, "/x5/", json.dumps({"_settings": {"number_of_shards": 5}})), 30.0)
        took = time.monotonic() - t0
        check(200 <= st < 300 and took < 15.0, f"removed: the path is created anew once its dead holder is removed ({st} in {took:.1f} s: {said[:150]})")
        st, said = t.landed(partial(t.http_put, nodes[0].http, "/x5/z1", '{"x": 1}'), 15.0)
        check(200 <= st < 300, f"removed: a write lands ({st} {said[:150]})")
        live = nodes[:2]
        check(t.until(lambda: all(total(p, "x5") == 1 for p in live), 15.0, 0.25),
              f"removed: every live node counts 1, no deleted document back ({[total(p, 'x5') for p in live]})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def test_delete_leader_down(binary: str, root: Path) -> None:
    """The root leader killed just before a DELETE at another node: the DELETE's root reads and its tombstone wait
    for the next leader within their budget (an ask of a gone leader is asked again), so it answers 204, not 503."""
    nodes, solo, cluster = cluster3(binary, root)
    try:
        create(nodes, cluster, nodes[0], "l5", 5, 1)
        fill(nodes, "l5", 10)
        gone = deleted_answer(solo, "l5")
        leader = t.root_leader(nodes)
        check(leader is not None, "leader: a node leads the root")
        if leader is None:
            return
        at = next(p for p in nodes if p is not leader)
        leader.process.kill()
        leader.process.wait()
        st, text, took = timed_delete(at, "l5")
        check(st == 204 and took < 10.0,
              f"leader: DELETE at {at.name} with the root leader ({leader.name}) killed answers 204 within 10 s ({st} in {took:.1f} s: {text})")
        live = [p for p in nodes if p is not leader]
        for p in live:
            check(t.until(lambda p=p: total(p, "l5") == gone, 10.0, 0.25), f"leader: {p.name} answers the deleted index as solo ({total(p, 'l5')})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def test_delete_refused(binary: str, root: Path) -> None:
    nodes, solo, cluster = cluster3(binary, root)
    try:
        create(nodes, cluster, nodes[0], "r5", 5, 1)
        fill(nodes, "r5", 20)
        for p in nodes[1:]:
            p.process.kill()
            p.process.wait()
        st, text, took = timed_delete(nodes[0], "r5")
        check(st == 503 and took < 10.0, f"refused: DELETE with the root short of a quorum answers 503 within 10 s ({st} in {took:.1f} s: {text})")
        for i in (1, 2):
            nodes[i] = restart(binary, root, nodes[i])
            check(nodes[i].ready(), f"refused: {nodes[i].name} starts again")
        check(t.until(lambda: all(total(p, "r5") == 20 for p in nodes), 30.0, 0.5),
              f"refused: every node counts every document, nothing dropped ({[total(p, 'r5') for p in nodes]})")
        missing = [f"{p.name}:d{k}" for p in nodes for k in range(20) if call(p.http, "GET", f"/r5/d{k}")[0] != 200]
        check(not missing, f"refused: every document reads back at every node (missing {missing[:10]})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def test_delete_twice(binary: str, root: Path) -> None:
    nodes, solo, cluster = cluster3(binary, root)
    try:
        create(nodes, cluster, nodes[0], "c5", 5, 1)
        fill(nodes, "c5", 12)
        gone = deleted_answer(solo, "c5")
        answers: dict[str, tuple[int, str, float]] = {}
        threads = [threading.Thread(target=lambda p=p: answers.__setitem__(p.name, timed_delete(p, "c5"))) for p in nodes[:2]]
        for th in threads:
            th.start()
        for th in threads:
            th.join()
        statuses = sorted(a[0] for a in answers.values())
        took = max(a[2] for a in answers.values())
        check(statuses in ([204, 204], [204, 404]) and took < 10.0,
              f"twice: two DELETEs at once answer 204 and 404 or 204 within 10 s ({sorted(answers.items())})")
        for p in nodes:
            check(t.until(lambda p=p: total(p, "c5") == gone, 10.0, 0.25), f"twice: {p.name} answers it as solo ({total(p, 'c5')})")
        check(t.until(lambda: not holders(nodes, "c5"), 10.0, 0.25), f"twice: no node keeps a directory ({holders(nodes, 'c5')})")
        create(nodes, cluster, nodes[2], "c5", 5, 1)
        st, said = t.landed(partial(t.http_put, nodes[0].http, "/c5/z1", '{"x": 99}'), 15.0)
        check(200 <= st < 300, f"twice: a write into the re-created index lands ({st} {said[:150]})")
        check(t.until(lambda: all(total(p, "c5") == 1 for p in nodes), 15.0, 0.25),
              f"twice: every node counts 1 ({[total(p, 'c5') for p in nodes]})")
    finally:
        for p in [*nodes, solo]:
            p.stop()


def test_delete_writers(binary: str, root: Path) -> None:
    nodes, solo, cluster = cluster3(binary, root)
    try:
        create(nodes, cluster, nodes[0], "w5", 5, 1)
        fill(nodes, "w5", 10)
        stop = threading.Event()
        acked: list[tuple[str, float]] = []  # (id, when its request started)
        lock = threading.Lock()

        def writer(i: int, p: t.Process) -> None:
            n = 0
            while not stop.is_set():
                doc = f"n{i}_{n}"
                n += 1
                t0 = time.monotonic()
                st, _, _ = t.http_put(p.http, f"/w5/{doc}", json.dumps({"x": n}), timeout=60.0)
                if 200 <= st < 300:
                    with lock:
                        acked.append((doc, t0))
                time.sleep(0.02)

        threads = [threading.Thread(target=writer, args=(i, p)) for i, p in enumerate(nodes)]
        for th in threads:
            th.start()
        time.sleep(1.0)
        st, text, took = timed_delete(nodes[1], "w5")
        deleted_at = time.monotonic()
        check(st == 204 and took < 10.0, f"writers: DELETE at node2 under writers answers 204 within 10 s ({st} in {took:.1f} s: {text})")
        time.sleep(4.0)
        stop.set()
        for th in threads:
            th.join()
        after = [doc for doc, t0 in acked if t0 > deleted_at]
        check(bool(after), f"writers: writes begun after the 204 land ({len(after)} of {len(acked)} acked)")
        check(t.until(lambda: len({str(total(p, "w5")) for p in nodes}) == 1, 20.0, 0.5),
              f"writers: every node counts alike ({[total(p, 'w5') for p in nodes]})")
        back = [f"{p.name}:d{k}" for p in nodes for k in range(10) if call(p.http, "GET", f"/w5/d{k}")[0] == 200]
        check(not back, f"writers: no pre-delete document returns ({back[:10]})")
        lost = [f"{p.name}:{doc}" for p in nodes for doc in after if call(p.http, "GET", f"/w5/{doc}")[0] != 200]
        check(not lost, f"writers: every write acked after the 204 reads back everywhere (missing {len(lost)}: {lost[:10]})")
        markers = t.shard_markers(nodes, "w5")
        plain = [p.name for p in nodes if (p.data / "w5" / "group").exists()]
        check(not (markers and plain), f"writers: no shard directory of the deleted groups beside the new index "
                                       f"({sorted(markers)} and plain at {plain})")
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


def put_blob(port: int, path: str, blob: bytes, seconds: float = 30.0) -> tuple[int, bytes, int]:
    """blob_call's PUT, sent again after each 503 for up to `seconds`, as `t.landed` sends a write (a fresh index's
    group still electing answers 503 with Retry-After 1, R-P1); the last status and body, and the 503s met."""
    refused, end = 0, time.monotonic() + seconds
    while True:
        st, text = blob_call(port, "PUT", path, blob)
        if st != 503 or time.monotonic() >= end:
            return st, text, refused
        refused += 1
        time.sleep(1.0)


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
                st, text, refused = put_blob(at.http, f"/{index}/big{i}", blob)
                check(200 <= st < 300, f"{index}: a {size >> 20} MiB PUT at {at.name}{'' if at is holder or index != 'blob1' else ' (lacking its shard)'} lands, no broken pipe ({st} {text[:150]!r}, after {refused} 503s)")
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
    cases: dict[str, Callable[[str, Path], None]] = {"views": test_views, "delete": test_delete, "blob": test_blob, "delete_down": test_delete_down,
             "delete_refused": test_delete_refused, "delete_removed": test_delete_removed, "delete_twice": test_delete_twice, "delete_writers": test_delete_writers,
             "delete_leader_down": test_delete_leader_down}

    def once() -> int:
        root = Path(tempfile.mkdtemp(prefix=f"cluster_parity.{case}.", dir=os.getcwd()))
        try:
            return t.spawn_user.as_node_user(root, partial(run_case, cases[case], binary, case, root))
        finally:
            if "CLUSTER_PROCESS_KEEP" not in os.environ:
                shutil.rmtree(root, ignore_errors=True)

    return t.rounds(once, sys.argv[3:])


def run_case(test: Callable[[str, Path], None], binary: str, case: str, root: Path) -> int:
    """`case` in `root`: 0 when every check passed, its logs printed when one failed."""
    print(case, flush=True)
    try:
        test(binary, root)
    finally:
        if t.FAILURES:
            for threads in t.HUNG:
                print(f"--- threads of {threads}")
            for log in sorted(root.glob("*.log")):
                text = log.read_text(errors="replace")
                for report in t.sanitizer_reports(text):
                    print(f"--- {log.name}: a sanitizer report\n{report}")
                print(f"--- {log.name} (last 40 lines)")
                print("\n".join(text.splitlines()[-40:]))
    if t.FAILURES:
        print(f"{len(t.FAILURES)} checks FAILED", file=sys.stderr)
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
