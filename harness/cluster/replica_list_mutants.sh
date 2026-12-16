#!/usr/bin/env bash
# The replica list's mutants (docs/design/shard-group-host/start-store.md, Tests; D192's C2) and D5's (join-leave.md,
# Tests): each breaks one claim, rebuilds the test that proves it and runs it, which must fail. Run from the
# checkout's root after a build of the tests in build-ninja (a job's --build); the source is restored on exit.
# owner-batch-unheld fails under TSan only: BUILD_DIR names a -DTSAN=ON build.
#
#   harness/cluster/replica_list_mutants.sh NAME
set -u
name=${1:?mutant name}
root=$PWD
build=${BUILD_DIR:-build-ninja}

mutated=()
restore() {   # every mutated file back, on exit
	for f in ${mutated[@]+"${mutated[@]}"}; do
		cp "$root/.scratch/mutant/original.${f//\//_}" "$root/$f"
	done
}
trap restore EXIT

mutate() {   # FILE PERL-SUBSTITUTION GONE-TEXT (may span lines); a mutant may mutate several files
	file=$1
	mkdir -p "$root/.scratch/mutant"
	cp "$file" "$root/.scratch/mutant/original.${file//\//_}"
	mutated+=("$file")
	perl -0pi -e "$2" "$file"
	if cmp -s "$file" "$root/.scratch/mutant/original.${file//\//_}" || GONE=$3 perl -0ne 'exit(index($_, $ENV{GONE}) >= 0 ? 0 : 1)' "$file"; then
		echo "mutant $name not applied"
		exit 126
	fi
}

run() {   # TARGET CASE
	cmake --build "$build" -j4 --target "xapiand_$1" >"$root/.scratch/mutant.log" 2>&1 || { grep -m5 -A3 "error:" "$root/.scratch/mutant.log"; tail -5 "$root/.scratch/mutant.log"; exit 126; }
	mkdir -p .scratch/mutant && cd .scratch/mutant && "../../$build/bin/xapiand_$1" "$2"
}

run_ctest() {   # TARGET TEST: through ctest and its timeout, so a hang is ctest's failed test, not a job's deadline
	cmake --build "$build" -j4 --target "xapiand_$1" >"$root/.scratch/mutant.log" 2>&1 || { grep -m5 -A3 "error:" "$root/.scratch/mutant.log"; tail -5 "$root/.scratch/mutant.log"; exit 126; }
	ctest --test-dir "$build" -R "^$2\$" --output-on-failure --timeout 120
}

run_process() {   # CASE: test_cluster_process.py's case through ctest, so a failure is ctest's failed test
	cmake --build "$build" -j4 --target xapiand >"$root/.scratch/mutant.log" 2>&1 || { grep -m5 -A3 "error:" "$root/.scratch/mutant.log"; tail -5 "$root/.scratch/mutant.log"; exit 126; }
	ctest --test-dir "$build" -R "^cluster_process_$1\$" --output-on-failure
}

run_parity() {   # CASE: test_cluster_parity.py's case through ctest
	cmake --build "$build" -j4 --target xapiand >"$root/.scratch/mutant.log" 2>&1 || { grep -m5 -A3 "error:" "$root/.scratch/mutant.log"; tail -5 "$root/.scratch/mutant.log"; exit 126; }
	ctest --test-dir "$build" -R "^cluster_parity_$1\$" --output-on-failure
}

