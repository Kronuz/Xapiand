#!/bin/sh
# Runs a cluster_process case N times, P at once, at -vvv, each in its own directory under KEEP; a passing run's
# node directories are removed, a failing run's kept. A run fails on any non-zero exit (a FAIL line, a traceback, a
# node's abort); each failure is named with its exit and the node logs' aborts. usage (in the checkout):
# harness/cluster/process_loop.sh KEEP N P [CASE]
keep=$1; n=$2; p=$3; c=${4:-routing}; src=$(pwd); bld=$src/build-ninja; mkdir -p $keep; r=0
run() {
  d=$keep/run$1; mkdir -p $d
  (cd $d && CLUSTER_PROCESS_KEEP=1 CLUSTER_PROCESS_ARGS=-vvv timeout 300 python3 $src/tests/cluster/test_cluster_process.py $bld/bin/xapiand $c > out 2>&1)
  e=$?; echo "$e" > $d/exit; echo "run$1 exit $e"
  if [ $e -eq 0 ]; then
    rm -rf $d/cluster_process.*
  else
    grep -h "FAIL" $d/out; tail -1 $d/out
    for f in $d/cluster_process.*/node*.log; do
      [ -f "$f" ] && grep -q 'Assertion failed\|Signal received: abrt\|PROBE-LOAD' "$f" && echo "  abort in $(basename $f): $(grep -m1 'Assertion failed' "$f" | cut -c1-160)"
    done
  fi
  return $e
}
i=0; while [ $i -lt $n ]; do
  j=0; pids=""; while [ $j -lt $p ] && [ $((i+j)) -lt $n ]; do run $((i+j)) & pids="$pids $!"; j=$((j+1)); done
  for x in $pids; do wait $x || r=1; done; i=$((i+p))
done
pkill -f "$bld/bin/xapiand " || true
failed=0; names=""
for d in $keep/run*; do e=$(cat $d/exit 2>/dev/null || echo missing); [ "$e" = 0 ] || { failed=$((failed+1)); names="$names $(basename $d):$e"; }; done
echo "loop $c: $failed of $n runs failed (exit codes:${names:- none})"; exit $r
