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

// The indexing harness's counted mode (docs/design/indexing-allocations.md, "Steps"): heap allocations per document
// of a RESTORE's prepare (prepare_plain, on this thread) and of its `take` (DocIndexer::index with every write left
// pending, all threads), on the speed-floor corpora, each against the bound the current step writes. Every malloc,
// calloc and realloc counts, operator new's included, as count_interpose counts them in a server.
//
//   XAPIAND_IR_LOGS, XAPIAND_IR_WIKI   the corpora (sample-200000/logs.ndjson, sample-50000/wiki.ndjson); the counted
//                                      cells skip without them (XAPIAND_IR_REQUIRE=1 fails instead)
//   XAPIAND_IR_CELL=prepare            the prepare cell alone, with no node
//   XAPIAND_IR_SITES=1                 also print each cell's allocation sites (first two frames in this binary)
//
// The scripted cell runs without corpora: prepares whose root script reads the stored document suspend in call_script
// and interleave on one loop, as a reactor runs them; with asserts on, the thread scratch's guards hold across it (L2).

#include "test_harness.h"
#include "utils_node.h"

#include <signal.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <coroutine>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <cxxabi.h>
#include <dlfcn.h>
#include <pthread.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <mach-o/getsect.h>
#endif

#include "database/flags.h"
#include "database/handler.h"
#include "database/pool.h"
#include "database/schema.h"
#include "database/utils.h"        // for query_field_t
#include "endpoint.h"
#include "engine/chores.h"
#include "engine/host_asio.h"
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "opts.h"
#include "task.hh"
#include "rapidjson/document.h"
#include "reserved/fields.h"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;

// ---- The count: libmalloc's logger hook sees every allocation of every zone (macOS).

#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define IR_SANITIZED 1
#endif
#endif
#if defined(__APPLE__) && !defined(IR_SANITIZED)
#define IR_COUNTED 1
extern "C" {
typedef void(malloc_logger_t)(uint32_t type, uintptr_t arg1, uintptr_t arg2, uintptr_t arg3, uintptr_t result, uint32_t num_hot_frames_to_skip);
extern malloc_logger_t* malloc_logger;
}
#else
#define IR_COUNTED 0
#endif
// The bounds are a Release build's counts: a build with asserts runs the cells for their checks, counts unchecked.
#if IR_COUNTED && defined(NDEBUG)
#define IR_BOUNDED 1
#else
#define IR_BOUNDED 0
#endif

namespace {

// The hook allocates nothing and reads no thread_local (a TLV's first touch allocates).
std::atomic<bool> count_all{false};
std::atomic<pthread_t> count_thread{};
std::atomic<std::uint64_t> counted{0};

#if IR_COUNTED
constexpr std::uint32_t MALLOC_LOG_TYPE_ALLOCATE = 2;

// With XAPIAND_IR_SITES=1 the hook also keys each allocation by its first two return addresses in this binary.
struct Site {
	std::atomic<std::uint64_t> key{0};
	std::uintptr_t a = 0, b = 0;
	std::atomic<std::uint64_t> calls{0};
};
constexpr std::size_t SITES = 1 << 16;
Site sites[SITES];
bool record_sites = false;
std::uintptr_t text_lo = 0, text_hi = 0;

void note_site() {
	std::uintptr_t f[2] = {0, 0};
	int got = 0;
	auto* fp = static_cast<std::uintptr_t*>(__builtin_frame_address(0));
	for (int depth = 0; fp != nullptr && depth < 32 && got < 2; ++depth) {
		const auto ret = fp[1];
		if (ret >= text_lo && ret < text_hi) {
			f[got++] = ret;
		}
		auto* next = reinterpret_cast<std::uintptr_t*>(fp[0]);
		if (next <= fp || reinterpret_cast<std::uintptr_t>(next) - reinterpret_cast<std::uintptr_t>(fp) > (1u << 20)) {
			break;
		}
		fp = next;
	}
	const std::uint64_t key = (f[0] * 0x9E3779B97F4A7C15ull) ^ (f[1] * 0xC2B2AE3D27D4EB4Full) ^ 1;
	for (std::size_t i = 0, h = (key >> 40) & (SITES - 1); i < 64; ++i, h = (h + 1) & (SITES - 1)) {
		auto cur = sites[h].key.load(std::memory_order_acquire);
		if (cur == 0) {
			std::uint64_t zero = 0;
			if (sites[h].key.compare_exchange_strong(zero, key)) {
				sites[h].a = f[0];
				sites[h].b = f[1];
				cur = key;
			} else {
				cur = zero;
			}
		}
		if (cur == key) {
			sites[h].calls.fetch_add(1, std::memory_order_relaxed);
			return;
		}
	}
}

void count_hook(uint32_t type, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t) {
	if ((type & MALLOC_LOG_TYPE_ALLOCATE) == 0) {
		return;
	}
	if (count_all.load(std::memory_order_relaxed) || pthread_equal(pthread_self(), count_thread.load(std::memory_order_relaxed))) {
		counted.fetch_add(1, std::memory_order_relaxed);
		if (record_sites) {
			note_site();
		}
	}
}

std::string symbol(std::uintptr_t addr) {
	Dl_info info{};
	if (addr == 0 || ::dladdr(reinterpret_cast<void*>(addr), &info) == 0 || info.dli_sname == nullptr) {
		return addr == 0 ? std::string("-") : std::to_string(addr);
	}
	int status = 0;
	char* demangled = abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status);
	std::string name = status == 0 && demangled != nullptr ? demangled : info.dli_sname;
	std::free(demangled);
	if (name.size() > 90) {
		name = name.substr(0, 90);
	}
	return name + " + " + std::to_string(addr - reinterpret_cast<std::uintptr_t>(info.dli_saddr));
}

