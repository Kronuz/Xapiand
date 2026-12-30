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

// The pool's shutdown closes each group before the catalog's close chore runs (docs/mechanisms/pool-shutdown.md).
// A RESTORE's slice A is checkpointed; its slice B is acknowledged with no checkpoint, in two RESTOREs (B1 applied,
// B2 placed). Once B2's apply runs, the shard, still pinned, sees the power go or not. Its Shard goes, then the
// node shuts down in the middle of B2's apply.
// Every write is slowed on the group's chore (XAPIAND_GROUP_APPLY_DELAY_US), and the close chore holds its chore bit
// for a while (XAPIAND_CLOSE_COMMIT_HOLD_MS). Without the early close, an apply's lease-less read (`find_key`) meets
// the chore's check-in, and strata's owner check aborts (write_lease::check_read). Each arm runs in a child process
// of its own, so the abort is the parent's FAIL line.
// After the restart, every acknowledged write reads back at its version, at ack=none and at ack=quorum. The journal
// and the index are on faultlab's faultfs in its durable mode (F_FULLFSYNC), so the log keeps what the close did
// not checkpoint.
// The late_open arm opens a key first after the closers took their snapshot (held there by the pool's close_step),
// as a group's frame's wake or a pin that read finished_ just before it was set does. The open is refused; without the
// refusal its group applies B2 while its close chore holds the chore bit, and the owner check aborts.
//
//   xapiand_test_shutdown_applies [arm]     cut_none, cut_quorum, clean_none, clean_quorum, late_open (all by default)

#include "test_harness.h"

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include <spawn.h>
#include <sys/wait.h>

#include "cluster/groups.h"             // for cluster::Groups
#include "database/flags.h"
#include "database/pool.h"
#include "database/shard.h"
#include "database/shard_group.h"     // for ShardApplication::delayed_writes
#include "engine/chores.h"
#include "engine/document.h"
#include "engine/strata/io_options.h"   // for engine::strata::posix_io_options
#include "engine/sync.h"
#include "faultlab/faultfs.h"
#include "pool_support.h"

#if defined(__has_feature)
#  if __has_feature(thread_sanitizer)
#    define SHUTDOWN_APPLIES_TSAN 1
#  endif
#endif
#if defined(__SANITIZE_THREAD__) || defined(SHUTDOWN_APPLIES_TSAN)
// An assert's abort prints the aborting thread's stack: strata's owner checks abort without naming their frames.
extern "C" const char* __tsan_default_options() { return "handle_abort=1"; }
#endif

extern char** environ;

using namespace std::chrono_literals;

namespace {

namespace fl = kronuz::faultlab;

constexpr std::size_t CHECKPOINTED = 200;   // slice A: written, then checkpointed
constexpr std::size_t REPLACED = 50;        // slice B: A's first 50 again, at version 2
constexpr std::size_t ADDED = 200;          // slice B: new keys
constexpr std::size_t B1 = 100;             // slice B's first RESTORE; the rest is the second
constexpr std::size_t STARTED = 10;         // B2's writes applied when the shutdown begins
constexpr const char* APPLY_DELAY_US = "2000";   // per write on the group's chore: B2's 150 apply over 0.3 s
constexpr const char* CLOSE_HOLD_MS = "300";     // the close chore's hold of its chore bit, inside B2's apply

const char* const ARMS[] = {"cut_none", "cut_quorum", "clean_none", "clean_quorum", "late_open"};

std::string key_of(std::size_t i) { return "Ks" + std::to_string(i); }

engine::Document make(const std::string& key, const std::string& data) {
	engine::Document doc;
	doc.set_key(key);
	doc.add_term(doc.field("f"), "body", 2);
	doc.set_data(data);
	return doc;
}

// One device in faultfs's durable mode: the index's files in "index", the journal in "journal".
std::unique_ptr<fl::filesystem> device() {
	auto fs = std::make_unique<fl::filesystem>();
	fs->set_flush_mode(fl::flush_mode::full, fl::sync_platform::macos);
	fs->make_directory("index");
	fs->make_directory("journal");
	fl::io(*fs, "").sync_directory();
	return fs;
}

// A node's journal host and pool on `fs`; its destructor is the shutdown.
struct Node {
	cluster::Groups groups;
	DatabasePool pool{control_loop(), 8};

