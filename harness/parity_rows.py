#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
# SPDX-License-Identifier: MIT
"""The v0.4.0 parity rows (docs/release/v0.4.0-parity.md) that a process answers, each checked by value.

icase     R35: `sort=field:value&metric=...&icase=true` (and the body's `_icase`) orders strings without case
sortvalue R34: `sort=field:value` compares against `value`, not `:value`
range     R4: `GET /index/a..b` answers the documents whose ids lie in the range, numeric ids and keyword ids
boost     R44: `_boost` on a term raises its weight; a negative or non-integer boost answers 400
terms     R52: `_weight`, `_position`, `_positions`, `_bool_term` and `_spelling` change the terms a document holds
recurse   R56: `_recurse: false` leaves the sub-objects of an object unindexed
flags     R31: `spelling` and `synonyms` change no answer
options   R64, R65: `--version`, `--name`, `-v`, `--processors`, `--database-pool-size`, `--max-clients`, `--uid`
detach    R64: `-d`, `-P` and `-L`: the process leaves its parent, its pid and logs are where they were told to go
names     R68: a joining node's `--name` taken in the cluster is refused naming it; a generated name is drawn again

  parity_rows.py XAPIAND_BINARY CASE
  parity_rows.py mutate NAME     takes the fix NAME (icase icasebody sortvalue recovery range boost names) out of the sources, for a fails-without build
"""

from __future__ import annotations

import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
from collections.abc import Callable
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tests" / "cluster"))
import test_cluster_process as cp  # pyrefly: ignore[missing-import]  # the process harness the cluster's tests share

check = cp.check
Process = cp.Process


def solo(binary: str, root: Path, name: str = "solo", args: list[str] | None = None) -> cp.Process:
    """A node on its own directory, ready."""
    node = Process(binary, root, name, args or [])
    check(node.ready(), f"{name} answers GET /")
    return node


def put(port: int, path: str, body: object) -> None:
    status, _, text = cp.http_put(port, f"{path}?commit", json.dumps(body))
    check(status in (200, 201, 204), f"PUT {path} answers {status} ({text[:80]})")


def search(port: int, index: str, query: str, body: object | None = None) -> tuple[int, dict[str, object]]:
    """`SEARCH /index/?query` as JSON: the status and the answer."""
    status, _, text = cp.http_put(
        port, f"/{index}/?{query}", json.dumps(body) if body is not None else "", method="SEARCH"
    )
    try:
        answer = json.loads(text)
    except ValueError:
        answer = None
    return status, answer if isinstance(answer, dict) else dict[str, object]()


def ids(answer: dict[str, object]) -> list[str]:
    hits = answer.get("hits")
    return [str(h["_id"]) for h in hits if isinstance(h, dict)] if isinstance(hits, list) else []


def hits(answer: dict[str, object]) -> list[dict[str, object]]:
    found = answer.get("hits")
    return [h for h in found if isinstance(h, dict)] if isinstance(found, list) else []


def info_terms(port: int, index: str, doc: str, field: str) -> dict[str, dict[str, object]]:
    """The terms a document holds under `field`, from `GET /index/doc:info`, each with its frequencies."""
    status, text = cp.http_get(port, f"/{index}/{doc}:info")
    if status != 200:
        return {}
    terms = json.loads(text).get("terms", {})
    found = terms.get(field) if isinstance(terms, dict) else None
    return found if isinstance(found, dict) else dict[str, dict[str, object]]()