// Prints the recorded sites with at least 0.05 allocations per document, and forgets them.
void print_sites(const char* what, std::size_t docs) {
	std::vector<const Site*> found;
	for (const auto& site : sites) {
		if (site.calls.load() * 20 >= docs) {
			found.push_back(&site);
		}
	}
	std::sort(found.begin(), found.end(), [](const Site* x, const Site* y) { return x->calls.load() > y->calls.load(); });
	for (const auto* site : found) {
		std::printf("  site %s %7.2f  %s <- %s\n", what, static_cast<double>(site->calls.load()) / static_cast<double>(docs), symbol(site->a).c_str(), symbol(site->b).c_str());
	}
	for (auto& site : sites) {
		site.key.store(0);
		site.calls.store(0);
	}
}
#endif

void init_sites() {
#if IR_COUNTED
	record_sites = getenv("XAPIAND_IR_SITES") != nullptr;
	const auto* mh = reinterpret_cast<const struct mach_header_64*>(_dyld_get_image_header(0));
	unsigned long size = 0;
	const auto* text = getsectiondata(mh, "__TEXT", "__text", &size);
	text_lo = reinterpret_cast<std::uintptr_t>(text);
	text_hi = text_lo + size;
#endif
}

// Counts the allocations `f` makes: on this thread, or on every thread with `all`.
template <typename F>
std::uint64_t count_allocations(bool all, F&& f) {
#if IR_COUNTED
	counted.store(0);
	count_thread.store(all ? pthread_t{} : pthread_self());
	count_all.store(all);
	malloc_logger = &count_hook;
	f();
	malloc_logger = nullptr;
	count_all.store(false);
	count_thread.store(pthread_t{});
	return counted.load();
#else
	f();
	return 0;
#endif
}

std::string getenv_str(const char* name) {
	const char* v = std::getenv(name);
	return v != nullptr ? std::string(v) : std::string();
}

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
		const auto root = std::filesystem::current_path() / "indexing_restructure_counted_data";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		std::vector<std::string> args = {"xapiand", "--port", std::to_string(node_port.port()), "--name", "restructurecounted", "-D", root.string(), "--shards", "1", "--processors", "4"};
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
	return engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(index), cluster::unrequested, true));
}

void open_indexer(std::optional<DocIndexer>& indexer, const std::string& index) {
	query_field_t query_field;
	indexer.emplace(endpoints_of(index), cluster::unrequested, DB_FLAGS, false, false, query_field, engine::inline_chores());
}

// ---- The corpora, as the identity harness reads them.

struct Corpus {
	const char* name;
	const char* env;
	std::size_t docs;        // the documents each cell counts
	MsgPack schema;
	std::string id_field;    // the line's key whose string is `_id`; empty: a UUID per line
};

std::vector<Corpus> corpora() {
	std::vector<Corpus> all;
	all.push_back(Corpus{"logs", "XAPIAND_IR_LOGS", 20000, MsgPack({
		{"@timestamp", MsgPack({{"_type", "date"}})},
		{"clientip", MsgPack({{"_type", "keyword"}})},
		{"request", MsgPack({{"_type", "text"}})},
		{"status", MsgPack({{"_type", "integer"}})},
		{"size", MsgPack({{"_type", "integer"}})},
		{"stream", MsgPack({{"_type", "keyword"}})},
		{"seq", MsgPack({{"_type", "integer"}})},
	}), ""});
	all.push_back(Corpus{"wiki", "XAPIAND_IR_WIKI", 5000, MsgPack({
		{"text", MsgPack({{"_type", "text"}})},
		{"sort_field", MsgPack({{"_type", "integer"}})},
		{"id", MsgPack({{"_type", "keyword"}, {"_index", "none"}})},
	}), "id"});
	return all;
}

