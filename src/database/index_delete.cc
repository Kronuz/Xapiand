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

#include "database/index_delete.h"

#include <algorithm>                       // for std::find, std::sort, std::unique
#include <charconv>                        // for std::from_chars
#include <chrono>                          // for std::chrono::seconds
#include <cstdint>                         // for std::uint64_t
#include <exception>                       // for std::exception_ptr, std::rethrow_exception
#include <filesystem>                      // for std::filesystem
#include <fstream>                         // for std::ifstream
#include <iterator>                        // for std::istreambuf_iterator
#include <atomic>                          // for std::atomic
#include <memory>                          // for std::shared_ptr, std::make_shared
#include <mutex>                           // for std::mutex, std::lock_guard
#include <optional>                        // for std::optional
#include <set>                             // for std::set
#include <string>                          // for std::string
#include <utility>                         // for std::exchange, std::move

#include "cluster/deadline.h"              // for cluster::WaitBound, cluster::unrequested
#include "cluster/server.h"                // for cluster::Server
#include "cluster/tombstone.h"             // for cluster::tombstone, cluster::tombstone_holders
#include "completion/posix.h"              // for kronuz::journal::PosixIO, kronuz::journal::File
#include "crc32c/crc32c.hh"                // for kronuz::crc32c::crc32c
#include "database/handler.h"              // for DatabaseHandler
#include "database/pool.h"                 // for DatabasePool
#include "database/schemas_lru.h"          // for SchemasLRU::forget
#include "database/utils.h"                // for UNKNOWN_REVISION
#include "endpoint.h"                      // for Endpoint
#include "engine/error.h"                  // for engine::Error, engine::errc
#include "engine/host.h"                   // for engine::Host
#include "engine/strata/io_options.h"      // for engine::strata::posix_io_options
#include "log.h"                           // for L_CALL, L_INFO, L_EXC
#include "manager.h"                       // for XapiandManager
#include "repr.hh"                         // for repr
#include "xapiand_exception.h"             // for THROW, ClientError
#include "xapiand_strings.hh"              // for strings::format


// ---- the gates ----

IndexGates::hold::hold(IndexGates* gates, std::string path, bool exclusive) noexcept
	: gates_(gates), path_(std::move(path)), exclusive_(exclusive)
{
}


IndexGates::hold::hold(hold&& other) noexcept
	: gates_(std::exchange(other.gates_, nullptr)), path_(std::move(other.path_)), exclusive_(other.exclusive_)
{
}


IndexGates::hold&
IndexGates::hold::operator=(hold&& other) noexcept
{
	if (this != &other) {
		release();
		gates_ = std::exchange(other.gates_, nullptr);
		path_ = std::move(other.path_);
		exclusive_ = other.exclusive_;
	}
	return *this;
}


void
IndexGates::hold::release() noexcept
{
	if (auto* gates = std::exchange(gates_, nullptr)) {
		gates->release(path_, exclusive_);
	}
}


std::shared_ptr<task::event>
IndexGates::waiting(entry& e)
{
	if (!e.changed) {
		e.changed = std::make_shared<task::event>();
	}
	return e.changed;
}


std::shared_ptr<task::event>
IndexGates::changed(entry& e) noexcept
{
	return std::exchange(e.changed, nullptr);
}


task::task<IndexGates::hold>
IndexGates::write(std::string path)
{
	for (;;) {
		std::shared_ptr<task::event> wait;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			auto& e = entries_[path];
			if (!e.removing && e.removers == 0) {
				++e.writers;
				co_return hold(this, std::move(path), false);
			}
			wait = waiting(e);
		}
		co_await *wait;
	}
}


task::task<IndexGates::hold>
IndexGates::enter(std::string path)
{
	for (;;) {
		std::shared_ptr<task::event> wait;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			auto& e = entries_[path];
			if (!e.removing) {
				++e.writers;
				co_return hold(this, std::move(path), false);
			}
			wait = waiting(e);
		}
		co_await *wait;
	}
}


bool
IndexGates::deleting(std::string_view path) const
{
	std::lock_guard<std::mutex> lk(mtx_);
	const auto it = entries_.find(path);
	return it != entries_.end() && it->second.removing;
}


