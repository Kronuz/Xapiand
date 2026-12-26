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

"""The query DSL serves `_date`, `_time` and `_timedelta` as typed-value operators, as it serves `_datetime`.

Usage: test_query_dsl_date_http.py BINARY   (boots a node on a free port and a fresh data directory)
"""
import http.client, json, os, shutil, subprocess, sys, tempfile, time
from functools import partial

binary = os.path.abspath(sys.argv[1])
work = tempfile.mkdtemp(prefix="dsl-date-")
# As root (FreeBSD CI), xapiand needs a user to switch to: nobody, owning the work directory.
as_user = []
if os.geteuid() == 0:
    import pwd
    pw = pwd.getpwnam("nobody")
    os.chown(work, pw.pw_uid, pw.pw_gid)
    as_user = ["--uid", str(pw.pw_uid), "--gid", str(pw.pw_gid)]
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "cluster"))
from test_cluster_process import free_port, resent  # free_port: below the ephemeral range, no connect takes it first

port = free_port()
node = subprocess.Popen([binary, "--port", str(port), "--name", "dsldate", "-D", os.path.join(work, "data")] + as_user,
                        stdout=open(os.path.join(work, "node.log"), "w"), stderr=subprocess.STDOUT)
failures = 0


def send(method, path, body=None):
    """The status, the Retry-After header ("" for none) and the body."""
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=60)
    conn.request(method, path, body=body, headers={"Content-Type": "application/json"})
    resp = conn.getresponse()
    data = resp.read()
    conn.close()
    return resp.status, resp.getheader("Retry-After") or "", data


def call(method, path, body=None):
    status, _, data = send(method, path, body)
    return status, data


def put(path, doc):
    """A PUT that founds or writes an index: resent once on the open-deadline's 503 with Retry-After."""
    status, data, note = resent(partial(send, "PUT", path, json.dumps(doc)))
    if note:
        print(f"PUT {path} -> {status}{note}")
    assert status < 300, f"{status}{note}: {data[:160]!r}"


def search(query, index="dsl"):
    status, data = call("SEARCH", "/%s/" % index, json.dumps({"_query": query}))
    if status == 200:
        return status, sorted(str(h["_id"]) for h in json.loads(data).get("hits", []))
    return status, data[:160].decode("latin1")


def check(label, query, want_status, want_ids=None, want_text=None, index="dsl"):
    global failures
    status, got = search(query, index)
    ok = status == want_status and (want_ids is None or got == want_ids) and (want_text is None or want_text in got)
    failures += not ok
    print("%-4s %-44s -> %s %s" % ("ok" if ok else "FAIL", label, status, got))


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
    docs = {
        "1": {"d": "2020-01-02", "dt": "2020-01-02T10:30:00", "t": "10:30:00", "td": "+10:12:12"},
        "2": {"d": "2021-05-06", "dt": "2021-05-06T11:45:00", "t": "11:45:00", "td": "+01:02:03"},
    }
    for i, doc in docs.items():
        put("/dsl/%s?commit" % i, doc)

    # A1: each operator finds its document, by a field.
    check("d  _date", {"d": {"_date": "2020-01-02"}}, 200, ["1"])
    check("dt _datetime", {"dt": {"_datetime": "2021-05-06T11:45:00"}}, 200, ["2"])
    check("t  _time", {"t": {"_time": "10:30:00"}}, 200, ["1"])
    check("td _timedelta", {"td": {"_timedelta": "+01:02:03"}}, 200, ["2"])
    check("d  _date, in a list", {"_or": [{"d": {"_date": "2020-01-02"}}, {"d": {"_date": "2021-05-06"}}]}, 200, ["1", "2"])
    # A1: and by the global query (no field) of values indexed globally.
    for i, doc in {
        "1": {"g": {"_type": "date", "_index": "global", "_value": "2020-01-02"}, "h": {"_type": "time", "_index": "global", "_value": "10:30:00"}, "k": {"_type": "timedelta", "_index": "global", "_value": "+10:12:12"}},
        "2": {"g": {"_type": "date", "_index": "global", "_value": "2021-05-06"}, "h": {"_type": "time", "_index": "global", "_value": "11:45:00"}, "k": {"_type": "timedelta", "_index": "global", "_value": "+01:02:03"}},
        # Global time and timedelta share the term prefix, so equal seconds match each other (hunt.md, dsl-date-operators C1).
        "3": {"h": {"_type": "time", "_index": "global", "_value": "12:00:00"}},
        "4": {"k": {"_type": "timedelta", "_index": "global", "_value": "+12:00:00"}},
    }.items():
        put("/gl/%s?commit" % i, doc)
    check("global _datetime (control)", {"_datetime": "2020-01-02"}, 200, ["1"], index="gl")
    check("global _date", {"_date": "2020-01-02"}, 200, ["1"], index="gl")
    check("global _time", {"_time": "10:30:00"}, 200, ["1"], index="gl")
    check("global _timedelta", {"_timedelta": "+01:02:03"}, 200, ["2"], index="gl")
    check("global _time finds a timedelta of equal seconds", {"_time": "12:00:00"}, 200, ["3", "4"], index="gl")
    check("global _timedelta finds a time of equal seconds", {"_timedelta": "+12:00:00"}, 200, ["3", "4"], index="gl")

    # A2: a datetime of a new field, and of a date and a time.
    check("new field _datetime", {"nf": {"_datetime": "2020-01-02"}}, 200, [])
    check("_datetime of _date and _time (a date text is refused)", {"dt": {"_datetime": {"_date": "2020-01-02", "_time": "10:30:00"}}}, 400, want_text="'_date' must be a map value")
    check("_datetime of _date and _time (maps)",
          {"dt": {"_datetime": {"_date": {"_year": 2020, "_month": 1, "_day": 2}, "_time": "10:30:00"}}}, 200, ["1"])
    check("_float into a datetime field (a timestamp)", {"dt": {"_float": 1.5}}, 200, [])
    check("_date that is no date", {"d": {"_date": "nonsense"}}, 400)
finally:
    node.kill()
    node.wait()
    shutil.rmtree(work, ignore_errors=True)
print("failures: %d" % failures)
sys.exit(1 if failures else 0)
