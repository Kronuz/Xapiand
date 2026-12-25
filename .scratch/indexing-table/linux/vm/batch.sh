#!/bin/sh
# batch.sh CORPUS LIMIT ARM:BATCH...: measure.sh's load and cgroup rows for one arm (S, B) per spec, with the
# RESTORE batch size BATCH (--batch-docs); rows labelled ARM-BATCH-N in ~/itab/out/batch-CORPUS/rows.tsv.
set -eu
umask 022
M=$HOME/itab CORPUS=$1 LIMIT=$2 PORT=18996; shift 2
DATA=$M/data
if [ "$LIMIT" = 1000 ]; then
  DATA=$M/dry; mkdir -p $DATA/corpora/sample-1000; cp -r $M/data/queries $DATA/ 2>/dev/null || true
  n=200000; [ "$CORPUS" = wiki ] && n=50000
  head -1000 $M/data/corpora/sample-$n/$CORPUS.ndjson > $DATA/corpora/sample-1000/$CORPUS.ndjson
fi
OUT=$M/out/batch-$CORPUS; rm -rf "$OUT"; mkdir -p "$OUT"
R=/sys/fs/cgroup/itab
sudo mkdir -p $R; echo +memory | sudo tee $R/cgroup.subtree_control >/dev/null
for a in S B; do printf '#!/bin/sh\nexec %s %s "$@"\n' "$M/cgwrap.sh" "$M/build-$a/bin/xapiand" > "$M/$a.sh"; done
printf '#!/bin/sh\nexec %s %s "$@"\n' "$M/cgwrap.sh" "$HOME/mf/build-X/bin/xapiand" > "$M/X.sh"
chmod +x "$M/S.sh" "$M/B.sh" "$M/X.sh" "$M/cgwrap.sh"
printf 'corpus\tarm\tround\tdocs\tdocs_per_sec\tcpu_s_per_1000\tcg_cpu_us_per_doc\tpeak\tanon_max\tfile_max\tdisk_bytes\tbytes_per_doc\tseconds\tstart_peak\tload_peak\tafter_peak\tsend_s\tsettle_s\n' > "$OUT/rows.tsv"
i=0
for spec in "$@"; do
  i=$((i + 1)); arm=${spec%%:*} bd=${spec#*:} lab=$arm-$bd-$i
  cg=$R/batch-$CORPUS-$lab
  [ -d "$cg" ] && sudo rmdir "$cg"
  sudo mkdir "$cg"
  sync; echo 3 | sudo tee /proc/sys/vm/drop_caches >/dev/null
  rm -f "$OUT/stop"
  python3 "$M/sample.py" "$cg" "$OUT/$lab.sample.json" "$OUT/stop" & sp=$!
  MF_CG=$cg python3 "$M/sf/harness/closing_floor.py" run --harness "$M/ch/harness" --data "$DATA" \
    --s "$M/$arm.sh" --x "$M/X.sh" --out "$OUT/run-$lab" --corpus "$CORPUS" --limit "$LIMIT" --arms S \
    --rounds 1 --runs 0 --batch-docs "$bd" --port "$PORT" > "$OUT/$lab.log" 2>&1 || { cat "$OUT/$lab.log"; touch "$OUT/stop"; exit 1; }
  touch "$OUT/stop"; wait $sp
  cp "$cg/memory.stat" "$OUT/$lab.memory.stat"; cp "$cg/cpu.stat" "$OUT/$lab.cpu.stat"
  python3 "$M/row.py" "$OUT" "$CORPUS" "$lab" S 1 "$cg" | tee -a "$OUT/rows.tsv"
  sudo rmdir "$cg" 2>/dev/null || true
  rm -rf "$OUT/run-$lab/work"
done
