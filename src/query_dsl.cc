/*
* Copyright © 2026 Germán Méndez Bravo (Kronuz)
* Copyright (c) 2015-2019 Dubalu LLC
*
* Permission is hereby granted, free of charge, to any person obtaining a copy
* of this software and associated documentation files (the "Software"), to
* deal in the Software without restriction, including without limitation the
* rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
* sell copies of the Software, and to permit persons to whom the Software is
* furnished to do so, subject to the following conditions:
*
* The above copyright notice and this permission notice shall be included in
* all copies or substantial portions of the Software.
*
* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
* IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
* FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
* AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
* LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
* FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
* IN THE SOFTWARE.
*/

#include "query_dsl.h"

#include <algorithm>                              // for std::max
#include <cassert>                                // for assert
#include <cmath>                                  // for std::isnan
#include <limits>                                  // for std::numeric_limits
#include <strings.h>                              // for strncasecmp
#include <utility>
#include <vector>

#include "BooleanParser.h"          // for BooleanTree
#include "LexicalException.h"       // for LexicalException
#include "SyntacticException.h"     // for SyntacticException
#include "cast.h"                                 // for Cast
#include "database/utils.h"                       // for field_name
#include "engine/query.h"                         // for engine::Query
#include "engine/text.h"                          // for engine::parse_text, engine::TextConfig
#include "exception_engine.h"                     // for QueryParserError, TermsOnlyRangeError
#include "xapiand_exception.h"                            // for THROW, QueryDslError
#include "more_like_this.h"                                // for mlt::resolved
#include "field_parser.h"                         // for FieldParser
#include "geospatial/geospatial.h"                // for GeoSpatial
#include "hashes.hh"                              // for fnv1ah32
#include "itertools.hh"                           // for iterator::map, iterator::chain
#include "log.h"                                  // for L_CALL, L
#include "math.hh"                          // for modulus
#include "multivalue/generate_terms.h"            // for GenerateTerms
#include "multivalue/geospatialrange.h"           // for GeoSpatialRange
#include "multivalue/range.h"                     // for MultipleValueRange
#include "repr.hh"                                // for repr
#include "reserved/query_dsl.h"                   // for RESERVED_QUERYDSL_*
#include "reserved/types.h"                       // for RESERVED_POSITIVE,...
#include "serialize.h"                            // for MsgPack, get_range_type...
#include "datetime_msgpack.h"          // for the Datetime MsgPack overloads
#include "xapiand_strings.hh"                             // for strings::startswith

#define L_QUERY L_NOTHING


// #undef L_DEBUG
// #define L_DEBUG L_GREY
// #undef L_CALL
// #define L_CALL L_STACKED_DIM_GREY
// #undef L_QUERY
// #define L_QUERY L_ORANGE


// A domain-specific language (DSL) for query


#define DEFAULT_WILDCARD_MAX_EXPANSION 0
#define DEFAULT_PARTIAL_MAX_EXPANSION 50
#define DEFAULT_FUZZY_MAX_EXPANSION 0
#define DEFAULT_FUZZY_EDIT_DISTANCE 2


inline std::string readable_query_parser_flags(int flags) {
	std::vector<std::string> values;
	if ((flags & engine::text::BOOLEAN) == engine::text::BOOLEAN) values.push_back("FLAG_BOOLEAN");
	if ((flags & engine::text::PHRASE) == engine::text::PHRASE) values.push_back("FLAG_PHRASE");
	if ((flags & engine::text::LOVEHATE) == engine::text::LOVEHATE) values.push_back("FLAG_LOVEHATE");
	if ((flags & engine::text::WILDCARD) == engine::text::WILDCARD) values.push_back("FLAG_WILDCARD");
	if ((flags & engine::text::PARTIAL) == engine::text::PARTIAL) values.push_back("FLAG_PARTIAL");
	if ((flags & engine::text::CJK_NGRAM) == engine::text::CJK_NGRAM) values.push_back("FLAG_CJK_NGRAM");
	if ((flags & engine::text::CJK_WORDS) == engine::text::CJK_WORDS) values.push_back("FLAG_CJK_WORDS");
	if ((flags & engine::text::WILDCARD_MULTI) == engine::text::WILDCARD_MULTI) values.push_back("FLAG_WILDCARD_MULTI");
	if ((flags & engine::text::WILDCARD_SINGLE) == engine::text::WILDCARD_SINGLE) values.push_back("FLAG_WILDCARD_SINGLE");
	if ((flags & engine::text::FUZZY) == engine::text::FUZZY) values.push_back("FLAG_FUZZY");
	return strings::join(values, "|");
}


QueryDSL::QueryDSL(std::shared_ptr<Schema>  schema_)
	: schema(std::move(schema_)) { }


FieldType
QueryDSL::get_in_type(const MsgPack& obj)
{
	L_CALL("QueryDSL::get_in_type({})", repr(obj.to_string()));

	try {
		auto it = obj.find(RESERVED_QUERYDSL_RANGE);
		if (it == obj.end()) {
			// If is not _range must be geo.
			return FieldType::geo;
		}

		const auto& range = it.value();
		try {
			auto it_f = range.find(RESERVED_QUERYDSL_FROM);
			if (it_f != range.end()) {
				return Serialize::guess_type(it_f.value());
			}
			auto it_t = range.find(RESERVED_QUERYDSL_TO);
			if (it_t != range.end()) {
				return Serialize::guess_type(it_t.value());
			}
			return FieldType::empty;
		} catch (const msgpack::type_error&) {
			THROW(QueryDslError, "{} must be object [{}]", RESERVED_QUERYDSL_RANGE, repr(range.to_string()));
		}
	} catch (const msgpack::type_error&) {
		THROW(QueryDslError, "{} must be object [{}]", RESERVED_QUERYDSL_IN, repr(obj.to_string()));
	}

	return FieldType::empty;
}


std::pair<FieldType, MsgPack>
QueryDSL::parse_guess_range(const required_spc_t& field_spc, std::string_view range)
{
	L_CALL("QueryDSL::parse_guess_range(<field_spc>, {})", repr(range));

	FieldParser fp(range);
	fp.parse();
	if (!fp.is_range()) {
		THROW(QueryDslError, "Invalid range [<string>]: {}", repr(range));
	}

	MsgPack value;
	auto& _range = value[RESERVED_QUERYDSL_RANGE] = MsgPack::MAP();
	auto start = fp.get_start();
	auto field_type = FieldType::empty;
	if (!start.empty()) {
		auto& obj = _range[RESERVED_QUERYDSL_FROM] = Cast::cast(field_spc.get_type(), start);
		field_type = Serialize::guess_type(obj);
	}
	auto end = fp.get_end();
	if (!end.empty()) {
		auto& obj = _range[RESERVED_QUERYDSL_TO] = Cast::cast(field_spc.get_type(), end);
		if (field_type == FieldType::empty) {
			field_type = Serialize::guess_type(obj);
		}
	}

	return std::make_pair(field_type, std::move(value));
}


MsgPack
QueryDSL::parse_range(std::string_view path, const required_spc_t& field_spc, std::string_view range)
{
	L_CALL("QueryDSL::parse_range({}, <field_spc>, {})", repr(path), repr(range));

	FieldParser fp(range);
	fp.parse();
	if (!fp.is_range()) {
		THROW(QueryDslError, "Invalid range [<string>]: {}", repr(range));
	}

	// A bound's text is a value of the field's type by the one rule (Serialize::exact); text it leaves as text is cast.
	const auto type = field_spc.get_type();
	const auto bound = [&](std::string_view text) {
		auto exact = Serialize::exact(path, type, MsgPack(text));
		return exact.is_string() ? Cast::cast(type, exact) : exact;
	};

	MsgPack value;
	auto& _range = value[RESERVED_QUERYDSL_RANGE] = MsgPack::MAP();
	auto start = fp.get_start();
	if (!start.empty()) {
		_range[RESERVED_QUERYDSL_FROM] = bound(start);
	}
	auto end = fp.get_end();
	if (!end.empty()) {
		_range[RESERVED_QUERYDSL_TO] = bound(end);
	}

	return value;
}


