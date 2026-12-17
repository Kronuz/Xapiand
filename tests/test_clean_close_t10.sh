#!/usr/bin/env bash
#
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

# test_clean_close_t10.sh: clean-close's A3 on a VARIANT build (release: Release; asan: RelWithDebInfo with ASan and
# UBSan; both LTO off), RUNS times. SCENARIO=stop (the default) is
# tests/test_clean_close_stop.py: t10's shape (70 indexes x 5 shards, all clean) with no workload, so a run takes
# about a minute; SCENARIO=t10 is gate7c_rows.sh's ROW (default t10_lua: harness/lua_bounds.py and its flood, which
# heats the host for half an hour). Both send one PUT whose body takes 25 s in flight 1 s before the SIGTERM, hold
# the stop to D16's bound (45 s for requests in flight + 35 s) and exit 0, and print the stop's phases from the
# node's log: Stop 1 -> Stop 2 -> Stop 3 -> Stop 4 (absent before clean-close) -> the log's last line. BASE=<checkout> interleaves a run of that checkout's build before each of this one's (an A/B; only
# this checkout's failures count); FIRST=after runs this one's first in each pair. BUILD_ONLY=1 builds and exits, so a light job builds and a strict one times.
# HOGS=N adds N `nice -n 10 yes` beside it. lua_bounds.py is patched per t10 run and restored; the patch also prints
# the flood's answers other than 400 ("A3 flood": status, body, when, the node log's matching lines). Exits 1 when a run
# fails. With BASE, the scenario is this checkout's for both builds; ONLY=before runs BASE's alone. ROW defaults to
# the variant's t10 row (t10_lua, or t10_lua_asan: the arm64-flakes job's).
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
BASE=${BASE:+$(cd "$BASE" && pwd)}
RUNS=${RUNS:-6}
VARIANT=${VARIANT:-release}
BUILD=build-$VARIANT
case $VARIANT in
	release) FLAGS="-DCMAKE_BUILD_TYPE=Release -DLTO=OFF" ROW=${ROW:-t10_lua} ;;
	asan) FLAGS="-DCMAKE_BUILD_TYPE=RelWithDebInfo -DASAN=ON -DUBSAN=ON -DLTO=OFF" ROW=${ROW:-t10_lua_asan} ;;
	*) echo "VARIANT is release or asan"; exit 126 ;;
