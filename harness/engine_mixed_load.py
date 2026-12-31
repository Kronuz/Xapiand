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

"""
engine_mixed_load.py -- concurrent index and search on one single-shard index, for T10 (run under a sanitizer build).

  engine_mixed_load.py BIN OUTDIR [--engine strata] [--secs 600] [--term-at SECS] [--writers 3] [--searchers 4] [--port 18990]

Starts one node, creates /mix/ with one shard, then for --secs seconds
  writers    PUT single documents, RESTORE batches of 50, replace a known id, DELETE a known id; every acknowledged write
             updates a model {id: accountNumber}; ids are disjoint per writer
  searchers  SEARCH /mix/ with the loadtest query mix plus a text query, a sorted query and an aggregation
Afterwards it commits, stops the node, and checks: no 5xx on a write or a search other than busy (a 503 "The index is busy":
its turn did not come by the request's deadline, which says nothing was applied), and the final DUMP equals the model.
The model takes what each answer says: a RESTORE's items one by one (its status is its worst item's), a busy answer
nothing, so a write answered busy that applied makes the dump differ.
The node's stderr/stdout are in OUTDIR/node.log; sanitizer reports go to OUTDIR/san.* (TSAN_OPTIONS/ASAN_OPTIONS log_path).
With --term-at, the node gets SIGTERM that many seconds in, under full load, and must exit 0 within --term-bound seconds;
the load stops, the node restarts on the same data, and the dump must hold every acknowledged write (a write cut off by the
signal is unacknowledged: its ids may be either way, and no other id may differ).
Every write's answer goes to OUTDIR/writes.ndjson; the result names each id where the model and the dump differ with the
last write that touched it, its answer and whether the dump holds what that write wrote (`differ`).
Exit 0 only when the checks pass and the sanitizer wrote no report.
"""
import argparse, collections, http.client, json, os, random, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from loadtest import QUERY_MIX  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument('bin'); ap.add_argument('out')
ap.add_argument('--engine', default='strata')
ap.add_argument('--secs', type=int, default=600)
ap.add_argument('--writers', type=int, default=3)
ap.add_argument('--searchers', type=int, default=4)
ap.add_argument('--port', type=int, default=18990)
ap.add_argument('--seed', type=int, default=1)
ap.add_argument('--term-at', type=float, default=0, help='send SIGTERM this many seconds in (0: no), then check recovery')
ap.add_argument('--term-bound', type=int, default=120, help='seconds the node has to exit after SIGTERM')
a = ap.parse_args()
a.bin = os.path.abspath(a.bin); a.out = os.path.abspath(a.out)
os.makedirs(a.out, exist_ok=True)
data = os.path.join(a.out, 'data')
subprocess.run(['rm', '-rf', data]); os.makedirs(data)
for f in os.listdir(a.out):
    if f.startswith('san.'): os.unlink(os.path.join(a.out, f))
rows = [json.loads(l) for l in open(os.path.join(HERE, '..', 'site/public/assets/accounts.ndjson')) if l.strip()]

env = dict(os.environ)
san = os.path.join(a.out, 'san')
env.setdefault('TSAN_OPTIONS', f'log_path={san} second_deadlock_stack=1 history_size=4')
env.setdefault('ASAN_OPTIONS', f'log_path={san} detect_leaks=0')
env.setdefault('UBSAN_OPTIONS', f'log_path={san} print_stacktrace=1')
log = open(os.path.join(a.out, 'node.log'), 'wb')


def start_node(): return subprocess.Popen([a.bin, '--port', str(a.port), '--name', 'mix', '-D', data], stdout=log, stderr=log, env=env)


node = start_node()


def conn(timeout=120): return http.client.HTTPConnection('localhost', a.port, timeout=timeout)


def call(c, method, path, body=None, ct='application/json'):
    c.request(method, path, body=body, headers={'Content-Type': ct})
    r = c.getresponse(); b = r.read()
    return r.status, b


for _ in range(480):
    try:
        c = conn(); call(c, 'GET', '/'); break
    except Exception: time.sleep(.5)
else:
    node.kill(); sys.exit('node did not come up')
st, b = call(conn(), 'PUT', '/mix/', json.dumps({'_settings': {'number_of_shards': 1}}))
assert st < 300, (st, b[:200])

model = {}; mlock = threading.Lock()
stats = collections.Counter(); slock = threading.Lock()
fails = []
stop = threading.Event()
terminating = threading.Event()  # set before SIGTERM: errors after it are the shutdown, not failures
uncertain = set()  # ids of writes that were in flight or failed once the node was told to stop
answers = []       # every write's answer: [secs, writer, what, first id, ids, status, message, item statuses]
touched = {}       # id: (index in answers, the value the write wrote, None for a delete)
alock = threading.Lock()