inline engine::Query
QueryDSL::process(engine::Op op, std::string_view path, const MsgPack& obj, engine::Op default_op, engine::termcount wqf, unsigned flags, bool is_leaf)
{
	L_CALL("QueryDSL::process({}, {}, {}, <default_op>, <wqf>, ({}))", (int)op, repr(path), repr(obj.to_string()), readable_query_parser_flags(flags));

	// Bounds the recursion over nested JSON: the stack of a worker thread holds about twice this many frames.
	struct Depth {
		unsigned& depth;
		explicit Depth(unsigned& d) : depth(d) {
			if (depth >= MAX_NESTING) {
				THROW(QueryDslError, "Query is nested too deeply: the limit is {} levels of clauses", MAX_NESTING / 2);
			}
			++depth;
		}
		~Depth() { --depth; }
	} guard(depth);

	engine::Query final_query;

	switch (obj.get_type()) {
		case MsgPack::Type::MAP: {
			if (is_leaf) {
				auto query = get_value_query(path, obj, default_op, wqf, flags);
				final_query = engine::Query::append(op, final_query, query);
				break;
			}

			// `_boost` is the within-query frequency of the terms the object's other keys make.
			if (const auto boost = obj.find(RESERVED_QUERYDSL_BOOST); boost != obj.end()) {
				const auto& value = boost.value();
				if (!value.is_integer() || value.i64() < 0 || value.i64() > std::numeric_limits<engine::termcount>::max()) {
					THROW(QueryDslError, "{} must be an unsigned integer [{}]", RESERVED_QUERYDSL_BOOST, repr(value.to_string()));
				}
				wqf = static_cast<engine::termcount>(value.i64());
			}

			const auto it_e = obj.end();
			for (auto it = obj.begin(); it != it_e; ++it) {
				const auto name = it->str_view();
				if (name.empty()) {
					THROW(QueryDslError, "Invalid field name: must not be empty");
				}
				if (is_comment(name) || name == RESERVED_QUERYDSL_BOOST) {
					continue;  // skip comments (empty fields or fields starting with '#') and the boost
				}
				auto const& o = it.value();

				L_QUERY(STEEL_BLUE + "{} = {}" + CLEAR_COLOR, repr(name), o.to_string());

				engine::Query query;

				if (is_reserved(name) && name != ID_FIELD_NAME) {
					constexpr static auto _ = phf::make_phf({
						// Compound query clauses
						hh(RESERVED_QUERYDSL_AND),
						hh(RESERVED_QUERYDSL_OR),
						hh(RESERVED_QUERYDSL_NOT),
						hh(RESERVED_QUERYDSL_AND_NOT),
						hh(RESERVED_QUERYDSL_XOR),
						hh(RESERVED_QUERYDSL_AND_MAYBE),
						hh(RESERVED_QUERYDSL_FILTER),
						hh(RESERVED_QUERYDSL_NEAR),
						hh(RESERVED_QUERYDSL_PHRASE),
						hh(RESERVED_QUERYDSL_SCALE_WEIGHT),
						hh(RESERVED_QUERYDSL_SYNONYM),
						hh(RESERVED_QUERYDSL_MAX),
						hh(RESERVED_QUERYDSL_WILDCARD),
						hh(RESERVED_QUERYDSL_EDIT_DISTANCE),
						// Special queries.
						hh(RESERVED_QUERYDSL_MATCH_ALL),
						hh(RESERVED_QUERYDSL_MATCH_NONE),
						hh(RESERVED_QUERYDSL_MORE_LIKE_THIS),
						// Leaf query clauses.
						hh(RESERVED_QUERYDSL_PARTIAL),
						hh(RESERVED_QUERYDSL_FUZZY),
						hh(RESERVED_QUERYDSL_IN),
						hh(RESERVED_VALUE),
						// Reserved cast words
						hh(RESERVED_FLOAT),
						hh(RESERVED_POSITIVE),
						hh(RESERVED_INTEGER),
						hh(RESERVED_BOOLEAN),
						hh(RESERVED_TERM),  // FIXME: remove legacy term
						hh(RESERVED_KEYWORD),
						hh(RESERVED_STRING),  // FIXME: remove legacy string
						hh(RESERVED_TEXT),
						hh(RESERVED_DATETIME),
						hh(RESERVED_DATE),
						hh(RESERVED_TIME),
						hh(RESERVED_TIMEDELTA),
						hh(RESERVED_UUID),
						hh(RESERVED_EWKT),
						hh(RESERVED_POINT),
						hh(RESERVED_POLYGON),
						hh(RESERVED_CIRCLE),
						hh(RESERVED_CHULL),
						hh(RESERVED_MULTIPOINT),
						hh(RESERVED_MULTIPOLYGON),
						hh(RESERVED_MULTICIRCLE),
						hh(RESERVED_MULTICONVEX),
						hh(RESERVED_MULTICHULL),
						hh(RESERVED_GEO_COLLECTION),
						hh(RESERVED_GEO_INTERSECTION),
					});
					if (o.is_array()) {
						switch (_.fhh(name)) {
							// Compound query operators
							case _.fhh(RESERVED_QUERYDSL_AND):
								query = process(engine::Op::AND, path, o, default_op, wqf, flags, is_leaf);
								break;
							case _.fhh(RESERVED_QUERYDSL_OR):
								query = process(engine::Op::OR, path, o, default_op, wqf, flags, is_leaf);
								break;
							case _.fhh(RESERVED_QUERYDSL_NOT):
								// None of the subqueries: everything but their union.
								query = engine::Query::combine(engine::Op::AND_NOT, engine::Query::match_all(), process(engine::Op::OR, path, o, default_op, wqf, flags, is_leaf));
								break;
							case _.fhh(RESERVED_QUERYDSL_AND_NOT):
								query = process(engine::Op::AND_NOT, path, o, default_op, wqf, flags, is_leaf);
								break;
							case _.fhh(RESERVED_QUERYDSL_XOR):
								query = process(engine::Op::XOR, path, o, default_op, wqf, flags, is_leaf);
								break;
							case _.fhh(RESERVED_QUERYDSL_AND_MAYBE):
								query = process(engine::Op::AND_MAYBE, path, o, default_op, wqf, flags, is_leaf);
								break;
							case _.fhh(RESERVED_QUERYDSL_FILTER):
								query = process(engine::Op::FILTER, path, o, default_op, wqf, flags, is_leaf);
								break;
							case _.fhh(RESERVED_QUERYDSL_SCALE_WEIGHT):
								// engine::Query(OP_SCALE_WEIGHT, subquery, factor)
								query = process(engine::Op::SCALE_WEIGHT, path, o, default_op, wqf, flags, is_leaf);
								break;
							case _.fhh(RESERVED_QUERYDSL_WILDCARD):
								query = process(engine::Op::WILDCARD, path, o, default_op, wqf, flags, is_leaf);
								break;
							case _.fhh(RESERVED_QUERYDSL_EDIT_DISTANCE):
								query = process(engine::Op::EDIT_DISTANCE, path, o, default_op, wqf, flags, is_leaf);
								break;
							default:
								THROW(QueryDslError, "Invalid operator: {}", name);
						}
					} else {
						switch (_.fhh(name)) {
							// Query modifiers
							case _.fhh(RESERVED_QUERYDSL_AND):
								query = process(engine::Op::AND, path, o, engine::Op::AND, wqf, flags, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_OR):
								query = process(engine::Op::OR, path, o, engine::Op::OR, wqf, flags, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_NEAR):
								query = process(engine::Op::NEAR, path, o, engine::Op::NEAR, wqf, flags, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_PHRASE):
								query = process(engine::Op::PHRASE, path, o, engine::Op::PHRASE, wqf, flags, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_SYNONYM):
								query = process(engine::Op::SYNONYM, path, o, engine::Op::SYNONYM, wqf, flags, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_MAX):
								query = process(engine::Op::MAX, path, o, engine::Op::MAX, wqf, flags, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_NOT):
								// A single subquery: the same as a list of one.
								query = engine::Query::combine(engine::Op::AND_NOT, engine::Query::match_all(), process(engine::Op::OR, path, o, default_op, wqf, flags, is_leaf));
								break;
							// Special queries.
							case _.fhh(RESERVED_QUERYDSL_MATCH_ALL):
								query = engine::Query::match_all();
								break;
							case _.fhh(RESERVED_QUERYDSL_MATCH_NONE):
								query = engine::Query();
								break;
							case _.fhh(RESERVED_QUERYDSL_MORE_LIKE_THIS):
								query = mlt::resolved(o);
								break;
							// Leaf query clauses.
							case _.fhh(RESERVED_QUERYDSL_WILDCARD):
								query = process(op, path, o, default_op, wqf, flags | engine::text::WILDCARD, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_PARTIAL):
								query = process(op, path, o, default_op, wqf, flags | engine::text::PARTIAL, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_FUZZY):
								query = process(op, path, o, default_op, wqf, flags | engine::text::FUZZY, true);
								break;
							case _.fhh(RESERVED_QUERYDSL_IN):
								query = get_in_query(path, o, default_op, wqf, flags);
								break;
							case _.fhh(RESERVED_VALUE):
								query = get_value_query(path, o, default_op, wqf, flags);
								break;
							// Reserved cast words
							case _.fhh(RESERVED_FLOAT):
							case _.fhh(RESERVED_POSITIVE):
							case _.fhh(RESERVED_INTEGER):
							case _.fhh(RESERVED_BOOLEAN):
							case _.fhh(RESERVED_TERM):  // FIXME: remove legacy term
							case _.fhh(RESERVED_KEYWORD):
							case _.fhh(RESERVED_STRING):  // FIXME: remove legacy string
							case _.fhh(RESERVED_TEXT):
							case _.fhh(RESERVED_DATETIME):
							case _.fhh(RESERVED_DATE):
							case _.fhh(RESERVED_TIME):
							case _.fhh(RESERVED_TIMEDELTA):
							case _.fhh(RESERVED_UUID):
							case _.fhh(RESERVED_EWKT):
							case _.fhh(RESERVED_POINT):
							case _.fhh(RESERVED_POLYGON):
							case _.fhh(RESERVED_CIRCLE):
							case _.fhh(RESERVED_CHULL):
							case _.fhh(RESERVED_MULTIPOINT):
							case _.fhh(RESERVED_MULTIPOLYGON):
							case _.fhh(RESERVED_MULTICIRCLE):
							case _.fhh(RESERVED_MULTICONVEX):
							case _.fhh(RESERVED_MULTICHULL):
							case _.fhh(RESERVED_GEO_COLLECTION):
							case _.fhh(RESERVED_GEO_INTERSECTION):
								{
									MsgPack cast = MsgPack::MAP();
									// A date is a datetime at midnight: `_date` is cast as `_datetime`.
									cast[name == RESERVED_DATE ? std::string_view(RESERVED_DATETIME) : name] = o;  // the cast word and its value.
									query = get_value_query(path, cast, default_op, wqf, flags);
								}
								break;
							default:
								THROW(QueryDslError, "Invalid operator: {}", name);
						}
					}
				} else {
					if (path.empty()) {
						query = process(op, name, o, default_op, wqf, flags, is_leaf);
					} else {
						std::string n_parent;
						n_parent.reserve(path.length() + 1 + name.length());
						n_parent.append(path).append(1, DB_OFFSPRING_UNION).append(name);
						query = process(op, n_parent, o, default_op, wqf, flags, is_leaf);
					}
				}
				final_query = engine::Query::append(op, final_query, query);
			}
			break;
		}

		case MsgPack::Type::ARRAY: {
			if (is_leaf) {
				THROW(QueryDslError, "Unexpected array");
			}

			std::vector<engine::Query> processed;
			for (auto it = obj.begin(); it != obj.end(); ++it) {
				processed.push_back(process(op, path, *it, default_op, wqf, flags, is_leaf));
			}
			final_query = engine::Query::combine(op, std::move(processed));
			break;
		}

		default: {
			auto query = get_value_query(path, obj, default_op, wqf, flags);
			final_query = engine::Query::append(op, final_query, query);
			break;
		}
	}

	return final_query;
}


