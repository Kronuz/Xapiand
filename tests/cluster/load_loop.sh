#!/bin/sh
# Runs the cluster suite's timing-sensitive cases ROUNDS times each beside HOGS busy loops, and
# prints each case's pass count: the waits must hold under CPU contention (tests/cluster/hosts.h, bounds).
#   load_loop.sh BIN_DIR [ROUNDS=10] [HOGS=4]
set -u
bin=${1:?bin directory}
rounds=${2:-10}
hogs=${3:-4}
cases="node:form node:refused node:retired node:down node:leader_none node:leaders_crossed node:restart_window
server:reachable server:standing"

pids=""
i=0
while [ "$i" -lt "$hogs" ]; do
	sh -c 'while :; do :; done' &
	pids="$pids $!"
	i=$((i + 1))
done
trap 'kill $pids 2>/dev/null' EXIT INT TERM

total=0
failed=0
for c in $cases; do
	binary=$bin/xapiand_cluster_test_${c%%:*}
	name=${c#*:}
	pass=0
	r=0
	while [ "$r" -lt "$rounds" ]; do
		out=$("$binary" "$name" 2>&1)
		status=$?
		if [ "$status" -eq 0 ] || [ "$status" -eq 77 ]; then
			pass=$((pass + 1))
		else
			printf '%s\n' "$out" | grep -E 'FAIL|failed|CHECK' | head -3 | sed "s|^|  ${c}: |"
		fi
		r=$((r + 1))
	done
	printf '%-24s %d/%d\n' "$c" "$pass" "$rounds"
	total=$((total + rounds))
	failed=$((failed + rounds - pass))
done
printf 'passed %d of %d under %d hogs\n' $((total - failed)) "$total" "$hogs"
[ "$failed" -eq 0 ]