def is_busy(st, b):
    # The request deadline's answer when an index's turn did not come: retry-safe, nothing applied (request-deadline.md).
    return st == 503 and b'The index is busy' in b


def restored(ids, b):
    # The ids a RESTORE's items say were written (an item with a status failed, one without was written); None with no items.
    try:
        items = json.loads(b).get('items')
    except Exception:
        return None
    if not isinstance(items, list) or len(items) != len(ids):
        return None
    return {i for i, it in zip(ids, items) if isinstance(it, dict) and it.get('status', 200) < 300}


def lost(ids, *what):
    # A request that fails once the node is shutting down was never acknowledged: its ids may or may not have landed.
    if terminating.is_set():
        uncertain.update(ids)
    else:
        fails.append(what)


def count(k):
    with slock: stats[k] += 1


def answered(w, what, ids, values, st, b):
    msg, items = '', None
    try:
        r = json.loads(b)
        msg = r.get('message', '') if isinstance(r, dict) else ''
        if isinstance(r, dict) and isinstance(r.get('items'), list):
            items = collections.Counter(str(it.get('status', 'ok')) for it in r['items'] if isinstance(it, dict))
            if not msg:
                msg = next((it.get('message', '') for it in r['items'] if isinstance(it, dict) and 'message' in it), '')
    except Exception:
        msg = b[:120].decode('utf-8', 'replace') if isinstance(b, bytes) else str(b)[:120]
    with alock:
        n = len(answers)
        answers.append([round(time.time() - t0, 2), w, what, ids[0] if ids else None, len(ids), st, msg, dict(items) if items else None])
        for i, v in zip(ids, values): touched[i] = (n, v)


def doc(rng, i):
    d = dict(rng.choice(rows)); d['_id'] = i
    return d


def writer(w):
    rng = random.Random(a.seed * 100 + w); c = conn(); n = 0
    base = (w + 1) * 10_000_000
    while not stop.is_set():
        op = rng.random(); n += 1; ids = []
        try:
            if op < 0.45:
                i = base + n; d = doc(rng, i); ids = [i]
                st, b = call(c, 'PUT', f'/mix/{i}', json.dumps(d))
                what = 'put'; ok = st < 300; answered(w, what, ids, [d['accountNumber']], st, b)
                if ok:
                    with mlock: model[i] = d['accountNumber']
            elif op < 0.7:
                ids = [base + n * 100 + k for k in range(50)]; ds = [doc(rng, i) for i in ids]
                commit = rng.random() < .3
                st, b = call(c, 'RESTORE', '/mix/?commit' if commit else '/mix/', '\n'.join(json.dumps(d) for d in ds) + '\n', 'application/x-ndjson')
                what = 'restore?commit' if commit else 'restore'; ok = st < 300; answered(w, what, ids, [d['accountNumber'] for d in ds], st, b)
                written = restored(ids, b)
                if written is None: written = set(ids) if ok else set()
                with mlock: model.update({i: d['accountNumber'] for i, d in zip(ids, ds) if i in written})
                ids = [i for i in ids if i not in written]
            elif op < 0.85:
                with mlock: known = list(model)[-200:] if model else []
                known = [i for i in known if base < i < base + 10_000_000]
                if not known: continue
                i = rng.choice(known); d = doc(rng, i); ids = [i]
                st, b = call(c, 'PUT', f'/mix/{i}', json.dumps(d))
                what = 'replace'; ok = st < 300; answered(w, what, ids, [d['accountNumber']], st, b)
                if ok:
                    with mlock: model[i] = d['accountNumber']
            else:
                with mlock: known = [i for i in list(model)[-200:] if base < i < base + 10_000_000]
                if not known: continue
                i = rng.choice(known); ids = [i]
                st, b = call(c, 'DELETE', f'/mix/{i}')
                what = 'delete'; ok = st < 300; answered(w, what, ids, [None], st, b)
                if ok:
                    with mlock: model.pop(i, None)
            busy = not ok and is_busy(st, b)
            count(f'write.{what}.{"ok" if ok else "busy" if busy else st}')
            if not ok and not (busy and not terminating.is_set()): lost(ids, what, st, b[:200])
        except Exception as e:
            lost(ids, 'write-exception', repr(e))
            if terminating.is_set(): time.sleep(0.05)
            c = conn()


SEARCHES = [(n, json.dumps(q)) for n, q in QUERY_MIX] + [
    ('text', json.dumps({'_query': {'personality': 'elegant'}})),
    ('sorted', json.dumps({'_query': {'gender': 'male'}, '_sort': {'age': 'asc'}, '_limit': 20})),
    ('agg', json.dumps({'_query': {'gender': 'female'}, '_limit': 0, '_aggs': {'by_state': {'_values': {'_field': 'contact.state'}}}})),
]


