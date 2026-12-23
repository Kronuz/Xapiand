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

// A RESTORE slice's turn (docs/perf/indexing-restructure.md, indexing-throughput T2 and T3). T2: the turn runs
// ensure_ready() once and compares the group's term once before it proposes, so its writes take no leadership() hop
// of their own; a term that moved fails the slice's writes unproposed. T3: the slice's writes encode in parallel
// chores after the ordering pass; the batched writes are the bytes the encode in prepare makes, and a write whose encode
// fails, or whose chore failed, fails alone with its id left a gap. The node runs in this process.
//
//   xapiand_test_indexing_restructure_turn [FILTER]   runs the tests whose name holds FILTER
//   XAPIAND_IR_LOGS, XAPIAND_IR_WIKI                  the speed-floor corpora: their first 2,000 lines join "entries"

#include "test_harness.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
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
#include "repr.hh"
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

// ---- T3: the parallel encode.

bool put_index(const std::string& index, const std::string& schema) {
	std::string reply;
	const std::string body = R"({"_settings":{"number_of_shards":1,"number_of_replicas":0})" + (schema.empty() ? std::string() : R"(,"_schema":)" + schema) + "}";
	const auto status = http_call("PUT", "/" + index + "/", {body}, "application/json", &reply);
	if (status < 200 || status >= 300) {
		std::fprintf(stderr, "  PUT /%s/ answered %d: %s\n", index.c_str(), status, reply.c_str());
	}
	return status >= 200 && status < 300;
}

constexpr const char* POSITIVE_IDS = R"({"_type":"object","_id":{"_type":"positive"}})";

// The integer after `"name":` in `text`, or -1.
long field_of(const std::string& text, const std::string& name) {
	const auto at = text.find("\"" + name + "\"");
	const auto digit = at == std::string::npos ? at : text.find_first_of("-0123456789", at + name.size() + 2);
	return digit == std::string::npos ? -1 : std::strtol(text.c_str() + digit, nullptr, 10);
}

// One way to encode: the chores at most, and finalise in prepare (as before T3) or after it.
struct Arm {
	const char* name;
	unsigned chores;
	bool in_prepare;
	bool speculate;
};
constexpr Arm ARMS[] = {{"in prepare", 1, true, false}, {"deferred, 1 chore", 1, false, false}, {"deferred, 4 chores", 4, false, false},
	{"speculated, 4 chores", 4, false, true}};

// The writes the RESTOREs of `bodies` batch into a new index named `index`, under `arm`, each encoded alone with its
// docid cleared: the entries' bounds and docids follow the slices' timing, not the encode.
std::vector<std::string> entries_of(const Arm& arm, const std::string& index, const std::string& schema, const std::vector<std::string>& bodies) {
	CHECK_TRUE(put_index(index, schema));
	ShardEndpoint::encode_chores = arm.chores;
	ShardEndpoint::seam_finalise_in_prepare = arm.in_prepare;
	ShardEndpoint::speculate = arm.speculate;
	{
		std::lock_guard<std::mutex> lk(ShardEndpoint::seam_tap_mtx);
		ShardEndpoint::seam_tapped.clear();
	}
	ShardEndpoint::seam_tap = true;
	std::string reply;
	for (const auto& body : bodies) {
		const auto status = restore(index, body, &reply);
		CHECK_EQ(status, 200);
		if (status != 200) {
			std::fprintf(stderr, "  RESTORE answered %d: %.300s\n", status, reply.c_str());
		}
	}
	ShardEndpoint::seam_tap = false;
	ShardEndpoint::encode_chores = 4;
	ShardEndpoint::seam_finalise_in_prepare = false;
	ShardEndpoint::speculate = true;
	std::lock_guard<std::mutex> lk(ShardEndpoint::seam_tap_mtx);
	return std::exchange(ShardEndpoint::seam_tapped, {});
}

