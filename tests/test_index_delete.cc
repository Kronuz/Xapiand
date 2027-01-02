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

// An index's deletion (DatabasePool::drop, docs/mechanisms/index-delete.md), over real directories and a journal:
//
// - A drop then a create at the same path starts empty, with no document, no metadata and no group of before in the
//   journal, after a clean restart and after a kill -9 at each step of the drop. A drop killed before its files move
//   leaves the index whole, and the client's retry deletes it.
// - The journal no longer holds the deleted index's group (Host::delete_group).
// - A missing index is not found; deleting a parent index leaves a nested one readable; a shard's directories go.
// - A drop waits for the index's holders, and a request that wants the index after it gets a new one.
// - A leave's drop keyed by a group leaves a replica of another group at the key; a leave intent keeps each key's
//   group (R6).
// - No index is created at a nested `strata` path; the gates order an index's writes and its delete.
// - A delete's intent is written under the flush mode (full flushes of the file and its directory under
//   --full-flush-ordering), and a start refuses one that is not whole, at every truncation and every flipped byte.
// - T1 (shard-group-host D3, R6): a power cut at each marker and directory step of a create, a close and a drop
//   keeps the marker durable with its directory chain before the group's row, and the tombstone past the files.
// - A3's gate: no name of the second delete path (drop_here, the root's record drop, ...) is left in src/.

#include "test_harness.h"

#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "cluster/bounds.h"
#include "cluster/deadline.h"
#include "cluster/groups.h"
#include "completion/posix.h"

#include "database/flags.h"
#include "database/index_delete.h"
#include "crc32c/crc32c.hh"
#include "database/pool.h"
#include "database/replica_list.h"
#include "database/shard.h"
#include "database/shard_group.h"
#include "engine/document.h"
#include "engine/error.h"
#include "engine/host_asio.h"
#include "engine/strata/io_options.h"
#include "engine/sync.h"
#include "faultlab/faultfs.h"
#include "index_path.h"
#include "logger.h"
#include "opts.h"
#include "strata/core/executor.hh"
#include "reactor.h"
#include "task.hh"
#include "xapiand_strings.hh"

using namespace std::chrono_literals;

struct PoolTestAccess {
	static prospect::index& index(ShardEndpoint& entry) { return *entry.index_; }
	static ShardGroup* group(ShardEndpoint& entry) { return entry.group_.get(); }
	static void wake(DatabasePool& pool, std::uint64_t group) { pool.wake(group); }
	// The list's posted work (a found's promote, L3) runs behind `fn`.
	static void post_list_work(DatabasePool& pool, std::function<void()> fn) {
		pool.replica_work_->post([fn = std::move(fn)](const task::cancel_token&) { fn(); });
	}
	// Returns once none of the list's posted work is queued or running.
	static void settle_list_work(DatabasePool& pool) { pool.replica_work_->wait(); }
};

