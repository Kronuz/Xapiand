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

// What a RESTORE's pending writes hold (docs/perf/memory-floor.md): a load keeps thousands pending across its body's
// chunks, so each holds what its prepare left and none of its parsed object, plain objects and updates alike.

#include "test_harness.h"
#include "utils_node.h"

#include <signal.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "database/flags.h"
#include "database/handler.h"
#include "database/pool.h"
#include "database/utils.h"        // for query_field_t
#include "endpoint.h"
#include "engine/chores.h"
#include "engine/strata/document.h" // for StrataDocument
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "opts.h"
#include "traceback.h"
#include "work_pool.hh"                 // for WorkPool::threads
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
		const auto root = std::filesystem::current_path() / "memory_floor_restore_data";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		std::vector<std::string> args = {"xapiand", "--port", std::to_string(node_port.port()), "--name", "floorrestore", "-D", root.string(), "--shards", "1", "--processors", "1"};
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

constexpr int DB_FLAGS = DB_CREATE_OR_OPEN | DB_WRITABLE | DB_RESTORE | DB_DISABLE_AUTOCOMMIT;

// `indexer`, an indexer of `index` whose prepares run inline.
void open_indexer(std::optional<DocIndexer>& indexer, const std::string& index) {
	const auto endpoints = engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(index), cluster::unrequested, true));
	query_field_t query_field;
	indexer.emplace(endpoints, cluster::unrequested, DB_FLAGS, false, false, query_field, engine::inline_chores());
}

// Object `i`: a few fields and a text of `words` words (60 by default), an update of its id when `update`.
MsgPack object_of(int i, bool update, int words = 60, std::size_t* text_bytes = nullptr) {
	auto obj = MsgPack::MAP();
	obj["_id"] = "m" + std::to_string(i);
	if (update) {
		obj["_op_type"] = "update";
	}
	obj["n"] = i;
	obj["title"] = "title " + std::to_string(i);
	std::string text;
	for (int w = 0; w < words; ++w) {
		text += "word" + std::to_string((i * 131 + w * 7) % 997) + " ";
	}
	if (text_bytes) {
		*text_bytes = text.size();
	}
	obj["text"] = text;
	return obj;
}

// The writes of 300 objects stay pending (their bound is never reached) and none holds its parsed object; the commit
// writes them all.
void pending_writes_hold_no_parsed_object(bool update) {
	constexpr int objects = 300;
	const std::string index = update ? "floor_updates" : "floor_plain";
	{
		std::optional<DocIndexer> warm;   // the schema exists after it
		open_indexer(warm, index);
		std::vector<MsgPack> batch;
		batch.push_back(object_of(0, false));
		engine::sync_wait(warm->index(batch));
		engine::sync_wait(warm->commit());
		CHECK_EQ(warm->indexed(), std::size_t{1});
	}
	DocIndexer::seams.pending_bytes = std::size_t{1} << 40;
	std::optional<DocIndexer> indexer;
	open_indexer(indexer, index);
	std::vector<MsgPack> batch;
	for (int i = 1; i <= objects; ++i) {
		batch.push_back(object_of(i, update));
	}
	engine::sync_wait(indexer->index(batch));
	std::fprintf(stderr, "  %d %s: %zu pending, %zu holding their parsed object\n", objects, update ? "updates" : "plain objects", indexer->pending(), indexer->pending_bodies());
	CHECK_EQ(indexer->pending(), std::size_t{objects});
	CHECK_EQ(indexer->pending_bodies(), std::size_t{0});
	engine::sync_wait(indexer->commit());
	DocIndexer::seams.pending_bytes = 0;
	CHECK_EQ(indexer->pending(), std::size_t{0});
	CHECK_EQ(indexer->indexed(), std::size_t{objects});
	CHECK_EQ(indexer->unwritten_status(), 0u);
}

