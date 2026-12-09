#!/bin/sh
# The engine alone on a speed-floor corpus (docs/perf/indexing-profile.md): prospect_engine, built from S's own
# deps, indexing the same C-wiki documents (id stored, text as whitespace tokens, upsert by id) two ways:
#   index  one apply per 1,000 documents and one commit at the end (the engine's bulk path), 3 runs, then 1 run on
#          4 inversion threads (PROSPECT_THREADS=4);
#   churn  the same applies with a commit after every 1,000 documents (S's cadence: one commit per bulk request),
#          2 runs.
# Each run under /usr/bin/time -l; one line per run: mode, wall, user, sys, peak RSS, docs/s, CPU-s per 1,000 docs.
#   engine_only.sh PROSPECT_ENGINE CORPUS.ndjson OUT
set -eu
bin=$1 corpus=$2 out=$3
rm -rf "$out" && mkdir -p "$out"
docs=$(wc -l < "$corpus" | tr -d ' ')
python3 - "$corpus" "$out/churn.ops" <<'EOF'
import json, sys
with open(sys.argv[1]) as src, open(sys.argv[2], "w") as out:
    for i, line in enumerate(src):
        d = json.loads(line)
        text = d["text"].replace("\t", " ").replace("\n", " ")
        out.write(f"P\t{d['id']}\t{text}\n")
        if (i + 1) % 1000 == 0:
            out.write("C\n")
EOF
row() {  # mode, time file
	awk -v mode="$1" -v docs="$docs" '
		/real/ { wall = $1; user = $3; sys = $5 }
		/maximum resident set size/ { rss = $1 }
		END { printf "%s wall %.3f user %.3f sys %.3f peak_rss_mb %.1f docs_per_sec %.0f cpu_s_per_1000_docs %.4f\n", mode, wall, user, sys, rss / 1048576, docs / wall, (user + sys) / docs * 1000 }' "$2"
}
cat "$corpus" > /dev/null
for k in 1 2 3; do
	rm -rf "$out/idx"
	/usr/bin/time -l "$bin" index "$out/idx" < "$corpus" > "$out/index-$k.log" 2> "$out/index-$k.time"
	row "index-t1-$k" "$out/index-$k.time"
done
rm -rf "$out/idx"
PROSPECT_THREADS=4 /usr/bin/time -l "$bin" index "$out/idx" < "$corpus" > "$out/index-t4.log" 2> "$out/index-t4.time"
row "index-t4" "$out/index-t4.time"
for k in 1 2; do
	rm -rf "$out/idx"
	/usr/bin/time -l "$bin" churn "$out/idx" < "$out/churn.ops" > "$out/churn-$k.log" 2> "$out/churn-$k.time"
	row "churn-c1000-$k" "$out/churn-$k.time"
	awk -F'\t' '$1 == "C" { n++; us += $2 } END { printf "  commits %d, %.3f s in commit, last segments %s\n", n, us / 1e6, $3 }' "$out/churn-$k.log"
done
du -sk "$out/idx" | awk '{ printf "index bytes after churn: %.1f MB\n", $1 / 1024 }'
rm -rf "$out/idx" "$out/churn.ops"
