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

// The terms of a stored document (src/more_like_this.h): recomputed through the schema, they equal the terms
// indexing wrote, at the same positions, for every field type the schema indexes (A1); each is in the index
// with its statistics.

#include "test_harness.h"
#include "utils_node.h"

#include <signal.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "database/data.h"
#include "database/flags.h"
#include "database/handler.h"
#include "database/utils.h"
#include "endpoint.h"
#include "engine/error.h"
#include "engine/sync.h"
#include "manager.h"
#include "more_like_this.h"
#include "msgpack.h"
#include "opts.h"
#include "repr.hh"
#include "reserved/fields.h"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;

namespace {

const test_utils::ReservedPort node_port;

// A node in this process, in a data directory of its own.
class RunningNode {
public:
	RunningNode() {
		::signal(SIGPIPE, SIG_IGN);
		struct sigaction sa;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART | SA_SIGINFO;
		sa.sa_sigaction = traceback::collect_callstack_sig_handler;
		::sigaction(SIGUSR2, &sa, nullptr);
		const auto root = std::filesystem::current_path() / "more_like_this_data";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		std::vector<std::string> args = {"xapiand", "--port", std::to_string(node_port.port()), "--name", "mlt", "-D", root.string(), "--shards", "2", "--processors", "1"};
		std::vector<char*> argv;
		for (auto& arg : args) {
			argv.push_back(arg.data());
		}
		opts = parseOptions(static_cast<int>(argv.size()), argv.data());
		XapiandManager::make();
		thread_ = std::thread([this] {
			try {
				XapiandManager::manager()->run();
			} catch (const SystemExit&) {
			} catch (const engine::Error& e) {
				std::fprintf(stderr, "FAIL: the node's run threw engine::Error %s: %s\n", engine::to_string(e.kind), e.reason().c_str());
			} catch (const std::exception& e) {
				std::fprintf(stderr, "FAIL: the node's run threw %s\n", e.what());
			}
			exited_ = true;
		});
		const auto end = std::chrono::steady_clock::now() + 30s;
		while (!exited_.load() && XapiandManager::get_state() != XapiandManager::State::READY && std::chrono::steady_clock::now() < end) {
			std::this_thread::sleep_for(5ms);
		}
		ready_ = !exited_.load() && XapiandManager::get_state() == XapiandManager::State::READY;
	}

	~RunningNode() {
		if (auto manager = XapiandManager::manager()) {
			const auto now = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
			manager->shutdown(now, now);
		}
		if (thread_.joinable()) {
			thread_.join();
		}
		XapiandManager::reset();
	}

	bool ready() const { return ready_; }

private:
	std::thread thread_;
	bool ready_ = false;
	std::atomic<bool> exited_{false};
};

// The index's endpoints, created as a write's request creates it: the root records it first, so its shards open.
Endpoints
endpoints_of(const std::string& index)
{
	Endpoints endpoints;
	for (const auto& endpoint : engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(index), cluster::unrequested, true, nullptr, true))) {
		endpoints.add(endpoint);
	}
	return endpoints;
}

MsgPack
array(std::initializer_list<MsgPack> items)
{
	auto out = MsgPack::ARRAY();
	for (const auto& item : items) {
		out.push_back(item);
	}
	return out;
}

MsgPack
typed(const char* type, MsgPack value)
{
	return MsgPack({{"_type", type}, {"_value", std::move(value)}});
}

