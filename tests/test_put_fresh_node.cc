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

// A refused schema offer (another change saved first) is made again until the write's own deadline, then the write
// answers busy (503): never a count of tries (docs/design/shard-group-host/schema-record.md). One case per site that
// offers a schema change: update_schema, write_schema, a PUT's prepare and a RESTORE's accept. The root's records are
// a fake whose replace refuses: each refusal moves the record, as another node's change landing first.

#include "test_harness.h"
#include "utils_node.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include "cluster/bounds.h"
#include "database/flags.h"
#include "database/handler.h"
#include "database/schemas_lru.h"
#include "endpoint.h"
#include "engine/error.h"
#include "engine/sync.h"
#include "manager.h"
#include "msgpack.h"
#include "opts.h"
#include "traceback.h"

using namespace std::chrono_literals;

namespace {

const test_utils::ReservedPort node_port;

constexpr int WRITE = DB_WRITABLE | DB_CREATE_OR_OPEN;
// More refusals than any count of tries the handler ever had (10): only a deadline ends the offers.
constexpr int REFUSALS = 25;

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit = 30s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	return done();
}

const std::shared_ptr<XapiandManager>& manager() {
	return XapiandManager::manager();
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
		const auto root = std::filesystem::current_path() / "put_fresh_node_data";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / ".xapiand");
		std::filesystem::current_path(root);
		Endpoint::cwd = root.string() + "/";
		std::vector<std::string> args = {"xapiand", "--port", std::to_string(node_port.port()), "--name", "putfresh", "-D", root.string(), "--shards", "1", "--processors", "1"};
		std::vector<char*> argv;
		for (auto& arg : args) {
			argv.push_back(arg.data());
		}
		opts = parseOptions(static_cast<int>(argv.size()), argv.data());
		XapiandManager::make();
		thread_ = std::thread([] {
			try {
				XapiandManager::manager()->run();
			} catch (...) {
			}
		});
		ready_ = eventually([] { return XapiandManager::get_state() == XapiandManager::State::READY; });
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
};

// The root's records of the cluster's indexes. While `refusals` is above zero (or `forever`), a replace is refused
// and moves the record a version on, as another node's change saved first.
class RefusingRecords final : public SchemaRecords {
public:
	RefusingRecords() { manager()->schemas->records(this); }
	~RefusingRecords() override { manager()->schemas->records(nullptr); }

	void hold(const std::string& index, std::uint64_t group) {
		std::lock_guard<std::mutex> lk(mtx_);
		Record r;
		r.state = Record::State::present;
		r.group = group;
		r.version = 1;
		held_[index] = r;
	}

	Record at(const std::string& index) {
		std::lock_guard<std::mutex> lk(mtx_);
		return held_.at(index);
	}

	task::task<Record> read(std::string index, bool, std::chrono::steady_clock::time_point) override {
		std::lock_guard<std::mutex> lk(mtx_);
		const auto it = held_.find(index);
		co_return it == held_.end() ? Record{} : it->second;
	}

	task::task<Replaced> replace(std::string index, std::uint64_t group, std::uint64_t version, std::string attributes,
		std::chrono::steady_clock::time_point) override {
		std::lock_guard<std::mutex> lk(mtx_);
		++replaces;
		Replaced out;
		auto& r = held_.at(index);
		if (forever || refusals > 0) {
			if (refusals > 0) {
				--refusals;
			}
			++r.version;
			out.outcome = Replaced::Outcome::conflict;
		} else if (r.group != group || r.version != version) {
			out.outcome = Replaced::Outcome::conflict;
		} else {
			out.outcome = Replaced::Outcome::applied;
			++r.version;
			r.attributes = std::move(attributes);
		}
		out.current = r;
		co_return out;
	}

	std::atomic<int> refusals{0};
	std::atomic<bool> forever{false};
	std::atomic<int> replaces{0};

private:
	std::mutex mtx_;
	std::map<std::string, Record> held_;
};

bool names_field(const std::string& attributes, const char* field) {
	return !attributes.empty() && MsgPack::unserialize(attributes).to_string().find(std::string("\"") + field + "\"") != std::string::npos;
}

