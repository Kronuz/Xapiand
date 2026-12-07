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


#include "engine/strata/search.h"

#include <algorithm>               // for std::sort, std::remove_if
#include <cmath>                   // for std::isfinite
#include <cstddef>                 // for std::size_t
#include <cstdint>                 // for std::uint64_t
#include <functional>              // for std::less
#include <limits>                  // for std::numeric_limits
#include <memory>                  // for std::make_unique
#include <optional>                // for std::optional
#include <set>                     // for std::set
#include <span>                    // for std::span
#include <stdexcept>               // for std::invalid_argument, std::exception
#include <string>                  // for std::string
#include <string_view>             // for std::string_view
#include <system_error>            // for std::system_error
#include <unordered_map>           // for std::unordered_map
#include <utility>                 // for std::move
#include <vector>                  // for std::vector

#include "prospect/collapse.hh"    // for prospect::collapse::collapser
#include "prospect/index.hh"       // for prospect::index
#include "prospect/operators.hh"   // for prospect::scale_scorer
#include "prospect/searcher.hh"    // for prospect::term_table
#include "prospect/shards.hh"      // for prospect::multi_snapshot, search

#include "engine/doc_view.h"       // for DocView
#include "engine/error.h"          // for Error, errc
#include "engine/strata/doc_view.h"  // for SegmentDocView
#include "engine/strata/expand.h"  // for expand
#include "engine/strata/viewed.h"  // for Viewed
#include "engine/strata/shard.h"   // for Shard
#include "engine/strata/values.h"  // for values::Slot


namespace engine::strata {

namespace {

namespace p = ::prospect;

// A query nests this deep before it is refused, so a hostile one cannot exhaust the stack.
constexpr int max_depth = 1000;

// Every document of a segment, weighing nothing: the empty term and match_all.
class AllScorer final : public p::scorer {
public:
	explicit AllScorer(p::ordinal_t count) : count_(count) { }

	p::ordinal_t doc() const noexcept override { return doc_; }
	p::ordinal_t next() override { return doc_ = (started_ ? (doc_ == p::no_more_docs ? doc_ : at(doc_ + 1)) : at(0)); }
	p::ordinal_t advance(p::ordinal_t target) override {
		if (started_ && doc_ >= target) { return doc_; }
		return doc_ = at(target);
	}
	std::uint64_t cost() const noexcept override { return count_; }
	double score() override { return 0.0; }
	double max_score(p::ordinal_t, p::ordinal_t) override { return 0.0; }
	p::ordinal_t block_end(p::ordinal_t) override { return p::no_more_docs; }
	double max_score_total() const noexcept override { return 0.0; }
	std::size_t score_terms() const noexcept override { return 1; }
	task::task<std::optional<std::uint64_t>> exact_count(p::slice) override { co_return count_; }
	bool matches_all() const noexcept override { return true; }
	std::unique_ptr<p::scorer> fresh() const override { return std::make_unique<AllScorer>(count_); }

private:
	p::ordinal_t at(p::ordinal_t ord) {
		started_ = true;
		return ord < count_ ? ord : p::no_more_docs;
	}

	p::ordinal_t count_;
	p::ordinal_t doc_ = 0;
	bool started_ = false;
};


// An empty field and term match every document; a field with an empty term is the field's marker.
bool
is_match_all(const QueryNode& node)
{
	return node.field.empty() && node.str.empty();
}


// The terms that act as one operator: a SYNONYM node's, or the terms a wildcard or
// edit-distance node expands to.
struct Group {
	struct Member {
		std::string field;
		std::string term;
		termcount wqf;
	};
	std::vector<Member> members;
	std::optional<p::weight> synonym;   // the weight of the union, for a SYNONYM combiner
};

// Each expanding node's place in the query (engine::expanding_nodes), its first where it appears more than once.
using Ordinals = std::unordered_map<const QueryNode*, std::size_t>;

// What a search works out once over one index and every segment of it then shares, so a document
// weighs the same in all of them: the groups of its nodes. With supplied statistics, the expanding
// nodes take the terms the statistics carry, by their place in the query.
struct Plan {
	std::span<const p::segment_snapshot> segments;
	p::term_table& terms;
	std::unordered_map<const QueryNode*, Group> groups;
	const std::vector<std::vector<engine::FieldTerm>>* expansions = nullptr;
	const Ordinals* ordinals = nullptr;
};

// The engine's statistics as prospect reads them.
p::supplied_statistics
to_supplied(const IndexStatistics& given)
{
	p::supplied_statistics supplied;
	supplied.collection = p::statistics(given.documents, given.total_length);
	for (const auto& [field, by_term] : given.terms) {
		auto& mine = supplied.terms[field];
		for (const auto& [term, figures] : by_term) {
			mine.emplace(term, p::term_statistics{figures.df, figures.cf});
		}
	}
	return supplied;
}

// One index's segments with the term table and plan that weigh them: its own statistics, or the
// ones given for the whole index.
struct Scope {
	std::span<const p::segment_snapshot> segments;
	std::optional<p::supplied_statistics> supplied;
	p::term_table terms;
	Plan plan;