// Each arm's writes are the in-prepare arm's, byte for byte.
void check_arms(const std::string& name, const std::string& schema, const std::vector<std::string>& bodies) {
	std::vector<std::string> first;
	for (std::size_t a = 0; a < std::size(ARMS); ++a) {
		auto entries = entries_of(ARMS[a], "turnid" + name + std::to_string(a), schema, bodies);
		std::size_t bytes = 0;
		for (const auto& entry : entries) {
			bytes += entry.size();
		}
		std::fprintf(stderr, "  %s, %s: %zu writes, %zu bytes\n", name.c_str(), ARMS[a].name, entries.size(), bytes);
		CHECK_FALSE(entries.empty());
		if (a == 0) {
			first = std::move(entries);
			continue;
		}
		CHECK_EQ(entries.size(), first.size());
		std::size_t differ = 0;
		for (std::size_t i = 0; i < std::min(entries.size(), first.size()); ++i) {
			if (entries[i] != first[i]) {
				if (differ++ == 0) {
					std::size_t at = 0;
					while (at < std::min(entries[i].size(), first[i].size()) && entries[i][at] == first[i][at]) {
						++at;
					}
					const auto from = at < 40 ? 0 : at - 40;
					std::fprintf(stderr, "  write %zu differs at byte %zu of %zu/%zu:\n    %s\n    %s\n", i, at, first[i].size(), entries[i].size(),
						repr(first[i].substr(from, 120)).c_str(), repr(entries[i].substr(from, 120)).c_str());
				}
			}
		}
		CHECK_EQ(differ, std::size_t{0});
	}
}

// The first `n` lines of a corpus, each with `_id` "c<line>" set last, in RESTOREs of `per` lines.
std::vector<std::string> corpus_bodies(const std::string& path, std::size_t n, std::size_t per) {
	std::vector<std::string> bodies;
	std::ifstream in(path);
	if (!in) {
		std::fprintf(stderr, "  FAIL: cannot read %s\n", path.c_str());
		++testh::failures;
		return bodies;
	}
	std::string line;
	std::size_t i = 0;
	while (i < n && std::getline(in, line)) {
		const auto end = line.find_last_of('}');
		if (end == std::string::npos) {
			continue;
		}
		if (i % per == 0) {
			bodies.emplace_back();
		}
		bodies.back() += line.substr(0, end) + ",\"_id\":\"c" + std::to_string(i) + "\"}\n";
		++i;
	}
	return bodies;
}

// A new key written twice in one RESTORE: prepare decides version 1 for both, as without the speculation; the second
// lands at 2.
constexpr const char* NEW_TWICE = "{\"_id\": \"e1\", \"level\": \"warn\", \"n\": -1}\n{\"_id\": \"e1\", \"level\": \"error\", \"n\": -2}\n";

// The batched writes are the same bytes whether the records finalise in prepare, in one deferred chore, in four, or
// before the turn: string ids, replaces of existing keys (speculated misses), a key repeated in one RESTORE, an old
// one and a new one; new numeric ids with explicit ones among them; the speed-floor corpora when named.
void test_the_entries_are_identical_across_encodes() {
	std::string replaced = ndjson(100, 300);
	replaced += "{\"_id\": \"d5\", \"level\": \"warn\", \"n\": -5}\n{\"_id\": \"d5\", \"level\": \"error\", \"n\": -6}\n";
	replaced += NEW_TWICE;
	check_arms("keys", "", {ndjson(0, 300), replaced});
	std::string numeric;
	for (int i = 0; i < 300; ++i) {
		numeric += i % 50 == 7 ? "{\"_id\": " + std::to_string(1000 + i) + ", \"n\": " + std::to_string(i) + "}\n" : "{\"n\": " + std::to_string(i) + "}\n";
	}
	check_arms("numeric", POSITIVE_IDS, {numeric, numeric});
	for (const auto& [name, env] : {std::pair{"logs", "XAPIAND_IR_LOGS"}, std::pair{"wiki", "XAPIAND_IR_WIKI"}}) {
		if (const char* path = std::getenv(env); path != nullptr && *path != '\0') {
			check_arms(name, "", corpus_bodies(path, 2000, 1000));
		}
	}
}

// `n` documents with no id, numbered from `first`: the shard issues each a new numeric id.
std::string unnamed(int first, int n) {
	std::string body;
	for (int i = first; i < first + n; ++i) {
		body += "{\"n\": " + std::to_string(i) + "}\n";
	}
	return body;
}

std::pair<std::uint64_t, std::uint64_t> speculated() {
	return {ShardEndpoint::speculated_hits.load(), ShardEndpoint::speculated_misses.load()};
}

