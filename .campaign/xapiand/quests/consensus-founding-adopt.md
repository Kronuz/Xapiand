# consensus-founding-adopt: Xapiand founds its cluster with consensus's founding API (Detent C2)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-founding-adopt`.

## Outcome

Xapiand's cluster founding calls consensus's public founding API (include/consensus/transport/founding.h, from Detent quest consensus-founding: found_ca, found_node, the SPIFFE prefix builder and publish) instead of its own copies in src/cluster/identity.cc (:232-273, :357-389), which are deleted. Xapiand's consensus pin moves to the commit that ships it. The CA's and the leaf's fields are equal before and after, and Xapiand's founding tests are unchanged. Detent's design: Detent:62d011b4, docs/design/quickstart-zero-config.md, Changes row C2 and 'Shared with Xapiand'; Detent's release (its D239) waits on this.

## Acceptance criteria

- A1 identity.cc's founding copies are gone; Xapiand calls consensus's founding API; the consensus pin in CMakeLists.txt names the consensus commit that ships it.
- A2 The founding tests pass unchanged (the suite, a job), and a probe job compares the founded CA's and leaf's fields (subject, SANs, key usage, validity, SPIFFE URI) before (at master) and after: equal, except the leaf's notBefore backdate (300 s at master, 3600 s at the pin, consensus:af5b530, as joiners get it), which the probe prints and checks as exactly that change.
- A3 [ci] CI green on every platform at the landed commit.

## Contracts

Consumes consensus:founding (Detent's consensus-founding).

## Decisions

- Lead, 2026-12-22 (msg-1338, msg-1337): the pins move in this quest: journal 811d0ce -> 9e507b4 (28 commits on), completion -> c4d6fab, faultlab -> b07c702, with consensus at bc89f1a; the suite and CI at the head decide, strata building against journal 9e507b4 included (Xapiand's declaration wins over strata's 811d0ce). If strata does not build, a strata pin quest goes first. The leaf's notBefore backdate becomes consensus's 3600 s (af5b530), the same as joiners at the pin; A2 checks it as the one field change. The doc is docs/mechanisms/cluster-membership.md (cluster-identity.md does not exist).
- Lead, 2026-12-22 (msg-1329, Detent's lead): from consensus:bc89f1a (hunt-hello-refusal), a hello's magic is judged on arrival, so a later major's shorter hello is refused by name at once; on disjoint wire ranges the Links acceptor answers one refusing DTHL0003 before closing, so the dialer raises WireVersionRefused and counts version_refused (D247). Admitted hellos' bytes are unchanged. The pin move that takes it brings this behavior; no Xapiand caller change.
- Lead, 2026-12-22 (msg-1322, Detent's lead): from consensus:7c51134 (hunt-publish-empty-list), transport `publish` refuses an empty list and bad or repeated names with std::system_error (EINVAL) before any write; before, an empty list crashed and a bad name threw std::invalid_argument. Callers of publish catch std::system_error only.
- Lead, 2026-12-22: consensus-founding landed at consensus:e2f9550 (msg-1307), which contains 008482d and pins journal 9e507b4 while Xapiand pins journal a2f10bf (strata 7c6f95e2's pin): the consensus move needs the journal move strata-pin-leave-rows brings, so this quest starts after it lands. cert-renewal (identity.*) starts after this one. Detent's lead: join_detail keeps using-declarations for publish/IdentityFile, which membership_root.cc:1030-1031 use; renaming those two lines is optional.
- Lead, 2026-12-21: planned at Detent's lead's request (msg-1302); after detent:consensus-founding. The security review covers the moved certificate code's call sites only; the library code is reviewed in Detent's quest.

## May land early

None.

## Tasks

None: one contributor (maintenance, economical, medium).