// One document per field type the schema indexes, and the shapes around them (arrays, nested objects, accuracy
// terms, guessed types, a namespace).
std::vector<std::pair<std::string, MsgPack>>
documents()
{
	return {
		{"keyword", MsgPack({{"f_keyword", typed("keyword", "Hello World")}})},
		{"text", MsgPack({{"f_text", MsgPack({{"_type", "text"}, {"_language", "en"}, {"_value", "The quick brown fox jumps over the lazy dog; the fox runs"}})}})},
		{"string", MsgPack({{"f_string", typed("string", "a short string with repeated words: string string")}})},
		{"integer", MsgPack({{"f_integer", typed("integer", -42)}})},
		{"positive", MsgPack({{"f_positive", typed("positive", 42)}})},
		{"floating", MsgPack({{"f_floating", typed("floating", 3.25)}})},
		{"boolean", MsgPack({{"f_boolean", typed("boolean", true)}})},
		{"date", MsgPack({{"f_date", typed("date", "2020-01-02")}})},
		{"datetime", MsgPack({{"f_datetime", typed("datetime", "2020-01-02T03:04:05.678")}})},
		{"time", MsgPack({{"f_time", typed("time", "10:11:12")}})},
		{"timedelta", MsgPack({{"f_timedelta", typed("timedelta", "+01:02:03")}})},
		{"uuid", MsgPack({{"f_uuid", typed("uuid", "5759b016-10c3-4526-a981-47d6a8dbb1b3")}})},
		{"geospatial", MsgPack({{"f_geospatial", typed("geospatial", "POINT(-100 20)")}})},
		{"accuracy", MsgPack({{"f_accuracy", MsgPack({{"_type", "integer"}, {"_accuracy", array({MsgPack(10), MsgPack(1000)})}, {"_value", 12345}})}})},
		{"array", MsgPack({{"f_array", array({MsgPack("one two"), MsgPack("three two"), MsgPack("four")})}})},
		{"nested", MsgPack({{"f_nested", MsgPack({{"inner", MsgPack({{"deep", "nested words here"}, {"n", 7}})}, {"b", false}})}})},
		{"guessed", MsgPack({{"words", "guessed text with words and words"}, {"n", 17}, {"x", 2.5}, {"when", "2021-03-04"}})},
		{"namespace", MsgPack({{"ns", MsgPack({{"_namespace", true}, {"k", "v"}, {"m", MsgPack({{"z", "deeper value"}})}})}})},
		{"mixed", MsgPack({{"title", "Mixed fields document"}, {"tags", array({MsgPack("red"), MsgPack("green")})}, {"score", 9}, {"geo", typed("geospatial", "POINT(10 10)")}})},
	};
}

std::string
describe(const std::vector<mlt::Term>& terms)
{
	std::string out;
	for (const auto& t : terms) {
		out += repr(t.field) + ":" + repr(t.term) + " wdf=" + std::to_string(t.wdf) + " pos=" + std::to_string(t.positions.size()) + "\n";
	}
	return out;
}

}  // namespace

