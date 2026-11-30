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

#pragma once

#include <cstddef>                 // for std::size_t
#include <cstdint>                 // for std::uint64_t
#include <limits>                  // for std::numeric_limits
#include <optional>                // for std::optional
#include <string>                  // for std::string
#include <unordered_map>           // for std::unordered_map
#include <string_view>             // for std::string_view
#include <utility>                 // for std::pair
#include <vector>                  // for std::vector

#include "engine/document.h"       // for engine::Document
#include "engine/query.h"          // for engine::Query
#include "engine/types.h"          // for engine::doccount, termcount, termpos
#include "msgpack.h"                // for MsgPack
#include "task.hh"                 // for task::task

class DatabaseHandler;


// A document's terms, recomputed from what is stored for it through the schema, and weighted by the
// index's term statistics: what INFO lists, and what `more_like_this`, `?nearest` and `?fuzzy` select
// from (docs/mechanisms/more-like-this.md). Nothing beyond the stored document is kept (R-P2).
namespace mlt {

// The most terms one document's analysis may give: a document past it is refused with a 400.
inline constexpr std::size_t MAX_DOCUMENT_TERMS = 65536;

struct Term {
	std::string field;
	std::string term;
	engine::termcount wdf = 0;
	std::vector<engine::termpos> positions;
	engine::doccount df = 0;               // documents of the index that hold it
	std::uint64_t cf = 0;                  // its frequency over the index

	bool operator==(const Term&) const = default;
};

struct DocumentTerms {
	engine::doccount doc_count = 0;        // the index's documents, as its relevance weights count them
	std::vector<Term> terms;               // by field, then term
};

// The terms of a built document, by field then term, without statistics. Raises ClientError (a 400)
// past `max_terms`.
std::vector<Term> terms_of(const engine::Document& doc, std::size_t max_terms = MAX_DOCUMENT_TERMS);

// The terms of the stored document `document_id`, with the index's statistics for each.
task::task<DocumentTerms> document_terms(DatabaseHandler& handler, std::string_view document_id, std::size_t max_terms = MAX_DOCUMENT_TERMS);

// The selection of Elasticsearch's more_like_this (Lucene's MoreLikeThis), with its defaults.
struct Selection {
	std::vector<std::string> fields;                  // engine field names; empty: every field
	std::size_t max_query_terms = 25;
	engine::termcount min_term_freq = 2;              // summed over everything liked
	engine::doccount min_doc_freq = 5;
	engine::doccount max_doc_freq = std::numeric_limits<engine::doccount>::max();
	std::size_t min_word_length = 0;                  // in characters
	std::size_t max_word_length = 0;                  // 0: no bound
};

struct Selected {
	std::string field;
	std::string term;
	double score = 0;                                 // tf * idf

