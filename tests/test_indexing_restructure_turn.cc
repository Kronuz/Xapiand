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

// One leadership check per RESTORE slice (docs/perf/indexing-restructure.md, indexing-throughput T2): the slice's
// turn runs ensure_ready() once and compares the group's term once before it proposes, so its writes take no
// leadership() hop of their own; a term that moved fails the slice's writes unproposed. The node runs in this process.
//
//   xapiand_test_indexing_restructure_turn [FILTER]   runs the tests whose name holds FILTER

#include "test_harness.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include "database/pool.h"
#include "endpoint.h"
#include "manager.h"
#include "opts.h"
#include "traceback.h"
#include "xapiand_exception.h"

using namespace std::chrono_literals;

namespace {

// ---- A node in this process.

int free_port() {
	const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_ANY);
	socklen_t len = sizeof(addr);
	if (fd < 0 || ::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
		std::fprintf(stderr, "FAIL: no free port\n");
		std::exit(1);
	}
	::close(fd);
	return ntohs(addr.sin_port);
}

int node_port = 0;

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(5ms);
	}
	return done();
}

class RunningNode {
public:
	RunningNode() {
		::signal(SIGPIPE, SIG_IGN);
		struct sigaction sa;
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = SA_RESTART | SA_SIGINFO;
		sa.sa_sigaction = traceback::collect_callstack_sig_handler;
		::sigaction(SIGUSR2, &sa, nullptr);
		node_port = free_port();
		const auto root = std::filesystem::current_path() / "indexing_restructure_turn_data";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		std::vector<std::string> args = {"xapiand", "--port", std::to_string(node_port), "--name", "restructureturn", "-D", root.string(), "--shards", "1", "--processors", "1"};
		std::vector<char*> argv;
		for (auto& arg : args) {
			argv.push_back(arg.data());
		}
		opts = parseOptions(static_cast<int>(argv.size()), argv.data());
		XapiandManager::make();
		thread_ = std::thread([this] {
			try {
				XapiandManager::manager()->run();
			} catch (const SystemExit&) { }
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

private:
	std::thread thread_;
	bool ready_ = false;
	std::atomic<bool> exited_{false};
};

// One request on a connection of its own, its body sent in `pieces` with a pause between them: the status (0 when
// there is none), and the body into `reply`.
int http_call(const std::string& method, const std::string& path, const std::vector<std::string>& pieces, const std::string& content_type, std::string* reply) {
	int fd = -1;
	for (int attempt = 0; attempt < 100 && fd < 0; ++attempt) {
		fd = ::socket(AF_INET, SOCK_STREAM, 0);
		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_port = htons(static_cast<uint16_t>(node_port));
		::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
		if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
			::close(fd);
			fd = -1;
			std::this_thread::sleep_for(50ms);
		}
	}
	if (fd < 0) {
		return 0;
	}
	timeval timeout{60, 0};
	::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	std::size_t length = 0;
	for (const auto& piece : pieces) {
		length += piece.size();
	}
	const auto send_all = [fd](const std::string& data) {
		for (std::size_t sent = 0; sent < data.size();) {
			const auto n = ::send(fd, data.data() + sent, data.size() - sent, 0);
			if (n <= 0) {
				return;
			}
			sent += static_cast<std::size_t>(n);
		}
	};
	std::string head = method + " " + path + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\nAccept: application/json\r\n";
	if (!content_type.empty()) {
		head += "Content-Type: " + content_type + "\r\nContent-Length: " + std::to_string(length) + "\r\n";
	}
	send_all(head + "\r\n");
	for (std::size_t i = 0; i < pieces.size(); ++i) {
		if (i != 0) {
			std::this_thread::sleep_for(100ms);
		}
		send_all(pieces[i]);
	}
	std::string response;
	char buf[65536];
	ssize_t n;
	while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
		response.append(buf, static_cast<std::size_t>(n));
	}
	::close(fd);
	const auto end = response.find("\r\n\r\n");
	*reply = end == std::string::npos ? std::string() : response.substr(end + 4);
	return response.rfind("HTTP/1.1 ", 0) == 0 && response.size() > 12 ? std::atoi(response.c_str() + 9) : 0;
}

// `n` NDJSON documents with ids `first`..`first + n - 1`.
std::string ndjson(int first, int n) {
	std::string body;
	for (int i = first; i < first + n; ++i) {
		body += "{\"_id\": \"d" + std::to_string(i) + "\", \"level\": \"info\", \"n\": " + std::to_string(i) + "}\n";
	}
	return body;
}

int restore(const std::string& index, const std::string& body, std::string* reply) {
	return http_call("RESTORE", "/" + index + "/?commit", {body}, "application/x-ndjson", reply);
}

// The index's document count, as its COUNT answers it; -1 when the answer holds none.
long count_of(const std::string& index) {
	std::string reply;
	if (http_call("COUNT", "/" + index + "/", {}, "", &reply) != 200) {
		return -1;
	}
	const auto at = reply.find("\"total\"");
	const auto digit = at == std::string::npos ? at : reply.find_first_of("0123456789", at);
	if (digit == std::string::npos) {
		std::fprintf(stderr, "  COUNT answered: %s\n", reply.c_str());
		return -1;
	}
	return std::strtol(reply.c_str() + digit, nullptr, 10);
}

std::uint64_t reads() {
	return ShardEndpoint::leadership_reads.load();
}

// A RESTORE of N documents reads the leadership a constant number of times, not twice per write.
void test_a_slice_checks_leadership_once() {
	std::string reply;
	CHECK_EQ(restore("turnonce", ndjson(0, 1), &reply), 200);   // opens the index and runs its ready point
	constexpr int N = 400;
	const auto before = reads();
	CHECK_EQ(restore("turnonce", ndjson(1, N), &reply), 200);
	const auto taken = reads() - before;
	std::fprintf(stderr, "  leadership reads for %d writes: %llu\n", N, static_cast<unsigned long long>(taken));
	CHECK_GE(taken, std::uint64_t{1});   // the index is a cluster's: the per-turn check runs
	CHECK_LE(taken, std::uint64_t{8});   // a few slices' worth; 2 per write without the per-turn check
	CHECK_EQ(count_of("turnonce"), long{N + 1});
}

// A term that moved before the slice proposes fails its writes, none of them written; the next RESTORE writes.
void test_a_moved_term_fails_the_slice_unwritten() {
	std::string reply;
	CHECK_EQ(restore("turnmoved", ndjson(0, 1), &reply), 200);
	ShardEndpoint::seam_term_moves = true;
	restore("turnmoved", ndjson(1, 20), &reply);
	CHECK_FALSE(ShardEndpoint::seam_term_moves.load());   // the slice compared the term
	CHECK_TRUE(reply.find("changed term during a RESTORE slice") != std::string::npos);
	CHECK_EQ(count_of("turnmoved"), 1L);
	CHECK_EQ(restore("turnmoved", ndjson(1, 20), &reply), 200);
	CHECK_EQ(count_of("turnmoved"), 21L);
}

}  // namespace

int main(int argc, char** argv) {
	const std::string filter = argc > 1 ? argv[1] : "";
	RunningNode node;
	if (!node.ready()) {
		std::fprintf(stderr, "FAIL: the node did not become ready\n");
		return 1;
	}
	if (std::string("once").find(filter) != std::string::npos || filter.empty()) {
		std::fprintf(stderr, "once\n");
		test_a_slice_checks_leadership_once();
	}
	if (std::string("moved").find(filter) != std::string::npos || filter.empty()) {
		std::fprintf(stderr, "moved\n");
		test_a_moved_term_fails_the_slice_unwritten();
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