// A1: for every document, the terms rebuilt from the stored document equal the terms of the document indexing
// wrote (the prepared document its write carries), positions included; each is in the index (df >= 1), and the
// statistics count every document.
static void test_terms_equal_indexing(RunningNode& node) {
	REQUIRE(node.ready());
	DatabaseHandler handler(endpoints_of("mlt_a1"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
	const auto docs = documents();
	std::vector<std::vector<mlt::Term>> written;
	for (const auto& [id, body] : docs) {
		engine::sync_wait(handler.index(MsgPack(id), UNKNOWN_REVISION, false, body, true, json_type));
		// The document a write of this body carries, prepared again now that the schema holds its fields.
		auto prepared = engine::sync_wait(handler.prepare(MsgPack(id), UNKNOWN_REVISION, false, body, json_type));
		written.push_back(mlt::terms_of(std::get<1>(prepared)));
	}
	for (std::size_t i = 0; i < docs.size(); ++i) {
		const auto& id = docs[i].first;
		const auto result = engine::sync_wait(mlt::document_terms(handler, id));
		std::vector<mlt::Term> rebuilt = result.terms;
		CHECK_EQ(result.doc_count, docs.size());
		std::size_t positioned = 0;
		for (auto& term : rebuilt) {
			CHECK_GE(term.df, 1u);
			CHECK_LE(term.df, docs.size());
			CHECK_GE(term.cf, static_cast<std::uint64_t>(term.wdf));
			positioned += term.positions.empty() ? 0 : 1;
			term.df = 0;
			term.cf = 0;
		}
		CHECK_FALSE(rebuilt.empty());
		if (rebuilt != written[i]) {
			std::fprintf(stderr, "  %s: rebuilt\n%s  written\n%s", id.c_str(), describe(rebuilt).c_str(), describe(written[i]).c_str());
		}
		CHECK_TRUE(rebuilt == written[i]);
		if (id == "text" || id == "string" || id == "array") {
			CHECK_GT(positioned, 0u);
		}
	}
}

// The statistics read the index: a term in two documents has df 2 and its frequencies summed, across shards.
static void test_statistics_across_documents(RunningNode& node) {
	REQUIRE(node.ready());
	DatabaseHandler handler(endpoints_of("mlt_stats"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
	const auto text = [](const char* value) {
		return MsgPack({{"t", MsgPack({{"_type", "text"}, {"_value", value}})}});
	};
	engine::sync_wait(handler.index(MsgPack("d1"), UNKNOWN_REVISION, false, text("apple apple banana"), true, json_type));
	engine::sync_wait(handler.index(MsgPack("d2"), UNKNOWN_REVISION, false, text("apple cherry"), true, json_type));
	engine::sync_wait(handler.index(MsgPack("d3"), UNKNOWN_REVISION, false, text("durian"), true, json_type));
	const auto result = engine::sync_wait(mlt::document_terms(handler, "d1"));
	CHECK_EQ(result.doc_count, 3u);
	std::size_t seen = 0;
	for (const auto& term : result.terms) {
		if (term.term == "apple") {
			++seen;
			CHECK_EQ(term.wdf, 2u);
			CHECK_TRUE((term.positions == std::vector<engine::termpos>{1, 2}));
			CHECK_EQ(term.df, 2u);
			CHECK_EQ(term.cf, 3u);
		} else if (term.term == "banana") {
			++seen;
			CHECK_EQ(term.wdf, 1u);
			CHECK_TRUE((term.positions == std::vector<engine::termpos>{3}));
			CHECK_EQ(term.df, 1u);
			CHECK_EQ(term.cf, 1u);
		}
	}
	CHECK_EQ(seen, 2u);
}

// A2: INFO's term list: per field and term, the frequency, the positions and the statistics.
static void test_info_terms(RunningNode& node) {
	REQUIRE(node.ready());
	DatabaseHandler handler(endpoints_of("mlt_info"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
	engine::sync_wait(handler.index(MsgPack("i1"), UNKNOWN_REVISION, false, MsgPack({{"t", typed("text", "red fish blue fish")}}), true, json_type));
	engine::sync_wait(handler.index(MsgPack("i2"), UNKNOWN_REVISION, false, MsgPack({{"t", typed("text", "one fish")}}), true, json_type));
	const auto info = engine::sync_wait(handler.get_document_info("i1", false, false));
	const auto& terms = info.at(mlt::INFO_TERMS);
	REQUIRE(terms.is_map());
	std::size_t fish = 0;
	for (auto field = terms.begin(); field != terms.end(); ++field) {
		const auto& by_term = field.value();
		if (by_term.find("fish") == by_term.end()) {
			continue;
		}
		++fish;
		const auto& entry = by_term.at("fish");
		CHECK_EQ(entry.at("term_freq").as_u64(), 2u);
		CHECK_EQ(entry.at("doc_freq").as_u64(), 2u);
		CHECK_EQ(entry.at("ttf").as_u64(), 3u);
		REQUIRE_EQ(entry.at("positions").size(), 2u);
		CHECK_EQ(entry.at("positions").at(0).as_u64(), 2u);
		CHECK_EQ(entry.at("positions").at(1).as_u64(), 4u);
		const auto& red = by_term.at("red");
		CHECK_EQ(red.at("doc_freq").as_u64(), 1u);
		CHECK_EQ(red.at("positions").at(0).as_u64(), 1u);
	}
	CHECK_EQ(fish, 1u);
}

// A5's per-document cap: a document whose analysis passes it is refused as a client error.
static void test_document_cap(RunningNode& node) {
	REQUIRE(node.ready());
	DatabaseHandler handler(endpoints_of("mlt_cap"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
	engine::sync_wait(handler.index(MsgPack("c1"), UNKNOWN_REVISION, false, MsgPack({{"t", typed("text", "one two three four five")}}), true, json_type));
	const auto all = engine::sync_wait(mlt::document_terms(handler, "c1"));
	REQUIRE(all.terms.size() >= 5u);
	CHECK_EQ(engine::sync_wait(mlt::document_terms(handler, "c1", all.terms.size())).terms.size(), all.terms.size());
	CHECK_THROW(engine::sync_wait(mlt::document_terms(handler, "c1", all.terms.size() - 1)), ClientError);
}

namespace {

// The ids (the `_id` of each hit) a search of `qdsl` (a DSL `_query`) or of `query` finds, in rank order.
std::vector<std::string>
ids_of(DatabaseHandler& handler, const MsgPack* qdsl, const std::vector<std::string>& query = {}, const mlt::Similar* similar = nullptr)
{
	query_field_t field;
	field.limit = 100;
	field.query = query;
	auto [result, unused, q] = engine::sync_wait(handler.get_mset(field, qdsl, nullptr, similar));
	std::vector<std::string> ids;
	for (const auto& hit : result.hits) {
		auto obj = engine::sync_wait(handler.get_document(hit.did).get_obj());
		ids.emplace_back(obj.at(ID_FIELD_NAME).str_view());
	}
	return ids;
}

std::vector<std::string>
sorted(std::vector<std::string> ids)
{
	std::sort(ids.begin(), ids.end());
	return ids;
}

void
index_corpus(DatabaseHandler& handler)
{
	const std::vector<std::pair<const char*, const char*>> corpus = {
		{"d1", "apple banana cherry"},
		{"d2", "apple banana durian"},
		{"d3", "apple banana"},
		{"d4", "zebra yak"},
		{"d5", "zebra yak xylophone"},
	};
	for (const auto& [id, text] : corpus) {
		engine::sync_wait(handler.index(MsgPack(id), UNKNOWN_REVISION, false, MsgPack({{"t", typed("text", text)}}), true, json_type));
	}
}

MsgPack
mlt_query(MsgPack params)
{
	return MsgPack({{"_query", MsgPack({{"_more_like_this", std::move(params)}})}});
}

}  // namespace

// A3: `_more_like_this` finds the documents that share the liked document's best terms, never the liked
// one unless `_include`; texts, `_unlike`, `_max_query_terms` and the refusals.
static void test_more_like_this_dsl(RunningNode& node) {
	REQUIRE(node.ready());
	DatabaseHandler handler(endpoints_of("mlt_dsl"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
	index_corpus(handler);
	const auto loose = [](MsgPack params) {
		params["_fields"] = "t";
		params["_min_term_freq"] = 1;
		params["_min_doc_freq"] = 1;
		return params;
	};
	auto q = mlt_query(loose(MsgPack({{"_like", MsgPack({{"_id", "d1"}})}})));
	CHECK_TRUE((sorted(ids_of(handler, &q)) == std::vector<std::string>{"d2", "d3"}));
	q = mlt_query(loose(MsgPack({{"_like", MsgPack({{"_id", "d1"}})}, {"_include", true}})));
	const auto with_d1 = ids_of(handler, &q);
	CHECK_TRUE(!with_d1.empty() && with_d1.front() == "d1");   // the only one with all three terms
	CHECK_EQ(with_d1.size(), 3u);
	q = mlt_query(loose(MsgPack({{"_like", "zebra"}})));
	CHECK_TRUE((sorted(ids_of(handler, &q)) == std::vector<std::string>{"d4", "d5"}));
	// Unliking d4 leaves d5's own term, which only d5 holds.
	q = mlt_query(loose(MsgPack({{"_like", MsgPack({{"_id", "d5"}})}, {"_unlike", MsgPack({{"_id", "d4"}})}, {"_include", true}})));
	CHECK_TRUE((ids_of(handler, &q) == std::vector<std::string>{"d5"}));
	// One term: cherry weighs most (df 1), and only d1, left out, holds it.
	q = mlt_query(loose(MsgPack({{"_like", MsgPack({{"_id", "d1"}})}, {"_max_query_terms", 1}})));
	CHECK_TRUE(ids_of(handler, &q).empty());
	// Elasticsearch's defaults (min_term_freq 2, min_doc_freq 5) leave nothing in a corpus this small.
	q = mlt_query(MsgPack({{"_like", MsgPack({{"_id", "d1"}})}, {"_fields", "t"}}));
	CHECK_TRUE(ids_of(handler, &q).empty());

	q = mlt_query(loose(MsgPack({{"_like", "zebra"}, {"_minimum_should_match", "30%"}})));
	CHECK_TRUE((sorted(ids_of(handler, &q)) == std::vector<std::string>{"d4", "d5"}));
	q = mlt_query(loose(MsgPack({{"_like", "zebra"}, {"_minimum_should_match", "most"}})));
	CHECK_THROW(ids_of(handler, &q), ClientError);
	q = mlt_query(MsgPack({{"_like", "zebra"}}));
	CHECK_THROW(ids_of(handler, &q), ClientError);            // a text needs fields
	q = mlt_query(loose(MsgPack({{"_like", "zebra"}, {"_bogus", 1}})));
	CHECK_THROW(ids_of(handler, &q), ClientError);
	q = mlt_query(loose(MsgPack({{"_like", "zebra"}, {"_max_query_terms", 65537}})));
	CHECK_THROW(ids_of(handler, &q), ClientError);            // A5's per-query cap
}

// A4: ?nearest searches with the best terms of the query's top hits; ?fuzzy adds them to the query.
static void test_nearest_and_fuzzy(RunningNode& node) {
	REQUIRE(node.ready());
	DatabaseHandler handler(endpoints_of("mlt_nearest"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
	index_corpus(handler);
	CHECK_TRUE((ids_of(handler, nullptr, {"t:xylophone"}) == std::vector<std::string>{"d5"}));
	mlt::Similar nearest;
	nearest.nearest.emplace();
	CHECK_TRUE((sorted(ids_of(handler, nullptr, {"t:xylophone"}, &nearest)) == std::vector<std::string>{"d4", "d5"}));
	mlt::Similar fuzzy;
	fuzzy.fuzzy.emplace();
	CHECK_TRUE((sorted(ids_of(handler, nullptr, {"t:durian"}, &fuzzy)) == std::vector<std::string>{"d2"}));
	// One term of the top hit: its rarest, xylophone, which finds d5 alone.
	nearest.nearest->n_term = 1;
	CHECK_TRUE((ids_of(handler, nullptr, {"t:xylophone"}, &nearest) == std::vector<std::string>{"d5"}));
	// A type no term has selects nothing: a nearest search of no terms finds nothing.
	mlt::Similar typed_nearest;
	typed_nearest.nearest.emplace().type = {"integer"};
	CHECK_TRUE(ids_of(handler, nullptr, {"t:xylophone"}, &typed_nearest).empty());
	// ?fuzzy keeps the query's own hits when the expansion has no terms.
	mlt::Similar typed_fuzzy;
	typed_fuzzy.fuzzy.emplace().type = {"integer"};
	CHECK_TRUE((ids_of(handler, nullptr, {"t:xylophone"}, &typed_fuzzy) == std::vector<std::string>{"d5"}));
	// Both, as alpha.10: nearest's terms instead of the query, OR fuzzy's, each from the query's top hits.
	mlt::Similar both;
	both.nearest.emplace().n_term = 1;                  // cherry: d1
	both.fuzzy.emplace();                               // cherry (apple and banana are too common): d1
	CHECK_TRUE((sorted(ids_of(handler, nullptr, {"t:cherry"}, &both)) == std::vector<std::string>{"d1"}));
	both.nearest->n_term = 10;                          // zebra, yak, xylophone: d4, d5
	both.fuzzy->n_term = 1;                             // xylophone: d5
	CHECK_TRUE((sorted(ids_of(handler, nullptr, {"t:xylophone"}, &both)) == std::vector<std::string>{"d4", "d5"}));
	both.nearest->type = {"integer"};                   // nearest has no terms: fuzzy's xylophone alone
	CHECK_TRUE((ids_of(handler, nullptr, {"t:xylophone"}, &both) == std::vector<std::string>{"d5"}));
	// A term in more than half the documents (apple and banana: 3 of 5) is not taken by ?nearest or ?fuzzy,
	// and is still taken by `_more_like_this` (test_more_like_this_dsl: d2 and d3 match d1 by them alone).
	mlt::Similar common;
	common.nearest.emplace();
	CHECK_TRUE((ids_of(handler, nullptr, {"t:cherry"}, &common) == std::vector<std::string>{"d1"}));
	common.fuzzy.emplace().n_rset = 1;
	common.nearest.reset();
	CHECK_TRUE((ids_of(handler, nullptr, {"t:cherry"}, &common) == std::vector<std::string>{"d1"}));
	mlt::Similar capped;
	capped.nearest.emplace().n_eset = 65537;
	CHECK_THROW(ids_of(handler, nullptr, {"t:xylophone"}, &capped), ClientError);
}

namespace {

// Whether `run` is refused for the liked terms' distinct count (not for anything else it reads).
template <typename Run>
bool
refused_for_terms(Run&& run)
{
	try {
		run();
	} catch (const ClientError& e) {
		return std::string_view(e.what()).find("distinct terms") != std::string_view::npos;
	} catch (...) {
	}
	return false;
}

// The distinct (field, term) pairs of the stored documents `ids`.
std::size_t
distinct_terms(DatabaseHandler& handler, const std::vector<std::string>& ids)
{
	std::set<std::pair<std::string, std::string>> seen;
	for (const auto& id : ids) {
		for (const auto& term : engine::sync_wait(mlt::document_terms(handler, id)).terms) {
			seen.emplace(term.field, term.term);
		}
	}
	return seen.size();
}

}  // namespace

// L1/L2: the cap on the liked terms counts distinct terms as they are read, and refuses the moment it
// is passed, before the next document is read, in `_more_like_this` and in ?nearest and ?fuzzy.
static void test_liked_terms_cap(RunningNode& node) {
	REQUIRE(node.ready());
	DatabaseHandler handler(endpoints_of("mlt_liked_cap"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
	index_corpus(handler);
	const auto like = [&](std::vector<std::string> ids, std::size_t cap) {
		auto liked = MsgPack::ARRAY();
		for (const auto& id : ids) {
			liked.push_back(MsgPack({{"_id", id}}));
		}
		MsgPack params({{"_like", liked}, {"_min_term_freq", 1}, {"_min_doc_freq", 1}});
		return [&handler, params, cap] {
			engine::sync_wait(mlt::more_like_this_query(handler, mlt::parse_more_like_this(params), cap));
		};
	};
	const auto both = distinct_terms(handler, {"d1", "d4"});
	REQUIRE(both > distinct_terms(handler, {"d1"}));
	like({"d1", "d4"}, both)();                                                   // at the cap: accepted
	CHECK_TRUE(refused_for_terms(like({"d1", "d4"}, both - 1)));
	// Refused while reading d4: "missing" is never read (it would be a 404).
	CHECK_TRUE(refused_for_terms(like({"d1", "d4", "missing"}, both - 1)));
	// The same terms in each document count once.
	like({"d1", "d1", "d1"}, distinct_terms(handler, {"d1"}))();

	const auto expand = [&](std::size_t cap) {
		mlt::Similar similar;
		similar.nearest.emplace();
		return [&handler, similar, cap] {
			engine::sync_wait(mlt::similar_query(handler, engine::Query::match_all(), similar, cap));
		};
	};
	const auto all = distinct_terms(handler, {"d1", "d2", "d3", "d4", "d5"});
	expand(all)();
	CHECK_TRUE(refused_for_terms(expand(all - 1)));
	mlt::Similar fuzzy;
	fuzzy.fuzzy.emplace();
	CHECK_TRUE(refused_for_terms([&] { engine::sync_wait(mlt::similar_query(handler, engine::Query::match_all(), fuzzy, all - 1)); }));
}

// L3: a field no document has is refused by ?nearest and ?fuzzy as `_fields` refuses it.
static void test_similar_unknown_field(RunningNode& node) {
	REQUIRE(node.ready());
	DatabaseHandler handler(endpoints_of("mlt_unknown_field"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
	index_corpus(handler);
	mlt::Similar nearest;
	nearest.nearest.emplace().field = {"nosuchfield"};
	CHECK_THROW(ids_of(handler, nullptr, {"t:xylophone"}, &nearest), ClientError);
	mlt::Similar fuzzy;
	fuzzy.fuzzy.emplace().field = {"t", "nosuchfield"};
	CHECK_THROW(ids_of(handler, nullptr, {"t:xylophone"}, &fuzzy), ClientError);
	auto q = mlt_query(MsgPack({{"_like", "zebra"}, {"_fields", "nosuchfield"}}));
	CHECK_THROW(ids_of(handler, &q), ClientError);            // `_fields` refuses it the same way
	mlt::Similar known;
	known.nearest.emplace().field = {"t"};
	CHECK_TRUE((sorted(ids_of(handler, nullptr, {"t:xylophone"}, &known)) == std::vector<std::string>{"d4", "d5"}));
}

namespace {

// Runs one case: an error escaping it is a failure that names the case and the error.
void guarded(const char* name, void (*fn)(RunningNode&), RunningNode& node) {
	std::fprintf(stderr, "case %s\n", name);
	try {
		fn(node);
	} catch (const engine::Error& e) {
		++testh::failures;
		std::fprintf(stderr, "FAIL: %s threw engine::Error %s: %s\n", name, engine::to_string(e.kind), e.reason().c_str());
	} catch (const std::exception& e) {
		++testh::failures;
		std::fprintf(stderr, "FAIL: %s threw %s\n", name, e.what());
	}
}

}  // namespace

int main() {
	{
		RunningNode node;
		guarded("test_terms_equal_indexing", test_terms_equal_indexing, node);
		guarded("test_statistics_across_documents", test_statistics_across_documents, node);
		guarded("test_document_cap", test_document_cap, node);
		guarded("test_info_terms", test_info_terms, node);
		guarded("test_more_like_this_dsl", test_more_like_this_dsl, node);
		guarded("test_nearest_and_fuzzy", test_nearest_and_fuzzy, node);
		guarded("test_liked_terms_cap", test_liked_terms_cap, node);
		guarded("test_similar_unknown_field", test_similar_unknown_field, node);
		std::fprintf(stderr, "case (the node's stop)\n");
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
