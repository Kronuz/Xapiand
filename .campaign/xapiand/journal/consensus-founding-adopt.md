# consensus-founding-adopt: journal

State: ready for review (security APPROVE accepted; suite fd17a5 and probe c23be8 passed; CI running)
Quest: .campaign/xapiand/quests/consensus-founding-adopt.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Pin consensus f6bc278 -> bc89f1a (newest main; e2f9550 founding, 7c51134 publish by system_error, bc89f1a hellos). Then, per msg-1, journal 811d0ce -> 9e507b4, completion -> c4d6fab, faultlab -> b07c702; reactor stays 886131b (consensus pins f377566; Xapiand's declaration wins and builds). Head build at journal 811d0ce FAILS: consensus 2d12b22/a875102 (before founding) use journal::Format/judge/Unsupported (journal 42c656b+); asked the lead (msg-1338). Pins moved per msg-1 (f7abf1bc9); master merged. groups.cc:285 reader adapted to consensus 775a356's FetchFile (f9fbe1a10). Local: full build green at head (strata on journal 9e507b4 included); founding tests join, clusters, resolve, root_id, first_token, state_files pass; probe at head prints the expected fields.
- identity.cc: make_ca, csr_der, pem_of and found_cluster's own CA/leaf path deleted; found_cluster calls ct::fresh_identity, found_ca("Xapiand cluster", 10 y), found_node(prefix, 1, {}, now + 1 y), certificate_pem/key_pem; publish wraps ct::publish; hex = ct::identity_hex; node_prefix = ct::node_prefix(cluster, "xapiand").
- Probe .scratch/consensus-founding-adopt/probe.{cc,cmake,sh}: `probe.sh build` (the job's --build) builds founding_probe at master and head, `probe.sh run` founds with each and prints CA and leaf fields (subject, issuer, serial, key, SANs, KU, EKU, BC, SKI/AKI, validity relative to start, file modes); passes when they differ only in the leaf notBefore, -5 min -> -60 min.

## Next

1. Wait on the suite and probe jobs; then CI.

## Blocked on

Nothing (msg-1340 answered: the lead added src/cluster/groups.cc; fixed in f9fbe1a10).

Messages: msg-1 answered: rulings followed (pins journal 9e507b4, completion c4d6fab, faultlab b07c702, consensus bc89f1a in f7abf1bc9; probe checks the leaf notBefore 300 s -> 3600 s as the one change; doc is cluster-membership.md). msg-1337, msg-1338: ruled by the lead in the quest's Decisions.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261222-204552-fd17a5 (the build and suite at the API and pin), and the diff at 3b735eec3: identity.cc's make_ca, csr_der, pem_of and the Issuer round trip gone; found_cluster calls consensus's fresh_identity, found_ca, found_node; publish is transport::publish; consensus pin bc89f1a (CMakeLists.txt:751), with journal 9e507b4, completion c4d6fab, faultlab b07c702 (msg-1) |
| A2 | suite 261222-204552-fd17a5 (build-test at 3b735eec3, pending); probe 261222-204557-c23be8 (master 5836c74f0 vs head, pending; passes only when the one change is the leaf notBefore -5 min -> -60 min) |
| A3 | CI on the pushed branch at 3b735eec3 (pending) |

Other jobs: 261222-204214-aeaf8d (build-test at a51737ab0, superseded by fd17a5) and the deferred --long probe of the three-build version (superseded by c23be8): not cancelled, per the lead's instruction; lead may cancel both.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Pin bc89f1a, the newest consensus main: carries the quest's Decisions' bc89f1a and 7c51134; no caller of identity.cc's publish catches std::invalid_argument (grep src/cluster), so 7c51134 needs no change.
- cluster::node_prefix and cluster::hex stay as the one place binding the application segment "xapiand" (joins.cc and the tests call them); their bodies are consensus's node_prefix and identity_hex.
- groups.cc's reader wraps the serve's bytes with consensus's in_memory: bytes read under serves_mutex_ as before, one copy at read, consensus's helper.
- Probe compares master and head only (a pins-only third build would pass the 30 min cap of a criterion job); af5b530's backdate is read from consensus's sign_leaf: min(3600, life / 12).
- Node 1's leaf keeps the Issuer's default year (found_node until = now + 365 d), so it lives as a joiner's.
