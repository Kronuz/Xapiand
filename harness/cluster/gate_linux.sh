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

# gate_linux.sh [OUT] -- a Linux xapiand of HEAD for the VM tier's guests, built in document-gate's Linux VM
# (~/.scratch/vm-document-gate, the base image the guests boot), libstdc++ linked statically. OUT defaults to
# `gate.sh bin linux`, outside the checkout and keyed by the build's inputs, so jobs with the same inputs share it.
# MEM (MiB) sizes the VM when this starts it: g++ at -j4 needs more than its default 6 GiB.
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
head=$(git -C "$REPO" rev-parse HEAD)
OUT=${1:-}
[ -n "$OUT" ] || OUT=$("$REPO/harness/cluster/gate.sh" bin linux)   # no key, no build
[ -x "$OUT" ] && head -c4 "$OUT" | grep -q ELF && { echo "gate_linux: $OUT is built"; exit 0; }
VMD=${VMD:-$HOME/.scratch/vm-document-gate}
V="$VMD/vm.sh linux"
lock=$VMD/linux/.lock
until mkdir "$lock" 2>/dev/null; do sleep 10; done
trap '$V ssh sync >/dev/null 2>&1 || true; $V stop >/dev/null 2>&1 || true; rmdir "$lock"' EXIT
[[ $($V status) == running ]] || MEM=${MEM:-10240} $V start
mem=$($V ssh "awk '/MemTotal/ {print int(\$2 / 1024)}' /proc/meminfo")
jobs=${JOBS:-$((mem > 9000 ? 4 : 2))}   # one heavy translation unit takes about 2 GiB
$V ssh 'uname -srm; nproc; df -h ~ | tail -1'; echo "gate_linux: ${mem} MiB, -j$jobs"
$V ssh 'sudo apt-get update -q >/dev/null && sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends g++-13 cmake ninja-build pkg-config ccache libzstd-dev uuid-dev zlib1g-dev libcap-dev libssl-dev python3 git >/dev/null'
# tar -m stamps the tree with the unpack time: git archive's commit time would let ninja keep objects of another commit built later.
git -C "$REPO" archive --prefix=gate-tree/ HEAD | $V ssh 'mkdir -p ~/cg && rm -rf ~/cg/gate-tree && tar -xmf - -C ~/cg'
$V ssh "cd ~/cg/gate-tree && export CC=gcc-13 CXX=g++-13 CCACHE_DIR=~/wsl/.ccache && cmake -G Ninja -B ~/cg/build -DFETCHCONTENT_BASE_DIR=\$HOME/wsl/.deps -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DLTO=OFF -DCMAKE_EXE_LINKER_FLAGS='-static-libstdc++ -static-libgcc' >/dev/null && rm -f ~/cg/build/bin/xapiand && ninja -C ~/cg/build -j$jobs xapiand > ~/cg/build.log 2>&1 || { grep -E -A6 'error:|Killed' ~/cg/build.log | head -40; exit 3; }"
$V ssh 'sync; head -c4 ~/cg/build/bin/xapiand | grep -q ELF' || { echo "gate_linux: no ELF binary" >&2; exit 3; }
mkdir -p "$(dirname "$OUT")"
$V ssh 'cat ~/cg/build/bin/xapiand' >"$OUT.part" && chmod +x "$OUT.part" && mv "$OUT.part" "$OUT"
echo "gate_linux: $OUT ($(wc -c <"$OUT") bytes) at $head"
