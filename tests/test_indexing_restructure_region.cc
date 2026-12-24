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

// The pending generation's region (docs/design/indexing-allocations.md, D1 and L1, step S3): an indexer destroyed
// with writes pending (N12: `_region` outlives `_pending`), rounds whose schema changes leave stragglers (L1.3), and
// rounds that overlap the apply their bound starts (L1.2). Run under ASan for the lifetimes and with asserts on for
// L1's checks at each swap and `pend`.

#include "test_harness.h"
#include "utils_node.h"

#include <signal.h>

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
#include "database/utils.h"        // for query_field_t
#include "endpoint.h"
#include "database/pool.h"
#include "engine/chores.h"
#include "engine/host_asio.h"
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "opts.h"
#include "task.hh"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;


namespace {

// ---- A node in this process, in a data directory of its own.

const test_utils::ReservedPort node_port;

class RunningNode {
public:
	RunningNode() {
		::signal(SIGPIPE, SIG_IGN);
		struct sigaction sa;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART | SA_SIGINFO;
		sa.sa_sigaction = traceback::collect_callstack_sig_handler;
		::sigaction(SIGUSR2, &sa, nullptr);
		const auto root = std::filesystem::current_path() / "indexing_restructure_region_data";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		std::vector<std::string> args = {"xapiand", "--port", std::to_string(node_port.port()), "--name", "restructureregion", "-D", root.string(), "--shards", "1", "--processors", "4"};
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

RunningNode& node() {
	static RunningNode n;
	return n;
}

constexpr int DB_FLAGS = DB_CREATE_OR_OPEN | DB_WRITABLE | DB_RESTORE | DB_DISABLE_AUTOCOMMIT;

Endpoints endpoints_of(const std::string& index) {
	return engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(index), true));
}

void open_indexer(std::optional<DocIndexer>& indexer, const std::string& index) {
	query_field_t query_field;
	indexer.emplace(endpoints_of(index), cluster::unrequested, DB_FLAGS, false, false, query_field, engine::inline_chores());
}

// Documents of `n` objects; every `change`-th adds a field of its own, so its prepare changes the schema mid-round.
std::vector<MsgPack> documents(std::size_t n, std::size_t change) {
	std::vector<MsgPack> docs;
	for (std::size_t k = 0; k < n; ++k) {
		auto obj = MsgPack::MAP();
		obj["_id"] = "doc" + std::to_string(k);
		obj["n"] = static_cast<std::uint64_t>(k);
		obj["text"] = "a document of the region test, number " + std::to_string(k);
		if (change != 0 && k % change == change - 1) {
			obj["field" + std::to_string(k)] = static_cast<std::uint64_t>(k);
		}
		docs.push_back(std::move(obj));
	}
	return docs;
}

struct Seams {
	Seams(std::size_t pending_bytes, std::size_t per_prepare) {
		DocIndexer::seams.pending_bytes = pending_bytes;
		DocIndexer::seams.objects_per_prepare = per_prepare;
	}
	~Seams() {
		DocIndexer::seams.pending_bytes = 0;
		DocIndexer::seams.objects_per_prepare = 0;
	}
};

// Indexes `docs` into a new index in batches of `batch` on a loop bound like a reactor's, its prepares in chores of
// the pool's workers (in parallel, so a round's chores race past a schema change), commits, and checks every object
// was written.
void index_all(const std::string& index, std::vector<MsgPack> docs, std::size_t batch) {
	const auto endpoints = endpoints_of(index);   // resolved off the loop: it blocks
	const auto n = docs.size();
	std::size_t indexed = 0;
	std::size_t pending = 0;
	unsigned status = 0;
	bool finished = false;
	asio::io_context io;
	auto work = asio::make_work_guard(io);
	{
		task::asio_scheduler scheduler(io.get_executor());
		engine::AsioHost host(scheduler);
		engine::HostBinding binding(&host);
		IndexChores chores(XapiandManager::manager(true)->database_pool->work_pool());
		asio::post(io, [&] {
			task::spawn(task::scheduler_ref::of(scheduler), [](const Endpoints& endpoints, engine::Chores& chores, std::vector<MsgPack>& docs, std::size_t batch, std::size_t& indexed, std::size_t& pending, unsigned& status) -> task::task<void> {
				query_field_t query_field;
				DocIndexer indexer(endpoints, cluster::unrequested, DB_FLAGS, false, false, query_field, chores);
				for (std::size_t from = 0; from < docs.size(); from += batch) {
					std::vector<MsgPack> part(std::make_move_iterator(docs.begin() + from), std::make_move_iterator(docs.begin() + std::min(docs.size(), from + batch)));
					co_await indexer.index(part);
				}
				co_await indexer.commit();
				indexed = indexer.indexed();
				pending = indexer.pending();
				status = indexer.unwritten_status();
			}(endpoints, chores, docs, batch, indexed, pending, status), [&](std::exception_ptr e) {
				if (e) {
					try {
						std::rethrow_exception(e);
					} catch (const std::exception& exc) {
						std::fprintf(stderr, "  FAIL: the indexer threw %s\n", exc.what());
					}
					++testh::failures;
				}
				finished = true;
				work.reset();
			});
		});
		io.run();
	}
	CHECK_TRUE(finished);
	CHECK_EQ(indexed, n);
	CHECK_EQ(status, 0u);
	CHECK_EQ(pending, std::size_t{0});
}

}  // namespace


// N12: an indexer destroyed with writes pending frees its documents before their region (ASan sees the order).
void test_indexer_destroyed_with_writes_pending() {
	CHECK_TRUE(node().ready());
	Seams seams(std::size_t{1} << 40, 0);
	const auto before = Region::live_bytes.load();
	{
		std::optional<DocIndexer> indexer;
		open_indexer(indexer, "region_pending");
		auto docs = documents(300, 0);
		engine::sync_wait(indexer->index(docs));
		CHECK_EQ(indexer->pending(), std::size_t{300});
		CHECK_GT(Region::live_bytes.load(), before);
		indexer.reset();
	}
	CHECK_EQ(Region::live_bytes.load(), before);
}


// L1.3: a schema change cuts each round; the objects a chore prepared past it are dropped while their region is the
// current one, and prepared again in the next round. Every round's writes go before the next (a bound of 1).
void test_stragglers_go_with_their_region() {
	CHECK_TRUE(node().ready());
	Seams seams(1, 4);
	const auto before = DocIndexer::stats.stragglers.load();
	index_all("region_stragglers", documents(400, 5), 100);
	std::printf("stragglers: %zu dropped\n", DocIndexer::stats.stragglers.load() - before);
	CHECK_GT(DocIndexer::stats.stragglers.load(), before);   // the case ran
	CHECK_EQ(Region::live_bytes.load(), std::size_t{0});
}


// L1.2: each round overlaps the apply of the writes before it (the bound is reached every round) and prepares into
// the region the swap opened.
void test_rounds_overlap_the_apply_in_the_new_region() {
	CHECK_TRUE(node().ready());
	Seams seams(1, 2);
	index_all("region_overlap", documents(400, 0), 50);
	CHECK_EQ(Region::live_bytes.load(), std::size_t{0});
}


TEST_MAIN(test_indexer_destroyed_with_writes_pending, test_stragglers_go_with_their_region, test_rounds_overlap_the_apply_in_the_new_region)
