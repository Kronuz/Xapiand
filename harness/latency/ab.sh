#!/bin/sh
# One A/B round of speed-floor's driver with latclient timing T4 (floor_c.py): each NAME's S binary against X, NAMEs
# rotated by K so each leads in turn. Usage: ab.sh DATA X_BIN OUT K CORPUS RUNS QUERIES NAME=S_BIN...
# DATA is the driver's prepared data (corpora/, queries/); $JOB_REF_SF and $JOB_REF_CH the driver's and harness's checkouts.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
D=$1; XB=$2; OUT=$3; K=$4; corpus=$5; RUNS=$6; QS=$7; shift 7
case $corpus in wiki) limit=50000 port=18996 ;; logs) limit=200000 port=18994 ;; esac
client=$(sh "$here/build.sh")
n=$#; i=0; set -- "$@" "$@"
while [ $i -lt $((K % n)) ]; do shift; i=$((i + 1)); done
j=0
while [ $j -lt $n ]; do
	name=${1%%=*}; bin=${1#*=}; shift; j=$((j + 1))
	file "$bin"
	python3 "$here/floor_c.py" "$JOB_REF_SF" "$client" run --harness "$JOB_REF_CH/harness" --data "$D" \
		--s "$bin" --x "$XB" --out "$OUT/$name" --corpus $corpus --limit $limit --rounds "$K" --runs "$RUNS" \
		--queries "$QS" --port $port
	rm -rf "$OUT/$name/work"
done
