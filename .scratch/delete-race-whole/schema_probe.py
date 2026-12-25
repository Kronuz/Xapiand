#!/usr/bin/env python3
"""Refusals after the resolve: a strict create whose schema is refused (untyped field). Prints PUT, settings and
DELETE statuses per case. Usage: schema_probe.py BINARY (run in a checkout: tests/cluster)."""
import http.client, json, os, shutil, subprocess, sys, tempfile, time
sys.path.insert(0, os.path.join(os.getcwd(), "tests", "cluster"))
from test_cluster_process import free_port

binary = os.path.abspath(sys.argv[1])
work = tempfile.mkdtemp(prefix="drw-schema-", dir=os.path.dirname(os.path.abspath(__file__)))
port = free_port()
node = subprocess.Popen([binary, "--port", str(port), "--name", "drwschema", "-D", os.path.join(work, "data")],
                        stdout=open(os.path.join(work, "node.log"), "w"), stderr=subprocess.STDOUT)

def call(method, path, body=None):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=60)
    conn.request(method, path, body=body, headers={"Content-Type": "application/json"})
    r = conn.getresponse(); data = r.read(); conn.close()
    return r.status, data

try:
    for _ in range(300):
        try:
            if call("GET", "/")[0] == 200:
                break
        except OSError:
            pass
        time.sleep(0.1)
    for _ in range(30):
        if call("PUT", "/warm/1", json.dumps({"a": 1}))[0] < 300:
            break
        time.sleep(1)
    cases = [
        ("strict settings full, untyped field", "sy1", {"_strict": True, "_settings": {"number_of_shards": 1, "number_of_replicas": 0}, "a": 1}),
        ("strict settings missing shards", "sy2", {"_strict": True, "_settings": {"number_of_replicas": 0}, "a": {"_type": "integer", "_value": 1}}),
    ]
    for label, idx, body in cases:
        put = call("PUT", "/%s/1" % idx, json.dumps(body))
        settings = call("GET", "/.xapiand/indexes/%s" % idx)
        dele = call("DELETE", "/%s/" % idx)[0]
        print("%-40s PUT %d %s | settings %d | DELETE %d" % (label, put[0], put[1][:90], settings[0], dele))
finally:
    node.kill(); node.wait()
    shutil.rmtree(work, ignore_errors=True)
