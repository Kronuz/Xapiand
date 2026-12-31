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

// The control plane and the caches on a node running in this process (docs/design/phase7c.md D11, D13): concurrent
// first uses of a schema or of an index's settings load it once while the others await, and the control loop keeps
// answering its lag probe while a commit is slow and while a schema load waits. The node serves on a port of its
// own; every test uses indexes of its own.

#include "test_harness.h"
#include "utils_node.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <type_traits>
#include <variant>
#include <vector>

#include <execinfo.h>
#include <signal.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "database/data.h"
#include "database/flags.h"
#include "database/handler.h"
#include "database/lock.h"
#include "engine/query.h"
#include "database/pool.h"
#include "database/replica_list.h"
#include "completion/posix.h"
#include "engine/strata/io_options.h"
#include "database/schemas_lru.h"
#include "reserved/schema.h"        // for RESERVED_SCHEMA
#include "xapiand_strings.hh"       // for strings::format
#include "database/shard.h"
#include "cluster/bounds.h"         // for cluster::testing::Bounds
#include "cluster/deadline.h"       // for std::chrono::seconds(6)
#include "cluster/groups.h"         // for cluster::Groups
#include "cluster/server.h"         // for cluster::Server::unbind_reserve
#include "engine/host_asio.h"       // for engine::AsioHost
#include "database/shard_group.h"
#include "database/utils.h"
#include "database/wide_search.h"
#include "pool_support.h"
#include "endpoint.h"
#include "logger.h"
#include "cast.h"
#include "serialize.h"
#include "engine/host.h"
#include "engine/document.h"
#include "engine/error.h"
#include "engine/sync.h"
#include "http_asio.h"
#include "index_resolver_lru.h"
#include "manager.h"
#include "opts.h"
#include "rapidjson/document.h"
#include "reactor_lag.h"
#include "task.hh"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;

struct PoolTestAccess {
	static prospect::index& index(ShardEndpoint& entry) { return *entry.index_; }
	static engine::Shard& engine(ShardEndpoint& entry) { return *entry.engine_; }
};

namespace {

using A = PoolTestAccess;

const std::shared_ptr<XapiandManager>& manager();

constexpr int WRITE = DB_WRITABLE | DB_CREATE_OR_OPEN;   // with the autocommit, as a node writes
constexpr int WRITE_QUIET = WRITE | DB_DISABLE_AUTOCOMMIT;

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit = 5s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	return done();
}

// Kills the process when a test hangs.
class Watchdog {
public:
	explicit Watchdog(const char* name, std::chrono::seconds limit = 40s) : name_(name) {
		thread_ = std::thread([this, limit] {
			const auto end = std::chrono::steady_clock::now() + limit;
			while (!done_ && std::chrono::steady_clock::now() < end) {
				std::this_thread::sleep_for(20ms);
			}
			if (!done_) {
				std::fprintf(stderr, "  FAIL %s: hung (schemas: %llu loads, %llu joined, %llu waiting; settings: %llu loads, %llu joined, %llu waiting)\n", name_,
					static_cast<unsigned long long>(manager()->schemas->loads()), static_cast<unsigned long long>(manager()->schemas->joined()), static_cast<unsigned long long>(manager()->schemas->waiting()),
					static_cast<unsigned long long>(manager()->index_settings_resolver->loads()), static_cast<unsigned long long>(manager()->index_settings_resolver->joined()), static_cast<unsigned long long>(manager()->index_settings_resolver->waiting()));
				dump_stacks();   // where it hangs, for the log
				std::_Exit(1);
			}
		});
	}
	~Watchdog() {
		done_ = true;
		thread_.join();
	}

private:
	// Every thread's stack, to stderr: sample(1) on macOS, gdb where it is installed.
	static void dump_stacks() {
		const auto pid = std::to_string(::getpid());
#ifdef __APPLE__
		const auto cmd = "sample " + pid + " 2 -file watchdog_sample.txt >/dev/null 2>&1 && cat watchdog_sample.txt >&2";
#else
		const auto cmd = "gdb -p " + pid + " -batch -ex 'thread apply all bt' >&2 2>/dev/null";
#endif
		std::fflush(nullptr);
		[[maybe_unused]] const int status = std::system(cmd.c_str());
	}

	const char* name_;
	std::atomic<bool> done_{false};
	std::thread thread_;
};

// Holds an index's turn from a thread of its own until released.
class HoldTurn {
public:
	// With wait false it only queues for the turn; held() says when it has it.
	HoldTurn(ShardEndpoint& entry, int flags, bool wait = true) {
		thread_ = std::thread([this, &entry, flags] { engine::sync_wait(hold(entry, flags)); });
		if (wait) {
			eventually([this] { return held_.load(); });
		}
	}
	bool held() const { return held_.load(); }
	~HoldTurn() { release(); }
	void release() {
		release_.set();
		if (thread_.joinable()) {
			thread_.join();
		}
	}

private:
	task::task<void> hold(ShardEndpoint& entry, int flags) {
		auto turn = co_await entry.take_turn(flags, cluster::unrequested, {});
		held_ = true;
		co_await release_;
	}

	std::atomic<bool> held_{false};
	task::event release_;
	std::thread thread_;
};

// A host of one thread that tells when it has run out of work. A task started on it that stops with the host idle
// is waiting on a held turn, whose lock it queued in that same step; tasks started one after another, each once the
// host is idle, queue on a turn in that order.
class ParkHost final : public engine::Host {
public:
	template <typename T>
	class Job {
	public:
		bool done() const { return state_->done.load(); }
		// Waits for the task to end; returns its value or rethrows its exception.
		T get() {
			CHECK(eventually([this] { return done(); }, 30s));
			if (state_->error) {
				std::rethrow_exception(state_->error);
			}
			if constexpr (!std::is_void_v<T>) {
				return std::move(*state_->value);
			}
		}

	private:
		friend class ParkHost;
		struct State {
			std::atomic<bool> done{false};
			std::exception_ptr error;
			std::optional<std::conditional_t<std::is_void_v<T>, std::monostate, T>> value;
		};
		std::shared_ptr<State> state_ = std::make_shared<State>();
	};

	ParkHost() : thread_([this] { loop(); }) { }
	~ParkHost() override {
		{
			std::lock_guard<std::mutex> lk(m_);
			stop_ = true;
		}
		cv_.notify_one();
		thread_.join();
	}

	void post(std::coroutine_handle<> h) override { push({h, nullptr, nullptr}); }
	void post_call(void (*fn)(void*), void* arg) override { push({{}, fn, arg}); }

	// True when nothing is left to run here (timers apart).
	bool idle() const {
		std::lock_guard<std::mutex> lk(m_);
		return idle_;
	}

	template <typename T>
	Job<T> start(task::task<T> t) {
		Job<T> job;
		auto state = job.state_;
		if constexpr (std::is_void_v<T>) {
			task::spawn(task::scheduler_ref::of(*this), std::move(t), [state](std::exception_ptr e) {
				state->error = e;
				state->done = true;
			});
		} else {
			task::spawn(task::scheduler_ref::of(*this), std::move(t), [state](std::exception_ptr e, std::optional<T> v) {
				state->error = e;
				state->value = std::move(v);
				state->done = true;
			});
		}
		return job;
	}

protected:
	std::unique_ptr<Timer> arm(std::chrono::steady_clock::time_point at, std::unique_ptr<TimerNode> node) override {
		std::lock_guard<std::mutex> lk(m_);
		const auto id = ++last_id_;
		timers_.push_back({at, id, std::move(node)});
		cv_.notify_one();
		return std::make_unique<Armed>(*this, id);
	}

private:
	struct Ready {
		std::coroutine_handle<> h;
		void (*fn)(void*);
		void* arg;
	};
	struct Entry {
		std::chrono::steady_clock::time_point at;
		std::uint64_t id;
		std::unique_ptr<TimerNode> node;
	};
	class Armed final : public Timer {
	public:
		Armed(ParkHost& owner, std::uint64_t id) : owner_(owner), id_(id) { }
		~Armed() override {
			std::unique_ptr<TimerNode> dropped;
			std::lock_guard<std::mutex> lk(owner_.m_);
			const auto it = std::find_if(owner_.timers_.begin(), owner_.timers_.end(), [this](const Entry& e) { return e.id == id_; });
			if (it != owner_.timers_.end()) {
				dropped = std::move(it->node);
				owner_.timers_.erase(it);
			}
		}

	private:
		ParkHost& owner_;
		std::uint64_t id_;
	};

	void push(Ready ready) {
		std::lock_guard<std::mutex> lk(m_);
		ready_.push_back(ready);
		idle_ = false;
		cv_.notify_one();
	}

	void loop() {
		Host::bind_thread(this);
		std::unique_lock<std::mutex> lk(m_);
		for (;;) {
			if (!ready_.empty()) {
				const auto next = ready_.front();
				ready_.pop_front();
				lk.unlock();
				{
					task::running_on scope(task::scheduler_ref::of(*this));
					if (next.fn != nullptr) {
						next.fn(next.arg);
					} else {
						next.h.resume();
					}
				}
				lk.lock();
				continue;
			}
			if (stop_) {
				return;
			}
			idle_ = true;
			if (!timers_.empty()) {
				const auto next = std::min_element(timers_.begin(), timers_.end(), [](const Entry& a, const Entry& b) { return a.at < b.at; });
				if (next->at <= std::chrono::steady_clock::now()) {
					auto node = std::move(next->node);
					timers_.erase(next);
					lk.unlock();
					node->fire();
					node.reset();
					lk.lock();
					continue;
				}
				cv_.wait_until(lk, next->at);
				continue;
			}
			cv_.wait(lk);
		}
	}

	mutable std::mutex m_;
	std::condition_variable cv_;
	std::deque<Ready> ready_;
	std::vector<Entry> timers_;
	std::uint64_t last_id_ = 0;
	bool idle_ = false;
	bool stop_ = false;
	std::thread thread_;
};

// Holds the thread that drives a scheduler (a group's chore) from its next item until release(): what it would run
// after waits.
class SchedulerHold {
	struct State {
		std::mutex m;
		std::condition_variable cv;
		bool released = false;
		std::atomic<bool> entered{false};
	};

public:
	explicit SchedulerHold(task::scheduler_ref scheduler) {
		auto* held = new std::shared_ptr<State>(state_);
		const bool posted = scheduler.post_call([](void* arg) {
			const std::unique_ptr<std::shared_ptr<State>> held(static_cast<std::shared_ptr<State>*>(arg));
			auto& state = **held;
			state.entered = true;
			std::unique_lock<std::mutex> lk(state.m);
			state.cv.wait(lk, [&] { return state.released; });
		}, held);
		if (!posted) {
			delete held;
		}
		CHECK(posted);
	}
	~SchedulerHold() { release(); }

	bool entered() const { return state_->entered.load(); }
	void release() {
		{
			std::lock_guard<std::mutex> lk(state_->m);
			state_->released = true;
		}
		state_->cv.notify_all();
	}

private:
	std::shared_ptr<State> state_ = std::make_shared<State>();
};

engine::Document make(const std::string& key) {
	engine::Document doc;
	doc.set_key(key);
	doc.add_term(doc.field("f"), "body", 2);
	doc.set_data(key);
	return doc;
}

// The port of the test process's node.
const test_utils::ReservedPort node_port;

// A SIGABRT's sender and the aborting thread's stack, to stderr, then the default action: an abort that printed
// nothing (a child's log ended right before it) names its frames.
void abort_stack_handler(int, siginfo_t* info, void*) {
	char line[96];
	const int n = std::snprintf(line, sizeof line, "SIGABRT (code %d, from pid %d, this pid %d):\n", info->si_code, static_cast<int>(info->si_pid), static_cast<int>(::getpid()));
	(void)::write(2, line, static_cast<std::size_t>(n));
	void* frames[64];
	backtrace_symbols_fd(frames, backtrace(frames, 64), 2);
	::signal(SIGABRT, SIG_DFL);
	::raise(SIGABRT);
}

// The node of the test process: a manager whose control loop runs on its own thread, serving on a port of its own,
// in a data directory of its own.
class RunningNode {
public:
	explicit RunningNode(const std::string& name = "node_test_data", const std::string& port = std::to_string(node_port.port()), bool keep = false) {
		// What main() installs: a node takes SIGUSR2 to collect the threads' call stacks.
		::signal(SIGPIPE, SIG_IGN);
		struct sigaction sa;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART | SA_SIGINFO;
		sa.sa_sigaction = traceback::collect_callstack_sig_handler;
		::sigaction(SIGUSR2, &sa, nullptr);
		sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
		sa.sa_sigaction = abort_stack_handler;
		::sigaction(SIGABRT, &sa, nullptr);

		const auto root = std::filesystem::current_path() / name;
		if (!keep) {
			std::filesystem::remove_all(root);
		}
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";

		std::vector<std::string> args = {"xapiand", "--port", port, "--name", "nodetest", "-D", root.string(), "--shards", "1", "--processors", "1"};
		std::vector<char*> argv;
		for (auto& arg : args) {
			argv.push_back(arg.data());
		}
		opts = parseOptions(static_cast<int>(argv.size()), argv.data());
		// Short debounce times: the autocommit of a test write fires 200 ms after it.
		opts.committer_debounce_timeout = 200;
		opts.committer_debounce_busy_timeout = 300;
		opts.committer_debounce_min_force_timeout = 400;
		opts.committer_debounce_max_force_timeout = 400;

		XapiandManager::make();
		manager()->housekeeping_period = 100ms;
		thread_ = std::thread([this] {
			try {
				XapiandManager::manager()->run();
			} catch (const SystemExit& exit) {
				exit_code_ = exit.code;   // what main() ends the process with
			}
			exited_ = true;
		});
		ready_ = eventually([this] { return exited_.load() || XapiandManager::get_state() == XapiandManager::State::READY; }, 30s) && !exited_.load();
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

	// Whether run() ended (the node stopped itself).
	bool exited() const { return exited_.load(); }

	// Joins the control loop's thread once run() ended, and gives the status the process ends with.
	int join() {
		if (thread_.joinable()) {
			thread_.join();
		}
		return exit_code_.load();
	}

private:
	std::thread thread_;
	bool ready_ = false;
	std::atomic<bool> exited_{false};
	std::atomic<int> exit_code_{0};
};

const std::shared_ptr<XapiandManager>& manager() {
	return XapiandManager::manager();
}

// The endpoints of an index, as a request resolves them.
Endpoints endpoints_of(const std::string& path) {
	return engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(path), cluster::unrequested, true));
}

// A series of a /:metrics text; -1 when it is not there.
double metric_of(const std::string& text, const std::string& name) {
	std::size_t at = 0;
	while (at < text.size()) {
		auto end = text.find('\n', at);
		if (end == std::string::npos) {
			end = text.size();
		}
		const auto line = text.substr(at, end - at);
		if (line.rfind(name, 0) == 0 && line.size() > name.size() && (line[name.size()] == '{' || line[name.size()] == ' ')) {
			return std::strtod(line.c_str() + line.rfind(' ') + 1, nullptr);
		}
		at = end + 1;
	}
	return -1;
}

// The autocommits armed and running; -1 when the node does not report them.
double autocommits_in_flight() {
	const auto text = XapiandManager::server_metrics();
	const auto armed = metric_of(text, "xapiand_committers_queue_size");
	const auto running = metric_of(text, "xapiand_committers_running");
	return armed < 0 || running < 0 ? -1 : armed + running;
}

// Applies a write and leaves it unrefreshed, so that a read of the index takes its turn to refresh it. It waits for
// the autocommits that earlier writes armed: one that ran before the turn is held would refresh the write.
void apply_unrefreshed(Shard& shard, const std::string& key) {
	CHECK(eventually([] { return autocommits_in_flight() == 0; }));
	engine::sync_wait(shard.add_document(make(key)));
}

}  // namespace


// Concurrent first uses of a schema read its metadata once: the first call loads, the others await it. The index's turn
// is held, so every call has started by the time the load can end.
static void test_concurrent_first_uses_of_a_schema_load_it_once() {
	Watchdog watchdog("one schema load");
	constexpr int N = 6;
	const auto endpoints = endpoints_of("schema_once");
	auto entry = pin_index(*manager()->database_pool, endpoints[0].path, WRITE);
	// A write applied and not yet refreshed: a read of the index takes its turn to refresh first.
	Shard shard = use_index(entry, WRITE_QUIET);
	apply_unrefreshed(shard, "K1");
	const auto loads_before = manager()->schemas->loads();
	std::atomic<int> done{0};
	std::vector<std::shared_ptr<const MsgPack>> got(N);
	std::vector<std::thread> threads;
	{
		HoldTurn hold(entry.entry(), WRITE);
		CHECK(entry.entry().engine().dirty());
		for (int i = 0; i < N; ++i) {
			threads.emplace_back([&, i] {
				DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
				auto result = engine::sync_wait(manager()->schemas->get(&handler, nullptr));
				got[i] = std::get<0>(result);
				++done;
			});
		}
		CHECK(eventually([&] { return manager()->schemas->waiting() == N - 1; }));
		CHECK_EQ(manager()->schemas->loads() - loads_before, 1u);   // one load for six calls
		CHECK_EQ(done.load(), 0);
	}
	for (auto& thread : threads) {
		thread.join();
	}
	CHECK_EQ(done.load(), N);
	CHECK_EQ(manager()->schemas->loads() - loads_before, 2u);   // the metadata read, and the foreign schema it links to: once each
	if (manager()->schemas->loads() - loads_before != 2u) {
		std::fprintf(stderr, "  schema loads: %llu\n", static_cast<unsigned long long>(manager()->schemas->loads() - loads_before));
	}
	CHECK_GE(manager()->schemas->joined(), static_cast<std::uint64_t>(N - 1));
	for (int i = 1; i < N; ++i) {
		CHECK(got[i] == got[0]);   // the one schema object of the cache
	}
}

// A first use that missed the cache and is paused before it claims the load, while the other calls load the schema and
// finish, loads nothing when it resumes: the load it missed has put the schema in the cache. `gated` is the seam that
// holds the first call to reach it.
static void a_call_paused_before_its_claim_loads_nothing(const char* name, const char* index, bool metadata) {
	Watchdog watchdog(name);
	constexpr int N = 6;
	const auto endpoints = endpoints_of(index);
	auto& schemas = *manager()->schemas;
	const auto loads_before = schemas.loads();
	std::atomic<int> arrivals{0};
	task::event gate;
	auto seam = [&]() -> task::task<void> {
		if (arrivals++ == 0) {
			co_await gate;
		}
	};
	(metadata ? schemas.before_metadata_claim : schemas.before_foreign_claim) = seam;
	std::atomic<int> done{0};
	std::vector<std::shared_ptr<const MsgPack>> got(N);
	std::vector<std::thread> threads;
	for (int i = 0; i < N; ++i) {
		threads.emplace_back([&, i] {
			DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
			auto result = engine::sync_wait(schemas.get(&handler, nullptr));
			got[i] = std::get<0>(result);
			++done;
		});
	}
	CHECK(eventually([&] { return done.load() == N - 1; }, 20s));   // every call but the paused one has finished
	CHECK_EQ(schemas.loads() - loads_before, 2u);              // the metadata read and the foreign schema: once each
	CHECK_EQ(done.load(), N - 1);
	gate.set();
	for (auto& thread : threads) {
		thread.join();
	}
	(metadata ? schemas.before_metadata_claim : schemas.before_foreign_claim) = nullptr;
	CHECK_EQ(done.load(), N);
	CHECK_EQ(schemas.loads() - loads_before, 2u);   // and the paused call loaded neither
	for (int i = 1; i < N; ++i) {
		CHECK(got[i] == got[0]);
	}
}

static void test_a_call_paused_before_claiming_the_foreign_load_loads_nothing() {
	a_call_paused_before_its_claim_loads_nothing("paused before the foreign claim", "schema_paused_foreign", false);
}

static void test_a_call_paused_before_claiming_the_metadata_load_loads_nothing() {
	a_call_paused_before_its_claim_loads_nothing("paused before the metadata claim", "schema_paused_metadata", true);
}

// The same for the settings of an index: the resolver reads them once.
static void test_concurrent_first_uses_of_index_settings_load_them_once() {
	Watchdog watchdog("one settings load");
	constexpr int N = 6;
	const auto reserved = engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(".xapiand/indexes"), cluster::unrequested, true));
	auto entry = pin_index(*manager()->database_pool, reserved[0].path, WRITE);
	Shard shard = use_index(entry, WRITE_QUIET);
	apply_unrefreshed(shard, "settings_once_marker");
	const auto loads_before = manager()->index_settings_resolver->loads();
	std::atomic<int> done{0};
	std::vector<std::thread> threads;
	{
		HoldTurn hold(entry.entry(), WRITE);
		CHECK(entry.entry().engine().dirty());
		for (int i = 0; i < N; ++i) {
			threads.emplace_back([&] {
				auto settings = engine::sync_wait(XapiandManager::resolve_index_settings("settings_once", cluster::unrequested));
				(void)settings;
				++done;
			});
		}
		CHECK(eventually([&] { return manager()->index_settings_resolver->waiting() == N; }));   // the first one too
		CHECK_EQ(manager()->index_settings_resolver->loads() - loads_before, 1u);
		CHECK_EQ(done.load(), 0);
	}
	for (auto& thread : threads) {
		thread.join();
	}
	CHECK_EQ(done.load(), N);
	CHECK_EQ(manager()->index_settings_resolver->loads() - loads_before, 1u);
}

// The same for the settings of an index: a call paused after it missed the cache and before it claims the read loads
// nothing when it resumes, the read that ended meanwhile having put the settings in the cache.
static void test_a_call_paused_before_claiming_the_settings_load_loads_nothing() {
	Watchdog watchdog("paused before the settings claim");
	constexpr int N = 6;
	auto& resolver = *manager()->index_settings_resolver;
	const auto loads_before = resolver.loads();
	std::atomic<int> arrivals{0};
	task::event gate;
	resolver.before_settings_claim = [&]() -> task::task<void> {
		if (arrivals++ == 0) {
			co_await gate;
		}
	};
	std::atomic<int> done{0};
	std::vector<std::thread> threads;
	for (int i = 0; i < N; ++i) {
		threads.emplace_back([&] {
			auto settings = engine::sync_wait(XapiandManager::resolve_index_settings("settings_paused", cluster::unrequested));
			(void)settings;
			++done;
		});
	}
	CHECK(eventually([&] { return done.load() == N - 1; }, 20s));   // every call but the paused one has finished
	CHECK_EQ(resolver.loads() - loads_before, 1u);
	gate.set();
	for (auto& thread : threads) {
		thread.join();
	}
	resolver.before_settings_claim = nullptr;
	CHECK_EQ(done.load(), N);
	CHECK_EQ(resolver.loads() - loads_before, 1u);   // the paused call read nothing
}

// A8 W2: the outcome of `fn`, timed: whether it answered busy (a 503 with Retry-After), and when.
struct Timed {
	bool busy = false;
	std::chrono::steady_clock::duration took{};
};

template <typename F>
static Timed timed(F&& fn) {
	Timed outcome;
	const auto start = std::chrono::steady_clock::now();
	try {
		fn();
	} catch (const engine::Error& error) {
		outcome.busy = error.kind == engine::errc::busy;
		if (!outcome.busy) { throw; }
	}
	outcome.took = std::chrono::steady_clock::now() - start;
	return outcome;
}

// Sets `gate` once `done` holds or after `limit`: a held seam that a wait which never ends cannot keep forever.
static std::thread releaser(task::event& gate, const std::atomic<bool>& done, std::chrono::milliseconds limit = 3s) {
	return std::thread([&gate, &done, limit] {
		const auto until = std::chrono::steady_clock::now() + limit;
		while (!done.load() && std::chrono::steady_clock::now() < until) {
			std::this_thread::sleep_for(10ms);
		}
		gate.set();
	});
}

// A8 W2: a first use whose bound passes while the shared settings load it started is held answers busy by its bound;
// the load is no one use's, so a later use that joined it gets its settings, read once.
static void test_a_first_use_of_index_settings_leaves_the_load_by_its_bound() {
	Watchdog watchdog("settings load by the bound");
	auto& resolver = *manager()->index_settings_resolver;
	const auto loads_before = resolver.loads();
	const auto joined_before = resolver.joined();
	std::atomic<bool> reached{false};
	task::event gate;
	resolver.before_settings_store = [&]() -> task::task<void> {
		reached = true;
		co_await gate;
	};
	std::atomic<bool> first_done{false};
	auto release = releaser(gate, first_done);
	Timed first;
	std::thread first_use([&] {
		first = timed([] { (void)engine::sync_wait(XapiandManager::resolve_index_settings("w2_load_held", cluster::testing::Bounds::until(std::chrono::steady_clock::now() + 800ms))); });
		first_done = true;
	});
	CHECK(eventually([&] { return reached.load(); }));   // the first use's load is held
	std::atomic<bool> second_done{false};
	std::thread second_use([&] {
		(void)engine::sync_wait(XapiandManager::resolve_index_settings("w2_load_held", cluster::unrequested));
		second_done = true;
	});
	CHECK(eventually([&] { return resolver.joined() - joined_before == 1; }));
	first_use.join();
	CHECK_TRUE(first.busy);                   // by its bound (0.8 s), not at the load's end (3 s)
	CHECK_LT(first.took, 2s);
	release.join();
	second_use.join();
	resolver.before_settings_store = nullptr;
	CHECK_TRUE(second_done.load());           // the load went on without the first use
	CHECK_EQ(resolver.loads() - loads_before, 1u);
}

// A8 W2 (R3): a reload (a resolve's retry after a version conflict) whose read is held past its bound answers busy by
// it; the read is detached from it, so it still ends.
static void test_a_settings_reload_past_its_bound_answers_busy() {
	Watchdog watchdog("settings reload by the bound");
	auto& resolver = *manager()->index_settings_resolver;
	std::atomic<bool> reached{false};
	task::event gate;
	resolver.before_settings_store = [&]() -> task::task<void> {
		reached = true;
		co_await gate;
	};
	std::atomic<bool> done{false};
	auto release = releaser(gate, done);
	const auto outcome = timed([] { (void)engine::sync_wait(XapiandManager::resolve_index_settings("w2_reload_held", cluster::testing::Bounds::until(std::chrono::steady_clock::now() + 800ms), false, nullptr, true)); });
	done = true;
	release.join();
	resolver.before_settings_store = nullptr;
	CHECK_TRUE(reached.load());
	CHECK_TRUE(outcome.busy);                 // by its bound (0.8 s), not at the read's end (3 s)
	CHECK_LT(outcome.took, 2s);
}

// A8 W2: a write whose settings save is held past its bound answers busy by it; the save is detached from it, so it
// still lands, and the settings are saved and cached afterwards.
static void test_a_settings_save_past_its_bound_answers_busy_and_lands() {
	Watchdog watchdog("settings save by the bound");
	auto& resolver = *manager()->index_settings_resolver;
	std::atomic<bool> reached{false};
	task::event gate;
	resolver.before_settings_save = [&]() -> task::task<void> {
		reached = true;
		co_await gate;
	};
	std::atomic<bool> done{false};
	auto release = releaser(gate, done);
	const auto outcome = timed([] { (void)engine::sync_wait(XapiandManager::resolve_index_settings("w2_save_held", cluster::testing::Bounds::until(std::chrono::steady_clock::now() + 800ms), true)); });
	done = true;
	release.join();
	CHECK_TRUE(reached.load());
	CHECK_TRUE(outcome.busy);                 // by its bound (0.8 s), not at the save's end (3 s)
	CHECK_LT(outcome.took, 2s);
	CHECK(eventually([&] {                    // the save went on to its end: a later read finds it saved
		return engine::sync_wait(XapiandManager::resolve_index_settings("w2_save_held", cluster::unrequested)).saved;
	}));
	resolver.before_settings_save = nullptr;
}

// Late uses are served from the cache and load nothing.
static void test_a_cached_schema_is_not_loaded_again() {
	Watchdog watchdog("cached schema");
	const auto endpoints = endpoints_of("schema_cached");
	DatabaseHandler handler(endpoints, cluster::unrequested, WRITE);
	engine::sync_wait(manager()->schemas->get(&handler, nullptr));
	const auto loads = manager()->schemas->loads();
	for (int i = 0; i < 5; ++i) {
		DatabaseHandler again(endpoints, cluster::unrequested, DB_OPEN);
		engine::sync_wait(manager()->schemas->get(&again, nullptr));
	}
	CHECK_EQ(manager()->schemas->loads(), loads);
}


// A root's index records for the schemas (R-P2b, docs/design/shard-group-host/schema-record.md): the indexes it
// holds are a cluster's, every other index local. `before_replace` runs once, ahead of the next replace's check: another
// node's change landing first.
class RecordsFake final : public SchemaRecords {
public:
	explicit RecordsFake(std::map<std::string, Record> held) : held_(std::move(held)) {
		manager()->schemas->records(this);
	}
	~RecordsFake() override { manager()->schemas->records(nullptr); }

	task::task<Record> read(std::string index, bool, std::chrono::steady_clock::time_point) override {
		std::function<void()> hook;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			if (held_.contains(index) && ++reads == read_hook_at) {
				hook = std::move(on_read);
				on_read = nullptr;
			}
		}
		if (hook) {
			hook();
		}
		std::lock_guard<std::mutex> lk(mtx_);
		const auto it = held_.find(index);
		co_return it == held_.end() ? Record{} : it->second;
	}
	task::task<Replaced> replace(std::string index, std::uint64_t group, std::uint64_t version, std::string attributes,
		std::chrono::steady_clock::time_point) override {
		std::function<void()> first;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			++replaces;
			first = std::move(before_replace);
			before_replace = nullptr;
		}
		if (first) {
			first();
		}
		std::lock_guard<std::mutex> lk(mtx_);
		Replaced out;
		auto& r = held_.at(index);
		if (r.group != group || r.version != version) {
			out.outcome = Replaced::Outcome::conflict;
		} else {
			out.outcome = Replaced::Outcome::applied;
			++r.version;
			r.attributes = std::move(attributes);
		}
		out.current = r;
		co_return out;
	}
	Record at(const std::string& index) {
		std::lock_guard<std::mutex> lk(mtx_);
		return held_.at(index);
	}
	void set(const std::string& index, Record r) {
		std::lock_guard<std::mutex> lk(mtx_);
		held_[index] = std::move(r);
	}

	std::function<void()> before_replace;
	std::function<void()> on_read;  // runs at the read_hook_at-th read of a held index: the record moved in between
	int read_hook_at = 0;
	int reads = 0;
	int replaces = 0;

private:
	std::mutex mtx_;
	std::map<std::string, Record> held_;
};

static SchemaRecords::Record present(std::uint64_t group, std::uint64_t version, std::string attributes = {}) {
	SchemaRecords::Record r;
	r.state = SchemaRecords::Record::State::present;
	r.group = group;
	r.version = version;
	r.attributes = std::move(attributes);
	return r;
}

