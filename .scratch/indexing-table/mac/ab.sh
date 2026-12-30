#!/bin/sh
# ab.sh MODE CORPUS LIMIT ROUNDS PORT ABIN BBIN OUT: speed-floor's load (run.sh plain), MODE ab: ABIN (arm S) against
# BBIN (arm X); MODE aa: ABIN against itself; ROUNDS rounds each, the arms' order alternated per round; each
# with its medians and S/X ratios (sx_summary.py). $JOB_REF_SF and $JOB_REF_CH as run.sh reads them. Both arms run
# as the harness's S (RUN_AS_S): same flags, two binaries.
set -eu
export RUN_AS_S=1
HERE=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/indexing-table/.scratch/indexing-table/mac
MODE=$1 CORPUS=$2 LIMIT=$3 ROUNDS=$4 PORT=$5 OUT=$8
ABIN=$(cd "$(dirname "$6")" && pwd)/$(basename "$6")
BBIN=$(cd "$(dirname "$7")" && pwd)/$(basename "$7")
"$ABIN" --version | head -1; "$BBIN" --version | head -1
pairs=ab:$BBIN; [ "$MODE" = aa ] && pairs=aa:$ABIN
for pair in $pairs; do
  name=${pair%%:*} XBIN=${pair#*:}
  D=$OUT/$name/$CORPUS; rm -rf "$D"; mkdir -p "$D"
  k=1
  while [ $k -le "$ROUNDS" ]; do
    arms=S,X; [ $((k % 2)) -eq 0 ] && arms=X,S
    echo "== $name round $k $arms"
    sh "$HERE/run.sh" "$JOB_REF_SF" "$CORPUS" "$LIMIT" plain "$arms" "$ABIN" "$XBIN" "$D/r$k" "$PORT" >"$D/r$k.log" 2>&1 \
      || { cat "$D/r$k.log"; exit 1; }
    grep -E 'docs_per_sec' "$D/r$k.log" || true
    k=$((k + 1))
  done
  echo "== $name summary (S = A, X = ${name#a})"
  python3 -I "$HERE/sx_summary.py" "$D" "$CORPUS" "$ROUNDS"
done
