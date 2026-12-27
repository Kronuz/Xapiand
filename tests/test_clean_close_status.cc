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

// A status raised during a stop's join is the one the process exits with, and no later signal or status replaces it
// (docs/mechanisms/clean-close.md, (c); design review D1). The node runs in this process; a pin the test holds keeps
// the join in Stop 3 while the status and the signals arrive, through the calls the signal handler makes.

#include "test_harness.h"
#include "utils_node.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <signal.h>
#include <sysexits.h>

#include "database/data.h"
#include "database/flags.h"
#include "database/handler.h"
#include "database/pool.h"
#include "database/utils.h"
#include "endpoint.h"
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "opts.h"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;

namespace fs = std::filesystem;

namespace {

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(5ms);
	}
	return done();
}

// What run() ended with: no value while it runs, 0 when it returned, a status when it threw one.
std::atomic<int> ended{-1};

void
test_a_status_raised_during_the_join_is_the_exit()
{
	const test_utils::ReservedPort port;
	::signal(SIGPIPE, SIG_IGN);
	struct sigaction sa;   // as main() does: a stalled loop's watchdog collects the threads' stacks with SIGUSR2
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART | SA_SIGINFO;
	sa.sa_sigaction = traceback::collect_callstack_sig_handler;
	::sigaction(SIGUSR2, &sa, nullptr);
	const auto root = fs::current_path() / "clean_close_status_data";
	fs::remove_all(root);
	fs::create_directories(root / ".xapiand");
	fs::current_path(root);
	Endpoint::cwd = root.string() + "/";
	std::vector<std::string> args = {"xapiand", "--port", std::to_string(port.port()), "--name", "statusnode", "-D", root.string(), "--shards", "1", "--processors", "1"};
	std::vector<char*> argv;
	for (auto& arg : args) {
		argv.push_back(arg.data());
	}
	opts = parseOptions(static_cast<int>(argv.size()), argv.data());
	XapiandManager::make();
	std::thread node([] {
		try {
			XapiandManager::manager()->run();
			ended = 0;
		} catch (const SystemExit& exc) {
			ended = exc.code;
		}
	});
	const bool ready = eventually([] { return ended.load() != -1 || XapiandManager::get_state() == XapiandManager::State::READY; }, 30s) &&
		ended.load() == -1;
	CHECK(ready);
	auto manager = XapiandManager::manager();
	if (ready) {
		const auto endpoints = engine::sync_wait(XapiandManager::resolve_index_endpoints(Endpoint("held"), cluster::unrequested, true));
		{
			DatabaseHandler handler(endpoints, cluster::unrequested, DB_WRITABLE | DB_CREATE_OR_OPEN);
			engine::sync_wait(handler.index(MsgPack("1"), UNKNOWN_REVISION, true, MsgPack({{"n", 1}}), true, json_type));
		}
		std::optional<IndexPin> pin(engine::sync_wait(manager->database_pool->pin(Endpoint(endpoints[0].path), DB_OPEN, cluster::unrequested)));
		CHECK(static_cast<bool>(*pin));

		// A SIGTERM's stop: its loop ends, and its join waits in Stop 3 for the pin.
		manager->signal_sig(SIGTERM);
		CHECK_EQ(manager->atom_sig.load(), SIGTERM);
		CHECK(eventually([&] { return manager->database_pool->finishing(); }, 30s));
		CHECK_EQ(ended.load(), -1);

		// A status raised during the join replaces the pending stop signal.
		sig_exit(-EX_UNAVAILABLE);
		CHECK_EQ(manager->atom_sig.load(), -EX_UNAVAILABLE);
		// No later signal or status replaces it (a SIGTERM here would abandon Stop 3: the second signal).
		manager->signal_sig(SIGUSR1);
		CHECK_EQ(manager->atom_sig.load(), -EX_UNAVAILABLE);
		sig_exit(-EX_CONFIG);
		CHECK_EQ(manager->atom_sig.load(), -EX_UNAVAILABLE);
		CHECK_EQ(ended.load(), -1);

		pin.reset();   // Stop 3 ends; run() reads the status after the join
	} else {
		const auto now = static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
		manager->shutdown(now, now);
	}
	node.join();
	if (ready) {
		CHECK_EQ(ended.load(), EX_UNAVAILABLE);
	}
	manager.reset();
	XapiandManager::reset();
}

}  // namespace

int
main()
{
	test_a_status_raised_during_the_join_is_the_exit();
	if (testh::failures != 0) {
		std::fprintf(stderr, "FAIL: %d of %d checks failed\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