// New documents keep their speculation and replaces of existing keys redo it; issued ids are never speculated, nor
// anything with speculation off.
void test_the_turn_keeps_a_speculation_only_at_version_one() {
	std::string reply;
	auto [hits, misses] = speculated();
	CHECK_EQ(restore("turnguess", ndjson(0, 300), &reply), 200);
	CHECK_EQ(speculated().first - hits, std::uint64_t{300});
	CHECK_EQ(speculated().second - misses, std::uint64_t{0});
	std::tie(hits, misses) = speculated();
	CHECK_EQ(restore("turnguess", ndjson(100, 300) + NEW_TWICE, &reply), 200);   // 200 replaces, 100 new, e1 twice
	CHECK_EQ(speculated().first - hits, std::uint64_t{102});
	CHECK_EQ(speculated().second - misses, std::uint64_t{200});
	CHECK_TRUE(http_call("GET", "/turnguess/e1", {}, "", &reply) == 200 && field_of(reply, "_version") == 2L && field_of(reply, "n") == -2L);
	CHECK_TRUE(put_index("turnguessid", POSITIVE_IDS));
	std::tie(hits, misses) = speculated();
	CHECK_EQ(restore("turnguessid", unnamed(0, 100), &reply), 200);
	CHECK_EQ(speculated().first - hits, std::uint64_t{0});
	CHECK_EQ(speculated().second - misses, std::uint64_t{0});
	ShardEndpoint::speculate = false;
	CHECK_EQ(restore("turnguess", ndjson(1000, 100), &reply), 200);
	ShardEndpoint::speculate = true;
	CHECK_EQ(speculated().first - hits, std::uint64_t{0});
	CHECK_EQ(count_of("turnguess"), 501L);
}

// A RESTORE of `n` unnamed documents fails `failed` of them through a seam; a second one of 20 lands above every id
// the first issued. Every id holds one document written once: none is reused.
void check_failed_writes(const std::string& index, int n, int failed, const std::string& seam_text, std::atomic<int>& seam, int at) {
	CHECK_TRUE(put_index(index, POSITIVE_IDS));
	std::string reply;
	seam = at;
	restore(index, unnamed(0, n), &reply);
	CHECK_EQ(seam.load(), -1);   // the seam fired
	const auto reported = reply.find(seam_text) != std::string::npos;
	CHECK_TRUE(reported);   // the slice reports the failure
	if (!reported) {
		std::fprintf(stderr, "  RESTORE answered: %.400s\n", reply.c_str());
	}
	seam = -1;
	CHECK_EQ(count_of(index), long{n - failed});
	CHECK_EQ(restore(index, unnamed(n, 20), &reply), 200);
	CHECK_EQ(count_of(index), long{n - failed + 20});
	std::set<long> numbers;
	int first_present = 0;
	long lowest_second = -1;
	for (int id = 1; id <= n + 40; ++id) {
		if (http_call("GET", "/" + index + "/" + std::to_string(id), {}, "", &reply) != 200) {
			continue;
		}
		const auto number = field_of(reply, "n");
		CHECK_EQ(field_of(reply, "_version"), 1L);   // written once
		CHECK_TRUE(numbers.insert(number).second);    // one document per id
		if (number < n) {
			++first_present;
		} else if (lowest_second < 0) {
			lowest_second = id;
		}
	}
	CHECK_EQ(first_present, n - failed);
	CHECK_GT(lowest_second, long{n});   // the second RESTORE's ids lie above every id the first issued
	CHECK_EQ(numbers.size(), static_cast<std::size_t>(n - failed + 20));
}

// A deferred write whose encode throws fails alone; its id stays a gap.
void test_an_encode_that_throws_fails_its_write_alone() {
	check_failed_writes("turnthrow", 10, 1, "Test seam: a deferred write", ShardEndpoint::seam_encode_throws_at, 4);
}

// An encode chore that fails as a cancelled one does (teardown's cancel_all) fails its run of writes alone; their
// ids stay a gap.
void test_a_failed_encode_chore_fails_its_run_alone() {
	ShardEndpoint::encode_chores = 4;
	check_failed_writes("turncancel", 200, 50, "task cancelled", ShardEndpoint::seam_encode_chore_fails, 1);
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
	if (std::string("entries").find(filter) != std::string::npos || filter.empty()) {
		std::fprintf(stderr, "entries\n");
		test_the_entries_are_identical_across_encodes();
	}
	if (std::string("guess").find(filter) != std::string::npos || filter.empty()) {
		std::fprintf(stderr, "guess\n");
		test_the_turn_keeps_a_speculation_only_at_version_one();
	}
	if (std::string("throws").find(filter) != std::string::npos || filter.empty()) {
		std::fprintf(stderr, "throws\n");
		test_an_encode_that_throws_fails_its_write_alone();
	}
	if (std::string("cancelled").find(filter) != std::string::npos || filter.empty()) {
		std::fprintf(stderr, "cancelled\n");
		test_a_failed_encode_chore_fails_its_run_alone();
	}
	if (testh::failures != 0) {
		std::fprintf(stderr, "%d of %d checks FAILED\n", testh::failures, testh::checks);
		return 1;
	}
	std::printf("OK: %d checks passed\n", testh::checks);
	return 0;
}
