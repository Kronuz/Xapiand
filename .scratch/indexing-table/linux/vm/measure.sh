#!/bin/sh
# measure.sh CORPUS LIMIT ROUND: speed-floor's load (closing_floor.py run, --runs 0) of arms S, B (merge-base), X and
# A (S's binary again: the A/A), S B X A in odd rounds and A X B S in even ones; S, B and A run as the harness's S.
# Each server in its own cgroup v2 directory: memory.peak and cpu.stat read after it stops; memory.current
# sampled at 20 Hz for the peak per phase (row.py). Rows in ~/it/out/CORPUS/rows.tsv.
set -eu
umask 022   # the server refuses a group-writable journal directory; Ubuntu users default to 002
M=$HOME/itab CORPUS=$1 LIMIT=$2 k=$3 PORT=18996
DATA=$M/data
if [ "$LIMIT" = 1000 ]; then   # dry run: the first 1,000 documents
  DATA=$M/dry; mkdir -p $DATA/corpora/sample-1000; cp -r $M/data/queries $DATA/ 2>/dev/null || true
  n=200000; [ "$CORPUS" = wiki ] && n=50000
  head -1000 $M/data/corpora/sample-$n/$CORPUS.ndjson > $DATA/corpora/sample-1000/$CORPUS.ndjson
fi
OUT=$M/out/$CORPUS; rm -rf "$OUT"; mkdir -p "$OUT"
R=/sys/fs/cgroup/itab
sudo mkdir -p $R; echo +memory | sudo tee $R/cgroup.subtree_control >/dev/null
for a in S B; do printf '#!/bin/sh\nexec %s %s "$@"\n' "$M/cgwrap.sh" "$M/build-$a/bin/xapiand" > "$M/$a.sh"; done
cp "$M/S.sh" "$M/A.sh"
printf '#!/bin/sh\nexec %s %s "$@"\n' "$M/cgwrap.sh" "$HOME/mf/build-X/bin/xapiand" > "$M/X.sh"
chmod +x "$M/S.sh" "$M/B.sh" "$M/A.sh" "$M/X.sh" "$M/cgwrap.sh"
{ uname -r; nproc; grep MemTotal /proc/meminfo; cat "$M/stamp-S" "$M/stamp-B"; for a in S B; do "$M/build-$a/bin/xapiand" --version | head -1; done; "$HOME/mf/build-X/bin/xapiand" --version | head -1; } > "$OUT/env.txt"
cat "$OUT/env.txt"
printf 'corpus\tarm\tround\tdocs\tdocs_per_sec\tcpu_s_per_1000\tcg_cpu_us_per_doc\tpeak\tanon_max\tfile_max\tdisk_bytes\tbytes_per_doc\tseconds\tstart_peak\tload_peak\tafter_peak\tsend_s\tsettle_s\n' > "$OUT/rows.tsv"
order="S B X A"; [ $((k % 2)) -eq 0 ] && order="A X B S"
for arm in $order; do
  cg=$R/$CORPUS-$arm-r$k
  [ -d "$cg" ] && sudo rmdir "$cg"
  sudo mkdir "$cg"
  sync; echo 3 | sudo tee /proc/sys/vm/drop_caches >/dev/null
  rm -f "$OUT/stop"
  python3 "$M/sample.py" "$cg" "$OUT/$arm.sample.json" "$OUT/stop" & sp=$!
  if [ $arm = X ]; then s=$M/S.sh as=X; else s=$M/$arm.sh as=S; fi
  MF_CG=$cg python3 "$M/sf/harness/closing_floor.py" run --harness "$M/ch/harness" --data "$DATA" \
    --s "$s" --x "$M/X.sh" --out "$OUT/run-$arm" --corpus "$CORPUS" --limit "$LIMIT" --arms "$as" \
    --rounds "$k" --runs 0 --port "$PORT" > "$OUT/$arm.log" 2>&1 || { cat "$OUT/$arm.log"; touch "$OUT/stop"; exit 1; }
  touch "$OUT/stop"; wait $sp
  cp "$cg/memory.stat" "$OUT/$arm.memory.stat"; cp "$cg/cpu.stat" "$OUT/$arm.cpu.stat"
  python3 "$M/row.py" "$OUT" "$CORPUS" "$arm" "$as" "$k" "$cg" | tee -a "$OUT/rows.tsv"
  sudo rmdir "$cg" 2>/dev/null || true
  rm -rf "$OUT/run-$arm/work"
done