static bool names_field(const std::string& attributes, const char* field) {
	return !attributes.empty() && MsgPack::unserialize(attributes).to_string().find(strings::format("\"{}\"", field)) != std::string::npos;
}

static void change_schema(const char* index, const MsgPack& fields) {
	DatabaseHandler handler(Endpoints{Endpoint(index)}, cluster::unrequested, DB_CREATE_OR_OPEN | DB_WRITABLE);
	engine::sync_wait(handler.update_schema(fields));
}

static std::shared_ptr<const MsgPack> read_schema(const char* index) {
	DatabaseHandler handler(Endpoints{Endpoint(index)}, cluster::unrequested, DB_OPEN);
	return std::get<0>(engine::sync_wait(manager()->schemas->get(&handler, nullptr)));
}

// R-P2b: a cluster's schema change at any node is a replace of the root's record at its stamp; the index's shards
// are never written (a non-leader's local save answered 503 forever).
static void test_a_cluster_schema_change_replaces_the_record_not_the_shards() {
	Watchdog watchdog("schema in the record");
	RecordsFake records({{"rec_save", present(7, 1)}});
	change_schema("rec_save", MsgPack({{"f", {{"_type", "integer"}}}}));
	CHECK_EQ(records.replaces, 1);
	const auto r = records.at("rec_save");
	CHECK_EQ(r.version, 2u);
	CHECK(names_field(r.attributes, "f"));
	CHECK(names_field(read_schema("rec_save")->serialize(), "f"));
	bool created = true;
	try {
		DatabaseHandler shards(Endpoints{Endpoint("rec_save")}, cluster::unrequested, DB_OPEN);
		created = !engine::sync_wait(shards.get_metadata(std::string_view(RESERVED_SCHEMA))).empty();
	} catch (const engine::Error& error) {
		created = !engine::is_missing(error.kind);
	}
	CHECK_FALSE(created);   // no shard holds it
}

// R-P2b row 1: two field-adding changes at one stamp: the one refused re-reads the record, merges and replaces again,
// so both fields land; a type the other change gave a field first answers the single node's 400.
static void test_concurrent_cluster_schema_changes_both_land() {
	Watchdog watchdog("schema changes race");
	RecordsFake records({{"rec_race", present(9, 1)}, {"rec_race_b", present(10, 1)}, {"rec_race_e", present(15, 1)}});
	change_schema("rec_race_b", MsgPack({{"b", {{"_type", "integer"}}}}));
	change_schema("rec_race_e", MsgPack({{"e", {{"_type", "integer"}}}}));
	const auto with_b = records.at("rec_race_b").attributes;
	const auto with_e = records.at("rec_race_e").attributes;
	records.replaces = 0;
	records.before_replace = [&] { records.set("rec_race", present(9, 2, with_b)); };
	change_schema("rec_race", MsgPack({{"c", {{"_type", "integer"}}}}));
	const auto r = records.at("rec_race");
	CHECK_EQ(records.replaces, 2);   // the refused one, the merged one
	CHECK_EQ(r.version, 3u);
	CHECK(names_field(r.attributes, "b"));
	CHECK(names_field(r.attributes, "c"));

	records.before_replace = [&] { records.set("rec_race", present(9, 4, with_e)); };
	bool refused = false;
	try {
		change_schema("rec_race", MsgPack({{"e", {{"_type", "text"}}}, {"d", {{"_type", "integer"}}}}));
	} catch (const ClientError&) {
		refused = true;
	}
	CHECK(refused);
	CHECK_EQ(records.replaces, 3);
	CHECK_EQ(records.at("rec_race").version, 4u);   // the winner's record stands
	CHECK_FALSE(names_field(records.at("rec_race").attributes, "d"));
}

// A change merged from a schema read before the record moved (the node's cache refreshed between its read and its
// replace) is merged again from the record, never replaced at the new stamp over the other node's fields.
static void test_a_cluster_schema_change_read_before_the_record_moved_merges_again() {
	Watchdog watchdog("schema base moved");
	RecordsFake records({{"rec_base", present(16, 1)}, {"rec_base_b", present(17, 1)}});
	change_schema("rec_base_b", MsgPack({{"b", {{"_type", "integer"}}}}));
	const auto with_b = records.at("rec_base_b").attributes;
	records.replaces = 0;
	records.reads = 0;
	records.read_hook_at = 2;   // the change's first read is its merge's base; the second, its replace's stamp
	records.on_read = [&] { records.set("rec_base", present(16, 2, with_b)); };
	change_schema("rec_base", MsgPack({{"c", {{"_type", "integer"}}}}));
	const auto r = records.at("rec_base");
	CHECK_EQ(r.version, 3u);
	CHECK(names_field(r.attributes, "b"));
	CHECK(names_field(r.attributes, "c"));

	// The other change gave the field a type first: merged again from the record, the single node's 400, never a
	// merge of the stale change over it.
	RecordsFake typed({{"rec_base_t", present(19, 1)}, {"rec_base_text", present(20, 1)}});
	change_schema("rec_base_text", MsgPack({{"c", {{"_type", "text"}}}}));
	const auto with_text = typed.at("rec_base_text").attributes;
	typed.reads = 0;
	typed.read_hook_at = 2;
	typed.on_read = [&] { typed.set("rec_base_t", present(19, 2, with_text)); };
	bool refused = false;
	try {
		change_schema("rec_base_t", MsgPack({{"c", {{"_type", "integer"}}}}));
	} catch (const ClientError&) {
		refused = true;
	}
	CHECK(refused);
	CHECK_EQ(typed.at("rec_base_t").version, 2u);
	CHECK_EQ(MsgPack::unserialize(typed.at("rec_base_t").attributes).at("c").at("_type").str_view(), std::string_view("text"));
}

// The incarnation row: a cached schema is keyed by its record's stamp, so an index deleted and created again (its
// version restarted under a new group id) reads its new schema, never the one cached at the same version.
static void test_a_recreated_index_reads_its_new_schema() {
	Watchdog watchdog("schema incarnation");
	RecordsFake records({{"rec_inc", present(11, 1)}, {"rec_inc_b", present(12, 1)}});
	change_schema("rec_inc", MsgPack({{"old", {{"_type", "integer"}}}}));
	change_schema("rec_inc_b", MsgPack({{"new", {{"_type", "integer"}}}}));
	CHECK(names_field(read_schema("rec_inc")->serialize(), "old"));
	records.set("rec_inc", present(13, 2, records.at("rec_inc_b").attributes));   // version 2 as before, another group
	const auto schema = read_schema("rec_inc")->serialize();
	CHECK(names_field(schema, "new"));
	CHECK_FALSE(names_field(schema, "old"));
}

// R-P2b row 2: a write adding no field reads the record and replaces nothing.
static void test_a_cluster_write_adding_no_field_replaces_nothing() {
	Watchdog watchdog("schema unchanged");
	RecordsFake records({{"rec_same", present(14, 1)}});
	change_schema("rec_same", MsgPack({{"f", {{"_type", "integer"}}}}));
	change_schema("rec_same", MsgPack({{"f", {{"_type", "integer"}}}}));
	read_schema("rec_same");
	CHECK_EQ(records.replaces, 1);
	CHECK_EQ(records.at("rec_same").version, 2u);
}

// A PUT's schema (DatabaseHandler::write_schema) merges into the record as a single node's schema document does: the
// fields it does not name stay, and a field it retypes takes its type (a single node's PUT answers 204 there).
static void test_a_cluster_schema_put_keeps_the_records_other_fields() {
	Watchdog watchdog("schema put merges");
	RecordsFake records({{"rec_put", present(18, 1)}});
	const auto put = [](const MsgPack& fields) {
		DatabaseHandler handler(Endpoints{Endpoint("rec_put")}, cluster::unrequested, DB_CREATE_OR_OPEN | DB_WRITABLE);
		engine::sync_wait(handler.write_schema(fields));
	};
	const auto type_of = [&](const char* field) {
		const auto o = MsgPack::unserialize(records.at("rec_put").attributes);
		return o.find(field) == o.end() ? std::string() : std::string(o.at(field).at("_type").str_view());
	};
	put(MsgPack({{"a", {{"_type", "keyword"}}}}));
	put(MsgPack({{"f", {{"_type", "integer"}}}}));
	CHECK_EQ(records.at("rec_put").version, 3u);
	CHECK_EQ(type_of("a"), std::string("keyword"));
	CHECK_EQ(type_of("f"), std::string("integer"));
	put(MsgPack({{"f", {{"_type", "text"}}}}));
	CHECK_EQ(records.at("rec_put").version, 4u);
	CHECK_EQ(type_of("a"), std::string("keyword"));
	CHECK_EQ(type_of("f"), std::string("text"));
	CHECK_EQ(read_schema("rec_put")->at("f").at("_type").str_view(), std::string_view("text"));
}


// The idle housekeeping is a task of the control loop that ticks on its period (100 ms here, a minute in a node).
static void test_the_housekeeping_ticks_on_the_control_loop() {
	Watchdog watchdog("housekeeping");
	const auto first = manager()->housekeeping_ticks();
	CHECK(eventually([&] { return manager()->housekeeping_ticks() >= first + 3; }, 5s));
}


// How late the control loop ran its probe between two snapshots.
struct Lag {
	std::uint64_t wakes;
	std::uint64_t p99_us;
	std::uint64_t over_50ms;
};

static Lag lag_between(const reactor::LagSnapshot& before, const reactor::LagSnapshot& after) {
	const auto d = after.since(before);
	Lag lag{};
	std::uint64_t total = 0;
	for (std::size_t i = 0; i < reactor::LagSnapshot::buckets; ++i) {
		total += d.count[i];
		if (reactor::LagSnapshot::lower_us(i) >= 50000) {
			lag.over_50ms += d.count[i];
		}
	}
	lag.wakes = total;
	lag.p99_us = d.quantile_upper_us(0.99);
	return lag;
}

// Keeps the control loop's probe at its 1 ms interval, as a loop that serves requests does.
class Pulse {
public:
	Pulse() : thread_([this] {
		while (!stop_) {
			manager()->control_lag().note_activity();
			std::this_thread::sleep_for(20ms);
		}
	}) { }
	~Pulse() {
		stop_ = true;
		thread_.join();
	}

private:
	std::atomic<bool> stop_{false};
	std::thread thread_;
};

// A commit that takes 400 ms runs as a task of the control loop (the autocommit), and the loop keeps answering its
// probe the whole time: nothing on it waits for the commit. The commit is the group's checkpoint, which captures on
// the group's chore: holding that chore holds the commit.
static void test_the_control_loop_is_free_during_a_slow_commit() {
	Watchdog watchdog("slow commit");
	Pulse pulse;
	const auto endpoints = endpoints_of("slow_commit");
	auto entry = pin_index(*manager()->database_pool, endpoints[0].path, WRITE);
	Shard shard = use_index(entry, WRITE);
	engine::sync_wait(shard.ready());
	engine::sync_wait(shard.add_document(make("K1")));   // schedules the autocommit
	auto* group = entry.entry().group();
	CHECK(group != nullptr);
	SchedulerHold hold(manager()->database_pool->groups()->chore(group->group.id()));   // the commit waits for release()
	CHECK(entry->is_modified());

	const auto before = manager()->control_lag().snapshot();
	CHECK(eventually([&] { return hold.entered(); }));   // the group's chore is held
	std::this_thread::sleep_for(400ms);
	CHECK(entry->is_modified());                          // still not committed
	const auto during = manager()->control_lag().snapshot();
	hold.release();
	CHECK(eventually([&] { return !entry->is_modified(); }));

	const auto lag = lag_between(before, during);
	CHECK_GT(lag.wakes, 150u);              // the probe kept waking, about once a millisecond
	CHECK_EQ(lag.over_50ms, 0u);            // never 50 ms late
	CHECK_LE(lag.p99_us, 16384u);           // and p99 under 16 ms
}

// A schema load that waits 400 ms for its index runs as a task of the control loop, and the loop serves its other
// tasks and its probe meanwhile.
static void test_the_control_loop_is_free_during_a_schema_load() {
	Watchdog watchdog("slow schema load");
	Pulse pulse;
	const auto endpoints = endpoints_of("slow_schema");
	auto entry = pin_index(*manager()->database_pool, endpoints[0].path, WRITE);
	Shard shard = use_index(entry, WRITE_QUIET);
	apply_unrefreshed(shard, "K1");   // the schema read takes the turn
	std::atomic<bool> loaded{false};
	std::atomic<int> sentinels{0};
	const auto before = manager()->control_lag().snapshot();
	{
		HoldTurn hold(entry.entry(), WRITE);
		CHECK(entry.entry().engine().dirty());
		manager()->spawn_control([](const Endpoints& endpoints, std::atomic<bool>& loaded) -> task::task<void> {
			DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
			co_await manager()->schemas->get(&handler, nullptr);
			loaded = true;
		}(endpoints, loaded));
		CHECK(eventually([&] { return manager()->schemas->waiting() + manager()->schemas->loads() >= 1; }));
		// Other work on the loop is served while the load waits.
		for (int i = 0; i < 20; ++i) {
			manager()->spawn_control([](std::atomic<int>& sentinels) -> task::task<void> {
				++sentinels;
				co_return;
			}(sentinels));
			std::this_thread::sleep_for(20ms);
		}
		CHECK_EQ(sentinels.load(), 20);
		CHECK_FALSE(loaded.load());
	}
	const auto during = manager()->control_lag().snapshot();
	CHECK(eventually([&] { return loaded.load(); }));

	const auto lag = lag_between(before, during);
	CHECK_GT(lag.wakes, 150u);
	CHECK_EQ(lag.over_50ms, 0u);
	CHECK_LE(lag.p99_us, 16384u);
}


// ---- a shutdown that cannot finish a write in its bound ----

// One request on a connection of its own; the whole response (the server closes after it).
static std::string http_call(int port, const std::string& method, const std::string& path, const std::string& body = "", const std::string& content_type = "application/json") {
	const int fd = test_utils::connect_to(port);
	if (fd < 0) {
		return "";
	}
	timeval timeout{10, 0};
	::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	const auto request = method + " " + path + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\nContent-Type: " + content_type + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
	::send(fd, request.data(), request.size(), 0);
	std::string response;
	char buf[4096];
	ssize_t n;
	while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
		response.append(buf, static_cast<std::size_t>(n));
	}
	::close(fd);
	return response;
}

static const test_utils::ReservedPort abandon_port;
static constexpr int acked_writes = 5;

struct AbandonSpec {
	std::chrono::milliseconds bound = 2000ms;
	bool request = true;          // a PUT waits for the held turn (otherwise only the registry has work left)
	bool acked = false;           // acknowledged writes to another index before the shutdown
	bool second_signal = false;   // a second SIGTERM 1 s into the shutdown
	std::chrono::milliseconds release_after{0};   // the held turn is released this long into the shutdown (0: never)
};

// The child: a node whose index turn is held by a thread of its own, a PUT waiting for that turn, and a shutdown
// with a bound. The shutdown reports what it abandons and ends the process with status 75.
[[noreturn]] static void abandon_child(const char* log_path, AbandonSpec spec) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);   // freopen to a file leaves stderr buffered, and abort() does not flush it
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	RunningNode node("node_abandon_data", std::to_string(abandon_port.port()));
	if (!node.ready()) {
		std::_Exit(2);
	}
	manager()->shutdown_write_bound = spec.bound;
	auto entry = pin_index(*manager()->database_pool, endpoints_of("abandon")[0].path, WRITE);
	HoldTurn hold(entry.entry(), WRITE);

	int fd = -1;   // the PUT's connection
	if (spec.request) {
		fd = test_utils::connect_to(abandon_port.port());
		if (fd < 0) {
			std::_Exit(3);
		}
		const char* request = "PUT /abandon/1 HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nContent-Length: 9\r\n\r\n{\"a\":\"b\"}";
		::send(fd, request, std::strlen(request), 0);
		if (!eventually([] { return manager()->http_service->reactor(0).gate().inflight.load() == 1; })) {
			std::_Exit(4);
		}
		std::this_thread::sleep_for(300ms);   // the write is waiting for its turn
	}

	// Acknowledged: the answer was a 2xx. The shutdown follows at once, before the autocommit (200 ms) fires.
	for (int i = 1; spec.acked && i <= acked_writes; ++i) {
		const auto response = http_call(abandon_port.port(), "PUT", "/acked/" + std::to_string(i), "{\"marker\":\"ack-" + std::to_string(i) + "\"}");
		if (response.rfind("HTTP/1.1 2", 0) != 0) {
			std::_Exit(6);
		}
	}

	const auto now = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
	L(-LOG_NOTICE, NOTICE_COL, "SHUTDOWN_AT {}", now);
	manager()->shutdown(now, now);
	if (spec.second_signal) {
		std::this_thread::sleep_for(1s);
		manager()->signal_sig(SIGTERM);
	}
	if (spec.release_after.count() != 0) {
		std::this_thread::sleep_for(spec.release_after);
		hold.release();
		entry.release();   // the catalog closes the index only once nobody pins it
		if (!eventually([&] { return node.exited(); }, 60s)) {
			std::_Exit(7);
		}
		const int code = node.join();
		if (fd >= 0) {
			// The PUT's answer, as its client got it: the status line, or none when its connection was cut.
			timeval timeout{1, 0};
			::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
			std::string response;
			char buf[4096];
			ssize_t n;
			while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
				response.append(buf, static_cast<std::size_t>(n));
			}
			std::fprintf(stderr, "PUT_ANSWER %s\n", response.substr(0, response.find("\r\n")).c_str());
		}
		Logging::finish();
		Logging::join();
		std::_Exit(code);
	}
	std::this_thread::sleep_for(60s);   // the shutdown ends the process
	std::_Exit(5);
}

// The restart: the data directory of the abandoned node, and a read of what it acknowledged.
[[noreturn]] static void restart_child(const char* log_path, bool expect_put = false) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);   // freopen to a file leaves stderr buffered, and abort() does not flush it
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	RunningNode node("node_abandon_data", std::to_string(abandon_port.port()), true);
	if (!node.ready()) {
		std::_Exit(2);
	}
	int missing = 0;
	for (int i = 1; !expect_put && i <= acked_writes; ++i) {
		const auto response = http_call(abandon_port.port(), "GET", "/acked/" + std::to_string(i));
		if (response.rfind("HTTP/1.1 200", 0) != 0 || response.find("ack-" + std::to_string(i)) == std::string::npos) {
			std::fprintf(stderr, "MISSING acknowledged write %d: %s\n", i, response.substr(0, 60).c_str());
			++missing;
		}
	}
	if (expect_put) {
		const auto response = http_call(abandon_port.port(), "GET", "/abandon/1");
		if (response.rfind("HTTP/1.1 200", 0) != 0) {
			std::fprintf(stderr, "MISSING the write that was waiting at the shutdown: %s\n", response.substr(0, 60).c_str());
			++missing;
		}
	}
	std::fflush(nullptr);
	std::_Exit(missing == 0 ? 0 : 10 + missing);
}

static std::string read_file(const char* path) {
	std::string out;
	if (FILE* f = std::fopen(path, "r")) {
		char buf[4096];
		std::size_t n;
		while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
			out.append(buf, n);
		}
		std::fclose(f);
	}
	return out;
}

struct ChildResult {
	bool exited = false;
	int code = -1;
	std::chrono::steady_clock::duration took{};
};

// Forks a child that runs `body` and waits for it up to `limit`. Run before this process has threads.
template <typename F>
static ChildResult run_child(F&& body, std::chrono::seconds limit) {
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		body();
		std::_Exit(99);
	}
	CHECK(pid > 0);
	int status = 0;
	const auto began = std::chrono::steady_clock::now();
	pid_t done = 0;
	while ((done = ::waitpid(pid, &status, WNOHANG)) == 0 && std::chrono::steady_clock::now() - began < limit) {
		std::this_thread::sleep_for(50ms);
	}
	if (done == 0) {
		::kill(pid, SIGKILL);
		::waitpid(pid, &status, 0);
	}
	ChildResult result;
	result.took = std::chrono::steady_clock::now() - began;
	result.exited = done == pid && WIFEXITED(status);
	result.code = result.exited ? WEXITSTATUS(status) : -1;
	if (WIFSIGNALED(status)) {
		std::fprintf(stderr, "  the child ended with signal %d\n", WTERMSIG(status));
	}
	return result;
}

// How long the stop took: from the child's SHUTDOWN_AT line to its "Exiting" line, or to the line `marker` starts
// (the logs' own clock, so the process teardown after it, slow under a sanitizer, is not counted).
static long long stop_ms(const std::string& log, const char* marker = "Exiting with unfinished writes abandoned") {
	const auto at = log.find("SHUTDOWN_AT ");
	const auto exiting = log.find(marker);
	if (at == std::string::npos || exiting == std::string::npos) {
		return -1;
	}
	const auto line_start = log.rfind('\n', exiting);
	const auto stamp = log.substr(line_start == std::string::npos ? 0 : line_start + 1);
	const auto date = stamp.find("20");   // "▍2026-11-02 07:54:36.095 ..."
	std::tm tm{};
	if (date == std::string::npos || strptime(stamp.c_str() + date, "%Y-%m-%d %H:%M:%S", &tm) == nullptr) {
		return -1;
	}
	tm.tm_isdst = -1;
	const auto millis = std::stoll(stamp.substr(date + 20, 3));
	const long long exiting_ms = static_cast<long long>(std::mktime(&tm)) * 1000 + millis;
	return exiting_ms - std::stoll(log.substr(at + 12));
}

// A line of the report that names the abandoned index's key and its one pin held ("'<path>/abandon' (state, 1 pin, pinned)").
static bool names_the_abandoned_index(const std::string& log) {
	std::size_t at = 0;
	while (at < log.size()) {
		auto end = log.find('\n', at);
		if (end == std::string::npos) {
			end = log.size();
		}
		const auto line = log.substr(at, end - at);
		if (line.find("abandon' (") != std::string::npos && line.find(", 1 pin, pinned)") != std::string::npos) {
			return true;
		}
		at = end + 1;
	}
	return false;
}

