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

// Counts and searches score only what they return (docs/perf/query-floor.md, A1): a search whose body asks for no
// aggregations runs without a spy, and a count asks for no hits. Those paths weigh no match, and their totals, hits
// and `_doc_count` equal the paths that weigh every match. A node's count asks the engine for no hits, whatever
// offset and limit it is given, and its totals are the search's.

#include "test_harness.h"
#include "utils_node.h"

#include <signal.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "database/data.h"
#include "database/flags.h"
#include "database/handler.h"
#include "database/utils.h"
#include "endpoint.h"
#include "engine/callbacks.h"
#include "engine/open.h"
#include "engine/query.h"
#include "engine/search.h"
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "opts.h"
#include "reserved/aggregations.h"
#include "reserved/query_dsl.h"
#include "server/search_views.h"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;

namespace {

constexpr engine::valueno SLOT = 5;

std::atomic<std::uint64_t> weighed{0};

// Accepts a value in [lo, hi] and counts each weight the search asks of it: a weighed match is a scored match.
class CountingRange final : public engine::PostingSource {
public:
	CountingRange(std::string lo, std::string hi) : lo_(std::move(lo)), hi_(std::move(hi)) { }
	engine::valueno slot() const override { return SLOT; }
	bool accept(std::string_view value) const override { return value >= lo_ && value <= hi_; }
	double weight(std::string_view value) const override {
		weighed.fetch_add(1, std::memory_order_relaxed);
		return value.empty() ? 0.0 : 0.25 * (value.front() - 'a' + 1);
	}
	double max_weight() const override { return 7.0; }
	std::unique_ptr<engine::PostingSource> clone() const override { return std::make_unique<CountingRange>(lo_, hi_); }
	std::string name() const override { return "CountingRange"; }
	std::string serialize() const override { return lo_ + '\0' + hi_; }
	std::unique_ptr<engine::PostingSource> unserialize(std::string_view s) const override {
		const auto cut = s.find('\0');
		return std::make_unique<CountingRange>(std::string(s.substr(0, cut)), std::string(s.substr(cut + 1)));
	}
	std::string description() const override { return "CountingRange(" + lo_ + ", " + hi_ + ")"; }

private:
	std::string lo_, hi_;
};

// Sees every match, as the aggregation spy does to count `_doc_count`.
class Seen final : public engine::MatchSpy {
public:
	std::uint64_t seen = 0;
	void see(const engine::DocView&, double) override { ++seen; }
	std::unique_ptr<engine::MatchSpy> clone() const override { return std::make_unique<Seen>(); }
	std::string name() const override { return "Seen"; }
	std::string serialize() const override { return ""; }
	std::unique_ptr<engine::MatchSpy> unserialize(std::string_view) const override { return std::make_unique<Seen>(); }
	std::string serialize_results() const override { return std::to_string(seen); }
	void merge_results(std::string_view s) override { seen += std::stoull(std::string(s)); }
	std::string description() const override { return "Seen"; }
};

struct Index {
	std::vector<std::unique_ptr<engine::Shard>> owned;
	std::vector<engine::Shard*> shards() const {
		std::vector<engine::Shard*> list;
		for (const auto& s : owned) { list.push_back(s.get()); }
		return list;
	}
};

// `shards` shards of 300 documents each, written in three commits (three segments), every eleventh then erased.
Index build(int shards) {
	Index index;
	for (int s = 0; s < shards; ++s) {
		const auto path = (std::filesystem::current_path() / ("query_floor_count_" + std::to_string(shards) + "_" + std::to_string(s) + ".db")).string();
		std::filesystem::remove_all(path);
		index.owned.push_back(engine::sync_wait(engine::open_local(path, true, true)).shard);
		auto& shard = *index.owned.back();
		std::vector<engine::docid> dids;
		for (int commit = 0; commit < 3; ++commit) {
			for (int n = 0; n < 100; ++n) {
				const int i = commit * 100 + n;
				engine::Document doc;
				doc.set_key("Q" + std::to_string(s) + "_" + std::to_string(i));
				doc.add_value(SLOT, std::string(1, static_cast<char>('a' + (i * 7 + s) % 26)));
				doc.add_term(doc.field("f"), "t" + std::to_string(i % 3), 1 + static_cast<engine::termcount>(i % 4));
				if (i % 5 == 0) {
					doc.add_term(doc.field("f"), "rare", 1);
				}
				doc.set_data("d" + std::to_string(i));
				dids.push_back(engine::sync_wait(shard.add(doc, {})).did);
			}
			engine::sync_wait(shard.commit(engine::Transaction::none));
		}
		for (std::size_t i = 0; i < dids.size(); i += 11) {
			engine::sync_wait(shard.erase(dids[i], false, std::nullopt));
		}
		engine::sync_wait(shard.commit(engine::Transaction::none));
	}
	return index;
}

engine::Query range(const char* lo, const char* hi) {
	return engine::Query::source(std::make_unique<CountingRange>(lo, hi));
}

// The harness's shapes: a range alone, a range filtering or joining terms, and terms alone.
std::vector<std::pair<std::string, engine::Query>> queries() {
	std::vector<std::pair<std::string, engine::Query>> list;
	list.emplace_back("range", range("c", "p"));
	list.emplace_back("narrow range", range("k", "k"));
	list.emplace_back("term AND range", engine::Query::combine(engine::Op::AND, engine::Query::term("f", "t0"), range("e", "w")));
	list.emplace_back("term FILTER range", engine::Query::combine(engine::Op::FILTER, engine::Query::term("f", "t1"), range("a", "m")));
	list.emplace_back("terms OR range", engine::Query::combine(engine::Op::OR, engine::Query::term("f", "rare"), range("x", "z")));
	list.emplace_back("terms", engine::Query::combine(engine::Op::OR, engine::Query::term("f", "t2"), engine::Query::term("f", "rare")));
	return list;
}

struct Run {
	engine::SearchResult result;
	std::uint64_t weighed = 0;
	std::uint64_t seen = 0;
};

Run search(const Index& index, const engine::Query& query, engine::doccount first, engine::doccount maxitems, bool spy) {
	auto prepared = engine::prepare(query);
	Seen seen;
	engine::SearchRequest request;
	request.query = prepared.get();
	request.first = first;
	request.maxitems = maxitems;
	if (spy) {
		request.spy = &seen;
		request.check_at_least = engine::CHECK_ALL;   // as the handler sets it under a spy
	}
	weighed.store(0);
	Run run;
	run.result = engine::sync_wait(engine::search(index.shards(), request));
	run.weighed = weighed.load();
	run.seen = seen.seen;
	return run;
}

bool same_hits(const engine::SearchResult& a, const engine::SearchResult& b) {
	if (a.hits.size() != b.hits.size()) {
		return false;
	}
	for (std::size_t i = 0; i < a.hits.size(); ++i) {
		if (a.hits[i].did != b.hits[i].did || a.hits[i].weight != b.hits[i].weight || a.hits[i].rank != b.hits[i].rank || a.hits[i].percent != b.hits[i].percent) {
			return false;
		}
	}
	return true;
}

// The paths the views take weigh no match where the query has nothing to return, and agree with the paths that weigh
// every match: a count's total with a top 10's, and a spy-less search's total, hits and `_doc_count` with a spy's.
void check_paths(int shards) {
	const auto index = build(shards);
	for (const auto& [name, query] : queries()) {
		const bool sourced = name.find("range") != std::string::npos;
		const auto count = search(index, query, 0, 0, false);         // a count now: no hits asked
		const auto counted = search(index, query, 0, 10, false);      // a count before: the default limit of 10
		const auto plain = search(index, query, 3, 10, false);        // a search without aggregations now
		const auto spied = search(index, query, 3, 10, true);         // the same search before: a spy on every match
		if (count.weighed != 0 || (sourced && (counted.weighed == 0 || spied.weighed == 0))) {
			std::fprintf(stderr, "  %d shards, %s: weighed count %llu, top 10 %llu, spied %llu\n", shards, name.c_str(),
				static_cast<unsigned long long>(count.weighed), static_cast<unsigned long long>(counted.weighed), static_cast<unsigned long long>(spied.weighed));
		}
		CHECK_EQ(count.weighed, 0u);
		CHECK(count.result.hits.empty());
		if (sourced) {
			CHECK_GT(counted.weighed, 0u);
			CHECK_GT(spied.weighed, 0u);
			CHECK_GT(count.result.estimated, 0u);
		}
		CHECK_EQ(count.result.estimated, counted.result.estimated);
		CHECK_EQ(count.result.estimated, plain.result.estimated);
		CHECK_EQ(plain.result.estimated, spied.result.estimated);
		CHECK_EQ(static_cast<std::uint64_t>(plain.result.estimated), spied.seen);   // the spy's `_doc_count`
		CHECK(same_hits(plain.result, spied.result));
	}
}

void test_paths_one_shard() {
	check_paths(1);
}

void test_paths_three_shards() {
	check_paths(3);
}

// Only aggregations and a collapse need the spy; a body that asks for neither runs without one.
void test_search_needs_spy_only_for_aggregations() {
	query_field_t plain;
	CHECK(!needs_aggregation_spy(MsgPack::MAP(), plain));
	CHECK(!needs_aggregation_spy(MsgPack({ { RESERVED_QUERYDSL_QUERY, "*" } }), plain));
	CHECK(!needs_aggregation_spy(MsgPack({ { RESERVED_QUERYDSL_QUERY, "size:1..9" }, { RESERVED_QUERYDSL_LIMIT, 10 }, { RESERVED_QUERYDSL_OFFSET, 2 } }), plain));
	CHECK(needs_aggregation_spy(MsgPack({ { RESERVED_AGGS_AGGS, MsgPack::MAP() } }), plain));
	MsgPack aggregations = MsgPack::MAP();
	aggregations[RESERVED_AGGS_AGGREGATIONS]["a"]["_count"]["_field"] = "size";
	CHECK(needs_aggregation_spy(aggregations, plain));
	query_field_t collapsed;
	collapsed.collapse = "size";
	CHECK(needs_aggregation_spy(MsgPack({ { RESERVED_QUERYDSL_QUERY, "*" } }), collapsed));
}

const test_utils::ReservedPort node_port;

// A node in this process, over two shards, in a data directory of its own.
class RunningNode {
public:
	RunningNode() {
		::signal(SIGPIPE, SIG_IGN);
		struct sigaction sa;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART | SA_SIGINFO;
		sa.sa_sigaction = traceback::collect_callstack_sig_handler;
		::sigaction(SIGUSR2, &sa, nullptr);
		const auto root = std::filesystem::current_path() / "query_floor_count_data";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		std::vector<std::string> args = {"xapiand", "--port", std::to_string(node_port.port()), "--name", "floor", "-D", root.string(), "--shards", "2", "--processors", "1"};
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

// The index's endpoints, created as a write's request creates them.
Endpoints endpoints_of(const std::string& index) {
	Endpoints endpoints;
	for (const auto& endpoint : engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(index), cluster::unrequested, true, nullptr, true))) {
		endpoints.add(endpoint);
	}
	return endpoints;
}

MsgPack size_range(int from, int to) {
	auto body = MsgPack::MAP();
	body["_query"]["size"]["_in"]["_range"]["_from"] = from;
	body["_query"]["size"]["_in"]["_range"]["_to"] = to;
	return body;
}

engine::SearchResult run(DatabaseHandler& handler, const query_field_t& query_field, const MsgPack* body) {
	return std::get<0>(engine::sync_wait(handler.get_mset(query_field, body, nullptr, nullptr)));
}

// Whatever offset and limit the URL or the body ask, a count returns no hit and the search's total, and scores no
// match: over a range, a query string, a sort (the URL's or the body's) and a collapse (whose total is its groups').
void test_count_asks_for_no_hits() {
	RunningNode node;
	REQUIRE(node.ready());
	{
		DatabaseHandler writer(endpoints_of("floor_count"), cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
		for (int i = 0; i < 60; ++i) {
			const auto doc = MsgPack({ { "size", i }, { "kind", i % 3 == 0 ? "a" : "b" } });
			engine::sync_wait(writer.index(MsgPack(std::to_string(i)), UNKNOWN_REVISION, false, doc, i == 59, json_type));
		}
	}
	DatabaseHandler handler(endpoints_of("floor_count"), cluster::unrequested, DB_OPEN);

	const auto range = size_range(10, 40);
	auto windowed = range;
	windowed[RESERVED_QUERYDSL_OFFSET] = 2;
	windowed[RESERVED_QUERYDSL_LIMIT] = 20;

	query_field_t search;
	const auto found = run(handler, search, &range);
	CHECK_EQ(found.estimated, 31u);
	CHECK_EQ(found.hits.size(), 31u);

	query_field_t count;
	count.count = true;
	const auto counted = run(handler, count, &range);
	CHECK(counted.hits.empty());
	CHECK_EQ(counted.estimated, found.estimated);

	query_field_t url_window = count;   // the URL's default of 10, and an offset
	url_window.offset = 3;
	url_window.limit = 10;
	const auto by_url = run(handler, url_window, &range);
	CHECK(by_url.hits.empty());
	CHECK_EQ(by_url.estimated, found.estimated);

	const auto by_body = run(handler, url_window, &windowed);
	CHECK(by_body.hits.empty());
	CHECK_EQ(by_body.estimated, found.estimated);
	CHECK_EQ(run(handler, search, &windowed).hits.size(), 20u);

	query_field_t terms = url_window;   // a query string, no body
	terms.query = {"kind:a"};
	const auto by_terms = run(handler, terms, nullptr);
	CHECK(by_terms.hits.empty());
	CHECK_EQ(by_terms.estimated, 20u);

	// A sorted search scores every match (its heaviest weight is `top`); a sorted count scores none.
	query_field_t sorted_search;
	sorted_search.query = {"kind:a"};
	sorted_search.sort = {"-size"};
	CHECK_GT(run(handler, sorted_search, nullptr).top, 0.0);
	CHECK_EQ(by_terms.top, 0.0);
	query_field_t sorted = terms;
	sorted.sort = {"-size"};
	const auto by_sort = run(handler, sorted, nullptr);
	CHECK(by_sort.hits.empty());
	CHECK_EQ(by_sort.estimated, 20u);
	CHECK_EQ(by_sort.top, 0.0);
	auto sorted_body = windowed;
	sorted_body[RESERVED_QUERYDSL_SORT] = "size";
	const auto by_body_sort = run(handler, url_window, &sorted_body);
	CHECK(by_body_sort.hits.empty());
	CHECK_EQ(by_body_sort.estimated, found.estimated);

	query_field_t collapsed = url_window;
	collapsed.collapse = "kind";
	query_field_t collapsed_search;
	collapsed_search.collapse = "kind";
	const auto groups = run(handler, collapsed_search, &range);
	CHECK_EQ(groups.estimated, 2u);
	const auto by_collapse = run(handler, collapsed, &range);
	CHECK(by_collapse.hits.empty());
	CHECK_EQ(by_collapse.estimated, groups.estimated);
}

}  // namespace

TEST_MAIN(
	test_paths_one_shard,
	test_paths_three_shards,
	test_search_needs_spy_only_for_aggregations,
	test_count_asks_for_no_hits
)