// The first `n` documents of a corpus, each with its `_id` set last as the harness's bulk sets it.
std::vector<MsgPack> load_documents(const Corpus& corpus, const std::string& path, std::size_t n) {
	std::vector<MsgPack> docs;
	std::ifstream file(path);
	if (!file) {
		std::fprintf(stderr, "  FAIL: cannot read %s\n", path.c_str());
		++testh::failures;
		return docs;
	}
	std::string line;
	while (docs.size() < n && std::getline(file, line)) {
		if (line.empty()) {
			continue;
		}
		rapidjson::Document rdoc;
		json_load(rdoc, line);
		MsgPack obj(rdoc);
		if (!corpus.id_field.empty()) {
			auto it = obj.find(corpus.id_field);
			if (it != obj.end()) {
				obj[ID_FIELD_NAME] = it.value().is_string() ? it.value().str() : it.value().to_string();
			}
		} else {
			char uuid[40];
			std::snprintf(uuid, sizeof uuid, "00000000-0000-4000-8000-%012zu", docs.size() + 1);
			obj[ID_FIELD_NAME] = std::string(uuid);
		}
		docs.push_back(std::move(obj));
	}
	return docs;
}

// Copies of `docs` with no node shared with them: a taken object is consumed.
std::vector<MsgPack> copies(const std::vector<MsgPack>& docs, std::size_t from, std::size_t to) {
	std::vector<MsgPack> batch;
	batch.reserve(to - from);
	for (std::size_t i = from; i < to; ++i) {
		batch.push_back(MsgPack::unserialize(docs[i].serialize()));
	}
	return batch;
}

// ---- The bounds: allocations per document, written by each step's first commit (docs/design/indexing-allocations.md,
// "Steps"): the parent head's measured count, less the step's rows, plus one per document of slack.

struct Bound {
	const char* corpus;
	double prepare;
	double take;
};

// Step S5's first piece (`DocField::name` and `DocValue::bytes` as `std::pmr::string`s in the document's resource) over
// its parent head Xapiand:7e740e91d, which counts prepare 70.04 / 54.33 and take 71.17 / 55.53 per C-logs document /
// C-wiki article: the parent less the piece's rows as each cell holds them (the names' 2.00 at `field_of` and 2.00 at
// the copy-out, the values' 0.99 and 0.99; C-wiki the values' 1.05 and 1.05), plus 1 (docs/perf/indexing-allocations.md,
// "S5").
constexpr Bound BOUNDS[] = {
	{"logs", 70.04 - 5.98 + 1, 71.17 - 5.98 + 1},
	{"wiki", 54.33 - 2.10 + 1, 55.53 - 2.10 + 1},
};

const Bound& bound_of(const std::string& corpus) {
	for (const auto& b : BOUNDS) {
		if (corpus == b.corpus) {
			return b;
		}
	}
	return BOUNDS[0];
}

// ---- Cells.

// The hook counts what it should: 1,000 operator new and 1,000 malloc calls on this thread, nothing of another's.
void test_the_count_sees_every_allocation() {
	if (!IR_COUNTED) {
		std::printf("SKIP count: no allocation hook on this platform or under a sanitizer\n");
		return;
	}
	std::vector<void*> blocks(2000);
	std::thread other;
	const auto mine = count_allocations(false, [&] {
		for (std::size_t i = 0; i < 1000; ++i) {
			blocks[i] = ::operator new(16 + i);
		}
		for (std::size_t i = 1000; i < 2000; ++i) {
			blocks[i] = std::malloc(16 + i);
		}
		other = std::thread([] {
			for (int i = 0; i < 100; ++i) {
				std::free(std::malloc(32));
			}
		});
		other.join();
	});
	for (std::size_t i = 0; i < 1000; ++i) {
		::operator delete(blocks[i]);
	}
	for (std::size_t i = 1000; i < 2000; ++i) {
		std::free(blocks[i]);
	}
	std::printf("count: %llu allocations seen for 2,000 made on this thread\n", static_cast<unsigned long long>(mine));
	CHECK_GE(mine, std::uint64_t{2000});
	CHECK_LE(mine, std::uint64_t{2010});   // the thread's start may allocate on this thread
}

