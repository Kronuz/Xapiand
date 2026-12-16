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

// The replica list (docs/design/shard-group-host/start-store.md), its own tests; L-T1 and C2 run the pool's real steps
// in tests/test_index_delete.cc.
//
// - L-T2: a list of 1,000,000 replicas after a clean stop; a start stores every one, opens none, reads no marker and
//   walks no directory, and the registration records the list's live indexes.
// - L-T3: a torn last batch recovers the acknowledged prefix; a damaged checkpoint or record stops the start naming
//   the list.
// - L-T4: a checkpoint while puts and erases run: after a restart the list equals what was acknowledged, the changes
//   made during the checkpoint included; lookups agree before and after.
// - The journal's one owner: lookups, passes, waited puts and checkpoints on five threads at once (TSan's row).
// - Format 2 (L2, C1): a `pending` put carries its marker's bytes, a batch's bytes are the fixture's, a checkpoint
//   keeps them; a list of format 1 is refused before its bytes are decoded.

#include "test_harness.h"

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "cluster/groups.h"
#include "completion/posix.h"
#include "database/pool.h"
#include "database/replica_list.h"
#include "engine/host_asio.h"
#include "engine/strata/io_options.h"
#include "reactor.h"

namespace {

namespace fs = std::filesystem;
using State = ReplicaList::State;
using Entry = ReplicaList::Entry;

std::string fresh(const char* name) {
	std::string path = std::string("replica_list_") + name + ".db";
	fs::remove_all(path);
	fs::remove_all(path + ".replicas");
	fs::remove_all(path + ".deleted");
	return path;
}

std::shared_ptr<kronuz::journal::IO> posix(const std::string& dir) {
	fs::create_directories(dir);
	return std::make_shared<kronuz::journal::PosixIO>(dir, engine::strata::posix_io_options());
}

std::map<std::uint64_t, Entry> all(ReplicaList& list) {
	std::map<std::uint64_t, Entry> out;
	std::uint64_t previous = 0;
	bool ordered = true;
	list.for_each([&](const Entry& e) {
		ordered = ordered && (out.empty() || e.group > previous);
		previous = e.group;
		out[e.group] = e;
	});
	CHECK_TRUE(ordered);
	return out;
}

std::string path_of(std::uint64_t i) {
	char buf[64];
	std::snprintf(buf, sizeof buf, "tenant%06llu/index%04llu", static_cast<unsigned long long>(i / 1000), static_cast<unsigned long long>(i % 1000));
	return buf;
}

std::uint64_t group_of(std::uint64_t i) {
	return 0x9e3779b97f4a7c15ull * (i + 1) >> 1;   // spread, below LOCAL_GROUP_BIT
}

// Posted checkpoints, run when the test says.
struct Deferred {
	std::mutex mtx;
	std::vector<std::function<void()>> work;
	ReplicaList::Post post() {
		return [this](std::function<void()> fn) {
			std::lock_guard<std::mutex> lk(mtx);
			work.push_back(std::move(fn));
		};
	}
	void run() {
		std::vector<std::function<void()>> now;
		{
			std::lock_guard<std::mutex> lk(mtx);
			now.swap(work);
		}
		for (auto& fn : now) {
			fn();
		}
	}
};

// A control loop of this process's own.
struct ControlLoop {
	reactor::Reactor reactor;
	engine::AsioHost host{reactor.scheduler()};
	asio::executor_work_guard<asio::io_context::executor_type> guard{reactor.io().get_executor()};
	std::thread thread{[this] {
		host.bind_loop_thread();
		reactor.run();
	}};
	~ControlLoop() {
		guard.reset();
		reactor.io().stop();
		thread.join();
	}
};

struct Records final : cluster::IndexRecords {
	std::mutex mtx;
	std::set<std::string> paths;
	std::optional<std::vector<cluster::Founding>> record_index(const std::string& index, const cluster::WaitBound&) override {
		std::lock_guard<std::mutex> lk(mtx);
		paths.insert(index);
		return std::vector<cluster::Founding>(1);
	}
	cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override { return {}; }
	bool drop_index(const std::string&, const cluster::WaitBound&) override { return true; }
	std::optional<std::vector<std::string>> index_paths(const std::string&, std::size_t, std::chrono::steady_clock::time_point) override { return std::vector<std::string>{}; }
};

// L-T2 (T12 extended): 1,000,000 replicas, a clean stop, a start. Every replica is stored, none is opened, no marker
// is read (none of the paths exists), and the registration records each live index the list holds, from the list.
void test_a_start_of_a_million_replicas_reads_only_the_list() {
	constexpr std::uint64_t N = 1000000;
	const auto journal = fresh("lt2");
	{
		Deferred deferred;
		ReplicaList list(posix(journal + ".replicas"), "lt2", deferred.post());
		for (std::uint64_t i = 0; i < N; ++i) {
			list.put({group_of(i), i % 7 + 1, State::live, path_of(i)}, false);
		}
		list.flush();
		deferred.run();   // the checkpoint L6 made due
		list.checkpoint();
		CHECK_EQ(list.checkpointed(), N);
		CHECK_EQ(list.changes(), 0u);
	}
	std::atomic<std::size_t> markers{0};
	Records records;
	{
		ControlLoop loop;
		cluster::Groups groups(journal, 1, engine::strata::posix_io_options());
		DatabasePool pool(loop.host, 8);
		pool.set_marker_io([&](const std::string&) -> std::unique_ptr<kronuz::journal::IO> {
			++markers;
			return nullptr;
		});
		const auto t0 = std::chrono::steady_clock::now();
		pool.set_groups(groups);
		const auto started = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
		CHECK_EQ(markers.load(), 0u);
		CHECK_EQ(groups.stored_count(), static_cast<std::size_t>(N));
		CHECK_TRUE(groups.stored(group_of(0)));
		CHECK_TRUE(groups.stored(group_of(N - 1)));
		CHECK_EQ(pool.count().first, 0u);
		pool.set_records(&records);
		CHECK_TRUE(pool.register_indexes());
		pool.set_records(nullptr);
		CHECK_EQ(records.paths.size(), static_cast<std::size_t>(N));
		CHECK_TRUE(records.paths.contains(path_of(12345)));
		CHECK_EQ(markers.load(), 0u);
		std::fprintf(stderr, "  set_groups at %llu replicas: %.3f s\n", static_cast<unsigned long long>(N), started);
	}
	fresh("lt2");
}

// The data file of a list: the one whose name the journal gives its batches (not the manifest or the lock).
std::vector<fs::path> files_of(const std::string& dir) {
	std::vector<fs::path> out;
	for (const auto& entry : fs::directory_iterator(dir)) {
		out.push_back(entry.path());
	}
	return out;
}

// L-T3: a torn last batch (bytes past the acknowledged frontier) recovers the acknowledged prefix. A flipped byte in
// an acknowledged batch, or in the checkpoint, stops the open with ReplicaList::Damaged naming the list.
void test_a_torn_tail_recovers_and_damage_stops_the_start() {
	const auto journal = fresh("lt3");
	const auto dir = journal + ".replicas";
	{
		ReplicaList list(posix(dir), "lt3");
		list.put({1, 1, State::live, "a"}, true);
		list.put({2, 1, State::pending, "b", "marker b"}, true);
		list.erase(1);
		list.put({3, 1, State::dropping, "c"}, true);
	}
	// The torn tail: bytes appended past the frontier to every file but the lock, as a batch cut by a power loss.
	std::map<fs::path, std::uintmax_t> sizes;
	for (const auto& f : files_of(dir)) {
		sizes[f] = fs::file_size(f);
		if (f.filename().string().find("lock") == std::string::npos && sizes[f] > 64) {
			std::ofstream(f, std::ios::app | std::ios::binary) << std::string(37, '\x5a');
		}
	}
	{
		ReplicaList list(posix(dir), "lt3");
		const auto entries = all(list);
		CHECK_EQ(entries.size(), 2u);
		CHECK_TRUE(entries.contains(2) && entries.at(2) == (Entry{2, 1, State::pending, "b", "marker b"}));
		CHECK_TRUE(entries.contains(3) && entries.at(3) == (Entry{3, 1, State::dropping, "c"}));
		list.put({4, 2, State::live, "d"}, true);   // the list writes on past the cut tail
	}
	{
		ReplicaList list(posix(dir), "lt3");
		CHECK_EQ(all(list).size(), 3u);
		list.checkpoint();
	}
	// A flipped byte in each file of the checkpointed list: the open fails closed, naming the list.
	std::size_t damaged = 0, flips = 0;
	const auto backup = journal + ".backup";
	fs::remove_all(backup);
	fs::copy(dir, backup, fs::copy_options::recursive);
	for (const auto& f : files_of(backup)) {
		const auto size = fs::file_size(f);
		if (size < 32 || f.filename().string().find("lock") != std::string::npos) {
			continue;
		}
		for (const auto at : {size / 2, size - 1}) {
			fs::remove_all(dir);
			fs::copy(backup, dir, fs::copy_options::recursive);
			const auto target = fs::path(dir) / f.filename();
			{
				std::fstream io(target, std::ios::in | std::ios::out | std::ios::binary);
				io.seekg(static_cast<std::streamoff>(at));
				char c = 0;
				io.get(c);
				io.seekp(static_cast<std::streamoff>(at));
				io.put(static_cast<char>(c ^ 0x40));
			}
			++flips;
			try {
				ReplicaList list(posix(dir), "lt3-flipped");
				// A flip the format cannot see is one the list never reads back: the entries must be the same.
				CHECK_EQ(all(list).size(), 3u);
			} catch (const ReplicaList::Damaged& exc) {
				++damaged;
				CHECK_NE(std::string(exc.what()).find("lt3-flipped"), std::string::npos);
			}
		}
	}
	CHECK_GT(damaged, 0u);
	std::fprintf(stderr, "  %zu of %zu flipped bytes stop the open\n", damaged, flips);
	fs::remove_all(backup);
	fresh("lt3");
}

// L-T4: a checkpoint while puts and erases run. Writers put and erase their own groups, waited and not, while
// checkpoints run, each `pending` entry with its marker's bytes; one put lands between a checkpoint's freeze and its merge, one while it publishes. After a restart
// the list equals the last change of every group, so the changes past each checkpoint are kept; lookups agree before
// and after.
void test_a_checkpoint_during_changes_keeps_every_change() {
	const auto journal = fresh("lt4");
	const auto dir = journal + ".replicas";
	std::map<std::uint64_t, std::optional<Entry>> model;
	std::mutex model_mtx;
	const Entry during{0xfeedull, 9, State::live, "during/the/checkpoint"};
	const Entry publishing{0xfeefull, 9, State::pending, "during/the/publish", "its marker"};
	{
		ReplicaList list(posix(dir), "lt4");
		for (std::uint64_t g = 1; g <= 20000; ++g) {   // a checkpoint that takes a while to encode
			list.put({g, 1, State::live, path_of(g)}, false);
			model[g] = Entry{g, 1, State::live, path_of(g)};
		}
		list.flush();
		list.checkpoint();
		// A change between a checkpoint's freeze and its merge, and one queued while it publishes, armed for the last
		// checkpoint only. The hook is set before the writers start: they may run a checkpoint too.
		std::atomic<bool> armed{false}, put_during{false}, put_publishing{false};
		list.step = [&](std::string_view name) {
			if (!armed.load()) {
				return;
			}
			if (name == "encoded" && !put_during.exchange(true)) {
				list.put(during, true);
			} else if (name == "checkpoint" && put_during.load() && !put_publishing.exchange(true)) {
				list.put(publishing, false);   // queued past the merge: the publish holds the writer's role
			}
		};
		std::atomic<bool> stop{false};
		std::vector<std::thread> writers;
		for (std::uint64_t w = 0; w < 4; ++w) {
			writers.emplace_back([&, w] {
				try {
					for (std::uint64_t k = 0; !stop.load() || k < 2000; ++k) {
						const auto g = 100000 * (w + 1) + k % 3000;
						std::optional<Entry> value;
						if (k % 5 == 4) {
							list.erase(g);
						} else {
							const auto state = static_cast<State>(1 + k % 3);
							value = Entry{g, k + 1, state, path_of(k), state == State::pending ? "marker " + std::to_string(k) : std::string()};
							list.put(*value, k % 2 == 0);
						}
						std::lock_guard<std::mutex> lk(model_mtx);
						model[g] = value;
					}
				} catch (const std::exception& exc) {
					std::fprintf(stderr, "  writer %llu: %s\n", static_cast<unsigned long long>(w), exc.what());
					std::abort();
				}
			});
		}
		try {
			for (int c = 0; c < 6; ++c) {
				list.checkpoint();
			}
			armed = true;
			list.checkpoint();
		} catch (const std::exception& exc) {
			std::fprintf(stderr, "  a checkpoint failed: %s\n", exc.what());
			stop = true;
			for (auto& t : writers) {
				t.join();
			}
			throw;
		}
		CHECK_TRUE(put_during.load());
		CHECK_TRUE(put_publishing.load());
		CHECK_TRUE(list.lookup(during.group) == during);
		CHECK_TRUE(list.lookup(publishing.group) == publishing);
		stop = true;
		for (auto& t : writers) {
			t.join();
		}
		model[during.group] = during;
		model[publishing.group] = publishing;
		for (const auto& [g, v] : model) {
			if (list.lookup(g) != v) {
				CHECK_TRUE(list.lookup(g) == v);
				break;
			}
		}
	}
	std::map<std::uint64_t, Entry> expected;
	for (const auto& [g, v] : model) {
		if (v) {
			expected[g] = *v;
		}
	}
	{
		ReplicaList list(posix(dir), "lt4");
		const auto entries = all(list);
		CHECK_EQ(entries.size(), expected.size());
		CHECK_TRUE(entries == expected);
		CHECK_TRUE(list.lookup(during.group) == during);
		CHECK_TRUE(list.lookup(publishing.group) == publishing);
		CHECK_TRUE(list.lookup(20000) == (Entry{20000, 1, State::live, path_of(20000)}));
		CHECK_FALSE(list.lookup(7777777).has_value());
	}
	fresh("lt4");
}

// The journal is single-owner: a lookup's and a pass's checkpoint reads, waited puts' batches and checkpoints run on
// five threads at once, and each one goes through the list's one owner of the journal (TSan's row sees a read beside
// a batch otherwise). Every lookup and pass reads the checkpointed entries as they are, and the puts all stay.
void test_reads_beside_batches_and_checkpoints_share_the_journal() {
	const auto journal = fresh("owner");
	const auto dir = journal + ".replicas";
	constexpr std::uint64_t BASE = 5000, PUTS = 1500;
	ReplicaList list(posix(dir), "owner");
	for (std::uint64_t i = 0; i < BASE; ++i) {
		list.put({group_of(i), 1, State::live, path_of(i)}, false);
	}
	list.flush();
	list.checkpoint();
	std::atomic<bool> stop{false};
	std::atomic<std::uint64_t> lookups{0}, passes{0}, wrong{0};
	std::vector<std::thread> threads;
	for (std::uint64_t w = 0; w < 2; ++w) {
		threads.emplace_back([&, w] {
			for (std::uint64_t k = 0; k < PUTS; ++k) {
				const auto i = BASE + w * PUTS + k;
				list.put({group_of(i), 2, State::pending, path_of(i), "m"}, true);
			}
		});
	}
	for (std::uint64_t r = 0; r < 2; ++r) {
		threads.emplace_back([&, r] {
			for (std::uint64_t k = r; !stop.load(); k += 7) {
				const auto i = k % BASE;
				if (list.lookup(group_of(i)) != Entry{group_of(i), 1, State::live, path_of(i)}) {
					++wrong;
				}
				++lookups;
			}
		});
	}
	threads.emplace_back([&] {
		while (!stop.load()) {
			std::uint64_t base = 0;
			list.for_each([&](const Entry& e) { base += e.member == 1; });
			wrong += base != BASE;
			++passes;
		}
	});
	for (int c = 0; c < 8; ++c) {
		list.checkpoint();
	}
	for (std::size_t t = 0; t < 2; ++t) {
		threads[t].join();
	}
	stop = true;
	for (std::size_t t = 2; t < threads.size(); ++t) {
		threads[t].join();
	}
	std::fprintf(stderr, "  %llu lookups and %llu passes beside %llu waited puts and 8 checkpoints\n",
		static_cast<unsigned long long>(lookups.load()), static_cast<unsigned long long>(passes.load()),
		static_cast<unsigned long long>(2 * PUTS));
	CHECK_EQ(wrong.load(), std::uint64_t{0});
	CHECK_TRUE(lookups.load() > 0);
	CHECK_TRUE(passes.load() > 0);
	CHECK_EQ(all(list).size(), BASE + 2 * PUTS);
	fresh("owner");
}

std::string unhex(std::string_view hex) {
	std::string out;
	for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
		out.push_back(static_cast<char>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16)));
	}
	return out;
}

