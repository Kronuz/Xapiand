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

#include "cluster/search.h"

#include <algorithm>      // for std::max, std::min
#include <exception>      // for std::exception_ptr, std::current_exception, std::rethrow_exception
#include <map>            // for std::map
#include <memory>         // for std::unique_ptr
#include <optional>       // for std::optional
#include <string_view>    // for std::string_view
#include <utility>        // for std::move

#include "cluster/deadline.h"  // for share
#include "engine/error.h"  // for Error, errc

namespace cluster {

namespace {

// The index of each shard of a part, for SearchRequest::index_of.
std::vector<std::uint32_t>
index_of(const std::vector<PartShard>& shards)
{
	std::vector<std::uint32_t> out;
	out.reserve(shards.size());
	for (const auto& shard : shards) {
		out.push_back(shard.index);
	}
	return out;
}

task::task<std::vector<engine::Shard*>>
held(LocalShards& local, const std::vector<PartShard>& shards, std::span<const std::string> indexes)
{
	std::vector<engine::Shard*> engines;
	engines.reserve(shards.size());
	for (const auto& shard : shards) {
		if (shard.index >= indexes.size()) {
			throw engine::Error(engine::errc::invalid, "A part names an index the search does not");
		}
		auto* engine = co_await local.shard(shard, indexes[shard.index]);
		if (engine == nullptr) {
			throw engine::Error(engine::errc::not_found, "This node does not hold group " + std::to_string(shard.group) + " at incarnation " + std::to_string(shard.incarnation));
		}
		engines.push_back(engine);
	}
	co_return engines;
}

}  // namespace


task::task<std::vector<engine::IndexStatistics>>
serve_stats(LocalShards& local, const StatsPart& part)
{
	const auto engines = co_await held(local, part.shards, part.indexes);
	const auto indexes = index_of(part.shards);
	co_return co_await engine::gather(engines, *part.query, indexes);
}


task::task<PartAnswer>
serve_search(LocalShards& local, const SearchPart& part)
{
	const auto engines = co_await held(local, part.shards, part.indexes);
	const auto indexes = index_of(part.shards);
	engine::SearchRequest request = *part.request;
	request.index_of = indexes;
	std::unique_ptr<engine::MatchSpy> spy;
	if (part.request->spy != nullptr) {
		spy = part.request->spy->clone();
		request.spy = spy.get();
	}
	PartAnswer answer;
	answer.result = co_await engine::search(engines, request);
	if (spy) {
		answer.aggregations = spy->serialize_results();
	}
	co_return answer;
}


namespace {

// A shard of the search: where it is, and which of its replicas is asked.
struct Slot {
	std::string_view index;
	std::size_t shard = 0;
	PartShard part;
	std::vector<NodeId> order;   // replica_order()
	std::size_t at = 0;          // the replica asked now
	bool failed = false;
	NodeId last = 0;
	std::string reason;
};

std::string
describe(const std::exception_ptr& error)
{
	try {
		std::rethrow_exception(error);
	} catch (const engine::Error& e) {
		return std::string(engine::to_string(e.kind)) + ": " + e.reason();
	} catch (const std::exception& e) {
		return e.what();
	} catch (...) {
		return "unknown failure";
	}
}

// True for a failure that is the request's, not the replica's: the search ends with it.
bool
the_requests(const std::exception_ptr& error)
{
	try {
		std::rethrow_exception(error);
	} catch (const engine::Error& e) {
		return e.kind == engine::errc::syntax;
	} catch (...) {
		return false;
	}
}

// The attempts `slot` can still make from `attempt` of this round and in each of the `later` rounds: two a round at
// most, one for each replica left in its order.
std::size_t
possible(const Slot& slot, int attempt, std::size_t later)
{
	const auto left = slot.order.size() - slot.at;
	return std::min<std::size_t>(std::size_t(2 - attempt), left) + later * std::min<std::size_t>(2, left);
}

template <class Answer>
struct Outcome {
	std::optional<Answer> answer;
	std::exception_ptr error;
};

template <class Answer>
task::task<Outcome<Answer>>
caught(task::task<Answer> ask)
{
	Outcome<Answer> outcome;
	try {
		outcome.answer = co_await std::move(ask);
	} catch (...) {
		outcome.error = std::current_exception();
	}
	co_return outcome;
}

// One round: each node is asked for the live slots it serves now, all at once; the slots of a node
// that failed move to their next replica and are asked once more, and fail for good after that.
// `ask(node, slots)` makes the ask, `take(node, slots, answer)` keeps an answer; a take that throws
// ends the search, since what it kept of the answer cannot be taken back.
// Each node's ask ends by an equal share of what remains to `deadline`, counting the attempts its slots can still make
// in this round and the `later` rounds after it: a slot with no next replica makes no second attempt, so a last one
// gets everything left.
template <class Answer, class Ask, class Take>
task::task<void>
round(std::vector<Slot>& slots, Clock::time_point deadline, std::size_t later, const Ask& ask, const Take& take)
{
	std::vector<std::size_t> pending;
	for (std::size_t i = 0; i < slots.size(); ++i) {
		if (!slots[i].failed) {
			pending.push_back(i);
		}
	}
	for (int attempt = 0; attempt < 2 && !pending.empty(); ++attempt) {
		std::map<NodeId, std::vector<std::size_t>> by_node;
		for (const auto i : pending) {
			by_node[slots[i].order[slots[i].at]].push_back(i);
		}
		std::vector<task::task<Outcome<Answer>>> asks;
		asks.reserve(by_node.size());
		for (const auto& [node, mine] : by_node) {
			std::size_t waits = 1;
			for (const auto i : mine) {
				waits = std::max(waits, possible(slots[i], attempt, later));
			}
			asks.push_back(caught<Answer>(ask(node, mine, share(deadline, waits))));
		}
		auto outcomes = co_await task::when_all(std::move(asks));
		pending.clear();
		std::size_t k = 0;
		for (const auto& [node, mine] : by_node) {
			auto& outcome = outcomes[k++];
			if (!outcome.error) {
				take(node, mine, std::move(*outcome.answer));
				continue;
			}
			if (the_requests(outcome.error)) {
				std::rethrow_exception(outcome.error);
			}
			const auto reason = describe(outcome.error);
			for (const auto i : mine) {
				auto& slot = slots[i];
				slot.last = node;
				slot.reason = reason;
				if (attempt == 0 && slot.at + 1 < slot.order.size()) {
					++slot.at;
					pending.push_back(i);
				} else {
					slot.failed = true;
				}
			}
		}
	}
}

std::vector<PartShard>
parts_of(const std::vector<Slot>& slots, const std::vector<std::size_t>& mine)
{
	std::vector<PartShard> shards;
	shards.reserve(mine.size());
	for (const auto i : mine) {
		shards.push_back(slots[i].part);
	}
	return shards;
}

// The shards in the order one node numbers them: each index's in shard order, the indexes as named.
// The shards' reads end by `by`.
task::task<std::vector<Slot>>
slots_of(const ShardMapView& map, std::span<const std::string> indexes, Clock::time_point by)
{
	std::vector<Slot> slots;
	for (std::size_t n = 0; n < indexes.size(); ++n) {
		const auto read = co_await map.shards(indexes[n], by);
		if (read.outcome == IndexShards::Outcome::absent) {
			continue;
		}
		if (read.outcome != IndexShards::Outcome::present) {
			// No answer names no shard: the index is one failed slot, never a silent part of the result.
			Slot slot;
			slot.index = indexes[n];
			slot.part = {0, 0, slots.size(), static_cast<std::uint32_t>(n), 0, 0};
			slot.failed = true;
			slot.reason = "the root did not answer the index's shards";
			slots.push_back(std::move(slot));
			continue;
		}
		const auto& shards = read.shards;
		for (std::size_t s = 0; s < shards.size(); ++s) {
			Slot slot;
			slot.index = indexes[n];
			slot.shard = s;
			slot.part = {shards[s].group, shards[s].incarnation, slots.size(), static_cast<std::uint32_t>(n),
				static_cast<std::uint32_t>(s), static_cast<std::uint32_t>(shards.size())};
			slot.order = replica_order(map, shards[s]);
			if (slot.order.empty()) {
				slot.failed = true;
				slot.reason = "no replica holds the shard";
			} else if (slot.order.front() != map.self() && !map.up(slot.order.front())) {
				// replica_order puts down nodes last: every replica is down, so no ask waits out its attempt.
				slot.failed = true;
				slot.last = slot.order.front();
				slot.reason = "node down";
			}
			slots.push_back(std::move(slot));
		}
	}
	co_return slots;
}

std::vector<ShardFailure>
failures(const std::vector<Slot>& slots)
{
	std::vector<ShardFailure> failed;
	for (const auto& slot : slots) {
		if (slot.failed) {
			failed.push_back({std::string(slot.index), slot.shard, slot.last, slot.reason});
		}
	}
	return failed;
}

// Statistics: one replica of each live slot answers, and the sums by index (finished) weigh every part.
task::task<std::vector<engine::IndexStatistics>>
gathered(std::vector<Slot>& slots, Nodes& nodes, std::span<const std::string> indexes, const engine::PreparedQuery& query, Clock::time_point deadline, std::size_t later)
{
	std::vector<engine::IndexStatistics> sums(indexes.size());
	std::vector<bool> answered(indexes.size(), false);
	const auto stats_ask = [&](NodeId node, const std::vector<std::size_t>& mine, Clock::time_point by) {
		StatsPart part{&query, parts_of(slots, mine), by, indexes};
		return [](Nodes& nodes, NodeId node, StatsPart part) -> task::task<std::vector<engine::IndexStatistics>> {
			co_return co_await nodes.stats(node, part);
		}(nodes, node, std::move(part));
	};
	const auto stats_take = [&](NodeId, const std::vector<std::size_t>& mine, std::vector<engine::IndexStatistics> answer) {
		// One entry per index of the part, in its shards' order.
		std::vector<std::uint32_t> numbers;
		for (const auto i : mine) {
			if (numbers.empty() || numbers.back() != slots[i].part.index) {
				numbers.push_back(slots[i].part.index);
			}
		}
		if (answer.size() != numbers.size()) {
			throw engine::Error(engine::errc::internal, "A node answered statistics for other indexes");
		}
		for (std::size_t k = 0; k < numbers.size(); ++k) {
			sums[numbers[k]] += answer[k];
			answered[numbers[k]] = true;
		}
	};
	co_await round<std::vector<engine::IndexStatistics>>(slots, deadline, later, stats_ask, stats_take);
	for (std::size_t n = 0; n < sums.size(); ++n) {
		if (answered[n]) {
			engine::finish(query, sums[n]);
		}
	}
	co_return sums;
}

}  // namespace


task::task<StatisticsResult>
statistics(const ShardMapView& map, Nodes& nodes, std::span<const std::string> indexes, const engine::PreparedQuery& query, Clock::time_point deadline)
{
	// The shards' reads, then the round's two attempts.
	auto slots = co_await slots_of(map, indexes, share(deadline, 3));
	StatisticsResult out;
	out.sums = co_await gathered(slots, nodes, indexes, query, deadline, 0);
	out.failed = failures(slots);
	co_return out;
}


task::task<FanoutResult>
search(const ShardMapView& map, Nodes& nodes, std::span<const std::string> indexes, const engine::SearchRequest& request, Clock::time_point deadline)
{
	// The shards' reads, then two rounds of two attempts each.
	auto slots = co_await slots_of(map, indexes, share(deadline, 5));
	FanoutResult out;
	out.total = slots.size();
	const auto account = [&](FanoutResult& result) {
		result.failed = failures(slots);
		result.successful = result.total - result.failed.size();
	};
	if (request.query == nullptr || request.query->empty() || slots.empty()) {
		account(out);
		co_return out;
	}
	const auto sums = co_await gathered(slots, nodes, indexes, *request.query, deadline, 1);

	// The search: the same replicas, the merged statistics, the parts merged as one search's batches.
	engine::Merge merge(slots.size(), request);
	engine::SearchRequest part_request = merge.part();
	part_request.index_of = {};
	part_request.statistics = sums;
	const auto search_ask = [&](NodeId node, const std::vector<std::size_t>& mine, Clock::time_point by) {
		SearchPart part{&part_request, parts_of(slots, mine), by, indexes};
		return [](Nodes& nodes, NodeId node, SearchPart part) -> task::task<PartAnswer> {
			co_return co_await nodes.search(node, part);
		}(nodes, node, std::move(part));
	};
	// Each part's documents by the hit's id in the whole search: a part numbers its hits over its own shards.
	std::map<engine::hitid, std::string> documents;
	bool every_document = true;
	const auto search_take = [&](NodeId, const std::vector<std::size_t>& mine, PartAnswer answer) {
		if (answer.documents.size() != answer.result.hits.size()) {
			every_document = every_document && answer.result.hits.empty();
		} else {
			const auto k = mine.size();
			for (std::size_t h = 0; h < answer.result.hits.size(); ++h) {
				const auto did = answer.result.hits[h].did - 1;
				const auto at = slots[mine[did % k]].part.position;
				documents[(did / k) * slots.size() + at + 1] = std::move(answer.documents[h]);
			}
		}
		engine::BatchResult done;
		done.result = std::move(answer.result);
		done.positions.reserve(mine.size());
		for (const auto i : mine) {
			done.positions.push_back(slots[i].part.position);
		}
		merge.add(std::move(done));
		if (request.spy != nullptr) {
			request.spy->merge_results(answer.aggregations);
		}
	};
	co_await round<PartAnswer>(slots, deadline, 0, search_ask, search_take);

	out.result = merge.finish();
	if (every_document) {
		out.documents.reserve(out.result.hits.size());
		for (const auto& hit : out.result.hits) {
			const auto found = documents.find(hit.did);
			if (found == documents.end()) {
				throw engine::Error(engine::errc::internal, "A merged hit lost its document");
			}
			out.documents.push_back(std::move(found->second));
		}
	}
	account(out);
	co_return out;
}

}  // namespace cluster
