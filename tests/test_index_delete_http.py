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

"""DELETE of an index on a live node: the index's recent writers and its readers, during the DELETE too, leave it
deletable (204, then 404); its nested index stays; a new index at its path, in the same process, has its own schema
(a reused field name takes its new type).

Usage: test_index_delete_http.py BINARY   (boots a node on a free port and a fresh data directory in the default
temporary directory; as root, the node runs as nobody)
"""
import http.client, json, os, shutil, subprocess, sys, tempfile, threading, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "cluster"))
from test_cluster_process import free_port  # below the ephemeral range: no connect takes it first

binary = os.path.abspath(sys.argv[1])
work = tempfile.mkdtemp(prefix="index-delete-")
port = free_port()
args = [binary, "--port", str(port), "--name", "indexdelete", "-D", os.path.join(work, "data")]
if os.geteuid() == 0:
    # xapiand refuses to run as root without --uid: it runs as nobody, in a directory nobody owns.
    import pwd
    nobody = pwd.getpwnam("nobody")
    os.makedirs(os.path.join(work, "data"))
    for path in (work, os.path.join(work, "data")):
        os.chown(path, nobody.pw_uid, nobody.pw_gid)
    args += ["--uid", str(nobody.pw_uid), "--gid", str(nobody.pw_gid)]
node = subprocess.Popen(args, stdout=open(os.path.join(work, "node.log"), "w"), stderr=subprocess.STDOUT)
failures = 0


def call(method, path, body=None):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=60)
    conn.request(method, path, body=body, headers={"Content-Type": "application/json"})
    resp = conn.getresponse()
    data = resp.read()
    conn.close()
    return resp.status, data


def check(label, ok, got):
    global failures
    failures += not ok
    print("%-4s %-58s -> %s" % ("ok" if ok else "FAIL", label, got))


def schema_fields(index):
    status, data = call("GET", "/%s/" % index)
    if status != 200:
        return status, {}
    schema = json.loads(data).get("_schema", {})
    return status, {k: v.get("_type") for k, v in schema.items() if not k.startswith("_")}