// A body chunk can be one run of all its objects, parsed at once: the objects each round pends have their parsed
// bodies freed by the next round's chores, not at the run's end, so a run never holds them all twice over.
void test_a_runs_rounds_free_the_bodies_pended_before_them() {
	constexpr int objects = 300;
	{
		std::optional<DocIndexer> warm;   // the schema exists after it
		open_indexer(warm, "floor_rounds");
		std::vector<MsgPack> batch;
		batch.push_back(object_of(0, false));
		engine::sync_wait(warm->index(batch));
		engine::sync_wait(warm->commit());
	}
	DocIndexer::stats.reset();
	DocIndexer::seams.objects_per_prepare = 1;   // a round of one object per prepare chore, on any build
	DocIndexer::seams.pending_bytes = std::size_t{1} << 40;
	std::optional<DocIndexer> indexer;
	open_indexer(indexer, "floor_rounds");
	std::vector<MsgPack> batch;
	for (int i = 1; i <= objects; ++i) {
		batch.push_back(object_of(i, false));
	}
	engine::sync_wait(indexer->index(batch));
	const auto freed = DocIndexer::stats.freed_in_rounds.load();
	// A round takes one object per prepare chore, fewer chores than the pool's threads: all but the last round's
	// bodies are freed by a later round.
	const auto threads = XapiandManager::manager()->database_pool->work_pool().threads();
	std::fprintf(stderr, "  %d objects in one run, %zu pool threads: %zu bodies freed by later rounds\n", objects, threads, freed);
	CHECK_LT(threads, std::size_t{objects / 4});
	CHECK_GE(freed, std::size_t{objects} - threads);
	CHECK_EQ(indexer->pending_bodies(), std::size_t{0});
	engine::sync_wait(indexer->commit());
	DocIndexer::seams.objects_per_prepare = 0;
	DocIndexer::seams.pending_bytes = 0;
	CHECK_EQ(indexer->indexed(), std::size_t{objects});
}

// The pending bound counts what a write holds, not its stored data: under a 1 MiB bound, 300 objects (some 0.5 KiB
// of data each, 160 KiB in all) are written in batches as they pend, and each pending write counts at least its
// document and the first chunk of its prepared body's zone.
void test_the_pending_bound_counts_what_a_write_holds() {
	constexpr int objects = 300;
	constexpr std::size_t bound = std::size_t{1} << 20;
	{
		std::optional<DocIndexer> warm;   // the schema exists after it
		open_indexer(warm, "floor_held");
		std::vector<MsgPack> batch;
		batch.push_back(object_of(0, false));
		engine::sync_wait(warm->index(batch));
		engine::sync_wait(warm->commit());
	}
	DocIndexer::seams.pending_bytes = bound;
	std::optional<DocIndexer> indexer;
	open_indexer(indexer, "floor_held");
	std::vector<MsgPack> batch;
	for (int i = 1; i <= objects; ++i) {
		batch.push_back(object_of(i, false));
	}
	engine::sync_wait(indexer->index(batch));
	const auto pending = indexer->pending();
	const auto held = indexer->pending_held_bytes();
	const auto least = MSGPACK_ZONE_CHUNK_SIZE + sizeof(engine::strata::StrataDocument);
	std::fprintf(stderr, "  %d objects under a %zu-byte bound: %zu pending, holding %zu bytes (at least %zu each)\n", objects, bound, pending, held, least);
	CHECK_LT(pending, std::size_t{objects});
	CHECK_LE(pending * least, held);
	CHECK_LT(held, bound);
	CHECK_EQ(indexer->indexed() + pending, std::size_t{objects});
	engine::sync_wait(indexer->commit());
	DocIndexer::seams.pending_bytes = 0;
	CHECK_EQ(indexer->pending_held_bytes(), std::size_t{0});
	CHECK_EQ(indexer->indexed(), std::size_t{objects});
}