// Allocations per document of prepare_plain, the chore's prepare, on a schema that evolves as a round's does.
double count_prepare(const Corpus& corpus, const std::vector<MsgPack>& docs) {
	auto snapshot = Schema::get_initial_schema();
	{
		Schema writer(snapshot, nullptr, "");
		writer.write(corpus.schema);
		if (auto changed = writer.get_modified_schema()) {
			snapshot = changed;
		}
	}
	auto schema = std::make_unique<Schema>(snapshot, nullptr, "");
	DatabaseHandler placement{Endpoints{}, cluster::unrequested};
	auto bodies = copies(docs, 0, docs.size());
	Region region;   // the chore's: prepared into a pending generation's region, through a lease, outliving `kept`
	Region::Lease lease(region);
	std::vector<std::tuple<std::string, engine::Document, MsgPack>> kept;   // freed after, as pending writes are
	kept.reserve(bodies.size());
	std::uint64_t total = 0;
	std::size_t errors = 0;
	for (std::size_t i = 0; i < bodies.size(); ++i) {
		total += count_allocations(false, [&] {
			try {
				kept.push_back(prepare_plain(*schema, placement, bodies[i], i + 1, &region));
			} catch (const std::exception&) {
				++errors;
			}
		});
		if (auto changed = schema->get_modified_schema()) {
			snapshot = changed;
			schema = std::make_unique<Schema>(snapshot, nullptr, "");
		}
	}
	CHECK_EQ(errors, std::size_t{0});
#if IR_COUNTED
	if (record_sites) {
		print_sites(corpus.name, bodies.size());
	}
#endif
	// The move: a pended document moves into its slice write (handler.cc's `write.doc = std::move(...)`) by D3.1's
	// move assignment, which adopts the source's resource and allocates nothing.
	std::vector<engine::Document> writes(kept.size());
	const auto moves = count_allocations(false, [&] {
		for (std::size_t i = 0; i < kept.size(); ++i) {
			writes[i] = std::move(std::get<1>(kept[i]));
		}
	});
	std::size_t adopted = 0;
	for (std::size_t i = 0; i < kept.size(); ++i) {
		adopted += std::get<1>(kept[i]).moved_from() && writes[i].resource() == &region ? 1 : 0;
	}
	std::printf("%s move: %llu allocations for %zu documents moved, %zu in the region\n", corpus.name, static_cast<unsigned long long>(moves), kept.size(), adopted);
	CHECK_EQ(moves, std::uint64_t{0});
	CHECK_EQ(adopted, kept.size());
	return static_cast<double>(total) / static_cast<double>(bodies.size());
}

// Allocations per document of DocIndexer::index (take: admit, the rounds' prepares, pend), every write left pending,
// on an index whose schema is the corpus's and whose first document is written.
double count_take(const Corpus& corpus, const std::vector<MsgPack>& docs) {
	const std::string index = std::string("counted_") + corpus.name;
	{
		DatabaseHandler db_handler(endpoints_of(index), cluster::unrequested, DB_FLAGS);
		engine::sync_wait(db_handler.write_schema(corpus.schema));
		std::optional<DocIndexer> warm;
		open_indexer(warm, index);
		auto batch = copies(docs, 0, 1);
		engine::sync_wait(warm->index(batch));
		engine::sync_wait(warm->commit());
		CHECK_EQ(warm->indexed(), std::size_t{1});
	}
	DocIndexer::seams.pending_bytes = std::size_t{1} << 40;
	std::optional<DocIndexer> indexer;
	open_indexer(indexer, index);
	auto batch = copies(docs, 1, docs.size());
	const auto n = batch.size();
	const auto total = count_allocations(true, [&] { engine::sync_wait(indexer->index(batch)); });
#if IR_COUNTED
	if (record_sites) {
		print_sites(corpus.name, n);
	}
#endif
	CHECK_EQ(indexer->pending(), n);
	engine::sync_wait(indexer->commit());
	DocIndexer::seams.pending_bytes = 0;
	CHECK_EQ(indexer->indexed(), n);
	CHECK_EQ(indexer->unwritten_status(), 0u);
	return static_cast<double>(total) / static_cast<double>(n);
}