inline engine::Query
QueryDSL::get_in_query(std::string_view path, const MsgPack& obj, engine::Op default_op, engine::termcount wqf, unsigned flags)
{
	L_CALL("QueryDSL::get_in_query({}, {}, <default_op>, <wqf>, ({}))", repr(path), repr(obj.to_string()), readable_query_parser_flags(flags));

	if (path.empty()) {
		return get_global_in_query(path, default_spc, obj, default_op, wqf, flags);
	}

	auto data_field = schema->get_data_field(path, true);
	const auto& field_spc = data_field.first;

	// if (!data_field.second.empty()) {
	// 	return get_accuracy_in_query(field_spc, data_field.second, obj, default_op, wqf, flags);
	// }

	try {
		return get_regular_in_query(path, field_spc, obj, default_op, wqf, flags);
	} catch (const TermsOnlyRangeError& exc) {
		THROW(QueryParserError, "Cannot answer a range on field {}: {}; index its values (not only its terms) to make ranges exact", repr(path), exc.what());
	}
}


inline engine::Query
QueryDSL::get_value_query(std::string_view path, const MsgPack& obj, engine::Op default_op, engine::termcount wqf, unsigned flags)
{
	L_CALL("QueryDSL::get_value_query({}, {}, <default_op>, <wqf>, ({}))", repr(path), repr(obj.to_string()), readable_query_parser_flags(flags));

	if (path.empty()) {
		return get_global_query(default_spc, obj, default_op, wqf, flags);
	}
	auto data_field = schema->get_data_field(path, false);
	const auto& field_spc = data_field.first;

	if (!data_field.second.empty()) {
		return get_accuracy_query(path, field_spc, data_field.second, obj, default_op, wqf, flags);
	}

	// A field of a value type takes only values of that type (D92); one that holds no values of its own (no type yet,
	// an object, an array, a foreign or a script) is searched globally.
	switch (field_spc.get_type()) {
		case FieldType::empty:
		case FieldType::object:
		case FieldType::array:
		case FieldType::foreign:
		case FieldType::script:
			return get_global_query(field_spc, obj, default_op, wqf, flags);
		default:
			return get_regular_query(path, field_spc, obj, default_op, wqf, flags);
	}
}


inline engine::Query
QueryDSL::get_acc_date_query(const required_spc_t& field_spc, std::string_view field_accuracy, const MsgPack& obj, engine::Op /*default_op*/, engine::termcount wqf, [[maybe_unused]] unsigned flags)
{
	L_CALL("QueryDSL::get_acc_date_query(<required_spc_t>, {}, {}, <wqf>, ({}))", repr(field_accuracy), repr(obj.to_string()), readable_query_parser_flags(flags));

	Datetime::tm_t tm = Datetime::DatetimeParser(obj);
	switch (get_accuracy_datetime(field_accuracy.substr(1))) {
		default:
		case UnitTime::second: {
			Datetime::tm_t _tm(tm.year, tm.mon, tm.day, tm.hour, tm.min, tm.sec);
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::minute: {
			Datetime::tm_t _tm(tm.year, tm.mon, tm.day, tm.hour, tm.min);
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::hour: {
			Datetime::tm_t _tm(tm.year, tm.mon, tm.day, tm.hour);
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::day: {
			Datetime::tm_t _tm(tm.year, tm.mon, tm.day);
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::month: {
			Datetime::tm_t _tm(tm.year, tm.mon);
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::year: {
			Datetime::tm_t _tm(tm.year);
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::decade: {
			Datetime::tm_t _tm(GenerateTerms::year(tm.year, 10));
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::century: {
			Datetime::tm_t _tm(GenerateTerms::year(tm.year, 100));
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::millennium: {
			Datetime::tm_t _tm(GenerateTerms::year(tm.year, 1000));
			return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::datetime)), Serialize::serialize(_tm), wqf);
		}
		case UnitTime::INVALID:
			THROW(QueryDslError, "Invalid field name: {}", field_accuracy);
	}
}


inline engine::Query
QueryDSL::get_acc_time_query(const required_spc_t& field_spc, std::string_view field_accuracy, const MsgPack& obj, engine::Op /*default_op*/, engine::termcount wqf, [[maybe_unused]] unsigned flags)
{
	L_CALL("QueryDSL::get_acc_time_query(<required_spc_t>, {}, {}, <wqf>, ({}))", repr(field_accuracy), repr(obj.to_string()), readable_query_parser_flags(flags));

	auto acc = get_accuracy_time(field_accuracy.substr(2));
	if (acc == UnitTime::INVALID) {
		THROW(QueryDslError, "Invalid field name: {}", field_accuracy);
	}

	int64_t value = Datetime::time_to_double(obj);
	return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::integer)), Serialize::integer(value - modulus(value, static_cast<uint64_t>(acc))), wqf);
}


inline engine::Query
QueryDSL::get_acc_timedelta_query(const required_spc_t& field_spc, std::string_view field_accuracy, const MsgPack& obj, engine::Op /*default_op*/, engine::termcount wqf, [[maybe_unused]] unsigned flags)
{
	L_CALL("QueryDSL::get_acc_timedelta_query(<required_spc_t>, {}, {}, <wqf>, ({}))", repr(field_accuracy), repr(obj.to_string()), readable_query_parser_flags(flags));

	auto acc = get_accuracy_time(field_accuracy.substr(3));
	if (acc == UnitTime::INVALID) {
		THROW(QueryDslError, "Invalid field name: {}", field_accuracy);
	}

	int64_t value = Datetime::timedelta_to_double(obj);
	return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::integer)), Serialize::integer(value - modulus(value, static_cast<uint64_t>(acc))), wqf);
}