def test_icase(binary: str, root: Path) -> None:
    """R35: three names a case and a letter apart from `smith`; the ordering by edit distance reads case or not."""
    node = solo(binary, root)
    try:
        for doc, name in (("upper", "SMITH"), ("typo", "smyth"), ("exact", "smith")):
            put(node.http, f"/s/{doc}", {"name": name})
        by = "sort=name:smith&metric=levenshtein&limit=5"
        status, answer = search(node.http, "s", by)
        check(
            status == 200 and ids(answer) == ["exact", "typo", "upper"],
            f"without icase the exact name is first, SMITH last ({ids(answer)})",
        )
        status, answer = search(node.http, "s", by + "&icase=false")
        check(status == 200 and ids(answer) == ["exact", "typo", "upper"], f"icase=false reads case ({ids(answer)})")
        status, answer = search(node.http, "s", by + "&icase=true")
        got = ids(answer)
        check(
            status == 200 and set(got[:2]) == {"exact", "upper"} and got[2:] == ["typo"],
            f"with icase SMITH and smith tie ahead of smyth ({got})",
        )
        status, answer = search(
            node.http, "s", "limit=5", {"_sort": {"name": {"_value": "smith", "_metric": "levenshtein"}}}
        )
        check(
            status == 200 and ids(answer) == ["exact", "typo", "upper"], f"the body's sort reads case ({ids(answer)})"
        )
        status, answer = search(
            node.http,
            "s",
            "limit=5",
            {"_sort": {"name": {"_value": "smith", "_metric": "levenshtein", "_icase": True}}},
        )
        got = ids(answer)
        check(
            status == 200 and set(got[:2]) == {"exact", "upper"} and got[2:] == ["typo"],
            f"the body's `_icase` ignores case ({got})",
        )
        status, _ = search(node.http, "s", "limit=5", {"_sort": {"name": {"_value": "smith", "_icase": "yes"}}})
        check(status == 400, f"an `_icase` that is not a boolean answers 400 ({status})")
    finally:
        node.stop()


def test_sortvalue(binary: str, root: Path) -> None:
    """R34: `sort=name:smith` compares against `smith`, not `:smith`: the plain name is nearer than the one with a colon."""
    node = solo(binary, root)
    try:
        for doc, name in (("colon", ":smith"), ("plain", "smith")):
            put(node.http, f"/v/{doc}", {"name": name})
        status, answer = search(node.http, "v", "sort=name:smith&metric=levenshtein&limit=5")
        check(status == 200 and ids(answer) == ["plain", "colon"], f"the sort value is `smith` ({ids(answer)})")
    finally:
        node.stop()


def test_range(binary: str, root: Path) -> None:
    """R4: a GET whose id is `a..b` searches the ids in it."""
    node = solo(binary, root)
    try:
        for i in range(1, 8):
            put(node.http, f"/n/{i}", {"v": i})
        for i in "abcdefg":
            put(node.http, f"/k/{i}", {"v": i})
        status, text = cp.http_get(node.http, "/n/3..5")
        got = sorted(ids(json.loads(text))) if status == 200 else list[str]()
        check(status == 200 and got == ["3", "4", "5"], f"GET /n/3..5 answers the ids 3, 4 and 5 ({status} {got})")
        status, text = cp.http_get(node.http, "/n/6..9")
        got = sorted(ids(json.loads(text))) if status == 200 else list[str]()
        check(status == 200 and got == ["6", "7"], f"GET /n/6..9 stops at the last id ({status} {got})")
        status, text = cp.http_get(node.http, "/k/b..d")
        got = sorted(ids(json.loads(text))) if status == 200 else list[str]()
        check(
            status == 200 and got == ["b", "c", "d"], f"GET /k/b..d answers the keyword ids b, c and d ({status} {got})"
        )
        status, text = cp.http_get(node.http, "/n/3..5?limit=2")
        check(status == 200 and len(ids(json.loads(text))) == 2, "a range pages like any search")
        status, text = cp.http_get(node.http, "/n/3..5.v")
        check(
            status == 200 and "3" not in text and "#weight" not in text,
            f"GET /n/3..5.v keeps the selector `v` ({status} {text[:80]!r})",
        )
        status, text = cp.http_get(node.http, "/n/4")
        check(status == 200 and "3" not in text.split('"v"')[0], "a plain id still answers its document")
    finally:
        node.stop()


def boost_weights(port: int, index: str, red: object) -> dict[str, float]:
    query = {"_query": {"_or": [{"k": red}, {"k": "blue"}]}}
    status, answer = search(port, index, "comments&limit=5", query)
    return {str(h["_id"]): float(str(h.get("#weight"))) for h in hits(answer)} if status == 200 else {}


