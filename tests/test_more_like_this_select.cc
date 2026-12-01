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

// more_like_this's term selection (mlt::select_terms) against a brute-force tf-idf ranking over the same
// statistics, on random term sets, for each of the selection's bounds (A3).

#include "test_harness.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "more_like_this.h"
#include "msgpack.h"
#include "xapiand_exception.h"

namespace {

struct Lcg {
	std::uint64_t state;
	std::uint32_t next(std::uint32_t bound) {
		state = state * 6364136223846793005ULL + 1442695040888963407ULL;
		return static_cast<std::uint32_t>((state >> 33) % bound);
	}
};

// Every candidate scored by its own loop: tf summed by hand, Lucene's classic idf written out.
std::vector<mlt::Selected> brute_force(const std::vector<mlt::Term>& liked, const std::vector<mlt::Term>& unliked, engine::doccount doc_count, const mlt::Selection& s) {
	std::map<std::pair<std::string, std::string>, std::pair<std::uint64_t, engine::doccount>> all;
	for (const auto& t : liked) {
		all[{t.field, t.term}].first += t.wdf;
		all[{t.field, t.term}].second = t.df;
	}
	std::vector<mlt::Selected> out;
	for (const auto& [key, v] : all) {
		bool unwanted = false;
		for (const auto& u : unliked) {
			unwanted = unwanted || (u.field == key.first && u.term == key.second);
		}
		bool in_fields = s.fields.empty();
		for (const auto& f : s.fields) {
			in_fields = in_fields || f == key.first;
		}
		const auto len = key.second.size();   // the generated terms are ASCII
		if (unwanted || !in_fields || key.second.empty()) { continue; }
		if (len < s.min_word_length || (s.max_word_length && len > s.max_word_length)) { continue; }
		if (v.first < s.min_term_freq || v.second == 0 || v.second < s.min_doc_freq || v.second > s.max_doc_freq) { continue; }
		const double idf = 1.0 + std::log((doc_count + 1.0) / (v.second + 1.0));
		out.push_back({key.first, key.second, static_cast<double>(v.first) * idf});
	}
	std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return std::tie(b.score, a.field, a.term) < std::tie(a.score, b.field, b.term); });
	if (out.size() > s.max_query_terms) { out.resize(s.max_query_terms); }
	return out;
}

std::vector<mlt::Term> random_terms(Lcg& rng, std::size_t n, const std::map<std::pair<std::string, std::string>, engine::doccount>& df) {
	static const char* fields[] = {"Ftitle", "Fbody", "Ktag"};
	std::vector<mlt::Term> out;
	for (std::size_t i = 0; i < n; ++i) {
		mlt::Term t;
		t.field = fields[rng.next(3)];
		t.term = std::string(1 + rng.next(8), static_cast<char>('a' + rng.next(6)));
		t.wdf = rng.next(5);
		const auto it = df.find({t.field, t.term});
		t.df = it == df.end() ? 0 : it->second;
		out.push_back(std::move(t));
	}
	return out;
}

}  // namespace

static void test_select_matches_brute_force() {
	Lcg rng{7};
	for (int round = 0; round < 400; ++round) {
		const engine::doccount doc_count = 1 + rng.next(200);
		std::map<std::pair<std::string, std::string>, engine::doccount> df;
		for (const char* f : {"Ftitle", "Fbody", "Ktag"}) {
			for (int len = 1; len <= 8; ++len) {
				for (char c = 'a'; c < 'g'; ++c) {
					df[{f, std::string(len, c)}] = rng.next(doc_count + 1);
				}
			}
		}
		const auto liked = random_terms(rng, 1 + rng.next(120), df);
		const auto unliked = random_terms(rng, rng.next(6), df);
		mlt::Selection s;
		switch (round % 8) {
			case 0: break;                                           // Elasticsearch's defaults
			case 1: s.min_term_freq = 1; s.min_doc_freq = 1; break;
			case 2: s.max_query_terms = 1 + rng.next(10); s.min_term_freq = 1; s.min_doc_freq = 0; break;
			case 3: s.max_doc_freq = rng.next(doc_count + 1); s.min_term_freq = 1; s.min_doc_freq = 1; break;
			case 4: s.min_word_length = 3; s.max_word_length = 5; s.min_term_freq = 1; s.min_doc_freq = 1; break;
			case 5: s.fields = {"Fbody"}; s.min_term_freq = 1; s.min_doc_freq = 1; break;
			case 6: s.fields = {"Ftitle", "Ktag"}; s.min_term_freq = 3; s.min_doc_freq = 2; break;
			case 7: s.max_query_terms = 1000; s.min_term_freq = 0; s.min_doc_freq = 0; break;
		}
		const auto got = mlt::select_terms(liked, unliked, doc_count, s);
		const auto want = brute_force(liked, unliked, doc_count, s);
		CHECK_TRUE(got == want);
	}
}