inline engine::Query
QueryDSL::get_acc_num_query(std::string_view path, const required_spc_t& field_spc, std::string_view field_accuracy, const MsgPack& obj, engine::Op /*default_op*/, engine::termcount wqf, [[maybe_unused]] unsigned flags)
{
	L_CALL("QueryDSL::get_acc_num_query(<required_spc_t>, {}, {}, <wqf>, ({}))", repr(field_accuracy), repr(obj.to_string()), readable_query_parser_flags(flags));

	int errno_save;
	auto acc = strict_stoull(&errno_save, field_accuracy.substr(1));
	if (errno_save != 0) {
		THROW(QueryDslError, "Invalid field name: {}", field_accuracy);
	}
	const auto value = Serialize::exact(path, FieldType::integer, obj).i64();
	return engine::Query::term(field_name(field_spc.prefix(), required_spc_t::get_ctype(FieldType::integer)), Serialize::integer(value - modulus(value, acc)), wqf);
}


inline engine::Query
QueryDSL::get_acc_geo_query(const required_spc_t& field_spc, std::string_view field_accuracy, const MsgPack& obj, engine::Op /*default_op*/, engine::termcount wqf, [[maybe_unused]] unsigned flags)
{
	L_CALL("QueryDSL::get_acc_geo_query(<required_spc_t>, {}, {}, <wqf>, ({}))", repr(field_accuracy), repr(obj.to_string()), readable_query_parser_flags(flags));

	if (strings::startswith(field_accuracy, "_geo")) {
		int errno_save;
		auto nivel = strict_stoull(&errno_save, field_accuracy.substr(4));
		if (errno_save != 0) {
			THROW(QueryDslError, "Invalid field name: {}", field_accuracy);
		}
		GeoSpatial geo(obj);
		const auto ranges = geo.getGeometry()->getRanges(default_spc.flags.partials, default_spc.error);
		return GenerateTerms::geo(ranges, { nivel }, { field_spc.prefix() }, wqf);
	}

	THROW(QueryDslError, "Invalid field name: {}", field_accuracy);
}


inline engine::Query
QueryDSL::get_accuracy_query(std::string_view path, const required_spc_t& field_spc, std::string_view field_accuracy, const MsgPack& obj, engine::Op default_op, engine::termcount wqf, unsigned flags)
{
	L_CALL("QueryDSL::get_accuracy_query(<field_spc>, {}, {}, <wqf>)", repr(field_accuracy), repr(obj.to_string()));

	switch (field_spc.get_type()) {
		case FieldType::integer:
			return get_acc_num_query(path, field_spc, field_accuracy, obj, default_op, wqf, flags);
		case FieldType::date:
		case FieldType::datetime:
			return get_acc_date_query(field_spc, field_accuracy, obj, default_op, wqf, flags);
		case FieldType::time:
			return get_acc_time_query(field_spc, field_accuracy, obj, default_op, wqf, flags);
		case FieldType::timedelta:
			return get_acc_timedelta_query(field_spc, field_accuracy, obj, default_op, wqf, flags);
		case FieldType::geo:
			return get_acc_geo_query(field_spc, field_accuracy, obj, default_op, wqf, flags);
		default:
			THROW(Error, "Type: {} does not handle accuracy terms", enum_name(field_spc.get_type()));
	}
}


inline engine::Query
QueryDSL::get_global_query(const required_spc_t& field_spc, const MsgPack& obj, engine::Op default_op, engine::termcount wqf, unsigned flags)
{
	L_CALL("QueryDSL::get_global_query(<field_spc>, {}, <default_op>, <wqf>, ({}))", repr(obj.to_string()), readable_query_parser_flags(flags));

	switch (obj.get_type()) {
		case MsgPack::Type::NIL:
			return engine::Query::term(std::string(query_field(field_spc.prefix())), std::string());
		case MsgPack::Type::STR: {
			auto val = obj.str_view();
			if (val.empty()) {
				return engine::Query::term(std::string(query_field(field_spc.prefix())), std::string());
			}
			if (val == "*") {
				return engine::Query::field(std::string(query_field(field_spc.prefix())));
			}
			break;
		}
		default:
			break;
	}

	// `_time` and `_timedelta` serialize as their own type (guessing would read a datetime); globally they share one term space.
	std::pair<FieldType, std::string> type_ser;
	if (obj.is_map() && obj.size() == 1 && obj.begin()->str_view() == RESERVED_TIME) {
		type_ser = { FieldType::time, Serialize::time(Cast::time(obj.begin().value())) };
	} else if (obj.is_map() && obj.size() == 1 && obj.begin()->str_view() == RESERVED_TIMEDELTA) {
		type_ser = { FieldType::timedelta, Serialize::timedelta(Cast::timedelta(obj.begin().value())) };
	} else {
		type_ser = Serialize::guess_serialize(obj);
	}

	auto& type = std::get<0>(type_ser);
	if (type == FieldType::keyword) {
		type = FieldType::text;
	}

	auto spc = Schema::get_prefixed_global(type, field_spc.prefix());

	return get_term_query(spc, std::get<1>(type_ser), default_op, wqf, flags);
}


inline engine::Query
QueryDSL::get_regular_query(std::string_view path, const required_spc_t& field_spc, const MsgPack& obj, engine::Op default_op, engine::termcount wqf, unsigned flags)
{
	L_CALL("QueryDSL::get_regular_query(<field_spc>, {}, <default_op>, <wqf>, ({}))", repr(obj.to_string()), readable_query_parser_flags(flags));

	switch (obj.get_type()) {
		case MsgPack::Type::NIL:
			return engine::Query::term(std::string(query_field(field_spc.prefix())), std::string());
		case MsgPack::Type::STR: {
			auto val = obj.str_view();
			if (val.empty()) {
				return engine::Query::term(std::string(query_field(field_spc.prefix())), std::string());
			} if (val == "*") {
				return engine::Query::field(std::string(query_field(field_spc.prefix())));
			}
			break;
		}
		default:
			break;
	}

	// A numeric id's term is its key's bytes (Serialize::id), not its value's.
	const bool numeric_id = field_spc.prefix() == DOCUMENT_ID_TERM_PREFIX && field_spc.get_ctype() == 'N';
	const auto value = Serialize::exact(path, field_spc.get_type(), obj);
	auto serialized_term = numeric_id ? Serialize::id(field_spc, value) : Serialize::MsgPack(field_spc, value);
	return get_term_query(field_spc, serialized_term, default_op, wqf, flags);
}