// The shutdown abandons what it cannot finish in its bound and exits 75 (EX_TEMPFAIL). Every write acknowledged
// before it is there after a restart of the data directory. The stop is one bound long, not one for the service and
// another for the registry. The bound is under the reserve, so the HTTP stop gets the shortest grace and ends the
// write that waits for its turn.
static void test_a_shutdown_abandons_what_it_cannot_finish_within_its_bound() {
	const char* log_path = "node_abandon.log";
	AbandonSpec spec;
	spec.acked = true;
	const auto result = run_child([&] { abandon_child(log_path, spec); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 75);   // EX_TEMPFAIL
	const auto log = read_file(log_path);
	const auto stopped_in = stop_ms(log);
	CHECK_GE(stopped_in, 0);
	CHECK_LT(stopped_in, spec.bound.count() + 800);
	if (stopped_in >= spec.bound.count() + 800) {
		std::fprintf(stderr, "  stopped in %lld ms, bound %lld ms\n", stopped_in, static_cast<long long>(spec.bound.count()));
		std::fprintf(stderr, "%s\n", log.c_str());   // the timeline of the stop
	}   // one bound (and the log flush), where two bounds took more than twice the bound
	CHECK(log.find("Shutdown abandoned the indexes that are still in use") != std::string::npos);
	CHECK(names_the_abandoned_index(log));   // the turn is held under a pin, which the catalog names
	CHECK(log.find("unfinished item") == std::string::npos);   // the HTTP stop ended in its grace: the write was destroyed, not abandoned
	CHECK(log.find("Exiting with unfinished writes abandoned") != std::string::npos);

	// The restart reads back what the abandoned shutdown had acknowledged.
	const auto restart = run_child([&] { restart_child("node_restart.log"); }, 90s);
	CHECK(restart.exited);
	CHECK_EQ(restart.code, 0);
	if (restart.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_restart.log").c_str());
	}
}

// D16's arithmetic: the HTTP service's grace is half of what the budget has left after the reserve for the
// registry, so its stop (a grace, the force, a grace) ends before the budget does; with little left, the shortest.
static void test_the_http_grace_follows_the_time_left_in_the_budget() {
	const auto reserve = 5s;
	CHECK_EQ(XapiandManager::http_shutdown_grace(XapiandManager::default_shutdown_write_bound()).count(), 15000);
	for (auto left : {35000ms, 8000ms, 6000ms, 5100ms}) {
		const auto grace = XapiandManager::http_shutdown_grace(left);
		CHECK_LE(2 * grace, std::max(left - reserve, 2 * 250ms));
		CHECK_GE(grace, 250ms);
	}
	CHECK_EQ(XapiandManager::http_shutdown_grace(0ms).count(), 250);
	CHECK_EQ(XapiandManager::http_shutdown_grace(20000ms).count(), 7500);
}

// The stop's lifecycle table (docs/mechanisms/stop.md, "The bound of each step"): the steps that go on past their end
// (the control's first drain, Stop 1's graces) leave unbind its reserve while an unbind follows; the steps whose end
// abandons the stop (Stop 1's wait, the chores' cancel, Stop 2, Stop 3, unbind) keep the bound; the quiesce has the
// slice ahead of the graces.
static void test_the_stop_bounds_follow_the_lifecycle_table() {
	const auto t0 = std::chrono::steady_clock::time_point(std::chrono::hours(1));
	const auto reserve = cluster::Server::unbind_reserve;
	for (const auto bound : {XapiandManager::default_shutdown_write_bound(), std::chrono::milliseconds(2000)}) {
		const auto deadline = t0 + bound;
		const auto http_stop = 2 * XapiandManager::http_shutdown_grace(bound);
		for (const bool unbinds : {true, false}) {
			const auto b = XapiandManager::stop_bounds(deadline, t0, http_stop, unbinds);
			const auto goes_on = unbinds ? deadline - reserve : deadline;
			CHECK(b.quiesce == std::min(deadline, std::max(deadline - http_stop, t0 + 250ms)));
			CHECK(b.pre_drain == goes_on - http_stop);
			CHECK(b.graces == goes_on);
			CHECK(b.wait == deadline);
			CHECK(b.cancel == deadline);
			CHECK(b.drains == deadline);
			CHECK(b.join == deadline);
			CHECK(b.unbind == deadline);
		}
	}
	// The default bound, 35 s: the quiesce until 5 s in, the drain until 3.5 s in with an unbind to follow.
	const auto b = XapiandManager::stop_bounds(t0 + 35s, t0, 30000ms, true);
	CHECK(b.quiesce == t0 + 5s);
	CHECK(b.pre_drain == t0 + 3500ms);
	CHECK(b.graces == t0 + 33500ms);
}

// A write admitted before the stop that waits for its turn is let finish while the budget has time and its request's
// deadline holds (D238: the turn wait keeps its request deadline, request_budget, during a stop too): its turn comes
// 5 s into a 25 s budget, within the write's deadline and the HTTP stop's first grace (10 s). The write applies, the
// node exits 0 with nothing abandoned, and the restart reads the write.
static void test_a_write_waiting_for_its_turn_is_let_finish_while_the_budget_has_time() {
	const char* log_path = "node_late_write.log";
	AbandonSpec spec;
	spec.bound = 25s;
	spec.release_after = 5s;
	const auto result = run_child([&] { abandon_child(log_path, spec); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 0);
	const auto log = read_file(log_path);
	CHECK(log.find("Shutdown abandoned") == std::string::npos);
	CHECK(log.find("Exiting with unfinished writes abandoned") == std::string::npos);
	if (result.code != 0) {
		std::fprintf(stderr, "%s\n", log.c_str());
	}

	CHECK(log.find("PUT_ANSWER HTTP/1.1 2") != std::string::npos);

	const auto restart = run_child([&] { restart_child("node_late_restart.log", true); }, 90s);
	CHECK(restart.exited);
	CHECK_EQ(restart.code, 0);
	if (restart.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_late_restart.log").c_str());
	}
}

// The other side of D238: a write whose turn comes only after its request's deadline (8 s from its arrival; the turn
// comes 10 s into a 25 s stop) answers 503 at that deadline, and the node still exits 0 with nothing abandoned.
static void test_a_write_whose_turn_comes_after_its_deadline_answers_503_during_a_stop() {
	const char* log_path = "node_late_write_503.log";
	AbandonSpec spec;
	spec.bound = 25s;
	spec.release_after = 10s;
	const auto result = run_child([&] { abandon_child(log_path, spec); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 0);
	const auto log = read_file(log_path);
	CHECK(log.find("PUT_ANSWER HTTP/1.1 503") != std::string::npos);
	CHECK(log.find("Shutdown abandoned") == std::string::npos);
	CHECK(log.find("Exiting with unfinished writes abandoned") == std::string::npos);
	if (result.code != 0 || log.find("PUT_ANSWER HTTP/1.1 503") == std::string::npos) {
		std::fprintf(stderr, "%s\n", log.c_str());
	}
}

// The child: an autocommit of `late` that holds its turn, suspended in a checkpoint whose group chore is held, when
// the shutdown starts; a second autocommit of it fires while the shutdown drains the control loop.
[[noreturn]] static void late_autocommit_child(const char* log_path) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	RunningNode node("node_late_autocommit_data", std::to_string(abandon_port.port()));
	if (!node.ready()) {
		std::_Exit(2);
	}
	manager()->shutdown_write_bound = 2000ms;
	if (http_call(abandon_port.port(), "PUT", "/late/1", R"({"n":1})").rfind("HTTP/1.1 2", 0) != 0) {
		std::_Exit(6);
	}
	const auto endpoint = endpoints_of("late")[0];
	std::unique_ptr<SchedulerHold> chore;
	{
		// The first write's autocommit ends before the chore is held: the held chore then has none of its work.
		auto pin = pin_index(*manager()->database_pool, endpoint.path, WRITE);
		if (pin.entry().group() == nullptr) {
			std::_Exit(3);
		}
		if (!eventually([&] { return !pin->is_modified() && manager()->database_pool->detached() == 0; }, 10s)) {
			std::_Exit(7);
		}
		chore = std::make_unique<SchedulerHold>(manager()->database_pool->groups()->chore(pin.entry().group()->group.id()));
		if (!eventually([&] { return chore->entered(); })) {
			std::_Exit(8);
		}
	}
	// Placed while its apply is held, so the index is modified and the write's autocommit (200 ms) takes the turn and
	// waits in the checkpoint for the held chore: it is still detached when the shutdown starts.
	if (http_call(abandon_port.port(), "PUT", "/late/2?ack=none", R"({"n":2})").rfind("HTTP/1.1 202", 0) != 0) {
		std::_Exit(9);
	}
	if (!eventually([] { return manager()->database_pool->detached() != 0; }, 10s)) {
		std::_Exit(10);
	}
	XapiandManager::schedule_autocommit(endpoint);   // the next one fires 200 ms into the shutdown's drain
	const auto now = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
	L(-LOG_NOTICE, NOTICE_COL, "SHUTDOWN_AT {}", now);
	manager()->shutdown(now, now);
	std::this_thread::sleep_for(60s);   // the shutdown ends the process
	std::_Exit(5);
}

// A detached task (a timer's autocommit) that fires while the shutdown drains the control loop runs on that loop,
// not on the draining thread: there it would wait for the turn or the commit of a task of that loop, which only that
// thread resumes. The drain before the HTTP stop leaves it its two graces (2 x 250 ms in a 2 s bound), though the
// autocommit cannot end. Stop 2 waits for it to the bound, not to unbind's reserve; the stop ends in its bound,
// abandoning the index whose checkpoint cannot run, and leaves the autocommit suspended in that checkpoint running:
// destroying its frame would leave the group a waiter to resume.
static void test_an_autocommit_during_the_shutdown_drain_runs_on_the_control_loop() {
	const char* log_path = "node_late_autocommit.log";
	const auto result = run_child([&] { late_autocommit_child(log_path); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 75);   // EX_TEMPFAIL: the checkpoint's chore is held, so the index is abandoned
	const auto log = read_file(log_path);
	const bool left = log.find("The control loop's unfinished tasks are left running") != std::string::npos;
	CHECK(left);
	const auto http_in = stop_ms(log, "Stop 1: the HTTP service");
	CHECK_GE(http_in, 0);
	CHECK_LE(http_in, 2000 - 2 * 250 + 300);   // not at the deadline, with no time left for the requests
	// Stop 2's end, not the process's: Stop 3's join waits for the held index to the bound either way.
	const auto drained_in = stop_ms(log, "The control loop's unfinished tasks are left running");
	CHECK_GE(drained_in, 2000 - 100);   // Stop 2 waited for the autocommit until the bound
	const auto stopped_in = stop_ms(log);
	CHECK_GE(stopped_in, drained_in);
	CHECK_LT(stopped_in, 2000 + 800);
	if (result.code != 75 || !left || http_in < 0 || http_in > 2000 - 2 * 250 + 300 || drained_in < 2000 - 100 || stopped_in < drained_in || stopped_in >= 2000 + 800) {
		std::fprintf(stderr, "%s\n", log.c_str());
	}
}

// The child: a task on an HTTP loop awaits an index chore that runs, held, until `release` after the shutdown starts.
// Prints whether the task's frame, where the chore's awaiter is, was destroyed while the chore still ran: the frame's
// destructor writes it at once, since a stop that abandons ends the process before the child's own report.
struct HeldChore {
	std::mutex m;
	std::condition_variable cv;
	bool released = false;
	std::atomic<bool> entered{false};
	std::atomic<bool> running{false};
	std::atomic<bool> frame_alive{false};
	std::atomic<bool> destroyed_under_chore{false};
};
static HeldChore held_chore;

static task::task<void> await_the_held_chore(IndexChores& chores) {
	struct Frame {
		Frame() { held_chore.frame_alive = true; }
		~Frame() {
			held_chore.frame_alive = false;
			if (held_chore.running) {
				std::fputs("CHORE_FRAME destroyed under its chore\n", stderr);
			}
		}
	} frame;
	co_await chores.run(engine::ChoreClass::query, [] {
		held_chore.running = true;
		held_chore.entered = true;
		std::unique_lock<std::mutex> lk(held_chore.m);
		held_chore.cv.wait(lk, [] { return held_chore.released; });
		if (!held_chore.frame_alive) {
			held_chore.destroyed_under_chore = true;   // its awaiter's frame is gone: the resume reads freed memory
		}
		held_chore.running = false;
	});
}

[[noreturn]] static void held_chore_child(const char* log_path, std::chrono::milliseconds release) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	RunningNode node("node_held_chore_data", std::to_string(abandon_port.port()));
	if (!node.ready()) {
		std::_Exit(2);
	}
	const auto bound = 4000ms;
	manager()->shutdown_write_bound = bound;
	auto* chores = new IndexChores(manager()->database_pool->work_pool());   // left: the process ends with it
	auto& host = *manager()->http_hosts.at(0);
	host.post_call([](void* arg) {
		auto* c = static_cast<IndexChores*>(arg);
		manager()->http_hosts.at(0)->spawn(await_the_held_chore(*c));
	}, chores);
	if (!eventually([] { return held_chore.entered.load(); })) {
		std::_Exit(3);
	}
	const auto now = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
	L(-LOG_NOTICE, NOTICE_COL, "SHUTDOWN_AT {}", now);
	manager()->shutdown(now, now);
	std::this_thread::sleep_for(release);
	{
		std::lock_guard<std::mutex> lk(held_chore.m);
		held_chore.released = true;
	}
	held_chore.cv.notify_all();
	if (!eventually([&] { return node.exited(); }, 60s)) {
		std::_Exit(7);
	}
	const int code = node.join();
	std::fprintf(stderr, "CHORE_FRAME %s\n", held_chore.destroyed_under_chore ? "destroyed" : "kept");
	Logging::finish();
	Logging::join();
	std::_Exit(code);
}

// The chores' cancel abandons the stop at the bound, never earlier: a task suspended on an HTTP loop awaits a chore
// that runs past the bound less unbind's reserve and ends before the bound. The stop waits for it and goes on, and
// the task's frame, where the chore's awaiter is, is not destroyed under the running chore (run it under ASan too).
static void test_a_chore_running_into_unbinds_reserve_is_waited_for() {
	const char* log_path = "node_held_chore.log";
	const auto result = run_child([&] { held_chore_child(log_path, 4000ms - cluster::Server::unbind_reserve + 250ms); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 0);
	const auto log = read_file(log_path);
	CHECK(log.find("Index chores were still running") == std::string::npos);
	CHECK(log.find("CHORE_FRAME kept") != std::string::npos);
	if (result.code != 0 || log.find("CHORE_FRAME kept") == std::string::npos) {
		std::fprintf(stderr, "%s\n", log.c_str());
	}
}

// A chore still running at the bound abandons the stop: the same held chore, released 500 ms past the bound. The
// stop exits 75 at the bound with the chores' warning, and the task's frame, where the chore's awaiter is, is never
// destroyed under the running chore (run it under ASan too: going on to destroy_roots frees it).
static void test_a_chore_running_past_the_bound_abandons_the_stop() {
	const char* log_path = "node_held_chore_past.log";
	const auto result = run_child([&] { held_chore_child(log_path, 4000ms + 500ms); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 75);   // EX_TEMPFAIL
	const auto log = read_file(log_path);
	const bool warned = log.find("Index chores were still running") != std::string::npos;
	const bool destroyed = log.find("CHORE_FRAME destroyed") != std::string::npos;
	CHECK(warned);
	CHECK(!destroyed);
	if (result.code != 75 || !warned || destroyed) {
		std::fprintf(stderr, "%s\n", log.c_str());
	}
}

// ---- a write whose client half-closes after its body ----

static const test_utils::ReservedPort half_close_port;

// The child: a PUT that waits for a held turn while its client half-closes (the server reads its EOF, which requests
// the request's token), then the turn is let go. The write is admitted, so it completes and is answered.
[[noreturn]] static void half_closed_put_child(const char* log_path) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	int code = 0;
	{
		RunningNode node("node_half_close_data", std::to_string(half_close_port.port()));
		if (!node.ready()) {
			std::_Exit(2);
		}
		std::optional<IndexPin> entry(pin_index(*manager()->database_pool, endpoints_of("half_closed")[0].path, WRITE));
		std::optional<HoldTurn> hold(std::in_place, entry->entry(), WRITE);
		const int fd = test_utils::connect_to(half_close_port.port());
		if (fd < 0) {
			std::_Exit(3);
		}
		const char* request = "PUT /half_closed/1?commit HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nContent-Length: 21\r\n\r\n{\"marker\":\"half-way\"}";
		::send(fd, request, std::strlen(request), 0);
		::shutdown(fd, SHUT_WR);   // the body is whole; the client sends nothing more
		if (!eventually([] { return manager()->http_service->reactor(0).gate().inflight.load() == 1; })) {
			std::_Exit(4);
		}
		std::this_thread::sleep_for(300ms);   // the server has read the EOF while the write waits for its turn
		hold.reset();
		entry.reset();
		timeval timeout{10, 0};
		::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
		std::string response;
		char buf[4096];
		ssize_t n;
		while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
			response.append(buf, static_cast<std::size_t>(n));
		}
		::close(fd);
		if (response.rfind("HTTP/1.1 204", 0) != 0) {
			std::fprintf(stderr, "HALF-CLOSED PUT answered: %s\n", response.substr(0, 80).c_str());
			code = 5;
		}
	}   // the node stops
	Logging::finish();
	Logging::join();
	std::_Exit(code);
}

// The restart: the half-closed write is there.
[[noreturn]] static void half_closed_restart_child(const char* log_path) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	RunningNode node("node_half_close_data", std::to_string(half_close_port.port()), true);
	if (!node.ready()) {
		std::_Exit(2);
	}
	const auto response = http_call(half_close_port.port(), "GET", "/half_closed/1");
	if (response.rfind("HTTP/1.1 200", 0) != 0 || response.find("half-way") == std::string::npos) {
		std::fprintf(stderr, "MISSING the half-closed write: %s\n", response.substr(0, 80).c_str());
		std::_Exit(10);
	}
	std::_Exit(0);
}

// A PUT whose client half-closes after its body completes durably (T9): the EOF cancels reads, not an admitted write.
static void test_a_put_whose_client_half_closes_completes_durably() {
	const auto result = run_child([&] { half_closed_put_child("node_half_close.log"); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 0);
	if (result.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_half_close.log").c_str());
	}
	const auto restart = run_child([&] { half_closed_restart_child("node_half_close_restart.log"); }, 90s);
	CHECK(restart.exited);
	CHECK_EQ(restart.code, 0);
	if (restart.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_half_close_restart.log").c_str());
	}
}

// ---- a commit of a list of indexes whose client half-closes ----

static const test_utils::ReservedPort half_close_list_port;

// The child: a write applied to hcl_kept and not committed, then a half-closed POST /hcl_new,hcl_kept/:commit whose
// resolution of hcl_new waits in its settings load (the reserved index's turn is held) while the server reads the EOF.
// The process then ends without a stop, as a kill -9 ends it.
[[noreturn]] static void half_closed_list_commit_child(const char* log_path) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	RunningNode node("node_half_close_list_data", std::to_string(half_close_list_port.port()));
	if (!node.ready()) {
		std::_Exit(2);
	}
	auto& pool = *manager()->database_pool;
	{
		auto entry = pin_index(pool, endpoints_of("hcl_kept")[0].path, WRITE_QUIET);
		Shard shard = use_index(entry, WRITE_QUIET);
		engine::sync_wait(shard.add_document(make("K1")));
	}
	const auto reserved = endpoints_of(".xapiand/indexes");
	auto entry = pin_index(pool, reserved[0].path, WRITE);
	Shard shard = use_index(entry, WRITE_QUIET);
	if (!eventually([] { return autocommits_in_flight() == 0; })) {
		std::_Exit(6);
	}
	engine::sync_wait(shard.add_document(make("hcl_marker")));   // so that a read of the index takes its turn
	auto& resolver = *manager()->index_settings_resolver;
	const auto loads = resolver.loads();
	std::optional<HoldTurn> hold(std::in_place, entry.entry(), WRITE);
	if (!entry.entry().engine().dirty()) {
		std::_Exit(7);   // an autocommit refreshed the marker: the settings load would not wait
	}
	const int fd = test_utils::connect_to(half_close_list_port.port());
	if (fd < 0) {
		std::_Exit(3);
	}
	const char* request = "POST /hcl_new,hcl_kept/:commit HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nContent-Length: 0\r\n\r\n";
	::send(fd, request, std::strlen(request), 0);
	::shutdown(fd, SHUT_WR);
	if (!eventually([&] { return resolver.loads() > loads; })) {
		std::_Exit(4);   // a resolution that ends before it names hcl_new
	}
	std::this_thread::sleep_for(300ms);   // the server has read the EOF while hcl_new's settings load waits
	hold.reset();
	timeval timeout{10, 0};
	::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	std::string response;
	char buf[4096];
	ssize_t n;
	while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
		response.append(buf, static_cast<std::size_t>(n));
	}
	::close(fd);
	if (response.rfind("HTTP/1.1 200", 0) != 0) {
		std::fprintf(stderr, "HALF-CLOSED COMMIT answered: %s\n", response.substr(0, 80).c_str());
		std::_Exit(5);
	}
	std::_Exit(0);
}

// The restart: the write the half-closed commit committed is there.
[[noreturn]] static void half_closed_list_restart_child(const char* log_path) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	RunningNode node("node_half_close_list_data", std::to_string(half_close_list_port.port()), true);
	if (!node.ready()) {
		std::_Exit(2);
	}
	const auto hits = engine::sync_wait(DatabaseHandler(endpoints_of("hcl_kept"), cluster::unrequested, DB_OPEN).get_mset(engine::Query::term("f", "body"))).hits.size();
	if (hits != 1) {
		std::fprintf(stderr, "MISSING the write the half-closed commit committed: %zu hits\n", hits);
		std::_Exit(10);
	}
	std::_Exit(0);
}

// A commit that names a list of indexes, whose client half-closes, commits and is answered: only a search or a count
// gives up between its names when its client leaves (docs/design/wide-search-loop.md, D1).
static void test_a_half_closed_commit_of_a_list_commits_durably() {
	const auto result = run_child([&] { half_closed_list_commit_child("node_half_close_list.log"); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 0);
	if (result.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_half_close_list.log").c_str());
	}
	const auto restart = run_child([&] { half_closed_list_restart_child("node_half_close_list_restart.log"); }, 90s);
	CHECK(restart.exited);
	CHECK_EQ(restart.code, 0);
	if (restart.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_half_close_list_restart.log").c_str());
	}
}

// ---- a kill during create, and the root's records after the restart (B35 (a), (d)) ----

// The indexes under a data directory as the pool lays them out: a directory holding `strata` or `.__1`, nested ones too.
static std::vector<std::string> indexes_on_disk(const std::string& dir) {
	std::vector<std::string> out;
	for (auto it = std::filesystem::recursive_directory_iterator(dir); it != std::filesystem::recursive_directory_iterator(); ++it) {
		const auto name = it->path().filename().string();
		if (!it->is_directory() || name.starts_with('.') || name == "strata") {
			if (it->is_directory()) {
				it.disable_recursion_pending();
			}
			continue;
		}
		if (std::filesystem::is_directory(it->path() / "strata") || std::filesystem::is_directory(it->path() / ".__1")) {
			out.push_back(std::filesystem::relative(it->path(), dir).string());
		}
	}
	std::sort(out.begin(), out.end());
	return out;
}

static const test_utils::ReservedPort names_crash_port;
static const char* const names_crash_dir = "node_names_crash_data";

// The create of `name` over HTTP: every third name (ending in `/s`) is an index of two shards, whose directory holds
// `.__1` and `.__2`, not `strata`; the others are made by their first document, {"n":1} at id 1.
static std::string create_request(int port, const std::string& name) {
	return name.ends_with("/s")
		? http_call(port, "PUT", "/" + name + "/", R"({"_settings":{"number_of_shards":2,"number_of_replicas":0}})")
		: http_call(port, "PUT", "/" + name + "/1", R"({"n":1})");
}

// The child: creates indexes one after another, nested and sharded ones among them, until it is killed. The name of
// each whose PUT answered is appended to `done_path` once it has.
[[noreturn]] static void names_crash_child(const char* log_path, const char* done_path, int round) {
	std::freopen(log_path, "a", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	const auto done = std::filesystem::absolute(done_path).string();
	RunningNode node(names_crash_dir, std::to_string(names_crash_port.port()), true);
	if (!node.ready()) {
		std::_Exit(2);
	}
	for (int i = 0;; ++i) {
		const auto name = "crash/r" + std::to_string(round) + "/t" + std::to_string(i / 3) + (i % 3 == 1 ? "/u" : i % 3 == 2 ? "/s" : "");
		const auto response = create_request(names_crash_port.port(), name);
		if (response.rfind("HTTP/1.1 2", 0) == 0) {
			if (FILE* file = std::fopen(done.c_str(), "a")) {
				std::fprintf(file, "%s\n", name.c_str());
				std::fclose(file);
			}
		}
	}
}

// The restart: the root records every index the kills left on disk, every index whose create answered among them. A
// record with nothing on disk is a create killed past its record and before its replica (D5: the record comes first),
// which never answered, at most one per killed round; start leaves it (D8: nothing on disk creates or erases a
// record), and its retried create founds it, after which the records are the disk's.
[[noreturn]] static void names_crash_restart_child(const char* log_path, const char* done_path, int rounds) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	const auto done = read_file(done_path);
	const auto data = std::filesystem::absolute(names_crash_dir).string();   // the node runs inside it
	RunningNode node(names_crash_dir, std::to_string(names_crash_port.port()), true);
	if (!node.ready()) {
		std::_Exit(2);
	}
	auto* records = manager()->database_pool->records();
	const auto recorded = records != nullptr ? records->index_paths("", 0, std::chrono::steady_clock::now() + std::chrono::seconds(6)) : std::nullopt;
	if (!recorded) {
		std::_Exit(3);
	}
	const auto walked = indexes_on_disk(data);
	if (!std::includes(recorded->begin(), recorded->end(), walked.begin(), walked.end())) {
		std::fprintf(stderr, "AN INDEX ON DISK IS NOT RECORDED: %zu recorded, %zu on disk\n", recorded->size(), walked.size());
		std::_Exit(4);
	}
	std::vector<std::string> unplaced;
	std::set_difference(recorded->begin(), recorded->end(), walked.begin(), walked.end(), std::back_inserter(unplaced));
	if (unplaced.size() > static_cast<std::size_t>(rounds)) {
		std::fprintf(stderr, "%zu RECORDS WITH NOTHING ON DISK, past one per killed round (%d)\n", unplaced.size(), rounds);
		std::_Exit(4);
	}
	std::size_t created = 0;
	for (std::size_t from = 0; from < done.size(); ) {
		auto eol = done.find('\n', from);
		eol = eol == std::string::npos ? done.size() : eol;
		const auto name = done.substr(from, eol - from);
		from = eol + 1;
		if (!std::binary_search(walked.begin(), walked.end(), name)) {
			std::fprintf(stderr, "MISSING %s, whose create answered\n", name.c_str());
			std::_Exit(5);
		}
		++created;
	}
	const auto listed = http_call(names_crash_port.port(), "COUNT", "/crash/**/");
	if (listed.rfind("HTTP/1.1 200", 0) != 0) {
		std::fprintf(stderr, "PATTERN crash/** answered %s\n", listed.substr(0, listed.find('\n')).c_str());
		std::_Exit(6);
	}
	for (const auto& name : unplaced) {
		const auto response = create_request(names_crash_port.port(), name);
		if (response.rfind("HTTP/1.1 2", 0) != 0) {
			std::fprintf(stderr, "THE RETRIED CREATE OF %s answered %s\n", name.c_str(), response.substr(0, response.find('\n')).c_str());
			std::_Exit(8);
		}
		if (!name.ends_with("/s")) {
			const auto got = http_call(names_crash_port.port(), "GET", "/" + name + "/1");
			if (got.rfind("HTTP/1.1 200", 0) != 0 || got.find("\"n\"") == std::string::npos) {
				std::fprintf(stderr, "THE RETRIED CREATE OF %s does not read back: %s\n", name.c_str(), got.substr(0, got.find('\n')).c_str());
				std::_Exit(10);
			}
		}
	}
	const auto after = records->index_paths("", 0, std::chrono::steady_clock::now() + std::chrono::seconds(6));
	if (!after || *after != indexes_on_disk(data)) {
		std::fprintf(stderr, "THE RECORDS DIFFER after the retried creates: %zu recorded, %zu on disk\n", after ? after->size() : 0, indexes_on_disk(data).size());
		std::_Exit(9);
	}
	std::fprintf(stderr, "NAMES %zu, created %zu, resumed %zu\n", walked.size(), created, unplaced.size());
	std::_Exit(created == 0 ? 7 : 0);
}

// B35 (a), (d): a kill during create leaves the root's records consistent with the data directory after the restart.
// Three rounds of creates are each killed while they run; then a node restarts on what they left: every index on disk
// is recorded, and a record a kill left before its replica is founded by the create's retry.
static void test_a_kill_during_create_leaves_the_records_consistent() {
	const char* log_path = "node_names_crash.log";
	const char* done_path = "node_names_crash.done";
	std::filesystem::remove_all(names_crash_dir);
	std::filesystem::remove(log_path);
	std::filesystem::remove(done_path);
	std::mt19937 rng(20261117);
	constexpr int rounds = 3;
	for (int round = 0; round < rounds; ++round) {
		std::fflush(nullptr);
		const pid_t pid = ::fork();
		if (pid == 0) {
			names_crash_child(log_path, done_path, round);
		}
		CHECK(pid > 0);
		// Kill it a moment after its creates have begun, at a point no one chose.
		const auto lines = [&] { const auto text = read_file(done_path); return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')); };
		const auto before = lines();
		const auto began = std::chrono::steady_clock::now();
		while (lines() < before + 5 && std::chrono::steady_clock::now() - began < 60s) {
			std::this_thread::sleep_for(5ms);
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(std::uniform_int_distribution<int>(0, 40)(rng)));
		::kill(pid, SIGKILL);
		int status = 0;
		::waitpid(pid, &status, 0);
		CHECK(WIFSIGNALED(status));
	}
	const auto restart = run_child([&] { names_crash_restart_child("node_names_crash_restart.log", done_path, rounds); }, 90s);
	CHECK(restart.exited);
	CHECK_EQ(restart.code, 0);
	if (restart.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_names_crash_restart.log").c_str());
	}
}

// ---- a kill at each step of a create (docs/design/shard-group-host/start-store.md, crash points) ----

static const char* const create_steps_dir = "node_create_steps_data";
static constexpr std::string_view create_steps[] = {"recorded", "marker", "pending", "strata", "row"};

// The index each case creates: `steps/plain/at_<step>` (made by its first document) or `steps/sharded/at_<step>/s`
// (two shards, killed at the second's step, the first whole). The prefix keeps `strata`, a reserved segment, out.
static std::string create_step_name(std::string_view step, bool sharded) {
	return std::string(sharded ? "steps/sharded/at_" : "steps/plain/at_") + std::string(step) + (sharded ? "/s" : "");
}

// The child: creates the case's index and is killed at `step` of its replica (of its shard `.__2` when sharded).
[[noreturn]] static void create_step_child(const char* log_path, std::string_view step, bool sharded) {
	std::freopen(log_path, "a", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	const auto name = create_step_name(step, sharded);
	const auto target = sharded ? name + "/.__2" : name;
	DatabasePool::create_step = [&](std::string_view at, std::string_view path) {
		if (at == step && path.ends_with(target)) {
			std::_Exit(9);
		}
	};
	RunningNode node(create_steps_dir, std::to_string(names_crash_port.port()), true);
	if (!node.ready()) {
		std::_Exit(2);
	}
	const auto response = create_request(names_crash_port.port(), name);
	std::fprintf(stderr, "NOT KILLED at %s of %s: %s\n", std::string(step).c_str(), name.c_str(), response.substr(0, response.find('\n')).c_str());
	std::_Exit(3);
}

// The restart, for every case: the root records each index (its record precedes every step) and every index on disk;
// a plain index is on disk from `strata` on (an earlier kill leaves no engine directory, its entry, when listed, turns
// `live`), a sharded one by its first shard; no document was written. The retried create of each answers, after which
// the records are the disk's, both shards are made and the document reads back.
[[noreturn]] static void create_steps_restart_child(const char* log_path) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	const auto data = std::filesystem::absolute(create_steps_dir).string();   // the node runs inside it
	RunningNode node(create_steps_dir, std::to_string(names_crash_port.port()), true);
	if (!node.ready()) {
		std::_Exit(2);
	}
	const auto port = names_crash_port.port();
	auto* records = manager()->database_pool->records();
	const auto recorded = records != nullptr ? records->index_paths("", 0, std::chrono::steady_clock::now() + std::chrono::seconds(6)) : std::nullopt;
	if (!recorded) {
		std::_Exit(3);
	}
	const auto walked = indexes_on_disk(data);
	if (!std::includes(recorded->begin(), recorded->end(), walked.begin(), walked.end())) {
		std::fprintf(stderr, "AN INDEX ON DISK IS NOT RECORDED: %zu recorded, %zu on disk\n", recorded->size(), walked.size());
		std::_Exit(4);
	}
	int failed = 0;
	for (const bool sharded : {false, true}) {
		for (const auto step : create_steps) {
			const auto name = create_step_name(step, sharded);
			const bool on_disk = sharded || step == "strata" || step == "row";
			if (!std::binary_search(recorded->begin(), recorded->end(), name)) {
				std::fprintf(stderr, "%s: NOT RECORDED\n", name.c_str());
				++failed;
			}
			if (std::binary_search(walked.begin(), walked.end(), name) != on_disk) {
				std::fprintf(stderr, "%s: on disk %d, expected %d\n", name.c_str(), !on_disk, on_disk);
				++failed;
			}
			if (!sharded) {
				const auto got = http_call(port, "GET", "/" + name + "/1");
				if (got.rfind("HTTP/1.1 404", 0) != 0) {
					std::fprintf(stderr, "%s: a document the killed create never wrote answered %s\n", name.c_str(), got.substr(0, got.find('\n')).c_str());
					++failed;
				}
			}
			const auto response = create_request(port, name);
			if (response.rfind("HTTP/1.1 2", 0) != 0) {
				std::fprintf(stderr, "%s: THE RETRIED CREATE answered %s\n", name.c_str(), response.substr(0, response.find('\n')).c_str());
				++failed;
				continue;
			}
			if (sharded) {
				for (const char* shard : {"/.__1/strata", "/.__2/strata"}) {
					if (!std::filesystem::is_directory(data + "/" + name + shard)) {
						std::fprintf(stderr, "%s: no %s after the retried create\n", name.c_str(), shard);
						++failed;
					}
				}
			} else {
				const auto got = http_call(port, "GET", "/" + name + "/1");
				if (got.rfind("HTTP/1.1 200", 0) != 0 || got.find("\"n\"") == std::string::npos) {
					std::fprintf(stderr, "%s: the retried create does not read back: %s\n", name.c_str(), got.substr(0, got.find('\n')).c_str());
					++failed;
				}
			}
		}
	}
	const auto after = records->index_paths("", 0, std::chrono::steady_clock::now() + std::chrono::seconds(6));
	if (!after || *after != indexes_on_disk(data)) {
		std::fprintf(stderr, "THE RECORDS DIFFER after the retried creates: %zu recorded, %zu on disk\n", after ? after->size() : 0, indexes_on_disk(data).size());
		++failed;
	}
	std::_Exit(failed == 0 ? 0 : 10 + std::min(failed, 50));
}

// Every step of a create, killed there: the restart finds what the crash table names, and the create's retry resumes
// it (the found's resume: a record founds, a listed marker is kept, an unlisted one replaced).
static void test_a_kill_at_each_create_step_is_resumed_by_its_retry() {
	std::filesystem::remove_all(create_steps_dir);
	const char* log_path = "node_create_steps.log";
	std::filesystem::remove(log_path);
	for (const bool sharded : {false, true}) {
		for (const auto step : create_steps) {
			const auto killed = run_child([&] { create_step_child(log_path, step, sharded); }, 90s);
			CHECK(killed.exited);
			CHECK_EQ(killed.code, 9);
			if (killed.code != 9) {
				std::fprintf(stderr, "%s (%s)\n%s\n", std::string(step).c_str(), sharded ? "sharded" : "plain", read_file(log_path).c_str());
			}
		}
	}
	const auto restart = run_child([&] { create_steps_restart_child("node_create_steps_restart.log"); }, 90s);
	CHECK(restart.exited);
	CHECK_EQ(restart.code, 0);
	if (restart.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_create_steps_restart.log").c_str());
	}
}

// B35 (d), L7: indexes the replica list holds and the root lacks (both made by hand here) register at the start, from
// the list. The first start is killed after its fifth registration; the restart registers the rest, each once, and the
// root then records them all.
static const char* const register_dir = "node_register_data";

[[noreturn]] static void register_child(const char* log_path, int kill_after, const char* count_path) {
	std::freopen(log_path, "a", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);
	int registered = 0;
	const auto counted = std::filesystem::absolute(count_path).string();
	const auto data = std::filesystem::absolute(register_dir).string();   // the node runs inside it
	DatabasePool::register_step = [&](std::string_view) {
		++registered;
		if (FILE* file = std::fopen(counted.c_str(), "w")) {
			std::fprintf(file, "%d\n", registered);
			std::fclose(file);
		}
		if (registered == kill_after) {
			std::_Exit(9);   // a crash in the middle of the registration
		}
	};
	RunningNode node(register_dir, std::to_string(names_crash_port.port()), true);
	if (!node.ready()) {
		std::_Exit(2);
	}
	const auto recorded = manager()->database_pool->records()->index_paths("reg/", 0, std::chrono::steady_clock::now() + std::chrono::seconds(6));
	if (!recorded || *recorded != indexes_on_disk(data)) {
		std::fprintf(stderr, "RECORDS %zu, on disk %zu\n", recorded ? recorded->size() : 0, indexes_on_disk(data).size());
		std::_Exit(4);
	}
	std::_Exit(0);
}

static void test_a_kill_during_registration_registers_every_index_after_the_restart() {
	std::filesystem::remove_all(register_dir);
	{
		const auto list_dir = std::string(register_dir) + "/.xapiand/groups.replicas";
		std::filesystem::create_directories(list_dir);
		ReplicaList list(std::make_shared<kronuz::journal::PosixIO>(list_dir, engine::strata::posix_io_options()), list_dir);
		std::uint64_t group = 1;
		for (int i = 0; i < 20; ++i) {
			const auto index = "reg/i" + std::to_string(i);
			std::filesystem::create_directories(std::string(register_dir) + "/" + index + "/strata");
			list.put({group++, 1, ReplicaList::State::live, index}, false);
			if (i % 4 == 0) {
				std::filesystem::create_directories(std::string(register_dir) + "/" + index + "/sub/.__1/strata");
				list.put({group++, 1, ReplicaList::State::live, index + "/sub/.__1"}, false);
			}
		}
		list.flush();
	}
	const char* count_path = "node_register.count";
	std::filesystem::remove(count_path);
	const auto killed = run_child([&] { register_child("node_register.log", 5, count_path); }, 90s);
	CHECK(killed.exited);
	CHECK_EQ(killed.code, 9);
	CHECK_EQ(read_file(count_path), std::string("5\n"));
	const auto restart = run_child([&] { register_child("node_register_restart.log", 0, count_path); }, 90s);
	CHECK(restart.exited);
	CHECK_EQ(restart.code, 0);
	CHECK_EQ(read_file(count_path), std::string("20\n"));   // 25 on disk, 5 recorded before the kill: 20 registered once
	if (restart.code != 0) {
		std::fprintf(stderr, "%s\n", read_file("node_register_restart.log").c_str());
	}
}

// The service stops at once; the registry cannot close an index whose turn a thread holds, and its close ends at the
// bound like the rest of the stop (it used to wait without a limit).
static void test_a_registry_that_cannot_close_ends_the_stop_at_the_bound() {
	const char* log_path = "node_registry.log";
	AbandonSpec spec;
	spec.request = false;
	const auto result = run_child([&] { abandon_child(log_path, spec); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 75);
	const auto log = read_file(log_path);
	const auto stopped_in = stop_ms(log);
	CHECK_GE(stopped_in, spec.bound.count() - 100);   // it waited for the indexes
	CHECK_LT(stopped_in, spec.bound.count() + 800);
	if (stopped_in >= spec.bound.count() + 800) {
		std::fprintf(stderr, "  stopped in %lld ms, bound %lld ms\n", stopped_in, static_cast<long long>(spec.bound.count()));
		std::fprintf(stderr, "%s\n", log.c_str());   // the timeline of the stop
	}
	CHECK(log.find("Shutdown abandoned the indexes that are still in use") != std::string::npos);
	CHECK(names_the_abandoned_index(log));   // the turn is held under a pin, which the catalog names
	CHECK(log.find("unfinished item") == std::string::npos);   // the service itself stopped
	CHECK(log.find("Exiting with unfinished writes abandoned") != std::string::npos);
}

// A node that serves a write and is told to stop: the stop's steps run in the order the note states, and the status is 0.
[[noreturn]] static void ordered_stop_child(const char* log_path) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);   // freopen to a file leaves stderr buffered, and abort() does not flush it
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	{
		RunningNode node("node_order_data", std::to_string(abandon_port.port()));
		if (!node.ready()) {
			std::_Exit(2);
		}
		const auto response = http_call(abandon_port.port(), "PUT", "/ordered/1", "{\"a\":\"b\"}");
		if (response.rfind("HTTP/1.1 2", 0) != 0) {
			std::_Exit(3);
		}
	}   // the node's destructor stops it: the shutdown, then join()
	Logging::finish();
	Logging::join();
	std::_Exit(0);
}

// The stop: the HTTP service, then the autocommits, then the indexes (each group checkpoints at its close).
static void test_the_stop_runs_in_its_stated_order() {
	const char* log_path = "node_order.log";
	const auto result = run_child([&] { ordered_stop_child(log_path); }, 60s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 0);
	const auto log = read_file(log_path);
	std::size_t at = 0;
	for (const char* step : {"Stop 1: the HTTP service", "Stop 2: the autocommits", "Stop 3: the indexes"}) {
		const auto found = log.find(step, at);
		CHECK(found != std::string::npos);
		if (found == std::string::npos) {
			std::fprintf(stderr, "  step \"%s\" is missing or out of order in:\n%s\n", step, log.c_str());
			break;
		}
		CHECK_EQ(log.rfind(step), found);   // each step is logged once
		at = found;
	}
}

// A second SIGTERM during the bound ends the wait and the registry's, and the process exits 75 at once.
static void test_a_second_signal_ends_the_shutdowns_wait() {
	const char* log_path = "node_signal.log";
	AbandonSpec spec;
	spec.bound = 60s;
	spec.second_signal = true;
	const auto result = run_child([&] { abandon_child(log_path, spec); }, 90s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 75);
	CHECK_LT(result.took, 20s);   // not the 30 s the write waits for its turn, nor the 60 s bound
	const auto log = read_file(log_path);
	CHECK(log.find("stopped by a second signal") != std::string::npos);
	CHECK(log.find("Exiting with unfinished writes abandoned") != std::string::npos);
}

// A node whose port is taken cannot set itself up: it ends the process with a status, and says why.
[[noreturn]] static void taken_port_child(const char* log_path) {
	std::freopen(log_path, "w", stderr);
	std::setvbuf(stderr, nullptr, _IONBF, 0);   // freopen to a file leaves stderr buffered, and abort() does not flush it
	Logging::handlers.push_back(std::make_unique<StderrLogger>());
	const int taken = ::socket(AF_INET, SOCK_STREAM, 0);   // a listener on a port the OS hands out, without SO_REUSEPORT
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	socklen_t len = sizeof(addr);
	if (::bind(taken, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(taken, 8) != 0 || ::getsockname(taken, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
		std::_Exit(2);
	}
	RunningNode node("node_taken_data", std::to_string(ntohs(addr.sin_port)));
	if (!eventually([&] { return node.exited(); }, 20s)) {
		std::_Exit(5);   // still up, serving nothing
	}
	const int code = node.join();
	Logging::finish();
	Logging::join();
	std::_Exit(code);
}

static void test_a_node_on_a_taken_port_ends_the_process() {
	const char* log_path = "node_taken.log";
	const auto result = run_child([&] { taken_port_child(log_path); }, 60s);
	CHECK(result.exited);
	CHECK_EQ(result.code, 69);   // EX_UNAVAILABLE: the port is unavailable
	CHECK_LT(result.took, 15s);
	const auto log = read_file(log_path);
	CHECK(log.find("Address already in use") != std::string::npos);
	CHECK(log.find("The node setup failed") != std::string::npos);
}


// The resolver's lookup of an index's settings, run as a task of the control loop, waits 400 ms for the reserved index,
// and the loop keeps serving meanwhile.
static void test_the_control_loop_is_free_during_a_settings_load() {
	Watchdog watchdog("slow settings load");
	Pulse pulse;
	const auto reserved = engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(".xapiand/indexes"), cluster::unrequested, true));
	auto entry = pin_index(*manager()->database_pool, reserved[0].path, WRITE);
	Shard shard = use_index(entry, WRITE_QUIET);
	apply_unrefreshed(shard, "slow_settings_marker");
	std::atomic<bool> resolved{false};
	std::atomic<int> sentinels{0};
	const auto before = manager()->control_lag().snapshot();
	{
		HoldTurn hold(entry.entry(), WRITE);
		CHECK(entry.entry().engine().dirty());
		manager()->spawn_control([](std::atomic<bool>& resolved) -> task::task<void> {
			co_await XapiandManager::resolve_index_settings("slow_settings", cluster::unrequested);
			resolved = true;
		}(resolved));
		CHECK(eventually([&] { return manager()->index_settings_resolver->loads() >= 1; }));
		for (int i = 0; i < 20; ++i) {
			manager()->spawn_control([](std::atomic<int>& sentinels) -> task::task<void> {
				++sentinels;
				co_return;
			}(sentinels));
			std::this_thread::sleep_for(20ms);
		}
		CHECK_EQ(sentinels.load(), 20);
		CHECK_FALSE(resolved.load());
	}
	const auto during = manager()->control_lag().snapshot();
	CHECK(eventually([&] { return resolved.load(); }));

	const auto lag = lag_between(before, during);
	CHECK_GT(lag.wakes, 150u);
	CHECK_EQ(lag.over_50ms, 0u);
	CHECK_LE(lag.p99_us, 16384u);
}


// A search over several indexes skips one that does not exist (a list or a pattern may name it): its pin's not_found
// comes at the use, inside the read, where the batch skips it, not at lock_shard's pin.
static void test_a_search_batch_skips_a_missing_index() {
	Watchdog watchdog("a search batch skips a missing index");
	auto endpoints = endpoints_of("batch_present");
	{
		auto entry = pin_index(*manager()->database_pool, endpoints[0].path, WRITE_QUIET);
		Shard shard = use_index(entry, WRITE_QUIET);
		engine::sync_wait(shard.add_document(make("K1")));
		engine::sync_wait(shard.commit());
	}
	const auto missing = endpoints_of("batch_missing");
	endpoints.add(missing[0]);
	DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
	const auto result = engine::sync_wait(handler.get_mset(engine::Query::term("f", "body")));   // its batches
	CHECK_EQ(result.hits.size(), 1u);
	CHECK_FALSE(std::filesystem::exists(missing[0].path));
}


// A batch pins its indexes together (cheap-reopen D3): every present index of several batches is found once, and a
// missing one among them is skipped, not a failure of the pins beside it.
static void test_a_search_batch_pins_its_indexes_together() {
	// 24 creates, writes and commits pay ~37 full device flushes each (886 F_FULLFSYNC, 21 s on macOS, job 23729b).
	Watchdog watchdog("a search batch pins its indexes together", 120s);
	constexpr int N = 24;
	Endpoints endpoints;
	for (int i = 0; i < N; ++i) {
		const auto one = endpoints_of("batch_together_" + std::to_string(i));
		auto entry = pin_index(*manager()->database_pool, one[0].path, WRITE_QUIET);
		Shard shard = use_index(entry, WRITE_QUIET);
		engine::sync_wait(shard.add_document(make("K" + std::to_string(i))));
		engine::sync_wait(shard.commit());
		endpoints.add(one[0]);
		if (i == N / 2) {
			endpoints.add(endpoints_of("batch_together_missing")[0]);
		}
	}
	const auto saved = opts.concurrent_search_indexes;
	opts.concurrent_search_indexes = 8;   // batches of 8 pins
	DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
	const auto result = engine::sync_wait(handler.get_mset(engine::Query::term("f", "body"), 0, 2 * N));
	opts.concurrent_search_indexes = saved;
	CHECK_EQ(result.hits.size(), static_cast<size_t>(N));
	CHECK_FALSE(std::filesystem::exists(endpoints_of("batch_together_missing")[0].path));
}


// A write that may not create its index, to an index that does not exist, is not_found (a 404), as a read of it
// is: its use has no pin, and that use names the missing index rather than a closed one.
static void test_a_write_to_a_missing_index_is_not_found() {
	Watchdog watchdog("a write to a missing index is not_found");
	const auto endpoints = endpoints_of("write_missing");
	DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN | DB_WRITABLE);
	engine::errc kind = engine::errc::internal;
	try {
		engine::sync_wait(handler.set_metadata(std::string("foo"), std::string("bar")));
	} catch (const engine::Error& error) {
		kind = error.kind;
	}
	CHECK(kind == engine::errc::not_found);
	CHECK_FALSE(std::filesystem::exists(endpoints[0].path));
}