	Scope(std::span<const p::segment_snapshot> segments, const IndexStatistics* given, const Ordinals& ordinals)
		: segments(segments),
		  supplied(given != nullptr ? std::optional<p::supplied_statistics>(to_supplied(*given)) : std::nullopt),
		  terms(segments, supplied ? &*supplied : nullptr),
		  plan{segments, terms, {}, given != nullptr ? &given->expansions : nullptr, &ordinals} { }
	Scope(const Scope&) = delete;
	Scope& operator=(const Scope&) = delete;
};

// The terms of the index a wildcard or edit-distance node matches, sorted, before its limit.
std::vector<engine::FieldTerm>
matched(const QueryNode& node, std::span<const p::segment_snapshot> segments, p::term_table& terms)
{
	QueryNode unlimited = node;
	unlimited.parameter = 0;
	std::vector<engine::FieldTerm> found;
	for (auto& term : expand(unlimited, segments, terms)) {
		found.push_back({std::move(term.field), std::move(term.term)});
	}
	return found;
}

// The terms an expanding node takes: the statistics' when the search was given them, else its own
// expansion over the index under its limit.
std::vector<engine::FieldTerm>
expansion_of(const QueryNode& node, Plan& plan)
{
	if (plan.expansions != nullptr) {
		const auto at = plan.ordinals->find(&node);
		if (at == plan.ordinals->end() || at->second >= plan.expansions->size()) {
			throw Error(errc::invalid, "A search was given statistics without its query's expansions");
		}
		return (*plan.expansions)[at->second];
	}
	return engine::limit_expansion(node, matched(node, plan.segments, plan.terms), [&](const engine::FieldTerm& t) { return plan.terms.df(t.field, t.term); });
}

// What building a query for one segment reads: the segment, and the term table and statistics of
// the index it belongs to, so a weight is the same in all the segments of that index.
struct Builder {
	const p::segment& seg;
	p::term_table& terms;
	Plan& plan;

	const p::inverted_plugin::reader& reader() const { return seg.get<p::inverted_plugin>(); }

