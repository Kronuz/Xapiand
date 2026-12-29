# harness/latency: T4's latency phase timed by a C client

The speed floor's latency phase (D198's p50 and p99 per class, T4 of the closing harness) runs at concurrency 1 over
one keep-alive connection. Timed through Python's `http.client`, about 0.17 ms of every request is the client's own
CPU, paid by both arms alike, which pulls every S/X ratio toward 1 on the sub-millisecond classes. D224 times the phase
with `latclient`, a C client whose own cost is a few microseconds; the server's costs outside its own timed window
(loopback, wakes, reading and writing the socket) stay in the measure.

- `latclient.c`: replays a request plan over one keep-alive HTTP/1.1 connection, timing each request with
  `clock_gettime(CLOCK_MONOTONIC)` from the first byte written to the last body byte read. Requests are formatted as
  `http.client` sends them (request line, `Host`, `Accept-Encoding: identity`, `Content-Length` when a body goes,
  `Content-Type`, the body in the same write); TCP_NODELAY; a failed request reconnects and tries once more, then
  answers 599, as the harness's `Client` does. libc and POSIX sockets only; `build.sh` is its one `cc` line.
- `floor_c.py`: speed-floor's driver (`closing_floor.py`) with only `loadtest.latency_phase` replaced. The harness
  builds every request exactly as before (one warm-up pass, the client floor, a pause where the server's CPU is read,
  then each query's runs with its range bounds drawn per run); latclient sends and times them; the statistics
  (`pct`, `geomean`, `rounded` from `loadtest`) and the result shape are the harness's, so `closing_floor.py report`
  reads the rounds unchanged. The index phase and every other phase stay on the driver.
- `idcheck.py` (`idcheck.sh`): the instrument's proof. A capture server records the plan's requests as the harness's
  client sends them and as latclient sends them, which must be equal byte for byte; then each server answers the plan
  through both clients, which must agree per request (status and body, timing keys dropped).
- `ab.sh` runs one A/B round (each NAME's S against its own X run, names rotated); `abread.py` tabulates S/X per class
  and the A/A pairs. `stage.py` (`stage.sh`) splits each class's wall into latclient's own CPU, the server's window
  (`Response-Time`, `Operation-Time`) and the rest, with the server's CPU per request.

Results and their reading: `docs/perf/query-floor-wiki.md`, "r5".