// A search that names one index twice pins it once and searches it at both positions: a second pin of a key in one
// request would wait for itself while its index is replaced. The read waits for the held turn with every pin taken.
static void test_a_search_batch_pins_a_repeated_index_once() {
	Watchdog watchdog("a search batch pins a repeated index once");
	auto& pool = *manager()->database_pool;
	auto endpoints = endpoints_of("batch_repeated");
	const std::string key = endpoints[0].path;
	auto entry = pin_index(pool, key, WRITE_QUIET);
	Shard shard = use_index(entry, WRITE_QUIET);
	engine::sync_wait(shard.add_document(make("K1")));
	engine::sync_wait(shard.commit());
	const auto once = engine::sync_wait(DatabaseHandler(endpoints, cluster::unrequested, DB_OPEN).get_mset(engine::Query::term("f", "body"))).hits.size();
	Endpoint again = endpoints[0];
	again.node_name += "_again";
	endpoints.add(again);
	REQUIRE(endpoints.size() == 2u);
	const auto pins = [&] {
		for (const auto& slot : pool.catalog(key).snapshot()) {
			if (slot.key == key) {
				return slot.pins;
			}
		}
		return std::uint64_t{0};
	};
	const auto before = pins();
	apply_unrefreshed(shard, "K2");   // the search's read takes the turn
	std::size_t twice = 0;
	{
		HoldTurn hold(entry.entry(), WRITE_QUIET);
		CHECK(entry.entry().engine().dirty());
		std::thread search([&] {
			DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
			twice = engine::sync_wait(handler.get_mset(engine::Query::term("f", "body"))).hits.size();
		});
		CHECK(eventually([&] { return pins() > before; }, 3s));
		std::this_thread::sleep_for(200ms);   // a second pin would come before the read, which waits for the turn
		CHECK_EQ(pins(), before + 1);
		hold.release();
		search.join();
	}
	const auto after = engine::sync_wait(DatabaseHandler(endpoints_of("batch_repeated"), cluster::unrequested, DB_OPEN).get_mset(engine::Query::term("f", "body"))).hits.size();
	CHECK_EQ(once, 1u);
	CHECK_EQ(twice, 2 * after);
}


// A search's batch waits for its indexes with the request's token (its budget's): a cancelled search stops waiting.
// Here its read waits for a turn another task holds.
static void test_a_cancelled_search_stops_waiting_for_its_index() {
	Watchdog watchdog("a cancelled search stops waiting");
	auto& pool = *manager()->database_pool;
	const auto endpoints = endpoints_of("cancelled_search");
	auto entry = pin_index(pool, endpoints[0].path, WRITE_QUIET);
	Shard shard = use_index(entry, WRITE_QUIET);
	apply_unrefreshed(shard, "K1");   // the search's read takes the turn
	HoldTurn hold(entry.entry(), WRITE_QUIET);
	CHECK(entry.entry().engine().dirty());
	task::cancel_source cancel;
	task::budget budget(std::chrono::milliseconds(10), cancel.token());
	std::atomic<bool> ended{false}, cancelled{false};
	std::thread search([&] {
		DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
		handler.budget = &budget;
		try {
			engine::sync_wait(handler.get_mset(engine::Query::term("f", "body")));
		} catch (const task::cancelled&) {
			cancelled = true;
		}
		ended = true;
	});
	std::this_thread::sleep_for(100ms);
	CHECK_FALSE(ended.load());
	cancel.request();
	CHECK(eventually([&] { return ended.load(); }, 3s));
	hold.release();
	search.join();
	CHECK_TRUE(cancelled.load());
}


// A wide search: more indexes than one batch holds (--concurrent-search-indexes 1), so its batches take their
// indexes' count under the node's bound before they pin them (docs/design/wide-search-loop.md, D3).
class WideSearches {
public:
	WideSearches() : saved_(opts.concurrent_search_indexes) { opts.concurrent_search_indexes = 1; }
	~WideSearches() { opts.concurrent_search_indexes = saved_; }
	WideSearches(const WideSearches&) = delete;
	WideSearches& operator=(const WideSearches&) = delete;

private:
	decltype(opts.concurrent_search_indexes) saved_;
};


// A wide search's batch that names an index twice counts it once under the bound, as it pins it once. The read waits
// for the held turn with the count taken.
static void test_a_wide_batch_counts_a_repeated_index_once() {
	Watchdog watchdog("a wide batch counts a repeated index once");
	WideSearches wide;
	auto& pool = *manager()->database_pool;
	auto endpoints = endpoints_of("wide_repeated");
	auto entry = pin_index(pool, endpoints[0].path, WRITE_QUIET);
	Shard shard = use_index(entry, WRITE_QUIET);
	apply_unrefreshed(shard, "K1");   // the search's read takes the turn
	Endpoint again = endpoints[0];
	again.node_name += "_again";
	endpoints.add(again);
	REQUIRE(endpoints.size() == 2u);
	auto& pins = wide_search::pins();
	REQUIRE(pins.capacity() >= 2u);
	const auto before = pins.held();
	{
		HoldTurn hold(entry.entry(), WRITE_QUIET);
		CHECK(entry.entry().engine().dirty());
		std::thread search([&] {
			DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
			engine::sync_wait(handler.get_mset(engine::Query::term("f", "body")));
		});
		CHECK(eventually([&] { return pins.held() > before; }, 3s));
		CHECK_EQ(pins.held(), before + 1);
		hold.release();
		search.join();
	}
	CHECK_EQ(pins.held(), before);
}


// A cancelled wide search gives its batch's count back: its read waits for a held turn with the count taken, and the
// cancel ends it.
static void test_a_cancelled_wide_search_gives_its_count_back() {
	Watchdog watchdog("a cancelled wide search gives its count back");
	WideSearches wide;
	auto& pool = *manager()->database_pool;
	auto endpoints = endpoints_of("wide_cancelled_a");
	endpoints.add(endpoints_of("wide_cancelled_b")[0]);
	REQUIRE(endpoints.size() == 2u);
	std::vector<IndexPin> entries;
	entries.reserve(endpoints.size());
	for (const auto& endpoint : endpoints) {
		entries.push_back(pin_index(pool, endpoint.path, WRITE_QUIET));
		Shard shard = use_index(entries.back(), WRITE_QUIET);
		apply_unrefreshed(shard, "K1");   // a read takes the turn
	}
	auto& pins = wide_search::pins();
	const auto before = pins.held();
	task::cancel_source cancel;
	task::budget budget(std::chrono::milliseconds(10), cancel.token());
	std::atomic<bool> ended{false}, cancelled{false};
	{
		HoldTurn first(entries[0].entry(), WRITE_QUIET);
		HoldTurn second(entries[1].entry(), WRITE_QUIET);
		CHECK(entries[0].entry().engine().dirty());
		CHECK(entries[1].entry().engine().dirty());
		std::thread search([&] {
			DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
			handler.budget = &budget;
			try {
				engine::sync_wait(handler.get_mset(engine::Query::term("f", "body")));
			} catch (const task::cancelled&) {
				cancelled = true;
			}
			ended = true;
		});
		CHECK(eventually([&] { return pins.held() == before + 1; }, 3s));   // the first batch holds its count
		CHECK_FALSE(ended.load());
		cancel.request();
		CHECK(eventually([&] { return ended.load(); }, 3s));
		CHECK_EQ(pins.held(), before);
		first.release();
		second.release();
		search.join();
	}
	CHECK_TRUE(cancelled.load());
	CHECK_EQ(pins.held(), before);
}


// A request's lock_shard waits for its index with the request's token: a cancelled request stops waiting with
// task::cancelled. Here the index is being replaced, which waits for the pin still held.
static void test_a_cancelled_request_stops_waiting_for_its_index() {
	Watchdog watchdog("a cancelled request stops waiting");
	auto& pool = *manager()->database_pool;
	const auto endpoints = endpoints_of("cancelled_request");
	std::optional<IndexPin> holder(pin_index(pool, endpoints[0].path, WRITE_QUIET));
	pin_index(pool, endpoints[0].path, WRITE_QUIET).reopen();   // the replace waits for the holder
	task::cancel_source cancel;
	std::atomic<bool> ended{false}, cancelled{false};
	std::thread request([&] {
		lock_shard lk_shard(endpoints[0], WRITE_QUIET, cancel.token(), cluster::unrequested);
		try {
			engine::sync_wait(lk_shard.pin());
		} catch (const task::cancelled&) {
			cancelled = true;
		}
		ended = true;
	});
	std::this_thread::sleep_for(100ms);
	CHECK_FALSE(ended.load());
	cancel.request();
	request.join();
	CHECK_TRUE(cancelled.load());
	holder.reset();
	CHECK(static_cast<bool>(pin_index(pool, endpoints[0].path, WRITE_QUIET)));
}


// An autocommit whose turn does not come is armed again (x-pool D8): the write it could not commit is committed once
// the turn is let go, with no other write to schedule it.
static void test_a_busy_autocommit_comes_back_for_its_write() {
	Watchdog watchdog("busy autocommit");
	auto& pool = *manager()->database_pool;
	const auto endpoints = endpoints_of("busy_autocommit");
	auto entry = pin_index(pool, endpoints[0].path, WRITE);
	Shard shard = use_index(entry, WRITE);
	engine::sync_wait(shard.ready());
	pool.set_turn_timeout(0.1);
	engine::sync_wait(shard.add_document(make("K1")));   // schedules the autocommit (200 ms)
	{
		HoldTurn hold(entry.entry(), WRITE);
		std::this_thread::sleep_for(700ms);   // its commit times out with busy, at least twice
		CHECK(entry->is_modified());
	}
	CHECK(eventually([&] { return !entry->is_modified(); }, 3s));
	pool.set_turn_timeout(DB_TIMEOUT);
}

// ---- writes over HTTP: document ids and expected versions ----

// A response of the test's node: its status and its JSON body (undefined when it has none).
struct Reply {
	int status = 0;
	MsgPack body;
};

static Reply call(const std::string& method, const std::string& path, const std::string& body = "", const std::string& content_type = "application/json") {
	const auto response = http_call(node_port.port(), method, path, body, content_type);
	Reply reply;
	if (response.size() < 12 || response.rfind("HTTP/1.1 ", 0) != 0) {
		return reply;
	}
	reply.status = std::atoi(response.c_str() + 9);
	const auto end = response.find("\r\n\r\n");
	if (end == std::string::npos) {
		return reply;
	}
	auto payload = response.substr(end + 4);
	if (response.substr(0, end).find("chunked") != std::string::npos) {
		std::string joined;
		for (std::size_t pos = 0;;) {
			const auto eol = payload.find("\r\n", pos);
			const auto size = eol == std::string::npos ? 0 : std::stoul(payload.substr(pos, eol - pos), nullptr, 16);
			if (size == 0) {
				break;
			}
			joined.append(payload, eol + 2, size);
			pos = eol + 2 + size + 2;
		}
		payload = std::move(joined);
	}
	if (!payload.empty()) {
		try {
			rapidjson::Document rdoc;
			json_load(rdoc, payload);
			reply.body = MsgPack(rdoc);
		} catch (...) { }
	}
	return reply;
}

static bool success(const Reply& reply) {
	return reply.status >= 200 && reply.status < 300;
}

// A field of a reply's body; undefined when there is none.
static MsgPack field_of(const Reply& reply, std::string_view name) {
	if (!reply.body.is_map()) {
		return MsgPack();
	}
	const auto it = reply.body.find(name);
	return it == reply.body.end() ? MsgPack() : it.value();
}

// A field of a reply's body as text: a number as its digits, a string as it is; "" when there is none.
static std::string text_of(const Reply& reply, std::string_view name) {
	const auto value = field_of(reply, name);
	return value.is_string() ? value.str() : value.is_undefined() ? std::string() : value.to_string();
}

// The `_version` of a reply's body; -1 when it has none.
static long long version_of(const Reply& reply) {
	const auto value = field_of(reply, "_version");
	return value.is_number() ? value.as_i64() : -1;
}

// The `n` of each hit of a search, in order.
static std::vector<std::string> hits_of(const Reply& reply) {
	std::vector<std::string> ns;
	const auto hits = field_of(reply, "hits");
	if (hits.is_array()) {
		for (const auto& hit : hits) {
			const auto it = hit.find("n");
			ns.push_back(it == hit.end() ? std::string() : it.value().str());
		}
	}
	return ns;
}

// The shard counts the id and version cases run at: one shard, and more than one, where a key's shard is chosen
// before its turn.
constexpr int shard_counts[] = {1, 2};

// Creates the index `name` with `shards` shards and no replicas, and `schema` (a JSON object) when given.
static void create_index(const std::string& name, int shards, const std::string& schema = "") {
	const auto settings = R"({"_settings":{"number_of_shards":)" + std::to_string(shards) + R"(,"number_of_replicas":0})";
	CHECK(success(call("PUT", "/" + name + "/", settings + (schema.empty() ? "" : R"(,"_schema":)" + schema) + "}")));
	CHECK_EQ(static_cast<int>(endpoints_of(name).size()), shards);
}

// A stale shard count (docs/mechanisms/shard-groups.md, "Where the HTTP side routes"): the settings a node saved for an
// index the root records with another count are rewritten to the record's, never only warned about.
static void test_a_stale_shard_count_is_rewritten_from_the_record() {
	Watchdog watchdog("stale shard count");
	create_index("stale_count", 3);
	engine::sync_wait(XapiandManager::follow_record("stale_count", 2, 1, cluster::unrequested));
	const auto settings = engine::sync_wait(XapiandManager::resolve_index_settings("stale_count", cluster::unrequested));
	CHECK_EQ(settings.num_shards, 2u);
	CHECK_EQ(settings.num_replicas_plus_master, 1u);
	CHECK(settings.saved);
	CHECK_EQ(endpoints_of("stale_count").size(), 2u);
	const auto reloaded = engine::sync_wait(XapiandManager::resolve_index_settings("stale_count", cluster::unrequested, false, nullptr, true));
	CHECK_EQ(reloaded.num_shards, 2u);   // saved, not only cached
}

// The endpoints a read resolves are the ones its shards' paths parse to, on this node: every shard's for the index, only
// the named one's for a shard.
static void test_a_read_names_the_shards_its_paths_parse_to() {
	Watchdog watchdog("read shards");
	create_index("read_one", 1);
	create_index("read_two", 2);
	const auto read = [](const std::string& path) {
		return engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint(path), cluster::unrequested, false));
	};
	const auto parsed = [](std::initializer_list<const char*> paths) {
		Endpoints endpoints;
		for (const auto* path : paths) {
			endpoints.add(Endpoint(path));
		}
		return endpoints;
	};
	CHECK(read("read_one") == parsed({"read_one"}));
	CHECK(read("./read_two/") == parsed({"read_two/.__1", "read_two/.__2"}));
	CHECK(read("read_two/.__2") == parsed({"read_two/.__2"}));
	for (const auto& endpoint : read("read_two")) {
		CHECK_EQ(endpoint.node_name, Node::get_local_node()->lower_name());
		CHECK(endpoint.query.empty());
	}
}

// A read follows its index's settings when they change: an index deleted and created again with another shard count
// reads the new count's endpoints.
static void test_a_read_follows_a_shard_count_change() {
	Watchdog watchdog("shard count change");
	create_index("count_change", 2);
	const auto read = [] {
		return engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint("count_change"), cluster::unrequested, false));
	};
	CHECK_EQ(read().size(), 2u);
	CHECK_EQ(call("DELETE", "/count_change/").status, 204);
	const std::string three = R"({"_settings":{"number_of_shards":3,"number_of_replicas":0}})";
	CHECK(eventually([&] { return success(call("PUT", "/count_change/", three)); }, 20s));
	Endpoints expected;
	for (const auto* path : {"count_change/.__1", "count_change/.__2", "count_change/.__3"}) {
		expected.add(Endpoint(path));
	}
	CHECK(read() == expected);
}

// Growing from one (docs/design/shard-group-host/schema-record.md): the attributes a cluster of one's index moves into
// its record are the schema its metadata holds after a change, its default `.xapiand/indexes` link resolved inline.
static void test_metadata_attributes_hold_the_changed_schema() {
	Watchdog watchdog("metadata attributes");
	create_index("moved_schema", 1, R"({"_type":"object","a":{"_type":"keyword"}})");
	change_schema("moved_schema", MsgPack({{"b", {{"_type", "integer"}}}}));
	DatabaseHandler handler(Endpoints{Endpoint("moved_schema")}, cluster::unrequested, DB_OPEN);
	const auto attributes = engine::sync_wait(manager()->schemas->metadata_attributes(&handler));
	CHECK(names_field(attributes, "a"));
	CHECK(names_field(attributes, "b"));
	CHECK(MsgPack::unserialize(attributes).to_string().find(".xapiand/indexes") == std::string::npos);
	create_index("unchanged_schema", 1);
	DatabaseHandler initial(Endpoints{Endpoint("unchanged_schema")}, cluster::unrequested, DB_OPEN);
	const auto unchanged = engine::sync_wait(manager()->schemas->metadata_attributes(&initial));
	CHECK_FALSE(names_field(unchanged, "a"));   // its own schema, never another index's
	CHECK(MsgPack::unserialize(unchanged.empty() ? MsgPack().serialize() : unchanged).to_string().find(".xapiand/indexes") == std::string::npos);
}

// Holds the turn of every shard of an index from threads of their own until released.
class HoldEveryShard {
public:
	explicit HoldEveryShard(const std::string& name) {
		for (const auto& endpoint : endpoints_of(name)) {
			pins_.push_back(pin_index(*manager()->database_pool, endpoint.path, WRITE));
		}
		for (auto& pin : pins_) {
			holds_.push_back(std::make_unique<HoldTurn>(pin.entry(), WRITE));
		}
	}
	void release() { holds_.clear(); }

private:
	std::vector<IndexPin> pins_;
	std::vector<std::unique_ptr<HoldTurn>> holds_;
};

static std::size_t requests_inflight() {
	return manager()->http_service->reactor(0).gate().inflight.load();
}

// Ids round trip through PUT, GET, SEARCH and DELETE, each touching only its own document: `ids` in the index at
// `path`, whose first id sets the type of its ids, each written once with its `n` the id's text; `literal` is an id
// as a JSON value. With `numbered`, a POST then adds a document whose id the shard issues, which takes none of them.
static void ids_round_trip(const std::string& path, const std::vector<std::string>& ids, std::string (*literal)(const std::string&), bool numbered) {
	for (const auto& id : ids) {
		CHECK_EQ(call("PUT", path + id + "?commit", R"({"n":")" + id + R"("})").status, 204);
	}
	auto all = ids;
	if (numbered) {
		const auto posted = call("POST", path + "?commit&echo", R"({"n":"new"})");
		CHECK(success(posted));
		const auto id = text_of(posted, "_id");
		CHECK(field_of(posted, "_id").is_integer());
		CHECK(std::find(ids.begin(), ids.end(), id) == ids.end());
		CHECK_EQ(version_of(posted), 1);
		all.push_back(id);
	}
	const auto n_of = [&](std::size_t i) { return i < ids.size() ? ids[i] : std::string("new"); };
	for (std::size_t i = 0; i < all.size(); ++i) {
		const auto got = call("GET", path + all[i]);
		CHECK_EQ(got.status, 200);
		CHECK_EQ(text_of(got, "n"), n_of(i));
		if (text_of(got, "_id") != all[i]) {
			std::fprintf(stderr, "  %s%s: GET gives _id %s\n", path.c_str(), all[i].c_str(), text_of(got, "_id").c_str());
		}
		CHECK_EQ(text_of(got, "_id"), all[i]);
		CHECK_EQ(version_of(got), 1);   // written once: no other write landed on it
		const auto found = call("SEARCH", path + "?volatile", R"({"_query":{"_id":)" + literal(all[i]) + "}}");
		CHECK_EQ(found.status, 200);
		CHECK(hits_of(found) == std::vector<std::string>{n_of(i)});
	}
	CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":20})"), "total").as_u64(), all.size());
	for (std::size_t i = 0; i < all.size(); ++i) {
		CHECK_EQ(call("DELETE", path + all[i] + "?commit").status, 204);
		CHECK_EQ(call("GET", path + all[i]).status, 404);
		for (std::size_t j = i + 1; j < all.size(); ++j) {
			CHECK_EQ(text_of(call("GET", path + all[j]), "n"), n_of(j));
		}
	}
	CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":20})"), "total").as_u64(), 0u);
}

static std::string number(const std::string& id) { return id; }
static std::string quoted(const std::string& id) { return "\"" + id + "\""; }

