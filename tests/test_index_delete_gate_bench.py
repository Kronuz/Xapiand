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

"""The index gates' cost: concurrent writes across many indexes, base against head, with an A/A.

Each round boots one binary on a fresh data directory, warms every index with one write, then keeps CLIENTS client
processes writing small documents round-robin over INDEXES indexes for SECONDS, and counts the writes answered. Three
arms take turns, rotating their order each round: base, base again (the A/A), and head. The gate costs nothing
measurable when head-vs-base is within the A/A's difference.

Usage: test_index_delete_gate_bench.py BASE HEAD [ROUNDS=6] [INDEXES=256] [CLIENTS=8] [SECONDS=10]
"""
import http.client, json, multiprocessing, os, shutil, statistics, subprocess, sys, tempfile, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "cluster"))
from test_cluster_process import free_port  # below the ephemeral range: no connect takes it first

base, head = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
defaults = [6, 256, 8, 10]
given = [int(a) for a in sys.argv[3:7]]
rounds, indexes, clients, seconds = given + defaults[len(given):]


def client(port, k, stop, body):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=60)
    n = 0
    while time.monotonic() < stop:
        c.request("PUT", "/bench%d/%d" % ((k + n * clients) % indexes, n % 64 + 1), body, {"Content-Type": "application/json"})
        r = c.getresponse()
        r.read()
        if r.status < 300:
            n += 1
    return n


def run(binary):
    work = tempfile.mkdtemp(prefix="gate-bench-")
    port = free_port()
    node = subprocess.Popen([binary, "--port", str(port), "--name", "gatebench", "-D", os.path.join(work, "data")],
                            stdout=open(os.path.join(work, "node.log"), "w"), stderr=subprocess.STDOUT)
    try:
        for _ in range(240):
            try:
                c = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
                c.request("GET", "/")
                if c.getresponse().status == 200:
                    break
            except OSError:
                pass
            time.sleep(0.25)
        body = json.dumps({"user": "u", "message": "hello"})
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=60)
        for i in range(indexes):
            conn.request("PUT", "/bench%d/0" % i, body, {"Content-Type": "application/json"})
            conn.getresponse().read()
        stop = time.monotonic() + seconds
        with multiprocessing.Pool(clients) as pool:
            counts = pool.starmap(client, [(port, k, stop, body) for k in range(clients)])
        return sum(counts) / seconds
    finally:
        node.terminate()
        try:
            node.wait(30)
        except subprocess.TimeoutExpired:
            node.kill()
            node.wait()
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    arms = [("base", base), ("base'", base), ("head", head)]
    results = {name: [] for name, _ in arms}
    for r in range(rounds):
        for name, binary in arms[r % 3:] + arms[:r % 3]:
            rate = run(binary)
            results[name].append(rate)
            print("round %d %-5s %9.1f writes/s" % (r, name, rate), flush=True)
    m = {name: statistics.median(rates) for name, rates in results.items()}
    aa = (m["base'"] - m["base"]) / m["base"] * 100
    ab = (m["head"] - m["base"]) / m["base"] * 100
    print("medians: base %.1f, base' %.1f, head %.1f writes/s" % (m["base"], m["base'"], m["head"]))
    print("A/A (base' vs base): %+.1f%%; A/B (head vs base): %+.1f%%" % (aa, ab))
    print("verdict: %s" % ("head within the A/A noise" if abs(ab) <= abs(aa) or abs(ab) < 2.0 else "head outside the A/A noise"))