task::task<IndexGates::hold>
IndexGates::remove(std::string path)
{
	{
		std::lock_guard<std::mutex> lk(mtx_);
		++entries_[path].removers;
		removes_.fetch_add(1, std::memory_order_acq_rel);
	}
	for (;;) {
		std::shared_ptr<task::event> wait;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			auto& e = entries_.find(path)->second;   // its removers keep it
			if (!e.removing && e.writers == 0) {
				--e.removers;
				e.removing = true;
				co_return hold(this, std::move(path), true);
			}
			wait = waiting(e);
		}
		co_await *wait;
	}
}


IndexGates::hold
IndexGates::claim(std::string path)
{
	std::lock_guard<std::mutex> lk(mtx_);
	auto& e = entries_[path];
	e.removing = true;
	removes_.fetch_add(1, std::memory_order_acq_rel);
	return hold(this, std::move(path), true);
}


task::task<void>
IndexGates::pass(std::string_view path)
{
	while (removes_.load(std::memory_order_acquire) != 0) {
		std::shared_ptr<task::event> wait;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			const auto it = entries_.find(path);
			if (it == entries_.end() || (!it->second.removing && it->second.removers == 0)) {
				co_return;
			}
			wait = waiting(it->second);
		}
		co_await *wait;
	}
}


void
IndexGates::release(const std::string& path, bool exclusive) noexcept
{
	std::shared_ptr<task::event> wake;
	{
		std::lock_guard<std::mutex> lk(mtx_);
		const auto it = entries_.find(path);
		auto& e = it->second;
		if (exclusive) {
			e.removing = false;
			removes_.fetch_sub(1, std::memory_order_acq_rel);
		} else {
			--e.writers;
		}
		wake = changed(e);
		if (e.idle()) {
			entries_.erase(it);
		}
	}
	if (wake) {
		wake->set();
	}
}


std::size_t
IndexGates::size() const
{
	std::lock_guard<std::mutex> lk(mtx_);
	return entries_.size();
}


// ---- the intents ----