// L2's format 2 (C1): a `pending` put carries its marker's bytes after its path, its length (2) then the bytes, and no
// other put does; one batch's bytes are the fixture's. A checkpoint keeps the marker, and a pass and a lookup give it
// back, before and after a restart. A list of format 1 is refused before its bytes are decoded, naming the rebuild.
void test_a_pending_entry_carries_its_marker_and_format_1_is_refused() {
	namespace jl = kronuz::journal;
	const auto journal = fresh("fmt");
	const auto dir = journal + ".replicas";
	const Entry pending{0x0102030405060708ull, 3, State::pending, "a/b", "MRK"};
	const Entry live{0x11, 4, State::live, "c"};
	{
		ReplicaList list(posix(dir), "fmt");
		list.put(pending, false);
		list.put(live, true);
		const auto refused = [&](const Entry& e) {
			try {
				list.put(e, false);
			} catch (const std::invalid_argument&) {
				return true;
			}
			return false;
		};
		CHECK_TRUE(refused({5, 1, State::pending, "d"}));             // a pending entry with no marker
		CHECK_TRUE(refused({6, 1, State::live, "e", "MRK"}));         // a marker on another state
		CHECK_TRUE(refused({7, 1, State::dropping, "f", "MRK"}));
	}
	const auto fixture = unhex(
		"50" "0807060504030201" "0300000000000000" "01" "0300" "612f62" "0300" "4d524b"
		"50" "1100000000000000" "0400000000000000" "02" "0100" "63");
	std::vector<std::string> batches;
	{
		jl::Journal raw(posix(dir), 64u << 20, 16ull << 30);
		const auto frontier = raw.recover([&](std::uint64_t, std::string_view batch) { batches.emplace_back(batch); });
		CHECK_TRUE(frontier.identity == (jl::Identity{'X', 'R', 'P', 'L', 2}));
	}
	CHECK_EQ(batches.size(), 1u);
	CHECK_TRUE(!batches.empty() && batches[0] == fixture);
	{
		ReplicaList list(posix(dir), "fmt");
		CHECK_TRUE(all(list).at(pending.group) == pending);
		list.checkpoint();
		CHECK_EQ(list.changes(), 0u);
		CHECK_TRUE(list.lookup(pending.group) == pending);
		CHECK_TRUE(list.lookup(live.group) == live);
	}
	{
		ReplicaList list(posix(dir), "fmt");
		const auto entries = all(list);
		CHECK_TRUE(entries.at(pending.group) == pending && entries.at(live.group) == live);
		CHECK_TRUE(list.lookup(pending.group) == pending);
	}
	// Format 1: the same puts with no marker after a path.
	fs::remove_all(dir);
	{
		jl::Journal raw(posix(dir), 64u << 20, 16ull << 30);
		raw.create(jl::Identity{'X', 'R', 'P', 'L', 1});
		raw.append_batch(unhex("50" "0807060504030201" "0300000000000000" "01" "0300" "612f62"));
	}
	bool another = false;
	try {
		ReplicaList list(posix(dir), "fmt-1");
	} catch (const ReplicaList::Damaged& exc) {
		const std::string what = exc.what();
		another = what.find("fmt-1") != std::string::npos && what.find("another format (1, not 2)") != std::string::npos &&
				  what.find("replicas rebuild") != std::string::npos;
		if (!another) {
			std::fprintf(stderr, "  format 1 refused as: %s\n", what.c_str());
		}
	}
	CHECK_TRUE(another);
	fresh("fmt");
}

}  // namespace

int main(int argc, char** argv) {
	struct Case { const char* name; void (*fn)(); };
	const Case cases[] = {
		{"test_a_start_of_a_million_replicas_reads_only_the_list", test_a_start_of_a_million_replicas_reads_only_the_list},
		{"test_a_torn_tail_recovers_and_damage_stops_the_start", test_a_torn_tail_recovers_and_damage_stops_the_start},
		{"test_a_checkpoint_during_changes_keeps_every_change", test_a_checkpoint_during_changes_keeps_every_change},
		{"test_reads_beside_batches_and_checkpoints_share_the_journal", test_reads_beside_batches_and_checkpoints_share_the_journal},
		{"test_a_pending_entry_carries_its_marker_and_format_1_is_refused", test_a_pending_entry_carries_its_marker_and_format_1_is_refused},
	};
	for (const auto& c : cases) {
		if (argc > 1 && std::string(c.name).find(argv[1]) == std::string::npos) {
			continue;  // a name filter, for running one test
		}
		const int before = testh::failures;
		try {
			c.fn();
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
