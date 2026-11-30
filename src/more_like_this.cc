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

#include "more_like_this.h"

#include <algorithm>               // for std::sort, std::find
#include <cmath>                   // for std::log
#include <functional>              // for std::function
#include <limits>                  // for std::numeric_limits
#include <map>                     // for std::map
#include <optional>                // for std::optional
#include <set>                     // for std::set
#include <utility>                 // for std::pair
#include <span>                    // for std::span

#include "database/handler.h"      // for DatabaseHandler
#include "database/schema.h"       // for Schema
#include "repr.hh"                  // for repr
#include "reserved/fields.h"        // for ID_FIELD_NAME
#include "reserved/query_dsl.h"     // for RESERVED_QUERYDSL_*
#include "reserved/schema.h"        // for RESERVED_NAMESPACE
#include "serialize.h"              // for Unserialize::get_field_type
#include "engine/shard.h"          // for engine::TermName
#include "xapiand_exception.h"     // for ClientError, THROW


namespace mlt {

std::vector<Term>
terms_of(const engine::Document& doc, std::size_t max_terms)
{
	std::vector<Term> terms;
	doc.terms([&](std::string_view field, std::string_view term, engine::termcount wdf, std::span<const engine::termpos> positions) {
		if (terms.size() == max_terms) {
			THROW(ClientError, "A document with more than {} terms", max_terms);
		}
		terms.push_back({std::string(field), std::string(term), wdf, {positions.begin(), positions.end()}, 0, 0});
	});
	std::sort(terms.begin(), terms.end(), [](const Term& a, const Term& b) {
		return a.field != b.field ? a.field < b.field : a.term < b.term;
	});
	return terms;
}


task::task<DocumentTerms>
document_terms(DatabaseHandler& handler, std::string_view document_id, std::size_t max_terms)
{
	DocumentTerms result;
	result.terms = terms_of(co_await handler.rebuild_document(document_id), max_terms);
	std::vector<engine::TermName> names;
	names.reserve(result.terms.size());
	for (const auto& term : result.terms) {
		names.push_back({term.field, term.term});
	}
	const auto stats = co_await handler.get_term_statistics(names);
	result.doc_count = stats.doc_count;
	for (std::size_t i = 0; i < result.terms.size() && i < stats.terms.size(); ++i) {
		result.terms[i].df = stats.terms[i].df;
		result.terms[i].cf = stats.terms[i].cf;
	}
	co_return result;
}


double
idf(engine::doccount df, engine::doccount doc_count)
{
	return 1.0 + std::log((static_cast<double>(doc_count) + 1.0) / (static_cast<double>(df) + 1.0));
}


namespace {

// The characters of a UTF-8 term: the bytes that do not continue a sequence.
std::size_t
characters(std::string_view term)
{
	std::size_t count = 0;
	for (const auto c : term) {
		count += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
	}
	return count;
}

}  // namespace


std::vector<Selected>
select_terms(const std::vector<Term>& liked, const std::vector<Term>& unliked, engine::doccount doc_count, const Selection& selection)
{
	std::set<std::pair<std::string_view, std::string_view>> skip;
	for (const auto& term : unliked) {
		skip.emplace(term.field, term.term);
	}
	// The frequencies summed per term over everything liked; the statistics are the index's, one per term.
	std::map<std::pair<std::string_view, std::string_view>, std::pair<std::uint64_t, engine::doccount>> merged;
	for (const auto& term : liked) {
		auto& entry = merged[{term.field, term.term}];
		entry.first += term.wdf;
		entry.second = term.df;
	}
	std::vector<Selected> selected;
	for (const auto& [name, counts] : merged) {
		const auto& [field, term] = name;
		const auto [tf, df] = counts;
		if (!selection.fields.empty() && std::find(selection.fields.begin(), selection.fields.end(), field) == selection.fields.end()) {
			continue;
		}
		if (skip.contains(name) || term.empty()) {
			continue;
		}
		const auto length = characters(term);
		if (length < selection.min_word_length || (selection.max_word_length != 0 && length > selection.max_word_length)) {
			continue;
		}
		if (tf < selection.min_term_freq || df == 0 || df < selection.min_doc_freq || df > selection.max_doc_freq) {
			continue;
		}
		selected.push_back({std::string(field), std::string(term), static_cast<double>(tf) * idf(df, doc_count)});
	}
	std::sort(selected.begin(), selected.end(), [](const Selected& a, const Selected& b) {
		if (a.score != b.score) { return a.score > b.score; }
		return a.field != b.field ? a.field < b.field : a.term < b.term;
	});
	if (selected.size() > selection.max_query_terms) {
		selected.resize(selection.max_query_terms);
	}
	return selected;
}


// A simple form, "3", "-2", "30%" or "-25%"; nothing when `text` is not one.
static std::optional<MinimumShouldMatch::Simple>
parse_simple_minimum(std::string_view text)
{
	MinimumShouldMatch::Simple simple;
	simple.percent = !text.empty() && text.back() == '%';
	if (simple.percent) {
		text.remove_suffix(1);
	}
	const bool negative = !text.empty() && text.front() == '-';
	const auto digits = negative ? text.substr(1) : text;
	if (digits.empty() || digits.size() > 18 || !std::all_of(digits.begin(), digits.end(), [](char c) { return c >= '0' && c <= '9'; })) {
		return std::nullopt;
	}
	simple.value = std::stoll(std::string(digits));
	simple.value = negative ? -simple.value : simple.value;
	return simple;
}


// Conditions "N<spec ...", spaces allowed around '<' (Elasticsearch's Queries.calculateMinShouldMatch).
static bool
parse_minimum_conditions(std::string_view text, MinimumShouldMatch& msm)
{
	std::string spec;
	for (std::size_t i = 0; i < text.size(); ++i) {
		if (text[i] == '<') {
			while (!spec.empty() && spec.back() == ' ') { spec.pop_back(); }
			spec.push_back('<');
			while (i + 1 < text.size() && text[i + 1] == ' ') { ++i; }
		} else {
			spec.push_back(text[i]);
		}
	}
	std::size_t pos = 0;
	while (pos < spec.size()) {
		if (spec[pos] == ' ') { ++pos; continue; }
		const auto end = std::min(spec.find(' ', pos), spec.size());
		const std::string_view part(spec.data() + pos, end - pos);
		pos = end;
		const auto lt = part.find('<');
		if (lt == std::string_view::npos) {
			return false;
		}
		const auto bound = parse_simple_minimum(part.substr(0, lt));
		const auto then = parse_simple_minimum(part.substr(lt + 1));
		if (!bound || bound->percent || bound->value < 0 || !then) {
			return false;
		}
		msm.conditions.emplace_back(bound->value, *then);
	}
	return !msm.conditions.empty();
}


MinimumShouldMatch
parse_minimum_should_match(const MsgPack& value)
{
	MinimumShouldMatch msm;
	if (value.is_integer()) {
		msm.simple = {value.as_i64(), false};
		return msm;
	}
	if (value.is_string()) {
		const auto text = value.str_view();
		if (text.find('<') != std::string_view::npos) {
			if (parse_minimum_conditions(text, msm)) {
				return msm;
			}
		} else if (auto simple = parse_simple_minimum(text)) {
			msm.simple = *simple;
			return msm;
		}
	}
	THROW(ClientError, "{} is an integer, a percentage (\"30%\", \"-2\") or conditions (\"3<90%\"), not {}", RESERVED_QUERYDSL_MINIMUM_SHOULD_MATCH, repr(value.to_string()));
}


static std::int64_t
simple_minimum(const MinimumShouldMatch::Simple& simple, std::int64_t n)
{
	// A share truncates toward zero, as Elasticsearch's does; past 100% it is all of them. A negative
	// spec leaves out that many, even when the share truncates to none ("-25%" of 3 is all 3).
	const auto m = simple.percent ? n * std::clamp<std::int64_t>(simple.value, -100, 100) / 100 : simple.value;
	return simple.value < 0 ? n + m : m;
}


std::size_t
minimum_should_match(const MinimumShouldMatch& msm, std::size_t clauses)
{
	const auto n = static_cast<std::int64_t>(clauses);
	auto m = n;
	if (msm.conditions.empty()) {
		m = simple_minimum(msm.simple, n);
	} else {
		// Up to a condition's N clauses, the previous answer holds (all of them before the first).
		for (const auto& [bound, simple] : msm.conditions) {
			if (n <= bound) {
				break;
			}
			m = std::max<std::int64_t>(simple_minimum(simple, n), 0);
		}
	}
	return static_cast<std::size_t>(std::clamp<std::int64_t>(m, 0, n));
}


engine::Query
or_query(const std::vector<Selected>& selected, std::size_t minimum)
{
	// The engine's OR of at least `minimum` clauses lands with prospect-min-should-match; until then
	// every selected term may match alone.
	(void)minimum;
	std::vector<engine::Query> terms;
	terms.reserve(selected.size());
	for (const auto& term : selected) {
		terms.push_back(engine::Query::term(term.field, term.term));
	}
	return engine::Query::combine(engine::Op::OR, std::move(terms));
}


namespace {

// Whether the schema has the field `path`: each name of it is a field of the one before, or the path
// goes on inside a namespace (any name is a field there).
bool
schema_has(const MsgPack& properties, std::string_view path)
{
	const auto* current = &properties;
	while (!path.empty()) {
		const auto dot = path.find(DB_OFFSPRING_UNION);
		const auto name = path.substr(0, dot);
		path = dot == std::string_view::npos ? std::string_view() : path.substr(dot + 1);
		if (name.starts_with('_')) {
			return true;                                   // a reserved name or an accuracy
		}
		const auto it = current->find(name);
		if (it == current->end()) {
			return false;
		}
		current = &it.value();
		const auto in_namespace = current->find(RESERVED_NAMESPACE);
		if (in_namespace != current->end() && in_namespace.value().is_boolean() && in_namespace.value().boolean()) {
			return true;
		}
	}
	return true;
}

// The engine prefix of the schema's field `path`; a 400 naming `parameter` when no document has it.
std::string
field_prefix(const Schema& schema, const std::string& path, std::string_view parameter)
{
	if (!schema_has(schema.get_schema(), path)) {
		THROW(ClientError, "{} names {}, which no document has", parameter, repr(path));
	}
	return schema.get_data_field(path).first.prefix.field;
}

// The terms liked so far, summed per (field, term) as they are read: positions are not kept (the
// selection needs the frequency and the statistics), and the request is refused the moment the
// distinct terms pass `max`, so nothing past the cap is ever held.
class Liked {
public:
	explicit Liked(std::size_t max) : max_(max) {}