inline engine::Query
QueryDSL::get_term_query(const required_spc_t& field_spc, std::string_view serialized_term, engine::Op default_op, engine::termcount wqf, unsigned flags)
{
	L_CALL("QueryDSL::get_term_query(<field_spc>, {}, <default_op>, <wqf>, ({}))", repr(serialized_term), readable_query_parser_flags(flags));

	std::string serialized_term_holder;

	switch (field_spc.get_type()) {
		case FieldType::keyword: {
			unsigned fuzzy_edit_distance = DEFAULT_FUZZY_EDIT_DISTANCE;
			if (!field_spc.flags.bool_term) {
				serialized_term_holder = strings::lower(serialized_term);
				serialized_term = serialized_term_holder;
			}

			// Cleanup for wildcard, partial and fuzzy
			if (strings::endswith(serialized_term, '*')) {
				serialized_term.remove_suffix(1);
				if (strings::endswith(serialized_term, '*')) {
					serialized_term.remove_suffix(1);
					flags |= engine::text::PARTIAL;
				} else {
					flags |= engine::text::WILDCARD;
				}
			} else if (strings::endswith(serialized_term, '~')) {
				serialized_term.remove_suffix(1);
				flags |= engine::text::FUZZY;
			} else if (serialized_term.size() >= 2 && serialized_term[serialized_term.size() - 2] == '~') {
				int errno_save = 0;
				fuzzy_edit_distance = strict_stou(&errno_save, serialized_term.substr(serialized_term.size() - 1));
				if (errno_save != 0) {
					fuzzy_edit_distance = DEFAULT_FUZZY_EDIT_DISTANCE;
				} else {
					flags |= engine::text::FUZZY;
					serialized_term.remove_suffix(2);
				}
			}

			if (flags & engine::text::PARTIAL) {
				auto [field, term] = field_term(field_spc.prefix(), field_spc.get_ctype(), serialized_term);
				return engine::Query::combine(engine::Op::OR,
					engine::Query::wildcard(field, term, DEFAULT_PARTIAL_MAX_EXPANSION, engine::Expansion::most_frequent, 0, engine::Op::SYNONYM),
					engine::Query::term(field, term, 1, 1));
			}

			if (flags & engine::text::WILDCARD) {
				unsigned pattern_flags = 0;
				auto pos = serialized_term.find_first_of("?*");
				if (pos != std::string::npos && pos != serialized_term.size() - 1) {
					pattern_flags = engine::PATTERN_SINGLE | engine::PATTERN_MULTI;
				}
				auto [field, term] = field_term(field_spc.prefix(), field_spc.get_ctype(), serialized_term);
				return engine::Query::wildcard(field, term, DEFAULT_WILDCARD_MAX_EXPANSION, engine::Expansion::error, pattern_flags, engine::Op::SYNONYM);
			}

			if (flags & engine::text::FUZZY) {
				size_t fuzzy_prefix_length = 0;
				auto [field, term] = field_term(field_spc.prefix(), field_spc.get_ctype(), serialized_term);
				return engine::Query::edit_distance(field, term, DEFAULT_FUZZY_MAX_EXPANSION, engine::Expansion::error, engine::Op::SYNONYM, fuzzy_edit_distance, fuzzy_prefix_length);
			}

			auto [field, term] = field_term(field_spc.prefix(), field_spc.get_ctype(), serialized_term);
			return engine::Query::term(field, term, wqf);
		}

		case FieldType::text: {
			// Cleanup for wildcard, partial and fuzzy
			if (strings::endswith(serialized_term, "**")) {
				serialized_term.remove_suffix(2);
				flags |= engine::text::PARTIAL;
			} else if (strings::endswith(serialized_term, '*')) {
				auto sz = serialized_term.size();
				if (sz >= 2) {
					unsigned char cc = serialized_term[sz - 2];
					if ((cc >= 128) || (cc >= '0' && cc <= '9') || (cc >= 'A' && cc <= 'Z') || (cc >= 'a' && cc <= 'z')) {
						flags |= engine::text::WILDCARD;
					} else {
						serialized_term.remove_suffix(1);
					}
				} else {
					flags |= engine::text::WILDCARD;
				}
			}

			if (flags & engine::text::WILDCARD) {
				auto pos = serialized_term.find_first_of("?*");
				if (pos == std::string::npos) {
					auto sz = serialized_term.size();
					if (sz >= 1) {
						unsigned char cc = serialized_term[sz - 1];
						if ((cc >= 128) || (cc >= '0' && cc <= '9') || (cc >= 'A' && cc <= 'Z') || (cc >= 'a' && cc <= 'z')) {
							serialized_term_holder = std::string(serialized_term) + '*';
							serialized_term = serialized_term_holder;
						}
					} else {
						serialized_term_holder = "*";
						serialized_term = serialized_term_holder;
					}
				} else if (pos != serialized_term.size() - 1) {
					flags |= engine::text::WILDCARD_SINGLE;
					flags |= engine::text::WILDCARD_MULTI;
				}
			}

			if (flags & engine::text::FUZZY) {
				std::vector<std::string> new_words;
				const bool tilde = serialized_term.find('~') != std::string::npos;
				for (const auto& word : Split<std::string_view>(serialized_term, ' ')) {
					if (!tilde) {
						new_words.push_back(std::string(word) + "~");
					} else {
						new_words.push_back(std::string(word));
					}
				}
				serialized_term_holder = strings::join(new_words, " ");
				serialized_term = serialized_term_holder;
			}

			// There cannot be non-keyword fields with bool_term
			engine::TextConfig config;
			config.field = field_spc.prefix() + field_spc.get_ctype();
			switch (default_op) {
				case engine::Op::NEAR:
				case engine::Op::PHRASE:
				case engine::Op::SYNONYM:
				case engine::Op::MAX:
					config.default_op = default_op;
					break;
				case engine::Op::AND:
				case engine::Op::OR:
					config.default_op = default_op;
					flags |= engine::text::BOOLEAN;
					[[fallthrough]];
				case engine::Op::AND_NOT:
				case engine::Op::XOR:
				case engine::Op::AND_MAYBE:
				case engine::Op::FILTER:
				case engine::Op::SCALE_WEIGHT:
				case engine::Op::WILDCARD:
				case engine::Op::EDIT_DISTANCE:
				default:
					if (!field_spc.language.empty()) {
						config.stop_language = field_spc.language;
					}
					if (!field_spc.stem_language.empty()) {
						config.stem_language = field_spc.stem_language;
						config.stem = getQueryParserStemStrategy(field_spc.stem_strategy);
					}
			}
			if (field_spc.flags.cjk_ngram) {
				flags |= engine::text::CJK_NGRAM;
			}
			if (field_spc.flags.cjk_words) {
				flags |= engine::text::CJK_WORDS;
			}
			flags |= engine::text::PHRASE;
			flags |= engine::text::LOVEHATE;
			flags |= engine::text::FUZZY;
			config.flags = flags;
			config.partial_max_expansion = DEFAULT_PARTIAL_MAX_EXPANSION;
			config.fuzzy_max_expansion = DEFAULT_FUZZY_MAX_EXPANSION;

			return engine::parse_text(serialized_term, config);
		}

		default: {
			auto [field, term] = field_term(field_spc.prefix(), field_spc.get_ctype(), serialized_term);
			return engine::Query::term(field, term, wqf);
		}
	}
}


namespace {

// `obj` with its `_range` bounds as values of `type` by the one rule (Serialize::exact); else `obj` as it is.
MsgPack
exact_range(std::string_view path, FieldType type, const MsgPack& obj)
{
	if (!obj.is_map() || obj.size() != 1) {
		return obj;
	}
	const auto it = obj.find(RESERVED_QUERYDSL_RANGE);
	if (it == obj.end() || !it.value().is_map()) {
		return obj;
	}
	MsgPack exact = obj;
	auto& range = exact[RESERVED_QUERYDSL_RANGE];
	for (const auto* bound : { RESERVED_QUERYDSL_FROM, RESERVED_QUERYDSL_TO }) {
		const auto b = range.find(bound);
		if (b != range.end()) {
			// NaN has no place in any field's order: refused alike on every type, as range aggregations do.
			if (b.value().get_type() == MsgPack::Type::FLOAT && std::isnan(b.value().f64())) {
				THROW(QueryDslError, "Field {} range bound '{}' cannot be NaN", repr(path), bound);
			}
			range[bound] = Serialize::exact(path, type, b.value());
		}
	}
	return exact;
}

}  // namespace


inline engine::Query
QueryDSL::get_global_in_query(std::string_view path, const required_spc_t& field_spc, const MsgPack& obj, engine::Op default_op, engine::termcount wqf, unsigned flags)
{
	L_CALL("QueryDSL::get_global_in_query({}, <field_spc>, {}, <default_op>, <wqf>, ({}))", repr(path), repr(obj.to_string()), readable_query_parser_flags(flags));

	if (obj.is_string()) {
		auto parsed = parse_guess_range(field_spc, obj.str_view());
		if (parsed.first == FieldType::empty) {
			return engine::Query::match_all();
		}
		return get_in_query(Schema::get_prefixed_global(parsed.first, field_spc.prefix()), parsed.second, default_op, wqf, flags);
	}
	auto field_type = get_in_type(obj);
	if (field_type == FieldType::empty) {
		return engine::Query::match_all();
	}
	// No field type to hold the bounds to: a numeric range's bounds are any numbers, as a float field takes them.
	const bool numeric = field_type == FieldType::integer || field_type == FieldType::positive || field_type == FieldType::floating;
	return get_in_query(Schema::get_prefixed_global(field_type, field_spc.prefix()), numeric ? exact_range(path, FieldType::floating, obj) : obj, default_op, wqf, flags);
}


inline engine::Query
QueryDSL::get_regular_in_query(std::string_view path, const required_spc_t& field_spc, const MsgPack& obj, engine::Op default_op, engine::termcount wqf, unsigned flags)
{
	L_CALL("QueryDSL::get_regular_in_query({}, <field_spc>, {}, <default_op>, <wqf>, ({}))", repr(path), repr(obj.to_string()), readable_query_parser_flags(flags));

	if (obj.is_string()) {
		return get_in_query(field_spc, parse_range(path, field_spc, obj.str_view()), default_op, wqf, flags);
	}
	return get_in_query(field_spc, exact_range(path, field_spc.get_type(), obj), default_op, wqf, flags);
}


