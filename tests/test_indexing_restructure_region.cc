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
#include <functional>
#include <stdexcept>
#include <optional>
#include <cstdlib>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <thread>
#include <vector>

#include "database/data.h"        // for Data, Locator
#include "database/flags.h"
#include "database/handler.h"
#include "database/utils.h"        // for query_field_t
#include "endpoint.h"
#include "database/pool.h"
#include "engine/chores.h"
#include "engine/error.h"
#include "engine/host_asio.h"
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "reserved/fields.h"     // for ID_FIELD_NAME, VERSION_FIELD_NAME
#include "reserved/schema.h"     // for RESERVED_OP_TYPE, RESERVED_DATA, RESERVED_BLOB, RESERVED_CONTENT_TYPE
#include "serialize.h"           // for Serialize::version, Serialize::positive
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
constexpr std::size_t TEXT_BYTES = 60 * 1024;   // the count cell's update text: its document holds P / 8 to P / 7

Endpoints endpoints_of(const std::string& index, const MsgPack* settings = nullptr) {
	return engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(index), cluster::unrequested, true, settings, settings != nullptr));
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

// Runs chores where they are awaited; armed, a flush chore throws before it runs its function.
class ThrowingChores final : public engine::Chores {
public:
	bool armed = false;

	task::task<void> run(engine::ChoreClass cls, std::function<void()> fn) override {
		if (armed && cls == engine::ChoreClass::flush) {
			throw std::runtime_error("the flush chore failed before it ran");
		}
		fn();
		co_return;
	}
};

