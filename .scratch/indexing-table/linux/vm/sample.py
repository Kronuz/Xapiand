"""sample.py CG OUT STOP: maxima of a cgroup's memory.current and memory.stat anon/file/kernel at 20 Hz until STOP exists,
and the memory.current series (seconds since the first non-empty sample, the server's join) in OUT's .series.tsv."""
import json, os, sys, time

cg, out, stop = sys.argv[1:4]
peak = {"current": 0, "anon": 0, "file": 0, "kernel": 0}
series = []
n = 0
t0 = None
while not os.path.exists(stop):
    try:
        cur = int(open(f"{cg}/memory.current").read())
        stat = dict(line.split() for line in open(f"{cg}/memory.stat"))
    except OSError:
        time.sleep(0.05)
        continue
    if cur and t0 is None:
        t0 = time.monotonic()
    if t0 is not None:
        series.append(f"{time.monotonic() - t0:.2f}\t{cur}")
    peak["current"] = max(peak["current"], cur)
    for k in ("anon", "file", "kernel"):
        peak[k] = max(peak[k], int(stat.get(k, 0)))
    n += 1
    time.sleep(0.05)
peak["samples"] = n
json.dump(peak, open(out, "w"))
open(out.removesuffix(".json") + ".series.tsv", "w").write("\n".join(series) + "\n")