def test_boost(binary: str, root: Path) -> None:
    """R44: `_boost` is a term's within-query frequency: the boosted term outweighs one it ties with."""
    node = solo(binary, root)
    try:
        put(node.http, "/c/red", {"k": {"_type": "keyword", "_value": "red"}})
        put(node.http, "/c/blue", {"k": {"_type": "keyword", "_value": "blue"}})
        plain = boost_weights(node.http, "c", "red")
        check(
            len(plain) == 2 and plain["red"] == plain["blue"] and plain["red"] > 0,
            f"two terms of one frequency tie ({plain})",
        )
        boosted = boost_weights(node.http, "c", {"_value": "red", "_boost": 4})
        check(
            len(boosted) == 2 and boosted["red"] > boosted["blue"],
            f"`_boost: 4` raises the term's weight over its tie ({boosted})",
        )
        check(boosted.get("blue") == plain.get("blue"), "the other term's weight is the same")
        one = boost_weights(node.http, "c", {"_value": "red", "_boost": 1})
        check(one == plain, f"`_boost: 1` is the plain term ({one})")
        for bad in (-1, "high", 1.5):
            status, _ = search(node.http, "c", "", {"_query": {"k": {"_value": "red", "_boost": bad}}})
            check(status == 400, f"`_boost: {bad!r}` answers 400 ({status})")
    finally:
        node.stop()


def test_terms(binary: str, root: Path) -> None:
    """R52: the term properties show in the terms a document holds, and in what a search matches and weighs."""
    node = solo(binary, root)
    try:
        port = node.http
        # `_weight`: the frequency the document's term holds, and the rank it gives.
        put(port, "/w/one", {"t": {"_value": "apple pie", "_weight": 1}})
        put(port, "/w/eight", {"t": {"_value": "apple tart", "_weight": 8}})
        held = {
            w: info_terms(port, "w", d, "t.S").get(w, {}).get("ttf") for d, w in (("one", "pie"), ("eight", "tart"))
        }
        check(held == {"pie": 1, "tart": 8}, f"`_weight` is the term's frequency in the document: its total ({held})")
        status, answer = search(port, "w", "q=t:apple&limit=5")
        check(status == 200 and ids(answer) == ["eight", "one"], f"the heavier document ranks first ({ids(answer)})")
        # `_positions`: phrases need them, in order; a field without has none.
        put(port, "/p/a", {"t": "apple pie"})
        put(port, "/p/b", {"t": "pie apple"})
        status, answer = search(port, "p", "limit=5", {"_query": {"t": {"_phrase": "apple pie"}}})
        check(status == 200 and ids(answer) == ["a"], f"a phrase matches the words in order ({ids(answer)})")
        check(
            info_terms(port, "p", "a", "t.S").get("apple", {}).get("positions") == [1], "the words hold their positions"
        )
        put(port, "/np/a", {"t": {"_value": "apple pie", "_positions": False}})
        check("positions" not in info_terms(port, "np", "a", "t.S").get("apple", {}), "`_positions: false` stores none")
        status, answer = search(port, "np", "limit=5", {"_query": {"t": {"_phrase": "apple pie"}}})
        check(status == 200 and ids(answer) == [], f"a field without positions matches no phrase ({ids(answer)})")
        status, answer = search(port, "np", "q=t:apple&limit=5")
        check(ids(answer) == ["a"], "its words still match")
        # `_position`: where a term sits.
        put(port, "/ps/a", {"k": {"_type": "keyword", "_value": "red", "_position": 10}})
        check(
            info_terms(port, "ps", "a", "k.K").get("red", {}).get("positions") == [10],
            "`_position: 10` puts the term at 10",
        )
        # `_bool_term`: no weight at all.
        put(port, "/bt/weighed", {"k": {"_type": "keyword", "_value": "red"}})
        put(port, "/bt2/plain", {"k": {"_type": "keyword", "_value": "red", "_bool_term": True}})
        check(info_terms(port, "bt2", "plain", "k.K").get("red", {}).get("ttf") == 0, "a boolean term has no frequency")
        status, answer = search(port, "bt2", "q=k:red&comments")
        check(
            [h.get("#weight") for h in hits(answer)] == [0.0],
            f"a boolean term weighs nothing ({[h.get('#weight') for h in hits(answer)]})",
        )
        status, answer = search(port, "bt", "q=k:red&comments")
        weights = [h.get("#weight") for h in hits(answer)]
        check(
            len(weights) == 1 and isinstance(weights[0], float) and weights[0] > 0.0, f"a plain term weighs ({weights})"
        )
        # `_spelling`: accepted, and no term differs (v0.4.0 only fed a dictionary nothing read).
        put(port, "/sp/a", {"t": {"_value": "apple pie", "_spelling": True}})
        put(port, "/sp/b", {"t": "apple pie"})
        check(
            info_terms(port, "sp", "a", "t.S").keys() == info_terms(port, "sp", "b", "t.S").keys() == {"apple", "pie"},
            "`_spelling` leaves the document's terms as they are",
        )
    finally:
        node.stop()