namespace {

namespace fs = std::filesystem;

constexpr std::string_view intent_prefix = "index.";   // a delete by a node that is its own root (no cluster port)
constexpr std::string_view leave_prefix = "leave.";    // a holder's leave of a tombstoned index (the cluster delete)
constexpr std::string_view intent_seal = "crc32c ";   // the last line: the CRC-32C of the bytes before it
constexpr std::size_t intent_seal_size = intent_seal.size() + 8 + 1;

// Runs `fn` on the IO of the directory `dir` (the current one when empty): its syncs follow the flush mode, as
// strata's files do.
template <typename F>
void
with_io(const fs::path& dir, F&& fn)
{
	kronuz::journal::PosixIO io(dir.empty() ? fs::path(".") : dir, engine::strata::posix_io_options());
	if (index_delete::intent_io) {
		index_delete::intent_io(io);
	}
	fn(io);
}

void
sync_directory(const fs::path& dir)
{
	with_io(dir, [](kronuz::journal::PosixIO& io) { io.sync_directory(); });
}

// The intent's file name: its kind's prefix and the path's FNV-1a hash, so a name of any length fits.
std::string
intent_name(std::string_view path, bool leave)
{
	std::uint64_t h = 0xcbf29ce484222325ULL;
	for (const unsigned char c : path) {
		h = (h ^ c) * 0x100000001b3ULL;
	}
	return strings::format("{}{:016x}", leave ? leave_prefix : intent_prefix, h);
}

std::string
seal(std::string_view body)
{
	return strings::format("{}{:08x}\n", intent_seal, kronuz::crc32c::crc32c(body));
}

// One line with the path, one per shard key, then the seal over them.
std::string
encode(const index_delete::Intent& intent)
{
	std::string content = intent.path + "\n";
	for (std::size_t k = 0; k < intent.keys.size(); ++k) {
		const auto group = k < intent.groups.size() ? intent.groups[k] : 0;
		content += intent.keys[k] + (group != 0 ? strings::format("\t{:x}", group) : std::string()) + "\n";
	}
	return content + seal(content);
}

// The intent in `bytes`, or nothing when they are not whole: the seal is missing or does not match, or a line is
// empty.
std::optional<index_delete::Intent>
decode(std::string_view bytes)
{
	if (bytes.size() < intent_seal_size) {
		return std::nullopt;
	}
	auto body = bytes.substr(0, bytes.size() - intent_seal_size);
	if (bytes.substr(body.size()) != seal(body) || !body.ends_with('\n')) {
		return std::nullopt;
	}
	index_delete::Intent intent;
	for (bool first = true; !body.empty(); first = false) {
		const auto end = body.find('\n');
		const auto line = body.substr(0, end);
		if (line.empty()) {
			return std::nullopt;
		}
		if (first) {
			intent.path = std::string(line);
		} else {
			// A key, then its group after a tab when the drop is keyed by it.
			const auto tab = line.rfind('\t');
			intent.keys.emplace_back(line.substr(0, tab));
			std::uint64_t group = 0;
			if (tab != std::string_view::npos) {
				const auto hex = line.substr(tab + 1);
				if (std::from_chars(hex.data(), hex.data() + hex.size(), group, 16).ec != std::errc{}) {
					return std::nullopt;
				}
			}
			intent.groups.push_back(group);
		}
		body.remove_prefix(end + 1);
	}
	return intent;
}

void
remove_intent(const std::string& file)
{
	const fs::path at(file);
	with_io(at.parent_path(), [&](kronuz::journal::PosixIO& io) {
		io.remove(at.filename().string());
		io.sync_directory();
	});
}

task::task<void>
at(std::string_view step)
{
	if (index_delete::step) {
		co_await index_delete::step(step);
	}
}

// Runs `fn`, the intent's file I/O, in a chore of the pool's work pool: a delete runs on a reactor (the request's, or
// the control loop's at a start), which never waits on a device.
template <typename F>
task::task<void>
in_chore(DatabasePool& pool, F fn)
{
	IndexChores chores(pool.work_pool());
	co_await chores.run(engine::ChoreClass::query, std::move(fn));
}

// The delete's first step: its first replica's pin, which ends by `bound`'s deadline or `cancel`. Once it returns the
// drop has begun (or found no replica there: false), and the rest (finish_rest) is unrequested work that runs to its
// end. Any failure before that drops nothing: a `fresh` intent (the one this delete wrote) goes with it, so no intent
// outlives the gate unless a drop began. A resumed intent stays: an earlier run may have dropped part of it.
task::task<bool>
begin_holding(DatabasePool& pool, const index_delete::Intent& intent, task::cancel_token cancel, cluster::WaitBound bound, bool fresh)
{
	std::exception_ptr failure;
	try {
		co_await at("intent");
		if (intent.keys.empty()) {
			co_return false;
		}
		co_await pool.begin_drop(Endpoint(intent.keys[0]), bound, std::move(cancel), intent.groups.empty() ? 0 : intent.groups[0]);
		co_return true;
	} catch (const engine::Error& error) {
		if (error.kind == engine::errc::not_found) {
			co_return false;
		}
		failure = std::current_exception();
	} catch (...) {
		failure = std::current_exception();
	}
	if (fresh) {
		co_await in_chore(pool, [&] { remove_intent(intent.file); });
	}
	std::rethrow_exception(failure);
}

// Whether a key the intent names holds another group than the one it names: the index was created there again after
// the intent (a failed finish released the gate), so the record and the settings at the path are that index's.
bool
created_again(DatabasePool& pool, const index_delete::Intent& intent)
{
	for (std::size_t k = 0; k < intent.keys.size() && k < intent.groups.size(); ++k) {
		if (intent.groups[k] != 0) {
			const auto group = pool.live_group(intent.keys[k]);
			if (group != 0 && group != intent.groups[k]) {
				return true;
			}
		}
	}
	return false;
}

// What the process caches of the index at `path`: its schemas and settings.
void
forget_caches(const std::string& path)
{
	XapiandManager::manager(true)->schemas->forget(path);
	XapiandManager::invalidate_settings(path);
}

// The delete once its drop has begun, unrequested: the first replica's drop to its end (`first`: begin_holding found
// it), each later replica, the record (a node that is its own root: `index.` intents), the settings documents, the
// caches, then the intent. A holder's leave (`leave.`) never touches the record: the root's tombstone holds it. Every
// step takes "not found" as done, so a start runs it again after a crash anywhere. Each drop is keyed by the group
// its intent names, and an index created again after the intent keeps its record and settings (created_again).
task::task<bool>
finish_rest(DatabasePool& pool, const index_delete::Intent& intent, bool first)
{
	bool found = first;
	if (first) {
		co_await pool.end_drop(intent.keys[0]);
	}
	co_await at("shard");
	for (std::size_t k = 1; k < intent.keys.size(); ++k) {
		try {
			co_await pool.drop_local(Endpoint(intent.keys[k]), cluster::unrequested, {}, k < intent.groups.size() ? intent.groups[k] : 0);
			found = true;
		} catch (const engine::Error& error) {
			if (error.kind != engine::errc::not_found) { throw; }
		}
		co_await at("shard");
	}
	bool again = false;
	co_await in_chore(pool, [&] { again = created_again(pool, intent); });
	if (again) {
		L_INFO("The index {} was created again after its delete's intent: its record and settings stay", repr(intent.path));
	}
	if (!intent.leave && !again) {
		co_await pool.drop_record(intent.path, cluster::unrequested);
	}
	co_await at("dropped");
	if (!again) {
		std::vector<std::string> ids{intent.path};
		if (intent.keys.size() > 1) {
			ids.insert(ids.end(), intent.keys.begin(), intent.keys.end());
		}
		// `.xapiand/indexes` is node-local: its schema never asks the root, so no wait takes this bound.
		DatabaseHandler db_handler(co_await XapiandManager::resolve_index_endpoints(Endpoint{".xapiand/indexes"}, true), cluster::unrequested, DB_OPEN | DB_WRITABLE);
		for (const auto& id : ids) {
			try {
				co_await db_handler.delete_document(id, UNKNOWN_REVISION, false);
				found = true;
			} catch (const engine::Error& error) {
				if (error.kind != engine::errc::not_found && error.kind != engine::errc::doc_not_found) { throw; }
			}
		}
	}
	co_await at("settings");
	forget_caches(intent.path);
	co_await at("forgotten");
	co_await in_chore(pool, [&] { remove_intent(intent.file); });
	co_await at("removed");
	co_return found;
}

// The whole delete past its intent, inline: a leave's (`fresh`) and a resumed intent's.
task::task<bool>
finish_holding(DatabasePool& pool, const index_delete::Intent& intent, task::cancel_token cancel, cluster::WaitBound bound, bool fresh)
{
	const bool first = co_await begin_holding(pool, intent, std::move(cancel), bound, fresh);
	co_return co_await finish_rest(pool, intent, first);
}

// A delete's detached finish (D1) and its one waiter, the request: the finish sets the outcome, then `done`, then the
// event; the request's deadline or cancel sets the event too, and the request reads the outcome only once `done`.
struct Finishing {
	std::atomic<bool> done{false};
	bool found = false;            // written before `done`
	std::exception_ptr failure;    // written before `done`
	task::event finished;