void test_allocations_per_document_at_the_bound() {
	init_sites();
	bool any = false;
	for (const auto& corpus : corpora()) {
		const auto path = getenv_str(corpus.env);
		if (path.empty()) {
			continue;
		}
		any = true;
		const auto docs = load_documents(corpus, path, corpus.docs);
		REQUIRE_EQ(docs.size(), corpus.docs);
		const auto& bound = bound_of(corpus.name);
		const auto prepare = count_prepare(corpus, docs);
		std::printf("counted %s: prepare %.2f allocations per document (bound %.2f), %zu documents\n", corpus.name, prepare, bound.prepare, docs.size());
		if (IR_BOUNDED) {
			CHECK_LE(prepare, bound.prepare);
		}
		if (getenv_str("XAPIAND_IR_CELL") == "prepare") {
			continue;
		}
		REQUIRE(node().ready());
		const auto take = count_take(corpus, docs);
		std::printf("counted %s: take %.2f allocations per document (bound %.2f), %zu documents\n", corpus.name, take, bound.take, docs.size() - 1);
		if (IR_BOUNDED) {
			CHECK_LE(take, bound.take);
		}
	}
	if (!any) {
		std::printf("SKIP counted cells: XAPIAND_IR_LOGS and XAPIAND_IR_WIKI are not set\n");
		CHECK(getenv_str("XAPIAND_IR_REQUIRE") != "1");
	}
	if (!IR_COUNTED) {
		std::printf("SKIP bounds: no allocation hook on this platform or under a sanitizer\n");
	}
}

// Scripted prepares as a reactor runs them (one io_context, one thread: reactor's sessions-and-schedulers.md):
// each on the loop with a handler of its own, as a request is. Each suspends in call_script (the stored document's read,
// the heavy lane's hop) and resumes on the loop, so prepares interleave there; with asserts on, a thread scratch held
// across a suspension is taken twice by the next prepare and its guard fires (docs/design/indexing-allocations.md, L2).
void test_scripted_prepares_interleave_on_one_loop() {
	REQUIRE(node().ready());
	constexpr int objects = 50;
	int on_loop = 0;
	int scripted = 0;
	int in_flight = 0;
	int most_in_flight = 0;
	int finished = 0;
	const auto endpoints = endpoints_of("counted_scripted");   // resolved off the loop: it blocks
	asio::io_context io;
	auto work = asio::make_work_guard(io);
	{
		task::asio_scheduler scheduler(io.get_executor());
		engine::AsioHost host(scheduler);
		engine::HostBinding binding(&host);   // the loop's thread is the host's, as a reactor binds it
		const auto loop = std::this_thread::get_id();
		asio::post(io, [&] {
			for (int i = 0; i < objects; ++i) {
				auto obj = MsgPack::MAP();
				obj["_script"] = "_doc.c = 2";
				obj["k"] = "value " + std::to_string(i);
				task::spawn(task::scheduler_ref::of(scheduler), [](const Endpoints& endpoints, MsgPack id, MsgPack obj, std::thread::id loop, int& on_loop, int& ran, int& in_flight, int& most) -> task::task<void> {
					DatabaseHandler db(endpoints, cluster::unrequested, DB_FLAGS);
					const bool started_on_loop = std::this_thread::get_id() == loop;
					most = std::max(most, ++in_flight);
					auto prepared = co_await db.prepare(id, UNKNOWN_REVISION, false, obj, ct_type_t());
					--in_flight;
					on_loop += started_on_loop && std::this_thread::get_id() == loop ? 1 : 0;
					const auto& stored = std::get<2>(prepared);
					ran += stored.find("c") != stored.end() && stored.at("c").as_i64() == 2 && !std::get<1>(prepared).get_data().empty() ? 1 : 0;
				}(endpoints, MsgPack("s" + std::to_string(i)), std::move(obj), loop, on_loop, scripted, in_flight, most_in_flight), [&](std::exception_ptr e) {
					if (e) {
						try {
							std::rethrow_exception(e);
						} catch (const std::exception& exc) {
							std::fprintf(stderr, "  FAIL: a scripted prepare threw %s\n", exc.what());
						}
						++testh::failures;
					}
					if (++finished == objects) {
						work.reset();
					}
				});
			}
		});
		io.run();
	}
	std::printf("scripted: %d of %d prepares ran their script, %d on the loop's thread throughout, %d in flight at most\n", scripted, objects, on_loop, most_in_flight);
	std::fflush(stdout);
	CHECK_EQ(finished, objects);
	CHECK_EQ(scripted, objects);
	CHECK_EQ(on_loop, objects);
	CHECK_GT(most_in_flight, 1);   // they suspended and interleaved on the one thread
}

}  // namespace

TEST_MAIN(test_the_count_sees_every_allocation, test_allocations_per_document_at_the_bound, test_scripted_prepares_interleave_on_one_loop)
