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
#   gate.sh host                                              a host xapiand of HEAD at `gate.sh bin host`
#   gate.sh linux [OUT]                                       a Linux xapiand of HEAD, built in document-gate's VM
#   gate.sh bin host|linux                                    the path of that build of HEAD
#   gate.sh inputs                                            BUILD_INPUTS as --inputs globs: every job that runs a build declares them
#   gate.sh fuzz-build TARGET...                              Xapiand's libFuzzer targets (-DFUZZ=ON, Homebrew clang)
#   gate.sh fuzz TARGET SECONDS                               one worker of TARGET on its shared corpus
#   gate.sh consensus-fuzz-build | consensus-fuzz SECONDS     the RPC lane's target at $JOB_REF_CONSENSUS (the pin)
#   gate.sh stalejournal                                      A13: the durability review's stale-journal probe at HEAD
#
# Builds land outside the checkout, keyed by their inputs' tree (BUILD_INPUTS, the builders included), so a job at any
# commit with the same inputs finds them; with no readable tree there is no key and no path. The faultlab pin is
# run.sh's (one pin); the Python runs in its own process group, killed on exit and on a signal.
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
BUILD_INPUTS="CMakeLists.txt cmake contrib src config.h.in package_config.h.in harness/cluster/gate.sh harness/cluster/gate_linux.sh"

SCRATCH=$HOME/.scratch/xapiand/cluster-gate
key() {
	local tree
	tree=$(git -C "$REPO" ls-tree HEAD $BUILD_INPUTS "$@") && [ -n "$tree" ] \
		|| { echo "gate.sh: no tree of the build inputs at $REPO HEAD" >&2; return 2; }
	printf '%s\n' "$tree" | git hash-object --stdin | cut -c1-12
}
bin_path() { local k; k=$(key) || return 2; echo "$SCRATCH/$1/$k/xapiand"; }
fuzz_dir() { local k; k=$(key tests) || return 2; echo "$SCRATCH/fuzz/$k"; }
consensus_dir() { echo "$SCRATCH/fuzz/consensus-$(git -C "${JOB_REF_CONSENSUS:?the consensus pin, --ref CONSENSUS=PATH@REV}" rev-parse HEAD)"; }

case "${1:-}" in
	bin) case "${2:-}" in host|linux) bin_path "$2"; exit ;; *) echo "gate.sh bin host|linux" >&2; exit 2 ;; esac ;;
	inputs) for p in $BUILD_INPUTS; do [ -d "$REPO/$p" ] && p="$p/**"; printf '%s' "${sep:-}$p"; sep=,; done; echo; exit 0 ;;
	linux) out=${2:-}; [ -n "$out" ] || out=$(bin_path linux) || exit 2; exec "$HERE/gate_linux.sh" "$out" ;;
	host)
		out=$(bin_path host) || exit 2
		[ -x "$out" ] && { echo "gate: $out is built"; exit 0; }
		log=${JOB_OUT:-$REPO/build}
		mkdir -p "$log"
		cmake -G Ninja -S "$REPO" -B "$REPO/build" -DFETCHCONTENT_BASE_DIR="$REPO/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DLTO=OFF >"$log/configure.log" 2>&1 \
			|| { tail -30 "$log/configure.log"; exit 2; }
		cmake --build "$REPO/build" -j4 --target xapiand || exit 2
		mkdir -p "$(dirname "$out")" && cp "$REPO/build/bin/xapiand" "$out.part" && mv "$out.part" "$out" && ls -la "$out"
		exit 0
		;;
	fuzz-build)
		shift
		out=$(fuzz_dir) || exit 2
		log=${JOB_OUT:-$REPO/build-fuzz}
		mkdir -p "$log" "$out"
		cmake -G Ninja -S "$REPO" -B "$REPO/build-fuzz" -DFUZZ=ON -DBUILD_TESTS=ON -DCMAKE_C_COMPILER=/usr/local/opt/llvm/bin/clang \
			-DCMAKE_CXX_COMPILER=/usr/local/opt/llvm/bin/clang++ -DFETCHCONTENT_BASE_DIR="$REPO/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DLTO=OFF \
			>"$log/configure.log" 2>&1 || { tail -30 "$log/configure.log"; exit 2; }
		ninja -C "$REPO/build-fuzz" "$@" || exit 2
		for t in "$@"; do cp "$(find "$REPO/build-fuzz" -name "$t" -type f -perm -u+x | head -1)" "$out/" || exit 2; done
		ls -la "$out"
		exit 0
		;;
	fuzz)
		t=${2:?target}; seconds=${3:?seconds}
		bin=$(fuzz_dir) || exit 2
		corpus=$SCRATCH/fuzz/corpus/$t
		mkdir -p "$corpus"
		if [ "$t" = fuzz_rpc_methods ]; then "$bin/fuzz_rpc_seed" "$corpus" >/dev/null || exit 2; fi
		cd "${JOB_OUT:?run as a job (JOB_OUT)}" && exec "$bin/$t" "$corpus" -max_total_time="$seconds" -print_final_stats=1 -artifact_prefix="$JOB_OUT/"
		;;
	consensus-fuzz-build)
		out=$(consensus_dir)
		src=$JOB_REF_CONSENSUS
		cmake -G Ninja -S "$src" -B "$src/build-fuzz" -DCONSENSUS_FUZZ=ON -DCMAKE_C_COMPILER=/usr/local/opt/llvm/bin/clang \
			-DCMAKE_CXX_COMPILER=/usr/local/opt/llvm/bin/clang++ -DCMAKE_BUILD_TYPE=RelWithDebInfo >"${JOB_OUT:-$src}/configure.log" 2>&1 \
			|| { tail -30 "${JOB_OUT:-$src}/configure.log"; exit 2; }
		ninja -C "$src/build-fuzz" consensus_fuzz_rpc || exit 2
		mkdir -p "$out" && cp "$src/build-fuzz/consensus_fuzz_rpc" "$out/" && ls -la "$out"
		exit 0
		;;
	consensus-fuzz)
		seconds=${2:?seconds}
		run=${JOB_OUT:?run as a job (JOB_OUT)}/rpc   # a build directory of this job's own: rpc_fuzz.sh writes its corpus and log there
		mkdir -p "$run" && ln -sf "$(consensus_dir)/consensus_fuzz_rpc" "$run/consensus_fuzz_rpc"
		exec "$JOB_REF_CONSENSUS/fuzz/rpc_fuzz.sh" "$run" "$seconds"
		;;
esac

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
	stalejournal)
		out=${JOB_OUT:-$REPO/build/gate-stalejournal}
		mkdir -p "$out"
		cmake -G Ninja -S "$REPO" -B "$REPO/build-gate" -DFETCHCONTENT_BASE_DIR="$REPO/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DASSERTS=ON -DLTO=OFF >"$out/configure.log" 2>&1 \
			&& cmake --build "$REPO/build-gate" -j4 --target xapiand >"$out/build.log" 2>&1 || { tail -30 "$out/configure.log" "$out/build.log"; exit 2; }
		"$PY" -I "$HERE/gate_stalejournal_probe.py" "$REPO/build-gate/bin/xapiand" "$out/work" | tee "$out/probe.txt"
		grep -q "refused with the index untouched: True" "$out/probe.txt" || { echo "gate: A13 wants a refusal with every index file byte-equal" >&2; exit 1; }
		;;
	*) sed -n '22,38p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
