#!/usr/bin/env bash
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.

# gate.sh -- the cluster gate's runs (docs/gates/cluster-release.md).
#
#   gate.sh faults --tier kill9|sigstop --seeds A-B [...]   R2/R3 on processes: one 60 s seeded run per seed (gate_faults.py)
#   gate.sh vm-check N --bin LINUX_XAPIAND                    R1 on N VMs: the checklist, one node per guest (gate_vm.py)
#   gate.sh vm-faults --tier partition --seeds A-B --bin B    R2/R3 on 3 VMs: partitions cut on the guests' L2
#   gate.sh linux [OUT]                                       a Linux xapiand of HEAD, built in document-gate's VM
#   gate.sh stalejournal                                      A13: the durability review's stale-journal probe at HEAD
#
# The faultlab pin is run.sh's (one pin); the Python runs in its own process group, killed on exit and on a signal.
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
. "$REPO/harness/env.sh"

FAULTLAB_REV=$(sed -n 's/^FAULTLAB_REV=//p' "$HERE/run.sh")
FAULTLAB="$HERE/.faultlab"
if [ "$(git -C "$FAULTLAB" rev-parse HEAD 2>/dev/null)" != "$FAULTLAB_REV" ]; then
	rm -rf "$FAULTLAB"
	{ git clone -q "${FAULTLAB_REPO:-https://github.com/Kronuz/faultlab.git}" "$FAULTLAB" && git -C "$FAULTLAB" checkout -q "$FAULTLAB_REV"; } \
		|| { echo "gate.sh: cannot fetch faultlab $FAULTLAB_REV" >&2; exit 2; }
fi
export FAULTLAB_PYTHON="$FAULTLAB/python"

python_group() {
	set -m
	"$PY" -E -s "$@" &
	child=$!
	set +m
	trap 'kill -TERM -- "-$child" 2>/dev/null; sleep 2; kill -CONT -- "-$child" 2>/dev/null; kill -KILL -- "-$child" 2>/dev/null' EXIT
	trap 'exit 130' INT
	trap 'exit 143' TERM HUP
	wait "$child"
}

case "${1:-}" in
	faults) shift; python_group "$HERE/gate_faults.py" "$@" ;;
	vm-check) n=${2:?nodes}; shift 2; exec "$REPO/tools/vm/cluster.sh" run --nodes "$n" -- "$PY" -E -s "$HERE/gate_vm.py" check --nodes "$n" "$@" ;;
	vm-faults) shift; exec "$REPO/tools/vm/cluster.sh" run --nodes 3 -- "$PY" -E -s "$HERE/gate_faults.py" --vm "$@" ;;
	linux) shift; exec "$HERE/gate_linux.sh" "$@" ;;
	stalejournal)
		out=${JOB_OUT:-$REPO/build/gate-stalejournal}
		mkdir -p "$out"
		cmake -G Ninja -S "$REPO" -B "$REPO/build-gate" -DFETCHCONTENT_BASE_DIR="$REPO/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DASSERTS=ON -DLTO=OFF >"$out/configure.log" 2>&1 \
			&& cmake --build "$REPO/build-gate" -j4 --target xapiand >"$out/build.log" 2>&1 || { tail -30 "$out/configure.log" "$out/build.log"; exit 2; }
		"$PY" -I "$HERE/gate_stalejournal_probe.py" "$REPO/build-gate/bin/xapiand" "$out/work" | tee "$out/probe.txt"
		grep -q "refused with the index untouched: True" "$out/probe.txt" || { echo "gate: A13 wants a refusal with every index file byte-equal" >&2; exit 1; }
		;;
	*) sed -n '22,30p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