	// The term's document frequency over the whole index, its info in this segment and its weight; the key
	// field's terms are looked up as keys.
	std::uint64_t df(const std::string& field, const std::string& term) const { return terms.df(field, term); }
	const p::format::term_info* info(const std::string& field, const std::string& term) const { return terms.info(seg, field, term); }
	p::weight weight_of(const std::string& field, const std::string& term, termcount wqf = 1) const {
		return p::weight::bm25_xapian(terms.stats(), df(field, term), wqf);
	}
};

// The combiner of a group node: how its terms join.
Op
combiner_of(const QueryNode& node)
{
	if (node.kind == QueryKind::combine) {
		return node.op == Op::SYNONYM ? Op::SYNONYM : Op::OR;
	}
	return node.op;
}

// The group of a SYNONYM, wildcard or edit-distance node, worked out on first use.
const Group&
group_of(const QueryNode& node, const Builder& b)
{
	auto& groups = b.plan.groups;
	if (const auto found = groups.find(&node); found != groups.end()) {
		return found->second;
	}
	Group group;
	if (node.kind == QueryKind::combine) {
		for (const auto& sub : node.subqueries) {
			const auto& leaf = *sub.node();
			group.members.push_back({leaf.field, leaf.str, leaf.wqf});
		}
	} else {
		for (auto& expanded : expansion_of(node, b.plan)) {
			group.members.push_back({std::move(expanded.field), std::move(expanded.term), 1});
		}
	}
	if (combiner_of(node) == Op::SYNONYM) {
		std::vector<std::uint64_t> dfs;
		for (const auto& member : group.members) {
			dfs.push_back(b.df(member.field, member.term));
		}
		const auto& stats = b.terms.stats();
		group.synonym = p::weight::bm25_xapian(stats, dfs.empty() ? 0 : p::synonym_df(dfs, stats.doc_count), 1);
	}
	return groups.emplace(&node, std::move(group)).first->second;
}

using Scorer = p::scorer_ptr;

// XOR or MAX of the scorers, which are not null.
Scorer
merge(Op op, std::vector<Scorer> children)
{
	if (children.size() == 1) {
		return std::move(children[0]);
	}
	if (op == Op::XOR) {
		return std::make_unique<p::xor_scorer>(std::move(children));
	}
	return std::make_unique<p::max_scorer>(std::move(children));
}

// op applied to two scorers, with a null scorer matching nothing (AND and OR runs go through nary()).
Scorer
join(Op op, Scorer left, Scorer right)
{
	switch (op) {
		case Op::AND: {
			if (!left || !right) {
				return nullptr;
			}
			std::vector<Scorer> children;
			children.push_back(std::move(left));
			children.push_back(std::move(right));
			return std::make_unique<p::conjunction_scorer>(std::move(children));
		}
		case Op::AND_NOT:
			if (!left || !right) {
				return left;
			}
			return std::make_unique<p::exclusion_scorer>(std::move(left), std::move(right));
		case Op::AND_MAYBE:
			if (!left || !right) {
				return left;
			}
			return std::make_unique<p::required_optional_scorer>(std::move(left), std::move(right));
		case Op::FILTER:
			if (!left || !right) {
				return nullptr;
			}
			return join(Op::AND, std::move(left), std::make_unique<p::scale_scorer>(std::move(right), 0.0));
		case Op::XOR:
		case Op::MAX: {
			if (!left || !right) {
				return left ? std::move(left) : std::move(right);
			}
			std::vector<Scorer> children;
			children.push_back(std::move(left));
			children.push_back(std::move(right));
			return merge(op, std::move(children));
		}
		default:
			throw Error(errc::internal, "A strata search met an operator it does not run");
	}
}

// AND or OR of any number of scorers, with a null scorer matching nothing.
Scorer
nary(Op op, std::vector<Scorer> children)
{
	if (op == Op::AND) {
		for (const auto& child : children) {
			if (!child) {
				return nullptr;
			}
		}
	} else {
		children.erase(std::remove_if(children.begin(), children.end(), [](const Scorer& child) { return !child; }), children.end());
	}
	if (children.empty()) {
		return nullptr;
	}
	if (children.size() == 1) {
		return std::move(children[0]);
	}
	if (op == Op::AND) {
		return std::make_unique<p::conjunction_scorer>(std::move(children));
	}
	return std::make_unique<p::disjunction_scorer>(std::move(children));
}

Scorer build(const Query& query, const Builder& b, int depth);

// Appends the query, or, when `into` is set and it is an OR, the subqueries of that OR (and of the ORs
// inside it), to the list.
void
flatten_or(bool into, const Query& query, std::vector<const Query*>& list, int depth)
{
	const auto* node = query.node();
	if (depth > max_depth) {
		throw Error(errc::syntax, "The query is nested too deeply");
	}
	if (into && node != nullptr && node->kind == QueryKind::combine && node->op == Op::OR && !node->matches_nothing) {
		for (const auto& sub : node->subqueries) {
			flatten_or(true, sub, list, depth + 1);
		}
		return;
	}
	list.push_back(&query);
}

// The scorer of a group node in one segment: its terms joined by the node's combiner.
Scorer
build_group(const QueryNode& node, const Builder& b)
{
	const auto& group = group_of(node, b);
	const Op combiner = combiner_of(node);
	if (combiner == Op::SYNONYM) {
		std::vector<p::format::term_info> infos;
		for (const auto& member : group.members) {
			if (const auto* info = b.info(member.field, member.term)) {
				infos.push_back(*info);
			}
		}
		if (infos.empty()) {
			return nullptr;
		}
		return std::make_unique<p::synonym_scorer>(b.reader(), infos, *group.synonym);
	}
	std::vector<Scorer> children;
	for (const auto& member : group.members) {
		if (const auto* info = b.info(member.field, member.term)) {
			children.push_back(std::make_unique<p::term_scorer>(b.reader(), *info, b.weight_of(member.field, member.term, member.wqf)));
		}
	}
	if (children.empty()) {
		return nullptr;
	}
	if (children.size() == 1) {
		return std::move(children[0]);
	}
	if (combiner == Op::MAX) {
		return std::make_unique<p::max_scorer>(std::move(children));
	}
	return std::make_unique<p::disjunction_scorer>(std::move(children));
}

// The terms a position of a phrase can hold, in this segment: a word, an expansion, or an OR or SYNONYM of those.
void
alternatives_of(const Query& query, const Builder& b, std::vector<Group::Member>& out)
{
	const auto* node = query.node();
	if (node == nullptr) {
		return;
	}
	switch (node->kind) {
		case QueryKind::term:
			out.push_back({node->field, node->str, node->wqf});
			return;
		case QueryKind::wildcard:
		case QueryKind::edit_distance:
			for (const auto& member : group_of(*node, b).members) {
				out.push_back(member);
			}
			return;
		default:
			for (const auto& sub : node->subqueries) {
				alternatives_of(sub, b, out);
			}
	}
}

// A phrase with a position that holds alternatives: the documents where every position is met by one of
// its terms, scored as the positions score alone. Alternatives carry no position of their own, so the
// positions are consecutive.
Scorer
build_alternatives(const QueryNode& node, const Builder& b)
{
	std::vector<p::phrase_slot> slots;
	slots.reserve(node.subqueries.size());
	std::optional<std::string> field;
	for (const auto& sub : node.subqueries) {
		std::vector<Group::Member> members;
		alternatives_of(sub, b, members);
		p::phrase_slot slot;
		for (const auto& member : members) {
			// Positions are per field and document, so a phrase of terms from two fields matches nothing.
			if (!field) {
				field = member.field;
			} else if (member.field != *field) {
				return nullptr;
			}
			if (const auto* info = b.info(member.field, member.term)) {
				const auto same = [&](const p::format::term_info& other) { return other.postings == info->postings && other.positions == info->positions; };
				if (std::none_of(slot.terms.begin(), slot.terms.end(), same)) {
					slot.terms.push_back(*info);
				}
			}
		}
		slot.scorer = build(sub, b, 0);
		if (!slot.scorer || slot.terms.empty()) {
			return nullptr;
		}
		slots.push_back(std::move(slot));
	}
	const std::uint32_t window = node.op == Op::NEAR ? (node.parameter != 0 ? node.parameter : static_cast<std::uint32_t>(slots.size())) : 0;
	return std::make_unique<p::multi_phrase_scorer>(b.reader(), std::move(slots), window);
}

Scorer
build_positional(const QueryNode& node, const Builder& b)
{
	const std::size_t n = node.subqueries.size();
	if (n == 1) {
		return build(node.subqueries[0], b, 0);
	}
	for (const auto& sub : node.subqueries) {
		if (sub.node()->kind != QueryKind::term) {
			return build_alternatives(node, b);
		}
	}
	for (const auto& sub : node.subqueries) {
		// Positions are per field and document, so a phrase of terms from two fields matches nothing.
		if (sub.node()->field != node.subqueries[0].node()->field) {
			return nullptr;
		}
	}
	std::vector<p::format::term_info> infos;
	std::vector<p::weight> weights;
	std::vector<std::uint32_t> offsets;
	infos.reserve(n);
	weights.reserve(n);
	offsets.reserve(n);
	for (const auto& sub : node.subqueries) {
		const auto& leaf = *sub.node();
		const auto* info = b.info(leaf.field, leaf.str);
		if (info == nullptr) {
			return nullptr;
		}
		infos.push_back(*info);
		weights.push_back(b.weight_of(leaf.field, leaf.str, leaf.wqf));
		offsets.push_back(leaf.pos);
	}
	// A PHRASE keeps the terms' positions in the query (gaps where stop words stood); positions
	// that do not rise leave the terms consecutive.
	bool rising = node.op == Op::PHRASE;
	for (std::size_t k = 1; k < n && rising; ++k) {
		rising = offsets[k] > offsets[k - 1];
	}
	for (std::size_t k = n; rising && k-- > 0;) {
		offsets[k] -= offsets[0];
	}
	if (!rising) {
		offsets.clear();
	}
	const std::uint32_t window = node.op == Op::NEAR ? (node.parameter != 0 ? node.parameter : static_cast<std::uint32_t>(n)) : 0;
	return std::make_unique<p::phrase_scorer>(b.reader(), infos, std::move(weights), window, nullptr, std::span<const std::uint64_t>{}, offsets);
}

Scorer
build(const Query& query, const Builder& b, int depth)
{
	if (depth > max_depth) {
		throw Error(errc::syntax, "The query is nested too deeply");
	}
	const auto* node = query.node();
	if (node == nullptr || node->matches_nothing) {
		return nullptr;
	}
	switch (node->kind) {
		case QueryKind::term: {
			if (is_match_all(*node)) {
				return std::make_unique<AllScorer>(b.seg.core().doc_count());
			}
			const auto* info = b.info(node->field, node->str);
			if (info == nullptr) {
				return nullptr;
			}
			return std::make_unique<p::term_scorer>(b.reader(), *info, b.weight_of(node->field, node->str, node->wqf));
		}
		case QueryKind::combine: {
			if (node->op == Op::PHRASE || node->op == Op::NEAR) {
				return build_positional(*node, b);
			}
			if (node->op == Op::SYNONYM) {
				return build_group(*node, b);
			}
			// AND_NOT, AND_MAYBE and FILTER take the first subquery against all the others.
			Scorer result;
			bool first = true;
			std::vector<Scorer> rest;
			// An OR inside a MAX is more subqueries of the MAX, not a sum.
			std::vector<const Query*> flat;
			for (const auto& sub : node->subqueries) {
				flatten_or(node->op == Op::MAX, sub, flat, depth);
			}
			for (const Query* subquery : flat) {
				const Query& sub = *subquery;
				auto scorer = build(sub, b, depth + 1);
				if (first) {
					result = std::move(scorer);
					first = false;
				} else if (node->op == Op::AND || node->op == Op::OR || node->op == Op::XOR || node->op == Op::MAX) {
					rest.push_back(std::move(scorer));
				} else {
					result = join(node->op, std::move(result), std::move(scorer));
				}
			}
			if (node->op == Op::XOR || node->op == Op::MAX) {
				std::vector<Scorer> children;
				if (result) {
					children.push_back(std::move(result));
				}
				for (auto& scorer : rest) {
					if (scorer) {
						children.push_back(std::move(scorer));
					}
				}
				return children.empty() ? nullptr : merge(node->op, std::move(children));
			}
			if (node->op == Op::AND || node->op == Op::OR) {
				std::vector<Scorer> children;
				if (result) {
					children.push_back(std::move(result));
				} else if (node->op == Op::AND) {
					return nullptr;
				}
				for (auto& scorer : rest) {
					if (scorer) {
						children.push_back(std::move(scorer));
					} else if (node->op == Op::AND) {
						return nullptr;
					}
				}
				if (children.empty()) {
					return nullptr;
				}
				if (children.size() == 1) {
					return std::move(children[0]);
				}
				if (node->op == Op::AND) {
					return std::make_unique<p::conjunction_scorer>(std::move(children));
				}
				return std::make_unique<p::disjunction_scorer>(std::move(children));
			}
			return result;
		}
		case QueryKind::append: {
			// Folds a chain of appends left to right, so a long chain costs no stack.
			std::vector<const QueryNode*> chain;
			const Query* base = &query;
			while (base->node() != nullptr && base->node()->kind == QueryKind::append) {
				chain.push_back(base->node());
				base = &base->node()->subqueries[0];
			}
			auto accumulated = build(*base, b, depth + 1);
			// A run of appends with one AND or OR is one n-ary scorer, so a long chain builds (and frees) a
			// flat scorer, not one nested as deep as the chain.
			std::vector<Scorer> run;
			Op run_op = Op::INVALID;
			const auto flush = [&] {
				if (!run.empty()) {
					accumulated = nary(run_op, std::move(run));
					run.clear();
					run_op = Op::INVALID;
				}
			};
			for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
				auto next = build((*it)->subqueries[1], b, depth + 1);
				const Op op = (*it)->op;
				if ((*it)->subqueries[0].empty()) {
					// A query that matches nothing by its structure (a text that analysed to nothing) is skipped,
					// not joined; a term missing from this segment is a different thing and joins as nothing.
					flush();
					accumulated = std::move(next);
				} else if (op == Op::AND || op == Op::OR) {
					if (run_op != op) {
						flush();
						run.push_back(std::move(accumulated));
						run_op = op;
					}
					run.push_back(std::move(next));
				} else {
					flush();
					accumulated = join(op, std::move(accumulated), std::move(next));
				}
			}
			flush();
			return accumulated;
		}
		case QueryKind::scale: {
			auto child = build(node->subqueries[0], b, depth + 1);
			if (!child) {
				return nullptr;
			}
			return std::make_unique<p::scale_scorer>(std::move(child), node->factor);
		}
		case QueryKind::wildcard:
		case QueryKind::edit_distance:
			return build_group(*node, b);
		case QueryKind::source: {
			const auto* column = values::Reader(b.seg).column(node->src->slot());
			if (column == nullptr) {
				return nullptr;
			}
			return std::make_unique<p::source_scorer<values::Slot, PostingSource>>(values::Slot(*column), *node->src);
		}
		default:
			throw Error(errc::internal, "A strata search met a node it does not run");
	}
}


// The shards' views, one snapshot over their segments and a scope per index: what a search and a
// gather read. Filled in place and never moved, since the scopes point into the snapshot.
struct Held {
	std::vector<Shard*> mine;
	std::vector<Viewed> views;
	std::optional<p::multi_snapshot> snapshot;
	std::vector<std::unique_ptr<Scope>> scopes;
	std::unordered_map<const p::segment*, Scope*> scope_of;
	Ordinals ordinals;
	std::uint64_t documents = 0;   // the most a window can return

