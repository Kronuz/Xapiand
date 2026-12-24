"""row.py OUT CORPUS ARM AS K CG: one rows.tsv line: the harness's index phase (docs/s, CPU, disk) with the cgroup's
memory.peak, cpu.stat usage per document, the sampler's anon and file maxima and memory.current's peak per phase
(start; load: create and send; after: commit, settle and stop), its clock from the server's join to the cgroup."""
import json, sys

out, corpus, arm, as_, k, cg = sys.argv[1:7]
peak = int(open(f"{cg}/memory.peak").read())
cpu = dict(line.split() for line in open(f"{cg}/cpu.stat"))
s = json.load(open(f"{out}/{arm}.sample.json"))
run = json.load(open(f"{out}/run-{arm}/{corpus}/{as_}/r{k}.json"))
ip = run["index_phase"]
start = run["phase_seconds"]["start"]
load_end = start + ip["phase_seconds"]["create"] + ip["phase_seconds"]["send"]
ph = {"start": 0, "load": 0, "after": 0}
for line in open(f"{out}/{arm}.sample.series.tsv"):
    if line.strip():
        t, cur = line.split()
        p = "start" if float(t) < start else "load" if float(t) < load_end else "after"
        ph[p] = max(ph[p], int(cur))
assert ip["ok"] and ip["searchable_count"] == ip["docs"], ip
cols = (corpus, arm, k, ip["docs"], ip["docs_per_sec"], ip["cpu_seconds_per_1000_docs"],
        round(int(cpu["usage_usec"]) / ip["docs"], 2), peak, s["anon"], s["file"], ip["disk_bytes"], ip["bytes_per_doc"],
        ip["seconds"], ph["start"], ph["load"], ph["after"], ip["phase_seconds"]["send"], ip["phase_seconds"]["settle_disk"])
print("\t".join(str(c) for c in cols))