// A document id 0 is the document 0, not a new id. Negative, the largest, and those beside them are stored as
// themselves too, and a keyword id "0" or "00" is its own. An id above the docids, such as 2^62, still leaves new
// ids to issue after it.
static void test_document_ids_are_themselves() {
	Watchdog watchdog("document ids are themselves", 240s);
	for (const int shards : shard_counts) {
		const auto at = "_s" + std::to_string(shards);
		create_index("ids_int" + at, shards);
		ids_round_trip("/ids_int" + at + "/", {"-1", "0", "1", "2", "4294967000", "4294967297", "4611686018427387904"}, number, true);   // -1 first: the ids are integers
		create_index("ids_pos" + at, shards, R"({"_type":"object","_id":{"_type":"positive"}})");
		ids_round_trip("/ids_pos" + at + "/", {"0", "1", "18446744073709551615"}, number, true);
		create_index("ids_kw" + at, shards);
		ids_round_trip("/ids_kw" + at + "/", {"a", "0", "00", "-1"}, quoted, false);   // a first: the ids are keywords

		// A new id is issued above every numeric id the shards hold, the next after it, in the shard its bucket names.
		const auto seq = "/ids_seq" + at + "/";
		create_index("ids_seq" + at, shards);
		CHECK_EQ(call("PUT", seq + "2?commit", R"({"n":"2"})").status, 204);
		const auto posted = call("POST", seq + "?commit&echo", R"({"n":"new"})");
		CHECK(success(posted));
		CHECK_EQ(text_of(posted, "_id"), "3");
		CHECK_EQ(text_of(call("GET", seq + "2"), "n"), "2");
		CHECK_EQ(version_of(call("GET", seq + "2")), 1);

		// A body's id 0 is an id too (a RESTORE line), not a new one; an id false is none, so each such document gets
		// its own new id, the one an index without an id type gives (a UUID), not false.
		const auto restore = "/ids_restore" + at + "/";
		create_index("ids_restore" + at, shards);
		CHECK(success(call("RESTORE", restore + "?commit", "{\"_id\":1,\"n\":\"1\"}\n{\"_id\":0,\"n\":\"0\"}\n", "application/x-ndjson")));
		for (const std::string id : {"0", "1"}) {
			const auto got = call("GET", restore + id);
			CHECK_EQ(text_of(got, "n"), id);
			CHECK_EQ(version_of(got), 1);
		}
		const auto unnamed = "/ids_false" + at + "/";
		create_index("ids_false" + at, shards);
		CHECK(success(call("RESTORE", unnamed + "?commit", "{\"_id\":false,\"n\":\"f\"}\n{\"_id\":false,\"n\":\"g\"}\n", "application/x-ndjson")));
		const auto found = call("SEARCH", unnamed + "?volatile", R"({"_limit":5})");
		CHECK_EQ(field_of(found, "total").as_u64(), 2u);   // two new ids: false names no document for the second to replace
		std::map<std::string, std::string> generated;   // id -> n
		const auto hits = field_of(found, "hits");
		if (hits.is_array()) {
			for (const auto& hit : hits) {
				const auto id = hit.find("_id");
				const auto n = hit.find("n");
				if (id != hit.end() && id.value().is_string() && n != hit.end() && n.value().is_string()) {
					generated[id.value().str()] = n.value().str();
				}
			}
		}
		CHECK_EQ(generated.size(), 2u);
		for (const auto& [id, n] : generated) {
			CHECK_TRUE(id.size() > 5);   // a UUID, not false's text ("false", "f", "0") or empty
			CHECK_TRUE(n == "f" || n == "g");
			CHECK_EQ(text_of(call("GET", unnamed + id), "n"), n);
		}
		CHECK_FALSE(success(call("GET", unnamed + "false")));
	}
}

// The body of a write of `v` by each method: a JSON patch for PATCH, the document for the others.
static std::string write_body(const std::string& method, int v) {
	if (method == "PATCH") {
		return R"([{"op":"replace","path":"/v","value":)" + std::to_string(v) + "}]";
	}
	return method == "DELETE" ? std::string() : R"({"v":)" + std::to_string(v) + "}";
}

// `?version=N` is a precondition of every write: applied only while the document's version is N (0: no document),
// else a 409 that says the current version in `_version` and changes nothing. A missing document has version 0 for
// every method (Elasticsearch's if_seq_no); with the precondition held the method does what it does without one.
static void a_version_is_a_precondition_of_every_write_at(int shards) {
	const auto index = "versions_s" + std::to_string(shards);
	create_index(index, shards);
	for (const std::string method : {"PUT", "PATCH", "UPDATE", "UPSERT", "DELETE"}) {
		const auto path = "/" + index + "/" + method;
		CHECK_EQ(call("PUT", path + "?commit", R"({"v":1})").status, 204);
		CHECK_EQ(call("PUT", path + "?commit", R"({"v":2})").status, 204);
		for (const auto stale : {1, 0, 3}) {
			const auto refused = call(method, path + "?commit&version=" + std::to_string(stale), write_body(method, 9));
			CHECK_EQ(refused.status, 409);
			CHECK_EQ(version_of(refused), 2);
			const auto kept = call("GET", path);
			CHECK_EQ(text_of(kept, "v"), "2");
			CHECK_EQ(version_of(kept), 2);
		}
		CHECK(success(call(method, path + "?commit&version=2", write_body(method, 3))));
		const auto applied = call("GET", path);
		if (method == "DELETE") {
			CHECK_EQ(applied.status, 404);
		} else {
			CHECK_EQ(text_of(applied, "v"), "3");
			CHECK_EQ(version_of(applied), 3);
		}

		const auto missing = "/" + index + "/missing_" + method;
		const auto refused = call(method, missing + "?commit&version=1", write_body(method, 4));
		CHECK_EQ(refused.status, 409);
		CHECK_EQ(version_of(refused), 0);
		CHECK_EQ(call("GET", missing).status, 404);
		const auto absent = call(method, missing + "?commit&version=0", write_body(method, 5));
		if (method == "PUT" || method == "UPSERT") {
			CHECK(success(absent));
			const auto created = call("GET", missing);
			CHECK_EQ(text_of(created, "v"), "5");
			CHECK_EQ(version_of(created), 1);
		} else {
			CHECK_EQ(absent.status, 404);
			CHECK_EQ(call("GET", missing).status, 404);
		}
	}
}

static void test_a_version_is_a_precondition_of_every_write() {
	Watchdog watchdog("a version is a precondition of every write", 240s);
	for (const int shards : shard_counts) {
		a_version_is_a_precondition_of_every_write_at(shards);
	}
}

// Writers that expect one version: exactly one is applied and the others are 409 with the version that one left.
// The turn of every shard of the index is held until every writer waits on one (placement's look takes each shard's,
// the write its own), so all are in flight before any applies (the interleaving the check in the turn is for).
static void writers_expecting_one_version_apply_once_at(int shards) {
	constexpr int writers = 6;
	const auto index = "race_s" + std::to_string(shards);
	create_index(index, shards);
	for (const std::string method : {"PUT", "PATCH", "UPDATE", "UPSERT", "DELETE"}) {
		const auto path = "/" + index + "/" + method;
		CHECK_EQ(call("PUT", path + "?commit", R"({"v":-1})").status, 204);
		std::vector<Reply> replies(writers);
		std::vector<std::thread> threads;
		{
			HoldEveryShard hold(index);
			for (int i = 0; i < writers; ++i) {
				threads.emplace_back([&, i] { replies[i] = call(method, path + "?commit&version=1", write_body(method == "UPSERT" ? "UPDATE" : method, i)); });
			}
			CHECK(eventually([] { return requests_inflight() == writers; }));
			std::this_thread::sleep_for(200ms);   // each waits on a turn: its placement look's or its write's
			hold.release();
		}
		for (auto& thread : threads) {
			thread.join();
		}
		int won = -1, wins = 0, conflicts = 0;
		for (int i = 0; i < writers; ++i) {
			if (success(replies[i])) {
				won = i;
				++wins;
			} else if (replies[i].status == 409) {
				++conflicts;
				CHECK_EQ(version_of(replies[i]), method == "DELETE" ? 0 : 2);
			}
		}
		CHECK_EQ(wins, 1);
		CHECK_EQ(conflicts, writers - 1);
		const auto got = call("GET", path);
		if (method == "DELETE") {
			CHECK_EQ(got.status, 404);
		} else {
			CHECK_EQ(text_of(got, "v"), std::to_string(won));
			CHECK_EQ(version_of(got), 2);
		}
	}
}

static void test_writers_expecting_one_version_apply_once() {
	Watchdog watchdog("writers expecting one version apply once", 240s);
	for (const int shards : shard_counts) {
		writers_expecting_one_version_apply_once_at(shards);
	}
}

// A versioned DELETE checks the document its key names, in the turn: between its lookup and its turn the document is
// deleted and its docid taken by a new id, and the DELETE is refused (the keyed document is gone) and leaves that one.
static void test_a_versioned_delete_checks_the_document_its_key_names() {
	Watchdog watchdog("a versioned delete checks the document its key names", 120s);
	for (const int shards : shard_counts) {
		const auto index = "reuse_s" + std::to_string(shards);
		const auto path = "/" + index + "/";
		create_index(index, shards);
		CHECK_EQ(call("PUT", path + "-1?commit", R"({"v":"minus"})").status, 204);
		const auto docid = field_of(call("INFO", path + "-1"), "docid");
		CHECK(docid.is_number());
		if (!docid.is_number()) {
			continue;
		}
		const auto other = std::to_string(docid.as_i64());   // a new id that names the docid -1 frees
		CHECK_EQ(call("GET", path + other).status, 404);
		Reply deleted, put, versioned;
		std::thread t1, t2, t3;
		{
			HoldEveryShard hold(index);
			t1 = std::thread([&] { deleted = call("DELETE", path + "-1?commit"); });
			CHECK(eventually([] { return requests_inflight() == 1; }));
			std::this_thread::sleep_for(200ms);
			t2 = std::thread([&] { put = call("PUT", path + other + "?commit", R"({"v":"other"})"); });
			CHECK(eventually([] { return requests_inflight() == 2; }));
			std::this_thread::sleep_for(200ms);
			t3 = std::thread([&] { versioned = call("DELETE", path + "-1?commit&version=1"); });
			CHECK(eventually([] { return requests_inflight() == 3; }));
			std::this_thread::sleep_for(200ms);   // the versioned DELETE waits on a turn: its placement look's or its erase's
			hold.release();
		}
		t1.join();
		t2.join();
		t3.join();
		CHECK_EQ(deleted.status, 204);
		CHECK_EQ(put.status, 204);
		CHECK_EQ(versioned.status, 409);
		CHECK_EQ(version_of(versioned), 0);
		const auto kept = call("GET", path + other);
		CHECK_EQ(kept.status, 200);
		CHECK_EQ(text_of(kept, "v"), "other");
		CHECK_EQ(version_of(kept), 1);
	}
}

// ---- placement: where a write puts a document, read without flushing the shards ----

// The segments a shard's index holds now (its seg-<id>.sx files) and the highest id among them, which counts the
// segments it wrote: a merge's output takes a new id too.
struct SegmentFiles {
	int count = 0;
	std::uint64_t highest = 0;
};

static SegmentFiles segment_files(const Endpoint& endpoint) {
	auto dir = std::filesystem::path(endpoint.path) / "strata";
	if (dir.is_relative()) {
		dir = std::filesystem::path(Endpoint::cwd) / dir;
	}
	CHECK(std::filesystem::is_directory(dir));
	SegmentFiles files;
	std::error_code ec;
	for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
		const auto name = entry.path().filename().string();
		if (name.rfind("seg-", 0) != 0 || !name.ends_with(".sx")) {
			continue;
		}
		++files.count;
		files.highest = std::max<std::uint64_t>(files.highest, std::stoull(name.substr(4)));
	}
	return files;
}

// A RESTORE of 1,000 documents into 5 shards writes a few segments per shard: placing each document reads the
// shards as their writes left them, so it flushes none of them (one segment per document when it did). With ids,
// and without (each document gets a new id, placed by its hash).
static void test_a_restore_into_shards_writes_a_few_segments() {
	Watchdog watchdog("a restore into shards writes a few segments", 240s);
	for (const bool ids : {true, false}) {
		const std::string index = ids ? "restore_ids_s5" : "restore_new_s5";
		create_index(index, 5);
		std::string body;
		for (int i = 1; i <= 1000; ++i) {
			body += (ids ? R"({"_id":)" + std::to_string(i) + "," : std::string("{")) + R"("n":")" + std::to_string(i) + "\"}\n";
		}
		CHECK(success(call("RESTORE", "/" + index + "/?commit", body, "application/x-ndjson")));
		for (const auto& endpoint : endpoints_of(index)) {
			const auto files = segment_files(endpoint);
			std::fprintf(stderr, "  %s %s: %d segments, highest id %llu\n", index.c_str(), endpoint.path.c_str(), files.count, static_cast<unsigned long long>(files.highest));
			CHECK_GE(files.count, 1);
			CHECK_LE(files.highest, 3u);
		}
		CHECK_EQ(field_of(call("SEARCH", "/" + index + "/?volatile", R"({"_limit":1})"), "total").as_u64(), 1000u);
	}
}

// A document on another shard than its id's hash names (where an earlier rule placed it) is written again on the
// shard that holds it, while its write there is still buffered and after a commit, by a PUT and by a RESTORE line:
// placement's look in every shard sees what each shard's writes left, flushed or not.
static void test_an_existing_id_written_again_lands_on_its_shard() {
	Watchdog watchdog("an existing id written again lands on its shard", 120s);
	constexpr std::size_t shards = 5;
	const std::string index = "placed_s5";
	const auto path = "/" + index + "/";
	create_index(index, shards);
	CHECK_EQ(call("PUT", path + "seed?commit", R"({"n":"seed"})").status, 204);   // the ids are keywords
	const auto endpoints = endpoints_of(index);
	DatabaseHandler db(endpoints, cluster::unrequested, WRITE);
	const auto holds = [&](std::size_t shard, const std::string& term) {
		try {
			return engine::sync_wait(DatabaseHandler(Endpoints(endpoints[shard]), cluster::unrequested, DB_OPEN).get_docid_term(term)) != 0;
		} catch (const engine::Error& error) {
			CHECK(engine::is_missing(error.kind));
			return false;
		}
	};
	for (int i = 0; i < 8; ++i) {
		const bool flushed = i % 2 == 1;
		const bool restored = i / 2 % 2 == 1;
		const auto id = "k" + std::to_string(i);
		auto obj = MsgPack{{"_id", id}, {"n", "first"}};
		auto prepared = engine::sync_wait(db.prepare_document(obj, 0));
		const auto term = std::get<0>(prepared);
		const std::size_t hashed = id_shard(term, shards);
		const std::size_t held = (hashed + 1 + static_cast<std::size_t>(i) % (shards - 1)) % shards;   // any shard but the hash's
		{
			auto pin = pin_index(*manager()->database_pool, endpoints[held].path, WRITE_QUIET);
			auto shard = use_index(pin, WRITE_QUIET);
			engine::sync_wait(shard.replace_document_term(term, std::move(std::get<1>(prepared)), flushed));
			CHECK_EQ(pin.entry().engine().dirty(), !flushed);   // buffered until a commit or a read refreshes it
		}
		if (restored) {
			CHECK(success(call("RESTORE", path, R"({"_id":")" + id + R"(","n":"again"})" "\n", "application/x-ndjson")));
		} else {
			CHECK_EQ(call("PUT", path + id, R"({"n":"again"})").status, 204);
		}
		for (std::size_t s = 0; s < shards; ++s) {
			CHECK_EQ(holds(s, term), s == held);
		}
		const auto got = call("GET", path + id);
		CHECK_EQ(text_of(got, "n"), "again");
		CHECK_EQ(version_of(got), 2);
	}
	CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":1})"), "total").as_u64(), 9u);
}

// An id seated off its hash shard (where an earlier placement rule put it) in a new index of 5 shards, and direct
// writes of it on one shard, for the races of a write whose lookup found it there.
struct OffHashId {
	static constexpr std::size_t shards = 5;
	std::string path;
	Endpoints endpoints;
	std::string id;
	std::string term;
	std::size_t hashed = 0;
	std::size_t off = 0;

	OffHashId(const std::string& index, std::string id_) : path("/" + index + "/"), id(std::move(id_)) {
		create_index(index, shards);
		CHECK_EQ(call("PUT", path + "seed?commit", R"({"n":"seed"})").status, 204);   // the ids are keywords
		endpoints = endpoints_of(index);
		term = std::get<0>(prepare("first"));
		hashed = id_shard(term, shards);
		off = hashed == 1 ? 2 : 1;   // not the hash's, and not shard 0, which a request's schema reads
		seat(off, "first");
		CHECK(holds(off));
		CHECK_FALSE(holds(hashed));
	}

	// The id's document with `n`, prepared for a write.
	std::tuple<std::string, engine::Document, MsgPack> prepare(const std::string& n) const {
		auto obj = MsgPack{{"_id", id}, {"n", n}};
		return engine::sync_wait(DatabaseHandler(endpoints, cluster::unrequested, WRITE).prepare_document(obj, 0));
	}

	// Writes the id's document with `n` on `shard` by its key, committed: its shard docid.
	engine::docid seat(std::size_t shard, const std::string& n) const {
		auto pin = pin_index(*manager()->database_pool, endpoints[shard].path, WRITE_QUIET);
		auto use = use_index(pin, WRITE_QUIET);
		return engine::sync_wait(use.replace_document_term(term, std::move(std::get<1>(prepare(n))), true)).did;
	}

	// Erases the id on `shard` by its key, in one turn of that shard.
	void erase(std::size_t shard) const {
		auto pin = pin_index(*manager()->database_pool, endpoints[shard].path, WRITE_QUIET);
		auto use = use_index(pin, WRITE_QUIET);
		engine::sync_wait(use.delete_document_term(term, false));
	}

	bool holds(std::size_t shard) const {
		try {
			return engine::sync_wait(DatabaseHandler(Endpoints(endpoints[shard]), cluster::unrequested, DB_OPEN).get_docid_term(term)) != 0;
		} catch (const engine::Error& error) {
			CHECK(engine::is_missing(error.kind));
			return false;
		}
	}
};

// A replace with must_exist writes the keyed document only while it is at the docid: a docid that holds another
// document, or none since the key was erased, answers doc_not_found and creates nothing; with an expected version
// the write is checked as one to no document first (version_conflict); at its docid it is replaced.
static void test_a_replace_that_must_exist_writes_only_where_the_key_is() {
	Watchdog watchdog("a replace that must exist writes only where the key is");
	const OffHashId x("must_exist_s5", "x");
	auto pin = pin_index(*manager()->database_pool, x.endpoints[x.off].path, WRITE_QUIET);
	auto use = use_index(pin, WRITE_QUIET);
	// The write's failure, or none.
	const auto replace = [&](engine::docid did, bool must_exist, std::optional<engine::rev> expected = std::nullopt) -> std::optional<engine::errc> {
		auto doc = std::get<1>(x.prepare("again"));
		if (expected) {
			doc.add_value(DB_SLOT_VERSION, Serialize::version(*expected));
		}
		try {
			engine::sync_wait(use.replace_document(did, std::move(doc), false, true, must_exist));
		} catch (const engine::Error& error) {
			return error.kind;
		}
		return std::nullopt;
	};
	const auto did = engine::sync_wait(use.written_key(x.term));
	CHECK(did != 0);
	CHECK(replace(did + 1, true) == engine::errc::doc_not_found);
	CHECK(replace(did + 1, false) == engine::errc::version_conflict);   // without it: the key belongs to another document, a stale id
	CHECK(replace(did, true) == std::nullopt);
	CHECK_EQ(engine::sync_wait(use.written_key(x.term)), did);
	x.erase(x.off);
	CHECK(replace(did, true, 2) == engine::errc::version_conflict);
	CHECK(replace(did, true) == engine::errc::doc_not_found);
	CHECK_EQ(engine::sync_wait(use.written_key(x.term)), engine::docid(0));
	CHECK(replace(did, false) == std::nullopt);   // without it: created at the docid
}

// An off-hash id written by a PUT whose lookup found it while a DELETE and a PUT of another request come between its
// lookup and its write must not end on two shards. The shard's turn is a FIFO queue, so held turns order the three:
// DELETE's lookup, a hold, the PUT's lookup, and a second hold queued while the first is held; releasing the first
// runs the PUT's lookup (it finds the id) and then the DELETE's erase, and the second hold stops the PUT's write
// behind them. The new PUT (its lookup missed, so it is placed on the hash shard) is the write the test makes there,
// and the stale write is let go last.
static void test_a_stale_write_does_not_put_an_id_on_two_shards() {
	Watchdog watchdog("a stale write does not put an id on two shards", 120s);
	const OffHashId x("twice_s5", "twice");
	auto entry = pin_index(*manager()->database_pool, x.endpoints[x.off].path, WRITE);
	Reply deleted, put;
	std::atomic<bool> delete_replied{false};
	auto first = std::make_unique<HoldTurn>(entry.entry(), WRITE);
	std::thread t_delete([&] {
		deleted = call("DELETE", x.path + x.id + "?commit");
		delete_replied = true;
	});
	CHECK(eventually([] { return requests_inflight() == 1; }));
	std::this_thread::sleep_for(200ms);   // the DELETE's lookup waits on the turn
	auto second = std::make_unique<HoldTurn>(entry.entry(), WRITE, false);
	std::this_thread::sleep_for(100ms);
	std::thread t_put([&] { put = call("PUT", x.path + x.id, R"({"n":"stale"})"); });
	CHECK(eventually([] { return requests_inflight() == 2; }));
	std::this_thread::sleep_for(200ms);   // the PUT's lookup waits behind the second hold
	first->release();   // the DELETE's lookup runs and queues its erase; the second hold has the turn
	CHECK(eventually([&] { return second->held(); }));
	auto third = std::make_unique<HoldTurn>(entry.entry(), WRITE, false);
	std::this_thread::sleep_for(100ms);   // queued behind the PUT's lookup and the DELETE's erase
	second->release();   // the PUT's lookup finds the id; the DELETE's erase runs; the third hold has the turn
	CHECK(eventually([&] { return third->held(); }));
	// The DELETE's ?commit waits for a turn of its own behind the third hold, so it replies only once that is
	// released: joined before, the client's 10 s read timeout ended it with no reply (status 0).
	std::this_thread::sleep_for(200ms);
	CHECK_FALSE(delete_replied.load());
	x.seat(x.hashed, "new");   // the new PUT's write: its lookup missed, so it goes to the hash shard
	third->release();   // the stale write and the DELETE's commit run
	t_delete.join();
	t_put.join();
	CHECK_EQ(deleted.status, 204);
	CHECK_EQ(put.status, 204);
	CHECK(x.holds(x.hashed));
	CHECK_FALSE(x.holds(x.off));
	CHECK_EQ(text_of(call("GET", x.path + x.id), "n"), "stale");
	CHECK_EQ(field_of(call("SEARCH", x.path + "?volatile", R"({"_limit":5})"), "total").as_u64(), 2u);
}

// A replace by term on an index of shards finds an off-hash id and writes it by docid in a later turn: erased between
// the two, the write places the document afresh on its hash shard instead of putting it back where it was found.
// Both run on a host that says when it is idle: the lookup parks on a held turn, the erase queues behind it, and
// releasing the turn runs the lookup (it finds the id), then the erase, and the write queues behind that.
static void test_a_replace_by_term_of_an_id_erased_since_its_lookup_places_it_afresh() {
	Watchdog watchdog("a replace by term of an id erased since its lookup places it afresh", 120s);
	const OffHashId x("afresh_s5", "afresh");
	auto entry = pin_index(*manager()->database_pool, x.endpoints[x.off].path, WRITE);
	auto erasing = pin_index(*manager()->database_pool, x.endpoints[x.off].path, WRITE_QUIET);
	auto use = use_index(erasing, WRITE_QUIET);
	auto hold = std::make_unique<HoldTurn>(entry.entry(), WRITE);
	ParkHost host;
	DatabaseHandler db(x.endpoints, cluster::unrequested, WRITE_QUIET);
	auto prepared = x.prepare("stale");
	auto replace = host.start(db.replace_document_term(x.term, std::move(std::get<1>(prepared)), true));
	CHECK(eventually([&] { return host.idle(); }));
	CHECK_FALSE(replace.done());   // the lookup waits on the turn
	auto erase = host.start(use.delete_document_term(x.term, false));
	CHECK(eventually([&] { return host.idle(); }));
	CHECK_FALSE(erase.done());   // the erase waits behind the lookup
	hold->release();
	erase.get();
	const auto info = replace.get();
	CHECK_EQ((info.did - 1) % OffHashId::shards, x.hashed);
	CHECK(x.holds(x.hashed));
	CHECK_FALSE(x.holds(x.off));
	CHECK_EQ(text_of(call("GET", x.path + x.id), "n"), "stale");
}

// A PATCH reads an off-hash id and writes it by docid expecting the version it read: erased since, and another
// document of the id written on its hash shard at that same version, the write is a version conflict, so the PATCH
// reads again and patches the new document, never the old content over it. The off shard is refreshed, so the
// PATCH's read takes no turn; on a host that says when it is idle, the erase parks on the held turn and the PATCH,
// which reads and then parks on its write's turn, queues behind it.
static void test_a_patch_of_an_id_erased_since_its_read_patches_the_new_document() {
	Watchdog watchdog("a patch of an id erased since its read patches the new document", 120s);
	const OffHashId x("repatch_s5", "repatch");
	auto entry = pin_index(*manager()->database_pool, x.endpoints[x.off].path, WRITE);
	CHECK_FALSE(entry.entry().engine().dirty());
	auto erasing = pin_index(*manager()->database_pool, x.endpoints[x.off].path, WRITE_QUIET);
	auto use = use_index(erasing, WRITE_QUIET);
	auto hold = std::make_unique<HoldTurn>(entry.entry(), WRITE);
	ParkHost host;
	auto erase = host.start(use.delete_document_term(x.term, false));
	CHECK(eventually([&] { return host.idle(); }));
	CHECK_FALSE(erase.done());   // the erase waits on the turn
	DatabaseHandler db(x.endpoints, cluster::unrequested, WRITE);
	const MsgPack id(x.id);   // a string, not the one-element array that braces make
	rapidjson::Document rdoc;
	json_load(rdoc, R"([{"op":"add","path":"/p","value":"patched"}])");
	const MsgPack patches(rdoc);
	auto patch = host.start(db.patch(id, UNKNOWN_REVISION, false, patches, true));
	CHECK(eventually([&] { return host.idle(); }));
	CHECK_FALSE(patch.done());   // the PATCH read the old document; its write waits behind the erase
	x.seat(x.hashed, "new");   // version 1, as the old one
	hold->release();
	erase.get();
	patch.get();
	CHECK(x.holds(x.hashed));
	CHECK_FALSE(x.holds(x.off));
	const auto got = call("GET", x.path + x.id);
	CHECK_EQ(text_of(got, "n"), "new");
	CHECK_EQ(text_of(got, "p"), "patched");
	CHECK_EQ(version_of(got), 2);
}

// New numeric ids in a burst, none committed, spread over the 5 shards: each goes to its bucket's shard above every
// counter, which counts the ids each shard holds buffered, not only those it flushed.
static void test_new_numeric_ids_spread_over_the_shards_while_buffered() {
	Watchdog watchdog("new numeric ids spread over the shards while buffered", 120s);
	constexpr int shards = 5;
	const std::string index = "spread_s5";
	const auto path = "/" + index + "/";
	create_index(index, shards, R"({"_type":"object","_id":{"_type":"positive"}})");
	std::vector<std::string> ids;
	for (int i = 0; i < 4 * shards; ++i) {
		const auto posted = call("POST", path + "?echo", R"({"n":"p"})");
		CHECK(success(posted));
		ids.push_back(text_of(posted, "_id"));
	}
	std::vector<int> per(shards, 0);
	for (const auto& id : ids) {
		const auto docid = field_of(call("INFO", path + id), "docid");
		CHECK(docid.is_number());
		if (docid.is_number()) {
			++per[static_cast<std::size_t>((docid.as_i64() - 1) % shards)];
		}
	}
	std::fprintf(stderr, "  %s per shard: %d %d %d %d %d\n", index.c_str(), per[0], per[1], per[2], per[3], per[4]);
	const auto [fewest, most] = std::minmax_element(per.begin(), per.end());
	CHECK_LE(*most - *fewest, 1);
	CHECK_EQ(std::accumulate(per.begin(), per.end(), 0), 4 * shards);
}

// ---- one id (docs/design/one-id.md): ids route by bucket, the shards issue numeric ids, docids stay dense ----

// The shard whose index holds the document with this key, by a lookup in each; shards.size() when none does.
static std::size_t holder_of(const Endpoints& endpoints, const std::string& term) {
	std::size_t holder = endpoints.size();
	for (std::size_t s = 0; s < endpoints.size(); ++s) {
		try {
			if (engine::sync_wait(DatabaseHandler(Endpoints(endpoints[s]), cluster::unrequested, DB_OPEN).get_docid_term(term)) != 0) {
				CHECK_EQ(holder, endpoints.size());   // on one shard only
				holder = s;
			}
		} catch (const engine::Error& error) {
			CHECK(engine::is_missing(error.kind));
		}
	}
	return holder;
}

// Replaces every shard's open index by a fresh open of what its last commit left, as a restart does.
static void reopen_index(const std::string& index) {
	auto& pool = *manager()->database_pool;
	const auto replaces = [&] {
		std::uint64_t n = 0;
		for (std::size_t i = 0; i < pool.partitions(); ++i) {
			n += pool.partition(i).stats().replaces;
		}
		return n;
	};
	const auto before = replaces();
	const auto endpoints = endpoints_of(index);
	for (const auto& endpoint : endpoints) {
		pin_index(pool, endpoint.path, WRITE).reopen();
	}
	CHECK(eventually([&] { return replaces() >= before + endpoints.size(); }));
}

// POSTs a document with `n` and answers its new id (0 when the write failed).
static std::uint64_t post(const std::string& path, const std::string& n) {
	const auto posted = call("POST", path + "?commit&echo", R"({"n":")" + n + R"("})");
	CHECK(success(posted));
	const auto id = field_of(posted, "_id");
	return id.is_number() ? id.u64() : 0;
}

// Every segment file of a shard's index: its docids kind (strata docids.hh: 0 contiguous, 1 monotone, 2 permuted),
// documents and docid bounds, read from its footer and table of contents (strata format.hh).
struct SegmentDocids {
	int kind = -1;
	std::uint64_t count = 0;
	std::uint64_t min = 0;
	std::uint64_t max = 0;
};