struct Response {
	int status = 0;
	std::string head, body;
};

// One request on a connection of its own.
Response call(const std::string& method, const std::string& path, const std::string& body, const std::string& type = "application/json") {
	Response out;
	const int fd = test_utils::connect_to(node_port.port());
	if (fd < 0) {
		return out;
	}
	timeval timeout{30, 0};
	::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	const auto request = method + " " + path + " HTTP/1.1\r\nHost: x\r\nConnection: close\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
	::send(fd, request.data(), request.size(), 0);
	std::string response;
	char buf[4096];
	ssize_t n;
	while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
		response.append(buf, static_cast<std::size_t>(n));
	}
	::close(fd);
	if (response.size() > 12) {
		out.status = std::atoi(response.substr(9, 3).c_str());
	}
	const auto at = response.find("\r\n\r\n");
	out.head = response.substr(0, at);
	out.body = at == std::string::npos ? std::string() : response.substr(at + 4);
	if (out.status < 200 || out.status >= 300) {
		std::fprintf(stderr, "  %s %s: %d %s\n", method.c_str(), path.c_str(), out.status, out.body.substr(0, 300).c_str());
	}
	return out;
}

enum class Site { update, write };

// A schema change of `index` by `site`, its offers refused `REFUSALS` times: it is made again each time and lands.
void lands_past_any_count(RefusingRecords& records, Site site, const std::string& index, std::uint64_t group) {
	records.hold(index, group);
	records.replaces = 0;
	records.refusals = REFUSALS;
	DatabaseHandler handler(Endpoints{Endpoint(index)}, cluster::unrequested, WRITE);
	const MsgPack fields({{"c", {{"_type", "integer"}}}});
	bool landed = false;
	try {
		engine::sync_wait(site == Site::update ? handler.update_schema(fields) : handler.write_schema(fields));
		landed = true;
	} catch (const std::exception& e) {
		std::fprintf(stderr, "  %s: %s\n", index.c_str(), e.what());
	} catch (...) {
		std::fprintf(stderr, "  %s: an error\n", index.c_str());
	}
	CHECK(landed);
	CHECK_EQ(records.replaces.load(), REFUSALS + 1);
	CHECK(names_field(records.at(index).attributes, "c"));
}

// A schema change of `index` by `site` whose offers are always refused: past its write's deadline it is busy.
void busy_past_its_deadline(RefusingRecords& records, Site site, const std::string& index, std::uint64_t group) {
	records.hold(index, group);
	records.replaces = 0;
	records.forever = true;
	const auto start = std::chrono::steady_clock::now();
	DatabaseHandler handler(Endpoints{Endpoint(index)}, cluster::testing::Bounds::until(start + 300ms), WRITE);
	const MsgPack fields({{"c", {{"_type", "integer"}}}});
	bool busy = false;
	try {
		engine::sync_wait(site == Site::update ? handler.update_schema(fields) : handler.write_schema(fields));
	} catch (const engine::Error& e) {
		busy = e.kind == engine::errc::busy;
		if (!busy) {
			std::fprintf(stderr, "  %s: %s\n", index.c_str(), e.reason().c_str());
		}
	} catch (const std::exception& e) {
		std::fprintf(stderr, "  %s: %s\n", index.c_str(), e.what());
	} catch (...) {
		std::fprintf(stderr, "  %s: an error\n", index.c_str());
	}
	records.forever = false;
	CHECK(busy);
	CHECK_GE(std::chrono::steady_clock::now() - start, 300ms);   // not before its deadline
	CHECK_GT(records.replaces.load(), 1);
	CHECK_FALSE(names_field(records.at(index).attributes, "c"));
}

void test_an_update_schema_refused_past_any_count_lands(RefusingRecords& records) {
	lands_past_any_count(records, Site::update, "fresh_update", 41);
}

void test_an_update_schema_refused_past_its_deadline_is_busy(RefusingRecords& records) {
	busy_past_its_deadline(records, Site::update, "fresh_update_busy", 42);
}

