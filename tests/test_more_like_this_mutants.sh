#!/usr/bin/env bash
# test_more_like_this_mutants.sh MUTANT TARGET: applies one mutant of docs/mechanisms/more-like-this.md's
# mechanism to this checkout, builds the test binary TARGET and runs it. Exits 0 only when the test fails (the
# mutant is killed); 1 when it passes or the mutant does not apply or build.
set -u
mutant=$1 target=$2

mutate() {   # mutate FILE OLD NEW: replaces the one OLD line in FILE, or fails
	python3 - "$1" "$2" "$3" <<'PY' || { echo "MUTATION NOT APPLIED: $mutant"; exit 1; }
import sys
path, old, new = sys.argv[1:]
text = open(path).read()
if text.count(old) != 1:
    sys.exit(1)
open(path, "w").write(text.replace(old, new))
PY
}

case $mutant in
	no-positions)   # a document's terms lose their positions
		mutate src/engine/strata/document.cc \
			'		sink(fields_[info.field].name, term_bytes(info), info.wdf, positions);' \
			'		sink(fields_[info.field].name, term_bytes(info), info.wdf, {});' ;;
	keep-version)   # the rebuilt object keeps its stored version
		mutate src/database/handler.cc \
			'	obj.erase(VERSION_FIELD_NAME);
	auto prepared = co_await prepare(document_id_of(obj), UNKNOWN_REVISION, obj, data);' \
			'	auto prepared = co_await prepare(document_id_of(obj), UNKNOWN_REVISION, obj, data);' ;;
	idf)            # the idf without its 1 +
		mutate src/more_like_this.cc \
			'	return 1.0 + std::log((static_cast<double>(doc_count) + 1.0) / (static_cast<double>(df) + 1.0));' \
			'	return std::log((static_cast<double>(doc_count) + 1.0) / (static_cast<double>(df) + 1.0));' ;;
	no-unlike)      # unliked terms are selected too
		mutate src/more_like_this.cc \
			'		if (skip.contains(name) || term.empty()) {' \
			'		if (term.empty()) {' ;;
	no-cap)         # a document past the cap is read whole
		mutate src/more_like_this.cc \
			'		if (terms.size() == max_terms) {' \
			'		if (false) {' ;;
	no-gather-cap)  # the liked terms pass the cap unrefused
		mutate src/more_like_this.cc \
			'				if (terms_.size() == max_) {' \
			'				if (false) {' ;;
	unknown-field-ok)   # a field no document has is taken
		mutate src/more_like_this.cc \
			'	if (!schema_has(schema.get_schema(), path)) {' \
			'	if (false) {' ;;
	fuzzy-is-nearest)   # ?fuzzy drops the query
		mutate src/more_like_this.cc \
			'	auto result = query;' \
			'	auto result = engine::Query();' ;;
	no-nearest-with-fuzzy)   # with ?fuzzy, ?nearest's terms are lost
		mutate src/more_like_this.cc \
			'	if (similar.nearest) {' \
			'	if (similar.nearest && !similar.fuzzy) {' ;;
	no-common-bound)   # ?nearest and ?fuzzy take terms of more than half the documents
		mutate src/more_like_this.cc \
			'	selection.max_doc_freq = static_cast<engine::doccount>(static_cast<double>(doc_count) * EXPANSION_MAX_DOC_FREQ_SHARE);' \
			'	selection.max_doc_freq = std::numeric_limits<engine::doccount>::max();' ;;
	always-include) # the liked documents match too
		mutate src/more_like_this.cc \
			'	if (!mlt.include && !mlt.like_ids.empty()) {' \
			'	if (false) {' ;;
	first-shard-df) # the statistics of one shard only
		mutate src/database/handler.cc \
			'			total.terms[i].df += shard.terms[i].df;' \
			'			total.terms[i].df = shard.terms[i].df;' ;;
	no-cf)          # the collection frequency is lost
		mutate src/engine/strata/shard.cc \
			'			result.terms.push_back({static_cast<doccount>(found.df), found.cf});' \
			'			result.terms.push_back({static_cast<doccount>(found.df), 0});' ;;
	no-info-terms)  # INFO lists no terms
		mutate src/database/handler.cc \
			'	info[mlt::INFO_TERMS] = mlt::to_info(co_await mlt::document_terms(*this, document_id));' \
			'	info[mlt::INFO_TERMS] = MsgPack::MAP();' ;;
	msm-bound-exclusive)   # a condition applies at its own N
		mutate src/more_like_this.cc \
			'			if (n <= bound) {' \
			'			if (n < bound) {' ;;
	msm-negative-truncates)   # "-25%" of 3 leaves none instead of all
		mutate src/more_like_this.cc \
			'	return simple.value < 0 ? n + m : m;' \
			'	return m < 0 ? n + m : m;' ;;
	*) echo "unknown mutant $mutant"; exit 1 ;;
esac

cmake -G Ninja -S . -B build -DFETCHCONTENT_BASE_DIR="$PWD/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTS=ON -DASSERTS=ON -DLTO=OFF >cmake.log 2>&1 || { tail -30 cmake.log; exit 1; }
cmake --build build -j4 --target "$target" >build.log 2>&1 || { grep -E "error:" build.log | head -20; tail -10 build.log; exit 1; }
bin=$(find build -name "$target" -type f -perm -u+x | head -1)
mkdir -p mutant-run && (cd mutant-run && "../$bin") >out.txt 2>&1
rc=$?
tail -40 out.txt
if [ $rc -ne 0 ]; then
	echo "KILLED: $mutant fails $target"
	exit 0
fi
echo "SURVIVED: $mutant passes $target (exit $rc)"
exit 1