static std::vector<SegmentDocids> segment_docids(const Endpoint& endpoint) {
	auto dir = std::filesystem::path(endpoint.path) / "strata";
	if (dir.is_relative()) {
		dir = std::filesystem::path(Endpoint::cwd) / dir;
	}
	const auto u16 = [](const std::string& b, std::size_t at) { std::uint16_t v; std::memcpy(&v, b.data() + at, 2); return v; };
	const auto u32 = [](const std::string& b, std::size_t at) { std::uint32_t v; std::memcpy(&v, b.data() + at, 4); return v; };
	const auto u64 = [](const std::string& b, std::size_t at) { std::uint64_t v; std::memcpy(&v, b.data() + at, 8); return v; };
	std::vector<SegmentDocids> segments;
	std::error_code ec;
	for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
		const auto name = entry.path().filename().string();
		if (name.rfind("seg-", 0) != 0 || !name.ends_with(".sx")) {
			continue;
		}
		std::FILE* f = std::fopen(entry.path().c_str(), "rb");
		if (f == nullptr) {
			continue;   // merged away and removed since the listing
		}
		std::string b;
		char chunk[65536];
		for (std::size_t got; (got = std::fread(chunk, 1, sizeof chunk, f)) > 0;) {
			b.append(chunk, got);
		}
		std::fclose(f);
		constexpr std::size_t footer = 56;
		if (b.size() < 36 + footer) {
			continue;
		}
		const auto at = b.size() - footer;   // toc offset u64, toc length u64, crc u32, count u32, min u64, max u64
		SegmentDocids seg;
		seg.count = u32(b, at + 20);
		seg.min = u64(b, at + 24);
		seg.max = u64(b, at + 32);
		const auto toc = static_cast<std::size_t>(u64(b, at));
		const auto sections = u32(b, toc);
		for (std::size_t i = 0, p = toc + 4; i < sections; ++i) {
			const auto kind = u16(b, p);
			const auto shift = u16(b, p + 2);
			const auto offset = u64(b, p + 4);
			const auto length = u64(b, p + 12);
			p += 24 + 4 * ((length + (std::uint64_t{1} << shift) - 1) >> shift);
			if (kind == 7) {   // the docids section
				seg.kind = static_cast<unsigned char>(b[offset]);
			}
		}
		segments.push_back(seg);
	}
	CHECK_FALSE(ec);
	return segments;
}

// Merges all the segments of a shard's index into one, in docid order, and commits it. The shard's own commit takes
// its pending writes into a segment the merge takes, and keeps the engine's revision: a commit of the index itself
// would leave it behind, and the next commit of the shard would find two revisions where it made one.
static void merge_all(const Endpoint& endpoint) {
	auto pin = pin_index(*manager()->database_pool, endpoint.path, WRITE_QUIET);
	engine::sync_wait(use_index(pin, WRITE_QUIET).commit());
	auto turn = engine::sync_wait(pin->take_turn(WRITE_QUIET, cluster::unrequested, {}));
	auto& index = A::index(pin.entry());
	std::vector<std::uint64_t> ids;
	for (const auto& segment : index.segments()) {
		ids.push_back(segment.id);
	}
	if (ids.size() > 1) {
		index.merge(ids);
	}
	index.commit();   // the merge's output alone: no new revision
	CHECK_EQ(A::engine(pin.entry()).revision(), index.manifest().revision);
}

// A RESTORE of ids 1..N and PUTs of explicit ids far above them (the T4/T5 mix's 11,000,001 and up) leave every
// shard's docids dense: after a merge of all its segments, it holds its documents in one contiguous segment
// (docids kind 0). Docids named by ids put the far ones millions apart, and the merged segment was monotone.
static void test_far_ids_keep_the_docids_dense() {
	Watchdog watchdog("far ids keep the docids dense", 240s);
	for (const int shards : {1, 3}) {
		const auto index = "dense_s" + std::to_string(shards);
		const auto path = "/" + index + "/";
		create_index(index, shards, R"({"_type":"object","_id":{"_type":"positive"}})");
		std::vector<std::uint64_t> ids;
		std::string body;
		for (std::uint64_t id = 1; id <= 300; ++id) {
			body += R"({"_id":)" + std::to_string(id) + R"(,"n":"base"})" "\n";
			ids.push_back(id);
		}
		CHECK(success(call("RESTORE", path + "?commit", body, "application/x-ndjson")));
		for (std::uint64_t id = 11000001; id <= 11000030; ++id) {
			CHECK_EQ(call("PUT", path + std::to_string(id) + (id == 11000030 ? "?commit" : ""), R"({"n":"far"})").status, 204);
			ids.push_back(id);
		}
		const auto endpoints = endpoints_of(index);
		std::vector<std::uint64_t> per(endpoints.size(), 0);
		for (const auto id : ids) {
			++per[id_shard(numeric_key(id), endpoints.size())];
		}
		for (std::size_t s = 0; s < endpoints.size(); ++s) {
			merge_all(endpoints[s]);
			bool merged = false;
			for (const auto& seg : segment_docids(endpoints[s])) {
				std::fprintf(stderr, "  %s shard %zu: kind %d, %llu docs, docids %llu-%llu\n", index.c_str(), s, seg.kind,
					static_cast<unsigned long long>(seg.count), static_cast<unsigned long long>(seg.min), static_cast<unsigned long long>(seg.max));
				CHECK_EQ(seg.kind, 0);
				CHECK_EQ(seg.max - seg.min + 1, seg.count);
				merged = merged || seg.count == per[s];
			}
			CHECK(merged);   // one segment holds every document of the shard
		}
		CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":1})"), "total").as_u64(), ids.size());
		CHECK_EQ(text_of(call("GET", path + "11000030"), "n"), "far");
	}
}

// New numeric ids keep their stride and never collide with explicit ones: one shard numbers 1, 2, then above an
// explicit 10, and above every id after a reopen (the counter persists with the commit); over 3 shards, each new id
// is the next above every shard's ids, in the shard its bucket names, as an explicit id of it would be.
static void test_new_numeric_ids_keep_their_stride_across_a_reopen() {
	Watchdog watchdog("new numeric ids keep their stride across a reopen", 240s);
	{
		const std::string index = "stride_s1";
		const auto path = "/" + index + "/";
		create_index(index, 1, R"({"_type":"object","_id":{"_type":"positive"}})");
		std::map<std::uint64_t, std::string> written;
		written[post(path, "a")] = "a";
		written[post(path, "b")] = "b";
		CHECK_EQ(call("PUT", path + "10?commit", R"({"n":"ten"})").status, 204);
		written[10] = "ten";
		written[post(path, "c")] = "c";
		reopen_index(index);
		written[post(path, "d")] = "d";
		CHECK_EQ(call("PUT", path + "20?commit", R"({"n":"twenty"})").status, 204);
		written[20] = "twenty";
		written[post(path, "e")] = "e";
		const std::map<std::uint64_t, std::string> expected{{1, "a"}, {2, "b"}, {10, "ten"}, {11, "c"}, {12, "d"}, {20, "twenty"}, {21, "e"}};
		CHECK_TRUE(written == expected);
		for (const auto& [id, n] : expected) {
			const auto got = call("GET", path + std::to_string(id));
			CHECK_EQ(text_of(got, "n"), n);
			CHECK_EQ(text_of(got, "_id"), std::to_string(id));
			CHECK_EQ(version_of(got), 1);   // written once: no new id landed on it
		}
	}
	{
		const std::string index = "stride_s3";
		const auto path = "/" + index + "/";
		create_index(index, 3, R"({"_type":"object","_id":{"_type":"positive"}})");
		for (const int id : {2, 3, 5, 6, 8, 9}) {   // buckets 1, 2, 4, 5, 7, 8: shards 1 and 2, three each
			CHECK_EQ(call("PUT", path + std::to_string(id) + "?commit", R"({"n":"x"})").status, 204);
		}
		const auto endpoints = endpoints_of(index);
		std::vector<std::uint64_t> got;
		for (int i = 0; i < 3; ++i) {
			got.push_back(post(path, "new"));   // each in its bucket's shard, whatever the shards hold
		}
		CHECK_TRUE((got == std::vector<std::uint64_t>{10, 11, 12}));   // above 9, buckets 9, 10 and 11
		for (std::size_t i = 0; i < got.size(); ++i) {
			CHECK_EQ(holder_of(endpoints, numeric_key(got[i])), i);
		}
		reopen_index(index);
		const auto after = post(path, "after");
		CHECK_EQ(after, 13u);   // above 12, the reopened counters': bucket 12, shard 0
		CHECK_EQ(holder_of(endpoints, numeric_key(after)), 0u);
		CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":1})"), "total").as_u64(), 10u);
	}
	// The ids a shard of 3 issues next, across the wrap of the buckets: 1,021 is bucket 1,020 (shard 0), 1,022 and
	// 1,023 buckets 1,021 and 1,022 (shards 1 and 2), 1,024 bucket 1,023 (shard 0), 1,025 bucket 0 (shard 0) again.
	CHECK_EQ(next_auto_id(1020, 0, 3), 1021u);
	CHECK_EQ(next_auto_id(1021, 0, 3), 1024u);
	CHECK_EQ(next_auto_id(1024, 0, 3), 1025u);
	CHECK_EQ(next_auto_id(1020, 2, 3), 1023u);
	CHECK_EQ(next_auto_id(1023, 2, 3), 1027u);
	CHECK_EQ(next_auto_id(7, 0, 1), 8u);
	CHECK_EQ(next_auto_id(MAX_NUMERIC_ID, 0, 1), 0u);
}

// A lookup by id reads the shard the id routes to first: over 3 shards a GET of an existing id reads one key in one
// shard and a RESTORE's placement of existing ids one key each; a miss reads every shard (an id written under an
// earlier rule can sit off its routed shard).
static void test_a_lookup_by_id_reads_one_shard() {
	Watchdog watchdog("a lookup by id reads one shard", 120s);
	const std::string index = "lookup_s3";
	const auto path = "/" + index + "/";
	create_index(index, 3, R"({"_type":"object","_id":{"_type":"positive"}})");
	for (int id = 1; id <= 6; ++id) {
		CHECK_EQ(call("PUT", path + std::to_string(id) + "?commit", R"({"n":"x"})").status, 204);
	}
	for (const int id : {1, 2, 3, 4, 5, 6, 100}) {
		const auto before = DatabaseHandler::key_reads.load();
		CHECK_EQ(call("GET", path + std::to_string(id)).status, id == 100 ? 404 : 200);
		CHECK_EQ(DatabaseHandler::key_reads.load() - before, id == 100 ? 3u : 1u);
	}
	std::string body;
	for (int id = 101; id <= 130; ++id) {
		body += R"({"_id":)" + std::to_string(id) + R"(,"n":"r"})" "\n";
	}
	for (const auto [round, expected] : {std::pair{1, 90u}, std::pair{2, 30u}}) {   // new ids miss, then they hit
		const auto before = DatabaseHandler::key_reads.load();
		CHECK(success(call("RESTORE", path + "?commit", body, "application/x-ndjson")));
		const auto reads = DatabaseHandler::key_reads.load() - before;
		std::fprintf(stderr, "  RESTORE %d of 30 ids over 3 shards read %llu keys\n", round, static_cast<unsigned long long>(reads));
		CHECK_EQ(reads, expected);
	}
	CHECK_EQ(version_of(call("GET", path + "130")), 2);
	// A new numeric id is issued in its shard's turn: the POST looks no key up in any shard.
	const auto before_post = DatabaseHandler::key_reads.load();
	CHECK(success(call("POST", path + "?commit", R"({"n":"p"})")));
	CHECK_EQ(DatabaseHandler::key_reads.load() - before_post, 0u);
	CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":1})"), "total").as_u64(), 37u);
}

// ---- exact id keys (docs/design/exact-id-keys.md): a numeric id's key is its number, exactly ----

// Each id answers with its own document by GET and by a term search on `_id`, and the index holds `count`.
static void ids_are_their_own(const std::string& path, const std::vector<std::string>& ids, std::size_t count) {
	for (const auto& id : ids) {
		const auto got = call("GET", path + id);
		CHECK_EQ(got.status, 200);
		CHECK_EQ(text_of(got, "n"), id);
		CHECK_EQ(text_of(got, "_id"), id);
		const auto found = call("SEARCH", path + "?volatile", R"({"_query":{"_id":)" + id + "}}");
		CHECK_EQ(found.status, 200);
		CHECK(hits_of(found) == std::vector<std::string>{id});
	}
	CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":20})"), "total").as_u64(), count);
}

// Pairs of ids whose keys were one under the codec that kept 2^32 integers exact (2^32 + 1's key named 2^32 + 2^24)
// stay separate documents through PUT, GET, a term search on `_id`, DELETE and RESTORE, across reopens, over 1 and
// 3 shards, in an index whose ids are integers and in one whose ids are positive.
static void test_ids_that_shared_a_key_are_separate_documents() {
	Watchdog watchdog("ids that shared a key are separate documents", 240s);
	const std::vector<std::pair<std::string, std::string>> integers{
		{"4294967297", "4311744512"},               // 2^32 + 1 and 2^32 + 2^24
		{"1099511627779", "1099561959424"},         // 2^40 + 3 and 2^40 + 3 * 2^24
		{"9007199254740991", "9007199254740993"},   // 2^53 - 1 and 2^53 + 1
	};
	auto positives = integers;
	positives.emplace_back("9223372036854775808", "18446744073709551615");   // 2^63 and 2^64 - 1
	for (const int shards : {1, 3}) {
		for (const bool positive : {false, true}) {
			const auto index = std::string(positive ? "exact_pos" : "exact_int") + "_s" + std::to_string(shards);
			const auto path = "/" + index + "/";
			create_index(index, shards, positive ? R"({"_type":"object","_id":{"_type":"positive"}})" : "");
			const auto& pairs = positive ? positives : integers;
			std::vector<std::string> ids;
			for (const auto& [a, b] : pairs) {
				ids.push_back(a);
				ids.push_back(b);
			}
			for (const auto& id : ids) {
				CHECK_EQ(call("PUT", path + id + "?commit", R"({"n":")" + id + R"("})").status, 204);
			}
			for (const auto& id : ids) {
				CHECK_EQ(version_of(call("GET", path + id)), 1);   // written once: no other PUT landed on it
			}
			ids_are_their_own(path, ids, ids.size());
			reopen_index(index);
			ids_are_their_own(path, ids, ids.size());

			// Deleting one of each pair leaves the other; a RESTORE brings it back as itself.
			std::string body;
			for (const auto& [a, b] : pairs) {
				CHECK_EQ(call("DELETE", path + a + "?commit").status, 204);
				CHECK_EQ(call("GET", path + a).status, 404);
				CHECK_EQ(text_of(call("GET", path + b), "n"), b);
				body += R"({"_id":)" + a + R"(,"n":")" + a + R"("})" "\n";
			}
			CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":20})"), "total").as_u64(), pairs.size());
			CHECK(success(call("RESTORE", path + "?commit", body, "application/x-ndjson")));
			ids_are_their_own(path, ids, ids.size());
			reopen_index(index);
			ids_are_their_own(path, ids, ids.size());
			for (const auto& [a, b] : pairs) {
				CHECK_EQ(version_of(call("GET", path + b)), 1);   // neither the DELETE nor the RESTORE touched it
			}
		}
	}

	// The keys themselves: one per integer, an integer's and an equal float's are one, and each reads back as itself.
	required_spc_t floating;
	floating.set_type(FieldType::floating);
	for (const auto& [a, b] : positives) {
		const auto ka = numeric_key(std::stoull(a));
		const auto kb = numeric_key(std::stoull(b));
		CHECK_NE(ka, kb);
		CHECK_TRUE(ka.size() <= 11 && kb.size() <= 11);   // 'N' and at most sortable::max_size bytes
		CHECK_EQ(Unserialize::id(std::string_view(ka).substr(1)).value_or(0), std::stoull(a));
		CHECK_EQ(Unserialize::id(std::string_view(kb).substr(1)).value_or(0), std::stoull(b));
	}
	// Keys order as their numbers, byte by byte, over the ids above and their neighbours.
	const std::vector<std::uint64_t> ascending{1, 1023, (std::uint64_t{1} << 32) - 1, 4294967296, 4294967297, 4311744512, 1099511627779,
		1099561959424, 9007199254740991, 9007199254740992, 9007199254740993, 9223372036854775807u, 9223372036854775808u, 18446744073709551615u};
	for (std::size_t i = 1; i < ascending.size(); ++i) {
		CHECK_TRUE(numeric_key(ascending[i - 1]) < numeric_key(ascending[i]));
	}
	CHECK_EQ(document_key(Serialize::id(floating, MsgPack(1099511627776.0)), 'N'), numeric_key(std::uint64_t{1} << 40));
	CHECK_FALSE(Unserialize::id(Serialize::id(floating, MsgPack(1.5))).has_value());
}

// Automatic ids pass 2^32: a counter at 2^32 - 1 issues 2^32 and on, each in the shard owning its bucket (D85), across
// a reopen. The counter's bound is MAX_NUMERIC_ID = 2^63 - 1, the largest id an integer `_id` holds: an id there
// leaves none to issue, while one above it (2^63, positive ids) is placed by hash and leaves the counter alone.
static void test_new_numeric_ids_pass_two_to_the_thirty_two() {
	Watchdog watchdog("new numeric ids pass 2^32", 240s);
	constexpr std::uint64_t two32 = std::uint64_t{1} << 32;
	CHECK_EQ(MAX_NUMERIC_ID, (std::uint64_t{1} << 63) - 1);
	{
		const std::string index = "past32_s1";
		const auto path = "/" + index + "/";
		create_index(index, 1, R"({"_type":"object","_id":{"_type":"positive"}})");
		CHECK_EQ(call("PUT", path + std::to_string(two32 - 1) + "?commit", R"({"n":"high"})").status, 204);
		CHECK_EQ(post(path, "a"), two32);
		CHECK_EQ(post(path, "b"), two32 + 1);
		reopen_index(index);
		CHECK_EQ(post(path, "c"), two32 + 2);
		for (const auto& [id, n] : std::map<std::uint64_t, std::string>{{two32 - 1, "high"}, {two32, "a"}, {two32 + 1, "b"}, {two32 + 2, "c"}}) {
			const auto got = call("GET", path + std::to_string(id));
			CHECK_EQ(text_of(got, "n"), n);
			CHECK_EQ(version_of(got), 1);
		}
	}
	{
		const std::string index = "past32_s3";
		const auto path = "/" + index + "/";
		create_index(index, 3, R"({"_type":"object","_id":{"_type":"positive"}})");
		CHECK_EQ(call("PUT", path + std::to_string(two32 - 1) + "?commit", R"({"n":"high"})").status, 204);   // bucket 1022, shard 2
		const auto endpoints = endpoints_of(index);
		std::uint64_t last = two32 - 1;
		for (int i = 0; i < 6; ++i) {
			const auto id = post(path, "new");
			CHECK(id > last);
			last = id;
			CHECK_EQ(holder_of(endpoints, numeric_key(id)), bucket_shard((id - 1) % ID_BUCKETS, 3));
		}
		reopen_index(index);
		const auto after = post(path, "after");
		CHECK(after > last);
		CHECK_EQ(holder_of(endpoints, numeric_key(after)), bucket_shard((after - 1) % ID_BUCKETS, 3));
		CHECK_EQ(field_of(call("SEARCH", path + "?volatile", R"({"_limit":1})"), "total").as_u64(), 8u);
	}
	{
		const std::string index = "past32_cap";
		const auto path = "/" + index + "/";
		create_index(index, 1, R"({"_type":"object","_id":{"_type":"positive"}})");
		CHECK_EQ(call("PUT", path + std::to_string(MAX_NUMERIC_ID - 1) + "?commit", R"({"n":"x"})").status, 204);
		CHECK_EQ(call("PUT", path + "9223372036854775808?commit", R"({"n":"y"})").status, 204);   // 2^63: by hash
		CHECK_EQ(post(path, "last"), MAX_NUMERIC_ID);
		CHECK_FALSE(success(call("POST", path + "?commit", R"({"n":"none"})")));
		CHECK_EQ(text_of(call("GET", path + std::to_string(MAX_NUMERIC_ID)), "n"), "last");
		CHECK_EQ(text_of(call("GET", path + "9223372036854775808"), "n"), "y");
	}

	// Each shard of 3 issues the next id of its own buckets after 2^32 - 1 (bucket 1,022): 2^32 is bucket 1,023
	// (shard 0), 2^32 + 1 bucket 0 (shard 0), 2^32 + 2 bucket 1 (shard 1), 2^32 + 3 bucket 2 (shard 2).
	CHECK_EQ(next_auto_id(two32 - 1, 0, 3), two32);
	CHECK_EQ(next_auto_id(two32, 0, 3), two32 + 1);
	CHECK_EQ(next_auto_id(two32 - 1, 1, 3), two32 + 2);
	CHECK_EQ(next_auto_id(two32 - 1, 2, 3), two32 + 3);
	CHECK_EQ(next_auto_id(MAX_NUMERIC_ID - 1, 0, 1), MAX_NUMERIC_ID);
	CHECK_EQ(next_auto_id(MAX_NUMERIC_ID, 0, 1), 0u);

	// An id's key names it again up to MAX_NUMERIC_ID; past it, or not an integer from 1, it routes by hash.
	for (const std::uint64_t id : {std::uint64_t{1}, two32 - 1, two32, two32 + 1, (std::uint64_t{1} << 53) + 1, MAX_NUMERIC_ID}) {
		CHECK_EQ(numeric_id(numeric_key(id)), id);
		CHECK_EQ(id_bucket(numeric_key(id)), static_cast<std::size_t>((id - 1) % ID_BUCKETS));
	}
	CHECK_EQ(numeric_id(numeric_key(MAX_NUMERIC_ID + 1)), 0u);
	CHECK_EQ(numeric_id(numeric_key(0)), 0u);
}

// Ids route by bucket, never by shard count (D85): an explicit numeric id N lands in the shard owning bucket
// (N - 1) % 1024 and a keyword id in the one its hash's bucket names, and every new numeric id lives in the shard
// owning its bucket, ascending across the shards, over 1, 3 and 5 shards.
static void test_ids_route_by_bucket() {
	Watchdog watchdog("ids route by bucket", 240s);
	for (const int shards : {1, 3, 5}) {
		const auto index = "buckets_s" + std::to_string(shards);
		const auto path = "/" + index + "/";
		create_index(index, shards, R"({"_type":"object","_id":{"_type":"positive"}})");
		const auto endpoints = endpoints_of(index);
		std::uint64_t last = 0;
		for (int i = 0; i < 2 * shards; ++i) {
			const auto id = post(path, "new");
			CHECK_EQ(id, last + 1);   // the shards fill in turn, each above the others
			last = id;
			CHECK_EQ(holder_of(endpoints, numeric_key(id)), static_cast<std::size_t>(i % shards));
		}
		const std::uint64_t explicit_ids[] = {1023, 1024, 1025, 2049, 3000, 4096, 11000001, 11000002, 11000003};
		for (const auto id : explicit_ids) {
			CHECK_EQ(call("PUT", path + std::to_string(id) + "?commit", R"({"n":"explicit"})").status, 204);
			const auto bucket = (id - 1) % 1024;
			CHECK_EQ(id_bucket(numeric_key(id)), bucket);
			CHECK_EQ(holder_of(endpoints, numeric_key(id)), static_cast<std::size_t>(bucket % static_cast<std::uint64_t>(shards)));
		}
		const auto above = post(path, "above");
		CHECK(above > 11000003u);
		CHECK_EQ(holder_of(endpoints, numeric_key(above)), bucket_shard((above - 1) % 1024, static_cast<std::size_t>(shards)));
	}
	for (const int shards : {1, 3, 5}) {
		const auto index = "buckets_kw_s" + std::to_string(shards);
		const auto path = "/" + index + "/";
		create_index(index, shards);
		CHECK_EQ(call("PUT", path + "seed?commit", R"({"n":"seed"})").status, 204);   // the ids are keywords
		const auto endpoints = endpoints_of(index);
		DatabaseHandler db(endpoints, cluster::unrequested, WRITE);
		for (const std::string id : {"a", "b", "c", "zeta", "1025"}) {
			CHECK_EQ(call("PUT", path + id + "?commit", R"({"n":"kw"})").status, 204);
			auto obj = MsgPack{{"_id", id}, {"n", "kw"}};
			const auto term = std::get<0>(engine::sync_wait(db.prepare_document(obj, 0)));
			CHECK_EQ(holder_of(endpoints, term), static_cast<std::size_t>(key_placement_hash(term) % 1024 % static_cast<std::uint64_t>(shards)));
		}
	}
}

// A DUMP and RESTORE into a fresh index keeps every id: explicit numbers, new numeric ids and keywords come back
// with the same `_id` and body, and the next new id of the restored index is above every restored numeric id,
// after a reopen too.
static void test_a_dump_and_restore_keeps_every_id() {
	Watchdog watchdog("a dump and restore keeps every id", 240s);
	for (const int shards : {1, 3}) {
		const auto at = "_s" + std::to_string(shards);
		const auto round_trip = [&](const std::string& source, const std::string& target) {
			const auto dumped = call("DUMP", "/" + source + "/");
			CHECK_EQ(dumped.status, 200);
			CHECK(dumped.body.is_array());
			std::string lines;
			std::map<std::string, std::string> bodies;   // _id -> n
			if (dumped.body.is_array()) {
				for (const auto& obj : dumped.body) {
					lines += obj.to_string() + "\n";
					bodies[obj.at(std::string_view("_id")).to_string()] = obj.at(std::string_view("n")).str();
				}
			}
			create_index(target, shards);
			CHECK(success(call("RESTORE", "/" + target + "/?commit", lines, "application/x-ndjson")));
			for (const auto& [id, n] : bodies) {
				const auto key = id.size() > 1 && id.front() == '"' ? id.substr(1, id.size() - 2) : id;
				const auto got = call("GET", "/" + target + "/" + key);
				CHECK_EQ(got.status, 200);
				CHECK_EQ(field_of(got, "_id").to_string(), id);
				CHECK_EQ(text_of(got, "n"), n);
			}
			CHECK_EQ(field_of(call("SEARCH", "/" + target + "/?volatile", R"({"_limit":1})"), "total").as_u64(), bodies.size());
			return bodies.size();
		};

		const auto numbers = "dump_num" + at;
		create_index(numbers, shards, R"({"_type":"object","_id":{"_type":"positive"}})");
		for (const int id : {5, 7, 1000}) {
			CHECK_EQ(call("PUT", "/" + numbers + "/" + std::to_string(id) + "?commit", R"({"n":"explicit )" + std::to_string(id) + "\"}").status, 204);
		}
		std::uint64_t highest = 1000;
		for (int i = 0; i < 3; ++i) {
			highest = std::max(highest, post("/" + numbers + "/", "auto " + std::to_string(i)));
		}
		CHECK(highest > 1000u);   // 1,001 to 1,003 on one shard
		CHECK_EQ(round_trip(numbers, "restored_num" + at), 6u);
		const auto restored = "/restored_num" + at + "/";
		const auto next = post(restored, "next");
		CHECK(next > highest);
		reopen_index("restored_num" + at);
		const auto after = post(restored, "after");
		CHECK(after > next);
		if (shards == 1) {
			CHECK_EQ(highest, 1003u);
			CHECK_EQ(next, 1004u);
			CHECK_EQ(after, 1005u);
		}

		const auto keywords = "dump_kw" + at;
		create_index(keywords, shards);
		for (const std::string id : {"a", "b", "zeta"}) {
			CHECK_EQ(call("PUT", "/" + keywords + "/" + id + "?commit", R"({"n":"kw )" + id + "\"}").status, 204);
		}
		CHECK_EQ(round_trip(keywords, "restored_kw" + at), 3u);
	}
}

// Writers on few documents, each writing the version it read (PUT and PATCH, with ?version), against the sequential
// model: a write that is applied lands at the version after the one it expected, per document every version from 2
// to its last is won by exactly one write, a refused write saw an older version than the one it is told, and the
// document holds the write that won its last version.
static void versioned_writers_match_a_sequential_model_at(int shards) {
	const auto index = "model_s" + std::to_string(shards);
	create_index(index, shards);
	constexpr int keys = 2;
	constexpr int threads_n = 4;
	constexpr int wins_wanted = 12;   // per thread
	for (int k = 0; k < keys; ++k) {
		CHECK_EQ(call("PUT", "/" + index + "/" + std::to_string(k) + "?commit", R"({"v":-1})").status, 204);
	}
	struct Win {
		int key;
		long long seen;   // the version the write expected
		long long version;
		int value;
	};
	std::vector<std::vector<Win>> wins(threads_n);
	std::vector<int> refused(threads_n, 0), unexpected(threads_n, 0);
	std::vector<std::thread> threads;
	for (int t = 0; t < threads_n; ++t) {
		threads.emplace_back([&, t] {
			std::mt19937 random(static_cast<unsigned>(t) * 7919u + 1u);
			for (int attempt = 0; static_cast<int>(wins[t].size()) < wins_wanted && attempt < 50 * wins_wanted; ++attempt) {
				const int k = static_cast<int>(random() % keys);
				const auto path = "/" + index + "/" + std::to_string(k);
				const auto seen = version_of(call("GET", path + "?volatile"));
				const int value = t * 1000 + attempt;
				const std::string method = attempt % 2 == 0 ? "PUT" : "PATCH";
				const auto reply = call(method, path + "?echo&version=" + std::to_string(seen), write_body(method, value));
				if (success(reply)) {
					wins[t].push_back({k, seen, version_of(reply), value});
				} else if (reply.status == 409 && version_of(reply) > seen) {
					++refused[t];
				} else {
					++unexpected[t];
				}
			}
		});
	}
	for (auto& thread : threads) {
		thread.join();
	}
	for (int t = 0; t < threads_n; ++t) {
		CHECK_EQ(static_cast<int>(wins[t].size()), wins_wanted);
		CHECK_EQ(unexpected[t], 0);
	}
	for (int k = 0; k < keys; ++k) {
		std::map<long long, int> by_version;   // version -> value, each won once
		std::size_t won = 0;
		for (const auto& thread_wins : wins) {
			for (const auto& win : thread_wins) {
				if (win.key == k) {
					++won;
					by_version.emplace(win.version, win.value);
					CHECK_EQ(win.version, win.seen + 1);   // applied at the version after the one it expected
				}
			}
		}
		CHECK_EQ(by_version.size(), won);
		const auto got = call("GET", "/" + index + "/" + std::to_string(k) + "?volatile");
		CHECK_EQ(version_of(got), static_cast<long long>(won) + 1);
		if (!by_version.empty()) {
			CHECK_EQ(by_version.begin()->first, 2);
			CHECK_EQ(by_version.rbegin()->first, static_cast<long long>(won) + 1);
			CHECK_EQ(text_of(got, "v"), std::to_string(by_version.rbegin()->second));
		}
	}
	int total_refused = 0;
	for (const auto r : refused) {
		total_refused += r;
	}
	std::fprintf(stderr, "  model at %d shards: %d writes won, %d refused\n", shards, threads_n * wins_wanted, total_refused);   // what the contention reached
}

static void test_versioned_writers_match_a_sequential_model() {
	Watchdog watchdog("versioned writers match a sequential model", 600s);
	for (const int shards : shard_counts) {
		versioned_writers_match_a_sequential_model_at(shards);
	}
}