// Values by hand: Lucene's classic idf, tf summed over the liked documents, the unliked dropped, the defaults.
static void test_select_values() {
	CHECK_EQ(mlt::idf(9, 99), 1.0 + std::log(100.0 / 10.0));
	std::vector<mlt::Term> liked = {
		{"F", "apple", 1, {}, 5, 0}, {"F", "apple", 2, {}, 5, 0},   // tf 3 over two documents
		{"F", "pear", 2, {}, 50, 0},
		{"F", "fig", 1, {}, 5, 0},                                // tf 1 < min_term_freq 2
		{"F", "kiwi", 4, {}, 4, 0},                               // df 4 < min_doc_freq 5
		{"F", "plum", 9, {}, 7, 0},                               // unliked
	};
	const std::vector<mlt::Term> unliked = {{"F", "plum", 1, {}, 7, 0}};
	const auto got = mlt::select_terms(liked, unliked, 99, mlt::Selection{});
	REQUIRE_EQ(got.size(), 2u);
	CHECK_EQ(got[0].term, "apple");
	CHECK_EQ(got[0].score, 3 * (1.0 + std::log(100.0 / 6.0)));
	CHECK_EQ(got[1].term, "pear");
	CHECK_EQ(got[1].score, 2 * (1.0 + std::log(100.0 / 51.0)));
}

// Elasticsearch's minimum_should_match forms: the default "30%" of 25 terms is 7 (rounded down).
static void test_minimum_should_match() {
	const auto m = [](MsgPack value, std::size_t clauses) {
		return mlt::minimum_should_match(mlt::parse_minimum_should_match(value), clauses);
	};
	CHECK_EQ(mlt::minimum_should_match(mlt::MoreLikeThis{}.minimum_should_match, 25), 7u);
	CHECK_EQ(mlt::minimum_should_match(mlt::MoreLikeThis{}.minimum_should_match, 3), 0u);
	CHECK_EQ(mlt::minimum_should_match(mlt::MoreLikeThis{}.minimum_should_match, 10), 3u);
	CHECK_EQ(m(MsgPack("30%"), 25), 7u);
	CHECK_EQ(m(MsgPack(3), 10), 3u);
	CHECK_EQ(m(MsgPack("3"), 10), 3u);
	CHECK_EQ(m(MsgPack(-2), 10), 8u);
	CHECK_EQ(m(MsgPack("-2"), 10), 8u);
	CHECK_EQ(m(MsgPack("-25%"), 9), 7u);       // 9 * 25 / 100 = 2, all but 2
	CHECK_EQ(m(MsgPack("75%"), 9), 6u);
	CHECK_EQ(m(MsgPack("-25%"), 3), 3u);       // 3 * 25 / 100 = 0 left out: all 3
	CHECK_EQ(m(MsgPack(20), 10), 10u);         // more than there are: all of them
	CHECK_EQ(m(MsgPack(-20), 10), 0u);
	CHECK_EQ(m(MsgPack("250%"), 4), 4u);
	CHECK_EQ(m(MsgPack("100%"), 0), 0u);
	CHECK_THROW(m(MsgPack("thirty"), 10), ClientError);
	CHECK_THROW(m(MsgPack("%"), 10), ClientError);
	CHECK_THROW(m(MsgPack(true), 10), ClientError);
}

// Conditions, as Elasticsearch's Queries.calculateMinShouldMatch: up to the first N all clauses,
// past each N its spec.
static void test_minimum_should_match_conditions() {
	const auto m = [](MsgPack value, std::size_t clauses) {
		return mlt::minimum_should_match(mlt::parse_minimum_should_match(value), clauses);
	};
	CHECK_EQ(m(MsgPack("3<90%"), 3), 3u);      // up to 3: all
	CHECK_EQ(m(MsgPack("3<90%"), 2), 2u);
	CHECK_EQ(m(MsgPack("3<90%"), 4), 3u);      // 4 * 90 / 100 = 3
	CHECK_EQ(m(MsgPack("3<90%"), 10), 9u);
	CHECK_EQ(m(MsgPack("2<-25% 9<-3"), 2), 2u);
	CHECK_EQ(m(MsgPack("2<-25% 9<-3"), 3), 3u);    // 3 - 0
	CHECK_EQ(m(MsgPack("2<-25% 9<-3"), 8), 6u);    // 8 - 2
	CHECK_EQ(m(MsgPack("2<-25% 9<-3"), 9), 7u);    // 9 - 2: the second applies past 9
	CHECK_EQ(m(MsgPack("2<-25% 9<-3"), 10), 7u);   // 10 - 3
	CHECK_EQ(m(MsgPack("2 < -25%  9 <-3"), 10), 7u);  // spaces around '<'
	CHECK_EQ(m(MsgPack("1<-5"), 3), 0u);           // never below zero
	CHECK_EQ(m(MsgPack("1<5"), 3), 3u);            // never above the clauses
	CHECK_THROW(m(MsgPack("3<"), 10), ClientError);
	CHECK_THROW(m(MsgPack("<90%"), 10), ClientError);
	CHECK_THROW(m(MsgPack("3%<90%"), 10), ClientError);
	CHECK_THROW(m(MsgPack("-3<90%"), 10), ClientError);
	CHECK_THROW(m(MsgPack("3<90% 5"), 10), ClientError);
	CHECK_THROW(m(MsgPack("3<<90%"), 10), ClientError);
}

TEST_MAIN(test_select_matches_brute_force, test_select_values, test_minimum_should_match, test_minimum_should_match_conditions)