	bool operator==(const Selected&) const = default;
};

// The idf more_like_this weighs a term by: Lucene's classic 1 + ln((doc_count + 1) / (df + 1)).
double idf(engine::doccount df, engine::doccount doc_count);

// The best `max_query_terms` terms of `liked` (terms with their summed frequency and their statistics,
// in any order), skipping those of `unliked` and those the selection's bounds drop, by score, then
// field, then term.
std::vector<Selected> select_terms(const std::vector<Term>& liked, const std::vector<Term>& unliked, engine::doccount doc_count, const Selection& selection);

// One expansion of ?nearest or ?fuzzy (alpha.10): the best `n_term` of the `n_eset` best terms of the
// query's top `n_rset` results, from the fields named (a field and everything under it) or of the types
// named (their type characters); none named: every field.
struct Expansion {
	unsigned n_rset = 5;
	unsigned n_eset = 32;
	unsigned n_term = 10;
	std::vector<std::string> field;
	std::vector<std::string> type;
};

// ?nearest and ?fuzzy skip terms in more than this share of the index's documents (Lucene's maxDocFreqPct):
// the idf floors at 1, so such terms would win by frequency alone and match half the index.
inline constexpr double EXPANSION_MAX_DOC_FREQ_SHARE = 0.5;

// ?nearest searches with its expansion instead of the query; ?fuzzy adds its own to that, both
// expanded from the query's own top results, as alpha.10 did.
struct Similar {
	std::optional<Expansion> nearest;
	std::optional<Expansion> fuzzy;
};

// The most terms a query may take from more_like_this, ?nearest or ?fuzzy (max_query_terms, n_eset):
// past it the request is refused with a 400. Elasticsearch's index.max_terms_count, as for a document.
inline constexpr std::size_t MAX_QUERY_TERMS = 65536;

// The query `query` becomes under `similar`. Raises ClientError (a 400) past the caps, and for a field
// no document has; the terms of the top results are merged as they are read, and the request is
// refused the moment their distinct count passes `max_terms`.
task::task<engine::Query> similar_query(DatabaseHandler& handler, engine::Query query, const Similar& similar, std::size_t max_terms = MAX_DOCUMENT_TERMS);

// The query that matches at least `minimum` of the selected terms (0 or 1: any of them).
engine::Query or_query(const std::vector<Selected>& selected, std::size_t minimum = 1);

// Elasticsearch's minimum_should_match: an integer (a count; negative, all but that many), a
// percentage of the clauses rounded down (negative, all but that share), such a number as a string,
// or conditions "N<spec ..." (more than N clauses: spec; up to the first N: all of them); "30%" is
// more_like_this's default. Raises ClientError (a 400) for anything else.
struct MinimumShouldMatch {
	struct Simple {
		std::int64_t value = 30;
		bool percent = true;
	};
	Simple simple;                                          // without conditions
	std::vector<std::pair<std::int64_t, Simple>> conditions;  // (N, spec), in the order given
};
MinimumShouldMatch parse_minimum_should_match(const MsgPack& value);

// The clauses of `clauses` that must match under `msm`, in [0, clauses].
std::size_t minimum_should_match(const MinimumShouldMatch& msm, std::size_t clauses);

// The query DSL's `_more_like_this`, read: what is liked and unliked (document ids, or texts analyzed
// through `fields`), and the selection.
struct MoreLikeThis {
	std::vector<std::string> like_ids, like_texts, unlike_ids, unlike_texts;
	std::vector<std::string> fields;                  // schema field paths; empty: every field of the liked documents
	Selection selection;
	MinimumShouldMatch minimum_should_match;
	bool include = false;                             // the liked documents may match
};

// Reads a `_more_like_this` object. Raises ClientError (a 400) for what it cannot read, a text to like
// without `_fields`, and past MAX_QUERY_TERMS.
MoreLikeThis parse_more_like_this(const MsgPack& obj);

// The query a `_more_like_this` stands for: the OR of its selected terms, without the liked documents
// unless `include`. The terms liked are merged as they are read, and the request is refused the moment
// their distinct count passes `max_terms`.
task::task<engine::Query> more_like_this_query(DatabaseHandler& handler, const MoreLikeThis& mlt, std::size_t max_terms = MAX_DOCUMENT_TERMS);

// The queries the `_more_like_this` nodes of one DSL query stand for. They read documents and
// statistics (tasks) while QueryDSL reads the DSL synchronously, so the handler resolves them first and
// QueryDSL finds each by its node while a Resolved is in scope on its thread (`resolved`).
class Resolved {
public:
	Resolved() = default;
	Resolved(const Resolved&) = delete;
	Resolved& operator=(const Resolved&) = delete;

	bool empty() const noexcept { return queries_.empty(); }
	void add(const MsgPack* node, engine::Query query) { queries_.emplace(node, std::move(query)); }

	// Makes this the set `resolved` reads on this thread until the scope ends.
	class Scope {
	public:
		explicit Scope(const Resolved& resolved);
		~Scope();
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
	private:
		const Resolved* previous_;
	};

private:
	friend engine::Query resolved(const MsgPack& node);
	std::unordered_map<const MsgPack*, engine::Query> queries_;
};

// Resolves every `_more_like_this` node of the DSL query `qdsl` into `out`.
task::task<void> resolve(DatabaseHandler& handler, const MsgPack& qdsl, Resolved& out);

// The query a `_more_like_this` node was resolved to; ClientError when the node was not resolved (the
// DSL read outside a search).
engine::Query resolved(const MsgPack& node);

// The key of INFO's term list.
inline constexpr const char INFO_TERMS[] = "terms";

// INFO's term list, as Elasticsearch's _termvectors gives it: per field, per term, its frequency in the
// document (term_freq), the documents that hold it (doc_freq), its frequency in the index (ttf) and its
// positions (none for a term without them).
MsgPack to_info(const DocumentTerms& terms);

}  // namespace mlt