try:
    for _ in range(240):
        try:
            if call("GET", "/")[0] == 200:
                break
        except OSError:
            pass
        if node.poll() is not None:
            sys.exit("node exited before ready: " + os.path.join(work, "node.log"))
        time.sleep(0.5)

    # Recent writers and readers: documents written, committed, searched and read just before the DELETE.
    for i in range(1, 21):
        status, _ = call("PUT", "/live/%d" % i, json.dumps({"user": "u%d" % i, "message": "hello %d" % i}))
        assert status < 300, status
    status, _ = call("PUT", "/live/21?commit", json.dumps({"user": "u21", "message": "hello 21"}))
    assert status < 300, status
    status, _ = call("PUT", "/live/nested/1?commit", json.dumps({"kept": "yes"}))
    assert status < 300, status
    status, data = call("SEARCH", "/live/", json.dumps({"_query": {"user": "u3"}}))
    check("a search before the DELETE finds its document", status == 200 and json.loads(data)["total"] == 1, status)
    check("a GET before the DELETE reads its document", call("GET", "/live/2")[0] == 200, "")
    status, fields = schema_fields("live")
    check("the old schema has the old fields", fields.get("user") == "text" and "message" in fields, fields)

    # Readers keep searching while the DELETE runs: each answers 200 or 404, never a server error.
    stop = threading.Event()
    reader_statuses = []

    def reader():
        while not stop.is_set():
            try:
                reader_statuses.append(call("SEARCH", "/live/", json.dumps({"_query": {"user": "u1"}}))[0])
            except OSError as exc:
                reader_statuses.append(repr(exc))

    readers = [threading.Thread(target=reader) for _ in range(4)]
    for thread in readers:
        thread.start()
    time.sleep(0.2)
    status, data = call("DELETE", "/live/")
    check("DELETE of a live index answers 204", status == 204, (status, data[:160]))
    time.sleep(0.2)
    stop.set()
    for thread in readers:
        thread.join()
    bad = sorted({s for s in reader_statuses if s not in (200, 404)}, key=str)
    check("the readers during the DELETE got 200 or 404", not bad and reader_statuses, (len(reader_statuses), bad))

    status, data = call("DELETE", "/live/")
    check("a second DELETE answers 404", status == 404, (status, data[:160]))
    check("a deleted document is not found", call("GET", "/live/2")[0] == 404, "")
    status, data = call("GET", "/live/nested/1")
    check("the nested index is kept", status == 200 and b"yes" in data, status)

    # `strata` past the first segment is the engine's own directory of the index above: no index is created there,
    # and the refusal stores no settings; as the first segment it is a name.
    status, data = call("PUT", "/live/strata/1", json.dumps({"kept": "no"}))
    check("a nested index named strata is refused (400)", status == 400 and b"strata" in data, (status, data[:160]))
    check("the refused index has no settings", call("GET", "/.xapiand/indexes/live%2Fstrata")[0] == 404, "")
    status, _ = call("PUT", "/strata/1?commit", json.dumps({"kept": "yes"}))
    check("an index named strata is created", status < 300, status)
    check("its settings are stored", call("GET", "/.xapiand/indexes/strata")[0] == 200, "")

    # A new index at the path, in the same process, reuses a field name with another type: it has its own schema,
    # not the deleted index's (whose "user" is text).
    status, data = call("PUT", "/live/1?commit", json.dumps({"user": 7}))
    check("a new index at the path takes a reused field's new type", status < 300, (status, data[:160]))
    status, fields = schema_fields("live")
    check("the new index's schema has only its field, typed anew", status == 200 and list(fields) == ["user"] and fields["user"] != "text", (status, fields))
    status, data = call("SEARCH", "/live/", json.dumps({"_query": "*"}))
    check("the new index holds only its document", status == 200 and json.loads(data)["total"] == 1, (status, data[:160]))

    # Writers whose schema lives in another user index (`_foreign`) save it there while that index is DELETEd: each
    # save holds its gate, so the index is whole after the 204, shard files only with its settings document. A save
    # that meets the delete's tombstone answers 503 (the placement refuses a deleted index), never a 5xx of another kind.
    def foreign_race(i):
        fs, fa = "fs%d" % i, "fa%d" % i
        call("PUT", "/%s/" % fa, json.dumps({"_schema": {"_type": "foreign/object", "_foreign": "%s/schema1" % fs}}))
        call("PUT", "/%s/seed?commit" % fa, json.dumps({"f0": "x"}))
        stop, statuses, counter = threading.Event(), [], iter(range(1, 10**9))

        def writer():
            while not stop.is_set():
                k = next(counter)
                statuses.append(call("PUT", "/%s/w%d?commit" % (fa, k), json.dumps({"f%d" % k: "x"}))[0])

        writers = [threading.Thread(target=writer) for _ in range(3)]
        for t in writers:
            t.start()
        time.sleep(0.15)
        deleted = call("DELETE", "/%s/" % fs)[0]
        stop.set()
        for t in writers:
            t.join()
        settings = call("GET", "/.xapiand/indexes/%s" % fs)[0]
        shards = [r for r, _, _ in os.walk(os.path.join(work, "data", fs)) if os.path.basename(r) == "strata"]
        return deleted, bool(shards), settings, sorted(set(statuses))

    races = [foreign_race(i) for i in range(10)]
    broken = [r for r in races if r[0] != 204 or r[1] != (r[2] == 200) or any(st >= 300 and st != 503 for st in r[3])]
    check("foreign-schema writers racing a DELETE leave the index whole (10 races)", not broken, broken or races[:2])
finally:
    node.kill()
    node.wait()
    if failures:
        print(open(os.path.join(work, "node.log"), errors="replace").read()[-4000:])
    shutil.rmtree(work, ignore_errors=True)
print("failures: %d" % failures)
sys.exit(1 if failures else 0)
