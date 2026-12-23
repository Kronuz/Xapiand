# strata-pin-leave-rows: Xapiand on strata main: adopt the root's leave rows in create/delete_namespace

## Outcome

Xapiand pins strata main (at or after strata:faf9d1ba, which carries the leave rows strata:5429984e and compressors 4de3c20) and builds: `membership_root.cc` passes the root group's `command_bound` to `sp::create_namespace` and `sp::delete_namespace`, and `delete_namespace` gets `drop_memberships at_drop`, each shard group's membership read before the drop. The deferred leave-row steps of the cluster quest (docs/design/shard-group-host/reconcile.md) start from this pin.

## Acceptance criteria

- A1 Xapiand builds and its suite passes at the new strata, consensus and journal pins (`campaign verify strata-pin-leave-rows`), CI green on every platform.

## Contracts

Consumes strata's namespace commands (create/delete_namespace, leave rows). After one-delete, which holds membership_root.* until it lands.

## Decisions

- Lead, 2026-12-22 (contributor's Blocked on 3 and 4): this quest is the pin only. (3) It lands strata's own consensus f6bc278 and journal 811d0ce; consensus 008482d/e2f9550 with src/cluster/groups.cc's FetchFile line stays consensus-founding-adopt's. (4) A2-A4 move to the cluster quest's step 4: no `delete_namespace` call is left after one-delete (Xapiand:8cd01178b), and at_drop comes from D7's drop entry through each shard group (option a; b misses repairs, c is refused by strata D2). held_learner follows strata:f7b035b4 (exit 0 at once at the new pin in every run; 75 at master, 12d956). test_pool follows strata:74963c89 (the volume goes at the next write's checkpoint; an idle checkpoint publishes no bundle). docs/mechanisms/journal-durability.md added to the set for its :395 line.
- Lead, 2026-12-22 (suite at the new strata, c26eba: 2 of 246 failed): both of the contributor's diagnoses accepted. (1) strata:74963c89 unlinks a retired file one checkpoint past the one covering it (a durability fix): ShardEndpoint::commit_group keeps the shard modified until a second checkpoint covers the free (`freed_checkpointed_`), and test_pool's two cases commit twice. (2) strata:f7b035b4 makes a closing group never wait on a peer: cluster_root_close_held_learner now expects node1 to exit 0 at once and no left-close line; RootRecords::close's deadline still bounds a close, and cluster_server_close_home_late keeps it covered. Files added: src/database/shard.cc, shard.h, tests/test_pool.cc, tests/cluster/test_root_close.py.
- Lead, 2026-12-21: opened from one-zstd's probe (strata faf9d1ba fails only at membership_root.cc:724 and :740). one-zstd keeps strata at 85c64fb and moves Xapiand's compressors declaration alone.

- Lead, 2026-12-21: this pin commit also moves consensus to 008482d (or later on consensus main) with the journal, completion and reactor pins it needs (consensus 008482d needs a journal newer than a2f10bf), so strata, consensus and journal move once; cert-renewal builds on it. After root-close-deadline (membership_root.*) and one-zstd (CMakeLists.txt).

## May land early

Nothing: the pin and its adoption land together.