	void add(const engine::Document& doc, const std::function<bool(std::string_view)>& wanted)
	{
		doc.terms([&](std::string_view field, std::string_view term, engine::termcount wdf, std::span<const engine::termpos>) {
			if (!wanted(field)) {
				return;
			}
			key_.first.assign(field);
			key_.second.assign(term);
			auto it = terms_.find(key_);
			if (it == terms_.end()) {
				if (terms_.size() == max_) {
					THROW(ClientError, "The documents and texts liked have more than {} distinct terms", max_);
				}
				it = terms_.emplace(key_, Term{key_.first, key_.second, 0, {}, 0, 0}).first;
			}
			auto& sum = it->second.wdf;
			sum = wdf > std::numeric_limits<engine::termcount>::max() - sum ? std::numeric_limits<engine::termcount>::max() : sum + wdf;
		});
	}

	// The terms, by field then term.
	std::vector<Term> take() &&
	{
		std::vector<Term> terms;
		terms.reserve(terms_.size());
		for (auto& [key, term] : terms_) {
			terms.push_back(std::move(term));
		}
		terms_.clear();
		return terms;
	}

	// The terms, by field then term, with the index's statistics (one lookup per term) and its document count.
	task::task<std::pair<std::vector<Term>, engine::doccount>> with_statistics(DatabaseHandler& handler) &&
	{
		auto terms = std::move(*this).take();
		std::vector<engine::TermName> names;
		names.reserve(terms.size());
		for (const auto& term : terms) {
			names.push_back({term.field, term.term});
		}
		const auto stats = co_await handler.get_term_statistics(names);
		for (std::size_t i = 0; i < terms.size() && i < stats.terms.size(); ++i) {
			terms[i].df = stats.terms[i].df;
			terms[i].cf = stats.terms[i].cf;
		}
		co_return std::pair{std::move(terms), stats.doc_count};
	}

private:
	std::size_t max_;
	std::map<std::pair<std::string, std::string>, Term> terms_;
	std::pair<std::string, std::string> key_;
};

}  // namespace


// The OR of `similar`'s best terms of the top results of `query`; `name` is its parameter's.
static task::task<engine::Query>
expansion_query(DatabaseHandler& handler, const engine::Query& query, const Expansion& similar, std::string_view name, std::size_t max_terms)
{
	if (similar.n_eset > MAX_QUERY_TERMS || similar.n_term > MAX_QUERY_TERMS) {
		THROW(ClientError, "A query may take at most {} terms", MAX_QUERY_TERMS);
	}
	if (similar.n_rset > MAX_QUERY_TERMS) {
		THROW(ClientError, "A query may expand at most {} documents", MAX_QUERY_TERMS);
	}
	// The engine fields the terms may come from: under a named field's prefix, or of a named type.
	std::vector<std::string> prefixes;
	if (!similar.field.empty()) {
		const auto schema = co_await handler.get_schema();
		for (const auto& path : similar.field) {
			prefixes.push_back(field_prefix(*schema, path, std::string(name) + ".field"));
		}
	}
	std::string types;
	for (const auto& type : similar.type) {
		types.push_back(required_spc_t::get_ctype(Unserialize::get_field_type(type)));
	}
	const auto wanted = [&](std::string_view field) {
		if (similar.field.empty() && similar.type.empty()) {
			return true;
		}
		for (const auto& prefix : prefixes) {
			if (field.starts_with(prefix)) {
				return true;
			}
		}
		return !field.empty() && types.find(field.back()) != std::string::npos;
	};

	const auto top = co_await handler.get_mset(query, 0, similar.n_rset);
	Liked liked(max_terms);
	for (const auto& hit : top.hits) {
		liked.add(co_await handler.rebuild_document("&" + std::to_string(hit.did)), wanted);
	}
	auto [terms, doc_count] = co_await std::move(liked).with_statistics(handler);
	Selection selection;
	selection.max_query_terms = std::min(similar.n_eset, similar.n_term);
	selection.min_term_freq = 1;
	selection.min_doc_freq = 1;
	selection.max_doc_freq = static_cast<engine::doccount>(static_cast<double>(doc_count) * EXPANSION_MAX_DOC_FREQ_SHARE);
	co_return or_query(select_terms(terms, {}, doc_count, selection));
}


task::task<engine::Query>
similar_query(DatabaseHandler& handler, engine::Query query, const Similar& similar, std::size_t max_terms)
{
	auto result = query;
	if (similar.nearest) {
		result = co_await expansion_query(handler, query, *similar.nearest, "nearest", max_terms);
	}
	if (similar.fuzzy) {
		auto expansion = co_await expansion_query(handler, query, *similar.fuzzy, "fuzzy", max_terms);
		result = engine::Query::combine(engine::Op::OR, std::move(result), std::move(expansion));
	}
	co_return result;
}


namespace {

// A document id or a text, one or an array of them.
void
read_likes(const MsgPack& value, std::string_view name, std::vector<std::string>& ids, std::vector<std::string>& texts)
{
	const auto one = [&](const MsgPack& item) {
		if (item.is_string()) {
			texts.emplace_back(item.str_view());
		} else if (item.is_map() && item.find(ID_FIELD_NAME) != item.end()) {
			const auto& id = item.at(ID_FIELD_NAME);
			ids.push_back(id.is_string() ? std::string(id.str_view()) : id.to_string());
		} else {
			THROW(ClientError, "{} takes texts and {{\"{}\": id}} objects", name, ID_FIELD_NAME);
		}
	};
	if (value.is_array()) {
		for (const auto& item : value) {
			one(item);
		}
	} else {
		one(value);
	}
}

std::uint64_t
read_count(const MsgPack& value, std::string_view name)
{
	if (!value.is_integer() || value.as_i64() < 0) {
		THROW(ClientError, "{} must be a non-negative integer", name);
	}
	return value.as_u64();
}

}  // namespace


MoreLikeThis
parse_more_like_this(const MsgPack& obj)
{
	if (!obj.is_map()) {
		THROW(ClientError, "{} must be an object", RESERVED_QUERYDSL_MORE_LIKE_THIS);
	}
	MoreLikeThis mlt;
	for (auto it = obj.begin(); it != obj.end(); ++it) {
		const auto key = it->str_view();
		const auto& value = it.value();
		if (key == RESERVED_QUERYDSL_LIKE) {
			read_likes(value, key, mlt.like_ids, mlt.like_texts);
		} else if (key == RESERVED_QUERYDSL_UNLIKE) {
			read_likes(value, key, mlt.unlike_ids, mlt.unlike_texts);
		} else if (key == RESERVED_QUERYDSL_FIELDS) {
			const auto field = [&](const MsgPack& item) {
				if (!item.is_string()) {
					THROW(ClientError, "{} takes field names", key);
				}
				mlt.fields.emplace_back(item.str_view());
			};
			if (value.is_array()) {
				for (const auto& item : value) { field(item); }
			} else {
				field(value);
			}
		} else if (key == RESERVED_QUERYDSL_MAX_QUERY_TERMS) {
			mlt.selection.max_query_terms = read_count(value, key);
			if (mlt.selection.max_query_terms > MAX_QUERY_TERMS) {
				THROW(ClientError, "{} is at most {}", key, MAX_QUERY_TERMS);
			}
		} else if (key == RESERVED_QUERYDSL_MIN_TERM_FREQ) {
			mlt.selection.min_term_freq = static_cast<engine::termcount>(std::min<std::uint64_t>(read_count(value, key), std::numeric_limits<engine::termcount>::max()));
		} else if (key == RESERVED_QUERYDSL_MIN_DOC_FREQ) {
			mlt.selection.min_doc_freq = static_cast<engine::doccount>(std::min<std::uint64_t>(read_count(value, key), std::numeric_limits<engine::doccount>::max()));
		} else if (key == RESERVED_QUERYDSL_MAX_DOC_FREQ) {
			mlt.selection.max_doc_freq = static_cast<engine::doccount>(std::min<std::uint64_t>(read_count(value, key), std::numeric_limits<engine::doccount>::max()));
		} else if (key == RESERVED_QUERYDSL_MIN_WORD_LENGTH) {
			mlt.selection.min_word_length = read_count(value, key);
		} else if (key == RESERVED_QUERYDSL_MAX_WORD_LENGTH) {
			mlt.selection.max_word_length = read_count(value, key);
		} else if (key == RESERVED_QUERYDSL_MINIMUM_SHOULD_MATCH) {
			mlt.minimum_should_match = parse_minimum_should_match(value);
		} else if (key == RESERVED_QUERYDSL_INCLUDE) {
			if (!value.is_boolean()) {
				THROW(ClientError, "{} must be a boolean", key);
			}
			mlt.include = value.as_boolean();
		} else {
			THROW(ClientError, "{} does not take {}", RESERVED_QUERYDSL_MORE_LIKE_THIS, repr(key));
		}
	}
	if (mlt.like_ids.empty() && mlt.like_texts.empty()) {
		THROW(ClientError, "{} needs {}", RESERVED_QUERYDSL_MORE_LIKE_THIS, RESERVED_QUERYDSL_LIKE);
	}
	if ((!mlt.like_texts.empty() || !mlt.unlike_texts.empty()) && mlt.fields.empty()) {
		THROW(ClientError, "{} of a text needs {}", RESERVED_QUERYDSL_MORE_LIKE_THIS, RESERVED_QUERYDSL_FIELDS);
	}
	const auto documents = mlt.like_ids.size() + mlt.like_texts.size() + mlt.unlike_ids.size() + mlt.unlike_texts.size();
	if (documents > MAX_QUERY_TERMS) {
		THROW(ClientError, "{} takes at most {} documents and texts", RESERVED_QUERYDSL_MORE_LIKE_THIS, MAX_QUERY_TERMS);
	}
	return mlt;
}


task::task<engine::Query>
more_like_this_query(DatabaseHandler& handler, const MoreLikeThis& mlt, std::size_t max_terms)
{
	// The engine fields of the named paths: every type a path is indexed as ends its prefix.
	std::vector<std::string> prefixes;
	if (!mlt.fields.empty()) {
		const auto schema = co_await handler.get_schema();
		for (const auto& path : mlt.fields) {
			prefixes.push_back(field_prefix(*schema, path, RESERVED_QUERYDSL_FIELDS));
		}
	}
	const auto wanted = [&](std::string_view field) {
		if (prefixes.empty()) {
			return true;
		}
		for (const auto& prefix : prefixes) {
			// The field's own engine names: its prefix and one type character.
			if (field.size() == prefix.size() + 1 && field.starts_with(prefix)) {
				return true;
			}
		}
		return false;
	};
	const auto gather = [&](const std::vector<std::string>& ids, const std::vector<std::string>& texts, Liked& out) -> task::task<void> {
		for (const auto& id : ids) {
			out.add(co_await handler.rebuild_document(id), wanted);
		}
		for (const auto& text : texts) {
			for (const auto& path : mlt.fields) {
				MsgPack obj;
				obj[path] = text;
				out.add(co_await handler.analyze(obj), wanted);
			}
		}
	};
	Liked liked_terms(max_terms), unliked_terms(max_terms);
	co_await gather(mlt.like_ids, mlt.like_texts, liked_terms);
	co_await gather(mlt.unlike_ids, mlt.unlike_texts, unliked_terms);
	auto [liked, doc_count] = co_await std::move(liked_terms).with_statistics(handler);
	const auto unliked = std::move(unliked_terms).take();   // only names what to skip: no statistics
	const auto selected = select_terms(liked, unliked, doc_count, mlt.selection);
	auto query = or_query(selected, minimum_should_match(mlt.minimum_should_match, selected.size()));
	if (!mlt.include && !mlt.like_ids.empty()) {
		std::vector<engine::Query> keys;
		for (const auto& id : mlt.like_ids) {
			keys.push_back(engine::Query::term(std::string(engine::KEY_FIELD), co_await handler.get_prefixed_term_id(MsgPack(id))));
		}
		query = engine::Query::combine(engine::Op::AND_NOT, std::move(query), engine::Query::combine(engine::Op::OR, std::move(keys)));
	}
	co_return query;
}


namespace {

thread_local const Resolved* current = nullptr;

// The `_more_like_this` nodes under `node`, depth first; the walk is iterative, as nesting is bounded
// by QueryDSL afterwards, not here.
void
find_nodes(const MsgPack& root, std::vector<const MsgPack*>& out)
{
	std::vector<const MsgPack*> stack{&root};
	while (!stack.empty()) {
		const auto* node = stack.back();
		stack.pop_back();
		if (node->is_map()) {
			for (auto it = node->begin(); it != node->end(); ++it) {
				if (it->str_view() == RESERVED_QUERYDSL_MORE_LIKE_THIS) {
					out.push_back(&it.value());
				} else {
					stack.push_back(&it.value());
				}
			}
		} else if (node->is_array()) {
			for (const auto& item : *node) {
				stack.push_back(&item);
			}
		}
	}
}

}  // namespace


Resolved::Scope::Scope(const Resolved& resolved) : previous_(current)
{
	current = &resolved;
}


Resolved::Scope::~Scope()
{
	current = previous_;
}


task::task<void>
resolve(DatabaseHandler& handler, const MsgPack& qdsl, Resolved& out)
{
	std::vector<const MsgPack*> nodes;
	find_nodes(qdsl, nodes);
	for (const auto* node : nodes) {
		out.add(node, co_await more_like_this_query(handler, parse_more_like_this(*node)));
	}
}


engine::Query
resolved(const MsgPack& node)
{
	if (current != nullptr) {
		const auto it = current->queries_.find(&node);
		if (it != current->queries_.end()) {
			return it->second;
		}
	}
	THROW(ClientError, "{} is only read in a search", RESERVED_QUERYDSL_MORE_LIKE_THIS);
}


MsgPack
to_info(const DocumentTerms& terms)
{
	MsgPack info = MsgPack::MAP();
	for (const auto& term : terms.terms) {
		auto& entry = info[term.field][term.term];
		entry["term_freq"] = term.wdf;
		entry["doc_freq"] = term.df;
		entry["ttf"] = term.cf;
		if (!term.positions.empty()) {
			auto& positions = entry["positions"] = MsgPack::ARRAY();
			for (const auto position : term.positions) {
				positions.push_back(position);
			}
		}
	}
	return info;
}

}  // namespace mlt
