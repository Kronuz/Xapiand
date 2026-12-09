#!/bin/sh
# Profiles the identity test's bench on one corpus with macOS sample(1) at 1 ms: where the prepare's CPU goes.
#   test_indexing_restructure_profile.sh BINARY logs|wiki ROUNDS OUT   (XAPIAND_IR_CORPORA as for the identity test)
# It samples from the second round on, writes the call graph to OUT, and prints the top of stack and the inclusive
# samples per function (each symbol's samples over the call graph's distinct paths; no recursion on this path).
set -eu
BIN=${1:?usage: $0 BINARY logs|wiki ROUNDS OUT}
CORPUS=${2:?corpus}
R=${3:?rounds}
OUT=${4:?out}
C=${XAPIAND_IR_CORPORA:?XAPIAND_IR_CORPORA must name the corpora directory}
export XAPIAND_IR_LOGS="$C/sample-200000/logs.ndjson" XAPIAND_IR_WIKI="$C/sample-50000/wiki.ndjson"
export XAPIAND_IR_BENCH="$R" XAPIAND_IR_CORPUS="$CORPUS"
log="$OUT.bench"
"$BIN" >"$log" 2>&1 &
pid=$!
# The first round loads and warms; sample the rest.
while ! grep -q "round 1:" "$log" 2>/dev/null; do
	kill -0 "$pid" 2>/dev/null || { cat "$log"; echo "FAIL: the bench ended before round 1"; exit 1; }
	sleep 0.2
done
sample "$pid" 600 1 -mayDie -file "$OUT" >/dev/null 2>&1 &
spid=$!
wait "$pid"
wait "$spid" || true
cat "$log"
python3 - "$OUT" <<'PY'
import re, sys, collections
lines = open(sys.argv[1], errors="replace").read().splitlines()
incl = collections.Counter()
top = []
in_graph = in_top = False
for line in lines:
    if line.startswith("Call graph:"):
        in_graph = True
        continue
    if line.startswith("Total number in stack"):
        in_graph = False
    if line.startswith("Sort by top of stack"):
        in_graph, in_top = False, True
        continue
    if in_graph:
        m = re.match(r"[\s+!:|]*(\d+)\s+(.*?)\s+\(in ", line)
        if m:
            sym = re.sub(r"\s+\+\s+\d+.*$", "", m.group(2))
            incl[sym] += int(m.group(1))
    elif in_top and line.strip():
        if line.startswith("Binary Images"):
            break
        top.append(line.strip())
def short(s):
    return re.sub(r"<[^<>]*(?:<[^<>]*>[^<>]*)*>", "<>", s)[:110]
print("== top of stack")
for t in top[:40]:
    print(t[:150])
print("== inclusive, top 60")
for sym, n in incl.most_common(60):
    print(f"{n:8d} {short(sym)}")
PY