	void end(bool found_, std::exception_ptr failure_) noexcept {
		found = found_;
		failure = std::move(failure_);
		done.store(true, std::memory_order_release);
		finished.set();
	}
};

// What a delete whose drop began answers for a failure of its finish: never 503, which says nothing was deleted. An
// unanswered wait leaves the outcome unknown (504); any other failure is the server's (500). Its intent stays.
[[noreturn]] void
failed_past_drop(const std::string& path, std::exception_ptr failure)
{
	auto why = [&] {
		try {
			std::rethrow_exception(failure);
		} catch (const engine::Error& error) {
			const bool unanswered = error.kind == engine::errc::not_available || error.kind == engine::errc::busy ||
				error.kind == engine::errc::timeout || error.kind == engine::errc::network;
			return std::pair{unanswered, error.description()};
		} catch (const task::cancelled&) {
			return std::pair{true, std::string("cancelled")};
		} catch (const std::exception& exc) {
			return std::pair{false, std::string(exc.what())};
		} catch (...) {
			return std::pair{false, std::string("an unknown failure")};
		}
	}();
	throw engine::Error(why.first ? engine::errc::timeout : engine::errc::internal,
		strings::format("The delete of index {} began and did not finish ({}): its outcome is unknown, and a retry or the next start finishes it", repr(path), why.second));
}

}  // namespace


bool
index_delete::intent_file(std::string_view name) noexcept
{
	return name.starts_with(intent_prefix) || name.starts_with(leave_prefix);
}