def searcher(s):
    rng = random.Random(a.seed * 1000 + s); c = conn()
    while not stop.is_set():
        name, body = rng.choice(SEARCHES)
        try:
            st, b = call(c, 'SEARCH', '/mix/', body)
            busy = is_busy(st, b)
            count(f'search.{name}.{"busy" if busy else st if st >= 400 else "ok"}')
            if st >= 500 and not busy: lost((), 'search', name, st, b[:200])
        except Exception as e:
            lost((), 'search-exception', name, repr(e))
            if terminating.is_set(): time.sleep(0.05)
            c = conn()


threads = [threading.Thread(target=writer, args=(w,)) for w in range(a.writers)] + \
          [threading.Thread(target=searcher, args=(s,)) for s in range(a.searchers)]
t0 = time.time()
for t in threads: t.start()
term_rc = term_secs = None
while time.time() - t0 < a.secs and node.poll() is None:
    if a.term_at and term_rc is None and time.time() - t0 >= a.term_at:
        terminating.set(); ts = time.time(); node.terminate()
        try: term_rc = node.wait(timeout=a.term_bound)
        except subprocess.TimeoutExpired: node.kill(); term_rc = 'timeout'
        term_secs = round(time.time() - ts, 1)
        break
    time.sleep(0.2)
stop.set()
for t in threads: t.join(timeout=300)
died = node.poll() is not None and term_rc is None
if term_rc is not None:
    # The signal's run is over: restart on the same data and compare.
    node = start_node()
    for _ in range(480):
        try: call(conn(), 'GET', '/'); break
        except Exception: time.sleep(.5)
    else: node.kill(); sys.exit('node did not come back up')
    died = False
final_secs = None
if not died:
    # The check's own reads: a restarted node may take long to open the index, so they wait up to 10 minutes.
    tf = time.time()
    call(conn(600), 'POST', '/mix/:commit')
    st, b = call(conn(600), 'DUMP', '/mix/')
    final_secs = round(time.time() - tf, 1)
    final = {int(r['_id']): r['accountNumber'] for r in json.loads(b)} if st == 200 else None
    node.terminate()
    try: node.wait(timeout=120)
    except subprocess.TimeoutExpired: node.kill()
else:
    final = None
if term_rc is not None and final is not None:
    # Acknowledged writes only: ids cut off by the signal may be either way.
    model_equals = all(final.get(i) == model.get(i) for i in set(final) | set(model) if i not in uncertain)
    if term_rc != 0: fails.append(('exit after SIGTERM', term_rc))
else:
    model_equals = final == model if final is not None else None
reports = [f for f in os.listdir(a.out) if f.startswith('san.')]
with open(os.path.join(a.out, 'writes.ndjson'), 'w') as f:
    for r in answers: f.write(json.dumps(r) + '\n')
# Each id where the model and the dump differ (cut-off ids aside), by the last write that touched it: its answer, and
# whether the dump holds what it wrote (it applied).
differ = collections.Counter(); differ_first = []; differ_writes = collections.Counter()
if final is not None:
    for i in sorted(set(final) | set(model)):
        if i in uncertain or final.get(i) == model.get(i): continue
        n, v = touched.get(i, (None, None))
        ans = answers[n] if n is not None else None
        applied = final.get(i) == v
        if n is not None: differ_writes[n] += 1
        differ[json.dumps([ans[2], ans[5], ans[6], 'applied' if applied else 'not applied'] if ans else ['untouched'])] += 1
        if len(differ_first) < 10: differ_first.append({'id': i, 'model': model.get(i), 'dump': final.get(i), 'write': ans, 'applied': applied})
res = {'secs': round(time.time() - t0), 'engine': a.engine, 'writers': a.writers, 'searchers': a.searchers, 'node_died': died,
       'node_rc': node.returncode, 'stats': dict(sorted(stats.items())), 'model_docs': len(model),
       'final_docs': None if final is None else len(final), 'model_equals_dump': model_equals, 'term_at': a.term_at or None, 'term_rc': term_rc, 'term_exit_secs': term_secs, 'final_secs': final_secs, 'unacknowledged_ids': len(uncertain),
       'failures': len(fails), 'first_failures': [list(map(str, f)) for f in fails[:5]], 'sanitizer_reports': reports,
       'differ_ids': sum(differ.values()), 'differ': {k: v for k, v in differ.most_common()}, 'differ_first': differ_first,
       'differ_writes': [answers[n] + [k] for n, k in sorted(differ_writes.items())],
       'answers': dict(collections.Counter(json.dumps([r[2], r[5], r[6]]) for r in answers if r[5] >= 300).most_common())}
json.dump(res, open(os.path.join(a.out, 'result.json'), 'w'), indent=1)
print(json.dumps(res, indent=1))
sys.exit(0 if not died and not fails and res['model_equals_dump'] and not reports else 1)
