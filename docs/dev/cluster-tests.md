# Cluster process tests: deadlines

The cluster process tests (`tests/cluster/test_cluster_process.py`, and the suites that import it:
`test_cert_renewal.py`, `test_root_close.py`) start real `xapiand` processes and wait on what they
log or answer. They run beside the rest of the suite, often on a host loaded past its CPU count, so
every wait follows one rule:

A deadline is the configured timeout of the mechanism it waits for, plus the scheduling slack the
run measures, named in the code. Never a constant raised until it passes; never an assertion
dropped.

## Mechanisms and their deadlines

| Wait | Mechanism and its configuration | In the harness |
|---|---|---|
| A killed node logged down | `down_after` (3) keepalive intervals of 500 ms (`src/cluster/membership_liveness.h`), judged at the leader's next 250 ms sweep (`src/cluster/membership_node.h`) | `DOWN_WITHIN` plus `DOWN_LATE_WAKES` (2) times `SLACK.worst` over the wait |
| A node's exit on SIGTERM | The stop's one bound from the signal (D16, `default_shutdown_write_bound` in `src/manager.cc`): the longer of `DB_TIMEOUT` (30 s) and `SHUTDOWN_GRACE` (5 s), plus `SHUTDOWN_RESERVE` (5 s). Stop 2's drain waits to it for an index registry task that does not end, then exits abandoning it | `Process.stop` waits `STOP_WITHIN` (35 s), then the slack measured over that wait, before it samples the threads and kills |
| Who logs a down | Only the root leader's liveness table reports transitions; an election under load moves the leader off the founder | every running node's log is read, never one node's |

## Measured slack

`SLACK` is a daemon thread started at import: it sleeps 50 ms ticks and records how late each wake
is. The nodes run on the same host at the same niceness, so their timers wake about as late.
`SLACK.worst(since, until)` is the worst lateness over a span; a check adds it per late wake its
mechanism has (a down has two: the wake that hears the last keepalive, from which silence counts,
and the sweep that judges it). Each failure message prints the slack it allowed.

## Platform probes

`sockets(pid)` reads `/proc` on Linux, `sockstat` on FreeBSD (base system; the FreeBSD CI row has no
`lsof`, and `su -m nobody` finds none on its PATH), and `lsof` on macOS.

## Soak under load

A load-dependent failure is reproduced beside the suite, never alone. The quest jobs ran this
script from the build's parent directory: `soak.sh TEST [RUNS] [AT_ONCE]` runs `ctest -R ^TEST$`
RUNS times, AT_ONCE at a time, while `ctest -j4` of the rest of the suite runs in a loop beside it,
and prints each failing run's output.

```sh
#!/bin/sh
# soak.sh TEST [RUNS] [AT_ONCE]: runs the ctest TEST RUNS times (default 20), AT_ONCE at a time (default 2),
# while the full suite runs beside it at -j4 in a loop (TEST excluded). Prints each failing run's output;
# exits 1 when any run of TEST fails. The beside suite's own results stay in suite.log, never judged here.
set -u
t=$1
n=${2:-20}
p=${3:-2}
rm -f run*.sum run*.log suite.log
set -m
( while :; do ctest --test-dir build -j4 -E "^$t\$" >suite.log 2>&1; done ) &
beside=$!
set +m
one() {
	began=$(date +%s)
	if ctest --test-dir build -R "^$t\$" --no-tests=error --output-on-failure --timeout 900 >"run$1.log" 2>&1; then
		echo "$t run $1: ok, $(($(date +%s) - began)) s, load $(sysctl -n vm.loadavg)" >"run$1.sum"
	else
		echo "$t run $1: FAILED, $(($(date +%s) - began)) s, load $(sysctl -n vm.loadavg)" >"run$1.sum"
	fi
}
i=1
while [ "$i" -le "$n" ]; do
	k=0
	while [ "$k" -lt "$p" ] && [ "$((i + k))" -le "$n" ]; do
		one "$((i + k))" &
		k=$((k + 1))
	done
	wait_for=$((i + k))
	while [ "$i" -lt "$wait_for" ]; do
		while [ ! -f "run$i.sum" ]; do sleep 1; done
		cat "run$i.sum"
		grep -q FAILED "run$i.sum" && cat "run$i.log"
		i=$((i + 1))
	done
done
kill -TERM -- "-$beside" 2>/dev/null
sleep 5
kill -KILL -- "-$beside" 2>/dev/null
bad=$(cat run*.sum | grep -c FAILED)
echo "$t: $((n - bad)) of $n passed, $p at a time, beside the suite at -j4"
[ "$bad" -eq 0 ]
```
