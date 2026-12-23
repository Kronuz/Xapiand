#!/bin/sh
# run.sh SF CORPUS LIMIT MODES ARMS SBIN XBIN OUT PORT
# SF: a checkout of quest/xapiand/speed-floor (harness/closing_floor.py), $JOB_REF_SF when set; $JOB_REF_CH: the
# closing harness. Per mode (plain, msl) and arm, one closing_floor.py round of the load (no latency pass) with the
# arm under capture.py; then, per msl memgraph, malloc_history's view of the allocations live at the high-water mark.
# RUN_AS_S=1: every arm runs as the harness's S (X adds --solo, which strata rejects), its own --out, moved to X's place.
set -eu
SF=${JOB_REF_SF:-$1} CORPUS=$2 LIMIT=$3 MODES=$4 ARMS=$5 SBIN=$6 XBIN=$7 OUT=$8 PORT=$9
HERE=$(cd "$(dirname "$0")" && pwd)
DATA=${ABX_DATA:-/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/speed-floor/data}   # ABX_DATA: a dry run's tiny sample
for mode in $(echo "$MODES" | tr , ' '); do
  dir=$OUT/$CORPUS/$mode
  rm -rf "$dir"; mkdir -p "$dir/cap"
  for arm in $(echo "$ARMS" | tr , ' '); do
    for a in S X; do
      bin=$SBIN; [ $a = X ] && bin=$XBIN
      printf '#!/bin/sh\nexec python3 %s %s %s %s %s "$@"\n' "$HERE/capture.py" "$dir/cap" "$a" "$mode" "$bin" > "$dir/$a.sh"
      chmod +x "$dir/$a.sh"
    done
    s=$dir/S.sh as=$arm out=$dir/run
    [ -n "${RUN_AS_S:-}" ] && s=$dir/$arm.sh as=S out=$dir/run-$arm
    python3 "$SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$DATA" \
      --s "$s" --x "$dir/X.sh" --out "$out" --corpus "$CORPUS" --limit "$LIMIT" \
      --arms "$as" --rounds 1 --runs 0 --port "$PORT"
    [ "$out" = "$dir/run" ] || { mkdir -p "$dir/run/$CORPUS"; mv "$out/$CORPUS/S" "$dir/run/$CORPUS/$arm"; rm -rf "$out"; }
    n=0; while [ ! -e "$dir/cap/$arm.done" ] && [ $n -lt 1200 ]; do sleep 1; n=$((n + 1)); done
    [ -e "$dir/cap/$arm.done" ] || { echo "capture of $arm did not finish"; exit 1; }
    echo "== $mode $arm"; cat "$dir/cap/$arm.summary.txt"; grep -E 'Physical footprint' "$dir/cap/$arm.vmmap.txt"
    grep -E '"(docs|seconds|docs_per_sec|peak_memory_bytes)"' "$dir/run/$CORPUS/$arm/r1.json" || true
  done
  for f in "$dir"/cap/*.snap*.bysize.txt; do
    [ -e "$f" ] || continue
    echo "== $f"; head -12 "$f"
  done
  for g in "$dir"/cap/*.memgraph; do
    [ -e "$g" ] || continue
    malloc_history "$g" -highWaterMark -allBySize > "${g%.memgraph}.hwm-bysize.txt" 2>&1 || true
    malloc_history "$g" -highWaterMark -callTree -invert > "${g%.memgraph}.hwm-calltree.txt" 2>&1 || true
    echo "== $g"; ls -la "$g"; head -60 "${g%.memgraph}.hwm-bysize.txt"
    grep -q 'bytes' "${g%.memgraph}.hwm-bysize.txt" || { echo "no high-water-mark table for $g"; exit 1; }
  done
done
