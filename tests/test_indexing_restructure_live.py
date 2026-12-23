#!/usr/bin/env python3
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.

"""D203 on a live node: O1, the stored record holds no `_version`, and a read and a dump return it last, at the
document's version; O2, a RESTORE answers searchable by default, and with `refresh=false` it answers before its
documents are searchable, which the autocommit then makes visible without an explicit commit.

Usage: test_indexing_restructure_live.py BINARY   (boots a node on a free port and a fresh data directory)
Named outside ctest's tests/test_*_http.py glob until dumps inject `_version` and RESTORE takes `refresh=false`
(handler.cc, search_views.cc, after cluster lands); it is renamed test_indexing_restructure_http.py then.
"""

import http.client
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

binary = os.path.abspath(sys.argv[1])
work = tempfile.mkdtemp(prefix="indexing-restructure-")
with socket.socket() as s:
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
args = [binary, "--port", str(port), "--name", "irlive", "-D", os.path.join(work, "data")]
if os.geteuid() == 0:
    import pwd

    nobody = pwd.getpwnam("nobody")
    os.makedirs(os.path.join(work, "data"))
    for path in (work, os.path.join(work, "data")):
        os.chown(path, nobody.pw_uid, nobody.pw_gid)
    args += ["--uid", str(nobody.pw_uid), "--gid", str(nobody.pw_gid)]
log = open(os.path.join(work, "node.log"), "w")  # noqa: SIM115 (the node writes it until it is killed)
node = subprocess.Popen(args, stdout=log, stderr=subprocess.STDOUT)
failures = 0


def call(method, path, body=None):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=60)
    headers = {"Content-Type": "application/json", "Accept": "application/json"}
    conn.request(method, path, body=body, headers=headers)
    resp = conn.getresponse()
    data = resp.read()
    conn.close()
    return resp.status, data


def check(label, ok, got):
    global failures
    failures += not ok
    print(f"{'ok' if ok else 'FAIL':<4} {label:<66} -> {got}")


def restore(index, docs, query=""):
    return call("RESTORE", f"/{index}/{query}", json.dumps(docs))


def count(index):
    status, data = call("COUNT", f"/{index}/")
    return json.loads(data).get("total") if status == 200 else ("status", status)


def keys(obj):
    return [k for k in obj if not k.startswith("#")]


def dumped(index):
    status, data = call("DUMP", f"/{index}/")
    return {d.get("_id"): d for d in json.loads(data)} if status == 200 else {}


try:
    for _ in range(240):
        try:
            if call("GET", "/")[0] == 200:
                break
        except OSError:
            pass
        if node.poll() is not None:
            sys.exit("node exited before ready: " + os.path.join(work, "node.log"))
        time.sleep(0.25)

    # O1: an input naming `_version` before its fields, and one naming none. Reads and dumps put `_version` last.
    docs = [{"_id": "a", "_version": 1, "name": "x", "n": 1}, {"_id": "b", "name": "y", "n": 2}]
    status, data = restore("o1", docs)
    check("RESTORE of two documents", status == 200, (status, data[:160]))
    for doc_id, want in (("a", ["_id", "name", "n", "_version"]), ("b", ["_id", "name", "n", "_version"])):
        status, data = call("GET", f"/o1/{doc_id}")
        got = json.loads(data) if status == 200 else {}
        check(
            f"read of {doc_id}: `_version` last, at version 1",
            keys(got) == want and got.get("_version") == 1,
            (status, keys(got), got.get("_version")),
        )
    dump = dumped("o1")
    for doc_id in ("a", "b"):
        got = dump.get(doc_id, {})
        check(
            f"dump of {doc_id}: `_version` last, at version 1",
            keys(got)[-1:] == ["_version"] and got.get("_version") == 1 and keys(got).count("_version") == 1,
            keys(got),
        )
    status, data = restore("o1", [{"_id": "a", "name": "x2", "n": 3}])
    check("a second RESTORE of a", status == 200, (status, data[:160]))
    status, data = call("GET", "/o1/a")
    got = json.loads(data) if status == 200 else {}
    check(
        "read of a after it: `_version` last, at version 2",
        keys(got) == ["_id", "name", "n", "_version"] and got.get("_version") == 2,
        (status, keys(got), got.get("_version")),
    )
    got = dumped("o1").get("a", {})
    check(
        "dump of a after it: `_version` last, at version 2",
        keys(got)[-1:] == ["_version"] and got.get("_version") == 2,
        (keys(got), got.get("_version")),
    )

    # O2: a RESTORE answer means its documents are searchable, unless it asks `refresh=false`.
    n = 50
    batch = [{"_id": f"d{i}", "v": i} for i in range(n)]
    status, data = restore("o2a", batch)
    total = count("o2a")
    check(
        f"RESTORE without the parameter: all {n} searchable on its answer",
        status == 200 and total == n,
        (status, total),
    )
    status, data = restore("o2b", batch, "?refresh=false")
    total = count("o2b")
    check("RESTORE with refresh=false: none searchable on its answer", status == 200 and total == 0, (status, total))
    deadline = time.time() + 20
    while time.time() < deadline and count("o2b") != n:
        time.sleep(0.25)
    total = count("o2b")
    check(f"refresh=false: the autocommit makes all {n} searchable, no commit asked", total == n, total)
    status, data = restore("o2c", batch, "?refresh=nope")
    check("RESTORE with a refresh level it does not know: 400", status == 400, (status, data[:120]))
finally:
    node.kill()
    node.wait()
    log.close()
    if failures:
        with open(os.path.join(work, "node.log"), errors="replace") as f:
            print(f.read()[-4000:])
    shutil.rmtree(work, ignore_errors=True)
print(f"failures: {failures}")
sys.exit(1 if failures else 0)