namespace {

namespace fs = std::filesystem;

// A control loop of this process's own: a child forked after a parent's loop started has no thread running it.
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

// A pool over the journal host `journal`, which finishes the drops a crash left past their move.
struct Server {
	ControlLoop loop;
	cluster::Groups groups;
	DatabasePool pool{loop.host, 8};
	explicit Server(const std::string& journal) : Server(journal, [](DatabasePool&) {}) {}
	// `before` sets the pool's seams before set_groups' start finishes what a crash left.
	Server(const std::string& journal, const std::function<void(DatabasePool&)>& before) : groups(journal, 1, engine::strata::posix_io_options()) {
		before(pool);
		pool.set_groups(groups);
	}
};

constexpr int WRITE = DB_WRITABLE | DB_CREATE_OR_OPEN | DB_DISABLE_AUTOCOMMIT;
constexpr int OPEN = DB_WRITABLE | DB_OPEN | DB_DISABLE_AUTOCOMMIT;

std::string fresh(const char* name) {
	std::string path = std::string("index_delete_") + name + ".db";
	fs::remove_all(path);
	fs::remove_all(path + ".deleted");
	fs::remove_all(path + ".replicas");
	return path;
}

engine::Document make(const std::string& key, const std::string& data) {
	engine::Document doc;
	doc.set_key(key);
	doc.add_term(doc.field("f"), "body", 2);
	doc.set_data(data);
	return doc;
}

IndexPin pin(DatabasePool& pool, const std::string& path, int flags = WRITE) {
	return engine::sync_wait(pool.pin(Endpoint(path), flags, cluster::unrequested));
}

Shard use(DatabasePool& pool, const std::string& path, int flags = WRITE) {
	return Shard(pin(pool, path, flags), flags, {}, cluster::unrequested);
}

void drop(DatabasePool& pool, const std::string& path) {
	engine::sync_wait(pool.drop_local(Endpoint(path), cluster::unrequested));
}

template <typename F>
engine::errc error_kind(F&& f) {
	try {
		f();
	} catch (const engine::Error& error) {
		return error.kind;
	}
	return engine::errc::internal;   // no error
}

// The group of the index at `path`, its marker's (D3).
std::uint64_t group_of(DatabasePool& pool, const std::string& path) {
	auto entry = pin(pool, path, OPEN);
	auto* group = PoolTestAccess::group(entry.entry());
	return group ? group->marker.group : 0;
}

std::size_t doc_count(DatabasePool& pool, const std::string& path) {
	Shard shard = use(pool, path, OPEN);
	return engine::sync_wait(shard.engine_for_read())->doc_count();
}

// Five documents and a metadata entry: three documents committed, two acknowledged by the journal only.
void fill(DatabasePool& pool, const std::string& path) {
	Shard shard = use(pool, path);
	for (int i = 0; i < 3; ++i) {
		engine::sync_wait(shard.add_document(make("K" + std::to_string(i), "committed")));
	}
	engine::sync_wait(shard.set_metadata("old", "before"));
	CHECK_TRUE(engine::sync_wait(shard.commit()));
	for (int i = 3; i < 5; ++i) {
		engine::sync_wait(shard.add_document(make("K" + std::to_string(i), "journal only")));
	}
}

// The index at `path` is new: no document, no metadata of before, and a group other than `old`.
void check_new(DatabasePool& pool, const std::string& path, std::uint64_t old) {
	Shard shard = use(pool, path);
	CHECK_EQ(engine::sync_wait(shard.engine_for_read())->doc_count(), 0u);
	CHECK_EQ(engine::sync_wait(shard.get_metadata("old")), "");
	auto* group = PoolTestAccess::group(shard.endpoint());
	CHECK(group != nullptr && group->marker.group != old);
}

// Nothing of a drop is left in the deleted indexes' directory.
bool dropped_empty(const std::string& journal) {
	const fs::path dropped(journal + ".deleted");
	return !fs::exists(dropped) || fs::is_empty(dropped);
}

// A drop, a clean restart, and a create at the same path: empty, and the journal holds no group of before.
void test_a_drop_then_a_create_starts_empty_after_a_restart() {
	const auto journal = fresh("journal_restart");
	const auto path = fresh("restart");
	std::uint64_t old = 0;
	{
		Server node(journal);
		fill(node.pool, path);
		old = group_of(node.pool, path);
		CHECK_EQ(doc_count(node.pool, path), 5u);
		CHECK_TRUE(node.pool.groups()->holds(old));
		drop(node.pool, path);
		CHECK_FALSE(node.pool.groups()->holds(old));
		CHECK(error_kind([&] { pin(node.pool, path, OPEN); }) == engine::errc::not_found);
		CHECK_FALSE(fs::exists(fs::path(path) / "strata"));
		CHECK_FALSE(fs::exists(path));
		CHECK_TRUE(dropped_empty(journal));
		check_new(node.pool, path, old);   // in the same process
		drop(node.pool, path);
	}
	{
		Server node(journal);
		CHECK_FALSE(node.pool.groups()->holds(old));
		CHECK(error_kind([&] { pin(node.pool, path, OPEN); }) == engine::errc::not_found);
		check_new(node.pool, path, old);
		Shard shard = use(node.pool, path);
		engine::sync_wait(shard.add_document(make("Knew", "after")));
	}
	{
		Server node(journal);
		CHECK_EQ(doc_count(node.pool, path), 1u);   // only what was written after the drop replays
		CHECK_FALSE(node.pool.groups()->holds(old));
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// The steps of a drop the crash sweep kills the process at, in order; the tombstone decides it at "tombstoned".
const std::vector<std::string_view> STEPS{"begin", "closed", "tombstoned", "moved", "group deleted", "files removed", "removed"};

// kill -9 at each step of a drop: before the move the index is whole and the client's retry deletes it; from the
// move on there is none at the path, and the next start finishes what is left. Either way a create then starts
// empty, the journal holds no group of before, and nothing replays into the new index after another restart.
void test_a_drop_killed_at_each_step_leaves_all_or_nothing() {
	const auto journal = fresh("journal_kill");
	const auto path = fresh("kill");
	const auto group_file = path + ".group";
	for (std::size_t at = 0; at <= STEPS.size(); ++at) {
		fs::remove_all(journal);
		fs::remove_all(journal + ".deleted");
		fs::remove_all(journal + ".replicas");
		fs::remove_all(path);
		fs::remove(group_file);
		std::fflush(nullptr);
		const pid_t pid = ::fork();
		if (pid == 0) {
			::alarm(60);
			Server node(journal);
			fill(node.pool, path);
			{
				std::ofstream out(group_file);
				out << group_of(node.pool, path);
			}
			std::size_t step = 0;
			node.pool.drop_step = [&](std::string_view name) {
				if (step < STEPS.size() && name != STEPS[step]) {
					std::fprintf(stderr, "  FAIL: step %zu is %.*s, not %.*s\n", step, static_cast<int>(name.size()), name.data(), static_cast<int>(STEPS[step].size()), STEPS[step].data());
					std::_Exit(3);
				}
				// A concurrent found's batch can write any queued record at any step (L3): the worst case is each one
				// durable as soon as it is queued.
				node.pool.replicas()->flush();
				if (step++ == at) {
					std::fflush(nullptr);
					::raise(SIGKILL);
				}
			};
			drop(node.pool, path);
			std::fflush(nullptr);
			std::_Exit(step == STEPS.size() ? 0 : 4);
		}
		int status = 0;
		::waitpid(pid, &status, 0);
		if (at < STEPS.size()) {
			CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL);
		} else {
			CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
		}
		std::uint64_t old = 0;
		std::ifstream(group_file) >> old;
		CHECK_NE(old, 0u);
		const bool moved = at >= 2;   // killed at or past "tombstoned": the start finishes the drop
		{
			Server node(journal);
			if (moved) {
				CHECK(error_kind([&] { pin(node.pool, path, OPEN); }) == engine::errc::not_found);
				CHECK_FALSE(node.pool.groups()->holds(old));
			} else {
				CHECK_EQ(doc_count(node.pool, path), 5u);   // whole: the acknowledged writes replay
				CHECK_TRUE(node.pool.groups()->holds(old));
				drop(node.pool, path);   // the client's retry
				CHECK_FALSE(node.pool.groups()->holds(old));
			}
			CHECK_TRUE(dropped_empty(journal));
			CHECK_FALSE(fs::exists(fs::path(path) / "strata"));
			// L-T1: the drop ran to its end: no tombstone is left, and the list holds no entry of the group.
			CHECK_FALSE(fs::exists(fs::path(path) / GROUP_MARKER));
			CHECK_FALSE(node.pool.replicas()->lookup(old).has_value());
			check_new(node.pool, path, old);
			Shard shard = use(node.pool, path);
			engine::sync_wait(shard.add_document(make("Knew", "after")));
		}
		{
			Server node(journal);
			CHECK_EQ(doc_count(node.pool, path), 1u);
			CHECK_FALSE(node.pool.groups()->holds(old));
		}
		std::fprintf(stderr, "  killed at %s: %s\n", at < STEPS.size() ? std::string(STEPS[at]).c_str() : "(none)", moved ? "gone" : "whole, deleted on retry");
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
	fs::remove(group_file);
}

// C2 (D192): a start whose `live` entry has no directory (removed by hand) keeps going, since it reads no live marker;
// that index's open fails naming its path, and the other indexes serve.
void test_a_start_keeps_going_past_an_index_removed_by_hand() {
	const auto journal = fresh("journal_c2");
	const auto gone = fresh("c2_gone");
	const auto kept = fresh("c2_kept");
	{
		Server node(journal);
		fill(node.pool, gone);
		fill(node.pool, kept);
	}
	fs::remove_all(gone);
	{
		Server node(journal);
		CHECK_EQ(doc_count(node.pool, kept), 5u);
		std::string reason;
		try {
			pin(node.pool, gone, OPEN);
		} catch (const engine::Error& error) {
			reason = error.description();
		}
		CHECK_NE(reason.find(gone), std::string::npos);
		if (reason.find(gone) == std::string::npos) {
			std::fprintf(stderr, "  the open of the removed index answered %s\n", reason.empty() ? "nothing" : reason.c_str());
		}
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(kept);
}

// The root's records a start's registration writes, by index.
struct RegisterRecords final : cluster::IndexRecords {
	std::set<std::string> paths;
	std::optional<std::vector<cluster::Founding>> record_index(const std::string& index, const cluster::WaitBound&) override {
		paths.insert(index);
		return std::vector<cluster::Founding>(1);
	}
	cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override { return {}; }
	std::optional<std::vector<std::string>> index_paths(const std::string&, std::size_t, std::chrono::steady_clock::time_point) override { return std::vector<std::string>{}; }
};

// The indexes a start registers with the root, from its replica list.
std::set<std::string> registered(DatabasePool& pool) {
	RegisterRecords records;
	pool.set_records(&records);
	CHECK_TRUE(pool.register_indexes());
	pool.set_records(nullptr);
	return records.paths;
}

// Q8 (b), D192: a data directory made before the replica list (its markers and rows, no list) starts with its indexes
// unregistered; `xapiand replicas rebuild` lists each by one walk, and the next start registers and serves every one.
// The rebuild refuses while a node holds the list, and a start refuses a swap the rebuild did not finish.
void test_a_rebuild_lists_a_data_directory_made_before_the_list() {
	const auto data = fs::absolute(fresh("rebuild_data"));
	fs::create_directories(data);
	const auto cwd = fs::current_path();
	fs::current_path(data);   // a node's paths are relative to its data directory
	const std::string journal = ".xapiand/groups";
	const std::vector<std::string> indexes{"tenant/a", "tenant/a/user", "sharded/.__0", "sharded/.__1", ".xapiand/indexes"};
	std::map<std::string, std::uint64_t> groups;
	try {
		{
			Server node(journal);
			for (const auto& path : indexes) {
				fill(node.pool, path);
				groups[path] = group_of(node.pool, path);
			}
		}
		fs::remove_all(journal + ".replicas");   // what a build before the list left
		{
			Server node(journal);
			CHECK_TRUE(registered(node.pool).empty());
			for (const auto& [path, group] : groups) {
				CHECK_FALSE(node.groups.stored(group));
			}
			bool busy = false;
			try {
				rebuild_replica_list(".", journal);
			} catch (const ReplicaList::Busy& exc) {
				busy = std::string(exc.what()).find("stop it") != std::string::npos;
			}
			CHECK_TRUE(busy);
		}
		const auto made = rebuild_replica_list(".", journal);
		CHECK_EQ(made.live, indexes.size());
		CHECK_EQ(made.dropping, 0u);
		CHECK_TRUE(made.skipped.empty());
		CHECK_FALSE(fs::exists(journal + ".replicas.old"));
		CHECK_FALSE(fs::exists(journal + ".replicas.rebuild"));
		{
			Server node(journal);
			CHECK_TRUE(registered(node.pool) == (std::set<std::string>{"sharded", "tenant/a", "tenant/a/user"}));
			for (const auto& [path, group] : groups) {
				CHECK_TRUE(node.groups.stored(group));
				const auto e = node.pool.replicas()->lookup(group);
				CHECK_TRUE(e && e->path == path && e->state == ReplicaList::State::live);
			}
			for (const auto& path : indexes) {
				CHECK_EQ(doc_count(node.pool, path), 5u);
			}
		}
		// A swap cut after the old list moved aside: the start refuses, and a second rebuild makes it whole.
		fs::rename(journal + ".replicas", journal + ".replicas.old");
		bool refused = false;
		try {
			Server node(journal);
		} catch (const ReplicaList::Damaged& exc) {
			refused = std::string(exc.what()).find("rebuild") != std::string::npos;
		}
		CHECK_TRUE(refused);
		CHECK_EQ(rebuild_replica_list(".", journal).live, indexes.size());
		{
			Server node(journal);
			CHECK_EQ(registered(node.pool).size(), 3u);
		}
	} catch (...) {
		fs::current_path(cwd);
		throw;
	}
	fs::current_path(cwd);
	fs::remove_all(data);
}

// D5's joiner side (join-leave.md): a joiner's replica of group G as member `member` at `path`.
GroupMarker joiner(std::uint64_t group, std::uint64_t member) {
	GroupMarker m;
	m.role = GroupMarker::Role::joiner;
	m.cluster = LOCAL_CLUSTER;
	m.group = group;
	m.incarnation = 1;
	m.member = member;
	return m;
}

// The marker at `path`, nullopt when there is none.
std::optional<GroupMarker> marker_at(DatabasePool& pool, const std::string& path) {
	auto io = pool.marker_io(path);
	return io ? read_marker(*io) : std::nullopt;
}

using JoinAnswer = DatabasePool::JoinAnswer;
constexpr std::uint64_t NODE = 7;          // this node
constexpr std::uint64_t JOINED = 0x4a3300;  // a shard group the root placed (no local bit)

// J-T3 (join-leave.md): a stale `leave` (G, m) after a rejoin as m' leaves m' serving on. A join is idempotent, an
// unattested second member is refused `member`, and a rejoin attested by the membership leaves m to its end first.
void test_a_stale_leave_after_a_rejoin_keeps_the_new_member() {
	const auto journal = fresh("journal_jt3");
	const auto path = fresh("jt3");
	{
		Server node(journal);
		const GroupMembership pending{1, {{1, 5}}, 2};   // the leader gives m = 2 to this node, not committed yet
		CHECK(engine::sync_wait(node.pool.join_replica(path, joiner(JOINED, 2), NODE, pending)) == JoinAnswer::ok);
		CHECK(engine::sync_wait(node.pool.join_replica(path, joiner(JOINED, 2), NODE, pending)) == JoinAnswer::ok);
		const auto listed = node.pool.replicas()->lookup(JOINED);
		CHECK_TRUE(listed && listed->member == 2 && listed->state == ReplicaList::State::pending && listed->path == path);
		const auto marker = marker_at(node.pool, path);
		CHECK_TRUE(marker && marker->group == JOINED && marker->member == 2 && marker->role == GroupMarker::Role::joiner);
		CHECK_TRUE(node.groups.stored(JOINED));
		// m = 3 while (2, 7) is still a member: refused, nothing changes.
		const GroupMembership with_two{2, {{1, 5}, {2, NODE}}, 3};
		CHECK(engine::sync_wait(node.pool.join_replica(path, joiner(JOINED, 3), NODE, with_two)) == JoinAnswer::member);
		CHECK_EQ(node.pool.replicas()->lookup(JOINED)->member, 2u);
		// Removed, then added again as m' = 4: the membership attests 2 gone, so 2 leaves first.
		const GroupMembership removed{3, {{1, 5}, {3, 9}}, 4};
		CHECK(engine::sync_wait(node.pool.join_replica(path, joiner(JOINED, 4), NODE, removed)) == JoinAnswer::ok);
		CHECK_EQ(node.pool.replicas()->lookup(JOINED)->member, 4u);
		// The stale leave of 2 arrives late: done, and 4 keeps its entry, marker and stored group.
		engine::sync_wait(node.pool.leave_replica(JOINED, 2));
		const auto after = node.pool.replicas()->lookup(JOINED);
		CHECK_TRUE(after && after->member == 4 && after->state != ReplicaList::State::dropping);
		const auto kept = marker_at(node.pool, path);
		CHECK_TRUE(kept && kept->member == 4 && kept->state == GroupMarker::State::live);
		CHECK_TRUE(node.groups.stored(JOINED));
	}
	{
		Server node(journal);   // the start finds (G, 4) pending with its live marker: listed live and stored
		const auto listed = node.pool.replicas()->lookup(JOINED);
		CHECK_TRUE(listed && listed->member == 4 && listed->state == ReplicaList::State::live);
		CHECK_TRUE(node.groups.stored(JOINED));
		engine::sync_wait(node.pool.leave_replica(JOINED, 4));
		CHECK_FALSE(node.pool.replicas()->lookup(JOINED).has_value());
		CHECK_FALSE(marker_at(node.pool, path).has_value());
		CHECK_FALSE(node.pool.groups()->holds(JOINED));
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// J-T1 (join-leave.md, the joiner's side): a join whose change is not committed keeps its replica while the committed
// membership has next_incarnation <= m; once a committed membership passes m without (m, this node) (the incarnation
// given to another node), the replica leaves.
void test_an_uncommitted_join_keeps_until_a_membership_passes_it() {
	const auto journal = fresh("journal_jt1");
	const auto path = fresh("jt1");
	{
		Server node(journal);
		CHECK(engine::sync_wait(node.pool.join_replica(path, joiner(JOINED, 5), NODE, GroupMembership{4, {{1, 5}}, 5})) == JoinAnswer::ok);
		// The change was rejected: the committed membership has not passed 5.
		CHECK_FALSE(engine::sync_wait(node.pool.check_member(JOINED, NODE, GroupMembership{6, {{1, 5}}, 5})));
		CHECK_TRUE(node.pool.replicas()->lookup(JOINED).has_value());
		CHECK_TRUE(marker_at(node.pool, path).has_value());
		// A membership naming (5, this node) keeps it too.
		CHECK_FALSE(engine::sync_wait(node.pool.check_member(JOINED, NODE, GroupMembership{7, {{1, 5}, {5, NODE}}, 6})));
		CHECK_TRUE(node.pool.replicas()->lookup(JOINED).has_value());
		// The next pass gave 5 to node 9, committed: this replica leaves.
		CHECK_TRUE(engine::sync_wait(node.pool.check_member(JOINED, NODE, GroupMembership{8, {{1, 5}, {5, 9}}, 6})));
		CHECK_FALSE(node.pool.replicas()->lookup(JOINED).has_value());
		CHECK_FALSE(marker_at(node.pool, path).has_value());
		CHECK_FALSE(node.pool.groups()->holds(JOINED));
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// The root's record as a founder reads it (R1): one read answer, set by the test.
struct ReadRecords final : cluster::IndexRecords {
	cluster::RecordRead answer;
	int reads = 0;
	std::optional<std::vector<cluster::Founding>> record_index(const std::string&, const cluster::WaitBound&) override { return std::nullopt; }
	cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override {
		++reads;
		return answer;
	}
	std::optional<std::vector<std::string>> index_paths(const std::string&, std::size_t, std::chrono::steady_clock::time_point) override { return std::nullopt; }
};

// One shard's record naming `group` at incarnation 1 and this node a voter of it (or no voter, with `voter` false).
cluster::RecordRead present_at(std::uint64_t index, std::uint64_t group, bool voter = true) {
	cluster::Founding f;
	f.cluster = LOCAL_CLUSTER;
	f.voters = {NODE, 8, 9};
	if (voter) {
		f.group = group;
		f.incarnation = 1;
		f.member = NODE;
	} else {
		f.voters.clear();
	}
	return {cluster::RecordRead::Outcome::present, index, {f}};
}

using FoundAnswer = DatabasePool::FoundAnswer;

// D5's found, the founder's table (join-leave.md): nothing is written before the root's record, read at or past the
// caller's root index, names the group and this node a voter of the shard. An unknown or lagging read answers
// `unknown`, an absent record or another placement `record`; then the entry and the marker, a retry answering ok with
// no read, and a found of another group at the path refused `path`.
void test_a_found_writes_nothing_until_the_record_names_it() {
	const auto journal = fresh("journal_found");
	const auto path = fresh("found");
	{
		Server node(journal);
		ReadRecords records;
		node.pool.set_records(&records);
		const auto found = [&] { return engine::sync_wait(node.pool.found_replica(path, JOINED, 1, 5, cluster::unrequested)); };
		const auto nothing_written = [&] {
			return !node.pool.replicas()->lookup(JOINED).has_value() && !marker_at(node.pool, path).has_value() && !node.pool.groups()->holds(JOINED);
		};
		CHECK(found() == FoundAnswer::unknown);   // no root answer
		CHECK_TRUE(nothing_written());
		records.answer = present_at(4, JOINED);   // a read behind the caller's index
		CHECK(found() == FoundAnswer::unknown);
		CHECK_TRUE(nothing_written());
		records.answer = {cluster::RecordRead::Outcome::absent, 6, {}};
		CHECK(found() == FoundAnswer::record);
		CHECK_TRUE(nothing_written());
		records.answer = present_at(6, JOINED + 1);   // another group placed
		CHECK(found() == FoundAnswer::record);
		records.answer = present_at(6, JOINED, false);   // this node no voter
		CHECK(found() == FoundAnswer::record);
		records.answer = present_at(6, JOINED);
		records.answer.shards[0].incarnation = 2;   // another incarnation of the shard
		CHECK(found() == FoundAnswer::record);
		CHECK_TRUE(nothing_written());
		records.answer = present_at(5, JOINED);
		CHECK(found() == FoundAnswer::ok);
		const auto listed = node.pool.replicas()->lookup(JOINED);
		CHECK_TRUE(listed && listed->member == NODE && listed->state == ReplicaList::State::pending && listed->path == path);
		const auto marker = marker_at(node.pool, path);
		CHECK_TRUE(marker && marker->group == JOINED && marker->member == NODE && marker->incarnation == 1 &&
				   marker->role == GroupMarker::Role::founder && marker->state == GroupMarker::State::live);
		// The founding voters are the record's, kept in the marker for every open (consensus's RFTHARD2), and the group
		// is stored closed, so a voter's first frame opens it.
		CHECK_TRUE(marker && marker->voters == std::vector<std::uint64_t>({NODE, 8, 9}));
		CHECK_TRUE(node.pool.groups()->stored(JOINED));
		CHECK_TRUE(marker && shard_group_options(*marker, 1u << 20).configuration.voters == std::vector<std::uint64_t>({NODE, 8, 9}));
		// A retry finds its marker and reads nothing, even with no root answer.
		const auto reads = records.reads;
		records.answer = {};
		CHECK(found() == FoundAnswer::ok);
		CHECK_EQ(records.reads, reads);
		// Another group's found at the same path: refused, the first kept.
		records.answer = present_at(7, JOINED + 1);
		CHECK(engine::sync_wait(node.pool.found_replica(path, JOINED + 1, 1, 7, cluster::unrequested)) == FoundAnswer::path);
		CHECK_EQ(marker_at(node.pool, path)->group, JOINED);
		node.pool.set_records(nullptr);
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// A founded replica (its entry `pending`, its index not yet made) opens for whatever reaches it first: a voter's frame
// (the wake) or a read's open, neither of which creates. Its first open makes the index, opens the group with the
// record's voters and turns the entry `live`; else the voters never elect and every write answers not_leader. A
// joiner's pending replica opens by its leader's install only.
void test_a_founded_replica_opens_for_a_frame_or_a_read() {
	const auto journal = fresh("journal_founded_open");
	const auto woken = fresh("founded_woken");
	const auto read = fresh("founded_read");
	const auto joined = fresh("joined_pending");
	{
		Server node(journal);
		ReadRecords records;
		node.pool.set_records(&records);
		const auto live_within = [&](std::uint64_t group) {
			for (int i = 0; i < 200; ++i) {
				if (const auto e = node.pool.replicas()->lookup(group); e && e->state == ReplicaList::State::live) {
					return true;
				}
				std::this_thread::sleep_for(50ms);
			}
			return false;
		};
		records.answer = present_at(5, JOINED);
		CHECK(engine::sync_wait(node.pool.found_replica(woken, JOINED, 1, 5, cluster::unrequested)) == FoundAnswer::ok);
		records.answer = present_at(5, JOINED + 1);
		CHECK(engine::sync_wait(node.pool.found_replica(read, JOINED + 1, 1, 5, cluster::unrequested)) == FoundAnswer::ok);
		CHECK_TRUE(node.pool.replicas()->lookup(JOINED)->state == ReplicaList::State::pending);

		PoolTestAccess::wake(node.pool, JOINED);
		CHECK_TRUE(live_within(JOINED));

		{
			auto entry = pin(node.pool, read, DB_OPEN);
			auto* group = PoolTestAccess::group(entry.entry());
			CHECK_TRUE(group != nullptr && group->marker.group == JOINED + 1);
			CHECK_TRUE(group != nullptr && group->marker.voters == std::vector<std::uint64_t>({NODE, 8, 9}));
		}
		CHECK_TRUE(live_within(JOINED + 1));

		// A joiner's pending replica is its leader's install to make: neither a frame nor a read creates it.
		CHECK(engine::sync_wait(node.pool.join_replica(joined, joiner(JOINED + 2, 4), NODE, GroupMembership{1, {{1, 5}}, 4})) == JoinAnswer::ok);
		PoolTestAccess::wake(node.pool, JOINED + 2);
		std::this_thread::sleep_for(500ms);
		bool refused = false;
		try {
			auto entry = pin(node.pool, joined, DB_OPEN);
		} catch (...) {
			refused = true;
		}
		CHECK_TRUE(refused);
		const auto still = node.pool.replicas()->lookup(JOINED + 2);
		CHECK_TRUE(still && still->state == ReplicaList::State::pending && still->member == 4);
		const auto engine_dir = fs::path(joined) / "strata";
		CHECK_TRUE(!fs::exists(engine_dir) || fs::is_empty(engine_dir));
		node.pool.set_records(nullptr);
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(woken);
	fs::remove_all(read);
	fs::remove_all(joined);
}

// C1 (start-store.md L3's crash rows): a marker no entry names, with no engine directory, is a found's leftover, cut
// before its entry's put returned. A found at its path replaces it, a live marker of another group or bytes that do
// not decode alike, and makes the engine's directory only once the entry is listed. An unlisted marker beside an
// engine directory refuses `path`; a listed replica's marker that does not decode fails closed.
void test_a_marker_no_entry_names_is_replaced() {
	const auto journal = fresh("journal_leftover");
	const auto path = fresh("leftover");
	const auto torn = fresh("leftover_torn");
	const auto built = fresh("leftover_engine");
	const auto leftover = [](const std::string& at, const std::string& bytes) {
		fs::create_directories(at);
		kronuz::journal::PosixIO io(at, engine::strata::posix_io_options());
		write_file(io, GROUP_MARKER, bytes);
	};
	GroupMarker other;
	other.cluster = LOCAL_CLUSTER;
	other.group = JOINED + 1;
	other.incarnation = 1;
	other.member = NODE;
	other.voters = {NODE};
	leftover(path, encode_marker(other));
	leftover(torn, "not a marker");
	leftover(built, encode_marker(other));
	fs::create_directories(fs::path(built) / "strata");
	{
		Server node(journal);
		ReadRecords records;
		node.pool.set_records(&records);
		records.answer = present_at(5, JOINED);
		CHECK(engine::sync_wait(node.pool.found_replica(path, JOINED, 1, 5, cluster::unrequested)) == FoundAnswer::ok);
		const auto marker = marker_at(node.pool, path);
		CHECK_TRUE(marker && marker->group == JOINED && marker->member == NODE);
		const auto listed = node.pool.replicas()->lookup(JOINED);
		CHECK_TRUE(listed && listed->path == path && listed->state == ReplicaList::State::pending);
		CHECK_FALSE(node.pool.replicas()->lookup(JOINED + 1).has_value());
		CHECK_TRUE(fs::is_directory(fs::path(path) / "strata"));
		records.answer = present_at(6, JOINED + 2);
		CHECK(engine::sync_wait(node.pool.found_replica(torn, JOINED + 2, 1, 6, cluster::unrequested)) == FoundAnswer::ok);
		CHECK_EQ(marker_at(node.pool, torn)->group, JOINED + 2);
		CHECK_TRUE(fs::is_directory(fs::path(torn) / "strata"));
		records.answer = present_at(7, JOINED + 3);
		CHECK(engine::sync_wait(node.pool.found_replica(built, JOINED + 3, 1, 7, cluster::unrequested)) == FoundAnswer::path);
		CHECK_EQ(marker_at(node.pool, built)->group, JOINED + 1);
		CHECK_FALSE(node.pool.replicas()->lookup(JOINED + 3).has_value());
		// The listed replica's marker damaged: its found refuses to read past it.
		records.answer = present_at(6, JOINED + 2);
		{
			kronuz::journal::PosixIO io(torn, engine::strata::posix_io_options());
			write_file(io, GROUP_MARKER, "damaged");
		}
		CHECK(error_kind([&] { engine::sync_wait(node.pool.found_replica(torn, JOINED + 2, 1, 6, cluster::unrequested)); }) == engine::errc::corrupt);
		node.pool.set_records(nullptr);
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
	fs::remove_all(torn);
	fs::remove_all(built);
}

// C1 (start-store.md L2, L4's `pending` rows): a found's `pending` entry carries its marker's bytes, so the marker
// is written unsynced and the entry's put is the found's one durability point: when its batch is written the marker
// exists and the engine's directory does not. A cut that lost the marker with its whole chain, or tore it, leaves the
// entry: the next start writes the marker again from it, the chain too, and lists the replica `live`; a found after
// it is a retry.
void test_a_start_writes_a_lost_marker_again_from_its_entry() {
	const auto journal = fresh("journal_lost");
	const auto root = fresh("lost");
	const auto lost = root + "/a/b";
	const auto torn = fresh("lost_torn");
	std::string bytes;
	int batches = 0;
	bool marker_first = true, engine_after = true;
	{
		Server node(journal);
		ReadRecords records;
		node.pool.set_records(&records);
		records.answer = present_at(5, JOINED);
		node.pool.replicas()->step = [&](std::string_view step) {
			if (step == "batch" && batches++ == 0) {
				marker_first = fs::exists(fs::path(lost) / GROUP_MARKER);
				engine_after = !fs::exists(fs::path(lost) / "strata");
			}
		};
		CHECK(engine::sync_wait(node.pool.found_replica(lost, JOINED, 1, 5, cluster::unrequested)) == FoundAnswer::ok);
		node.pool.replicas()->step = nullptr;
		CHECK_GT(batches, 0);
		CHECK_TRUE(marker_first);
		CHECK_TRUE(engine_after);
		records.answer = present_at(6, JOINED + 1);
		CHECK(engine::sync_wait(node.pool.found_replica(torn, JOINED + 1, 1, 6, cluster::unrequested)) == FoundAnswer::ok);
		const auto marker = marker_at(node.pool, lost);
		const auto listed = node.pool.replicas()->lookup(JOINED);
		CHECK_TRUE(marker && listed && listed->state == ReplicaList::State::pending && listed->marker == encode_marker(*marker));
		bytes = marker ? encode_marker(*marker) : std::string();
		node.pool.set_records(nullptr);
	}
	// The cut: one marker gone with its chain, the other torn.
	fs::remove_all(root);
	{
		kronuz::journal::PosixIO io(torn, engine::strata::posix_io_options());
		write_file(io, GROUP_MARKER, "torn");
	}
	{
		Server node(journal);
		for (const auto& [path, group] : {std::pair{lost, JOINED}, std::pair{torn, JOINED + 1}}) {
			const auto marker = marker_at(node.pool, path);
			const auto listed = node.pool.replicas()->lookup(group);
			CHECK_TRUE(marker && marker->group == group && marker->member == NODE && marker->state == GroupMarker::State::live);
			CHECK_TRUE(listed && listed->path == path && listed->state == ReplicaList::State::live && listed->marker.empty());
			CHECK_TRUE(node.pool.groups()->stored(group));
		}
		CHECK_TRUE(marker_at(node.pool, lost) && encode_marker(*marker_at(node.pool, lost)) == bytes);
		ReadRecords records;
		node.pool.set_records(&records);
		records.answer = {};
		CHECK(engine::sync_wait(node.pool.found_replica(lost, JOINED, 1, 5, cluster::unrequested)) == FoundAnswer::ok);   // a retry: nothing read
		CHECK_EQ(records.reads, 0);
		node.pool.set_records(nullptr);
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(root);
	fs::remove_all(torn);
}

// C1 (L3): `strata` exists only once the found's entry is listed, so an open that finds it never founds. A cut at the
// entry's batch, as the process dies (every byte it wrote kept, the worst a filesystem may persist), leaves the
// marker and no `strata`: after a restart, the retried found replaces the unlisted marker and founds. Had `strata`
// come before the put, the unlisted marker beside it would refuse `path`.
void test_a_cut_before_the_put_leaves_no_engine_directory() {
	const auto journal = fresh("journal_cut_put");
	const auto path = fresh("cut_put");
	{
		Server node(journal);
		ReadRecords records;
		node.pool.set_records(&records);
		records.answer = present_at(5, JOINED);
		node.pool.replicas()->step = [](std::string_view step) {
			if (step == "batch") {
				throw std::runtime_error("power cut at the entry's batch");
			}
		};
		bool cut = false;
		try {
			engine::sync_wait(node.pool.found_replica(path, JOINED, 1, 5, cluster::unrequested));
		} catch (const std::exception&) {
			cut = true;   // the found never answered
		}
		CHECK_TRUE(cut);
		node.pool.replicas()->step = nullptr;
		CHECK_TRUE(fs::exists(fs::path(path) / GROUP_MARKER));
		CHECK_FALSE(fs::exists(fs::path(path) / "strata"));
		node.pool.set_records(nullptr);
	}
	{
		Server node(journal);
		CHECK_FALSE(node.pool.replicas()->lookup(JOINED).has_value());
		ReadRecords records;
		node.pool.set_records(&records);
		records.answer = present_at(5, JOINED);
		CHECK(engine::sync_wait(node.pool.found_replica(path, JOINED, 1, 5, cluster::unrequested)) == FoundAnswer::ok);
		const auto listed = node.pool.replicas()->lookup(JOINED);
		CHECK_TRUE(listed && listed->path == path && listed->state == ReplicaList::State::pending);
		CHECK_TRUE(fs::is_directory(fs::path(path) / "strata"));
		node.pool.set_records(nullptr);
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// A missing index is not found, before and after a drop, and nothing is made for it.
void test_a_missing_index_is_not_found() {
	const auto journal = fresh("journal_missing");
	const auto path = fresh("missing");
	{
		Server node(journal);
		CHECK(error_kind([&] { drop(node.pool, path); }) == engine::errc::not_found);
		CHECK_FALSE(fs::exists(path));
		{
			Shard shard = use(node.pool, path);
			engine::sync_wait(shard.add_document(make("K", "v")));
		}
		drop(node.pool, path);
		CHECK(error_kind([&] { drop(node.pool, path); }) == engine::errc::not_found);
		CHECK_FALSE(fs::exists(path));
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// Nested indexes are core: deleting `parent` leaves `parent/user` readable, with its documents, its group and its
// directory, in the same process and after a restart.
void test_deleting_a_parent_keeps_its_nested_index() {
	const auto journal = fresh("journal_nested");
	const auto parent = fresh("nested");
	const auto child = parent + "/user";
	std::uint64_t child_group = 0;
	{
		Server node(journal);
		fill(node.pool, parent);
		{
			Shard shard = use(node.pool, child);
			engine::sync_wait(shard.add_document(make("Kchild", "nested")));
			engine::sync_wait(shard.add_document(make("Kchild2", "nested")));
		}
		child_group = group_of(node.pool, child);
		drop(node.pool, parent);
		CHECK(error_kind([&] { pin(node.pool, parent, OPEN); }) == engine::errc::not_found);
		CHECK_FALSE(fs::exists(fs::path(parent) / "strata"));
		CHECK_TRUE(fs::exists(fs::path(child) / "strata"));
		CHECK_EQ(doc_count(node.pool, child), 2u);
		CHECK_TRUE(node.pool.groups()->holds(child_group));
	}
	{
		Server node(journal);
		CHECK(error_kind([&] { pin(node.pool, parent, OPEN); }) == engine::errc::not_found);
		CHECK_EQ(doc_count(node.pool, child), 2u);
		drop(node.pool, child);
		CHECK_FALSE(fs::exists(child));
		CHECK_FALSE(node.pool.groups()->holds(child_group));
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(parent);
}

// A shard's index directory goes with its last shard, and the index's directory when nothing else is in it.
void test_a_sharded_index_leaves_no_directory() {
	const auto journal = fresh("journal_sharded");
	const auto path = fresh("sharded");
	{
		Server node(journal);
		for (const auto* shard : {"/.__1", "/.__2"}) {
			Shard use_shard = use(node.pool, path + shard);
			engine::sync_wait(use_shard.add_document(make("K", "v")));
		}
		drop(node.pool, path + "/.__1");
		CHECK_FALSE(fs::exists(path + "/.__1"));
		CHECK_TRUE(fs::exists(path));
		drop(node.pool, path + "/.__2");
		CHECK_FALSE(fs::exists(path));
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// A drop waits for the index's holders to let go, and a request that wants the index after it gets a new one.
void test_a_drop_waits_for_its_holders() {
	const auto journal = fresh("journal_holders");
	const auto path = fresh("holders");
	{
		Server node(journal);
		fill(node.pool, path);
		const auto old = group_of(node.pool, path);
		auto held = pin(node.pool, path, OPEN);
		std::atomic<bool> dropped{false};
		std::thread dropper([&] {
			drop(node.pool, path);
			dropped = true;
		});
		std::this_thread::sleep_for(200ms);
		CHECK_FALSE(dropped.load());   // the holder still has the index
		held.release();
		dropper.join();
		CHECK_TRUE(dropped.load());
		CHECK_FALSE(node.pool.groups()->holds(old));
		check_new(node.pool, path, old);
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// A leave's drop keyed by the deleted record's group answers not found for a replica of another group at the key,
// which keeps its documents; keyed by its own group, it drops it (R6: a stale leave never drops a re-created index).
void test_a_keyed_drop_leaves_another_group() {
	const auto journal = fresh("journal_keyed");
	const auto path = fresh("keyed");
	{
		Server node(journal);
		fill(node.pool, path);
		const auto group = group_of(node.pool, path);
		CHECK_NE(group, 0u);
		const auto other = engine::sync_wait([](DatabasePool& pool, std::string path, std::uint64_t only) -> task::task<engine::errc> {
			try {
				co_await pool.drop_local(Endpoint(path), cluster::unrequested, {}, only);
			} catch (const engine::Error& error) {
				co_return error.kind;
			}
			co_return engine::errc::internal;   // dropped
		}(node.pool, path, group + 1));
		CHECK(other == engine::errc::not_found);
		CHECK_TRUE(node.pool.groups()->holds(group));
		CHECK_EQ(doc_count(node.pool, path), 5u);
		engine::sync_wait(node.pool.drop_local(Endpoint(path), cluster::unrequested, {}, group));
		CHECK_FALSE(node.pool.groups()->holds(group));
		CHECK(error_kind([&] { pin(node.pool, path, OPEN); }) == engine::errc::not_found);
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

// `strata` past an index path's first segment is the engine's own directory of the index above it: no index is
// created there, so a parent's delete never takes a nested index with it (F1). As the first segment it is a name.
void test_a_nested_strata_index_is_not_created() {
	CHECK_TRUE(index_path::reserved("a/strata"));
	CHECK_TRUE(index_path::reserved("a/strata/b"));
	CHECK_TRUE(index_path::reserved("a/b/strata/.__1"));
	CHECK_FALSE(index_path::reserved("strata"));
	CHECK_FALSE(index_path::reserved("strata/b"));
	CHECK_FALSE(index_path::reserved("a/stratas"));
	const auto journal = fresh("journal_reserved");
	const auto parent = fresh("reserved");
	fs::remove_all("strata");
	{
		Server node(journal);
		fill(node.pool, parent);
		CHECK(error_kind([&] { pin(node.pool, parent + "/strata"); }) == engine::errc::invalid);
		CHECK(error_kind([&] { pin(node.pool, parent + "/strata/x"); }) == engine::errc::invalid);
		CHECK_EQ(doc_count(node.pool, parent), 5u);   // the parent's own files are untouched
		fill(node.pool, "strata");
		CHECK_EQ(doc_count(node.pool, "strata"), 5u);
		drop(node.pool, "strata");
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(parent);
	fs::remove_all("strata");
}

// The pool creates no index at a path a delete holds, whoever asks (F6's backstop): a creator that took no gate
// meets a named error, not a new index under the delete. Once the delete ends, the path is created again.
void test_a_path_being_deleted_is_not_created() {
	const auto journal = fresh("journal_backstop");
	const auto path = fresh("backstop");
	{
		Server node(journal);
		{
			auto deleting = node.pool.gates().claim(path);
			std::string what;
			try {
				pin(node.pool, path);
			} catch (const engine::Error& error) {
				what = error.reason();
				CHECK(error.kind == engine::errc::not_available);
			}
			CHECK(what.find("is being deleted") != std::string::npos);
			CHECK(error_kind([&] { pin(node.pool, path + "/.__1"); }) == engine::errc::not_available);   // a shard of it
			CHECK_FALSE(fs::exists(path));
			CHECK(error_kind([&] { pin(node.pool, path + "x"); }) == engine::errc::internal);   // another index is created (no error)
		}
		// The refused open is a failed open: the path's creates back off from it (10 ms), then create the index.
		std::this_thread::sleep_for(50ms);
		CHECK(error_kind([&] { pin(node.pool, path); }) == engine::errc::internal);   // no error
		CHECK_TRUE(fs::exists(fs::path(path) / "strata"));
	}
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
	fs::remove_all(path + "x");
}

// A write a request learns of while it holds another gate (a foreign schema's index) enters past a delete that only
// awaits the path, so no cycle of waits can close, and waits while a delete holds it.
void test_an_entered_write_waits_only_for_a_holding_delete() {
	ControlLoop loop;
	IndexGates gates{loop.host};
	auto first = engine::sync_wait(gates.write("e", cluster::unrequested, {}));
	std::atomic<bool> removing{false};
	IndexGates::hold removal;
	std::thread remover([&] {
		removal = engine::sync_wait(gates.remove("e", cluster::unrequested, {}));
		removing = true;
	});
	std::this_thread::sleep_for(100ms);
	CHECK_FALSE(removing.load());
	auto entered = engine::sync_wait(gates.enter("e", cluster::unrequested, {}));   // the delete only awaits it: no wait
	first.release();
	std::this_thread::sleep_for(100ms);
	CHECK_FALSE(removing.load());   // the entered write holds it too
	CHECK_FALSE(gates.deleting("e"));
	entered.release();
	remover.join();
	CHECK_TRUE(gates.deleting("e"));
	std::atomic<bool> second{false};
	IndexGates::hold later;
	std::thread enterer([&] {
		later = engine::sync_wait(gates.enter("e", cluster::unrequested, {}));
		second = true;
	});
	std::this_thread::sleep_for(100ms);
	CHECK_FALSE(second.load());   // the delete holds it
	removal.release();
	enterer.join();
	CHECK_TRUE(second.load());
	CHECK_FALSE(gates.deleting("e"));
	later.release();
	CHECK_EQ(gates.size(), 0u);
}

// The gates of the indexes' writes and deletes: a delete waits for the writes that hold its index's gate, a write or
// a read that comes while a delete holds or awaits it waits for its end, other indexes are not held, and a gate is
// there only while something holds or awaits it.
void test_a_gate_orders_writes_and_a_delete() {
	ControlLoop loop;
	IndexGates gates{loop.host};
	auto first = engine::sync_wait(gates.write("g", cluster::unrequested, {}));
	auto other = engine::sync_wait(gates.write("h", cluster::unrequested, {}));
	CHECK_EQ(gates.size(), 2u);
	std::atomic<bool> removing{false};
	IndexGates::hold removal;
	std::thread remover([&] {
		removal = engine::sync_wait(gates.remove("g", cluster::unrequested, {}));
		removing = true;
	});
	std::this_thread::sleep_for(100ms);
	CHECK_FALSE(removing.load());   // the write holds it
	std::atomic<bool> second{false};
	std::atomic<bool> passed{false};
	IndexGates::hold later;
	std::thread writer([&] {
		later = engine::sync_wait(gates.write("g", cluster::unrequested, {}));
		second = true;
	});
	std::thread reader([&] {
		engine::sync_wait(gates.pass("g", cluster::unrequested, {}));
		passed = true;
	});
	engine::sync_wait(gates.pass("h", cluster::unrequested, {}));   // another index's read passes
	auto third = engine::sync_wait(gates.write("h", cluster::unrequested, {}));   // and its writes
	std::this_thread::sleep_for(100ms);
	CHECK_FALSE(second.load());   // a waiting delete stops new writes
	CHECK_FALSE(passed.load());   // and reads
	first.release();
	remover.join();
	CHECK_TRUE(removing.load());
	std::this_thread::sleep_for(100ms);
	CHECK_FALSE(second.load());
	CHECK_FALSE(passed.load());
	removal.release();
	writer.join();
	reader.join();
	CHECK_TRUE(second.load());
	CHECK_TRUE(passed.load());
	later.release();
	other.release();
	third.release();
	CHECK_EQ(gates.size(), 0u);
}

// A8 G1: a request's bound at a gate, test_a_gate_wait_* below: `until` is a request's deadline, as bound_of makes it.
cluster::WaitBound until(std::chrono::steady_clock::duration in) {
	return cluster::testing::Bounds::until(std::chrono::steady_clock::now() + in);
}

// Whether `fn` threw engine::Error busy (a 503 with Retry-After).
template <typename F>
bool busy(F&& fn) {
	try {
		fn();
	} catch (const engine::Error& error) {
		return error.kind == engine::errc::busy;
	}
	return false;
}

// A8 G1: a write waiting behind a delete whose own wait ends (its deadline, while a write still drains the gate) runs
// at once: the delete's leave wakes it, so it does not sleep to its own deadline and answer a false 503.
void test_a_gate_wait_behind_a_delete_that_leaves_runs_at_once() {
	ControlLoop loop;
	IndexGates gates{loop.host};
	auto first = engine::sync_wait(gates.write("d", cluster::unrequested, {}));
	const auto start = std::chrono::steady_clock::now();
	std::atomic<bool> removal_busy{false};
	std::thread remover([&] { removal_busy = busy([&] { engine::sync_wait(gates.remove("d", until(300ms), {})); }); });
	std::this_thread::sleep_for(100ms);   // the delete awaits the gate: later writes wait behind it
	std::atomic<bool> second{false};
	std::atomic<std::int64_t> second_ms{0};
	IndexGates::hold later;
	std::thread writer([&] {
		later = engine::sync_wait(gates.write("d", until(10s), {}));
		second_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
		second = true;
	});
	remover.join();
	CHECK_TRUE(removal_busy.load());
	writer.join();
	CHECK_TRUE(second.load());
	CHECK_LT(second_ms.load(), 2000);   // at the delete's leave (0.3 s), not at its own deadline (10 s)
	CHECK_EQ(gates.size(), 1u);         // the two writes hold it; the delete left nothing
	CHECK_TRUE(gates.quiet());
	later.release();
	first.release();
	CHECK_EQ(gates.size(), 0u);
}

// A8 G1: a delete that wakes past its deadline (held at `counted`, so no token callback ran for it) leaves and wakes
// the write that queued behind it meanwhile: the write takes the gate at once, not at its own deadline.
void test_a_gate_wait_behind_a_delete_that_wakes_past_its_deadline_runs_at_once() {
	ControlLoop loop;
	IndexGates gates{loop.host};
	auto first = engine::sync_wait(gates.write("k", cluster::unrequested, {}));
	std::atomic<bool> held{false};
	std::atomic<bool> go{false};
	index_delete::counted = [&](std::string_view) -> task::task<void> {
		held = true;
		while (!go.load()) {
			std::this_thread::sleep_for(10ms);   // the delete's own thread, under sync_wait
		}
		co_return;
	};
	std::atomic<bool> removal_busy{false};
	std::thread remover([&] { removal_busy = busy([&] { engine::sync_wait(gates.remove("k", until(200ms), {})); }); });
	while (!held.load()) {
		std::this_thread::sleep_for(10ms);
	}
	std::atomic<bool> second_busy{false};
	std::atomic<std::int64_t> second_ms{-1};
	IndexGates::hold later;
	std::chrono::steady_clock::time_point woken;
	std::thread writer([&] {
		second_busy = busy([&] { later = engine::sync_wait(gates.write("k", until(3s), {})); });
		second_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - woken).count();
	});
	std::this_thread::sleep_for(500ms);   // the write waits behind the counted delete, whose deadline passes
	woken = std::chrono::steady_clock::now();
	go = true;
	remover.join();
	writer.join();
	index_delete::counted = nullptr;
	CHECK_TRUE(removal_busy.load());   // the write that holds it kept the delete out past its deadline
	CHECK_FALSE(second_busy.load());   // the delete's leave woke the write
	CHECK_LT(second_ms.load(), 1000);  // at the leave, not at its own deadline (3 s)
	CHECK_EQ(gates.size(), 1u);
	CHECK_TRUE(gates.quiet());
	later.release();
	first.release();
	CHECK_EQ(gates.size(), 0u);
}

// A8 G1: a write behind a delete that holds the gate answers busy at its deadline and leaves the gate as it was.
void test_a_gate_wait_of_a_write_ends_by_its_deadline() {
	ControlLoop loop;
	IndexGates gates{loop.host};
	auto removal = gates.claim("w");
	std::thread releaser([&] {   // a wait that never ends would take the gate here, after the delete
		std::this_thread::sleep_for(3s);
		removal.release();
	});
	const auto start = std::chrono::steady_clock::now();
	const bool answered = busy([&] { engine::sync_wait(gates.write("w", until(300ms), {})); });
	const auto waited = std::chrono::steady_clock::now() - start;
	CHECK_TRUE(answered);
	CHECK_GE(waited, 250ms);
	CHECK_LT(waited, 2s);
	CHECK_EQ(gates.size(), 1u);   // the delete's, as before
	CHECK_TRUE(gates.deleting("w"));
	releaser.join();
	CHECK_EQ(gates.size(), 0u);
}

// A8 G1: a read's pass behind a delete that holds the gate answers busy at its deadline and leaves the gate as it was.
void test_a_gate_wait_of_a_pass_ends_by_its_deadline() {
	ControlLoop loop;
	IndexGates gates{loop.host};
	auto removal = gates.claim("p");
	std::thread releaser([&] {
		std::this_thread::sleep_for(3s);
		removal.release();
	});
	const auto start = std::chrono::steady_clock::now();
	const bool answered = busy([&] { engine::sync_wait(gates.pass("p", until(300ms), {})); });
	const auto waited = std::chrono::steady_clock::now() - start;
	CHECK_TRUE(answered);
	CHECK_GE(waited, 250ms);
	CHECK_LT(waited, 2s);
	CHECK_EQ(gates.size(), 1u);
	CHECK_FALSE(gates.quiet());
	releaser.join();
	CHECK_EQ(gates.size(), 0u);
}

// A request's deadline at a gate (Expiry) is armed on the control loop's timers from the request's own thread, and its
// wait ends about when that deadline fires, so the deadline's drop races its fire on the loop: each wait ends once,
// busy or past the gate, and the gate is left as it was (timers-armed-off-loop A2; the TSan build checks the race).
void test_a_gate_deadline_armed_off_the_loop_races_its_fire() {
	ControlLoop loop;
	IndexGates gates{loop.host};
	constexpr int rounds = 240;
	int answered = 0;
	int passed = 0;
	for (int i = 0; i < rounds; ++i) {
		auto removal = gates.claim("t");
		const auto in = std::chrono::microseconds(400 + (i % 8) * 200);
		std::thread releaser([&removal, in] {
			std::this_thread::sleep_for(in);
			removal.release();
		});
		IndexGates::hold later;
		const bool answered_busy = busy([&] {
			if (i % 2 == 0) {
				later = engine::sync_wait(gates.write("t", until(in), {}));
			} else {
				engine::sync_wait(gates.pass("t", until(in), {}));
			}
		});
		(answered_busy ? answered : passed) += 1;
		releaser.join();
		later.release();
		CHECK_EQ(gates.size(), 0u);
	}
	std::fprintf(stderr, "  gate waits: %d busy at the deadline, %d past the gate\n", answered, passed);
	CHECK_EQ(answered + passed, rounds);
}

// ---- the intent ----

// A sync call the intent's IO issued: the file it reached, the call (0: fsync; else the fcntl command), and
// whether the intent's name was in its directory then.
struct SyncRecord {
	dev_t dev;
	ino_t ino;
	int call;
	bool named;
};

std::mutex sync_records_mtx;
std::vector<SyncRecord> sync_records;
std::string sync_watched;   // the directory whose intent names a record looks for

// Whether `dir` holds an intent under its name (not only its `.tmp`).
bool intent_named(const std::string& dir) {
	std::error_code ec;
	for (const auto& entry : fs::directory_iterator(dir, ec)) {
		const auto name = entry.path().filename().string();
		if (index_delete::intent_file(name) && !name.ends_with(".tmp")) {
			return true;
		}
	}
	return false;
}

void record_sync(int fd, int call) {
	struct stat st{};
	if (::fstat(fd, &st) == 0) {
		const bool named = intent_named(sync_watched);
		std::lock_guard<std::mutex> lk(sync_records_mtx);
		sync_records.push_back({st.st_dev, st.st_ino, call, named});
	}
}

int recording_fsync(int fd) {
	record_sync(fd, 0);
	return ::fsync(fd);
}

#ifdef __APPLE__
int recording_fcntl(int fd, int command) {
	record_sync(fd, command);
	return ::fcntl(fd, command);
}
#endif

void record_intent_io(kronuz::journal::PosixIO& io) {
#ifdef __APPLE__
	io.replace_sync_calls(&recording_fsync, &recording_fcntl);
#elif defined(__linux__)
	io.replace_sync_calls(&recording_fsync, nullptr, nullptr);
#else
	io.replace_sync_calls(&recording_fsync);
#endif
}

// How many times `call` reached the file at `path`: before the intent's name was there, and after.
struct Synced {
	std::size_t before = 0;
	std::size_t after = 0;
};

Synced synced(const std::string& path, int call) {
	Synced n;
	struct stat st{};
	if (::stat(path.c_str(), &st) != 0) {
		return n;
	}
	std::lock_guard<std::mutex> lk(sync_records_mtx);
	for (const auto& r : sync_records) {
		if (r.dev == st.st_dev && r.ino == st.st_ino && r.call == call) {
			++(r.named ? n.after : n.before);
		}
	}
	return n;
}

// The intent's file and its directory get the flush mode's calls, in order: the file's while only its `.tmp` is
// there (the bytes before the name), the directory's once the name is (the name before the first drop). Under
// --full-flush-ordering each is a full flush (F_FULLFSYNC on macOS), by default an ordering barrier (F_BARRIERFSYNC);
// fsync elsewhere, in either mode.
void test_the_intent_syncs_under_the_flush_mode() {
	const std::string dropped = "index_delete_intent_sync.deleted";
	const auto saved = opts.full_flush_ordering;
	index_delete::intent_io = record_intent_io;
	sync_watched = dropped;
	for (const bool full : {false, true}) {
		opts.full_flush_ordering = full;
		fs::remove_all(dropped);
		fs::create_directories(dropped);
		{
			std::lock_guard<std::mutex> lk(sync_records_mtx);
			sync_records.clear();
		}
		const auto file = index_delete::write_intent(dropped, {"intent/sync", {"intent/sync/.__0", "intent/sync/.__1"}, {1, 2}});
#ifdef __APPLE__
		const int flush = full ? F_FULLFSYNC : F_BARRIERFSYNC;
		const int other = full ? F_BARRIERFSYNC : F_FULLFSYNC;
		const auto file_flush = synced(file, flush);
		const auto dir_flush = synced(dropped, flush);
		std::fprintf(stderr, "  %s (fcntl %d): file %zu before the name, %zu after; directory %zu before, %zu after\n", full ? "full" : "plain",
			flush, file_flush.before, file_flush.after, dir_flush.before, dir_flush.after);
		CHECK_GE(file_flush.before, 1u);
		CHECK_EQ(file_flush.after, 0u);
		CHECK_GE(dir_flush.after, 1u);
		CHECK_EQ(synced(file, other).before + synced(file, other).after, 0u);
		CHECK_EQ(synced(dropped, other).before + synced(dropped, other).after, 0u);
#else
		const auto file_sync = synced(file, 0);
		const auto dir_sync = synced(dropped, 0);
		std::fprintf(stderr, "  %s: fsync of the file %zu before the name, %zu after; of the directory %zu before, %zu after\n", full ? "full" : "plain",
			file_sync.before, file_sync.after, dir_sync.before, dir_sync.after);
		CHECK_GE(file_sync.before, 1u);
		CHECK_EQ(file_sync.after, 0u);
		CHECK_GE(dir_sync.after, 1u);
#endif
		CHECK_EQ(index_delete::intents(dropped).size(), 1u);
	}
	index_delete::intent_io = nullptr;
	opts.full_flush_ordering = saved;
	fs::remove_all(dropped);
}

// Counts the warnings about intents that are not whole.
std::atomic<std::size_t> torn_warnings{0};
std::mutex last_torn_warning_mtx;
std::string last_torn_warning;
std::atomic<std::size_t> other_kind_warnings{0};   // intents of a kind this version does not run

class TornWarnings : public Logger {
public:
	void log(int priority, std::string_view str, bool, bool) override {
		if (priority == LOG_WARNING && str.find("a kind this version does not run") != std::string_view::npos) {
			other_kind_warnings.fetch_add(1);
		}
		if (priority == LOG_WARNING && str.find("is not whole") != std::string_view::npos) {
			{
				std::lock_guard<std::mutex> lk(last_torn_warning_mtx);
				last_torn_warning = str;
			}
			torn_warnings.fetch_add(1);
		}
	}
};

template <typename F>
bool eventually(F&& done, std::chrono::milliseconds limit = 10s) {
	const auto end = std::chrono::steady_clock::now() + limit;
	while (!done() && std::chrono::steady_clock::now() < end) {
		std::this_thread::sleep_for(2ms);
	}
	return done();
}

void put_bytes(const std::string& file, std::string_view bytes) {
	std::ofstream out(file, std::ios::binary | std::ios::trunc);
	out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// A whole intent reads back as written; truncated at every byte offset, or with any one byte flipped, it is refused
// with one warning each time, and left as it is.
void test_a_torn_intent_is_refused() {
	const std::string dropped = "index_delete_torn.deleted";
	fs::remove_all(dropped);
	const index_delete::Intent written{"torn/index", {"torn/index/.__0", "torn/index/.__1"}, {0x11, 0x22}};
	const auto file = index_delete::write_intent(dropped, written);
	std::string bytes;
	{
		std::ifstream in(file, std::ios::binary);
		bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	auto found = index_delete::intents(dropped);
	CHECK_EQ(found.size(), 1u);
	if (found.size() == 1) {
		CHECK_EQ(found[0].path, written.path);
		CHECK(found[0].keys == written.keys);
		CHECK_EQ(found[0].file, file);
	}
	const auto before = torn_warnings.load();
	std::size_t refused = 0;
	for (std::size_t n = 0; n < bytes.size(); ++n) {
		put_bytes(file, std::string_view(bytes).substr(0, n));
		const bool none = index_delete::intents(dropped).empty();
		if (!none) {
			std::fprintf(stderr, "  FAIL: the intent truncated at %zu was read\n", n);
		}
		CHECK_TRUE(none);
		++refused;
	}
	for (std::size_t i = 0; i < bytes.size(); ++i) {
		auto flipped = bytes;
		flipped[i] = static_cast<char>(flipped[i] ^ 0x20);
		put_bytes(file, flipped);
		const bool none = index_delete::intents(dropped).empty();
		if (!none) {
			std::fprintf(stderr, "  FAIL: the intent with byte %zu flipped was read\n", i);
		}
		CHECK_TRUE(none);
		++refused;
	}
	CHECK_TRUE(eventually([&] { return torn_warnings.load() - before >= refused; }));
	std::this_thread::sleep_for(50ms);
	std::fprintf(stderr, "  %zu bytes: %zu refused, %zu warnings\n", bytes.size(), refused, torn_warnings.load() - before);
	CHECK_EQ(torn_warnings.load() - before, refused);
	{
		// The last: the final newline flipped. It names the file, the index, and the remedy.
		std::lock_guard<std::mutex> lk(last_torn_warning_mtx);
		std::fprintf(stderr, "  %s\n", last_torn_warning.c_str());
		CHECK_NE(last_torn_warning.find(file), std::string::npos);
		CHECK_NE(last_torn_warning.find(written.path), std::string::npos);
		CHECK_NE(last_torn_warning.find("delete it again"), std::string::npos);
	}
	CHECK_TRUE(fs::exists(file));   // left as it is
	put_bytes(file, bytes);
	CHECK_EQ(index_delete::intents(dropped).size(), 1u);
	fs::remove_all(dropped);
}

// An intent reads back with each key's group, so a start's finish drops only the deleted groups. A sealed intent
// whose key names no group, and an intent of another kind (an `index.` one, D7), are refused with a warning, left.
void test_an_intent_needs_its_groups() {
	const std::string dropped = "index_delete_groups.deleted";
	fs::remove_all(dropped);
	index_delete::Intent written{"grouped/index", {"grouped/index/.__0", "grouped/index/.__1"}, {0x1a2b3c4d5e6f7081, 0x2a}};
	const auto file = index_delete::write_intent(dropped, written);
	auto found = index_delete::intents(dropped);
	CHECK_EQ(found.size(), 1u);
	if (found.size() == 1) {
		CHECK_EQ(found[0].path, written.path);
		CHECK(found[0].keys == written.keys);
		CHECK(found[0].groups == written.groups);
		CHECK_EQ(found[0].file, file);
	}
	const auto torn_before = torn_warnings.load();
	const std::string body = "grouped/index\ngrouped/index/.__0\n";
	put_bytes(file, body + strings::format("crc32c {:08x}\n", kronuz::crc32c::crc32c(body)));
	CHECK_TRUE(index_delete::intents(dropped).empty());   // sealed, but its key names no group
	CHECK_TRUE(eventually([&] { return torn_warnings.load() - torn_before >= 1u; }));   // the log is asynchronous
	CHECK_EQ(torn_warnings.load() - torn_before, 1u);
	fs::remove(file);
	const auto other_before = other_kind_warnings.load();
	const auto kept = index_delete::write_intent(dropped, written);
	const auto other = (fs::path(dropped) / ("index" + fs::path(kept).filename().string().substr(5))).string();
	fs::rename(kept, other);
	CHECK_TRUE(index_delete::intents(dropped).empty());
	CHECK_TRUE(eventually([&] { return other_kind_warnings.load() - other_before >= 1u; }));
	CHECK_EQ(other_kind_warnings.load() - other_before, 1u);
	CHECK_TRUE(fs::exists(other));   // left as it is
	fs::remove_all(dropped);
}

// A pool whose start posts the deletes it finds to its control loop, as a node's does.
struct StartingServer {
	ControlLoop loop;
	cluster::Groups groups;
	DatabasePool pool{loop.host, 8};
	explicit StartingServer(const std::string& journal) : groups(journal, 1, engine::strata::posix_io_options()) {
		pool.set_control(&loop.host);
		pool.set_groups(groups);
	}
	~StartingServer() { pool.set_control(nullptr); }
};

// A start over a torn intent resumes no delete: it claims no gate, and the index stays whole; over the whole
// intent, a start resumes it (the delete reaches its "intent" step, where the child ends).
void test_a_start_resumes_no_delete_from_a_torn_intent() {
	const auto journal = fresh("journal_torn");
	const auto path = fresh("torn");
	{
		Server node(journal);
		fill(node.pool, path);
		CHECK_EQ(doc_count(node.pool, path), 5u);
	}
	const auto file = index_delete::write_intent(journal + ".deleted", {path, {path}, {1}});
	std::string bytes;
	{
		std::ifstream in(file, std::ios::binary);
		bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
	}
	std::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid == 0) {
		::alarm(60);
		index_delete::step = [](std::string_view at) -> task::task<void> {
			if (at == "intent") {
				std::fflush(nullptr);
				std::_Exit(42);
			}
			co_return;
		};
		StartingServer node(journal);
		std::this_thread::sleep_for(10s);
		std::_Exit(1);
	}
	int status = 0;
	::waitpid(pid, &status, 0);
	CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 42);   // the whole intent resumes
	std::vector<std::string> tears{bytes.substr(0, 0), bytes.substr(0, 1), bytes.substr(0, bytes.size() / 2), bytes.substr(0, bytes.size() - 1)};
	tears.push_back(bytes);
	tears.back()[0] = static_cast<char>(tears.back()[0] ^ 0x20);
	std::vector<std::string> steps;
	index_delete::step = [&steps](std::string_view at) -> task::task<void> {
		steps.emplace_back(at);
		co_return;
	};
	for (const auto& torn : tears) {
		put_bytes(file, torn);
		StartingServer node(journal);
		CHECK_FALSE(node.pool.gates().deleting(path));
		CHECK_EQ(doc_count(node.pool, path), 5u);
	}
	index_delete::step = nullptr;
	CHECK_TRUE(steps.empty());
	fs::remove_all(journal);
	fs::remove_all(journal + ".deleted");
	fs::remove_all(journal + ".replicas");
	fs::remove_all(path);
}

namespace fl = kronuz::faultlab;

// T1's storage (docs/design/shard-group-host.md, D3, R6): the markers on faultlab's faultfs, and the directories the
// pool makes for an index on the disk and in a model where a power cut loses each one made since its parent's last
// sync, with all under it. Index files and the journal stay on the disk, as a kill leaves them.
struct PowerCut {
	std::mutex mutex;
	std::unique_ptr<fl::filesystem> fs = std::make_unique<fl::filesystem>();
	std::map<std::string, bool> dirs;   // made by the pool: true once its parent synced
	std::string index;                  // its directory holds a file on the disk, as the marker would keep it

	static std::string parent(const std::string& p) { return fs::path(p).parent_path().string(); }

	void forget(const std::string& p) {
		for (auto it = dirs.lower_bound(p); it != dirs.end() && (it->first == p || it->first.starts_with(p + "/"));) {
			it = dirs.erase(it);
		}
	}
	bool exists(const std::string& p) {
		std::lock_guard<std::mutex> lk(mutex);
		if (!dirs.contains(p)) {
			return false;
		}
		if (!fs::exists(p)) {
			forget(p);   // the pool removed it
			return false;
		}
		return true;
	}
	void make(const std::string& p) {
		std::lock_guard<std::mutex> lk(mutex);
		if (fs->powered_off()) {
			throw std::system_error(EIO, std::generic_category(), "power cut");
		}
		if (::mkdir(p.c_str(), 0777) != 0 && errno != EEXIST) {
			throw std::system_error(errno, std::generic_category(), "mkdir " + p);
		}
		try {
			fs->make_directory(p);
		} catch (const std::system_error& exc) {
			if (exc.code() != std::errc::file_exists) {
				throw;
			}
		}
		dirs[p] = false;
		if (p == index) {
			std::ofstream(fs::path(p) / "keep");
		}
	}
	// A drop's move, on the disk: refused once the power is off, as a dead process moves nothing.
	void move(const std::string& from, const std::string& to) {
		std::lock_guard<std::mutex> lk(mutex);
		if (fs->powered_off()) {
			throw std::system_error(EIO, std::generic_category(), "power cut");
		}
		if (::rename(from.c_str(), to.c_str()) != 0) {
			throw std::system_error(errno, std::generic_category(), "rename " + from);
		}
	}
	void sync(const std::string& p) {
		const auto dir = p == "." ? std::string() : p;
		fl::io(*fs, dir).sync_directory();
		std::lock_guard<std::mutex> lk(mutex);
		for (auto& [d, durable] : dirs) {
			durable = durable || parent(d) == dir;
		}
	}
	std::unique_ptr<kronuz::journal::IO> marker_io(const std::string& p) {
		if (!exists(p)) {
			return nullptr;
		}
		return std::make_unique<fl::io>(*fs, p);
	}
	// The replica list's directory, made durable once: a power cut drops its unsynced entries as it does a marker's.
	std::shared_ptr<kronuz::journal::IO> list_io(const std::string& p) {
		{
			std::lock_guard<std::mutex> lk(mutex);
			if (!dirs.contains(p)) {
				fs::create_directories(p);
				fs->make_directory(p);
				fl::io(*fs, "").sync_directory();
				dirs[p] = true;
			}
		}
		return std::make_shared<fl::io>(*fs, p);
	}
	// Power loss: only synced names and bytes survive, and the disk follows the model.
	void crash() {
		for (auto it = dirs.begin(); it != dirs.end();) {   // what the pool removed or moved away is gone
			if (fs::exists(it->first)) {
				++it;
			} else {
				const auto gone = it->first;
				forget(gone);
				it = dirs.upper_bound(gone);
			}
		}
		std::set<std::string> lost;
		for (const auto& [d, durable] : dirs) {   // parents first
			if (!durable || lost.contains(parent(d))) {
				lost.insert(d);
			}
		}
		fs->crash(1, {fl::epoch_pick::none, fl::name_pick::durable, fl::size_pick::durable, fl::sector_pick::old});
		auto next = std::make_unique<fl::filesystem>();
		for (const auto& [d, durable] : dirs) {
			if (lost.contains(d)) {
				fs::remove_all(d);
				continue;
			}
			next->make_directory(d);
			fs::create_directories(d);
			fl::io from(*fs, d), to(*next, d);
			for (const auto& name : fs->list(d)) {
				const auto kind = from.entry_footprint(name);
				if (kind && kind->kind == kronuz::journal::EntryKind::Directory) {
					continue;
				}
				const std::string bytes(fs->view(d + "/" + name));
				auto file = to.create_exclusive(name);
				file->write_at(0, bytes);
				file->sync();
			}
			to.sync_directory();
		}
		std::erase_if(dirs, [&](const auto& d) { return lost.contains(d.first); });
		fs = std::move(next);
	}
};

// The root's records for T1: one index, its group 42 at first, a new id once its record is dropped.
struct T1Records final : cluster::IndexRecords {
	std::uint64_t group = 42;
	bool recorded = false;
	std::optional<std::vector<cluster::Founding>> record_index(const std::string&, const cluster::WaitBound&) override {
		recorded = true;
		cluster::Founding f;
		f.group = group;
		f.incarnation = 1;
		f.member = 1;
		f.cluster = LOCAL_CLUSTER;
		f.voters = {1};
		return std::vector<cluster::Founding>{f};
	}
	cluster::RecordRead read_index(const std::string&, const cluster::WaitBound&) override { return {}; }
	// The record's erase, the last leave's ack: a create after it founds a new group.
	void erase() {
		if (recorded) {
			recorded = false;
			++group;
		}
	}
	std::optional<std::vector<std::string>> index_paths(const std::string&, std::size_t, std::chrono::steady_clock::time_point) override { return std::vector<std::string>{}; }
};

void attach(DatabasePool& pool, PowerCut& cut, T1Records& records) {
	pool.set_records(&records);
	pool.set_marker_io([&cut](const std::string& p) { return cut.marker_io(p); });
	pool.set_replica_io([&cut](const std::string& p) { return cut.list_io(p); });
	pool.directory_ops = {
		[&cut](const std::string& p) { return cut.exists(p); },
		[&cut](const std::string& p) { cut.make(p); },
		[&cut](const std::string& p) { cut.sync(p); },
		[&cut](const std::string& from, const std::string& to) { cut.move(from, to); },
	};
}

// A delete's local steps at this holder, then its record's erase (the leave's ack): a replica that is not here still
// erases it, and raises not_found after.
void drop_whole(DatabasePool& pool, T1Records& records, const std::string& path) {
	std::exception_ptr missing;
	try {
		drop(pool, path);
	} catch (const engine::Error& error) {
		if (error.kind != engine::errc::not_found) {
			throw;
		}
		missing = std::current_exception();
	}
	records.erase();
	if (missing) {
		std::rethrow_exception(missing);
	}
}

// The marker's group of the index at `path` and its documents, created if missing; 0 groups when the create fails.
std::pair<std::uint64_t, std::size_t> found_at(DatabasePool& pool, const std::string& path, const char* what, std::uint64_t at) {
	try {
		Shard shard = use(pool, path);
		auto* group = PoolTestAccess::group(shard.endpoint());
		return {group ? group->marker.group : 0, engine::sync_wait(shard.engine_for_read())->doc_count()};
	} catch (const engine::Error& error) {
		std::fprintf(stderr, "  %s, cut at %llu: the create fails: %s\n", what, static_cast<unsigned long long>(at), error.description().c_str());
	} catch (const std::exception& exc) {
		std::fprintf(stderr, "  %s, cut at %llu: the create fails: %s\n", what, static_cast<unsigned long long>(at), exc.what());
	}
	return {0, 0};
}

// Holds the pool's list work until released, at the latest when it goes: a found's promote (L3) runs only after it.
struct ListGate final {
	std::promise<void> open;
	bool released = false;
	explicit ListGate(DatabasePool& pool) {
		PoolTestAccess::post_list_work(pool, [opened = open.get_future().share()] { opened.wait(); });
	}
	void release() {
		if (!released) {
			released = true;
			open.set_value();
		}
	}
	~ListGate() { release(); }
	ListGate(const ListGate&) = delete;
	ListGate& operator=(const ListGate&) = delete;
};

// L-T1 (start-store.md, L3, L4): after a start, the marker at `path` is listed, `live` for a live marker and `dropping`
// for a tombstone the start could not finish; and the list holds no entry in flight a start would have settled. A
// found's entry turns `live` by its promote, posted unwaited (L3): the check reads the list once that work ended,
// `gate` released first.
void check_listed(DatabasePool& pool, PowerCut& cut, const std::string& path, const char* what, std::uint64_t at, ListGate* gate = nullptr) {
	if (gate) {
		gate->release();
	}
	PoolTestAccess::settle_list_work(pool);
	std::optional<GroupMarker> marker;
	if (auto marker_dir = cut.marker_io(path)) {
		marker = read_marker(*marker_dir);
	}
	bool listed = true;
	std::string entries;
	const auto named = [](const ReplicaList::Entry& e) {
		const char* state = e.state == ReplicaList::State::pending ? "pending" : e.state == ReplicaList::State::live ? "live" : "dropping";
		return strings::format(" {:x}:{}", e.group, state);
	};
	if (marker) {
		const auto entry = pool.replicas()->lookup(marker->group);
		const auto state = marker->state == GroupMarker::State::live ? ReplicaList::State::live : ReplicaList::State::dropping;
		listed = entry && entry->path == path && entry->state == state;
	}
	bool settled = true;
	pool.replicas()->for_each([&](const ReplicaList::Entry& e) {
		entries += named(e);
		settled = settled && e.state != ReplicaList::State::pending && (e.state != ReplicaList::State::live || (marker && marker->group == e.group));
	});
	CHECK_TRUE(listed);
	CHECK_TRUE(settled);
	if (!listed || !settled) {
		std::fprintf(stderr, "  %s, cut at %llu: the marker (%s) and the list disagree after the start; listed:%s\n", what, static_cast<unsigned long long>(at), marker ? (marker->state == GroupMarker::State::live ? "live" : "a tombstone") : "none", entries.empty() ? " none" : entries.c_str());
	}
}

// T1 (shard-group-host D3, R6; the crash table's found, create, close and drop rows): a power cut at each marker and
// directory step of a create, a close and a drop, then a power loss. The entry, carrying the marker's bytes, is
// durable before the group's row (C1): a cut before it leaves a marker no entry names, which the retried create
// replaces, so it founds the record's group and lists it; a cut past it may lose the marker or its chain, which the
// start writes again from the entry; a write committed before the cut survives it; a drop's tombstone outlives its files, so a create after it founds the record's new group, never the
// deleted one. A cut between the tombstone and the move leaves a drop the next start finishes from its note (D8's
// tombstone row): the index is gone, and the client's retried drop finds it done.
void test_a_power_cut_at_each_marker_step_keeps_the_marker_first() {
	const auto journal = fresh("journal_t1");
	const auto root = fresh("t1");
	const auto path = root + "/a/b";
	const auto clean = [&] {
		fs::remove_all(journal);
		fs::remove_all(journal + ".deleted");
		fs::remove_all(journal + ".replicas");
		fs::remove_all(root);
	};
	std::uint64_t points = 0;
	for (std::uint64_t at = 0;; ++at) {   // a create and a close: the last point cuts nothing
		clean();
		PowerCut cut;
		cut.index = path;
		T1Records records;
		bool cut_off = false;
		bool committed = false;
		{
			Server node(journal, [&](DatabasePool& p) { attach(p, cut, records); });
			cut.fs->power_off_after(at);
			try {
				Shard shard = use(node.pool, path);
				engine::sync_wait(shard.add_document(make("K0", "committed")));
				committed = engine::sync_wait(shard.commit());
				CHECK_TRUE(committed);
			} catch (const engine::Error&) {
			} catch (const std::exception&) {
			}
			cut_off = cut.fs->powered_off();
		}
		cut.crash();
		{
			Server node(journal, [&](DatabasePool& p) { attach(p, cut, records); });
			ListGate gate(node.pool);   // a found's promote runs after the check's settle, never before it by luck
			const auto [group, docs] = found_at(node.pool, path, "create", at);
			check_listed(node.pool, cut, path, "create", at, &gate);
			CHECK_EQ(group, 42u);
			if (committed || !cut_off) {
				CHECK_EQ(docs, 1u);
			}
		}
		++points;
		if (!cut_off) {
			break;
		}
	}
	for (std::uint64_t at = 0;; ++at) {   // a drop
		clean();
		PowerCut cut;
		cut.index = path;
		T1Records records;
		{
			Server node(journal, [&](DatabasePool& p) { attach(p, cut, records); });
			fill(node.pool, path);
		}
		bool cut_off = false;
		{
			Server node(journal, [&](DatabasePool& p) { attach(p, cut, records); });
			cut.fs->power_off_after(at);
			try {
				drop_whole(node.pool, records, path);
			} catch (const engine::Error&) {
			} catch (const std::exception&) {
			}
			cut_off = cut.fs->powered_off();
		}
		cut.crash();
		// The tombstone decides (D3, D8): a live marker after the cut keeps the index whole, and a tombstone, or none,
		// leaves it gone once the start finished the drop.
		bool live = false;
		if (auto marker_dir = cut.marker_io(path)) {
			const auto marker = read_marker(*marker_dir);
			live = marker && marker->state == GroupMarker::State::live;
		}
		{
			Server node(journal, [&](DatabasePool& p) { attach(p, cut, records); });
			check_listed(node.pool, cut, path, "drop", at);
			bool whole = false;
			try {
				CHECK_EQ(doc_count(node.pool, path), 5u);
				whole = true;
			} catch (const engine::Error& error) {
				CHECK(error.kind == engine::errc::not_found);
			}
			CHECK_EQ(whole, live);
			if (whole) {
				drop_whole(node.pool, records, path);   // the client's retry
			} else {
				CHECK(error_kind([&] { drop_whole(node.pool, records, path); }) == engine::errc::not_found);   // a retry finds it done
			}
			CHECK_TRUE(dropped_empty(journal));
			CHECK_FALSE(node.pool.groups()->holds(42));
			const auto [group, docs] = found_at(node.pool, path, "drop", at);
			CHECK_EQ(group, records.group);
			CHECK_NE(group, 42u);
			CHECK_EQ(docs, 0u);
		}
		++points;
		if (!cut_off) {
			break;
		}
	}
	std::fprintf(stderr, "  %llu power cuts\n", static_cast<unsigned long long>(points));
	clean();
}

fs::path test_binary;   // argv[0], absolute: Ninja names a source relative to the build directory, its parent's parent

// A3's grep gate (docs/design/one-delete.md, "What is deleted"): no name of the second delete path is left in src/, and
// none comes back. IndexShards::Outcome::closed stays until one-schema-home.
void test_one_delete_path_is_left_in_src() {
	struct Name { std::string_view text; bool word; };
	static constexpr Name names[] = {
		{"drop_here", false}, {"Finishing", false}, {"failed_past_drop", false}, {"created_again", false},
		{"own_bit", false}, {"closing_bit", false}, {"Placements", false}, {"exclusive_for_test", false},
		{"begin_holding", false}, {"finish_rest", false}, {"\"index.", false}, {"Outcome::closed", true},
		{"Op::drop", true}, {"drop_index", true}, {"drop_record", true},
	};
	constexpr std::string_view kept = "IndexShards::Outcome::closed";
	const fs::path source(__FILE__);
	const auto file = source.is_absolute() ? source : (test_binary.parent_path().parent_path() / source).lexically_normal();
	const auto src = file.parent_path().parent_path() / "src";
	REQUIRE(fs::is_directory(src));
	std::size_t files = 0;
	std::vector<std::string> found;
	for (const auto& entry : fs::recursive_directory_iterator(src)) {
		if (!entry.is_regular_file()) {
			continue;
		}
		++files;
		std::ifstream in(entry.path(), std::ios::binary);
		std::string line;
		for (std::size_t number = 1; std::getline(in, line); ++number) {
			for (const auto& name : names) {
				for (auto at = line.find(name.text); at != std::string::npos; at = line.find(name.text, at + 1)) {
					const auto end = at + name.text.size();
					if (name.word && end < line.size() && (std::isalnum(static_cast<unsigned char>(line[end])) || line[end] == '_')) {
						continue;
					}
					const auto prefix = kept.size() - name.text.size();
					if (kept.ends_with(name.text) && at >= prefix && line.compare(at - prefix, kept.size(), kept) == 0) {
						continue;
					}
					found.push_back(fs::relative(entry.path(), src).string() + ":" + std::to_string(number) + ": " + std::string(name.text));
				}
			}
		}
	}
	for (const auto& f : found) {
		std::fprintf(stderr, "  a second delete path's name in src/%s\n", f.c_str());
	}
	std::fprintf(stderr, "  %zu files in src/, %zu names of a second delete path\n", files, found.size());
	CHECK_GT(files, 100u);
	CHECK(found.empty());
}

}  // namespace

int main(int argc, char** argv) {
	struct Case { const char* name; void (*fn)(); };
	const Case cases[] = {
		{"test_a_drop_then_a_create_starts_empty_after_a_restart", test_a_drop_then_a_create_starts_empty_after_a_restart},
		{"test_a_drop_killed_at_each_step_leaves_all_or_nothing", test_a_drop_killed_at_each_step_leaves_all_or_nothing},
		{"test_a_missing_index_is_not_found", test_a_missing_index_is_not_found},
		{"test_deleting_a_parent_keeps_its_nested_index", test_deleting_a_parent_keeps_its_nested_index},
		{"test_a_sharded_index_leaves_no_directory", test_a_sharded_index_leaves_no_directory},
		{"test_a_drop_waits_for_its_holders", test_a_drop_waits_for_its_holders},
		{"test_a_keyed_drop_leaves_another_group", test_a_keyed_drop_leaves_another_group},
		{"test_a_nested_strata_index_is_not_created", test_a_nested_strata_index_is_not_created},
		{"test_a_gate_orders_writes_and_a_delete", test_a_gate_orders_writes_and_a_delete},
		{"test_a_path_being_deleted_is_not_created", test_a_path_being_deleted_is_not_created},
		{"test_an_entered_write_waits_only_for_a_holding_delete", test_an_entered_write_waits_only_for_a_holding_delete},
		{"test_a_gate_wait_behind_a_delete_that_leaves_runs_at_once", test_a_gate_wait_behind_a_delete_that_leaves_runs_at_once},
		{"test_a_gate_wait_behind_a_delete_that_wakes_past_its_deadline_runs_at_once", test_a_gate_wait_behind_a_delete_that_wakes_past_its_deadline_runs_at_once},
		{"test_a_gate_wait_of_a_write_ends_by_its_deadline", test_a_gate_wait_of_a_write_ends_by_its_deadline},
		{"test_a_gate_wait_of_a_pass_ends_by_its_deadline", test_a_gate_wait_of_a_pass_ends_by_its_deadline},
		{"test_a_gate_deadline_armed_off_the_loop_races_its_fire", test_a_gate_deadline_armed_off_the_loop_races_its_fire},
		{"test_the_intent_syncs_under_the_flush_mode", test_the_intent_syncs_under_the_flush_mode},
		{"test_a_torn_intent_is_refused", test_a_torn_intent_is_refused},
		{"test_an_intent_needs_its_groups", test_an_intent_needs_its_groups},
		{"test_a_start_resumes_no_delete_from_a_torn_intent", test_a_start_resumes_no_delete_from_a_torn_intent},
		{"test_a_power_cut_at_each_marker_step_keeps_the_marker_first", test_a_power_cut_at_each_marker_step_keeps_the_marker_first},
		{"test_a_start_keeps_going_past_an_index_removed_by_hand", test_a_start_keeps_going_past_an_index_removed_by_hand},
		{"test_a_rebuild_lists_a_data_directory_made_before_the_list", test_a_rebuild_lists_a_data_directory_made_before_the_list},
		{"test_a_stale_leave_after_a_rejoin_keeps_the_new_member", test_a_stale_leave_after_a_rejoin_keeps_the_new_member},
		{"test_an_uncommitted_join_keeps_until_a_membership_passes_it", test_an_uncommitted_join_keeps_until_a_membership_passes_it},
		{"test_a_found_writes_nothing_until_the_record_names_it", test_a_found_writes_nothing_until_the_record_names_it},
		{"test_a_founded_replica_opens_for_a_frame_or_a_read", test_a_founded_replica_opens_for_a_frame_or_a_read},
		{"test_a_marker_no_entry_names_is_replaced", test_a_marker_no_entry_names_is_replaced},
		{"test_a_start_writes_a_lost_marker_again_from_its_entry", test_a_start_writes_a_lost_marker_again_from_its_entry},
		{"test_a_cut_before_the_put_leaves_no_engine_directory", test_a_cut_before_the_put_leaves_no_engine_directory},
		{"test_one_delete_path_is_left_in_src", test_one_delete_path_is_left_in_src},
	};
	test_binary = fs::absolute(argv[0]);
	Logging::add_handler(std::make_unique<TornWarnings>());
	for (const auto& c : cases) {
		if (argc > 1 && std::string(c.name).find(argv[1]) == std::string::npos) {
			continue;  // a name filter, for running one test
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