std::string
index_delete::write_intent(const std::string& dropped, const Intent& intent)
{
	const fs::path dir(dropped);
	if (!fs::is_directory(dir)) {
		fs::create_directories(dir);
		sync_directory(dir.parent_path());
	}
	const auto name = intent_name(intent.path, intent.leave);
	const auto tmp = name + ".tmp";
	const auto content = encode(intent);
	with_io(dir, [&](kronuz::journal::PosixIO& io) {
		io.remove(tmp);   // a crash's leftover
		{
			auto file = io.create_exclusive(tmp);
			for (std::size_t at = 0; at < content.size();) {
				at += file->write_at(at, std::string_view(content).substr(at));
			}
			kronuz::journal::File* const files[] = {file.get()};
			io.order_files_and_directory(files);   // the bytes before the name
		}
		io.replace(tmp, name);
		io.order_files_and_directory({});   // the name before the delete's first drop
	});
	return (dir / name).string();
}


std::vector<index_delete::Intent>
index_delete::intents(const std::string& dropped)
{
	std::vector<Intent> found;
	std::error_code ec;
	if (!fs::is_directory(dropped, ec)) {
		return found;
	}
	for (const auto& entry : fs::directory_iterator(dropped)) {
		const auto name = entry.path().filename().string();
		if (!intent_file(name)) {
			continue;
		}
		if (name.ends_with(".tmp")) {
			fs::remove(entry.path(), ec);   // never renamed: the delete never began
			continue;
		}
		const auto file = entry.path().string();
		std::ifstream in(file, std::ios::binary);
		const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
		auto intent = decode(bytes);
		if (!intent) {
			// The first line is the index path, when the tear left it.
			const auto named = std::string_view(bytes).substr(0, bytes.find('\n'));
			L_WARNING("The deleted indexes' directory holds an intent {} that is not whole (torn by a crash, or written before intents were sealed), naming {}: no delete resumes from it, and that index may be left half-deleted and serving; delete it again (the file is left as it is)", repr(file), named.empty() ? std::string("no index") : repr(named));
			continue;
		}
		intent->file = file;
		intent->leave = name.starts_with(leave_prefix);
		found.push_back(std::move(*intent));
	}
	return found;
}