// The default bound holds 8 MiB of writes per child before it writes them (one child here): fed 20 objects a batch,
// the pending writes reach within a batch of it, never past it by more than a batch, and are written there.
void test_the_default_bound_holds_8_mib_per_child() {
	constexpr int objects = 1500;
	constexpr int per_batch = 20;
	constexpr std::size_t bound = std::size_t{8} << 20;
	{
		std::optional<DocIndexer> warm;   // the schema exists after it
		open_indexer(warm, "floor_default");
		std::vector<MsgPack> batch;
		batch.push_back(object_of(0, false));
		engine::sync_wait(warm->index(batch));
		engine::sync_wait(warm->commit());
	}
	std::optional<DocIndexer> indexer;
	open_indexer(indexer, "floor_default");
	std::size_t most = 0;
	std::size_t flushes = 0;
	std::size_t before = 0;
	for (int i = 1; i <= objects; i += per_batch) {
		std::vector<MsgPack> batch;
		for (int j = i; j < i + per_batch && j <= objects; ++j) {
			batch.push_back(object_of(j, false));
		}
		engine::sync_wait(indexer->index(batch));
		const auto held = indexer->pending_held_bytes();
		flushes += held < before ? 1 : 0;
		before = held;
		most = std::max(most, held);
	}
	std::fprintf(stderr, "  %d objects, %d a batch: at most %zu bytes held, %zu flushes before the commit\n", objects, per_batch, most, flushes);
	CHECK_GE(flushes, std::size_t{1});
	CHECK_GE(most, bound - bound / 8);
	CHECK_LT(most, bound);
	engine::sync_wait(indexer->commit());
	CHECK_EQ(indexer->indexed(), std::size_t{objects});
}

// Under a bound that is never reached, `objects` writes of texts of `words` words pend: the count holds, per write, at
// least its document (which keeps the text it stores) and the first chunk of its prepared body's zone. Returns it.
std::size_t held_by_pending_writes(const std::string& index, int words, int count, std::size_t& text_bytes) {
	const auto objects = static_cast<std::size_t>(count);
	{
		std::optional<DocIndexer> warm;   // the schema exists after it
		open_indexer(warm, index);
		std::vector<MsgPack> batch;
		batch.push_back(object_of(0, false, words));
		engine::sync_wait(warm->index(batch));
		engine::sync_wait(warm->commit());
	}
	DocIndexer::seams.pending_bytes = std::size_t{1} << 40;
	std::optional<DocIndexer> indexer;
	open_indexer(indexer, index);
	std::vector<MsgPack> batch;
	for (int i = 1; i <= count; ++i) {
		batch.push_back(object_of(i, false, words, &text_bytes));
	}
	engine::sync_wait(indexer->index(batch));
	const auto held = indexer->pending_held_bytes();
	const auto least = (MSGPACK_ZONE_CHUNK_SIZE + sizeof(engine::strata::StrataDocument) + text_bytes) * objects;
	std::fprintf(stderr, "  %zu objects of %zu text bytes: %zu pending, holding %zu bytes (at least %zu)\n", objects, text_bytes, indexer->pending(), held, least);
	CHECK_EQ(indexer->pending(), objects);
	CHECK_LE(least, held);
	engine::sync_wait(indexer->commit());
	DocIndexer::seams.pending_bytes = 0;
	CHECK_EQ(indexer->indexed(), objects);
	return held;
}

// The count's value follows the documents' content: 40 writes of a short text and 40 of a text ten times longer hold
// at least their documents' stored text, and the longer ones hold more by at least the text they add each.
void test_the_pending_count_holds_the_documents_bytes() {
	constexpr int objects = 40;
	std::size_t short_text = 0;
	std::size_t long_text = 0;
	const auto short_held = held_by_pending_writes("floor_short", 20, objects, short_text);
	const auto long_held = held_by_pending_writes("floor_long", 200, objects, long_text);
	CHECK_LT(short_text, long_text);
	CHECK_LE(short_held + static_cast<std::size_t>(objects) * (long_text - short_text), long_held);
}

void test_pending_plain_objects_hold_no_parsed_object() {
	pending_writes_hold_no_parsed_object(false);
}

void test_pending_updates_hold_no_parsed_object() {
	pending_writes_hold_no_parsed_object(true);
}

}  // namespace

int main() {
	RunningNode node;
	if (!node.ready()) {
		std::fprintf(stderr, "FAIL: the node did not become ready\n");
		return 1;
	}
	test_pending_plain_objects_hold_no_parsed_object();
	test_pending_updates_hold_no_parsed_object();
	test_a_runs_rounds_free_the_bodies_pended_before_them();
	test_the_pending_bound_counts_what_a_write_holds();
	test_the_default_bound_holds_8_mib_per_child();
	test_the_pending_count_holds_the_documents_bytes();
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
