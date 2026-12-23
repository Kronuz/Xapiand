# root-write-not-leader: journal history

Doing entries trimmed from the journal, oldest first.

- Plan (2026-12-23). Neither fix of N1 stays in shard_map.cc:
  1. `serve`/the leader branch answering not_leader "when its replica does not lead": shard_map's
     only role signal is `leads()` = `RootRecords::leader()`, the copy (`snapshot_.leader`), which is
     exactly what lags. The replica's role is reachable only by `RootRecords::replica()`, blocking and
     "from a thread that is no loop" (membership_root.h:197), never on the home loop. A pre-check
     would also race (deposed between the check and the submit): it narrows the window, never closes it.
  2. "Not proposed" apart from unknown: the distinction exists below and is lost in membership_root.cc.
     consensus refuses a propose NotLeader only before placing it (core.h:1249 at consensus:bc89f1a);
     strata's writer turns NotLeader at its read or its propose into `deposed` -> `forward`, and NotReady
     or Busy into `unavailable`, both "nothing placed" (group/submit.hh at strata:be39b21b).
     membership_root's forward answers `next_step::unavailable` with no reply, and `submit`
     (membership_root.cc:702-714) folds it into `Outcome::failed` beside an unapplied reply and other
     rejections. Then replace_attributes answers unknown (:852-861), and create_index nullopt (:765),
     which shard_map's `reply` turns into a record-less answer, not nullopt: no retry predicate in
     shard_map can see it.
  - Retrying every unknown write in shard_map closes A1 and breaks A2: a placed entry whose leader is
    deposed may still commit; the stamped retry then answers conflict for its own apply, a create the
    record it already made. Not a double apply, but a wrong outcome, which A2 forbids.

- A1's test drafted: `root_write_handoff` (tests/cluster/test_cluster_node.cc, ctest
  cluster_server_root_write_handoff): root_read_handoff's fixture, one replacer of h at the stamp it
  read (applied must name its attributes past the stamp's version, h's group) and one creator of fresh
  paths (its own one-shard record), no unknown, no other. Uncompiled locally (no .deps here); a probe job
  at this unfixed commit builds it and should reproduce N1.


- Option R built: Xapiand:8e650d6f8 (fix), 122a5ffd1 (test callers take CreateAnswer; one of them,
  tests/cluster/test_cluster_parity_placement.cc:98, is outside the file set: see Rulings), 7e4c99d58
  (diagnostics). Pushed.

- Probe 261223-041231-1542d3 at 122a5ffd1: the fix builds; root_read_handoff, view_write_answer,
  shard_map attributes and parity_placement pass. root_write_handoff fails 3 of 5 runs, now with 1-2
  unknowns a run (unfixed: 2-64), no conflicts. So unplaced removed most unknowns but not all. Open
  question: what the remaining ones are. Candidates: (a) an ask from the leaving node to the new leader
  timing out at 2 s (unknown, correct under A2); (b) an applied write whose after-read fails as the lead
  moves (create_index/replace_attributes answer unknown though decided); (c) a stamped read unknown;
  (d) a Group exception (closed when the leaving node drops its replica). The test now prints each
  miss with its latency: probe 261223-041754-dcb933 (root_write_handoff x8 at 7e4c99d58) tells them
  apart. If (a) or (d), the test's expectation is wrong for that window and the lead rules whether A1
  allows a timed-out ask; if (b), the fix is an after-read retry inside create_index/replace_attributes
  (membership_root.cc, beside submit).