def test_recurse(binary: str, root: Path) -> None:
    """R56: an object with `_recurse: false` has no field of its own indexed; its siblings and parents are."""
    node = solo(binary, root)
    try:
        port = node.http
        put(port, "/r1/a", {"top": "x", "obj": {"a": "findme", "deep": {"b": "deeper"}}})
        put(port, "/r2/a", {"top": "x", "obj": {"_recurse": False, "a": "findme", "deep": {"b": "deeper"}}})
        put(port, "/r3/a", {"top": "x", "obj": {"a": "findme", "deep": {"_recurse": False, "b": "deeper"}}})
        for index, found in (("r1", ("findme", "deeper")), ("r2", ()), ("r3", ("findme",))):
            for field, word in (("obj.a", "findme"), ("obj.deep.b", "deeper")):
                status, answer = search(port, index, f"q={field}:{word}&limit=5")
                want = ["a"] if word in found else list[str]()
                check(status == 200 and ids(answer) == want, f"{index}: {field}:{word} finds {want} ({ids(answer)})")
            status, answer = search(port, index, "q=top:x&limit=5")
            check(ids(answer) == ["a"], f"{index}: the sibling field `top` is indexed")
        status, text = cp.http_get(port, "/r2/a")
        check(status == 200 and "findme" in text, "the unindexed object is still the document's data")
    finally:
        node.stop()


def test_flags(binary: str, root: Path) -> None:
    """R31: `spelling` and `synonyms` are read and change no answer (v0.4.0 only logged what it found)."""
    node = solo(binary, root)
    try:
        for doc, text in (("a", "apple pie"), ("b", "apples"), ("c", "cherry")):
            put(node.http, f"/f/{doc}", {"t": text})
        _, base = search(node.http, "f", "q=t:apple&limit=5&comments")
        for flags in ("spelling=true", "synonyms=true", "spelling=true&synonyms=true", "spelling=false&synonyms=false"):
            status, answer = search(node.http, "f", f"q=t:apple&limit=5&comments&{flags}")
            same = status == 200 and [(h["_id"], h.get("#weight")) for h in hits(answer)] == [
                (h["_id"], h.get("#weight")) for h in hits(base)
            ]
            check(same and bool(ids(base)), f"{flags} answers what the plain search does ({ids(answer)})")
    finally:
        node.stop()


def root_options(port: int) -> dict[str, object]:
    status, text = cp.http_get(port, "/")
    answer = json.loads(text) if status == 200 else None
    return answer if isinstance(answer, dict) else dict[str, object]()