inline engine::Query
QueryDSL::get_in_query(const required_spc_t& field_spc, const MsgPack& obj, engine::Op /*default_op*/, engine::termcount /*wqf*/, [[maybe_unused]] unsigned flags)
{
	L_CALL("QueryDSL::get_in_query(<field_spc>, {}, <default_op>, <wqf>, ({}))", repr(obj.to_string()), readable_query_parser_flags(flags));

	if (!obj.is_map() || obj.size() != 1) {
		THROW(QueryDslError, "{} must be an object with a single element [{}]", RESERVED_QUERYDSL_IN, repr(obj.to_string()));
	}

	const auto it = obj.begin();
	const auto field_name = it->str_view();
	if (field_name == RESERVED_QUERYDSL_RANGE) {
		const auto& value = it.value();
		if (!value.is_map()) {
			THROW(QueryDslError, "{} must be object [{}]", repr(field_name), repr(value.to_string()));
		}
		return MultipleValueRange::getQuery(field_spc, value);
	}
	switch (Cast::get_hash_type(field_name)) {
		case Cast::HashType::EWKT:
		case Cast::HashType::POINT:
		case Cast::HashType::CIRCLE:
		case Cast::HashType::CONVEX:
		case Cast::HashType::POLYGON:
		case Cast::HashType::CHULL:
		case Cast::HashType::MULTIPOINT:
		case Cast::HashType::MULTICIRCLE:
		case Cast::HashType::MULTIPOLYGON:
		case Cast::HashType::MULTICHULL:
		case Cast::HashType::GEO_COLLECTION:
		case Cast::HashType::GEO_INTERSECTION:
			return GeoSpatialRange::getQuery(field_spc, obj);
		default:
			THROW(QueryDslError, "Invalid format '{}': {}", RESERVED_QUERYDSL_IN, repr(obj.to_string()));
	}
}


MsgPack
QueryDSL::make_dsl_query(const query_field_t& e)
{
	L_CALL("Query::make_dsl_query(<query_field_t>)");

	auto dsl = MsgPack::MAP();
	if (e.query.empty()) {
		dsl = "*";
	} else if (e.query.size() == 1) {
		dsl = make_dsl_query(*e.query.begin());
	} else {
		for (const auto& query : e.query) {
			dsl["_and"].push_back(make_dsl_query(query));
		}
	}
	return dsl;
}


namespace {

// Levels of operators the boolean expression nests into, counted as make_dsl_query merges them, so
// that a deep expression is refused before its nested object is built (copying one recurses).
std::size_t
expression_levels(std::string_view query)
{
	struct Entry {
		TokenType op;
		std::size_t levels;
	};
	BooleanTree booltree(query);
	std::vector<Entry> stack;
	TokenType last_op(TokenType::EndOfFile);
	std::size_t deepest = 0;
	for (; !booltree.empty(); booltree.pop_front()) {
		const auto type = booltree.front().get_type();
		switch (type) {
			case TokenType::Not:
				if (stack.empty()) {
					return deepest;
				}
				stack.back() = { type, stack.back().levels + 1 };
				last_op = type;
				break;
			case TokenType::Or:
			case TokenType::And:
			case TokenType::Maybe:
			case TokenType::Xor: {
				if (stack.size() < 2) {
					return deepest;
				}
				const auto top = stack.back();
				stack.pop_back();
				const auto second = stack.back();
				stack.pop_back();
				if (last_op == type && top.op == type) {
					stack.push_back({ type, std::max(top.levels, second.levels + 1) });
				} else if (last_op == type && second.op == type) {
					stack.push_back({ type, std::max(second.levels, top.levels + 1) });
				} else {
					stack.push_back({ type, std::max(top.levels, second.levels) + 1 });
				}
				last_op = type;
				break;
			}
			case TokenType::Id:
				stack.push_back({ type, 0 });
				break;
			default:
				break;
		}
		if (!stack.empty()) {
			deepest = std::max(deepest, stack.back().levels);
		}
	}
	return deepest;
}

}  // namespace


MsgPack
QueryDSL::make_dsl_query(std::string_view query)
{
	L_CALL("Query::make_dsl_query({})", repr(query));

	if (query.empty() || query == "*") {
		return "*";
	}

	TokenType last_op(TokenType::EndOfFile);
	try {
		if (expression_levels(query) > MAX_NESTING / 2) {
			THROW(QueryDslError, "Query is nested too deeply: the limit is {} levels of clauses", MAX_NESTING / 2);
		}
		BooleanTree booltree(query);
		std::vector<MsgPack> stack_msgpack;

		while (!booltree.empty()) {
			const auto& token = booltree.front();

			switch (token.get_type()) {
				case TokenType::Not: {
					if (stack_msgpack.empty()) {
						THROW(QueryDslError, "Bad boolean expression");
					}
					create_exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_NOT);
					last_op = TokenType::Not;
					break;
				}

				case TokenType::Or: {
					if (stack_msgpack.size() < 2) {
						THROW(QueryDslError, "Bad boolean expression");
					}
					if (last_op == token.get_type()) {
						auto ob = stack_msgpack.back();
						stack_msgpack.pop_back();
						auto ob_it = ob.find(RESERVED_QUERYDSL_OR);
						auto it_end = ob.end();
						if (ob_it != it_end) {
							auto last_op_object = ob_it.value();
							last_op_object.push_back(stack_msgpack.back());
							stack_msgpack.pop_back();
							MsgPack object;
							object[RESERVED_QUERYDSL_OR] = last_op_object;
							stack_msgpack.push_back(std::move(object));
						} else {
							auto ob2 = stack_msgpack.back();
							stack_msgpack.pop_back();
							auto ob2_it = ob2.find(RESERVED_QUERYDSL_OR);
							auto ob2_it_end = ob2.end();
							if (ob2_it != ob2_it_end) {
								auto last_op_object = ob2_it.value();
								last_op_object.push_back(ob);
								MsgPack object;
								object[RESERVED_QUERYDSL_OR] = last_op_object;
								stack_msgpack.push_back(std::move(object));
							} else {
								/* parentheses case Ej: ... a or (b or c) ...
								   parentheses force to create a new expression
								*/
								assert(stack_msgpack.size());
								stack_msgpack.push_back(ob2);
								stack_msgpack.push_back(ob);
								create_2exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_OR);
							}
						}
					} else {
						create_2exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_OR);
					}
					last_op = TokenType::Or;
					break;
				}

				case TokenType::And: {
					if (stack_msgpack.size() < 2) {
						THROW(QueryDslError, "Bad boolean expression");
					}
					if (last_op == token.get_type()) {
						auto ob = stack_msgpack.back();
						stack_msgpack.pop_back();
						auto ob_it = ob.find(RESERVED_QUERYDSL_AND);
						auto it_end = ob.end();
						if (ob_it != it_end) {
							auto last_op_object = ob_it.value();
							last_op_object.push_back(stack_msgpack.back());
							stack_msgpack.pop_back();
							MsgPack object;
							object[RESERVED_QUERYDSL_AND] = last_op_object;
							stack_msgpack.push_back(std::move(object));
						} else {
							auto ob2 = stack_msgpack.back();
							stack_msgpack.pop_back();
							auto ob2_it = ob2.find(RESERVED_QUERYDSL_AND);
							auto ob2_it_end = ob2.end();
							if (ob2_it != ob2_it_end) {
								auto last_op_object = ob2_it.value();
								last_op_object.push_back(ob);
								MsgPack object;
								object[RESERVED_QUERYDSL_AND] = last_op_object;
								stack_msgpack.push_back(std::move(object));
							} else {
								/* parentheses case Ej: ... a and (b and c) ...
								   parentheses force to create a new expression
								*/
								assert(stack_msgpack.size());
								stack_msgpack.push_back(ob2);
								stack_msgpack.push_back(ob);
								create_2exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_AND);
							}
						}
					} else {
						create_2exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_AND);
					}
					last_op = TokenType::And;
					break;
				}

				case TokenType::Maybe: {
					if (stack_msgpack.size() < 2) {
						THROW(QueryDslError, "Bad boolean expression");
					}
					if (last_op == token.get_type()) {
						auto ob = stack_msgpack.back();
						stack_msgpack.pop_back();
						{
							// The right operand stays whole: a maybe (b maybe c) is not (b maybe c maybe a).
							auto ob2 = stack_msgpack.back();
							stack_msgpack.pop_back();
							auto ob2_it = ob2.find(RESERVED_QUERYDSL_AND_MAYBE);
							auto ob2_it_end = ob2.end();
							if (ob2_it != ob2_it_end) {
								auto last_op_object = ob2_it.value();
								last_op_object.push_back(ob);
								MsgPack object;
								object[RESERVED_QUERYDSL_AND_MAYBE] = last_op_object;
								stack_msgpack.push_back(std::move(object));
							} else {
								/* parentheses case Ej: ... a maybe (b maybe c) ...
								   parentheses force to create a new expression
								*/
								stack_msgpack.push_back(ob2);
								stack_msgpack.push_back(ob);
								create_2exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_AND_MAYBE);
							}
						}
					} else {
						create_2exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_AND_MAYBE);
					}
					last_op = TokenType::Maybe;
					break;
				}

				case TokenType::Xor: {
					if (stack_msgpack.size() < 2) {
						THROW(QueryDslError, "Bad boolean expression");
					}
					if (last_op == token.get_type()) {
						auto ob = stack_msgpack.back();
						stack_msgpack.pop_back();
						auto ob_it = ob.find(RESERVED_QUERYDSL_XOR);
						auto it_end = ob.end();
						if (ob_it != it_end) {
							auto last_op_object = ob_it.value();
							last_op_object.push_back(stack_msgpack.back());
							stack_msgpack.pop_back();
							MsgPack object;
							object[RESERVED_QUERYDSL_XOR] = last_op_object;
							stack_msgpack.push_back(std::move(object));
						} else {
							auto ob2 = stack_msgpack.back();
							stack_msgpack.pop_back();
							auto ob2_it = ob2.find(RESERVED_QUERYDSL_XOR);
							auto ob2_it_end = ob2.end();
							if (ob2_it != ob2_it_end) {
								auto last_op_object = ob2_it.value();
								last_op_object.push_back(ob);
								MsgPack object;
								object[RESERVED_QUERYDSL_XOR] = last_op_object;
								stack_msgpack.push_back(std::move(object));
							} else {
								/* parentheses case Ej: ... a xor (b xor c) ...
								   parentheses force to create a new expression
								*/
								assert(stack_msgpack.size());
								stack_msgpack.push_back(ob2);
								stack_msgpack.push_back(ob);
								create_2exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_XOR);
							}
						}
					} else {
						create_2exp_op_dsl(stack_msgpack, RESERVED_QUERYDSL_XOR);
					}
					last_op = TokenType::Xor;
					break;
				}

				case TokenType::Id:	{
					FieldParser fp(token.get_lexeme());
					fp.parse();

					MsgPack value;
					auto is_range = fp.is_range();
					if (is_range) {
						auto dates = strings::split(fp.get_values(), "..");
						if (dates.size() > 2) {
							THROW(QueryDslError, "Bad query range: {}", fp.get_values());
						}
						const auto& from = fp.get_start();
						if (!from.empty()) {
							if (from.front() == '"' && from.back() == '"') {
								value[RESERVED_QUERYDSL_IN][RESERVED_QUERYDSL_RANGE][RESERVED_QUERYDSL_FROM] = from.substr(1, from.size() - 2);
							} else {
								value[RESERVED_QUERYDSL_IN][RESERVED_QUERYDSL_RANGE][RESERVED_QUERYDSL_FROM] = from;
							}
						}
						const auto& to = fp.get_end();
						if (!to.empty()) {
							if (to.front() == '"' && to.back() == '"') {
								value[RESERVED_QUERYDSL_IN][RESERVED_QUERYDSL_RANGE][RESERVED_QUERYDSL_TO] = to.substr(1, to.size() - 2);
							} else {
								value[RESERVED_QUERYDSL_IN][RESERVED_QUERYDSL_RANGE][RESERVED_QUERYDSL_TO] = to;
							}
						}
					} else {
						value = fp.get_value();
					}

					auto field_name = fp.get_field_name();

					MsgPack object;
					if (field_name.empty()) {
						object[RESERVED_VALUE] = value;
					} else if (is_range) {
						object[field_name] = value;
					} else {
						object[field_name][RESERVED_VALUE] = value;
					}
					stack_msgpack.push_back(std::move(object));
					break;
				}

				default:
					break;
			}

			booltree.pop_front();
		}

		if (stack_msgpack.size() == 1) {
			return stack_msgpack.back();
		}
		THROW(QueryDslError, "Bad boolean expression");
	} catch (const LexicalException& err) {
		THROW(QueryDslError, err.what());
	} catch (const SyntacticException& err) {
		THROW(QueryDslError, err.what());
	}
}


