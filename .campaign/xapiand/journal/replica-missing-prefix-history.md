# replica-missing-prefix: journal history

Doing entries trimmed from the journal, oldest first.

- A1 (cause). Repro 270101-104111-2733e9 (frozen, 18 rounds beside 4 busy loops, at d9e8aa55f): round 5 of 18
  FAILED, missing [0, 1], the CI shape exactly (94.4 s). Failed root kept at
  ~/.scratch/xapiand/replica-missing-prefix/stop_quorum_frozen.wn9xgc22-105435.

- What its files show: node3/kept/strata/seg-1.sx is byte-identical to node1's (cmp) and holds d0-d19; node3's
  manifest-2 is an install's (node1 and node2 hold manifest-1). node3's seg-1.sx is written 10:54:32 and manifest-2
  10:54:34, but node3's third life was Ready at 10:53:31.24. So node3's replica held no document of kept for ~61 s
  after Ready: the reads of d0 and d1 (30 s each, `landed` retries only 2xx/503) met an empty replica and answered
  404; the install landed at ~10:54:31, and d2-d19 read fine after it. No gap: an empty replica answering reads.

- node3's kept closes with "at most 0 bytes" in all three lives, passing rounds too: it never applies a command
  from the log (it stops before the writes reach it), it only installs. Passing round 4: install in the second
  life (frozen stop), "2 entries applied". Failing round: nothing in the second life, the install ~60 s into the
  third (consensus Timing::snapshot_timeout = 60000, include/consensus/types.h:116).

- Probe 270101-110219-fcd31f (queued): the same run with every /kept/ read at node3 and node{1,2,3}/kept's files
  timestamped (probe.py in the scratch dir), to place the install's start and the 60 s.

- Probe 270101-110219-fcd31f: 18 of 18 passed, but the timestamps show the class in passing rounds: in 4 of the 9
  rounds summarized, node3's first GET /kept/d0 after its restart answered 404 and turned 200 0.03-1.1 s later, at
  the install's rename (ip, is.manifest-1, is.seg-1.sx staged, then manifest-2 and seg-1.sx). `landed` retries a
  404 for 30 s, so the test fails only when the install comes later than 30 s. Rounds 18/18 cleaned by
  keep_failed.py; the summary is in this entry only.

- Probe again 270101-112801-fbaf61 (forced), for a failing round's timeline.

- Resumed (contributor 2). msg-1 (lead: C1's read default is the owner's; C2 goes ahead, groups.cc added): C1 not
  touched; this session is C2 only. Probe 270101-112801-fbaf61 passed 18 of 18 and keep_failed.py deleted every
  passing root: it gives no failing timeline. Placed from the kept failed root (2733e9) instead: node3's kept install
  artifacts (.xapiand/groups/g0000000000000001-artifact-...40/41) are written 10:54:32.22-.25 and seg-1.sx 10:54:32.30,
  so the whole install (image, stage, activation) took ~0.1 s at its end; node3's third life was admitted 10:53:30.22
  and Ready 10:53:31.24. The wait is one consensus timer counted from ~10:53:31: a flight released TimedOut
  `snapshot_timeout` (60 s) after its last progress (consensus core_drive.h:161, types.h:116), then the retry flight
  installs in ~1 s. Not two 30 s fetches: the successful stage's fetches are the 0.1 s above, and node3 fetched
  .__3's install from node1 fine at 10:53:34.77.

- Why a flight makes no progress from ~10:53:31: the snapshot channel never retransmits (consensus
  snapshot-channel.md, "Nothing in the channel retransmits"; a lost frame ends its flight only by the 60 s timeout),
  and Xapiand drops any frame that reaches a stored, closed group after waking it (src/cluster/groups.cc:355-367,
  shard-groups.md D6: "dropped, for Raft to resend"): Raft resends its messages, the channel does not resend a
  Begin. node3's kept is stored and closed at its restart until a frame or a read opens it. Also: the transfer session
  is keyed by incarnation only (consensus driver_install.h session_identity), so a leader's flight survives the
  receiver's restart, whose new life closes on its first unowned Chunk. Which frame was lost is what probe
  270101-125452-b417a8 stamps: every transfer frame sent, taken or dropped (wake, gate, unhosted), every install
  fetch with its time, and each store and closing of a group, 30 rounds, all rounds' logs kept in
  ~/.scratch/xapiand/replica-missing-prefix/c2-probe/ (keep_logs.py).

- Probe 270101-125452-b417a8 (probe commit fa49e5135): round 22 of 30 FAILED, missing [0, 1], the CI shape; its
  logs and root are in ~/.scratch/xapiand/replica-missing-prefix/c2-probe/ (round-22, failed-stop_quorum_frozen.1l0rww2f;
  clean.py prints the PROBE lines, begins.py lists Begins never Accepted). kept is group 1. Timeline (node1 leads):
  13:18:13.718 flight 8d's Begin taken at node3's second life, staged (fetches 0-1 ms), node3 stopped mid-install at
  13:18:13.76; 15.718 node1 Cancels 8d (node3's third life wakes kept and drops it, harmless); node3 admitted
  19.246, kept open (store) 19.250, Ready 19.564; 20.846 node1 sends flight a9's Begin to node 3: node3's Groups never
  sees it (no taken, woken, gated or unhosted line for a9, while kept is open and other frames arrive); 13:19:20.850
  node1 Cancels a9, 60.004 s after its Begin: snapshot_timeout; 21.352 flight 54f's Begin, taken at once, Result
  21.431 (80 ms). The reads of d0 and d1 (30 s each) fall in a9's 60 s. Across all 22 rounds this Begin is the only
  one never Accepted (begins.py); every other Begin is Accepted within 1 s.