void test_a_write_schema_refused_past_any_count_lands(RefusingRecords& records) {
	lands_past_any_count(records, Site::write, "fresh_write", 43);
}

void test_a_write_schema_refused_past_its_deadline_is_busy(RefusingRecords& records) {
	busy_past_its_deadline(records, Site::write, "fresh_write_busy", 44);
}

// A PUT of a new field, its offers refused past any count: stored and read back; refused until its deadline: 503 with
// Retry-After, nothing stored.
void test_a_put_refused_past_its_deadline_answers_503(RefusingRecords& records) {
	records.hold("fresh_put", 45);
	records.refusals = REFUSALS;
	const auto put = call("PUT", "/fresh_put/1?commit", R"({"c": 7})");
	CHECK(put.status >= 200 && put.status < 300);
	const auto got = call("GET", "/fresh_put/1", "");
	CHECK_EQ(got.status, 200);
	CHECK(got.body.find("\"c\":7") != std::string::npos);

	records.hold("fresh_put_busy", 46);
	records.forever = true;
	const auto busy = call("PUT", "/fresh_put_busy/1?commit", R"({"c": 7})");
	records.forever = false;
	CHECK_EQ(busy.status, 503);
	CHECK(busy.head.find("Retry-After:") != std::string::npos);
	CHECK_EQ(call("GET", "/fresh_put_busy/1", "").status, 404);
}

// The same for a RESTORE line: its item answers 503, and the line after it, of no new field, is stored.
void test_a_restore_refused_past_its_deadline_answers_503(RefusingRecords& records) {
	records.hold("fresh_restore", 47);
	records.refusals = REFUSALS;
	const auto landed = call("RESTORE", "/fresh_restore/?commit", R"({"_id":"r1","c":7})" "\n", "application/x-ndjson");
	CHECK(landed.status >= 200 && landed.status < 300);
	CHECK(landed.body.find("\"status\"") == std::string::npos);   // no item failed
	CHECK_EQ(call("GET", "/fresh_restore/r1", "").status, 200);

	records.hold("fresh_restore_busy", 48);
	records.forever = true;
	const auto busy = call("RESTORE", "/fresh_restore_busy/?commit", R"({"_id":"r1","c":7})" "\n", "application/x-ndjson");
	records.forever = false;
	CHECK(busy.body.find("\"status\":503") != std::string::npos);
	CHECK(busy.body.find("\"status\":500") == std::string::npos);
	CHECK_EQ(call("GET", "/fresh_restore_busy/r1", "").status, 404);
}

}  // namespace

int main(int argc, char** argv) {
	const std::string filter = argc > 1 ? argv[1] : "";
	RunningNode node;
	if (!node.ready()) {
		std::fprintf(stderr, "FAIL: the node did not become ready\n");
		return 1;
	}
	struct Case {
		const char* name;
		void (*fn)(RefusingRecords&);
	};
	const Case cases[] = {
		{"test_an_update_schema_refused_past_any_count_lands", test_an_update_schema_refused_past_any_count_lands},
		{"test_an_update_schema_refused_past_its_deadline_is_busy", test_an_update_schema_refused_past_its_deadline_is_busy},
		{"test_a_write_schema_refused_past_any_count_lands", test_a_write_schema_refused_past_any_count_lands},
		{"test_a_write_schema_refused_past_its_deadline_is_busy", test_a_write_schema_refused_past_its_deadline_is_busy},
		{"test_a_put_refused_past_its_deadline_answers_503", test_a_put_refused_past_its_deadline_answers_503},
		{"test_a_restore_refused_past_its_deadline_answers_503", test_a_restore_refused_past_its_deadline_answers_503},
	};
	RefusingRecords records;
	for (const auto& c : cases) {
		if (!filter.empty() && std::string(c.name).find(filter) == std::string::npos) {
			continue;
		}
		const int before = testh::failures;
		c.fn(records);
		std::fprintf(stderr, "%s %s\n", testh::failures == before ? "ok  " : "FAIL", c.name);
	}
	std::fprintf(stderr, "%d checks, %d failures\n", testh::checks, testh::failures);
	return testh::failures == 0 ? 0 : 1;
}