def test_options(binary: str, root: Path) -> None:
    """R64, R65: the options that reach what a running node reports."""
    out = subprocess.run([binary, "--version"], capture_output=True, text=True, timeout=30, check=False)
    version = out.stdout.strip()
    check(
        out.returncode == 0 and re.search(r"\d+\.\d+\.\d+", version) is not None,
        f"--version prints the version ({version!r})",
    )
    node = solo(binary, root, "named", ["-vvv", "--processors", "2", "--database-pool-size", "7"])
    try:
        answer = root_options(node.http)
        options = answer.get("options", {})
        assert isinstance(options, dict)
        server = answer.get("server")
        check(
            isinstance(server, dict) and str(server.get("version")) in version,
            "--version is the server's version",
        )
        check(answer.get("name") == "named", f"--name names the node ({answer.get('name')})")
        check(options.get("verbosity") == 3, f"-vvv is verbosity 3 ({options.get('verbosity')})")
        check(options.get("processors") == 2, f"--processors 2 ({options.get('processors')})")
        pools = options.get("thread_pools", {})
        check(isinstance(pools, dict) and pools.get("num_http_servers") == 2, f"one reactor per processor ({pools})")
        cache = options.get("cache", {})
        check(isinstance(cache, dict) and cache.get("database_pool_size") == 7, f"--database-pool-size 7 ({cache})")
    finally:
        node.stop()
    node = solo(binary, root, "verbose", ["--verbosity", "2", "--uid", str(os.getuid()), "--gid", str(os.getgid())])
    try:
        options = root_options(node.http).get("options", {})
        check(isinstance(options, dict) and options.get("verbosity") == 2, "--verbosity 2 is verbosity 2")
        check(node.process.poll() is None, "--uid and --gid of the user running it start the node")
    finally:
        node.stop()
    # --max-clients above what the descriptor limit holds is reduced to it, and said so.
    node = solo(
        binary, root, "clients", ["--max-files", "4000", "--database-pool-size", "10", "--max-clients", "100000000"]
    )
    try:
        text = node.text()
        check(
            re.search(r"max_clients has been reduced to \d+", text) is not None,
            "a --max-clients past the descriptors is reduced, and logged",
        )
    finally:
        node.stop()
    node = solo(
        binary, root, "fewclients", ["--max-files", "4000", "--database-pool-size", "10", "--max-clients", "50"]
    )
    try:
        check("max_clients has been reduced" not in node.text(), "a --max-clients the descriptors hold is kept")
    finally:
        node.stop()


def test_detach(binary: str, root: Path) -> None:
    """R64: -d leaves the launcher at once; -P holds the pid of the running node, removed at its end; -L holds its log."""
    data = root / "detached"
    data.mkdir()
    pidfile, logfile = root / "node.pid", root / "node.log"
    port = cp.free_port()
    launcher = subprocess.run(
        [
            binary,
            "-d",
            "--name",
            "detached",
            "--port",
            str(port),
            "--bind-address",
            "127.0.0.1",
            "-D",
            str(data),
            "-P",
            str(pidfile),
            "-L",
            str(logfile),
        ],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
    )
    pid = 0
    try:
        check(
            launcher.returncode == 0,
            f"-d: the launcher exits 0 ({launcher.returncode}: {launcher.stderr.strip()[:100]})",
        )
        check(launcher.stdout == "" and launcher.stderr == "", "-d: the launcher prints nothing")
        up = cp.until(lambda: cp.http_get(port, "/")[0] == 200 if _listening(port) else False, 30.0, 0.25)
        check(up, "-d: the node serves after the launcher left")
        pid = int(pidfile.read_text().strip()) if pidfile.exists() else 0
        check(pid > 0, f"-P: the pid file holds a pid ({pid})")
        alive = pid > 0 and _alive(pid)
        check(alive, "-P: that process is alive")
        check(
            cp.until(
                lambda: "Ready to Rock" in (logfile.read_text(errors="replace") if logfile.exists() else ""), 10.0
            ),
            "-L: the log file holds the node's log",
        )
        os.kill(pid, signal.SIGTERM)
        check(cp.until(lambda: not _alive(pid), 30.0), "SIGTERM stops the detached node")
        check(not pidfile.exists(), "-P: the pid file is removed at the end")
    finally:
        if pid > 0 and _alive(pid):
            os.kill(pid, signal.SIGKILL)
    # Not detached: the pid file holds the process itself, and the log file holds its log as well.
    pidfile2, logfile2 = root / "fore.pid", root / "fore.log"
    node = Process(binary, root, "fore", ["-P", str(pidfile2), "-L", str(logfile2)])
    try:
        check(node.ready(), "a node with -P and -L answers")
        check(
            pidfile2.exists() and int(pidfile2.read_text().strip()) == node.process.pid,
            "-P: the pid file holds the node's pid",
        )
        check("Ready to Rock" in logfile2.read_text(errors="replace"), "-L: the log file holds the node's log")
    finally:
        node.stop()
    check(not pidfile2.exists(), "-P: the pid file is removed when the node stops")