namespace {

using NodeId = std::uint64_t;

constexpr auto nudge_deadline = std::chrono::seconds(5);

cluster::Server*
cluster_of(const std::string& path)
{
	auto* server = XapiandManager::manager(true)->cluster_server.get();
	return server != nullptr && !node_local(path) ? server : nullptr;
}

// Every member of every shard the record names: the nodes that may hold its replicas.
std::vector<NodeId>
holders_of(const strata::placement::namespace_record& record)
{
	std::vector<NodeId> out;
	for (const auto& shard : record.shards) {
		for (const auto& member : shard.members) {
			out.push_back(member.node);
		}
	}
	std::sort(out.begin(), out.end());
	out.erase(std::unique(out.begin(), out.end()), out.end());
	return out;
}

[[noreturn]] void
unanswered(const std::string& path, std::string_view what)
{
	throw engine::Error(engine::errc::not_available, strings::format("The root did not answer {} of index {}", what, repr(path)));
}

// The text of the exception in flight, for a leave that only logs its failure: engine::Error, which a leave raises when
// the root does not answer, is deliberately no std::exception.
std::string
failure_text()
{
	try {
		throw;
	} catch (const engine::Error& error) {
		return error.description();
	} catch (const std::exception& exc) {
		return exc.what();
	} catch (...) {
		return "an unknown failure";
	}
}

// The local half of a delete: its gate, its intent, each replica of the index's shards, its settings documents and
// caches. `leave`: a holder's, which leaves the record to the root's tombstone.
// `groups`, one per key, keys the drop: a replica of another group there is left alone (0: any).
task::task<bool>
drop_holding(DatabasePool& pool, const std::string& path, std::vector<std::string> keys, std::vector<std::uint64_t> groups, bool leave, task::cancel_token cancel, cluster::WaitBound bound)
{
	index_delete::Intent intent;
	intent.path = path;
	intent.keys = std::move(keys);
	intent.groups = std::move(groups);
	intent.leave = leave;
	co_await in_chore(pool, [&] { intent.file = index_delete::write_intent(pool.dropped_directory(), intent); });
	co_return co_await finish_holding(pool, intent, std::move(cancel), bound, true);
}

// The shard paths of `record`'s index at `path`: the index itself for one shard, `.__N` for each of more.
std::vector<std::string>
shard_keys(const std::string& path, const strata::placement::namespace_record& record)
{
	std::vector<std::string> keys;
	const auto n = record.shards.size();
	for (std::size_t i = 1; i <= n; ++i) {
		keys.push_back(n == 1 ? path : strings::format("{}/.__{}", path, i));
	}
	return keys;
}

// This node's leave of `path`'s tombstone: its replicas of the record's groups, then its ack, which erases the record
// when it is the last. Its drop runs under its own remove gate, at the record read under it: while that tombstone names
// this node nothing erases it, so the path is not created again, and a second leave here reads it without this node.
// The ack and the erase are replaces at the stamp read, with no gate held. False when the tombstone does not name
// this node (left already, or no delete).
task::task<bool>
leave(DatabasePool& pool, cluster::Server& server, const std::string& path, cluster::WaitBound bound)
{
	const NodeId self = server.node();
	for (int attempt = 0; attempt < 16; ++attempt) {
		cluster::membership::RootRead read;
		std::vector<NodeId> holders;
		bool mine = false;
		{
			auto gate = co_await pool.gates().remove(path);
			read = co_await server.read(path, bound);
			if (read.outcome == cluster::membership::RootRead::Outcome::unknown) {
				unanswered(path, "the leave");
			}
			if (read.outcome != cluster::membership::RootRead::Outcome::present) {
				co_return false;   // absent, or closed: a cluster of one holds no tombstone
			}
			auto named = cluster::tombstone_holders(read.record->attributes);
			if (!named) {
				co_return false;
			}
			holders = std::move(*named);
			mine = std::find(holders.begin(), holders.end(), self) != holders.end();
			if (mine) {
				std::vector<std::uint64_t> groups;
				for (const auto& shard : read.record->shards) {
					groups.push_back(shard.group);
				}
				co_await drop_holding(pool, path, shard_keys(path, *read.record), std::move(groups), true, {}, bound);
				holders.erase(std::find(holders.begin(), holders.end(), self));
			}
		}
		if (!mine && !holders.empty()) {
			co_return false;
		}
		co_await at("acking");
		// The holders less this node; none left: the replace is the erase (the root stores no empty tombstone).
		auto acked = co_await server.replace_attributes(path, read.stamp(), cluster::tombstone(std::move(holders)),
			bound.deadline());
		if (acked.outcome == cluster::membership::AttributesAnswer::Outcome::unknown) {
			unanswered(path, "the leave's ack");
		}
		if (acked.outcome == cluster::membership::AttributesAnswer::Outcome::applied) {
			co_return mine;
		}
	}
	throw engine::Error(engine::errc::not_available, strings::format("The leave of index {} kept conflicting at the root", repr(path)));
}

// Each holder asked to leave at once, this node inline, no gate held; each answers or passes the deadline.
task::task<void>
nudge(DatabasePool& pool, cluster::Server& server, const std::string& path, const std::vector<NodeId>& holders, cluster::WaitBound bound)
{
	std::vector<task::task<void>> asks;
	for (const auto node : holders) {
		if (node == server.node()) {
			asks.push_back([](DatabasePool& pool, cluster::Server& server, std::string path, cluster::WaitBound bound) -> task::task<void> {
				try {
					co_await leave(pool, server, path, bound);
				} catch (...) {
					L_INFO("This node's leave of index {} did not finish: {}", repr(path), failure_text());
				}
			}(pool, server, path, bound));
		} else if (server.up(node)) {
			asks.push_back([](cluster::Server& server, NodeId node, std::string path) -> task::task<void> {
				cluster::rpc::Relayed relay;
				relay.verb = "DELETE";
				relay.path = "/" + path + "/";
				const auto home = task::current();
				auto asked = co_await server.ask(node, cluster::rpc::Method::forward_write, relay.encode(), cluster::rpc::Clock::now() + nudge_deadline);
				co_await task::schedule_on{home};
				if (asked.failure) {
					L_INFO("Node {} did not leave index {} when asked ({}): it leaves at its next start or request", node, repr(path), asked.failure->message());
				}
			}(server, node, path));
		}
	}
	co_await task::when_all(std::move(asks));
}

std::mutex leaving_mtx;
std::set<std::string, std::less<>> leaving;   // the paths a detached leave runs for, under leaving_mtx

}  // namespace