// ---- cancellation and overload in /:metrics ----

// A series of the node's /:metrics; -1 when it is not there.
static double metric(const std::string& name) {
	return metric_of(http_call(node_port.port(), "GET", "/:metrics"), name);
}

// A search on `index` whose client leaves while it waits for the index's turn frees its reactor at once (T9): the
// client's reset requests its token, its turn wait ends, and its admission is let go while the turn is still held.
// The cancel is counted in /:metrics. With `cached`, a search first loads the schema, so the wait is the search's
// own; without, it is the schema's first load. A leave is a reset: a FIN alone is a half-close, which is answered.
static void client_leaves_a_search(const std::string& index, bool cached) {
	create_index(index, 1);
	if (cached) {
		CHECK(success(call("SEARCH", "/" + index + "/?volatile", "{}")));
	}
	auto& pool = *manager()->database_pool;
	const auto endpoints = endpoints_of(index);
	auto entry = pin_index(pool, endpoints[0].path, WRITE_QUIET);
	Shard shard = use_index(entry, WRITE_QUIET);
	apply_unrefreshed(shard, "K1");   // a read takes the turn
	const auto before = metric("xapiand_http_requests_cancelled");
	CHECK_GE(before, 0.0);
	HoldTurn hold(entry.entry(), WRITE_QUIET);
	CHECK(entry.entry().engine().dirty());
	const int fd = test_utils::connect_to(node_port.port());
	CHECK_GE(fd, 0);
	const std::string request = "SEARCH /" + index + "/?volatile HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nContent-Length: 2\r\n\r\n{}";
	::send(fd, request.data(), request.size(), 0);
	CHECK(eventually([] { return requests_inflight() == 1; }));
	std::this_thread::sleep_for(200ms);
	CHECK_EQ(requests_inflight(), 1u);   // the search waits for the held turn
	const auto left = std::chrono::steady_clock::now();
	const linger reset{1, 0};   // close() sends a reset, not a FIN
	::setsockopt(fd, SOL_SOCKET, SO_LINGER, &reset, sizeof(reset));
	::close(fd);
	CHECK(eventually([] { return requests_inflight() == 0; }, 2s));
	const auto freed = std::chrono::steady_clock::now() - left;
	std::fprintf(stderr, "  the reactor let the search go %lld us after its client left\n", static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(freed).count()));
	CHECK_EQ(metric("xapiand_http_requests_cancelled"), before + 1);
	hold.release();
}

static void test_a_search_whose_client_leaves_frees_its_reactor_and_is_counted() {
	Watchdog watchdog("a search whose client leaves", 60s);
	client_leaves_a_search("left_search", true);
}

// The schema's first load reads the metadata with the search's budget, so its turn wait ends with the token too.
static void test_a_search_whose_client_leaves_in_its_first_schema_load_is_cancelled() {
	Watchdog watchdog("a search whose client leaves in its first schema load", 60s);
	client_leaves_a_search("left_cold_search", false);
}

// A count whose client half-closes while it waits for the index's turn is answered once the turn is free: the
// FIN ends reading and cancels nothing, and /:metrics counts no cancel. A count, since K1's raw data is no object.
static void test_a_count_whose_client_half_closes_is_answered() {
	Watchdog watchdog("a count whose client half-closes", 60s);
	const std::string index = "half_closed_count";
	create_index(index, 1);
	CHECK(success(call("SEARCH", "/" + index + "/?volatile", "{}")));
	auto& pool = *manager()->database_pool;
	auto entry = pin_index(pool, endpoints_of(index)[0].path, WRITE_QUIET);
	Shard shard = use_index(entry, WRITE_QUIET);
	apply_unrefreshed(shard, "K1");   // a read takes the turn
	const auto before = metric("xapiand_http_requests_cancelled");
	CHECK_GE(before, 0.0);
	HoldTurn hold(entry.entry(), WRITE_QUIET);
	CHECK(entry.entry().engine().dirty());
	const int fd = test_utils::connect_to(node_port.port());
	CHECK_GE(fd, 0);
	const std::string request = "COUNT /" + index + "/?volatile HTTP/1.1\r\nHost: x\r\nContent-Type: application/json\r\nContent-Length: 2\r\n\r\n{}";
	::send(fd, request.data(), request.size(), 0);
	CHECK(eventually([] { return requests_inflight() == 1; }));
	::shutdown(fd, SHUT_WR);
	std::this_thread::sleep_for(300ms);   // the server reads the EOF while the count waits for its turn
	CHECK_EQ(requests_inflight(), 1u);
	hold.release();
	timeval timeout{10, 0};
	::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	std::string response;
	char buf[4096];
	ssize_t n;
	while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
		response.append(buf, static_cast<std::size_t>(n));
	}
	::close(fd);
	std::fprintf(stderr, "  the half-closed count was answered: %s\n", response.substr(0, response.find('\r')).c_str());
	CHECK_EQ(response.substr(0, 12), "HTTP/1.1 200");
	CHECK(response.find("\"total\":1") != std::string::npos);
	CHECK(eventually([] { return requests_inflight() == 0; }, 2s));
	CHECK_EQ(metric("xapiand_http_requests_cancelled"), before);
}

// Both admission peaks rise under load and /:metrics shows them (T8): writers that wait for a held turn fill the
// reactor's gate, and a script's slices wait demoted while other requests arrive.
static void test_the_admission_peaks_rise_under_load() {
	Watchdog watchdog("the admission peaks rise under load", 120s);
	create_index("peaks", 1);
	constexpr std::size_t writers = 8;
	std::vector<std::thread> threads;
	{
		HoldEveryShard hold("peaks");
		for (std::size_t i = 0; i < writers; ++i) {
			threads.emplace_back([i] { call("PUT", "/peaks/" + std::to_string(i), R"({"v":1})"); });
		}
		CHECK(eventually([] { return requests_inflight() == writers; }));
		hold.release();
	}
	for (auto& t : threads) {
		t.join();
	}
	CHECK_GE(metric("xapiand_admission_inflight_peak"), static_cast<double>(writers));

	// A script's slices wait demoted between its yields; scrapes admitted meanwhile find them.
	std::atomic<bool> scripted{false};
	std::thread scraper([&] {
		while (!scripted.load() && metric("xapiand_scheduler_demoted_peak") < 1) {
			std::this_thread::sleep_for(2ms);
		}
	});
	for (int i = 0; i < 5 && metric("xapiand_scheduler_demoted_peak") < 1; ++i) {
		const auto put = call("PUT", "/peaks/100", R"({"_script":"local n = 0; for i = 1, 10000000 do n = n + i end; _doc.n = n"})");
		CHECK(success(put));
		if (!success(put)) {
			std::fprintf(stderr, "  the script's PUT answered %d: %s\n", put.status, put.body.to_string().c_str());
		}
	}
	scripted = true;
	scraper.join();
	CHECK_GE(metric("xapiand_scheduler_demoted_peak"), 1.0);
}

// ---- the levels (docs/design/cluster-release.md D4) ----

// An index of one shard holding a document, committed by its autocommit and refreshed, so nothing holds its turn and a
// read takes none: the pin of its shard.
static IndexPin levels_index(const std::string& name) {
	create_index(name, 1);
	CHECK_EQ(call("PUT", "/" + name + "/seed?commit", R"({"n":"seed"})").status, 204);
	auto pin = pin_index(*manager()->database_pool, endpoints_of(name)[0].path, WRITE);
	CHECK(eventually([&] { return !pin->is_modified(); }, 10s));
	CHECK(pin.entry().group() != nullptr);
	CHECK_FALSE(pin.entry().engine().dirty());
	return pin;
}

// Holds the chore that applies the index's entries: a placed write stays unapplied until release().
static std::unique_ptr<SchedulerHold> hold_apply(IndexPin& pin) {
	auto hold = std::make_unique<SchedulerHold>(manager()->database_pool->groups()->chore(pin.entry().group()->group.id()));
	CHECK(eventually([&] { return hold->entered(); }));
	return hold;
}

static std::future<Reply> call_async(const std::string& method, const std::string& path, const std::string& body = "") {
	return std::async(std::launch::async, [=] { return call(method, path, body); });
}

static bool answered(std::future<Reply>& reply, std::chrono::milliseconds within) {
	return reply.wait_for(within) == std::future_status::ready;
}

// ack=quorum, the default, answers once the write applied: while its apply is held, the PUT waits, and its answer
// then carries the verdict (204).
static void test_ack_quorum_answers_once_applied() {
	Watchdog watchdog("ack=quorum answers once applied", 60s);
	auto pin = levels_index("ack_quorum");
	auto hold = hold_apply(pin);
	auto put = call_async("PUT", "/ack_quorum/a", R"({"n":"a"})");
	CHECK_FALSE(answered(put, 500ms));   // placed, not applied
	hold->release();
	CHECK(answered(put, 10s));
	CHECK_EQ(put.get().status, 204);
	CHECK_EQ(text_of(call("GET", "/ack_quorum/a"), "n"), "a");
}

// ack=none answers 202 once the write is placed in the log, before it applies, with no version. A read=prefix read
// then serves the last refresh, which misses it; a read=linearizable read waits for the apply and sees it.
static void test_ack_none_answers_at_placement_and_linearizable_reads_wait_for_it() {
	Watchdog watchdog("ack=none answers at placement", 60s);
	auto pin = levels_index("ack_none");
	auto hold = hold_apply(pin);
	auto put = call_async("PUT", "/ack_none/a?ack=none&echo", R"({"n":"a"})");
	CHECK(answered(put, 10s));   // placed while its apply is held
	const auto placed = put.get();
	CHECK_EQ(placed.status, 202);
	CHECK_EQ(version_of(placed), -1);   // no version before it applies
	CHECK_EQ(call("GET", "/ack_none/a?read=prefix").status, 404);
	auto linearizable = call_async("GET", "/ack_none/a?read=linearizable");
	CHECK_FALSE(answered(linearizable, 500ms));   // waits for the apply
	hold->release();
	CHECK(answered(linearizable, 10s));
	const auto read = linearizable.get();
	CHECK_EQ(read.status, 200);
	CHECK_EQ(text_of(read, "n"), "a");
	CHECK_EQ(version_of(call("GET", "/ack_none/a")), 1);
	CHECK_EQ(call("PUT", "/ack_none/b?ack=none", R"({"n":"b"})").status, 202);
	CHECK_EQ(version_of(call("PUT", "/ack_none/b?echo", R"({"n":"b2"})")), 2);   // prepared after b applied
}

// refresh=true refreshes before the answer (the shard is left clean), and so does ?commit, which means
// ack=quorum&refresh=true; refresh=false leaves the refresh to the next read. refresh=wait_for answers once every
// read sees the write: at ack=none it waits for the apply. Levels the node does not know answer 400.
static void test_refresh_levels_and_commit() {
	Watchdog watchdog("the refresh levels and ?commit", 60s);
	auto pin = levels_index("refresh_levels");
	const auto& engine = pin.entry().engine();
	CHECK_EQ(call("PUT", "/refresh_levels/a?refresh=true", R"({"n":"a"})").status, 204);
	CHECK_FALSE(engine.dirty());
	CHECK_EQ(call("PUT", "/refresh_levels/b", R"({"n":"b"})").status, 204);
	CHECK(engine.dirty());   // applied, and refreshed only by the next read
	CHECK_EQ(text_of(call("GET", "/refresh_levels/b"), "n"), "b");
	CHECK_FALSE(engine.dirty());
	CHECK_EQ(call("PUT", "/refresh_levels/c?commit", R"({"n":"c"})").status, 204);
	CHECK_FALSE(engine.dirty());
	{
		auto hold = hold_apply(pin);
		auto put = call_async("PUT", "/refresh_levels/d?ack=none&refresh=wait_for", R"({"n":"d"})");
		CHECK_FALSE(answered(put, 500ms));   // placed, waiting for its apply
		hold->release();
		CHECK(answered(put, 10s));
		CHECK_EQ(put.get().status, 202);
	}
	CHECK_EQ(text_of(call("GET", "/refresh_levels/d?read=prefix"), "n"), "d");
	for (const char* query : {"?ack=all", "?refresh=soon", "?commit&ack=none", "?commit&refresh=wait_for", "?commit&refresh=false"}) {
		CHECK_EQ(call("PUT", std::string("/refresh_levels/e") + query, R"({"n":"e"})").status, 400);
	}
	CHECK_EQ(call("GET", "/refresh_levels/a?read=leader").status, 400);
}

// A RESTORE at ack=none answers 202 with each object accepted and no version; its writes then read back.
static void test_a_restore_at_ack_none_reports_no_versions() {
	Watchdog watchdog("a RESTORE at ack=none", 60s);
	create_index("restore_none", 1);
	const auto reply = call("RESTORE", "/restore_none/?ack=none&echo", R"({"_id":"r1","n":"1"})" "\n" R"({"_id":"r2","n":"2"})" "\n", "application/x-ndjson");
	CHECK_EQ(reply.status, 202);
	const auto items = field_of(reply, "items");
	CHECK(items.is_array());
	CHECK_EQ(items.size(), 2u);
	for (const auto& item : items) {
		CHECK(item.find("_id") != item.end());   // accepted, not an error
		CHECK_EQ(item.size(), 1u);               // and no _version
	}
	CHECK_EQ(text_of(call("GET", "/restore_none/r2?read=linearizable"), "n"), "2");
	CHECK_EQ(version_of(call("GET", "/restore_none/r1")), 1);
}

// HEAD answers with the status and headers a GET would, and no body (RFC 9110 9.3.2), a miss included; OPTIONS lists
// the verbs the node routes, and none it does not (STORE).
static void test_head_has_no_body_and_options_lists_the_routed_verbs() {
	Watchdog watchdog("head has no body and options lists the routed verbs");
	CHECK(http_call(node_port.port(), "PUT", "/head_idx/1", "{\"a\":\"b\"}").rfind("HTTP/1.1 2", 0) == 0);
	const auto body_of = [](const std::string& response) {
		const auto end = response.find("\r\n\r\n");
		return end == std::string::npos ? std::string("<no head>") : response.substr(end + 4);
	};
	const auto miss = http_call(node_port.port(), "HEAD", "/head_idx/2");
	CHECK(miss.rfind("HTTP/1.1 404", 0) == 0);
	CHECK_EQ(body_of(miss), std::string());
	const auto hit = http_call(node_port.port(), "HEAD", "/head_idx/1");
	CHECK(hit.rfind("HTTP/1.1 200", 0) == 0);
	CHECK_EQ(body_of(hit), std::string());

	const auto options = http_call(node_port.port(), "OPTIONS", "/");
	const auto at = options.find("Allow: ");
	CHECK(at != std::string::npos);
	const auto allow = options.substr(at, options.find("\r\n", at) - at);
	CHECK(allow.find(" STORE") == std::string::npos);   // RESTORE is a verb of its own
	for (const char* verb : {"GET", "POST", "PUT", "PATCH", "UPDATE", "UPSERT", "DELETE", "HEAD", "OPTIONS", "SEARCH", "COUNT", "INFO", "COMMIT", "DUMP", "RESTORE", "CHECK", "FLUSH", "QUIT"}) {
		CHECK(allow.find(std::string(" ") + verb) != std::string::npos);
	}
}


// A new index created with number_of_replicas below and above the default gets exactly the replicas asked: its shards
// are placed with the default count first and placed again when the settings ask for another. The node knows two more
// nodes for it; this runs last, as they stay known.
static void test_a_new_index_gets_the_replicas_asked_below_and_above_the_default() {
	Watchdog watchdog("replicas of a new index");
	for (const char* name : {"replicas_extra_1", "replicas_extra_2"}) {
		Node node;
		node.name(name);
		node.host("127.0.0.1");
		node.http_port = 1;
		Node::touch_node(node, true);
	}
	CHECK_EQ(Node::total_nodes(), 3u);
	const auto saved_replicas = opts.num_replicas;
	opts.num_replicas = 1;   // the default: a master and one replica
	auto replicas_of = [](const std::string& path, const std::optional<int>& asked) {
		std::optional<MsgPack> settings;
		if (asked) {
			settings = MsgPack({{ "_settings", MsgPack({{ "number_of_shards", static_cast<int>(opts.num_shards) }, { "number_of_replicas", *asked }}) }});
		}
		auto result = engine::sync_wait(XapiandManager::resolve_index_settings(path, cluster::unrequested, false, settings ? &*settings : nullptr));
		std::vector<size_t> sizes;
		for (const auto& shard : result.shards) {
			sizes.push_back(shard.nodes.size());
		}
		return sizes;
	};
	const auto by_default = replicas_of("replicas_default", std::nullopt);   // opts.num_shards shards, a master and one replica each
	CHECK_EQ(by_default.size(), opts.num_shards);
	CHECK(std::all_of(by_default.begin(), by_default.end(), [](size_t n) { return n == 2; }));
	// The shards asked are the default's, so only the replica count asks for other placement.
	auto all_have = [&](const std::vector<size_t>& sizes, size_t n) {
		return sizes.size() == opts.num_shards && std::all_of(sizes.begin(), sizes.end(), [n](size_t size) { return size == n; });
	};
	CHECK(all_have(replicas_of("replicas_below", 0), 1));   // a master only
	CHECK(all_have(replicas_of("replicas_equal", 1), 2));
	CHECK(all_have(replicas_of("replicas_above", 2), 3));   // a master and two replicas
	opts.num_replicas = saved_replicas;
}


// A first use that missed the cache claims the metadata load after the flight ended and before the
// leader's caller stored the schema; only the flight's publication can serve it.
static void test_a_claim_between_flight_end_and_store_is_served_by_the_publication() {
	Watchdog watchdog("publish before the flight ends");
	const auto endpoints = endpoints_of("schema_publish_before_end");
	auto& schemas = *manager()->schemas;
	const auto loads_before = schemas.loads();
	std::atomic<int> claims{0};
	std::atomic<int> afters{0};
	std::atomic<bool> b_paused{false};
	std::atomic<bool> a_after{false};
	std::atomic<bool> b_done{false};
	task::event gate_b;
	task::event gate_a;
	schemas.before_metadata_claim = [&]() -> task::task<void> {
		if (claims++ == 0) {
			b_paused = true;
			co_await gate_b;
		}
	};
	schemas.after_metadata_flight = [&]() -> task::task<void> {
		if (afters++ == 0) {
			a_after = true;
			co_await gate_a;
		}
	};
	std::shared_ptr<const MsgPack> got_a;
	std::shared_ptr<const MsgPack> got_b;
	std::thread b([&] {
		DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
		got_b = std::get<0>(engine::sync_wait(schemas.get(&handler, nullptr)));
		b_done = true;
	});
	CHECK(eventually([&] { return b_paused.load(); }, 20s));
	std::thread a([&] {
		DatabaseHandler handler(endpoints, cluster::unrequested, DB_OPEN);
		got_a = std::get<0>(engine::sync_wait(schemas.get(&handler, nullptr)));
	});
	CHECK(eventually([&] { return a_after.load(); }, 20s));   // a's flight has ended; a has not stored
	gate_b.set();
	CHECK(eventually([&] { return b_done.load(); }, 20s));
	gate_a.set();
	a.join();
	b.join();
	schemas.before_metadata_claim = nullptr;
	schemas.after_metadata_flight = nullptr;
	const auto loads = schemas.loads() - loads_before;
	CHECK_EQ(loads, 2u);
	CHECK(got_a == got_b);
}


// D92: a value meets a typed field as exactly a value of its type, else a 400 naming the field, the value and the type.

static MsgPack json_value(const std::string& text) {
	rapidjson::Document rdoc;
	json_load(rdoc, "[" + text + "]");
	return MsgPack(rdoc).at(0);
}

// A refusal: 400, its message naming `field` (quoted), `value` and `type`.
static void check_refused(const Reply& reply, const std::string& field, const std::string& value, const std::string& type) {
	CHECK_EQ(reply.status, 400);
	const auto message = text_of(reply, "message");
	const bool named = message.find("'" + field + "'") != std::string::npos && message.find(value) != std::string::npos
		&& message.find(type) != std::string::npos;
	if (!named) {
		std::fprintf(stderr, "  refusal of %s %s as %s says: %s\n", field.c_str(), value.c_str(), type.c_str(), message.c_str());
	}
	CHECK(named);
}

// Serialize::exact, the one rule: what each type takes as itself, and what it refuses.
static void test_exact_reads_a_value_as_its_type() {
	struct Taken { FieldType type; const char* value; const char* as; };
	const Taken taken[] = {
		{FieldType::integer, "12", "12"},
		{FieldType::integer, "\"12\"", "12"},
		{FieldType::integer, "\"-12\"", "-12"},
		{FieldType::integer, "12.0", "12"},
		{FieldType::integer, "\"12.0\"", "12"},
		{FieldType::integer, "-0.0", "0"},
		{FieldType::integer, "9223372036854775807", "9223372036854775807"},
		{FieldType::integer, "-9223372036854775808", "-9223372036854775808"},
		{FieldType::integer, "\"9223372036854775807\"", "9223372036854775807"},
		{FieldType::integer, "{\"_integer\":1.5}", "1"},
		{FieldType::integer, "{\"_integer\":-1.5}", "-1"},
		{FieldType::positive, "18446744073709551615", "18446744073709551615"},
		{FieldType::positive, "\"18446744073709551615\"", "18446744073709551615"},
		{FieldType::positive, "0", "0"},
		{FieldType::positive, "{\"_positive\":2.5}", "2"},
		{FieldType::positive, "{\"_integer\":3.5}", "3"},
		{FieldType::floating, "1.5", "1.5"},
		{FieldType::floating, "\"1.5\"", "1.5"},
		{FieldType::floating, "9007199254740993", "9007199254740993"},
		{FieldType::floating, "\"9007199254740993\"", "9007199254740993"},
		{FieldType::floating, "-3", "-3"},
		{FieldType::floating, "{\"_integer\":1.5}", "1"},
		{FieldType::keyword, "\"abc\"", "\"abc\""},
		{FieldType::keyword, "{\"_keyword\":84535}", "\"84535\""},
		{FieldType::text, "\"12\"", "\"12\""},
		{FieldType::boolean, "\"abc\"", "\"abc\""},   // a type the rule leaves to its own reader
	};
	for (const auto& t : taken) {
		try {
			const auto got = Serialize::exact("f", t.type, json_value(t.value)).to_string();
			if (got != t.as) {
				std::fprintf(stderr, "  %s as %s gives %s, not %s\n", t.value, enum_name(t.type).data(), got.c_str(), t.as);
			}
			CHECK_EQ(got, std::string(t.as));
		} catch (const ClientError& exc) {
			std::fprintf(stderr, "  %s as %s is refused: %s\n", t.value, enum_name(t.type).data(), exc.get_message());
			CHECK(false);
		}
	}
	struct Refused { FieldType type; const char* value; const char* shown; };
	const Refused refused[] = {
		{FieldType::integer, "1.5", "1.5"},
		{FieldType::integer, "\"1.5\"", "1.5"},
		{FieldType::integer, "\"abc\"", "abc"},
		{FieldType::integer, "\"\"", "\"\""},
		{FieldType::integer, "true", "true"},
		{FieldType::integer, "null", "null"},
		{FieldType::integer, "[1]", "[1]"},
		{FieldType::integer, "9223372036854775808", "9223372036854775808"},
		{FieldType::integer, "\"9223372036854775808\"", "9223372036854775808"},
		{FieldType::integer, "1e300", "1e300"},
		{FieldType::integer, "{\"_integer\":1e300}", "_integer"},
		{FieldType::integer, "{\"_integer\":18446744073709551615}", "_integer"},
		{FieldType::integer, "{\"_float\":1.5}", "_float"},
		{FieldType::integer, "{\"_text\":\"abc\"}", "_text"},
		{FieldType::integer, "{\"_nothing\":1}", "_nothing"},
		{FieldType::positive, "-1", "-1"},
		{FieldType::positive, "\"-1\"", "-1"},
		{FieldType::positive, "-0.5", "-0.5"},
		{FieldType::positive, "\"18446744073709551616\"", "18446744073709551616"},
		{FieldType::positive, "18446744073709551616", "18446744073709552000"},
		{FieldType::positive, "{\"_positive\":-1}", "_positive"},
		{FieldType::positive, "{\"_positive\":\"-1\"}", "_positive"},
		{FieldType::positive, "{\"_positive\":-1.5}", "_positive"},
		{FieldType::floating, "\"abc\"", "abc"},
		{FieldType::floating, "false", "false"},
		{FieldType::keyword, "12", "12"},
		{FieldType::text, "true", "true"},
		{FieldType::uuid, "1", "1"},
	};
	for (const auto& r : refused) {
		std::string message;
		try {
			const auto got = Serialize::exact("f", r.type, json_value(r.value));
			std::fprintf(stderr, "  %s as %s is taken as %s\n", r.value, enum_name(r.type).data(), got.to_string().c_str());
		} catch (const ClientError& exc) {
			message = exc.get_message();
		}
		const bool named = message.find("'f'") != std::string::npos && message.find(r.shown) != std::string::npos
			&& message.find(enum_name(r.type)) != std::string::npos;
		if (!named) {
			std::fprintf(stderr, "  %s as %s: %s\n", r.value, enum_name(r.type).data(), message.c_str());
		}
		CHECK(named);
	}
	// NaN is no number of any type; an infinity is a float.
	for (const auto type : {FieldType::integer, FieldType::positive, FieldType::floating}) {
		bool threw = false;
		try { Serialize::exact("f", type, MsgPack(std::nan(""))); } catch (const ClientError&) { threw = true; }
		CHECK(threw);
	}
	CHECK_EQ(Serialize::exact("f", FieldType::floating, MsgPack(std::numeric_limits<double>::infinity())).f64(), std::numeric_limits<double>::infinity());
	bool threw = false;
	try { Serialize::exact("f", FieldType::integer, MsgPack(std::numeric_limits<double>::infinity())); } catch (const ClientError&) { threw = true; }
	CHECK(threw);
}

// A document written by a RESTORE line, whose body names its `_id`: the line's own answer.
static Reply restore_line(const std::string& path, const std::string& line) {
	const auto reply = call("RESTORE", path + "?commit", line + "\n", "application/x-ndjson");
	const auto items = field_of(reply, "items");
	Reply item;
	if (items.is_array() && items.size() == 1) {
		item.body = items.at(0);
		const auto status = item.body.find("status");
		item.status = status == item.body.end() ? 200 : static_cast<int>(status.value().as_i64());
	}
	return item;
}

