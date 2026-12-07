#!/usr/bin/env bash
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.

# A mutant of an index's DELETE, and the test that must fail at it (docs/mechanisms/index-delete.md).
# Usage: tests/test_index_delete_mutants.sh NAME   (from the source root, with ./build built)
# Exits as the test does; 126 when the mutant does not apply or does not build. The source is restored on exit.
set -u
name=${1:?mutant name}
root=$PWD

mutate() {   # FILE PERL-SUBSTITUTION GONE-TEXT
	file=$1
	mkdir -p "$root/.scratch/mutant"
	cp "$file" "$root/.scratch/mutant/original"   # restored from the copy: a tree's uncommitted work survives
	trap 'cp "$root/.scratch/mutant/original" "$root/$file"' EXIT
	perl -0pi -e "$2" "$file"
	if grep -qF -- "$3" "$file"; then
		echo "mutant $name not applied"
		exit 126
	fi
}

node_test() {   # CASE
	cmake --build build -j4 --target xapiand_test_index_delete_node >mutant.log 2>&1 || { tail -20 mutant.log; exit 126; }
	mkdir -p .scratch/mutant && cd .scratch/mutant && ../../build/bin/xapiand_test_index_delete_node "$1"
}

unit_test() {   # CASE
	cmake --build build -j4 --target xapiand_test_index_delete >mutant.log 2>&1 || { tail -20 mutant.log; exit 126; }
	mkdir -p .scratch/mutant && cd .scratch/mutant && ../../build/bin/xapiand_test_index_delete "$1"
}

http_test() {
	cmake --build build -j4 --target xapiand >mutant.log 2>&1 || { tail -20 mutant.log; exit 126; }
	mkdir -p .scratch/http && TMPDIR=$PWD/.scratch/http python3 -I tests/test_index_delete_http.py build/bin/xapiand
}

case $name in
	reserved-pool)   # F1: the pool creates a nested strata index
		mutate src/database/pool.cc 's/\t\t\tif \(index_path::reserved\(path\)\) \{\n.*?\n\t\t\t\}\n//s' 'index_path::reserved(path)'
		cmake --build build -j4 --target xapiand_test_index_delete >mutant.log 2>&1 || { tail -20 mutant.log; exit 126; }
		mkdir -p .scratch/mutant && cd .scratch/mutant && ../../build/bin/xapiand_test_index_delete test_a_nested_strata
		;;
	reserved-view)   # F1: the view resolves a nested strata index's write, which saves its settings
		mutate src/server/search_views.cc 's/\t\tif \(index_path::reserved\(path\)\) \{\n.*?\n\t\t\}\n//s' 'index_path::reserved(path)'
		http_test
		;;
	no-gate)         # F2: the delete does not hold its index's gate
		mutate src/database/index_delete.cc 's/auto gate = co_await pool.gates\(\).remove\(path\);/IndexGates::hold gate;/' 'gates().remove(path)'
		node_test test_a_write_during_a_delete_waits_for_it
		;;
	no-recovery)     # F3: a start leaves the pending deletes
		mutate src/database/pool.cc 's/\tfinish_drops\(\);\n\tfinish_index_deletes\(\);\n/\tfinish_drops();\n/' $'\tfinish_index_deletes();'
		node_test test_a_delete_killed_at_each_step
		;;
	schema-epoch)    # F4: a schema load caches what it read before a forget
		mutate src/database/schemas_lru.cc 's/\tif \(epoch_.load\(std::memory_order_acquire\) != epoch\) \{\n\t\treturn unseen;\n\t\}\n//' 'return unseen;'
		node_test test_a_schema_load_across_a_delete_caches_nothing
		;;
	settings-epoch)  # F4: a settings read caches what it read before an invalidation
		mutate src/index_resolver_lru.cc 's/\tif \(epoch_.load\(std::memory_order_acquire\) != epoch\) \{\n\t\treturn;[^\n]*\n\t\}\n//' 'read before an invalidation'
		node_test test_a_settings_load_across_a_delete_caches_nothing
		;;
	no-foreign-gate) # F6: a foreign schema's read or save takes no gate of its index
		mutate src/database/schemas_lru.cc 's/\tif \(!has_db_create_or_open\(flags\) \|\| index_path::internal\(path\)\) \{/\tif (true) {/' '!has_db_create_or_open(flags) ||'
		node_test test_a_foreign_schema_save_during_a_delete_waits_for_it
		;;
	no-backstop)     # F6: the pool creates an index at a path a delete holds
		mutate src/database/pool.cc 's/gates_\.deleting\(index\)/false/' 'gates_.deleting(index)'
		cmake --build build -j4 --target xapiand_test_index_delete >mutant.log 2>&1 || { tail -20 mutant.log; exit 126; }
		mkdir -p .scratch/mutant && cd .scratch/mutant && ../../build/bin/xapiand_test_index_delete test_a_path_being_deleted_is_not_created
		;;
	read-creates)    # F6's class: a HEAD creates the index it reads
		mutate src/server/search_views.cc 's/DB_OPEN\);   \/\/ a read creates no index/DB_CREATE_OR_OPEN);/' 'a read creates no index'
		node_test test_a_read_creates_no_index
		;;
	no-forget)       # round 2: the delete leaves the deleted index's schemas cached
		mutate src/database/index_delete.cc 's/\tXapiandManager::manager\(true\)->schemas->forget\(intent.path\);\n//' 'schemas->forget(intent.path)'
		http_test
		;;
	version-zero)    # round 2: the settings documents are deleted expecting a missing one (the 409)
		mutate src/database/index_delete.cc 's/delete_document\(id, UNKNOWN_REVISION, false\)/delete_document(id, 0, false)/' 'UNKNOWN_REVISION, false'
		http_test
		;;
	raw-fsync)       # delete-intent-sync A1: the intent's bytes synced with a raw fsync, outside the flush mode
		mutate src/database/index_delete.cc 's/io\.order_files_and_directory\(files\);   \/\/ the bytes before the name/(void)::fsync(dynamic_cast<kronuz::journal::detail::PosixFile&>(*file).native_handle());/' 'the bytes before the name'
		unit_test test_the_intent_syncs_under_the_flush_mode
		;;
	sync-after-rename)   # delete-intent-sync F1: the intent renamed before its bytes are ordered
		mutate src/database/index_delete.cc 's/(\t\t\tkronuz::journal::File\* const files\[\] = \{file\.get\(\)\};\n)\t\t\tio\.order_files_and_directory\(files\);[^\n]*\n(\t\t\}\n)\t\tio\.replace\(tmp, name\);\n/$1\t\t\tio.replace(tmp, name);\n\t\t\tio.order_files_and_directory(files);   \/\/ the bytes after the name\n$2/' 'the bytes before the name'
		unit_test test_the_intent_syncs_under_the_flush_mode
		;;
	skip-check)      # delete-intent-sync A2: the reader takes an intent without checking its seal
		mutate src/database/index_delete.cc 's/bytes\.substr\(body\.size\(\)\) != seal\(body\) \|\| //' 'bytes.substr(body.size()) != seal(body)'
		unit_test test_a_torn_intent_is_refused
		;;
	*)
		echo "unknown mutant $name"
		exit 127
		;;
esac