def _listening(port: int) -> bool:
    import socket

    with socket.socket() as s:
        s.settimeout(0.5)
        return s.connect_ex(("127.0.0.1", port)) == 0


def _alive(pid: int) -> bool:
    try:
        os.kill(pid, 0)
    except OSError:
        return False
    return True


class Unnamed(cp.Process):
    """A node started with no `--name`: it draws a generated one."""

    def __init__(self, binary: str, root: Path, name: str, args: list[str], token: str) -> None:
        self.binary, self.name = binary, name
        self.http = cp.free_port()
        self.data = root / name
        self.data.mkdir(parents=True, exist_ok=True)
        self.log = root / f"{name}.log"
        argv = [binary, "--port", str(self.http), "--bind-address", "127.0.0.1", "-D", str(self.data), *args]
        env = {k: v for k, v in os.environ.items() if k != "XAPIAND_TOKEN"} | {"XAPIAND_TOKEN": token}
        with self.log.open("ab") as out:
            self.process = subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=out, stderr=out, env=env)


def joiner(binary: str, root: Path, name: str, token: str, seed: int, node_name: str | None = None) -> cp.Process:
    return Process(
        binary,
        root,
        name,
        ["--cluster-port", str(cp.free_port()), "--seed", f"127.0.0.1:{seed}", "--no-multicast"],
        token=token,
        node_name=node_name,
    )


def test_names(binary: str, root: Path) -> None:
    """R68: a `--name` another node holds is refused; a generated name is drawn again; a freed name is free."""
    port1 = cp.free_port()
    founder = Process(binary, root, "founder", ["--cluster-port", str(port1), "--no-multicast"])
    nodes: list[cp.Process] = [founder]
    try:
        check(founder.ready(), "the founder starts")
        token = founder.create()
        # A name the founder holds, the second joiner's own case aside.
        twin = joiner(binary, root, "twin", token, port1, node_name="FOUNDER")
        code = twin.exited(60.0)
        if code is None:
            twin.stop()
        check(code is not None and code != 0, f"a join named as the founder's exits nonzero ({code})")
        check("name (the node name FOUNDER is another node's" in twin.text(), "it says the name is taken")
        check(not (twin.data / ".xapiand" / "cluster" / "node.pem").exists(), "it joined nothing")
        check(not (twin.data / ".xapiand" / "node").exists(), "it keeps no name in its directory")
        # The refusal spent no use of the token: a join under a free name is admitted by the same token.
        one = joiner(binary, root, "one", token, port1, node_name="one")
        nodes.append(one)
        check(one.ready(), "a join under a free name is admitted")
        # The refused directory starts again under another name.
        again = joiner(binary, root, "twin", token, port1, node_name="again")
        nodes.append(again)
        check(again.ready(), "the refused directory joins under another name")
        names = {"founder", "one", "again"}
        check(
            cp.until(lambda: (v := cp.nodes_view(founder.http)) is not None and v[0] == names, 15.0),
            f"the cluster lists {sorted(names)}",
        )
        same = joiner(binary, root, "dup", token, port1, node_name="One")
        code = same.exited(60.0)
        if code is None:
            same.stop()
        check(
            code is not None and code != 0 and "another node's" in same.text(),
            "a name another member holds is taken without case",
        )
        # Nodes started without --name draw their own: each joins, and every name in the cluster is its own.
        for i in range(3):
            gen = Unnamed(
                binary,
                root,
                f"gen{i}",
                ["--cluster-port", str(cp.free_port()), "--seed", f"127.0.0.1:{port1}", "--no-multicast"],
                token,
            )
            nodes.append(gen)
            check(gen.ready(), f"gen{i}, started without --name, is admitted")
        view = cp.nodes_view(founder.http)
        listed = sorted(view[0]) if view else list[str]()
        check(len(listed) == 6 and len({n.lower() for n in listed}) == 6, f"every node's name is its own ({listed})")
    finally:
        for p in nodes:
            p.stop()