task::task<bool>
index_delete::run(DatabasePool& pool, const std::string& path, cluster::WaitBound bound, task::cancel_token cancel, bool coordinator)
{
	L_CALL("index_delete::run({})", repr(path));

	if (auto* server = cluster_of(path)) {
		using Outcome = cluster::membership::RootRead::Outcome;
		bool own = false;   // closed: this node is its own root and holds every replica
		for (int attempt = 0; attempt < 16 && !own; ++attempt) {
			auto read = co_await server->read(path, bound);
			if (read.outcome == Outcome::closed) {
				own = true;
				break;
			}
			if (read.outcome == Outcome::unknown) {
				unanswered(path, "the delete: nothing is deleted");   // before any step: no gate, drop or intent
			}
			if (!coordinator) {
				co_return co_await leave(pool, *server, path, bound);
			}
			if (read.outcome == Outcome::absent) {
				co_await at("absent");
				co_return false;   // no record, no stamp, no step: 404, and a create made meanwhile keeps everything
			}
			if (auto holders = cluster::tombstone_holders(read.record->attributes)) {
				co_await nudge(pool, *server, path, *holders, bound);   // deleted already: its holders are asked again
				co_return false;
			}
			const auto holders = holders_of(*read.record);
			auto committed = co_await server->replace_attributes(path, read.stamp(), cluster::tombstone(holders),
				bound.deadline());
			if (committed.outcome == cluster::membership::AttributesAnswer::Outcome::unknown) {
				unanswered(path, "the delete (its outcome is unknown: a retry deletes it or finds it deleted)");
			}
			if (committed.outcome == cluster::membership::AttributesAnswer::Outcome::conflict) {
				continue;
			}
			co_await at("committed");
			co_await nudge(pool, *server, path, holders, bound);
			co_return true;
		}
		if (!own) {
			throw engine::Error(engine::errc::not_available, strings::format("The delete of index {} kept conflicting at the root: nothing is deleted", repr(path)));
		}
	}

	std::vector<std::string> keys;
	const auto endpoints = co_await XapiandManager::resolve_index_endpoints(Endpoint(path), false);
	for (const auto& endpoint : endpoints) {
		if (!endpoint.is_local()) {
			THROW(ClientError, "Index {} has a shard on another node: only a node's own indexes are deleted", repr(path));
		}
		keys.push_back(endpoint.path);
	}
	co_return co_await drop_here(pool, path, std::move(keys), std::move(cancel), bound);
}


task::task<bool>
index_delete::drop_here(DatabasePool& pool, const std::string& path, std::vector<std::string> keys, task::cancel_token cancel, cluster::WaitBound bound)
{
	auto gate = co_await pool.gates().remove(path);
	// The intent names each key's live group, and only keys with one: a resume drops what was there when the delete
	// began, never an index created after a failed finish released the gate. This delete's own work takes every key; a
	// key with no group yet (an open in flight) is dropped by its pin, keyed by none.
	index_delete::Intent intent;
	intent.path = path;
	intent.keys = std::move(keys);
	co_await in_chore(pool, [&] {
		index_delete::Intent named;
		named.path = path;
		for (const auto& key : intent.keys) {
			const auto group = pool.live_group(key);
			intent.groups.push_back(group);
			if (group != 0) {
				named.keys.push_back(key);
				named.groups.push_back(group);
			}
		}
		intent.file = index_delete::write_intent(pool.dropped_directory(), named);
	});
	const bool first = co_await begin_holding(pool, intent, cancel, bound, true);
	auto finishing = std::make_shared<Finishing>();
	pool.run_detached([](DatabasePool& pool, IndexGates::hold gate, index_delete::Intent intent, bool first, std::shared_ptr<Finishing> finishing) -> task::task<void> {
		bool found = false;
		std::exception_ptr failure;
		try {
			found = co_await finish_rest(pool, intent, first);
		} catch (...) {
			failure = std::current_exception();
			L_INFO("The delete of index {} did not finish: {}; its intent stays for a retry or the next start", repr(intent.path), failure_text());
		}
		if (failure) {
			forget_caches(intent.path);   // a create after the gate reads the settings anew
		}
		gate.release();
		finishing->end(found, std::move(failure));
	}(pool, std::move(gate), intent, first, finishing));
	std::optional<task::deadline<engine::Host>> expiry;
	if (auto* host = engine::Host::current(); host != nullptr && bound.requested()) {
		expiry.emplace(*host, bound.deadline(), cancel);
		cancel = expiry->token();
	}
	{
		task::cancel_callback woken(cancel, [f = finishing.get()] { f->finished.set(); });
		co_await finishing->finished;
	}
	if (!finishing->done.load(std::memory_order_acquire)) {
		if (expiry && expiry->expired()) {
			throw engine::Error(engine::errc::timeout, strings::format("The delete of index {} began and did not finish by the request's deadline: it finishes on its own, and a retry finds it deleted", repr(path)));
		}
		throw task::cancelled{};
	}
	if (finishing->failure) {
		failed_past_drop(path, finishing->failure);
	}
	co_return finishing->found;
}