// Indexes `docs` into a new index in batches of `batch` on a loop bound like a reactor's, its prepares in chores of
// the pool's workers (in parallel, so a round's chores race past a schema change), commits, and checks every object
// was written.
void index_all(const std::string& index, std::vector<MsgPack> docs, std::size_t batch, std::optional<std::size_t> expected = std::nullopt, const MsgPack* settings = nullptr) {
	const auto endpoints = endpoints_of(index, settings);   // resolved off the loop: it blocks
	const auto n = expected.value_or(docs.size());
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


// B2: an apply whose flush chore throws before it runs unwinds its frame with the region and its documents live;
// the documents go first (ASan sees the order).
void test_unwind_frees_documents_before_their_region() {
	CHECK_TRUE(node().ready());
	Seams seams(std::size_t{1} << 40, 0);
	const auto before = Region::live_bytes.load();
	ThrowingChores chores;
	{
		query_field_t query_field;
		DocIndexer indexer(endpoints_of("region_unwind"), cluster::unrequested, DB_FLAGS, false, false, query_field, chores);
		auto docs = documents(300, 0);
		engine::sync_wait(indexer.index(docs));
		CHECK_EQ(indexer.pending(), std::size_t{300});
		CHECK_GT(Region::live_bytes.load(), before);
		chores.armed = true;
		bool threw = false;
		try {
			engine::sync_wait(indexer.commit());
		} catch (const std::exception&) {
			threw = true;
		}
		chores.armed = false;
		CHECK_TRUE(threw);
		CHECK_EQ(indexer.pending(), std::size_t{0});
	}
	CHECK_EQ(Region::live_bytes.load(), before);
}


namespace {

// The charge's identity at a swap: the account equals the region's bytes plus, per pending object, what `pend`'s rule
// charges outside it (Limits), the document's bytes when its resource is not the region.
struct Identity {
	std::size_t swaps = 0;
	std::size_t mismatches = 0;
	std::size_t failed = 0;          // failed objects seen pending
	std::size_t heap_documents = 0;  // documents seen pending outside the region (the inline path)
	std::size_t largest_error = 0;
	std::size_t smallest_error = SIZE_MAX;

	void check(const DocIndexer& indexer) {
		auto expected = indexer.region_taken();
		indexer.for_each_pending([&](const DocIndexer::PendingView& one) {
			expected += DocIndexer::admitted_size() + engine::Document::heap_bytes(one.term) + MSGPACK_ZONE_CHUNK_SIZE * ((one.body ? 1 : 0) + (one.changed ? 1 : 0)) + one.error_bytes;
			if (one.doc == nullptr) {
				++failed;
				largest_error = std::max(largest_error, one.error_bytes);
				smallest_error = std::min(smallest_error, one.error_bytes);
			} else if (one.doc->resource() != indexer.region_resource()) {
				++heap_documents;
				expected += one.doc->held_bytes();
			}
		});
		++swaps;
		if (indexer.pending_held_bytes() != expected) {
			if (++mismatches <= 3) {
				std::fprintf(stderr, "  identity: account %zu, held %zu at swap %zu\n", indexer.pending_held_bytes(), expected, swaps);
			}
		}
	}
};

struct SwapCheck {
	explicit SwapCheck(Identity& identity) {
		DocIndexer::seams.at_swap = [&identity](const DocIndexer& indexer) { identity.check(indexer); };
	}
	~SwapCheck() { DocIndexer::seams.at_swap = nullptr; }
};

constexpr const char* FAIL_FIELD = "fail_with";

// About 100 x `p` bytes of plain documents; every `change`-th adds a field, every 10th fails its prepare with a message
// of 10 B to 100 KiB, and every 25th from the 50th is followed by an update of an earlier written id (the inline path).
// Returns the stream and how many objects it writes.
std::pair<std::vector<MsgPack>, std::size_t> stream(std::size_t p, std::size_t change) {
	std::vector<MsgPack> docs;
	std::size_t bytes = 0;
	std::size_t writes = 0;
	static constexpr std::size_t messages[] = {10, 100, 1000, 10000, 100 * 1024};
	for (std::size_t k = 0; bytes < 100 * p; ++k) {
		auto obj = MsgPack::MAP();
		obj["_id"] = "doc" + std::to_string(k);
		obj["n"] = static_cast<std::uint64_t>(k);
		obj["text"] = "a document of the region peak test, number " + std::to_string(k) + std::string(400, 'x');
		if (change != 0 && k % change == change - 1) {
			obj["field" + std::to_string(k)] = static_cast<std::uint64_t>(k);
		}
		if (k % 10 == 9) {
			obj[FAIL_FIELD] = std::string(messages[(k / 10) % 5], 'm');
		} else {
			++writes;
		}
		bytes += obj.serialize().size();
		docs.push_back(std::move(obj));
		if (k >= 50 && k % 25 == 0) {
			const auto j = k - 50;   // written before: not a failing one (j % 10 == 0)
			auto update = MsgPack::MAP();
			update["_id"] = "doc" + std::to_string(j);
			update[RESERVED_OP_TYPE] = "update";
			update["text"] = "updated, number " + std::to_string(j);
			bytes += update.serialize().size();
			docs.push_back(std::move(update));
			++writes;
		}
	}
	return {std::move(docs), writes};
}

// One run of the peak test: the stream at bound `p`, `per_prepare` objects per chore (0: the time slice).
void peak_run(const std::string& index, std::size_t p, std::size_t per_prepare, std::size_t change) {
	Seams seams(p, per_prepare);
	DocIndexer::seams.fail_on_field = FAIL_FIELD;
	Identity identity;
	auto [docs, writes] = stream(p, change);
	DocIndexer::stats.reset();
	Region::peak_bytes = Region::live_bytes.load();
	{
		SwapCheck check(identity);
		index_all(index, std::move(docs), 100, writes);
	}
	DocIndexer::seams.fail_on_field.clear();
	const auto R = DocIndexer::stats.largest_round.load();
	const auto width = DocIndexer::stats.widest_round.load();
	const auto Q = DocIndexer::stats.largest_apply_growth.load();
	const auto generation = p + R + width * Region::BLOCK;
	const auto peak = Region::peak_bytes.load();
	std::printf("%s: P %zu, R %zu, width %zu, apply growth %zu, peak %zu against 2 x %zu + %zu; %zu swaps, %zu failed (error bytes %zu to %zu), %zu inline\n",
		index.c_str(), p, R, width, Q, peak, generation, Q, identity.swaps, identity.failed, identity.smallest_error, identity.largest_error, identity.heap_documents);
	CHECK_GT(identity.swaps, std::size_t{10});
	CHECK_EQ(identity.mismatches, std::size_t{0});
	CHECK_GT(identity.failed, std::size_t{0});
	CHECK_GT(identity.heap_documents, std::size_t{0});
	CHECK_GE(identity.smallest_error, std::size_t{512 + 10});
	CHECK_GE(identity.largest_error, std::size_t{100 * 1024});
	// The seal (L1.5): the apply never writes its documents (D3.3), so no region grows after its swap.
	CHECK_EQ(Q, std::size_t{0});
	CHECK_LE(peak, 2 * generation);
	CHECK_EQ(Region::live_bytes.load(), std::size_t{0});
}

}  // namespace


// The regions' peak and the charge's identity at each swap, in three runs: a fixed round, one object per chore, and
// a schema change in every round.
void test_peak_and_identity_fixed_round() {
	CHECK_TRUE(node().ready());
	peak_run("region_peak_fixed", 32 * 1024, 4, 0);
}

void test_peak_and_identity_one_per_prepare() {
	CHECK_TRUE(node().ready());
	peak_run("region_peak_one", 32 * 1024, 1, 0);
}

void test_peak_and_identity_schema_change_every_round() {
	CHECK_TRUE(node().ready());
	peak_run("region_peak_changes", 8 * 1024, 0, 1);
}


// The seal (L1.5) in runs that reach D3.3's write sites: at each release a region holds the bytes it held at its swap
// (`largest_apply_growth`; in Debug an allocation from a sealed region asserts), and each stored document carries
// what the write gave it as arguments: its key, version and id slot, its record's `_id`, and no shards slot.
struct Stored {
	std::string id;           // the document's id, or empty for a new numeric one
	engine::rev version = 1;
	std::uint64_t n = 0;      // its object's number
};

void check_stored(const std::string& index, const std::vector<Stored>& expected, std::size_t numeric) {
	DatabaseHandler handler(endpoints_of(index), cluster::unrequested, DB_OPEN);
	for (const auto& one : expected) {
		auto doc = engine::sync_wait(handler.get_document(one.id));
		CHECK_EQ(engine::sync_wait(doc.get_value(DB_SLOT_VERSION)), Serialize::version(one.version));
		CHECK_EQ(engine::sync_wait(doc.get_value(DB_SLOT_SHARDS)), std::string());
		const auto obj = engine::sync_wait(doc.get_obj());
		CHECK_EQ(engine::sync_wait(doc.get_value(DB_SLOT_ID)), Serialize::positive(std::stoull(one.id)));
		CHECK_TRUE(obj.find(ID_FIELD_NAME) != obj.end() && obj.at(ID_FIELD_NAME).as_u64() == std::stoull(one.id));
	}
	// The issued ids: each document's id slot is its `_id`, and its key is the one a PUT of that id names.
	std::set<std::string> names;
	for (const auto& one : expected) {
		names.insert(one.id);
	}
	std::size_t issued = 0;
	for (std::uint64_t id = 1; id < 20000 && issued < numeric; ++id) {
		if (names.contains(std::to_string(id))) {
			continue;
		}
		try {
			auto doc = engine::sync_wait(handler.get_document(std::to_string(id)));
			const auto obj = engine::sync_wait(doc.get_obj());
			CHECK_EQ(engine::sync_wait(doc.get_value(DB_SLOT_ID)), Serialize::positive(id));
			CHECK_EQ(engine::sync_wait(doc.get_value(DB_SLOT_VERSION)), Serialize::version(1));
			CHECK_EQ(engine::sync_wait(doc.get_value(DB_SLOT_SHARDS)), std::string());
			CHECK_EQ(obj.at(ID_FIELD_NAME).as_u64(), id);
			++issued;
		} catch (const engine::Error& error) {
			CHECK_TRUE(error.kind == engine::errc::doc_not_found);
		}
	}
	CHECK_EQ(issued, numeric);
}

constexpr std::string_view BLOB_TYPE = "text/plain";

// The stored blob object `n` carries: 13 to 312 bytes, its size and bytes its own.
std::string blob_of(std::uint64_t n) {
	return "stored blob " + std::to_string(n) + std::string(n % 300, static_cast<char>('a' + n % 26));
}

void add_blob(MsgPack& obj, std::uint64_t n) {
	obj[RESERVED_DATA] = MsgPack({
		{RESERVED_CONTENT_TYPE, std::string(BLOB_TYPE)},
		{"_type", "stored"},
		{RESERVED_BLOB, blob_of(n)},
	});
}

// Objects with and without ids: every `numeric_every`-th a new numeric one (no `_id`), the others named by a numeric id
// (the first, so the id is numeric), numbered past the new ones (the id floor) and apart from the ids they are issued,
// and each `replace`-th named one written again in a later object (a replace of an existing id). With `blobs`, every
// object, a replace's too, carries its number's stored blob.
std::pair<std::vector<MsgPack>, std::vector<Stored>> seal_stream(std::size_t n, std::size_t numeric_every, std::size_t replace, bool blobs = false) {
	std::vector<MsgPack> docs;
	std::vector<Stored> named;
	for (std::size_t k = 0; k < n; ++k) {
		auto obj = MsgPack::MAP();
		if (numeric_every == 0 || k % numeric_every != numeric_every - 1) {
			obj["_id"] = static_cast<std::uint64_t>(1000 + 10 * k);   // spaced, so no issued id is named again
			named.push_back({std::to_string(1000 + 10 * k), 1, k});
		}
		obj["n"] = static_cast<std::uint64_t>(k);
		obj["text"] = "a document of the seal test, number " + std::to_string(k) + std::string(200, 'x');
		if (blobs) {
			add_blob(obj, k);
		}
		docs.push_back(std::move(obj));
		if (replace != 0 && k >= 20 && k % replace == 0 && !named.empty()) {
			auto& earlier = named[named.size() / 2];
			auto again = MsgPack::MAP();
			again["_id"] = static_cast<std::uint64_t>(std::stoull(earlier.id));
			again["text"] = "written again, " + earlier.id;
			if (blobs) {
				again["n"] = earlier.n;
				add_blob(again, earlier.n);
			}
			docs.push_back(std::move(again));
			++earlier.version;
		}
	}
	return {std::move(docs), std::move(named)};
}

// Each of the `expected` documents carries its object's blob: its locator placed in a volume, no blob bytes left in
// the record, the record's embedded version its version slot, and the blob read back from its volume as indexed.
void check_blobs(const std::string& index, std::size_t expected) {
	DatabaseHandler handler(endpoints_of(index), cluster::unrequested, DB_OPEN);
	std::size_t found = 0;
	for (std::uint64_t id = 1; id < 20000 && found < expected; ++id) {
		try {
			auto doc = engine::sync_wait(handler.get_document(std::to_string(id)));
			++found;
			const auto obj = engine::sync_wait(doc.get_obj());
			const auto n = obj.at("n").as_u64();
			const Data data(engine::sync_wait(doc.get_data()));
			const auto* locator = data.get(ct_type_t(BLOB_TYPE));
			CHECK_TRUE(locator != nullptr);
			if (locator != nullptr) {
				CHECK_TRUE(locator->type == Locator::Type::stored || locator->type == Locator::Type::zstd_compressed_stored);
				CHECK_GE(locator->volume, ssize_t{1});
				CHECK_TRUE(locator->raw.empty());
			}
			CHECK_EQ(engine::sync_wait(doc.get_value(DB_SLOT_VERSION)), Serialize::version(obj.at(VERSION_FIELD_NAME).as_u64()));
			CHECK_EQ(engine::sync_wait(doc.get_value(DB_SLOT_SHARDS)), std::string());
			CHECK_EQ(obj.at(ID_FIELD_NAME).as_u64(), id);
			const auto dumped = engine::sync_wait(handler.dump_document(std::to_string(id)));
			std::size_t stored = 0;
			for (const auto& one : dumped.at(RESERVED_DATA)) {
				if (one.at("_type").str_view() == "stored") {
					++stored;
					CHECK_EQ(one.at(RESERVED_CONTENT_TYPE).str(), std::string(BLOB_TYPE));
					CHECK_EQ(one.at(RESERVED_BLOB).str(), blob_of(n));
				}
			}
			CHECK_EQ(stored, std::size_t{1});
		} catch (const engine::Error& error) {
			CHECK_TRUE(error.kind == engine::errc::doc_not_found);
		}
	}
	CHECK_EQ(found, expected);
}

// Counts, at each swap, the pending documents in the region whose record holds a stored blob not yet staged.
struct RegionBlobs {
	std::size_t documents = 0;
	RegionBlobs() {
		DocIndexer::seams.at_swap = [this](const DocIndexer& indexer) {
			indexer.for_each_pending([&](const DocIndexer::PendingView& one) {
				if (one.doc == nullptr || one.doc->resource() != indexer.region_resource()) {
					return;
				}
				const Data data{std::string(one.doc->get_data())};
				const auto* locator = data.get(ct_type_t(BLOB_TYPE));
				documents += locator != nullptr && !locator->raw.empty() ? 1 : 0;
			});
		};
	}
	~RegionBlobs() { DocIndexer::seams.at_swap = nullptr; }
};

void seal_run(const std::string& index, std::size_t shards, std::size_t numeric_every, std::size_t replace, bool blobs = false) {
	Seams seams(16 * 1024, 4);
	auto [docs, named] = seal_stream(600, numeric_every, replace, blobs);
	const auto numeric = numeric_every == 0 ? 0 : 600 / numeric_every;
	const auto writes = docs.size();
	auto settings = MsgPack::MAP();   // a create's request: its settings under `_settings`, as a PUT's body has them
	settings[RESERVED_SETTINGS] = MsgPack({{"number_of_shards", shards}, {"number_of_replicas", 0}});
	DocIndexer::stats.reset();
	std::size_t in_region = 0;
	{
		RegionBlobs seen;
		index_all(index, std::move(docs), 50, writes, &settings);
		in_region = seen.documents;
	}
	const auto Q = DocIndexer::stats.largest_apply_growth.load();
	const auto serial = DocIndexer::stats.serial_after_join.load();
	const auto ranged = DocIndexer::stats.largest_range.load();
	const auto placed = endpoints_of(index).size();
	std::printf("%s: %zu shards placed of %zu, %zu writes, %zu issued ids, %zu on the serial path, largest parallel range %zu, %zu blob documents pended in the region, apply growth %zu\n", index.c_str(), placed, shards, writes, numeric, serial, ranged, in_region, Q);
	// The run reaches the path its shard count names: the parallel apply (one shard: the slice and its placement), and
	// on two shards each new numeric id a serial write after a join.
	CHECK_EQ(placed, shards);
	CHECK_GT(ranged, std::size_t{0});
	CHECK_EQ(serial, shards > 1 ? numeric : std::size_t{0});
	CHECK_EQ(Q, std::size_t{0});
	CHECK_EQ(Region::live_bytes.load(), std::size_t{0});
	check_stored(index, named, numeric);
	if (blobs) {
		CHECK_GT(in_region, writes / 2);   // the blobs' path is the region's, not the inline path's heap
		check_blobs(index, named.size() + numeric);
	}
}

// A one-shard index's new numeric ids under an id floor (the handler's placement, handler.cc's one-shard row) and
// replaces of existing ids (the slice's serial replace).
void test_seal_one_shard() {
	CHECK_TRUE(node().ready());
	seal_run("region_seal_one", 1, 5, 9);
}

// A 2-shard index's new keys (each to its id's shard) and new numeric ids (the serial path, `issue_id`).
void test_seal_two_shards() {
	CHECK_TRUE(node().ready());
	seal_run("region_seal_two", 2, 5, 9);
}


// B2: stored blobs in batched objects, staged into each write's record as an argument (D3.3, `stage_blobs`), never
// into the pended document, on one shard (named ids through the slice, new ids under the floor) and on two (new ids
// through `issue_id`), replaces included.
void test_seal_stored_blobs() {
	CHECK_TRUE(node().ready());
	seal_run("region_seal_blobs_one", 1, 5, 9, true);
	seal_run("region_seal_blobs_two", 2, 5, 9, true);
}


// The count cell: updates of distinct ids (the inline path) whose documents each hold P / 8 to P / 7 flush by the
// ninth, since `pend` charges their bytes.
void test_count_cell() {
	CHECK_TRUE(node().ready());
	constexpr std::size_t P = 1024 * 1024;
	constexpr std::size_t IDS = 120;
	{
		Seams seams(std::size_t{1} << 40, 0);
		index_all("region_count_cell", documents(IDS, 0), IDS);
	}
	Seams seams(P, 0);
	std::optional<DocIndexer> indexer;
	open_indexer(indexer, "region_count_cell");
	std::size_t most = 0;
	std::size_t held_min = SIZE_MAX;
	std::size_t held_max = 0;
	std::size_t outside = 0;
	for (std::size_t k = 0; k < IDS; ++k) {
		std::string text;
		for (std::size_t w = 0; text.size() < TEXT_BYTES; ++w) {
			text += "word" + std::to_string(w % 64) + " ";
		}
		std::vector<MsgPack> batch(1, MsgPack::MAP());
		batch[0]["_id"] = "doc" + std::to_string(k);
		batch[0][RESERVED_OP_TYPE] = "update";
		batch[0]["text"] = std::move(text);
		engine::sync_wait(indexer->index(batch));
		most = std::max(most, indexer->pending());
		indexer->for_each_pending([&](const DocIndexer::PendingView& one) {
			if (one.doc != nullptr) {
				held_min = std::min(held_min, one.doc->held_bytes());
				held_max = std::max(held_max, one.doc->held_bytes());
				outside += one.doc->resource() != indexer->region_resource() ? 1 : 0;
			}
		});
	}
	engine::sync_wait(indexer->commit());
	std::printf("count cell: at most %zu pending, documents hold %zu to %zu (P / 8 = %zu, P / 7 = %zu)\n", most, held_min, held_max, P / 8, P / 7);
	CHECK_GT(outside, std::size_t{0});
	CHECK_GE(held_min, P / 8);
	CHECK_LE(held_max, P / 7);
	CHECK_GE(most, std::size_t{2});
	CHECK_LE(most, std::size_t{9});
	CHECK_EQ(indexer->indexed(), IDS);
}


// IR_REGION_ONLY names the tests to run (a comma list of their names; all without it): a mutant's job runs its one.
int main() {
	const std::pair<std::string_view, void (*)()> tests[] = {
		{"test_indexer_destroyed_with_writes_pending", test_indexer_destroyed_with_writes_pending},
		{"test_stragglers_go_with_their_region", test_stragglers_go_with_their_region},
		{"test_rounds_overlap_the_apply_in_the_new_region", test_rounds_overlap_the_apply_in_the_new_region},
		{"test_unwind_frees_documents_before_their_region", test_unwind_frees_documents_before_their_region},
		{"test_peak_and_identity_fixed_round", test_peak_and_identity_fixed_round},
		{"test_peak_and_identity_one_per_prepare", test_peak_and_identity_one_per_prepare},
		{"test_peak_and_identity_schema_change_every_round", test_peak_and_identity_schema_change_every_round},
		{"test_count_cell", test_count_cell},
		{"test_seal_one_shard", test_seal_one_shard},
		{"test_seal_two_shards", test_seal_two_shards},
		{"test_seal_stored_blobs", test_seal_stored_blobs},
	};
	const std::string only = std::getenv("IR_REGION_ONLY") != nullptr ? std::getenv("IR_REGION_ONLY") : "";
	for (const auto& [name, test] : tests) {
		if (only.empty() || ("," + only + ",").find("," + std::string(name) + ",") != std::string::npos) {
			test();
		}
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