def test_at(binary: str, root: Path) -> None:
    """R18: `@` is an ordinary byte of a path: `a@b` is an index's name, not an index `a` at a host `b`."""
    node = solo(binary, root)
    try:
        put(node.http, "/a@b/1", {"v": "one"})
        status, text = cp.http_get(node.http, "/a@b/1")
        check(status == 200 and '"one"' in text, f"GET /a@b/1 answers the document ({status})")
        status, answer = search(node.http, "a@b", "limit=5")
        check(status == 200 and ids(answer) == ["1"], f"SEARCH /a@b/ lists the document ({status} {ids(answer)})")
        status, _ = cp.http_get(node.http, "/a/1")
        check(status == 404, f"the index `a` holds nothing ({status})")
        put(node.http, "/a/2", {"v": "two"})
        status, answer = search(node.http, "a@b", "limit=5")
        check(status == 200 and ids(answer) == ["1"], "a document of `a` is not in `a@b`")
    finally:
        node.stop()


CASES: dict[str, Callable[[str, Path], None]] = {
    "at": test_at,
    "icase": test_icase,
    "sortvalue": test_sortvalue,
    "range": test_range,
    "boost": test_boost,
    "terms": test_terms,
    "recurse": test_recurse,
    "flags": test_flags,
    "options": test_options,
    "detach": test_detach,
    "names": test_names,
}


# Where each fix is and the line that takes it out; a line that is not there once is an error, never a no-op.
MUTANTS: dict[str, tuple[str, str, str]] = {
    "icase": ("src/database/handler.cc", "properties[RESERVED_QUERYDSL_ICASE] = true;", "(void)0;"),
    "icasebody": ("src/query_dsl.cc", "icase = val.as_boolean();", "(void)0;"),
    "sortvalue": ("src/database/handler.cc", "auto value = sort.substr(pos + 1);", "auto value = sort.substr(pos);"),
    "recovery": (
        "src/cluster/membership_root.cc",
        "taken = taken || (n.state != sp::node_state::retired && ",
        "taken = taken || (true && ",
    ),
    "range": ("src/server/search_views.cc", "!range_id(request.path_parser).empty())", "false)"),
    "boost": ("src/query_dsl.cc", "wqf = static_cast<engine::termcount>(value.i64());", "(void)0;"),
    "names": ("src/cluster/membership_root.cc", "if (taken) {", "if (false) {"),
}


def mutate(name: str) -> int:
    path, was, becomes = MUTANTS[name]
    source = Path(__file__).resolve().parent.parent / path
    text = source.read_text()
    if text.count(was) != 1:
        print(f"mutate {name}: {path} holds {text.count(was)} of `{was}`", file=sys.stderr)
        return 2
    source.write_text(text.replace(was, becomes))
    print(f"mutate {name}: {path}: `{was}` is now `{becomes}`")
    return 0


def main() -> int:
    if sys.argv[1] == "mutate":
        return mutate(sys.argv[2])
    binary, case = sys.argv[1], sys.argv[2]
    root = Path(tempfile.mkdtemp(prefix=f"parity_rows.{case}.", dir=os.getcwd()))
    print(case, flush=True)
    try:
        CASES[case](binary, root)
    finally:
        if cp.FAILURES:
            for log in sorted(root.glob("*.log")):
                print(f"--- {log.name} (last 30 lines)")
                print("\n".join(log.read_text(errors="replace").splitlines()[-30:]))
        if "CLUSTER_PROCESS_KEEP" not in os.environ:
            shutil.rmtree(root, ignore_errors=True)
    if cp.FAILURES:
        print(f"{len(cp.FAILURES)} checks FAILED", file=sys.stderr)
        return 1
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
