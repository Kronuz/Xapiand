#!/bin/sh
# footprint_ab.sh HARNESS DATA OUT CORPUS LIMIT ROUNDS A=BIN B=BIN ...
# Peak memory (D243) and docs/s of several S builds on one corpus: the speed floor's load per arm (closing_floor.py
# run --arms S --runs 0), arms rotated each round. Results in OUT/<name>/<corpus>/S/r<k>.json; prints a summary.
set -eu
harness=$1 data=$2 out=$3 corpus=$4 limit=$5 rounds=$6
shift 6
here=$(cd "$(dirname "$0")/.." && pwd)
arms="$*"
k=1
while [ "$k" -le "$rounds" ]; do
	order=$arms
	i=1
	while [ "$i" -lt "$k" ]; do # rotate left by k-1
		first=${order%% *}
		rest=${order#* }
		[ "$rest" = "$order" ] || order="$rest $first"
		i=$((i + 1))
	done
	for arm in $order; do
		name=${arm%%=*} bin=${arm#*=}
		python3 "$here/closing_floor.py" run --harness "$harness" --data "$data" --s "$bin" --x "$bin" \
			--out "$out/$name" --corpus "$corpus" --limit "$limit" --arms S --rounds "$k" --runs 0
	done
	k=$((k + 1))
done
python3 - "$out" "$corpus" $arms <<'EOF'
import json, statistics, sys
from pathlib import Path
out, corpus = Path(sys.argv[1]), sys.argv[2]
for arm in sys.argv[3:]:
    name = arm.split("=", 1)[0]
    rows = [json.loads(f.read_text())["index_phase"] for f in sorted((out / name / corpus / "S").glob("r*.json"))]
    mem = [r["peak_memory_bytes"] / 2**20 for r in rows]
    rss = [r["peak_rss_bytes"] / 2**20 for r in rows]
    dps = [r["docs_per_sec"] for r in rows]
    disk = [r["disk_bytes"] / 1e6 for r in rows]
    print(f"{name}: peak memory MiB {', '.join(f'{m:.1f}' for m in mem)} (median {statistics.median(mem):.1f}); "
          f"RSS median {statistics.median(rss):.1f}; docs/s median {statistics.median(dps):.0f}; "
          f"disk MB median {statistics.median(disk):.1f}")
EOF
