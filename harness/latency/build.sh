#!/bin/sh
# Builds latclient into OUT (default: .scratch/latency/latclient under the repository root) and prints its path.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/../../.scratch/latency/latclient}
mkdir -p "$(dirname "$out")"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$out" "$here/latclient.c"
echo "$out"