	Held() = default;
	Held(const Held&) = delete;
	Held& operator=(const Held&) = delete;
};

void
hold(Held& held, std::span<engine::Shard* const> shards, std::span<const std::uint32_t> index_of, std::span<const IndexStatistics> statistics, const Query& source)
{
	// Hold one view of every distinct index, none of which blocks a write, a refresh or another search.
	auto& mine = held.mine;
	mine.reserve(shards.size());
	for (auto* shard : shards) {
		auto* strata = dynamic_cast<Shard*>(shard);
		if (strata == nullptr) {
			throw Error(errc::invalid, "A strata search was given a shard of another engine");
		}
		mine.push_back(strata);
	}
	auto& views = held.views;
	views.reserve(mine.size());
	const auto viewed_of = [&](const Shard* shard) -> const Viewed* {
		for (const auto& viewed : views) {
			if (viewed.identity() == shard->identity()) {
				return &viewed;
			}
		}
		return nullptr;
	};
	for (auto* shard : mine) {
		if (viewed_of(shard) == nullptr) {
			views.push_back(shard->view());
		}
	}
	const auto view_of = [&](const Shard* shard) -> const Viewed& {
		if (const auto* viewed = viewed_of(shard)) {
			return *viewed;
		}
		throw Error(errc::internal, "A strata search lost a viewed shard");
	};

	// One snapshot over the shards' segments, so shard i is the i-th shard asked for (its slot in the docid
	// interleave). Statistics are read per index: the shards of one index share a term table and a plan, and
	// another index's documents do not weigh into them.
	if (!index_of.empty() && index_of.size() != mine.size()) {
		throw Error(errc::invalid, "A strata search was given an index for some of its shards only");
	}
	std::vector<p::shard_input> inputs(mine.size());
	for (std::size_t i = 0; i < mine.size(); ++i) {
		for (const auto& view : view_of(mine[i]).segments()) {
			inputs[i].segments.push_back({view.seg(), view.deleted, view.dead, &view_of(mine[i]).fields()});
			held.documents += view.seg()->core().doc_count();
		}
	}
	held.snapshot.emplace(std::move(inputs));
	const auto& snapshot = *held.snapshot;
	const auto expanding = engine::expanding_nodes(source);
	for (std::size_t k = 0; k < expanding.size(); ++k) {
		held.ordinals.emplace(expanding[k], k);
	}
	const auto all = snapshot.segments();
	std::size_t first = 0;     // the first segment of the index being gathered
	std::size_t seen = 0;      // segments of the shards gathered so far
	for (std::size_t i = 0; i < mine.size(); ++i) {
		seen += snapshot.segments(i).size();
		const bool ends = i + 1 == mine.size() || (!index_of.empty() && index_of[i + 1] != index_of[i]);
		if (!ends) {
			continue;
		}
		const IndexStatistics* given = nullptr;
		if (!statistics.empty()) {
			const std::size_t index = index_of.empty() ? 0 : index_of[i];
			if (index >= statistics.size()) {
				throw Error(errc::invalid, "A search was given statistics for some of its indexes only");
			}
			given = &statistics[index];
			if (given->expansions.size() != expanding.size()) {
				throw Error(errc::invalid, "A search was given statistics without its query's expansions");
			}
		}
		held.scopes.push_back(std::make_unique<Scope>(all.subspan(first, seen - first), given, held.ordinals));
		for (const auto& segment : held.scopes.back()->segments) {
			held.scope_of.emplace(segment.seg, held.scopes.back().get());
		}
		first = seen;
	}
}

// The terms a query weighs by name: every term leaf but match_all's, deduplicated.
std::vector<engine::FieldTerm>
named_terms(const Query& query)
{
	std::set<engine::FieldTerm> names;
	std::vector<const Query*> pending{&query};
	while (!pending.empty()) {
		const auto* node = pending.back()->node();
		pending.pop_back();
		if (node == nullptr) {
			continue;
		}
		if (node->kind == QueryKind::term && !is_match_all(*node)) {
			names.insert({node->field, node->str});
		}
		for (const auto& sub : node->subqueries) {
			pending.push_back(&sub);
		}
	}
	return {names.begin(), names.end()};
}


task::task<std::vector<IndexStatistics>>
gather_held(std::span<engine::Shard* const> shards, const Query& source, std::span<const std::uint32_t> index_of)
{
	std::vector<IndexStatistics> out;
	if (shards.empty()) {
		co_return out;
	}
	Held held;
	hold(held, shards, index_of, {}, source);
	const auto expanding = engine::expanding_nodes(source);
	const auto named = named_terms(source);
	for (const auto& scope : held.scopes) {
		IndexStatistics statistics;
		std::set<engine::FieldTerm> names(named.begin(), named.end());
		std::unordered_map<const QueryNode*, std::vector<engine::FieldTerm>> by_node;
		for (const auto* node : expanding) {
			auto found = by_node.find(node);
			if (found == by_node.end()) {
				auto terms = matched(*node, scope->segments, scope->terms);
				// Past the first `max_expansion` terms (one more under `error`), no term of this share can be kept.
				if (node->parameter != 0 && node->limit != Expansion::most_frequent) {
					const std::size_t cap = std::size_t{node->parameter} + (node->limit == Expansion::error ? 1 : 0);
					if (terms.size() > cap) {
						terms.resize(cap);
					}
				}
				found = by_node.emplace(node, std::move(terms)).first;
			}
			names.insert(found->second.begin(), found->second.end());
			statistics.expansions.push_back(found->second);
		}
		std::vector<p::term_name> term_names;
		term_names.reserve(names.size());
		for (const auto& name : names) {
			term_names.push_back({name.field, name.term});
		}
		const auto gathered = p::gather_statistics(scope->segments, term_names);
		statistics.documents = gathered.collection.doc_count;
		statistics.total_length = gathered.collection.total_length;
		for (const auto& [field, by_term] : gathered.terms) {
			auto& mine = statistics.terms[field];
			for (const auto& [term, figures] : by_term) {
				mine.emplace(term, IndexTermStatistics{figures.df, figures.cf});
			}
		}
		out.push_back(std::move(statistics));
	}
	co_return out;
}

// A match under a collapse: what ranks it, and the id to return.
struct Ranked {
	hitid did;
	double weight;
	std::string key;   // the sorter's key; empty without a sorter
};

// Hits rank by sorter key, then weight (heavier first), then docid in the request's order.
struct RanksAbove {
	bool descending;
	bool operator()(const Ranked& a, const Ranked& b) const {
		if (const int c = a.key.compare(b.key); c != 0) { return c < 0; }
		if (a.weight != b.weight) { return a.weight > b.weight; }
		return descending ? a.did > b.did : a.did < b.did;
	}
};

task::task<SearchResult>
run(std::span<engine::Shard* const> shards, const SearchRequest& request, CallbackGuard& guarded)
{
	const auto& source = request.query->source();
	if (shards.empty() || request.query->empty()) {
		co_return SearchResult{};
	}

	Held held;
	hold(held, shards, request.index_of, request.statistics, source);
	const auto& mine = held.mine;
	const auto& snapshot = *held.snapshot;
	const auto& scope_of = held.scope_of;
	const std::uint64_t documents = held.documents;

	// Collapse keeps `collapse_max` hits per value of the slot, the best ranked; a document without the value never collapses.
	const bool collapse = request.collapse_key != BAD_VALUENO && request.collapse_max != 0;
	const bool descending = request.order == DocidOrder::descending;
	p::collapse::collapser<Ranked, RanksAbove> collapsed(collapse ? request.collapse_max : 1, RanksAbove{descending});

	const std::uint64_t window = static_cast<std::uint64_t>(request.first) + request.maxitems;
	p::search_options options;
	// A window cannot return more than the snapshot holds, so k (which sizes the collector) never exceeds it.
	// A collapse keeps its own hits, so the search is asked for none.
	options.k = collapse ? 0 : static_cast<std::size_t>(std::min({window, documents, std::uint64_t{std::numeric_limits<doccount>::max()}}));
	options.count = true;
	options.order = descending ? p::docid_order::descending : p::docid_order::ascending;
	// The heaviest match, when a key, a spy or a collapse makes the search visit every match (the first hit is then not the heaviest).
	double heaviest = 0;
	if (request.sorter != nullptr && !collapse) {
		options.key = [&](const p::match& m) { return guarded([&] { return request.sorter->key(SegmentDocView(static_cast<docid>(m.did), *m.seg, m.ord)); }); };
	}
	if (request.sorter != nullptr || request.spy != nullptr || collapse) {
		// The spy sees every match once, as it sees the documents the search examines.
		options.visit = [&](const p::match& m) {
			const double weight = m.score();
			heaviest = std::max(heaviest, weight);
			const SegmentDocView view(static_cast<docid>(m.did), *m.seg, m.ord);
			if (request.spy != nullptr) {
				guarded([&] { request.spy->see(view, weight); });
			}
			if (collapse) {
				Ranked ranked{m.docid, weight, request.sorter != nullptr ? guarded([&] { return request.sorter->key(view); }) : std::string()};
				std::string value = view.value(request.collapse_key);
				collapsed.add(std::move(ranked), value.empty() ? std::nullopt : std::optional<std::string>(std::move(value)));
			}
		};
	}
	// The views, the snapshot and the plan are locals of this frame, so they stay pinned across every
	// suspension; the search yields its reactor at window boundaries when it has a budget.
	const auto found = co_await p::search_task(snapshot, [&](const p::segment& seg) {
		auto& scope = *scope_of.at(&seg);
		return build(source, Builder{seg, scope.terms, scope.plan}, 0);
	}, options,
		request.budget != nullptr ? p::slice(*request.budget) : p::slice());

	// Hits with the sort key and collapse value they ranked by, for a merge across batches.
	const auto report = [&](Hit& hit, std::uint64_t id) {
		if (!request.report_keys) {
			return;
		}
		const auto [shard, did] = p::split_docid(id, mine.size());
		for (const auto& snap : snapshot.segments(shard)) {
			if (const auto ord = snap.seg->core().ordinal_of(did)) {
				const SegmentDocView view(static_cast<docid>(did), *snap.seg, *ord);
				if (request.sorter != nullptr) {
					hit.key = guarded([&] { return request.sorter->key(view); });
				}
				if (collapse) {
					hit.value = view.value(request.collapse_key);
				}
				return;
			}
		}
	};

	SearchResult result;
	const double top = options.visit ? heaviest : (found.hits.empty() ? 0.0 : found.hits.front().score);
	result.top = top;
	if (collapse) {
		const auto kept = std::move(collapsed).take();
		result.estimated = static_cast<doccount>(std::min<std::uint64_t>(kept.items.size(), std::numeric_limits<doccount>::max()));
		for (std::size_t i = request.first; i < kept.items.size() && i < window; ++i) {
			const auto& item = kept.items[i].item;
			Hit hit{item.did, item.weight, static_cast<doccount>(i), percent_of(item.weight, top), {}, {}};
			report(hit, item.did);
			result.hits.push_back(std::move(hit));
		}
		co_return result;
	}
	result.estimated = static_cast<doccount>(std::min<std::uint64_t>(found.count.value_or(0), std::numeric_limits<doccount>::max()));
	for (std::size_t i = request.first; i < found.hits.size(); ++i) {
		const auto& found_hit = found.hits[i];
		Hit hit;
		hit.did = found_hit.docid;
		hit.weight = found_hit.score;
		hit.rank = static_cast<doccount>(i);
		hit.percent = percent_of(found_hit.score, top);
		report(hit, found_hit.docid);
		result.hits.push_back(std::move(hit));
	}
	co_return result;
}

}  // namespace


task::task<SearchResult>
search(std::span<engine::Shard* const> shards, const SearchRequest& request)
{
	CallbackGuard guarded;
	try {
		co_return co_await run(shards, request, guarded);
	} catch (const task::cancelled&) {
		throw;   // the request was cancelled at a checkpoint: not a failure of the engine
	} catch (...) {
		rethrow_translated(nullptr, guarded.threw());
	}
}


task::task<std::vector<IndexStatistics>>
gather(std::span<engine::Shard* const> shards, const PreparedQuery& query, std::span<const std::uint32_t> index_of)
{
	try {
		co_return co_await gather_held(shards, query.source(), index_of);
	} catch (const task::cancelled&) {
		throw;
	} catch (...) {
		rethrow_translated();
	}
}

}  // namespace engine::strata
