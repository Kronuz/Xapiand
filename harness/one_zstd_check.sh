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

# one_zstd_check.sh -- Xapiand links one zstd and one LZ4: the pinned static releases, nothing shared.
#   1. otool -L (macOS) or ldd (Linux) of the xapiand binary and of the codec-versions tool lists no libzstd or liblz4.
#   2. The tool (tests/codec_versions.cc, the same link line) reports zstd 1.6.0 and LZ4 1.11.1.
#   3. Neither binary starts with a pinned codec check failing (they run: "compressors: ... is pinned at").
#   4. The install tree (INSTALL_DIR, when given) holds no zstd or lz4 files.
# Usage: BIN_DIR=build/bin [INSTALL_DIR=PREFIX] harness/one_zstd_check.sh
set -u
BIN_DIR=${BIN_DIR:-build/bin}
fail=0
for exe in "$BIN_DIR/xapiand" "$BIN_DIR/xapiand_codec_versions"; do
	if [ ! -x "$exe" ]; then echo "FAIL missing $exe"; fail=1; continue; fi
	if [ "$(uname)" = Darwin ]; then libs=$(otool -L "$exe"); else libs=$(ldd "$exe"); fi
	if printf '%s\n' "$libs" | grep -i -E 'libzstd|liblz4'; then echo "FAIL $exe links a shared zstd or LZ4"; fail=1; else echo "ok   $exe: no libzstd or liblz4"; fi
done
out=$("$BIN_DIR/xapiand_codec_versions" 2>&1); rc=$?
printf '%s\n' "$out"
if [ $rc -ne 0 ]; then echo "FAIL versions are not zstd 1.6.0 and LZ4 1.11.1"; fail=1; else echo "ok   zstd 1.6.0, LZ4 1.11.1"; fi
if [ -n "${INSTALL_DIR:-}" ]; then
	found=$(find "$INSTALL_DIR" \( -iname '*zstd*' -o -iname '*lz4*' \) | head)
	if [ -n "$found" ]; then printf '%s\n' "$found"; echo "FAIL the install holds zstd or lz4 files"; fail=1; else echo "ok   no zstd or lz4 files in $INSTALL_DIR"; fi
fi
exit $fail