void
QueryDSL::create_exp_op_dsl(std::vector<MsgPack>& stack_msgpack, const std::string& operator_dsl)
{
	L_CALL("QueryDSL::create_exp_op_dsl({})", repr(operator_dsl));

	MsgPack expression = MsgPack::ARRAY();
	expression.push_back(std::move(stack_msgpack.back()));  // a list of one expression.
	MsgPack object = MsgPack::MAP();
	object[operator_dsl] = std::move(expression);
	stack_msgpack.pop_back();
	stack_msgpack.push_back(std::move(object));
}


void
QueryDSL::create_2exp_op_dsl(std::vector<MsgPack>& stack_msgpack, const std::string& operator_dsl)
{
	L_CALL("QueryDSL::create_2exp_op_dsl({})", repr(operator_dsl));

	MsgPack object;
	auto& _op = object[operator_dsl] = { nullptr, stack_msgpack.back() };  // right expression
	stack_msgpack.pop_back();
	_op[0] = stack_msgpack.back();  // left expression
	stack_msgpack.pop_back();
	stack_msgpack.push_back(std::move(object));
}


engine::Query
QueryDSL::get_query(const MsgPack& obj)
{
	L_CALL("QueryDSL::get_query({})", repr(obj.to_string()));

	engine::Query query;

	if (obj.is_string() && obj.str_view() == "*") {
		query = engine::Query::match_all();
	} else {
		query = process(engine::Op::AND, "", obj, engine::Op::INVALID, 1, 0, false);
	}

	L_QUERY("query = " + STEEL_BLUE + "{}" + CLEAR_COLOR + "\n" + DIM_GREY + "{}" + CLEAR_COLOR, query.get_description(), repr(query.serialize()));
	return query;
}


