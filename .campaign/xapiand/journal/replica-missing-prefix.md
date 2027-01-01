# replica-missing-prefix: journal

State: blocked on lead: C2 is consensus's (a lost Begin that nothing resends, open a quest there); C1 waits on the owner (msg-1)
Quest: .campaign/xapiand/quests/replica-missing-prefix.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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
- So C2: the transport lost one Begin between node1's HostTransport::send (Bulk lane, consensus
  transport/host_transport_send.h:8, whose drops are counted and "Raft resends", host_transport.h:405-408) and
  node3's deliver, and the snapshot channel sends a Begin once and waits for its Accepted
  (consensus snapshot_channel.h:168-171, snapshot-channel.md "Nothing in the channel retransmits"), so only the
  flight's timeout recovers it (core_drive.h:161, Timing::snapshot_timeout 60000, types.h:116). Not Xapiand's:
  groups.cc handed the frame to the transport (the send line), and node3's Groups got nothing for it. The exact
  drop inside the transport (the node3 link's rotation at its admission, 19.246, is the candidate) is consensus's to
  place with its stats. A held-frames draft for groups.cc's wake drop (D6) is kept as
  ~/.scratch/xapiand/replica-missing-prefix/held-transfers-draft.patch, not committed: the one transfer the wake
  dropped (Cancel 8d) cost nothing, and a Begin resent by the channel would cover that site too.

## Next

1. Lead: open the consensus quest for C2 (below) and message its lead; this quest then bumps consensus's pin (A4).
2. After the owner rules C1 and the lead widens the file set: the A2 switch and test, then C1's fix (planned diff
   below). A2's install-delay switch is not needed for C2.

## Blocked on

Lead: A1 names source files and a user-visible contract. The cause (A1 row below) is C1, a default read at a
holder served from whatever its replica applied; C2, the ~60 s install, only makes C1's window outlast the test's
30 s.

Options for C1 (a read at a holder that does not lead):
1. Follower read barrier by default: open with DB_LINEARIZABLE (the existing `read=linearizable`, D4:
   Shard::engine_for_read -> caught_up -> group.read_applied, consensus follower-read.md) unless the client asked
   `read=prefix`; a barrier not reached by the request's bound answers 503 Retry-After "the shard's replica here
   has not caught up". Cost: one small read-index RTT to the leader per follower read; no data moves.
2. Option 1, and a barrier that misses half the deadline forwards the read to the leader (route_write's path with
   read=true), so a replica awaiting an install answers 200 from the leader instead of 503 for the install's length.
3. Keep stale prefix reads by default, refuse only while the replica has not heard the current leader since its
   open or awaits an install. Cheapest, but an acknowledged write can still be missing one heartbeat behind: does
   not meet the quest's "never 404 for an acknowledged write".
Recommendation: 2 (1 alone leaves a 60 s install as 60 s of 503s, and A3 reads for 30 s).

Planned diff (option 2), files to widen:
- src/server/search_views.cc: query_field's read mode tri-state (default, prefix, linearizable; :3440-3460 parse);
  the views that open a cluster index's shard for a read at a holder take DB_LINEARIZABLE by default:
  retrieve_document_view :2614-2618, document_exists_view :981, retrieve_metadata_view :1587/1599,
  info_view :1742/1757, retrieve_database_view :1927, dump_document_view :2160, fan_view's read parts (:1299,
  info :1773, dump_database :2217, check_database :2559).
- src/cluster/search_host.cc:489 (PoolShards): a search's or count's shard reads take the barrier by default too.
- src/database/shard.cc:1674 and src/database/shard_group.cc:1199 `caught_up` (held by deposed-turn-held): the
  barrier's bound from the request (it takes `cancel` only today) and its miss as busy 503 naming the catch-up.
- src/cluster/node.cc:901-913 Node::route: a read the holder's barrier refused goes to the leader once
  (option 2), or the view retries route_write with read=true.
- A2's held step: a test switch in src/cluster/groups.cc:328 (the fetch lane binding), XAPIAND_INSTALL_FETCH_DELAY_MS,
  delaying a learner's install fetches, so a restarted replica awaits its install for as long as the test holds it.
- docs/mechanisms/shard-groups.md "Where the HTTP side routes" (in the set): the read row.
C2 (the ~60 s) is consensus's (A4), for the lead to open there with this finding: an install's Begin lost below
Groups (HostTransport, Bulk lane) is resent by nobody, so the flight waits its whole snapshot_timeout (60 s). Probe
270101-125452-b417a8 round 22: Begin a9 sent 13:18:20.846, never delivered, Cancel 13:19:20.850; the next flight
installs in 80 ms. Options there: 1. the sender resends its Begin until Accepted, each rpc_timeout or heartbeat
(install-request.md already resends its request each heartbeat; a repeated identical Begin is taken,
snapshot_channel.h:238-247); 2. a flight with no Accepted by an election timeout ends early (Unavailable) and
retries; 3. the transport keeps a Bulk data frame across the link's rotation. Recommendation: 1, which also covers
Xapiand's own drop of a transfer frame at a closed group's wake (groups.cc:355-367, D6). Also worth placing there:
which transport step dropped it (stats.dropped per lane at node1, around node3's admission rotation).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] this journal, "A1: the cause" below; repro 270101-104111-2733e9 (round 5 of 18 FAILED, missing [0, 1]), probe 270101-110219-fcd31f (the 404s before each install), probe 270101-125452-b417a8 (C2: round 22 FAILED, the lost Begin's 60 s) |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | CI green at 9576c37dc10e (carried to d9e8aa55f502 across clean merges) |

