#!/bin/sh
# sx.sh CORPUS LIMIT ROUNDS PORT SBIN OUT: speed-floor's load (run.sh plain) with SBIN as S and speed-floor's X, ROUNDS
# rounds, S first in odd rounds and X first in even ones; then each arm's footprint peaks, docs/s and S/X of the medians.
# $JOB_REF_SF and $JOB_REF_CH as run.sh reads them.
set -eu
HERE=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/indexing-table/.scratch/indexing-table/mac
CORPUS=$1 LIMIT=$2 ROUNDS=$3 PORT=$4 OUT=$6
SBIN=$(cd "$(dirname "$5")" && pwd)/$(basename "$5")   # the harness starts servers in their own directory
XBIN=/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/speed-floor/build-X/bin/xapiand
rm -rf "$OUT/$CORPUS"; mkdir -p "$OUT/$CORPUS"
"$SBIN" --version | head -1
k=1
while [ $k -le "$ROUNDS" ]; do
  arms=S,X; [ $((k % 2)) -eq 0 ] && arms=X,S
  echo "== round $k $arms"
  sh "$HERE/run.sh" "$JOB_REF_SF" "$CORPUS" "$LIMIT" plain "$arms" "$SBIN" "$XBIN" "$OUT/$CORPUS/r$k" "$PORT" >"$OUT/$CORPUS/r$k.log" 2>&1 \
    || { cat "$OUT/$CORPUS/r$k.log"; exit 1; }
  grep -E '^== plain|Physical footprint \(peak\)|docs_per_sec' "$OUT/$CORPUS/r$k.log"
  k=$((k + 1))
done
python3 -I "$HERE/sx_summary.py" "$OUT/$CORPUS" "$CORPUS" "$ROUNDS"
