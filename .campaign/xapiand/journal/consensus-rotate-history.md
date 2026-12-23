# consensus-rotate: journal history

Doing entries trimmed from the journal, oldest first.

- Fix round 2 (CI at consensus:18887dc, runs 51400842987 and 51384913607, failed on every row).
  Causes below at 18887dc's lines; every fix is in the tests (no transport code moved).

Causes (round 2):

- K1. Sanitizer rows, "install never completes" (rotate-* at groups_test.cc:1752): not a lost
  frame. groups_test.cc:1246 gives every snapshot case `snapshot_timeout` 3000 ms; Core times a
  transfer from its first frame (core.h:1023 `started`, core.h:1912 TimedOut) and starts it over.
  A 64 MiB image is 1028 frames of 64 KiB; under ASan/TSan on CI 13214 frames went in ~62 s
  (13.6 MiB/s, 4.7 s per image), so every attempt timed out: 11 to 13 attempts, 0 activations.
  ASan rows show sent == delivered with the same failure; TSan's 1-frame gap is a frame in flight
  when the counters were read mid-restart. macos-x86_64 at 4666a27 shows the same restarts
  (7196 frames) before one attempt fit.
- K2. rotate-held restarted its transfer on every platform, locally too (1268-1449 frames for a
  1028-frame image): node 3's reads are held from the rotate, so the transfer's next frames wait
  on node 3's progress and nothing waits on the leader's Bulk lane when its old link ends
  (host_transport.h:1297 pumps only for active frames or pending calls): no redial until the 3 s
  timeout abandoned the transfer and its restart dialed. Probe: hold 2822-2841 ms, leader
  timed out 1; with `snapshot_timeout` 30 s the hold reached its 5 s cap with no hello.
  Not a transport defect: a receiver that reads makes progress; the hold is the test's.
- K3. "no node's term changes" (groups_test.cc:1756) on every non-sanitizer row: terms were read
  at groups_test.cc:1690-1692, during the cut, before the heal and the reload (:1719). Every CI
  row shows 2 2 1 there: 1 and 2 elected at term 2 while 3 was cut off, before any rotation;
  node 3 takes term 2 from the leader on heal. The leaders' terms are unchanged across the
  rotate (2, 2 -> 2, 2). Not caused by the rotation, nor by a stall during it. Why CI elects
  during the cut (node 3 leading term 1, or the 64 MiB checkpoint stalling a loop) is not
  determined; the heal step now prints the leader and terms.
- K4. rotate_test redial TSan race: rotate_test.cc:305 read `LinkStats` (plain counters, written
  on the loop at links.h:386 in `Links::adopt`) from the main thread at :367/:369.

Fixes (round 2, test/transport only, docs/mechanisms/rpc-lane.md)

- K1: rotate_install sets `snapshot_timeout` 15 s (a cut-refused transfer still restarts within
  `started`'s 30 s); asserts the leader abandoned no transfer (`transfers_timed_out == 0`, from
  `SnapshotReleased` TimedOut in the sink).
- K2: rotate-held keeps the hold from the rotate and places a call (echo, 16 bytes) once reads are
  held; the leader redials for it, the hello meets the unread old link and is refused, the call
  ends ok. Prints "(refused)" when the settled hello was a refusal.
- K3: terms read once node 3 holds the leader's term (with the held call in place), just before
  the reload; the check across the rotation is unchanged.
- K4: links_total reads each loop's LinkStats on that loop, as rotate_test.cc:138 does.