void
index_delete::met(DatabasePool& pool, const std::string& path, const std::vector<std::uint64_t>& holders)
{
	auto* server = cluster_of(path);
	if (server == nullptr || std::find(holders.begin(), holders.end(), server->node()) == holders.end()) {
		return;
	}
	{
		std::lock_guard<std::mutex> lk(leaving_mtx);
		if (!leaving.insert(path).second) {
			return;
		}
	}
	pool.run_detached([](DatabasePool& pool, cluster::Server& server, std::string path) -> task::task<void> {
		try {
			co_await leave(pool, server, path, cluster::unrequested);   // detached: the request has its answer
		} catch (...) {
			L_INFO("This node's leave of index {} did not finish: {}", repr(path), failure_text());
		}
		std::lock_guard<std::mutex> lk(leaving_mtx);
		leaving.erase(path);
	}(pool, *server, path));
}


task::task<bool>
index_delete::gone(DatabasePool& pool, const std::string& path, const std::vector<std::uint64_t>& holders, cluster::WaitBound bound)
{
	auto* server = cluster_of(path);
	if (server == nullptr) {
		co_return true;
	}
	co_await nudge(pool, *server, path, holders, bound);   // each holder answers, or its ask passes its deadline
	const auto read = co_await server->read(path, bound);
	co_return read.outcome == cluster::membership::RootRead::Outcome::absent ||
		(read.outcome == cluster::membership::RootRead::Outcome::present && !cluster::tombstoned(read.record->attributes));
}


task::task<void>
index_delete::reconcile(DatabasePool& pool)
{
	auto* server = XapiandManager::manager(true)->cluster_server.get();
	if (server == nullptr) {
		co_return;
	}
	const auto stopping = server->stopping();   // the server's stop ends the retries at once
	for (int attempt = 0; attempt < 30 && !stopping.requested(); ++attempt) {
		if (attempt != 0 && !co_await task::sleep_for(std::chrono::seconds(1), stopping)) {
			break;
		}
		auto paths = co_await server->tombstones(cluster::unrequested);   // a start's reconcile: no request waits on it
		if (!paths) {
			continue;
		}
		bool all = true;
		for (const auto& path : *paths) {
			try {
				co_await leave(pool, *server, path, cluster::unrequested);
				L_INFO("Left the deleted index {}", repr(path));
			} catch (...) {
				all = false;
				L_INFO("The leave of the deleted index {} did not finish: {}", repr(path), failure_text());
			}
		}
		if (all) {
			co_return;
		}
	}
	L_WARNING("This node did not leave every deleted index it holds: its next start, or a request that meets one, leaves it");
}


task::task<void>
index_delete::finish(DatabasePool& pool, IndexGates::hold gate, Intent intent)
{
	L_INFO("Finishing the {} of the index {}", intent.leave ? "leave" : "delete", repr(intent.path));
	try {
		co_await finish_holding(pool, intent, {}, cluster::unrequested, false);   // a resumed intent: no request waits on it
	} catch (...) {
		L_EXC("The delete of the index {} did not finish: its intent stays for the next start", repr(intent.path));
	}
	gate.release();
}
