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
| A killed node logged down | `down_after` (3) keepalive intervals of 500 ms (`src/cluster/membership_liveness.h`), judged at the leader's next 250 ms sweep (`src/cluster/membership_node.h`); the sweep logs `node N suspect -> down`, or `node N up -> down` when one late sweep finds the silence past both thresholds (`LivenessTable::sweep`) | `DOWN_WITHIN` plus `DOWN_LATE_WAKES` (2) times `SLACK.worst` over the wait, and the leader's injected stall (`SLACK.stalled`, a stall probe's); across a root leader change, from the new leader taking office (`down_bound`, below). Every down wait reads both wordings (`down_line`) |
| A killed node logged down across a root leader change | The root's CheckQuorum steps a leader down once fewer than a quorum of its voters answered within `election_max` (500 ms: the root's `cs::Timing{50, 150, 250, 500}`, `src/cluster/membership_root.cc`); a follower's election timer fires within `election_max` of the leader's last heartbeat, a pre-vote and a vote round take an `rpc_timeout` (150 ms) each, and the new leader starts its liveness table at its next membership tick (500 ms) | `ELECTION_WITHIN` (1.3 s) from the old leader's step-down line (else `CHECK_QUORUM`, 500 ms, past the kill), then `DOWN_WITHIN`, and two more late wakes (`ELECTION_LATE_WAKES`) |
| A node's exit on SIGTERM | The stop's one bound from the signal (D16, `default_shutdown_write_bound` in `src/manager.cc`): the longer of `DB_TIMEOUT` (30 s) and `SHUTDOWN_GRACE` (5 s), plus `SHUTDOWN_RESERVE` (5 s). Stop 2's drain waits to it for an index registry task that does not end, then exits abandoning it | `Process.stop` waits `STOP_WITHIN` (35 s) and `EXIT_TAIL` (2 s: past the bound the exit's `Logging::finish(10)` waits 2 x 10 x 100 ms for the LOG thread), then the slack measured over that wait, before it samples the threads and kills |
| Who logs a down | Only the root leader's liveness table reports transitions; an election under load moves the leader off the founder | every running node's log is read, never one node's; `removed`'s 15 s wait is a cap past the leader-change bound (3.55 s and slack), since its claim is who logs the down and `three` checks its time |
| A stop that meets its deadline | A drain or the root close that did not end, the index chores still running, the control loop's tasks left running, an abandoned exit (`src/manager.cc`): a stop can exit 0 past its bound after one | `run_case` fails on any such line in a node log from its first SIGTERM on (`deadline_lines`), the stops in `finally` blocks included |

## Measured slack

`SLACK` is a daemon thread started at import: it sleeps 50 ms ticks and records how late each wake
is. The nodes run on the same host at the same niceness, so their timers wake about as late.
`SLACK.worst(since, until)` is the worst lateness over a span; a check adds it per late wake its
mechanism has (a down has two: the wake that hears the last keepalive, from which silence counts,
and the sweep that judges it). Each failure message prints the slack it allowed.

A stall probe's SIGSTOP makes one node's timers late without this thread seeing it, so the probe
records it (`SLACK.stall`), and `SLACK.stalled(node, since, until)` is that node's stall inside a
span. The down check adds it once when the stalled leader logs the down itself: its first sweep
after it resumes runs that late. Outside a stall probe it is 0.

## A down across a root leader change

Only a leading node's table logs a down, and a new leader's table counts silence from its own start,
so a leader change after the kill moves the down by the election. The check (`check_down`) takes
the earliest down line over the running nodes' logs from just before the kill. It counts from the
kill with `DOWN_WITHIN` when the node `root_leader()` named logged it and that node logged no
step-down before it. Otherwise it is a leader change: a leader's own standing is up while it leads,
and its first judge after it stops leading logs `this node (N) up -> suspect` against an answer time
from before it led (`Membership::judge`; with `suspect -> down` in the same pass). From that line
(or `CHECK_QUORUM` past the kill when it logged none) the new leader takes office within
`ELECTION_WITHIN` and logs the down `DOWN_WITHIN` later. No other node's standing counts: a
follower cut off from its leader is no leader change.

Job 261223-193516-6c260d run 4 is that case: node 2 led from 230006.4, logged its step-down at
230012.405828, 454 ms after node 3's kill, and node 1, elected, logged the down at 2,620 ms (bound
3,504 ms). The root had five members and was growing from three voters to five (D5, `root_voters`),
installing node 4 at the kill (node 2's `root install under way to node 4` 47 ms before it). With
one voter dead the others are exactly a quorum, so one answer later than the 500 ms CheckQuorum
window steps the leader down. The logs at the default level name neither the voter set nor the
late voter; that the step-down was CheckQuorum's is inferred from its timing, not logged.

## Stall probes

`tests/cluster/harness_stall.py TEST_FILE BINARY CASE EVENT TARGET SECONDS` runs one case of any
commit's `test_cluster_process.py` with one stall: at EVENT (`kill:NAME[#N]` just after the Nth
SIGKILL of a node, `*` for any; `term:NAME[#N]` just before the Nth SIGTERM) it SIGSTOPs TARGET (a
node name, or `leader`, the last `root_leader()` answer) for SECONDS, then SIGCONTs it. Each derived
deadline has one, run at the merge-base (it must fail on its named FAIL line: `harness_expect.py
RUNS LINE -- CMD` exits 1 only then, and renames every other FAIL line) and at the head (it must
pass):

| Deadline | Probe | Base | Head |
|---|---|---|---|
| A down (`three`) | `three kill:* leader 2.5`: the root leader stalls 2.5 s from the kill. When it resumes, either CheckQuorum steps it down first and an election follows, or its first sweep logs every member `up -> down` first (job 261224-025622-e922cd run 3: node 2's down at 2,511 ms, its step-down at 2,762 ms) | 1,750 ms | its step-down line + 1.3 s + 1,750 ms + slack; or 1,750 ms + the 2.5 s stall + slack |
| Who logs a down (`removed`) | `removed kill:node5 node1 17`: node1 stalls past the 15 s wait | node1's log only | any running node's |
| A stop (`removed`) | `removed term:node4 node4 31`: node4 stalls 31 s, then takes its SIGTERM (the root keeps its quorum, so the stop is short) | 30 s | 35 s + 2 s + slack |

## Harness self-tests

`tests/cluster/harness_selftest.py TEST_FILE` runs the checks on fixed inputs, no node binary: the
down check admits 6c260d run 4's down across its leader change and e922cd run 3's `up -> down` by
the leader stalled 2.5 s, and rejects downs no leader change or stall explains (a 4 s or 9 s down
by the leader with a follower cut off since before the kill, a down before the leader's step-down
line, a 4 s down by another node with no step-down line, e922cd run 3's down with no stall or a
0.5 s stall recorded, a 4.5 s down by the stalled leader), and
`run_case` fails a case whose stub node logs one deadline line on SIGTERM and exits 0 at once, for
each line `src/manager.cc` logs. `vacuous` and `stub` run one rejected input through the real check
and fail on its FAIL line; `e922cd` runs e922cd run 3 through it and passes where the check reads
`up -> down` and the stall.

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
