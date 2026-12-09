#!/bin/sh
# A/B of the prepare's CPU per document (tests/test_indexing_restructure.cc, XAPIAND_IR_BENCH): the A and B
# binaries alternate for ROUNDS rounds (ABAB...), each timing both corpora twice and keeping the second, warm, pass.
#   test_indexing_restructure_bench.sh A_BINARY B_BINARY [ROUNDS]   (XAPIAND_IR_CORPORA as for the identity test)
# It prints each run, then per corpus the medians, B/A, and A/A: the A runs' first half against their second half.
# It fails when the arms' error counts differ: a document that throws costs less than one indexed, so a B that
# breaks documents would read as a win (or a loss) that is not the walk's.
set -eu
A=${1:?usage: $0 A_BINARY B_BINARY [ROUNDS]}
B=${2:?usage: $0 A_BINARY B_BINARY [ROUNDS]}
R=${3:-5}
C=${XAPIAND_IR_CORPORA:?XAPIAND_IR_CORPORA must name the corpora directory}
export XAPIAND_IR_LOGS="$C/sample-200000/logs.ndjson" XAPIAND_IR_WIKI="$C/sample-50000/wiki.ndjson" XAPIAND_IR_BENCH=2
out=$(mktemp "${TMPDIR:-/tmp}/ir-bench.XXXXXX")
i=1
while [ "$i" -le "$R" ]; do
	for arm in A B; do
		if [ "$arm" = A ]; then bin=$A; else bin=$B; fi
		"$bin" | grep '^bench .* round 2:' | sed "s/^bench /$arm $i /" | tee -a "$out"
	done
	i=$((i + 1))
done
status=0
python3 - "$out" <<'PY' || status=$?
import re, statistics, sys
runs, errors, plan = {}, {}, {}
for line in open(sys.argv[1]):
    m = re.match(r"(\w) (\d+) (\w+) round 2: \d+ documents, prepare ([\d.]+) CPU-s/1k, Schema::index ([\d.]+) CPU-s/1k"
                 r"(?:, errors (\d+), plan walk (\d+))?", line)
    if m:
        arm, _, corpus, prep, idx, err, planned = m.groups()
        runs.setdefault((corpus, arm), []).append((float(prep), float(idx)))
        errors.setdefault((corpus, arm), set()).add(err)
        plan.setdefault((corpus, arm), set()).add(planned)
failed = False
for corpus in ("logs", "wiki"):
    a, b = runs.get((corpus, "A"), []), runs.get((corpus, "B"), [])
    if not a or not b:
        continue
    ea, eb = errors[(corpus, "A")], errors[(corpus, "B")]
    print(f"{corpus}: errors A {sorted(ea)} B {sorted(eb)}, plan walk A {sorted(plan[(corpus, 'A')])} B {sorted(plan[(corpus, 'B')])}")
    if None in ea or None in eb or ea != eb or len(ea) != 1:
        print(f"FAIL: {corpus}: the arms' error counts are not both known and equal")
        failed = True
    for k, what in ((0, "prepare"), (1, "Schema::index")):
        ma = statistics.median(x[k] for x in a)
        mb = statistics.median(x[k] for x in b)
        h = len(a) // 2
        aa = statistics.median(x[k] for x in a[h:]) / statistics.median(x[k] for x in a[:h]) if h else float("nan")
        print(f"{corpus} {what}: A {ma:.5f} B {mb:.5f} CPU-s/1k, B/A {mb / ma:.3f}, A/A {aa:.3f} ({len(a)} rounds)")
sys.exit(1 if failed else 0)
PY
rm -f "$out"
exit $status