	Node(fl::filesystem& fs, const std::string& journal) : groups(journal, 1, engine::strata::posix_io_options()) {
		groups.set_journal_io(std::make_shared<fl::io>(fs, "journal"));
		pool.set_groups(groups);
		pool.set_index_io([&fs](const std::string& path) -> std::unique_ptr<kronuz::journal::IO> {
			std::filesystem::create_directories(path);
			return std::make_unique<fl::io>(fs, "index");
		});
	}
	~Node() {
		pool.finish();
		(void)pool.join();
	}
};

// The writes of one RESTORE slice after another, in input order, until all are answered.
void restore(Shard& shard, std::vector<SliceWrite>& writes) {
	std::size_t at = 0;
	std::unordered_set<std::string> missed;
	while (at < writes.size()) {
		engine::sync_wait(shard.apply_slice(engine::inline_chores(), writes, at, std::chrono::seconds(10), missed));
	}
	for (const auto& w : writes) {
		CHECK_FALSE(w.error);
		CHECK_FALSE(w.missed);
	}
}

// The writes of one RESTORE with `n` new keys from `first`, at version 1.
std::vector<SliceWrite> slice(std::size_t first, std::size_t n) {
	std::vector<SliceWrite> writes(n);
	for (std::size_t j = 0; j < n; ++j) {
		writes[j].idx = j;
		writes[j].term = key_of(first + j);
		writes[j].doc = make(writes[j].term, "b " + std::to_string(first + j));
	}
	return writes;
}

// The late_open arm, in the child: the shutdown begins with an empty catalog and its closer held past its snapshot.
// A key's first open then is refused. Were it to open, B1 (applied, uncommitted) and B2 (placed) go in at ack=none,
// and the closer lets go once B2's apply runs: the key is in no snapshot, so its close chore meets that apply.
int run_late_open() {
	const std::string path = "shutdown_applies_late_open.db";
	const std::string journal = path + ".journal";
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(journal);
	auto fs = device();
	const int flags = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_RESTORE | DB_DISABLE_AUTOCOMMIT | DB_ACK_NONE;
	{
		Node node(*fs, journal);
		struct Seam {
			std::mutex mtx;
			std::condition_variable cv;
			bool held = false;
			bool released = false;
			void release() {
				std::lock_guard<std::mutex> lk(mtx);
				released = true;
				cv.notify_all();
			}
		} seam;
		node.pool.close_step = [&seam] {
			std::unique_lock<std::mutex> lk(seam.mtx);
			seam.held = true;
			seam.cv.notify_all();
			seam.cv.wait(lk, [&] { return seam.released; });
		};
		std::thread joiner([&node] { (void)node.pool.join(); });   // the shutdown, before finish()
		struct Releases {
			Seam& seam;
			std::thread& joiner;
			~Releases() {
				seam.release();
				joiner.join();
			}
		} releases{seam, joiner};
		{
			std::unique_lock<std::mutex> lk(seam.mtx);
			seam.cv.wait(lk, [&] { return seam.held; });
		}
		std::optional<Shard> shard;
		try {
			shard.emplace(pin_index(node.pool, path, flags), flags, task::cancel_token{}, cluster::unrequested);
		} catch (const engine::Error& exc) {
			CHECK_EQ(static_cast<int>(exc.kind), static_cast<int>(engine::errc::not_available));
			std::fprintf(stderr, "  late_open: refused: %s\n", exc.description().c_str());
		}
		CHECK_FALSE(shard.has_value());   // a key opened after the closers' snapshot: it races its close chore below
		if (shard) {
			engine::sync_wait(shard->ready());
			auto b1 = slice(0, B1);
			auto b2 = slice(B1, REPLACED + ADDED - B1);
			restore(*shard, b1);
			restore(*shard, b2);
			while (ShardApplication::delayed_writes.load() < B1 + STARTED) {
				std::this_thread::sleep_for(1ms);
			}
			shard.reset();
		}
	}
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(journal);
	return testh::failures == 0 ? 0 : 1;
}

// One arm, in the child: A, checkpointed; B, acknowledged; the power cut or not with the Shard still held; the
// shutdown; the restart; every acknowledged write read back.
int run_arm(const std::string& arm) {
	const bool cut = arm.starts_with("cut_");
	const bool none = arm.ends_with("_none");
	const std::string path = "shutdown_applies_" + arm + ".db";
	const std::string journal = path + ".journal";
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(journal);
	auto fs = device();
	const int flags = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_RESTORE | DB_DISABLE_AUTOCOMMIT | (none ? DB_ACK_NONE : 0);
	std::vector<std::size_t> b_keys;
	{
		Node node(*fs, journal);
		Shard shard(pin_index(node.pool, path, flags), flags, {}, cluster::unrequested);
		engine::sync_wait(shard.ready());
		std::vector<SliceWrite> a(CHECKPOINTED);
		for (std::size_t i = 0; i < CHECKPOINTED; ++i) {
			a[i].idx = i;
			a[i].term = key_of(i);
			a[i].doc = make(a[i].term, "a " + std::to_string(i));
		}
		restore(shard, a);
		CHECK_TRUE(engine::sync_wait(shard.commit()));
		std::vector<SliceWrite> b(REPLACED + ADDED);
		for (std::size_t j = 0; j < b.size(); ++j) {
			const auto i = j < REPLACED ? j : CHECKPOINTED + (j - REPLACED);
			b[j].idx = j;
			b[j].term = key_of(i);
			b[j].shard_did = j < REPLACED ? a[i].info.did : 0;
			b[j].doc = make(b[j].term, "b " + std::to_string(i));
			b_keys.push_back(i);
		}
		// Two RESTOREs: the second's turn waits for the first's apply (ack=none's barrier), so B1 is applied and
		// uncommitted, which makes the close chore commit (and hold), and B2 is placed, its apply still to run.
		std::vector<SliceWrite> b2(std::make_move_iterator(b.begin() + B1), std::make_move_iterator(b.end()));
		b.resize(B1);
		for (std::size_t j = 0; j < b2.size(); ++j) {
			b2[j].idx = j;
		}
		restore(shard, b);
		restore(shard, b2);   // acknowledged: placed (ack=none) or applied (ack=quorum), never checkpointed
		// The shutdown begins with B2's apply running: its first writes applied (at ack=quorum, all of them).
		while (ShardApplication::delayed_writes.load() < CHECKPOINTED + B1 + STARTED) {
			std::this_thread::sleep_for(1ms);
		}
		if (cut) {
			fs->power_off_after(0);   // the power goes: the close's checkpoints and syncs fail
		}
	}   // the Shard goes, then the node: its shutdown begins with B's applies still running (ack=none)
	if (cut) {
		fs->crash(1, {fl::epoch_pick::none, fl::name_pick::durable, fl::size_pick::durable, fl::sector_pick::old});
		fs->power_on();
	}
	std::size_t survived = 0;
	{
		Node node(*fs, journal);
		Shard shard(pin_index(node.pool, path, DB_OPEN), DB_OPEN, {}, cluster::unrequested);
		const auto read = [&](std::size_t i) -> std::optional<std::pair<std::string, unsigned>> {
			const auto did = engine::sync_wait(shard.written_key(key_of(i)));
			if (did == 0) {
				return std::nullopt;
			}
			const auto view = engine::sync_wait(shard.get_view(did));
			return std::pair<std::string, unsigned>{std::string(view->data()), static_cast<unsigned>(view->version())};
		};
		for (std::size_t i = REPLACED; i < CHECKPOINTED; ++i) {   // A's keys B did not replace
			const auto got = read(i);
			CHECK_TRUE(got && got->first == "a " + std::to_string(i) && got->second == 1u);
		}
		for (const auto i : b_keys) {
			const auto got = read(i);
			if (got && got->first == "b " + std::to_string(i) && got->second == (i < REPLACED ? 2u : 1u)) {
				++survived;
			}
		}
	}
	std::fprintf(stderr, "  %s: %zu of %zu acknowledged writes past the checkpoint read back\n", arm.c_str(), survived, b_keys.size());
	CHECK_EQ(survived, b_keys.size());
	std::filesystem::remove_all(path);
	std::filesystem::remove_all(path + ".replicas");
	std::filesystem::remove_all(journal);
	return testh::failures == 0 ? 0 : 1;
}

// One arm in a child process of this binary, with the test's switches set: whether it exited 0. A crash (strata's
// owner check's abort) or a sanitizer report fails the arm with its cause.
bool spawn_arm(const char* self, const char* arm) {
	::setenv("XAPIAND_GROUP_APPLY_DELAY_US", APPLY_DELAY_US, 1);
	::setenv("XAPIAND_CLOSE_COMMIT_HOLD_MS", CLOSE_HOLD_MS, 1);
	char* argv[] = {const_cast<char*>(self), const_cast<char*>("child"), const_cast<char*>(arm), nullptr};
	pid_t pid = 0;
	if (::posix_spawn(&pid, self, nullptr, nullptr, argv, environ) != 0) {
		std::printf("FAIL: %s: the child did not start\n", arm);
		return false;
	}
	int status = 0;
	while (::waitpid(pid, &status, 0) < 0) {
	}
	if (WIFEXITED(status) && WEXITSTATUS(status) == 0) {
		std::printf("ok: %s\n", arm);
		return true;
	}
	if (WIFSIGNALED(status)) {
		std::printf("FAIL: %s: the child died of signal %d (an abort is strata's owner check: an apply read while the close chore held the chore bit)\n", arm, WTERMSIG(status));
	} else {
		std::printf("FAIL: %s: the child exited %d (1: a check failed; 66: a ThreadSanitizer report)\n", arm, WEXITSTATUS(status));
	}
	return false;
}

}  // namespace

int main(int argc, char** argv) {
	if (argc > 2 && std::string(argv[1]) == "child") {
		return std::string(argv[2]) == "late_open" ? run_late_open() : run_arm(argv[2]);
	}
	const std::string filter = argc > 1 ? argv[1] : "";
	int failed = 0;
	int ran = 0;
	for (const char* arm : ARMS) {
		if (!filter.empty() && std::string(arm).find(filter) == std::string::npos) {
			continue;
		}
		++ran;
		failed += spawn_arm(argv[0], arm) ? 0 : 1;
	}
	if (failed != 0 || ran == 0) {
		std::printf("FAIL: %d of %d arms failed\n", failed, ran);
		return 1;
	}
	std::printf("OK: %d arms passed\n", ran);
	return 0;
}