void
QueryDSL::get_sorter(const std::unique_ptr<Multi_MultiValueKeyMaker>& sorter, const MsgPack& obj)
{
	L_CALL("QueryDSL::get_sorter({})", repr(obj.to_string()));

	switch (obj.get_type()) {
		case MsgPack::Type::MAP: {
			const auto it_e = obj.end();
			for (auto it = obj.begin(); it != it_e; ++it) {
				std::string_view metric;
				const MsgPack* value = nullptr;
				bool descending = false;
				bool icase = false;
				const auto field = it->str_view();
				const auto field_spc = schema->get_slot_field(field);
				auto const& o = it.value();
				// {"field": "asc"} / {"field": "desc"} is the order alone.
				if (o.is_string()) {
					if (strncasecmp(o.as_str().data(), QUERYDSL_DESC, sizeof(QUERYDSL_DESC)) == 0) {
						descending = true;
					} else if (strncasecmp(o.as_str().data(), QUERYDSL_ASC, sizeof(QUERYDSL_ASC)) != 0) {
						THROW(QueryDslError, "Sort order for field {} must be asc or desc [{}]", field, repr(o.to_string()));
					}
				} else if (!o.is_map()) {
					THROW(QueryDslError, "Invalid sort for field {}: {}", field, repr(o.to_string()));
				}
				static const MsgPack no_properties = MsgPack::MAP();
				auto const& properties = o.is_map() ? o : no_properties;
				const auto it_val_e = properties.end();
				for (auto it_val = properties.begin(); it_val != it_val_e; ++it_val) {
					const auto field_key = it_val->str_view();
					auto const& val = it_val.value();
					constexpr static auto _ = phf::make_phf({
						hh(RESERVED_QUERYDSL_ORDER),
						hh(RESERVED_QUERYDSL_METRIC),
						hh(RESERVED_QUERYDSL_ICASE),
						hh(RESERVED_VALUE),
						// Reserved cast words
						hh(RESERVED_FLOAT),
						hh(RESERVED_POSITIVE),
						hh(RESERVED_INTEGER),
						hh(RESERVED_BOOLEAN),
						hh(RESERVED_TERM),
						hh(RESERVED_KEYWORD),
						hh(RESERVED_STRING),
						hh(RESERVED_TEXT),
						hh(RESERVED_DATETIME),
						hh(RESERVED_UUID),
						hh(RESERVED_EWKT),
						hh(RESERVED_POINT),
						hh(RESERVED_POLYGON),
						hh(RESERVED_CIRCLE),
						hh(RESERVED_CHULL),
						hh(RESERVED_MULTIPOINT),
						hh(RESERVED_MULTIPOLYGON),
						hh(RESERVED_MULTICIRCLE),
						hh(RESERVED_MULTICONVEX),
						hh(RESERVED_MULTICHULL),
						hh(RESERVED_GEO_COLLECTION),
						hh(RESERVED_GEO_INTERSECTION),
					});
					switch (_.fhh(field_key)) {
						case _.fhh(RESERVED_QUERYDSL_ORDER):
							if (!val.is_string()) {
								THROW(QueryDslError, "{} must be string (asc/desc) [{}]", RESERVED_QUERYDSL_ORDER, repr(val.to_string()));
							}
							if (strncasecmp(val.as_str().data(), QUERYDSL_DESC, sizeof(QUERYDSL_DESC)) == 0) {
								descending = true;
							}
							break;
						case _.fhh(RESERVED_QUERYDSL_METRIC):
							if (!val.is_string()) {
								THROW(QueryDslError, "{} must be string ({}) [{}]", RESERVED_QUERYDSL_METRIC, "levenshtein, leven, jarowinkler, jarow, sorensendice, sorensen, dice, jaccard, lcsubstr, lcs, lcsubsequence, lcsq, soundex, sound, jaro" ,repr(val.to_string()));
							}
							metric = val.str_view();
							break;
						case _.fhh(RESERVED_QUERYDSL_ICASE):
							if (!val.is_boolean()) {
								THROW(QueryDslError, "{} must be boolean [{}]", RESERVED_QUERYDSL_ICASE, repr(val.to_string()));
							}
							icase = val.as_boolean();
							break;
						case _.fhh(RESERVED_VALUE):
							if (value) {
								THROW(QueryDslError, "Value for field {} is already defined", field);
							}
							value = &val;
							break;
						// Scalar cast words: the reference value is the cast's operand
						case _.fhh(RESERVED_FLOAT):
						case _.fhh(RESERVED_POSITIVE):
						case _.fhh(RESERVED_INTEGER):
						case _.fhh(RESERVED_BOOLEAN):
						case _.fhh(RESERVED_TERM):  // FIXME: remove legacy term
						case _.fhh(RESERVED_KEYWORD):
						case _.fhh(RESERVED_STRING):  // FIXME: remove legacy string
						case _.fhh(RESERVED_TEXT):
						case _.fhh(RESERVED_DATETIME):
						case _.fhh(RESERVED_UUID):
							if (value) {
								THROW(QueryDslError, "Value for field {} is already defined", field);
							}
							value = &val;
							break;
						// Geo cast words: the geometry reads the word's own map
						case _.fhh(RESERVED_EWKT):
						case _.fhh(RESERVED_POINT):
						case _.fhh(RESERVED_POLYGON):
						case _.fhh(RESERVED_CIRCLE):
						case _.fhh(RESERVED_CHULL):
						case _.fhh(RESERVED_MULTIPOINT):
						case _.fhh(RESERVED_MULTIPOLYGON):
						case _.fhh(RESERVED_MULTICIRCLE):
						case _.fhh(RESERVED_MULTICONVEX):
						case _.fhh(RESERVED_MULTICHULL):
						case _.fhh(RESERVED_GEO_COLLECTION):
						case _.fhh(RESERVED_GEO_INTERSECTION):
							if (value) {
								THROW(QueryDslError, "Value for field {} is already defined", field);
							}
							value = &o;
							break;
						default:
							THROW(QueryDslError, "Invalid key: {}", repr(field_key));
					}
				}
				if (value) {
					switch (field_spc.get_type()) {
						case FieldType::floating:
							sorter->add_float(field_spc.slot, descending, Cast::cast(FieldType::floating, *value).f64());
							break;
						case FieldType::integer:
							sorter->add_integer(field_spc.slot, descending, Cast::cast(FieldType::integer, *value).i64());
							break;
						case FieldType::positive:
							sorter->add_positive(field_spc.slot, descending, Cast::cast(FieldType::positive, *value).u64());
							break;
						case FieldType::date:
						case FieldType::datetime:
							sorter->add_date(field_spc.slot, descending, Datetime::timestamp(Datetime::DatetimeParser(Cast::cast(FieldType::datetime, *value))));
							break;
						case FieldType::boolean:
							sorter->add_date(field_spc.slot, descending, Cast::cast(FieldType::boolean, *value).boolean());
							break;
						case FieldType::uuid:  // FIXME: Should UUID be here?
						case FieldType::keyword:
						case FieldType::text: {
							constexpr static auto _ = phf::make_phf({
								hh("levenshtein"),
								hh("leven"),
								hh("jarowinkler"),
								hh("jarow"),
								hh("sorensendice"),
								hh("sorensen"),
								hh("dice"),
								hh("jaccard"),
								hh("lcsubstr"),
								hh("lcs"),
								hh("lcsubsequence"),
								hh("lcsq"),
								hh("soundex"),
								hh("sound"),
								hh("doublemetaphone"),
								hh("dmetaphone"),
								hh("metaphone"),
								hh("jaro"),
							});
							switch (_.fhh(metric)) {
								case _.fhh("levenshtein"):
								case _.fhh("leven"):
									sorter->add_string_levenshtein(field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
								case _.fhh("jarowinkler"):
								case _.fhh("jarow"):
									sorter->add_string_jaro_winkler(field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
								case _.fhh("sorensendice"):
								case _.fhh("sorensen"):
								case _.fhh("dice"):
									sorter->add_string_sorensen_dice(field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
								case _.fhh("jaccard"):
									sorter->add_string_jaccard(field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
								case _.fhh("lcsubstr"):
								case _.fhh("lcs"):
									sorter->add_string_lcs(field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
								case _.fhh("lcsubsequence"):
								case _.fhh("lcsq"):
									sorter->add_string_lcsq(field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
								case _.fhh("soundex"):
								case _.fhh("sound"):
									sorter->add_string_soundex(field_spc.language, field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
								case _.fhh("doublemetaphone"):
								case _.fhh("dmetaphone"):
								case _.fhh("metaphone"):
									sorter->add_string_double_metaphone(field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
								case _.fhh("jaro"):
								default:
									sorter->add_string_jaro(field_spc.slot, descending, Cast::cast(FieldType::text, *value).str_view(), icase);
									break;
							}
							break;
						}
						case FieldType::empty:
							break;
						case FieldType::geo: {
							GeoSpatial geo(*value);
							auto centroids = geo.getGeometry()->getCentroids();
							if (!centroids.empty()) {
								sorter->add_geo(field_spc.slot, descending, std::move(centroids));
							}
							break;
						}
						default:
							THROW(QueryDslError, "Type '{}' must define a valid value", field_spc.get_str_type());
					}
				} else {
					switch (field_spc.get_type()) {
						case FieldType::empty:
							break;
						case FieldType::geo:
							THROW(QueryDslError, "Type '{}' must define a reference value", field_spc.get_str_type());
							break;
						default:
							sorter->add_serialize(field_spc.slot, descending);
							break;
					}
				}
			}
			break;
		}

		case MsgPack::Type::STR: {
			auto field = obj.str_view();
			if (field.empty()) {
				THROW(QueryDslError, "Invalid format '{}': must specify a field", RESERVED_QUERYDSL_SORT);
			}
			bool descending = false;
			switch (field.at(0)) {
				case '-':
					descending = true;
					[[fallthrough]];
				case '+':
					field.remove_prefix(1);
					break;
			}
			const auto field_spc = schema->get_slot_field(field);
			switch (field_spc.get_type()) {
				case FieldType::empty:
					break;
				case FieldType::geo:
					THROW(QueryDslError, "Type '{}' must define a reference value", field_spc.get_str_type());
					break;
				default:
					sorter->add_serialize(field_spc.slot, descending);
					break;
			}
			break;
		}

		default:
			THROW(QueryDslError, "Invalid format '{}': {}", RESERVED_QUERYDSL_SORT, repr(obj.to_string()));
	}
}

std::unique_ptr<Multi_MultiValueKeyMaker>
QueryDSL::get_sorter(const MsgPack& obj)
{
	L_CALL("QueryDSL::get_sorter({})", repr(obj.to_string()));

	auto sorter = std::make_unique<Multi_MultiValueKeyMaker>();
	if (obj.is_array()) {
		for (auto& o : obj) {
			get_sorter(sorter, o);
		}
	} else {
		get_sorter(sorter, obj);
	}
	return sorter;
}
