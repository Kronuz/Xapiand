# consensus-founding-adopt: journal

State: blocked on lead: pin cascade (msg-1338): consensus founding needs journal 9e507b4+
Quest: .campaign/xapiand/quests/consensus-founding-adopt.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Pin consensus f6bc278 -> bc89f1a (newest main; e2f9550 founding, 7c51134 publish by system_error, bc89f1a hellos). Other pins unchanged: journal 811d0ce, reactor 886131b, completion 9289796 (consensus pins newer; Xapiand's declarations win). Head build at journal 811d0ce FAILS: consensus 2d12b22/a875102 (before founding) use journal::Format/judge/Unsupported (journal 42c656b+); asked the lead (msg-1338). Trial (uncommitted): journal 9e507b4, completion c4d6fab, faultlab b07c702.
- identity.cc: make_ca, csr_der, pem_of and found_cluster's own CA/leaf path deleted; found_cluster calls ct::fresh_identity, found_ca("Xapiand cluster", 10 y), found_node(prefix, 1, {}, now + 1 y), certificate_pem/key_pem; publish wraps ct::publish; hex = ct::identity_hex; node_prefix = ct::node_prefix(cluster, "xapiand").
- Probe .scratch/consensus-founding-adopt/probe.{cc,cmake,sh}: builds founding_probe at master, at master's code with head's consensus pin ("pin"), and at head; prints CA and leaf fields (subject, issuer, SANs, KU, EKU, BC, validity relative to start, key, modes); passes when pin == head.

## Next

1. Build at head passes; commit; State ready for review; submit `campaign verify consensus-founding-adopt --for A2` and the probe job (`--ref MASTER=master`); push once.

## Blocked on

Lead, msg-1338: journal 9e507b4 (+completion c4d6fab, faultlab b07c702) in Xapiand's CMakeLists, or a strata pin quest first.
Lead, msg-1337: add docs/mechanisms/cluster-membership.md (cluster-identity.md does not exist) and .scratch/consensus-founding-adopt/** to the file set; rule on the leaf's notBefore backdate (300 s at master, 3600 s at the pin: consensus af5b530, the pin's, joiners too).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Pin bc89f1a, the newest consensus main: carries the quest's Decisions' bc89f1a and 7c51134; no caller of identity.cc's publish catches std::invalid_argument (grep src/cluster), so 7c51134 needs no change.
- cluster::node_prefix and cluster::hex stay as the one place binding the application segment "xapiand" (joins.cc and the tests call them); their bodies are consensus's node_prefix and identity_hex.
- Node 1's leaf keeps the Issuer's default year (found_node until = now + 365 d), so it lives as a joiner's.