esac
SCENARIO=${SCENARIO:-stop}
build() {   # build DIR: its Release xapiand, unless built
	[ -x "$1/$BUILD/bin/xapiand" ] && ninja -C "$1/$BUILD" -n xapiand 2>/dev/null | grep -q "no work to do" && return 0
	# shellcheck disable=SC2086
	cmake -G Ninja -S "$1" -B "$1/$BUILD" -DFETCHCONTENT_BASE_DIR="$1/.deps" $FLAGS > "$1/cmake-$VARIANT.log" 2>&1 \
		&& ninja -C "$1/$BUILD" -j4 xapiand > "$1/$BUILD.log" 2>&1 || { tail -20 "$1/$BUILD.log"; return 1; }
}
patch_harness() {
	python3 - "$1/harness/lua_bounds.py" <<'PY'
import sys
p = sys.argv[1]; s = open(p).read()

def sub(old, new):
    global s
    assert s.count(old) == 1, old
    s = s.replace(old, new)

sub('"--name", "luanode", "-D"', '"--name", "luanode", "--log", "milliseconds", "-D"')
# The flood's answers other than 400: when, which client, the status and the body (which 503 it was).
sub("""        flood_statuses = []
""", """        flood_statuses = []
        flood_others = []
        flood_began = time.time()
""")
sub("""                    flood_statuses.append(request(args.port, "PUT", f"/lua_flood{i}/doc?commit", script_doc(FLOOD_SCRIPT, x=1), timeout=60)[0])
                except OSError:
                    flood_statuses.append(None)
""", """                    status, body = request(args.port, "PUT", f"/lua_flood{i}/doc?commit", script_doc(FLOOD_SCRIPT, x=1), timeout=60)
                    flood_statuses.append(status)
                    if status != 400:
                        flood_others.append((time.time() - flood_began, i, status, bytes(body[:200])))
                except OSError as exc:
                    flood_statuses.append(None)
                    flood_others.append((time.time() - flood_began, i, None, repr(exc).encode()))
""")
sub("""        if set(flood_statuses) != {400}:
""", """        import collections
        print(f"A3 flood: {len(flood_others)} of {len(flood_statuses)} answers not 400; load average {os.getloadavg()[0]:.1f}", flush=True)
        if flood_others:
            print(f"A3 flood: the first at {flood_others[0][0]:.2f} s (client {flood_others[0][1]}), the last at {flood_others[-1][0]:.2f} s;"
                  f" clients {sorted({c for _, c, _, _ in flood_others})}", flush=True)
            for (status, body), n in collections.Counter((st, b) for _, _, st, b in flood_others).most_common(8):
                print(f"A3 flood answer {status} x{n}: {body!r}", flush=True)
            import re as _re
            hits = [l for l in open(os.path.join(tmp, "node.log"), errors="replace") if _re.search(r"503|busy|unavailable|reject|demot", l, _re.I)]
            print(f"A3 flood: {len(hits)} node log lines name a 503, busy, reject or demotion", flush=True)
            for line in hits if len(hits) <= 12 else hits[:6] + ["..."] + hits[-6:]:
                print("A3 flood node log:", line.rstrip()[:240], flush=True)
        if set(flood_statuses) != {400}:
""")
at = s.index("        node.terminate()\n", s.index("one flood call alone"))
s = s[:at] + """        def slow_put():   # one PUT in flight for 25 s, its body sent a byte a second
            body = b'{"x": 1}' + b" " * 17
            with socket.create_connection(("127.0.0.1", args.port)) as c:
                c.sendall(b"PUT /lua_inflight/doc?commit HTTP/1.1\\r\\nHost: x\\r\\nContent-Type: application/json\\r\\nContent-Length: %d\\r\\n\\r\\n" % len(body))
                for b in body:
                    c.sendall(bytes([b]))
                    time.sleep(1.0)
                c.settimeout(120)
                status = c.recv(64).split(b"\\r\\n")[0]
                put_answered.append(time.perf_counter())
                print(f"A3 the in-flight PUT answered {put_answered[0] - stop_began:.1f} s after SIGTERM", status, flush=True)

        stop_began = time.perf_counter() + 1.0
        put_answered = []
        threading.Thread(target=slow_put, daemon=True).start()
        time.sleep(1.0)
""" + s[at:]
sub("""            node.wait(timeout=20)
            print("graceful stop: the node exited")
        except subprocess.TimeoutExpired:
            failures.append("the node did not stop within 20 s of SIGTERM")
""", """            node.wait(timeout=45 + 35)
            exited = time.perf_counter()
            print(f"graceful stop: the node exited {node.returncode} in {exited - stop_began:.1f} s"
                  + (f", {exited - put_answered[0]:.2f} s after the in-flight PUT answered" if put_answered else ""))
            if node.returncode != 0:
                failures.append(f"the node's stop exited {node.returncode}")
        except subprocess.TimeoutExpired:
            failures.append("the node did not stop within D16's 80 s of SIGTERM")
        import re
        marks, last = {}, None
        for line in open(os.path.join(tmp, "node.log"), errors="replace"):
            m = re.search(r"(\\d\\d):?(\\d\\d):?(\\d\\d)\\.(\\d{3})", line)
            if not m:
                continue
            t = ((int(m[1]) * 60 + int(m[2])) * 60 + int(m[3])) + int(m[4]) / 1000
            for name in ("Stop 1", "Stop 2", "Stop 3", "Stop 4"):
                if name in line:
                    marks[name] = t
            if "Stop 1" in marks:
                last = t
        if "Stop 3" in marks and last is not None:
            s1, s2, s3 = marks["Stop 1"], marks.get("Stop 2", marks["Stop 3"]), marks["Stop 3"]
            s4 = marks.get("Stop 4", last)
            print(f"A3 stop phases: stop1 {s2 - s1:.3f} s, stop2 {s3 - s2:.3f} s, stop3 {s4 - s3:.3f} s, stop4 to the last line {last - s4:.3f} s")
        else:
            print("A3 stop phases: not found in the node log", sorted(marks))
            lines = open(os.path.join(tmp, "node.log"), errors="replace").read().splitlines()
            for line in lines[:3] + [l for l in lines if "Stop" in l][:6] + lines[-4:]:
                print("A3 node log:", line[:200])
""")
open(p, "w").write(s)
PY
}
[ "${ONLY:-}" = before ] && [ -z "$BASE" ] && { echo "ONLY=before needs BASE"; exit 126; }
SELF=$HERE
[ "${ONLY:-}" = before ] && SELF=
for dir in $BASE $SELF; do build "$dir" || exit 126; done
[ -n "${BUILD_ONLY:-}" ] && exit 0
export ASAN_OPTIONS=detect_leaks=0:halt_on_error=1:abort_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1
pids=""
for _ in $(seq "${HOGS:-0}"); do nice -n 10 yes > /dev/null & pids="$pids $!"; done
trap 'kill $pids 2>/dev/null' EXIT
run() {   # run DIR LABEL: one run of DIR's build and harness; nonzero when it failed
	local out="$HERE/t10-run" rc=0
	if [ "$SCENARIO" = stop ]; then
		python3 "$HERE/tests/test_clean_close_stop.py" "$1/$BUILD/bin/xapiand" > "$out.txt" 2>&1 || rc=1
		echo "== $2 at $(git -C "$1" rev-parse --short=9 HEAD):"
		grep -E "A3 |graceful stop|FAIL|Traceback|node " "$out.txt"
		rm -f -- "$out.txt"
		return $rc
	fi
	rm -rf -- "$out" && patch_harness "$1" || return 126
	(cd "$1" && GATE7C_ROWS=$ROW harness/gate7c_rows.sh "$1/$BUILD/bin/xapiand" "$1/$BUILD/bin/xapiand" "$out") > "$out.txt" 2>&1 || rc=1
	git -C "$1" checkout -- harness/lua_bounds.py
	echo "== $2 at $(git -C "$1" rev-parse --short=9 HEAD):"
	grep -E "$ROW	" "$out.txt"
	grep -E "graceful stop|A3 |FAILED|^  [a-z]|Traceback" "$out/$ROW.log" | head -48
	rm -rf -- "$out" "$out.txt"
	return $rc
}
f=0 fb=0
for i in $(seq "$RUNS"); do
	[ -n "$SELF" ] && [ "${FIRST:-before}" = after ] && { run "$HERE" "after, run $i" || f=$((f + 1)); }
	[ -n "$BASE" ] && { run "$BASE" "before, run $i" || fb=$((fb + 1)); }
	[ -n "$SELF" ] && [ "${FIRST:-before}" != after ] && { run "$HERE" "after, run $i" || f=$((f + 1)); }
done
[ "$SCENARIO" = stop ] && ROW=stop
[ -n "$BASE" ] && echo "$ROW before at $(git -C "$BASE" rev-parse --short=9 HEAD): failed $fb of $RUNS"
[ -z "$SELF" ] && exit $((fb != 0))
echo "$ROW at $(git -C "$HERE" rev-parse --short=9 HEAD): failed $f of $RUNS"
[ "$f" -eq 0 ]
