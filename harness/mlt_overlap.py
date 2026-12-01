#!/usr/bin/env python3
"""Top-10 overlap of ?nearest and ?fuzzy between two Xapiand servers on the docs' sample corpus.

harness/mlt_overlap.py --ours BIN --theirs BIN --corpus accounts.ndjson --out DIR [--sources N] [--seed S]

Each server is started on a fresh data directory under DIR, loads the corpus (RESTORE /bank/, as the docs'
"Loading the Sample Dataset" does), answers the same queries, and is stopped. A query is
SEARCH /bank/?q=accountNumber:N&MODE[&MODE.field=personality]&limit=10, for the docs' own example sources and a
seeded sample of documents as `like` sources. overlap@10 = |A and B| / 10 over the hits' _id.
"""
import argparse
import json
import os
import random
import signal
import socket
import statistics
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request

DOCS_SOURCES = [121931]          # the docs' similar-documents examples (search-api.md)
VARIANTS = {                     # name -> extra parameters per mode
    "personality": "{m}.field=personality",
    "personality-n3": "{m}.field=personality&{m}.n_term=3",
    "all-fields": "",
    "personality-n1": "{m}.field=personality&{m}.n_term=1",
    "personality-rset1": "{m}.field=personality&{m}.n_rset=1",
    "personality-rset1-n3": "{m}.field=personality&{m}.n_rset=1&{m}.n_term=3",
}


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def call(port, method, path, body=None, headers=None, timeout=300):
    req = urllib.request.Request(f"http://127.0.0.1:{port}{path}", data=body, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.status, r.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()


def queries(sources, seed, count):
    """(label, variant, mode, source, query string): the docs' examples, then the sampled sources."""
    rng = random.Random(seed)
    sampled = rng.sample(sources, count)
    out = []
    for mode in ("nearest", "fuzzy"):
        for number in DOCS_SOURCES:
            for variant in ("personality", "personality-n3"):
                out.append(("docs", variant, mode, number, mode))
        for number in sampled:
            out.append(("sample", "personality", mode, number, mode))
        for variant in ("all-fields", "personality-n1", "personality-rset1", "personality-rset1-n3"):
            for number in sampled[: count // 3]:
                out.append(("sample", variant, mode, number, mode))
    result = []
    for label, variant, mode, number, _ in out:
        extra = VARIANTS[variant].format(m=mode)
        qs = f"/bank/?q=accountNumber:{number}&{mode}" + (f"&{extra}" if extra else "") + "&limit=10"
        result.append({"set": label, "variant": variant, "mode": mode, "source": number, "url": qs})
    return result


def run_server(binary, name, corpus, out_dir, qlist):
    data = os.path.join(out_dir, f"data-{name}")
    os.makedirs(data, exist_ok=True)
    port = free_port()
    log = open(os.path.join(out_dir, f"{name}.log"), "wb")
    proc = subprocess.Popen([binary, "--port", str(port), "--name", "mltov", "-D", data], stdout=log, stderr=log,
                            start_new_session=True)
    try:
        for _ in range(240):
            if proc.poll() is not None:
                raise SystemExit(f"{name}: the node exited early (see {name}.log)")
            try:
                if call(port, "GET", "/", timeout=2)[0] == 200:
                    break
            except Exception:
                pass
            time.sleep(0.5)
        else:
            raise SystemExit(f"{name}: the node did not start")
        version = subprocess.run([binary, "--version"], capture_output=True, text=True).stdout.strip().splitlines()[0]
        with open(corpus, "rb") as f:
            status, body = call(port, "RESTORE", "/bank/", f.read(), {"Content-Type": "application/x-ndjson"})
        if status != 200:
            raise SystemExit(f"{name}: RESTORE answered {status}: {body[:300]!r}")
        call(port, "POST", "/bank/:commit")
        status, body = call(port, "COUNT", "/bank/")
        total = json.loads(body).get("total")
        print(f"{name}: version {version}, {total} documents loaded", flush=True)
        if total != 1000:
            raise SystemExit(f"{name}: {total} documents, not 1000")
        answers = []
        for q in qlist:
            status, body = call(port, "SEARCH", q["url"])
            if status != 200:
                answers.append({"status": status, "ids": [], "total": None, "error": body[:200].decode("utf-8", "replace")})
                continue
            doc = json.loads(body)
            answers.append({"status": status, "ids": [h["_id"] for h in doc["hits"]], "total": doc.get("total")})
        return {"version": version, "answers": answers}
    finally:
        try:
            os.killpg(proc.pid, signal.SIGTERM)
            proc.wait(30)
        except Exception:
            os.killpg(proc.pid, signal.SIGKILL)
        log.close()


def summarize(label, values):
    if not values:
        return f"{label:28} (none)"
    return (f"{label:28} n={len(values):3}  mean {statistics.mean(values):.3f}  median {statistics.median(values):.3f}  "
            f"min {min(values):.1f}  at 1.0: {sum(v == 1.0 for v in values)}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ours", required=True)
    ap.add_argument("--theirs", required=True)
    ap.add_argument("--corpus", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--sources", type=int, default=60)
    ap.add_argument("--seed", type=int, default=20261130)
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    numbers = [json.loads(line)["accountNumber"] for line in open(args.corpus, encoding="utf-8")]
    qlist = queries(numbers, args.seed, args.sources)
    ours = run_server(args.ours, "ours", args.corpus, args.out, qlist)
    theirs = run_server(args.theirs, "theirs", args.corpus, args.out, qlist)
    rows = []
    for q, a, b in zip(qlist, ours["answers"], theirs["answers"]):
        both = len(set(a["ids"]) & set(b["ids"]))
        rows.append({**q, "overlap": both / 10, "ours": a, "theirs": b,
                     "top1_same": bool(a["ids"] and b["ids"] and a["ids"][0] == b["ids"][0])})
    with open(os.path.join(args.out, "overlap.json"), "w") as f:
        json.dump({"ours": ours["version"], "theirs": theirs["version"], "rows": rows}, f, indent=1)
    bad = [r for r in rows if r["ours"]["status"] != 200 or r["theirs"]["status"] != 200]
    for r in rows:
        print(f"{r['set']:6} {r['variant']:15} {r['mode']:8} {r['source']:7} overlap {r['overlap']:.1f}  "
              f"top1 {'=' if r['top1_same'] else '!'}  ours {r['ours']['status']} total {r['ours']['total']}  "
              f"theirs {r['theirs']['status']} total {r['theirs']['total']}")
    print()
    print(f"ours {ours['version']} vs theirs {theirs['version']}; {len(rows)} queries, {len(bad)} not 200 on a side")
    for mode in ("nearest", "fuzzy", None):
        for variant in (*VARIANTS, None):
            sel = [r["overlap"] for r in rows if (mode is None or r["mode"] == mode)
                   and (variant is None or r["variant"] == variant) and r not in bad]
            if sel:
                print(summarize(f"{mode or 'both modes'} / {variant or 'all variants'}", sel))
    print(f"top-1 hit identical: {sum(r['top1_same'] for r in rows)} of {len(rows)}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
