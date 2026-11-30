/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

// Shard::term_statistics: the frequencies prospect's weights read (df, cf), per field, and the document count
// beside them, from one snapshot.

#include "test_harness.h"

#include <optional>
#include <string>
#include <vector>

#include "engine/document.h"
#include "engine/shard.h"
#include "engine/sync.h"
#include "engine_support.h"

namespace {

engine::Document make(std::initializer_list<std::tuple<const char*, const char*, engine::termcount>> terms) {
	engine::Document doc;
	for (const auto& [field, term, wdf] : terms) {
		doc.add_term(doc.field(field), term, wdf);
	}
	return doc;
}

std::vector<engine::TermStatistics> stats_of(engine::Shard& shard, const std::vector<engine::TermName>& names, engine::doccount* doc_count = nullptr) {
	auto result = engine::sync_wait(shard.term_statistics(names));
	if (doc_count != nullptr) {
		*doc_count = result.doc_count;
	}
	return result.terms;
}

}  // namespace

static void test_term_statistics() {
	auto shard = testsupport::scratch_shard("term_statistics");
	auto d1 = make({{"f", "a", 2}, {"f", "b", 1}});
	auto d2 = make({{"f", "a", 3}, {"g", "a", 1}});
	auto d3 = make({{"g", "a", 4}, {"f", "c", 0}});
	testsupport::add_keyed(*shard, d1, "Q1");
	testsupport::add_keyed(*shard, d2, "Q2");
	testsupport::add_keyed(*shard, d3, "Q3");
	engine::sync_wait(shard->commit(engine::Transaction::none));

	engine::doccount doc_count = 0;
	const auto stats = stats_of(*shard, {{"f", "a"}, {"g", "a"}, {"f", "b"}, {"f", "c"}, {"f", "absent"}, {"absent", "a"}}, &doc_count);
	CHECK_EQ(doc_count, 3u);
	REQUIRE_EQ(stats.size(), 6u);
	CHECK_TRUE((stats[0] == engine::TermStatistics{2, 5}));   // a in f: two documents, 2 + 3
	CHECK_TRUE((stats[1] == engine::TermStatistics{2, 5}));   // a in g: 1 + 4; fields are apart
	CHECK_TRUE((stats[2] == engine::TermStatistics{1, 1}));
	CHECK_TRUE((stats[3] == engine::TermStatistics{1, 0}));   // a boolean term counts its document, no frequency
	CHECK_TRUE((stats[4] == engine::TermStatistics{0, 0}));
	CHECK_TRUE((stats[5] == engine::TermStatistics{0, 0}));
	CHECK_TRUE(stats_of(*shard, {}).empty());

	// After an erase the statistics are the new snapshot's: here the erased document is gone from it.
	engine::sync_wait(shard->erase(1, true, std::nullopt));
	const auto after = stats_of(*shard, {{"f", "a"}}, &doc_count);
	REQUIRE_EQ(after.size(), 1u);
	CHECK_EQ(doc_count, 2u);
	CHECK_TRUE((after[0] == engine::TermStatistics{1, 3}));
}

TEST_MAIN(test_term_statistics)