// The schema of the indexes below: integer (or positive) ids, and fields i (integer) and p (positive).
static void create_typed_index(const std::string& name, const char* id_type) {
	create_index(name, 1, std::string(R"({"_type":"object","_id":{"_type":")") + id_type + R"("},"i":{"_type":"integer"},"p":{"_type":"positive"}})");
}

// A1: a write takes only exact values, in `_id` and in fields; exact ones, text spelling them included, store.
static void test_writes_take_only_exact_values() {
	Watchdog watchdog("writes take only exact values", 240s);
	create_typed_index("sv_w_int", "integer");
	create_typed_index("sv_w_pos", "positive");
	const std::string ints = "/sv_w_int/";
	const std::string poss = "/sv_w_pos/";

	// In the path an id is text (a dot there starts a selector, so a fraction is written in the body).
	CHECK_EQ(call("PUT", ints + "abc?commit", R"({"n":"x"})").status, 400);
	CHECK_EQ(call("PUT", ints + "9223372036854775808?commit", R"({"n":"x"})").status, 400);
	CHECK_EQ(call("PUT", poss + "-1?commit", R"({"n":"x"})").status, 400);
	CHECK_EQ(call("PUT", poss + "abc?commit", R"({"n":"x"})").status, 400);
	CHECK_EQ(call("PUT", poss + "18446744073709551616?commit", R"({"n":"x"})").status, 400);
	CHECK_EQ(restore_line(ints, R"({"_id":1.5,"n":"x"})").status, 400);
	CHECK_EQ(restore_line(ints, R"({"_id":"abc","n":"x"})").status, 400);
	CHECK_EQ(restore_line(ints, R"({"_id":9223372036854775808,"n":"x"})").status, 400);
	CHECK_EQ(restore_line(poss, R"({"_id":-1,"n":"x"})").status, 400);
	CHECK_EQ(restore_line(poss, R"({"_id":"abc","n":"x"})").status, 400);
	for (const auto* body : {R"({"i":1.5})", R"({"i":"abc"})", R"({"i":"1.5"})", R"({"i":true})", R"({"i":9223372036854775808})",
			R"({"i":18446744073709551616})", R"({"p":-1})", R"({"p":"-1"})", R"({"p":18446744073709551616})"}) {
		const auto reply = call("PUT", ints + "1?commit", body);
		if (reply.status != 400) {
			std::fprintf(stderr, "  PUT %s answered %d\n", body, reply.status);
		}
		CHECK_EQ(reply.status, 400);
	}
	CHECK_EQ(field_of(call("SEARCH", ints + "?volatile"), "total").as_u64(), 0u);   // nothing refused was stored
	CHECK_EQ(field_of(call("SEARCH", poss + "?volatile"), "total").as_u64(), 0u);

	// Exact values store and read back: text spelling a number, an integral float, and each type's extremes.
	CHECK_EQ(call("PUT", ints + "12?commit", R"({"n":"12","i":"12","p":"12"})").status, 204);
	CHECK_EQ(call("PUT", ints + "7?commit", R"({"n":"7","i":7.0})").status, 204);
	CHECK_EQ(call("PUT", ints + "9223372036854775807?commit", R"({"n":"max","i":9223372036854775807})").status, 204);
	CHECK_EQ(call("PUT", ints + "-9223372036854775808?commit", R"({"n":"min","i":-9223372036854775808})").status, 204);
	CHECK_EQ(call("PUT", poss + "18446744073709551615?commit", R"({"n":"max","p":18446744073709551615})").status, 204);
	CHECK_EQ(restore_line(ints, R"({"_id":"21","n":"21"})").status, 200);   // an id's text spelling an integer
	CHECK_EQ(restore_line(ints, R"({"_id":22.0,"n":"22"})").status, 200);   // an integral float is the integer
	CHECK_EQ(text_of(call("GET", ints + "21"), "n"), "21");
	CHECK_EQ(text_of(call("GET", ints + "22"), "n"), "22");
	for (const auto& [path, n] : std::vector<std::pair<std::string, std::string>>{{ints + "12", "12"}, {ints + "7", "7"},
			{ints + "9223372036854775807", "max"}, {ints + "-9223372036854775808", "min"}, {poss + "18446744073709551615", "max"}}) {
		const auto got = call("GET", path);
		CHECK_EQ(got.status, 200);
		CHECK_EQ(text_of(got, "n"), n);
		CHECK_EQ(text_of(got, "_id"), path.substr(path.rfind('/') + 1));
	}
	const auto found = [&](const std::string& path, const std::string& query) { return hits_of(call("SEARCH", path + "?volatile", R"({"_query":)" + query + "}")); };
	CHECK(found(ints, R"({"i":12})") == std::vector<std::string>{"12"});
	CHECK(found(ints, R"({"p":12})") == std::vector<std::string>{"12"});
	CHECK(found(ints, R"({"i":7})") == std::vector<std::string>{"7"});
	CHECK(found(ints, R"({"i":9223372036854775807})") == std::vector<std::string>{"max"});
	CHECK(found(ints, R"({"i":-9223372036854775808})") == std::vector<std::string>{"min"});
	CHECK(found(ints, R"({"_id":9223372036854775807})") == std::vector<std::string>{"max"});
	CHECK(found(ints, R"({"_id":-9223372036854775808})") == std::vector<std::string>{"min"});
	CHECK(found(poss, R"({"p":18446744073709551615})") == std::vector<std::string>{"max"});
}

// A2: a search takes only exact values: terms, range bounds and `q=`, on `_id` and on fields; exact ones still match.
static void test_searches_take_only_exact_values() {
	Watchdog watchdog("searches take only exact values", 240s);
	create_typed_index("sv_s_int", "integer");
	create_typed_index("sv_s_pos", "positive");
	const std::string ints = "/sv_s_int/";
	const std::string poss = "/sv_s_pos/";
	CHECK_EQ(call("PUT", ints + "1?commit", R"({"n":"1","i":1,"p":1})").status, 204);
	CHECK_EQ(call("PUT", ints + "12?commit", R"({"n":"12","i":12,"p":12})").status, 204);
	CHECK_EQ(call("PUT", ints + "4294967297?commit", R"({"n":"4294967297","i":4294967297})").status, 204);
	CHECK_EQ(call("PUT", poss + "5?commit", R"({"n":"5","p":5})").status, 204);
	CHECK_EQ(call("PUT", poss + "18446744073709551615?commit", R"({"n":"max","p":18446744073709551615})").status, 204);

	const auto search = [](const std::string& path, const std::string& query) { return call("SEARCH", path + "?volatile", R"({"_query":)" + query + "}"); };
	const auto q = [](const std::string& path, const std::string& query) { return call("SEARCH", path + "?volatile&q=" + query); };
	const auto refused = [](const char* what, const Reply& reply) {
		if (reply.status != 400) {
			std::fprintf(stderr, "  %s answered %d with hits %zu\n", what, reply.status, hits_of(reply).size());
		}
		CHECK_EQ(reply.status, 400);
	};
	for (const auto* query : {R"({"_id":1.5})", R"({"_id":"abc"})", R"({"_id":"1.5"})", R"({"_id":9223372036854775808})",
			R"({"i":1.5})", R"({"i":"abc"})", R"({"i":18446744073709551616})", R"({"p":-1})", R"({"p":"-1"})",
			R"({"i":{"_in":{"_range":{"_from":1.5,"_to":20}}}})", R"({"i":{"_in":{"_range":{"_to":"abc"}}}})",
			R"({"p":{"_in":{"_range":{"_from":-1}}}})", R"({"i":{"_in":"1.5..20"}})"}) {
		refused(query, search(ints, query));
	}
	for (const auto* query : {"_id:1.5", "_id:abc", "i:1.5", "i:abc", "p:-1", "i:1.5..20", "p:-1..5"}) {
		refused(query, q(ints, query));
	}
	refused("positive _id:-1", search(poss, R"({"_id":-1})"));
	refused("positive _id:abc", search(poss, R"({"_id":"abc"})"));
	refused("positive q=_id:-1", q(poss, "_id:-1"));

	const std::vector<std::string> twelve{"12"};
	CHECK(hits_of(search(ints, R"({"_id":12})")) == twelve);
	CHECK(hits_of(search(ints, R"({"_id":"12"})")) == twelve);
	CHECK(hits_of(search(ints, R"({"_id":12.0})")) == twelve);
	CHECK(hits_of(q(ints, "_id:12")) == twelve);
	CHECK(hits_of(search(ints, R"({"_id":4294967297.0})")) == std::vector<std::string>{"4294967297"});
	CHECK(hits_of(search(ints, R"({"i":12})")) == twelve);
	CHECK(hits_of(search(ints, R"({"i":"12"})")) == twelve);
	CHECK(hits_of(search(ints, R"({"p":12})")) == twelve);
	CHECK(hits_of(q(ints, "i:12")) == twelve);
	CHECK(hits_of(search(ints, R"({"i":{"_in":{"_range":{"_from":"10","_to":13}}}})")) == twelve);
	CHECK(hits_of(search(ints, R"({"p":{"_in":{"_range":{"_from":10.0,"_to":"13"}}}})")) == twelve);
	CHECK(hits_of(q(ints, "i:10..13")) == twelve);
	CHECK(hits_of(search(poss, R"({"_id":18446744073709551615})")) == std::vector<std::string>{"max"});
	CHECK(hits_of(q(poss, "_id:18446744073709551615")) == std::vector<std::string>{"max"});
	CHECK(hits_of(search(poss, R"({"p":{"_in":{"_range":{"_from":0,"_to":6}}}})")) == std::vector<std::string>{"5"});

	// A field that holds no values of its own (an object) is searched globally, as before: no type to hold a value to.
	CHECK_EQ(call("PUT", ints + "2?commit", R"({"n":"2","o":{"x":"word"}})").status, 204);
	CHECK_EQ(search(ints, R"({"o":"word"})").status, 200);
	CHECK_EQ(q(ints, "o:word").status, 200);
}

// A3: a cast object converts one value on request, the same on writes and searches; it truncates, never wraps.
static void test_a_cast_converts_one_value_and_never_wraps() {
	Watchdog watchdog("a cast converts one value and never wraps", 240s);
	create_typed_index("sv_c_int", "integer");
	create_typed_index("sv_c_pos", "positive");
	const std::string ints = "/sv_c_int/";
	const std::string poss = "/sv_c_pos/";
	CHECK_EQ(call("PUT", ints + "1?commit", R"({"n":"1","i":{"_integer":1.5}})").status, 204);
	CHECK_EQ(call("PUT", poss + "2?commit", R"({"n":"2","p":{"_positive":2.5}})").status, 204);
	const auto search = [](const std::string& path, const std::string& query) { return call("SEARCH", path + "?volatile", R"({"_query":)" + query + "}"); };
	CHECK(hits_of(search(ints, R"({"i":1})")) == std::vector<std::string>{"1"});
	CHECK(hits_of(search(ints, R"({"i":{"_integer":1.5}})")) == std::vector<std::string>{"1"});
	CHECK(hits_of(search(ints, R"({"_id":{"_integer":1.5}})")) == std::vector<std::string>{"1"});
	CHECK(hits_of(search(poss, R"({"p":{"_positive":2.5}})")) == std::vector<std::string>{"2"});
	CHECK(hits_of(search(poss, R"({"p":{"_in":{"_range":{"_from":{"_positive":1.5},"_to":{"_integer":2.9}}}}})")) == std::vector<std::string>{"2"});

	CHECK_EQ(call("PUT", poss + "3?commit", R"({"n":"3","p":{"_positive":-1}})").status, 400);
	CHECK_EQ(call("PUT", ints + "3?commit", R"({"n":"3","i":{"_integer":1e300}})").status, 400);
	CHECK_EQ(call("PUT", ints + "3?commit", R"({"n":"3","i":{"_float":1.5}})").status, 400);   // a float is still no integer
	CHECK_EQ(search(poss, R"({"p":{"_positive":-1}})").status, 400);
	CHECK_EQ(search(poss, R"({"_id":{"_positive":-1}})").status, 400);
	CHECK_EQ(search(ints, R"({"i":{"_integer":18446744073709551615}})").status, 400);
	CHECK_EQ(field_of(call("SEARCH", poss + "?volatile"), "total").as_u64(), 1u);   // the refused writes stored nothing
}

// A4: every refusal names the field, the value and the type, whichever path it comes from.
static void test_a_refused_value_names_its_field_value_and_type() {
	Watchdog watchdog("a refused value names its field, value and type", 240s);
	create_typed_index("sv_m_int", "integer");
	create_typed_index("sv_m_pos", "positive");
	const std::string ints = "/sv_m_int/";
	const std::string poss = "/sv_m_pos/";
	const auto search = [](const std::string& path, const std::string& query) { return call("SEARCH", path + "?volatile", R"({"_query":)" + query + "}"); };
	check_refused(restore_line(ints, R"({"_id":1.5,"n":"x"})"), "_id", "1.5", "integer");
	check_refused(restore_line(poss, R"({"_id":-1,"n":"x"})"), "_id", "-1", "positive");
	check_refused(restore_line(ints, R"({"_id":"abc","n":"x"})"), "_id", "abc", "integer");
	check_refused(call("PUT", ints + "1?commit", R"({"i":1.5})"), "i", "1.5", "integer");
	check_refused(call("PUT", ints + "1?commit", R"({"i":"abc"})"), "i", "abc", "integer");
	check_refused(call("PUT", ints + "1?commit", R"({"p":-1})"), "p", "-1", "positive");
	check_refused(call("PUT", ints + "1?commit", R"({"i":18446744073709551616})"), "i", "18446744073709552000", "integer");
	check_refused(call("PUT", ints + "1?commit", R"({"p":{"_positive":-1}})"), "p", "-1", "positive");
	check_refused(search(ints, R"({"_id":1.5})"), "_id", "1.5", "integer");
	check_refused(search(poss, R"({"_id":-1})"), "_id", "-1", "positive");
	check_refused(search(ints, R"({"i":"abc"})"), "i", "abc", "integer");
	check_refused(search(ints, R"({"i":{"_in":{"_range":{"_from":1.5}}}})"), "i", "1.5", "integer");
	check_refused(search(ints, R"({"p":{"_positive":-1}})"), "p", "-1", "positive");
	check_refused(call("SEARCH", ints + "?volatile&q=p:-1"), "p", "-1", "positive");
	check_refused(call("SEARCH", ints + "?volatile&q=i:1.5..20"), "i", "1.5", "integer");
	check_refused(call("SEARCH", poss + "?volatile&q=_id:-1"), "_id", "-1", "positive");
}


// Serialize::exact refuses `value` (JSON) as `type`, naming the field.
static void check_exact_refuses(FieldType type, const char* value) {
	std::string message;
	try {
		const auto got = Serialize::exact("f", type, json_value(value));
		std::fprintf(stderr, "  %s as %s is taken as %s\n", value, enum_name(type).data(), got.to_string().c_str());
	} catch (const ClientError& exc) {
		message = exc.get_message();
	}
	CHECK(message.find("'f'") != std::string::npos);
}

// From 2^53 on, an integral double need not be the integer sent (9007199254740993.5 reads as 9007199254740994):
// integer and positive types refuse such a float, as a number or as text; text spelling an integer stays exact.
static void test_a_float_from_two_to_the_53_is_no_exact_integer() {
	Watchdog watchdog("a float from 2^53 is no exact integer", 240s);
	for (const auto type : {FieldType::integer, FieldType::positive}) {
		for (const auto* value : {"9007199254740993.5", "\"9007199254740993.5\"", "\"9007199254740993.0\"", "9007199254740992.0", "1e300"}) {
			check_exact_refuses(type, value);
		}
	}
	check_exact_refuses(FieldType::integer, "-9007199254740992.0");
	CHECK_EQ(Serialize::exact("f", FieldType::integer, json_value("9007199254740991.0")).to_string(), "9007199254740991");
	CHECK_EQ(Serialize::exact("f", FieldType::integer, json_value("-9007199254740991.0")).to_string(), "-9007199254740991");
	CHECK_EQ(Serialize::exact("f", FieldType::integer, json_value("\"9007199254740993\"")).to_string(), "9007199254740993");
	CHECK_EQ(Serialize::exact("f", FieldType::positive, json_value("\"18446744073709551615\"")).to_string(), "18446744073709551615");

	create_typed_index("sv_b2_int", "integer");
	const std::string ints = "/sv_b2_int/";
	const auto search = [&](const std::string& query) { return call("SEARCH", ints + "?volatile", R"({"_query":)" + query + "}"); };
	check_refused(call("PUT", ints + "1?commit", R"({"i":9007199254740993.5})"), "i", "900719925474099", "integer");
	check_refused(call("PUT", ints + "1?commit", R"({"i":"9007199254740993.0"})"), "i", "9007199254740993.0", "integer");
	check_refused(call("PUT", ints + "1?commit", R"({"p":"9007199254740993.5"})"), "p", "9007199254740993.5", "positive");
	check_refused(restore_line(ints, R"({"_id":9007199254740993.5,"n":"x"})"), "_id", "900719925474099", "integer");
	CHECK_EQ(field_of(call("SEARCH", ints + "?volatile"), "total").as_u64(), 0u);   // nothing refused was stored
	CHECK_EQ(call("PUT", ints + "2?commit", R"({"n":"big","i":"9007199254740993"})").status, 204);
	check_refused(search(R"({"i":9007199254740993.5})"), "i", "900719925474099", "integer");
	check_refused(search(R"({"_id":9007199254740993.5})"), "_id", "900719925474099", "integer");
	check_refused(search(R"({"i":{"_in":{"_range":{"_from":9007199254740993.5}}}})"), "i", "900719925474099", "integer");
	check_refused(call("SEARCH", ints + "?volatile&q=i:9007199254740993.5"), "i", "9007199254740993.5", "integer");
	CHECK(hits_of(search(R"({"i":9007199254740993})")) == std::vector<std::string>{"big"});
	CHECK(hits_of(search(R"({"i":"9007199254740993"})")) == std::vector<std::string>{"big"});
	CHECK(hits_of(search(R"({"i":9007199254740992})")).empty());
}

// Numeric text with white space at either end is no number: strto* skip leading space, so " -18446744073709551615"
// passed a sign check and wrapped to 1, and {"_positive": " -5"} to 2^64-5.
static void test_numeric_text_with_white_space_is_no_number() {
	Watchdog watchdog("numeric text with white space is no number", 240s);
	for (const auto* value : {"\" -18446744073709551615\"", "\" -9223372036854775809\"", "\" 12\"", "\"12 \"", "\"\\t12\""}) {
		check_exact_refuses(FieldType::integer, value);
	}
	for (const auto* value : {"\" -1\"", "\" -18446744073709551615\"", "\" 5\"", "{\"_positive\":\" -5\"}"}) {
		check_exact_refuses(FieldType::positive, value);
	}
	check_exact_refuses(FieldType::floating, "\" 1.5\"");
	const auto cast_refuses = [](const char* what, auto cast) {
		try {
			const auto got = cast();
			std::fprintf(stderr, "  %s casts to %s\n", what, std::to_string(got).c_str());
			CHECK(false);
		} catch (const ClientError&) {
		}
	};
	cast_refuses("positive \" -5\"", [] { return Cast::positive(MsgPack(" -5")); });
	cast_refuses("positive \" -18446744073709551615\"", [] { return Cast::positive(MsgPack(" -18446744073709551615")); });
	cast_refuses("positive \"5 \"", [] { return Cast::positive(MsgPack("5 ")); });
	cast_refuses("integer \" -5\"", [] { return Cast::integer(MsgPack(" -5")); });
	cast_refuses("floating \" 1.5\"", [] { return Cast::floating(MsgPack(" 1.5")); });
	CHECK_EQ(Cast::positive(MsgPack("5")), 5u);
	CHECK_EQ(Cast::integer(MsgPack("-5")), -5);

	create_typed_index("sv_b3_int", "integer");
	const std::string ints = "/sv_b3_int/";
	check_refused(call("PUT", ints + "1?commit", R"({"i":" -18446744073709551615"})"), "i", "-18446744073709551615", "integer");
	check_refused(call("PUT", ints + "1?commit", R"({"i":" -9223372036854775809"})"), "i", "-9223372036854775809", "integer");
	check_refused(call("PUT", ints + "1?commit", R"({"p":" -5"})"), "p", "-5", "positive");
	check_refused(call("PUT", ints + "1?commit", R"({"p":{"_positive":" -5"}})"), "p", "_positive", "positive");
	CHECK_EQ(field_of(call("SEARCH", ints + "?volatile"), "total").as_u64(), 0u);   // nothing refused was stored
	const auto search = [&](const std::string& query) { return call("SEARCH", ints + "?volatile", R"({"_query":)" + query + "}"); };
	check_refused(search(R"({"i":" -18446744073709551615"})"), "i", "-18446744073709551615", "integer");
	check_refused(search(R"({"p":{"_positive":" -5"}})"), "p", "_positive", "positive");
	check_refused(search(R"({"i":{"_in":{"_range":{"_from":" 1"}}}})"), "i", " 1", "integer");
}


// A4, B35 (a): a node with more indexes than --max-search-indexes answers a narrow wildcard from the root's records
// of its prefix, and an index made over HTTP is recorded, so the next pattern lists it.
static void test_a_node_over_the_cap_answers_a_wildcard() {
	Watchdog watchdog("a node over the cap answers a wildcard", 120s);
	for (int i = 0; i < 30; ++i) {
		CHECK(success(call("PUT", "/over_cap/i" + std::to_string(100 + i) + "/1?commit", R"({"n":1})")));
	}
	const auto saved = opts.max_search_indexes;
	opts.max_search_indexes = 20;
	auto reply = call("COUNT", "/over_cap/i10*/?q=n:1");
	CHECK_EQ(reply.status, 200);
	CHECK_EQ(field_of(reply, "total").as_u64(), 10u);
	CHECK(success(call("PUT", "/over_cap/i10x/1?commit", R"({"n":1})")));
	reply = call("COUNT", "/over_cap/i10*/?q=n:1");
	CHECK_EQ(reply.status, 200);
	CHECK_EQ(field_of(reply, "total").as_u64(), 11u);
	CHECK_EQ(call("COUNT", "/_all/?q=n:1").status, 400);   // the cap on the names a search reads stays
	opts.max_search_indexes = saved;
}

// READY means the listener accepts: the first connection after READY, made once, is not refused. Run first, right
// after the process's node becomes ready.
static void test_a_ready_node_accepts_its_first_connection() {
	const int fd = test_utils::connect_to(node_port.port());
	CHECK_GE(fd, 0);
	if (fd >= 0) {
		::close(fd);
	}
}

int main(int argc, char** argv) {
	const std::string filter = argc > 1 ? argv[1] : "";
	auto wanted = [&](const char* name) { return filter.empty() || std::string(name).find(filter) != std::string::npos; };

	// First, while this process has no threads: each child forks from a clean process.
	struct Forked {
		const char* name;
		void (*fn)();
	};
	const Forked forked[] = {
		{"test_a_node_on_a_taken_port_ends_the_process", test_a_node_on_a_taken_port_ends_the_process},
		{"test_a_shutdown_abandons_what_it_cannot_finish_within_its_bound", test_a_shutdown_abandons_what_it_cannot_finish_within_its_bound},
		{"test_the_stop_runs_in_its_stated_order", test_the_stop_runs_in_its_stated_order},
		{"test_a_registry_that_cannot_close_ends_the_stop_at_the_bound", test_a_registry_that_cannot_close_ends_the_stop_at_the_bound},
		{"test_the_http_grace_follows_the_time_left_in_the_budget", test_the_http_grace_follows_the_time_left_in_the_budget},
		{"test_the_stop_bounds_follow_the_lifecycle_table", test_the_stop_bounds_follow_the_lifecycle_table},
		{"test_a_chore_running_into_unbinds_reserve_is_waited_for", test_a_chore_running_into_unbinds_reserve_is_waited_for},
		{"test_a_chore_running_past_the_bound_abandons_the_stop", test_a_chore_running_past_the_bound_abandons_the_stop},
		{"test_an_autocommit_during_the_shutdown_drain_runs_on_the_control_loop", test_an_autocommit_during_the_shutdown_drain_runs_on_the_control_loop},
		{"test_a_write_waiting_for_its_turn_is_let_finish_while_the_budget_has_time", test_a_write_waiting_for_its_turn_is_let_finish_while_the_budget_has_time},
		{"test_a_write_whose_turn_comes_after_its_deadline_answers_503_during_a_stop", test_a_write_whose_turn_comes_after_its_deadline_answers_503_during_a_stop},
		{"test_a_second_signal_ends_the_shutdowns_wait", test_a_second_signal_ends_the_shutdowns_wait},
		{"test_a_put_whose_client_half_closes_completes_durably", test_a_put_whose_client_half_closes_completes_durably},
		{"test_a_half_closed_commit_of_a_list_commits_durably", test_a_half_closed_commit_of_a_list_commits_durably},
		{"test_a_kill_during_create_leaves_the_records_consistent", test_a_kill_during_create_leaves_the_records_consistent},
		{"test_a_kill_at_each_create_step_is_resumed_by_its_retry", test_a_kill_at_each_create_step_is_resumed_by_its_retry},
		{"test_a_kill_during_registration_registers_every_index_after_the_restart", test_a_kill_during_registration_registers_every_index_after_the_restart},
	};
	for (const auto& f : forked) {
		if (std::getenv("SKIP_FORKED") != nullptr || !wanted(f.name)) {
			continue;
		}
		const int before = testh::failures;
		f.fn();
		std::fprintf(stderr, "%s %s\n", testh::failures == before ? "ok  " : "FAIL", f.name);
	}

	if (std::getenv("NODE_LOG") != nullptr) {
		Logging::handlers.push_back(std::make_unique<StderrLogger>());
	}
	RunningNode node;
	if (!node.ready()) {
		std::fprintf(stderr, "FAIL: the node did not become ready\n");
		return 1;
	}
	struct Case {
		const char* name;
		void (*fn)();
	};
	const Case cases[] = {
		{"test_a_ready_node_accepts_its_first_connection", test_a_ready_node_accepts_its_first_connection},
		{"test_a_claim_between_flight_end_and_store_is_served_by_the_publication", test_a_claim_between_flight_end_and_store_is_served_by_the_publication},
		{"test_concurrent_first_uses_of_a_schema_load_it_once", test_concurrent_first_uses_of_a_schema_load_it_once},
		{"test_a_call_paused_before_claiming_the_foreign_load_loads_nothing", test_a_call_paused_before_claiming_the_foreign_load_loads_nothing},
		{"test_a_call_paused_before_claiming_the_metadata_load_loads_nothing", test_a_call_paused_before_claiming_the_metadata_load_loads_nothing},
		{"test_concurrent_first_uses_of_index_settings_load_them_once", test_concurrent_first_uses_of_index_settings_load_them_once},
		{"test_a_call_paused_before_claiming_the_settings_load_loads_nothing", test_a_call_paused_before_claiming_the_settings_load_loads_nothing},
		{"test_a_first_use_of_index_settings_leaves_the_load_by_its_bound", test_a_first_use_of_index_settings_leaves_the_load_by_its_bound},
		{"test_a_settings_reload_past_its_bound_answers_busy", test_a_settings_reload_past_its_bound_answers_busy},
		{"test_a_settings_save_past_its_bound_answers_busy_and_lands", test_a_settings_save_past_its_bound_answers_busy_and_lands},
		{"test_a_cached_schema_is_not_loaded_again", test_a_cached_schema_is_not_loaded_again},
		{"test_a_cluster_schema_change_replaces_the_record_not_the_shards", test_a_cluster_schema_change_replaces_the_record_not_the_shards},
		{"test_concurrent_cluster_schema_changes_both_land", test_concurrent_cluster_schema_changes_both_land},
		{"test_a_recreated_index_reads_its_new_schema", test_a_recreated_index_reads_its_new_schema},
		{"test_a_cluster_schema_change_read_before_the_record_moved_merges_again", test_a_cluster_schema_change_read_before_the_record_moved_merges_again},
		{"test_a_cluster_write_adding_no_field_replaces_nothing", test_a_cluster_write_adding_no_field_replaces_nothing},
		{"test_a_cluster_schema_put_keeps_the_records_other_fields", test_a_cluster_schema_put_keeps_the_records_other_fields},
		{"test_a_stale_shard_count_is_rewritten_from_the_record", test_a_stale_shard_count_is_rewritten_from_the_record},
		{"test_a_read_names_the_shards_its_paths_parse_to", test_a_read_names_the_shards_its_paths_parse_to},
		{"test_a_read_follows_a_shard_count_change", test_a_read_follows_a_shard_count_change},
		{"test_metadata_attributes_hold_the_changed_schema", test_metadata_attributes_hold_the_changed_schema},
		{"test_the_housekeeping_ticks_on_the_control_loop", test_the_housekeeping_ticks_on_the_control_loop},
		{"test_the_control_loop_is_free_during_a_slow_commit", test_the_control_loop_is_free_during_a_slow_commit},
		{"test_the_control_loop_is_free_during_a_schema_load", test_the_control_loop_is_free_during_a_schema_load},
		{"test_the_control_loop_is_free_during_a_settings_load", test_the_control_loop_is_free_during_a_settings_load},
		{"test_a_search_batch_skips_a_missing_index", test_a_search_batch_skips_a_missing_index},
		{"test_a_search_batch_pins_its_indexes_together", test_a_search_batch_pins_its_indexes_together},
		{"test_a_write_to_a_missing_index_is_not_found", test_a_write_to_a_missing_index_is_not_found},
		{"test_a_search_batch_pins_a_repeated_index_once", test_a_search_batch_pins_a_repeated_index_once},
		{"test_a_cancelled_request_stops_waiting_for_its_index", test_a_cancelled_request_stops_waiting_for_its_index},
		{"test_a_cancelled_search_stops_waiting_for_its_index", test_a_cancelled_search_stops_waiting_for_its_index},
		{"test_a_wide_batch_counts_a_repeated_index_once", test_a_wide_batch_counts_a_repeated_index_once},
		{"test_a_cancelled_wide_search_gives_its_count_back", test_a_cancelled_wide_search_gives_its_count_back},
		{"test_a_busy_autocommit_comes_back_for_its_write", test_a_busy_autocommit_comes_back_for_its_write},
		{"test_document_ids_are_themselves", test_document_ids_are_themselves},
		{"test_a_version_is_a_precondition_of_every_write", test_a_version_is_a_precondition_of_every_write},
		{"test_writers_expecting_one_version_apply_once", test_writers_expecting_one_version_apply_once},
		{"test_a_versioned_delete_checks_the_document_its_key_names", test_a_versioned_delete_checks_the_document_its_key_names},
		{"test_versioned_writers_match_a_sequential_model", test_versioned_writers_match_a_sequential_model},
		{"test_a_restore_into_shards_writes_a_few_segments", test_a_restore_into_shards_writes_a_few_segments},
		{"test_an_existing_id_written_again_lands_on_its_shard", test_an_existing_id_written_again_lands_on_its_shard},
		{"test_a_replace_that_must_exist_writes_only_where_the_key_is", test_a_replace_that_must_exist_writes_only_where_the_key_is},
		{"test_a_stale_write_does_not_put_an_id_on_two_shards", test_a_stale_write_does_not_put_an_id_on_two_shards},
		{"test_a_replace_by_term_of_an_id_erased_since_its_lookup_places_it_afresh", test_a_replace_by_term_of_an_id_erased_since_its_lookup_places_it_afresh},
		{"test_a_patch_of_an_id_erased_since_its_read_patches_the_new_document", test_a_patch_of_an_id_erased_since_its_read_patches_the_new_document},
		{"test_new_numeric_ids_spread_over_the_shards_while_buffered", test_new_numeric_ids_spread_over_the_shards_while_buffered},
		{"test_far_ids_keep_the_docids_dense", test_far_ids_keep_the_docids_dense},
		{"test_new_numeric_ids_keep_their_stride_across_a_reopen", test_new_numeric_ids_keep_their_stride_across_a_reopen},
		{"test_a_lookup_by_id_reads_one_shard", test_a_lookup_by_id_reads_one_shard},
		{"test_ids_that_shared_a_key_are_separate_documents", test_ids_that_shared_a_key_are_separate_documents},
		{"test_new_numeric_ids_pass_two_to_the_thirty_two", test_new_numeric_ids_pass_two_to_the_thirty_two},
		{"test_ids_route_by_bucket", test_ids_route_by_bucket},
		{"test_a_dump_and_restore_keeps_every_id", test_a_dump_and_restore_keeps_every_id},
		{"test_a_search_whose_client_leaves_frees_its_reactor_and_is_counted", test_a_search_whose_client_leaves_frees_its_reactor_and_is_counted},
		{"test_a_count_whose_client_half_closes_is_answered", test_a_count_whose_client_half_closes_is_answered},
		{"test_a_search_whose_client_leaves_in_its_first_schema_load_is_cancelled", test_a_search_whose_client_leaves_in_its_first_schema_load_is_cancelled},
		{"test_the_admission_peaks_rise_under_load", test_the_admission_peaks_rise_under_load},
		{"test_ack_quorum_answers_once_applied", test_ack_quorum_answers_once_applied},
		{"test_ack_none_answers_at_placement_and_linearizable_reads_wait_for_it", test_ack_none_answers_at_placement_and_linearizable_reads_wait_for_it},
		{"test_refresh_levels_and_commit", test_refresh_levels_and_commit},
		{"test_a_restore_at_ack_none_reports_no_versions", test_a_restore_at_ack_none_reports_no_versions},
		{"test_head_has_no_body_and_options_lists_the_routed_verbs", test_head_has_no_body_and_options_lists_the_routed_verbs},
		{"test_a_new_index_gets_the_replicas_asked_below_and_above_the_default", test_a_new_index_gets_the_replicas_asked_below_and_above_the_default},
		{"test_a_node_over_the_cap_answers_a_wildcard", test_a_node_over_the_cap_answers_a_wildcard},
		{"test_exact_reads_a_value_as_its_type", test_exact_reads_a_value_as_its_type},
		{"test_writes_take_only_exact_values", test_writes_take_only_exact_values},
		{"test_searches_take_only_exact_values", test_searches_take_only_exact_values},
		{"test_a_cast_converts_one_value_and_never_wraps", test_a_cast_converts_one_value_and_never_wraps},
		{"test_a_refused_value_names_its_field_value_and_type", test_a_refused_value_names_its_field_value_and_type},
		{"test_a_float_from_two_to_the_53_is_no_exact_integer", test_a_float_from_two_to_the_53_is_no_exact_integer},
		{"test_numeric_text_with_white_space_is_no_number", test_numeric_text_with_white_space_is_no_number},
	};
	for (const auto& c : cases) {
		if (!wanted(c.name)) {
			continue;
		}
		const int before = testh::failures;
		try {
			c.fn();
		} catch (const engine::Error& error) {
			std::fprintf(stderr, "  FAIL %s: threw engine::Error %s: %s\n", c.name, engine::to_string(error.kind), error.description().c_str());
			++testh::failures;
		} catch (const std::exception& exc) {
			std::fprintf(stderr, "  FAIL %s: threw %s\n", c.name, exc.what());
			++testh::failures;
		}
		std::fprintf(stderr, "%s %s\n", testh::failures == before ? "ok  " : "FAIL", c.name);
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