case $name in
	drop-before-commit)         # the cluster delete drops this node's replicas before its tombstone commits (R1)
		mutate src/database/index_delete.cc 's/(\tif \(auto\* server = cluster_of\(path\)\) \{\n)/$1\t\t{ std::vector<std::string> keys; for (const auto& endpoint : co_await XapiandManager::resolve_index_endpoints(Endpoint(path), false)) { keys.push_back(endpoint.path); } co_await drop_here(pool, path, std::move(keys), true, {}); }\n/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		run_parity delete_refused
		;;
	gate-across-ask)            # the coordinator holds its remove gate across the nudges to the holders (R2)
		mutate src/database/index_delete.cc 's/(\t\t\tco_await at\("committed"\);\n)/$1\t\t\tauto held = co_await pool.gates().remove(path);\n/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		run_parity '(delete_twice|delete_writers)'
		;;
	create-resume-no-strata)   # a create's retry over a listed marker (killed past its `put pending`) never makes `strata`
		mutate src/database/pool.cc 's/\t\t\tcreate_index_directory\(\(std::filesystem::path\(path\) \/ "strata"\)\.string\(\), path, directory_ops\);\n(\t\t\tmarker = m;)/$1/' $'directory_ops);\n\t\t\tmarker = m;'
		run test_node kill_at_each_create_step
		;;
	c1-leftover-kept)      # C1: a marker no entry names counts as listed (the found's leftover is kept, not replaced)
		mutate src/database/pool.cc 's/\tif \(!replicas_ \|\| \(!held\.marker && !held\.torn\)\) \{/\tif (true) {/' 'if (!replicas_ || (!held.marker && !held.torn)) {'
		run test_index_delete marker_no_entry
		;;
	c1-leftover-engine)    # C1: an unlisted marker beside an engine directory is replaced as a leftover
		mutate src/database/pool.cc 's/if \(has_engine \|\| \(held\.marker/if ((held.marker/' 'if (has_engine || (held.marker'
		run test_index_delete marker_no_entry
		;;
	c1-put-unwaited)       # C1: the found answers before its `pending` entry is durable
		mutate src/database/pool.cc 's/(ReplicaList::State::pending, path, std::move\(bytes\)\}, )true(\);\n\t\/\/ The engine.s directory last)/${1}false$2/' $'ReplicaList::State::pending, path, std::move(bytes)}, true);\n\t// The engine'
		run test_index_delete power_cut
		;;
	c1-live-before-sync)   # C1: a found's entry turns `live` with its marker's file never synced
		mutate src/database/pool.cc 's/\t\t\tio->open_existing\(GROUP_MARKER\)->sync\(\);\n//' 'io->open_existing(GROUP_MARKER)->sync();'
		run test_index_delete power_cut
		;;
	c1-chain-unsynced)     # C1: the found's made directories' parents are never synced
		mutate src/database/pool.cc 's/\tfor \(const auto& parent : parents\) \{\n\t\tsync_parent\(parent, directory_ops, options\);\n\t\}\n//' $'for (const auto& parent : parents) {\n\t\tsync_parent'
		run test_index_delete power_cut
		;;
	c1-start-erases-lost)  # C1 (L4): a start erases a `pending` entry whose marker a cut lost, not writing it again
		mutate src/database/pool.cc 's/\t\tif \(!marker && e\.state == ReplicaList::State::pending\) \{/\t\tif (false) {/' 'if (!marker && e.state == ReplicaList::State::pending) {'
		run test_index_delete lost_marker
		;;
	c1-record-no-marker)   # L2 format 2: a `pending` put's record leaves its marker's bytes out
		mutate src/database/replica_list.cc 's/\ts \+= e\.path;\n\tput_marker\(s, e\);\n/\ts += e.path;\n/' $'s += e.path;\n\tput_marker(s, e);'
		run test_replica_list pending_entry_carries
		;;
	c1-old-format-read)    # L2: a list of another format is decoded, not refused
		mutate src/database/replica_list.cc 's/\t\tif \(identity != IDENTITY\) \{/\t\tif (false) {/' 'if (identity != IDENTITY) {'
		run test_replica_list pending_entry_carries
		;;
	c1-engine-dir-first)   # C1: the engine's directory is made with the chain, before the entry is listed
		mutate src/database/pool.cc 's/make_index_directory\(path, path, directory_ops\)/make_index_directory((std::filesystem::path(path) \/ "strata").string(), path, directory_ops)/' 'make_index_directory(path, path, directory_ops)'
		run test_index_delete cut_before_the_put
		;;
	lt1-tombstone-first)   # L-T1: a drop writes its tombstone before its `dropping` entry
		mutate src/database/pool.cc 's/(\tif \(replicas_\) \{\n\t\tstd::uint64_t member = 0;.*?\n\t\}\n)(\t\/\/ The marker turns into a tombstone.*?\n\t\}\n)/$2$1/s' $'\t}\n\t// The marker turns into a tombstone'
		run test_index_delete power_cut
		;;
	lt1-erase-first)       # L-T1: a drop's entry is erased before its marker is removed
		mutate src/database/pool.cc 's/(\tif \(drop_step\) \{\n\t\tdrop_step\("files removed"\);\n\t\})/\treplicas_->erase(group);\n$1/; s/\tif \(replicas_\) \{\n\t\treplicas_->erase\(group\);   \/\/ unwaited[^\n]*\n\t\}\n//' 'unwaited: a crash that loses it'
		run test_index_delete killed_at_each_step
		;;
	lt2-reads-markers)     # L-T2: the start reads every entry's marker, `live` ones too
		mutate src/database/pool.cc 's/\t\tif \(e\.state == ReplicaList::State::live\) \{\n\t\t\tstored\.emplace_back/\t\tif (false) {\n\t\t\tstored.emplace_back/' $'\t\tif (e.state == ReplicaList::State::live) {\n\t\t\tstored.emplace_back'
		run test_replica_list million
		;;
	lt2-walks)             # L-T2: the registration walks the data directory instead of reading the list
		mutate src/database/pool.cc 's/\treplicas_->for_each\(\[&\]\(const ReplicaList::Entry& e\) \{\n\t\tconst auto index = std::string\(unsharded_path\(e\.path\)\.first\);\n\t\tif \(e\.state == ReplicaList::State::live && !node_local\(index\)\) \{\n\t\t\tdisk\.push_back\(index\);\n\t\t\}\n\t\}\);/\tfor (auto it = std::filesystem::recursive_directory_iterator("."); it != std::filesystem::recursive_directory_iterator(); ++it) {\n\t\tif (it->is_directory() && std::filesystem::is_directory(it->path() \/ "strata")) {\n\t\t\tdisk.push_back(std::filesystem::relative(it->path(), ".").string());\n\t\t}\n\t}/' 'disk.push_back(index);'
		run test_replica_list million
		;;
	lt3-corruption-skipped)   # L-T3: a damaged list opens as an empty one
		mutate src/database/replica_list.cc 's/\t\} catch \(const jl::Corruption& exc\) \{\n\t\tthrow Damaged\([^\n]*\n/\t} catch (const jl::Corruption&) {\n\t\tchanges_.clear();\n/' 'catch (const jl::Corruption& exc)'
		run test_replica_list torn
		;;
	lt4-skips-merge)       # L-T4: a checkpoint publishes without the changes made while it encoded
		mutate src/database/replica_list.cc 's/\t\t\tif \(!delta\.empty\(\)\) \{/\t\t\tif (false) {/' 'if (!delta.empty()) {'
		run test_replica_list checkpoint_during
		;;
	lt4-drops-tail)        # L-T4: a checkpoint forgets the changes queued while it published
		mutate src/database/replica_list.cc 's/(\t\t\t\t\/\/ What the checkpoint holds leaves the changes[^\n]*\n)\t\t\t\tfor \(const auto& \[group, value\] : now\) \{\n.*?\n\t\t\t\t\}\n/$1\t\t\t\tchanges_.clear();\n/s' 'it->second == value'
		run test_replica_list checkpoint_during
		;;
	owner-batch-unheld)    # The journal's one owner: a batch appends without it, beside a lookup's read (TSan build)
		mutate src/database/replica_list.cc 's/\t\tstd::lock_guard<std::mutex> owner\(journal_mtx_\);\n(\t\tjournal_->append_batch)/$1/' $'owner(journal_mtx_);\n\t\tjournal_->append_batch'
		run test_replica_list reads_beside
		;;
	q7-start-walks)        # Q7 (D193 (1)): the start walks the data directory again; the no-walk check must fail
		mutate src/database/pool.cc 's/(DatabasePool::start_replicas\(\)\n\{\n)/$1\tfor (const auto\& entry : std::filesystem::recursive_directory_iterator(".")) {\n\t\t(void)entry;\n\t}\n/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		grep -qF 'recursive_directory_iterator(".")' src/database/pool.cc || { echo "mutant $name not applied"; exit 126; }
		python3 -I harness/cluster/no_walk_check.py
		;;
	dup-clock-spans-leaders)   # M7: a restart's `duplicate` clock runs on across leader elections
		mutate src/cluster/membership_admission.cc 's/\tif \(since && \(by != from \|\| \(election != 0 && window != 0 && election != window\)\)\) \{\n\t\tsince\.reset\(\);\n\t\}\n//' 'since.reset();'
		run cluster_test_membership retry
		;;
	dup-clock-reverted)    # M7 at Xapiand:d0a7e33b5's parent: one duplicate clock across leader elections
		files="src/cluster/membership_admission.cc src/cluster/membership_admission.h src/cluster/membership_node.cc src/cluster/membership_node.h"
		mkdir -p "$root/.scratch/mutant/reverted"
		for f in $files; do cp "$f" "$root/.scratch/mutant/reverted/${f//\//_}"; done
		trap 'for f in '"$files"'; do cp "$root/.scratch/mutant/reverted/${f//\//_}" "$root/$f"; done' EXIT
		git show d0a7e33b5 -- $files | git apply -R || { echo "mutant $name not applied"; exit 126; }
		run cluster_test_node restart_window
		;;
	replicas-unserved)     # D5: found, replica_join and leave not served
		mutate src/cluster/replica_calls.cc 's/(void serve_replicas\(rpc::Service& service, std::function<ReplicaCalls\*\(\)> calls\) \{\n)/$1\treturn;\n/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		perl -0ne 'exit(/calls\) \{\n\treturn;/ ? 0 : 1)' src/cluster/replica_calls.cc || { echo "mutant $name not applied"; exit 126; }
		run cluster_test_rpc_methods replicas
		;;
	c2-start-stops)        # C2: a start stops at a `live` entry whose directory is gone
		mutate src/database/pool.cc 's/(\t\tif \(e\.state == ReplicaList::State::live\) \{\n)(\t\t\tstored\.emplace_back)/$1\t\t\tif (!marker_io(e.path)) {\n\t\t\t\tthrow std::runtime_error("no directory at " + e.path);\n\t\t\t}\n$2/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		grep -qF 'no directory at' src/database/pool.cc || { echo "mutant $name not applied"; exit 126; }
		run test_index_delete removed_by_hand
		;;
	q8-rebuild-skips-dots)   # Q8 (b): the rebuild's walk skips names starting with `.` (shards, node-local indexes)
		mutate src/database/replica_list.cc 's/if \(\(replica && name == "strata"\) \|\| !entry\.is_directory\(\)\) \{/if ((replica \&\& name == "strata") || name[0] == \x27.\x27 || !entry.is_directory()) {/' 'if ((replica && name == "strata") || !entry.is_directory()) {'
		run test_index_delete rebuild_lists
		;;
	q8-cut-swap-starts)      # Q8 (b): a start after a cut swap makes an empty list instead of refusing
		mutate src/database/pool.cc 's/\t\tif \(fs::exists\(directory \+ "\.old"\)\) \{/\t\tif (false) {/' 'if (fs::exists(directory + ".old")) {'
		run test_index_delete rebuild_lists
		;;
	jt1-next-read-as-removal)   # J-T1: a membership with next_incarnation <= m read as m's removal
		mutate src/database/shard_group.cc 's/\tif \(membership\.next_incarnation <= member\) \{\n\t\treturn false;\n\t\}\n//' 'if (membership.next_incarnation <= member) {'
		run test_index_delete uncommitted_join
		;;
	jt3-leave-by-group)         # J-T3: a leave keyed by its group alone
		mutate src/database/pool.cc 's/if \(!listed \|\| listed->member != member \|\| listed->state == ReplicaList::State::dropping\)/if (!listed || listed->state == ReplicaList::State::dropping)/' 'listed->member != member ||'
		run test_index_delete stale_leave
		;;
	found-lagging-read)         # the founder's table: a record read behind the caller's root index founds
		mutate src/database/pool.cc 's/ \|\| read\.index < root_index\) \{/) {/' '|| read.index < root_index) {'
		run test_index_delete found_writes_nothing
		;;
	found-any-group)            # the founder's table: a record naming another group, or this node no voter, founds
		mutate src/database/pool.cc 's/ \|\| read\.shards\[shard\]\.group != group \|\|\n/ ||\n/' 'read.shards[shard].group != group'
		run test_index_delete found_writes_nothing
		;;
	d5-voters-ignored)          # RFTHARD2: a founder opens with itself alone, not the marker's founding voters
		mutate src/database/shard_group.cc 's/o\.configuration\.voters = marker\.voters;/o.configuration.voters = {marker.member};/' 'o.configuration.voters = marker.voters;'
		run test_index_delete found_writes_nothing
		;;
	d5-founder-unkept)          # the founder's table: a found leaves its group unstored, so no voter's frame opens it
		mutate src/database/pool.cc 's/\t\t\t\tgroups_->keep\(\{\{group, marker\.member\}\}\);[^\n]*\n//' 'groups_->keep({{group, marker.member}});'
		run test_index_delete found_writes_nothing
		;;
	chunk-open-outlives-term)   # a reopened group's first write leaves the commands a crash left open (shard_group.cc)
		mutate src/database/shard_group.cc 's/\tstd::erase_if\(s\.open, \[&\]\(const auto& open\) \{ return chunked_term\(open\.first\) < e\.term; \}\);\n//' 'std::erase_if(s.open, [&](const auto& open) { return chunked_term(open.first) < e.term; });'
		run test_group_chunk_group kill_at_each_crash_point
		;;
	s1-start-unremoved)         # M5 (S1): a start trusts the saved retired nodes on first use until a directory applies
		mutate src/cluster/node.cc 's/\t\tif \(node != options_\.node\)\n\t\t\tpins\.remove\(node\);\n//' 'pins.remove(node);'
		run_process removed
		;;
	s1-apply-known-only)        # M5 (S1): a directory apply removes only the nodes the last directory held
		mutate src/cluster/membership_node.cc 's/for \(const NodeId node : retired\) \{/for (const NodeId node : std::vector<NodeId>{}) {/' 'for (const NodeId node : retired) {'
		run_process removed
		;;
	probe-unheard)              # Reachability: the probe's answer never clears a mark (a restart and a pause both stay marked)
		mutate src/cluster/node.cc 's/const bool answered = !failure \|\| failure->fault == rpc::Fault::status;/const bool answered = false;/' 'const bool answered = !failure'
		run_process '(restarted|paused)'
		;;
	s7-serves-saved)            # S7: the saved `removed` file seeds the retired set a directory answer serves
		mutate src/cluster/membership_node.h 's/(\tstd::uint64_t admission = 0;\n)/$1\tstd::vector<NodeId> retired;\n/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		mutate src/cluster/membership_node.cc 's/(is not host:port"\);\n\t\}\n)\}/$1\tretired_.insert(options_.retired.begin(), options_.retired.end());\n}/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		mutate src/cluster/node.cc 's/(\tm\.admission = admission_;\n)/$1\tm.retired.assign(removed_.begin(), removed_.end());\n/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		run_process saved_removed
		;;
	ready-point-once)           # the ready point per term: a write in a later term the replica leads skips the rerun
		mutate src/database/shard.cc 's/(its ready point runs \(last in term \{\}\)", repr\(to_string\(\)\), lead\.term, ready_term_\);\n\t\}\n)/$1\tif (ready_term_ != 0) {\n\t\tco_return;\n\t}\n/' 'IMPOSSIBLE-TEXT-NEVER-PRESENT'
		perl -0ne 'exit(/lead\.term, ready_term_\);\n\t\}\n\tif \(ready_term_ != 0\) \{\n\t\tco_return;/ ? 0 : 1)' src/database/shard.cc || { echo "mutant $name not applied"; exit 126; }
		run_process ready_term
		;;
	record-founds)              # placed_ as a second source: a write that reads a record founds its voters again
		mutate src/cluster/shard_map.cc 's/if \(owed_\.contains\(index\)\) \{\n\t\t\t\t\t\t   found_all/if (true) {\n\t\t\t\t\t\t   found_all/' 'owed_.contains(index)) {'
		run cluster_test_server placed
		;;
	owed-forgotten)             # a create that left a voter unfounded is placed by its next read, never founded
		mutate src/cluster/shard_map.cc 's/\t\t\t\towed_\.insert\(state->index\);/\t\t\t\t;/' 'owed_.insert(state->index);'
		run_process placement
		;;
	paths-dropped-whole-y)      # the same mutant, against the cached-y row
		mutate src/cluster/shard_map.cc 's/\tif \(whole == Whole::no\) \{\n\t\tif \(change\.paths\.empty\(\)\) \{/\tif (false) {\n\t\tif (change.paths.empty()) {/' $'if (whole == Whole::no) {\n\t\tif (change.paths.empty())'
		run cluster_test_server paths
		;;
	epoch-back-kept)            # path invalidation: a lower epoch's answer naming no path keeps the cache
		mutate src/cluster/shard_map.cc 's/\} else if \(whole != Whole::lead && epoch < epoch_\) \{/} else if (false) {/' 'whole != Whole::lead && epoch < epoch_'
		run cluster_test_server paths
		;;
	ring-no-floor)              # path invalidation: the ring answers paths for an epoch behind its floor
		mutate src/cluster/membership_root.cc 's/if \(last_ == 0 \|\| known < floor_\) \{/if (last_ == 0) {/' 'last_ == 0 || known < floor_'
		run cluster_test_shard_map changes
		;;
	ring-no-paths-bound)        # path invalidation: an answer names every changed path, past PATHS
		mutate src/cluster/membership_root.cc 's/\t\tif \(change\.paths\.size\(\) == PATHS\) \{\n\t\t\treturn \{rpc::RootChange::Whole::paths, \{\}\};\n\t\t\}\n//' 'change.paths.size() == PATHS'
		run cluster_test_shard_map changes
		;;
	record-bypassed)            # R-P2b: a cluster's schema change saved in the receiving node's shard, not the record
		mutate src/database/schemas_lru.cc 's/if \(record\.state != SchemaRecords::Record::State::local\) \{\n\t\tstd::shared_ptr<const MsgPack> wanted/if (false) {\n\t\tstd::shared_ptr<const MsgPack> wanted/' 'if (record.state != SchemaRecords::Record::State::local) {'
		run test_node cluster_schema_change_replaces
		;;
	conflict-as-applied)        # R-P2b row 1: a replace refused at its stamp answers as if it applied (a field lost)
		mutate src/database/schemas_lru.cc 's/co_return std::make_pair\(true, recorded\(index, replaced\.current, epoch\)\);/co_return std::make_pair(false, wanted);/' 'recorded(index, replaced.current, epoch));'
		run test_node concurrent_cluster_schema
		;;
	stale-base-kept)            # a change merged from a base the record moved past is replaced at the new stamp
		mutate src/database/schemas_lru.cc 's/if \(base && \*base && \*base != current/if (false && base && *base != current/' 'if (base && *base && *base != current'
		run test_node read_before_the_record_moved
		;;
	key-without-group)          # the incarnation row: a cached record schema keyed by (path, version) alone
		mutate src/database/schemas_lru.cc 's/key \+= strings::format\("\{\}:\{\}", record\.group, record\.version\);/key += strings::format("{}", record.version);/' 'record.group, record.version);'
		run test_node recreated_index
		;;
	default-link-moved)         # growing from one: the default `.xapiand/indexes` link moves as the link, not the schema
		mutate src/database/schemas_lru.cc 's/if \(!foreign_uri\.empty\(\) && foreign_uri != default_foreign\(path\)\) \{/if (!foreign_uri.empty()) {/' 'foreign_uri != default_foreign(path)) {'
		run test_node metadata_attributes
		;;
	count-only-warned)          # a stale shard count is noticed and its entries removed, the record's count never saved
		mutate src/manager.cc 's/\tco_await index_settings_resolver->resolve_index_settings\(index, true, &follow, false, false, false\);\n//' 'resolve_index_settings(index, true, &follow'
		run test_node stale_shard_count
		;;
	shards-read-twice)          # a routed request reads the shard map again after its resolve
		mutate src/manager.cc 's/(\t\trecorded = co_await cluster_server->shards\(index\);\n)(\t\}\n\tif \(writable && !recorded\.empty\(\)\))/$1$1$2/' $'cluster_server) {\n\t\trecorded = co_await cluster_server->shards(index);\n\t}'
		run_process routing
		;;
	t5-root-at-1)               # T5: the root group at id 1, a shard group's first id (D2)
		mutate src/cluster/groups.h 's/static constexpr GroupId root_group = ~GroupId\(0\);/static constexpr GroupId root_group = 1;/' 'root_group = ~GroupId(0);'
		run_ctest cluster_test_server cluster_server_root_id
		;;
	t6-node-owned-host)         # T6: the journal host ends with its Node, as a Node-owned one did (R75)
		mutate src/cluster/node.cc 's/\tgroups_\.unbind\(\);  \/\/ the groups it hosts stay open; their sends wait for the next transport\n/\tgroups_.unbind();\n\tgroups_.stop();\n/' 'the groups it hosts stay open; their sends wait'
		run_ctest cluster_test_server cluster_server_first_token
		;;
	ready-read-once)            # the open's ready point reads once: a lone voter elected during the read skips it
		mutate src/database/shard_group.cc 's/if \(after\.term == 0 \|\| read == reads\)/if (true)/' 'if (after.term == 0 || read == reads)'
		cmake --build "$build" -j4 --target xapiand_test_pool >"$root/.scratch/mutant.log" 2>&1 || { grep -m5 -A3 "error:" "$root/.scratch/mutant.log"; tail -5 "$root/.scratch/mutant.log"; exit 126; }
		harness/cluster/loaded.sh test_pool id_counter 10 4
		;;
	schemas-unmoved)            # growing from one: the first token opens the port without moving the schemas
		mutate src/cluster/server.cc 's/if \(stamped->record\.attributes == \*attributes\)/if (true)/' 'if (stamped->record.attributes == *attributes)'
		run_process grown_schema
		;;
	put-replaces-record)        # a PUT's schema replaces the record whole: the fields it does not name are lost
		mutate src/database/schemas_lru.cc 's/merged->update\(\*wanted\);/*merged = *wanted;/' 'merged->update(*wanted);'
		run test_node schema_put_keeps
		;;
	rf-unclamped)               # more copies than nodes recorded as asked: the create skips v0.4.0's clamp
		mutate src/cluster/shard_map.cc 's/[\t ]+rf = static_cast<std::uint32_t>\(nodes\);\n//' 'rf = static_cast<std::uint32_t>(nodes);'
		run_ctest cluster_test_server cluster_server_placed
		;;
	*)
		echo "unknown mutant $name"
		exit 127
		;;
esac