### A1: the cause

No gap, no skipped entry: node3's replica held nothing of `kept` until its install, and served the reads anyway.

- What node3 held: after the failed round its kept/strata/seg-1.sx is byte-identical to node1's (cmp) and holds
  d0-d19; it arrived by install (manifest-2; node1 and node2 hold manifest-1), written 10:54:32, while node3's
  third life was Ready at 10:53:31.24. node3 never applied a command of kept from the log in any of its three
  lives ("at most 0 bytes" at each close): it stopped before the writes reached it, and later only installed.
- When: node3's restart beside node1 (its third life; in passing rounds the install lands in the second or the
  third life within 1.1 s). The reads of d0 and d1 took 30 s each (`landed` retries until 2xx) and met an empty
  replica; the install came ~61 s after Ready (C2), so d2-d19 read after it.
- C1, the wrong answer: a default (prefix) read at a holder is served in place from whatever the replica applied,
  an empty replica awaiting its install included. src/cluster/node.cc:909-911 (`read && holds` -> in place),
  src/server/search_views.cc:2614-2618 (DB_OPEN, no DB_LINEARIZABLE unless read=linearizable), :2623-2627
  (docid 0 -> write_document_not_found, 404). The probe shows it in passing rounds: 4 of 9 rounds' first read of
  d0 at node3 answered 404 and turned 200 0.03-1.1 s later at the install's rename.
- C2, the window's length: the install to the restarted node3 came ~60 s late in the failing rounds (consensus
  Timing::snapshot_timeout 60000, include/consensus/types.h:116): probe 270101-125452-b417a8 placed it, a Begin
  lost in the transport and never resent (Doing, the probe's entry); not the fetch lane (fetches took 0-1 ms).
- Ruled out: a log gap or an entry applied past one (the segment is the leader's bytes; install moves it whole,
  group-install.md); the hunt row's candidate F2 (the root copy a known pin's admission leaves stale): the replica
  was empty, whatever the root named; a read served from another state than the replica's (the 404s end exactly
  at the install's rename).

The class (one line): a replica answers a read from its applied state without knowing it has caught up with
its group's commit. Its sites, each with its verdict:

| Site | Verdict |
|---|---|
| GET /i/id, retrieve_document_view (search_views.cc:2593, :2614) | in the class: the failure |
| HEAD /i/id, document_exists_view (:973) | in the class: 404 for an acknowledged write |
| index GET (schema, settings), retrieve_metadata_view :1578, retrieve_database_view :1910, routed by the first shard | in the class: a behind holder answers an older schema or settings |
| info_view :1722 (one shard, and fan_view's parts with read=true), dump_document_view :2150, dump_database_view :2191, check_database_view :2543 | in the class: counts, dumps and checks from a behind replica |
| search and count: replica_order asks this node first when it holds the shard (distributed-search.md:26; search_host.cc:489 PoolShards opens DB_OPEN) | in the class: acknowledged documents missing from hits and counts |
| writes' prepares and written reads (written_key, RESTORE slices) at the leader, after its ready point | not in the class: the ready point reads at the leader's barrier (journal-durability.md "The ready point per term") |
| read=linearizable / volatile reads (DB_LINEARIZABLE, shard.cc:1674 caught_up) | not in the class: the follower barrier, bounded by cancel only (no 503 bound: folds into the fix) |
| a reopen's replay (readable() false): stored blobs wait (shard_group.cc:1221) | not in the class for documents: strata's head is at or past them; blobs already wait |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- msg-1 answered: C2 only in this session; C1's files untouched until the owner rules.
- Probe instrumentation lives on a local off-branch commit (probe/replica-missing-prefix-transfers, fa49e5135, a child
  of a8ff14c0d), run with `--commit`: the quest branch carries no probe code.

- Probes run from scratch scripts outside the checkout (probe.py wraps tcp.http_get and lists kept's files every
  20 ms; keep_failed.py keeps only the failing round's root): no test change for a probe.
- 270101-112801-fbaf61 is the same probe forced once more, since 270101-110219-fcd31f passed 18 of 18 (it passed 18 of
  18 too and kept no passing round's logs).
- No groups.cc change for C2: the probe shows the lost frame below Groups; the wake-drop draft stays a scratch patch.
