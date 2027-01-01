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
#include <cstdlib>                         // for std::getenv
#include <exception>                       // for std::exception_ptr, std::rethrow_exception
#include <filesystem>                      // for std::filesystem
#include <fstream>                         // for std::ifstream
#include <iterator>                        // for std::istreambuf_iterator
#include <cassert>                         // for assert
#include <memory>                          // for std::shared_ptr, std::make_shared
#include <mutex>                           // for std::mutex, std::lock_guard
#include <optional>                        // for std::optional
#include <set>                             // for std::set
#include <string>                          // for std::string
#include <string_view>                     // for std::string_view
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
#include "single_flight.h"                 // for SingleFlight
#include "xapiand_exception.h"             // for THROW, ClientError
#include "xapiand_strings.hh"              // for strings::format


// ---- the gates ----

namespace {

// What a gate's waiter ends by: its bound's deadline, armed on `timers`, and its own token; an `unrequested` bound arms
// no deadline (a detached leave waits out the writes, which end by their own bounds).
class Expiry {
public:
	Expiry(engine::Host& timers, const cluster::WaitBound& bound, task::cancel_token cancel) {
		if (bound.requested()) {
			deadline_.emplace(timers, bound.deadline(), cancel);
			token_ = deadline_->token();
		} else {
			token_ = std::move(cancel);
		}
	}

	const task::cancel_token& token() const noexcept { return token_; }

	// The waiter's answer once its token ended the wait: busy (a 503 with Retry-After) past the deadline, else cancelled.
	[[noreturn]] void raise(const std::string& path) const {
		if (token_.reason() == task::cancel_reason::deadline) {
			throw engine::Error(engine::errc::busy, strings::format("Index {} is being deleted: the request's deadline passed at its gate", repr(path)));
		}
		throw task::cancelled{};
	}

private:
	std::optional<task::deadline<engine::Host>> deadline_;
	task::cancel_token token_;
};

}  // namespace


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


task::task<void>
IndexGates::await(std::string_view path, std::shared_ptr<task::event> wait, const task::cancel_token& token)
{
	task::cancel_callback leave(token, [this, path, w = wait.get()] {
		std::shared_ptr<task::event> wake;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			const auto it = entries_.find(path);
			if (it != entries_.end() && it->second.changed.get() == w) {
				wake = changed(it->second);
			}
		}
		if (wake) {
			wake->set();   // else whoever took it sets it
		}
	});
	co_await *wait;
}


// A waiting write or pass changed no count before it acquires: past its token it only stops waiting, and the entry
// stays, held by the delete it waited behind.
task::task<IndexGates::hold>
IndexGates::write(std::string path, cluster::WaitBound bound, task::cancel_token cancel)
{
	const Expiry expiry(timers_, bound, std::move(cancel));
	for (;;) {
		std::shared_ptr<task::event> wait;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			auto& e = entries_[path];
			if (!e.removing && e.removers == 0) {
				++e.writers;
				co_return hold(this, std::move(path), false);
			}
			if (expiry.token().requested()) {
				break;
			}
			wait = waiting(e);
		}
		co_await await(path, std::move(wait), expiry.token());
	}
	expiry.raise(path);
}


task::task<IndexGates::hold>
IndexGates::enter(std::string path, cluster::WaitBound bound, task::cancel_token cancel)
{
	const Expiry expiry(timers_, bound, std::move(cancel));
	for (;;) {
		std::shared_ptr<task::event> wait;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			auto& e = entries_[path];
			if (!e.removing) {
				++e.writers;
				co_return hold(this, std::move(path), false);
			}
			if (expiry.token().requested()) {
				break;
			}
			wait = waiting(e);
		}
		co_await await(path, std::move(wait), expiry.token());
	}
	expiry.raise(path);
}


bool
IndexGates::deleting(std::string_view path) const
{
	std::lock_guard<std::mutex> lk(mtx_);
	const auto it = entries_.find(path);
	return it != entries_.end() && it->second.removing;
}


// A waiting delete leaves as `release` does: under mtx_ it lowers `removers` and `removes_`, takes the entry's event to
// set unlocked (the writes and passes behind it wait on `removers == 0`), and erases the entry once idle.
task::task<IndexGates::hold>
IndexGates::remove(std::string path, cluster::WaitBound bound, task::cancel_token cancel)
{
	const Expiry expiry(timers_, bound, std::move(cancel));
	{
		std::lock_guard<std::mutex> lk(mtx_);
		++entries_[path].removers;
		removes_.fetch_add(1, std::memory_order_acq_rel);
	}
	co_await index_delete::counted(path);
	std::shared_ptr<task::event> wake;
	for (;;) {
		std::shared_ptr<task::event> wait;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			const auto it = entries_.find(path);   // its removers keep it
			auto& e = it->second;
			if (!e.removing && e.writers == 0) {
				--e.removers;
				e.removing = true;
				co_return hold(this, std::move(path), true);
			}
			if (expiry.token().requested()) {
				--e.removers;
				removes_.fetch_sub(1, std::memory_order_acq_rel);
				wake = changed(e);
				if (e.idle()) {
					entries_.erase(it);
				}
				break;
			}
			wait = waiting(e);
		}
		co_await await(path, std::move(wait), expiry.token());
	}
	if (wake) {
		wake->set();
	}
	expiry.raise(path);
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
IndexGates::pass(std::string_view path, cluster::WaitBound bound, task::cancel_token cancel)
{
	if (quiet()) {
		co_return;
	}
	const Expiry expiry(timers_, bound, std::move(cancel));
	while (!quiet()) {
		std::shared_ptr<task::event> wait;
		{
			std::lock_guard<std::mutex> lk(mtx_);
			const auto it = entries_.find(path);
			if (it == entries_.end() || (!it->second.removing && it->second.removers == 0)) {
				co_return;
			}
			if (expiry.token().requested()) {
				break;
			}
			wait = waiting(it->second);
		}
		co_await await(path, std::move(wait), expiry.token());
	}
	if (!quiet()) {
		expiry.raise(std::string(path));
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

constexpr std::string_view leave_prefix = "leave.";    // a holder's local delete: a leave, or a node-local index's delete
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
intent_name(std::string_view path)
{
	std::uint64_t h = 0xcbf29ce484222325ULL;
	for (const unsigned char c : path) {
		h = (h ^ c) * 0x100000001b3ULL;
	}
	return strings::format("{}{:016x}", leave_prefix, h);
}

std::string
seal(std::string_view body)
{
	return strings::format("{}{:08x}\n", intent_seal, kronuz::crc32c::crc32c(body));
}

// Whether `name`, a file in the deleted indexes' directory, is an intent of a kind this version does not run: a
// lowercase word, a dot and sixteen hex digits (maybe a `.tmp`), other than a leave's.
bool
other_intent(std::string_view name)
{
	if (name.ends_with(".tmp")) {
		name.remove_suffix(4);
	}
	const auto dot = name.find('.');
	if (dot == 0 || dot == std::string_view::npos || name.size() - dot - 1 != 16 || name.starts_with(leave_prefix)) {
		return false;
	}
	return std::all_of(name.begin(), name.begin() + dot, [](char c) { return c >= 'a' && c <= 'z'; }) &&
		std::all_of(name.begin() + dot + 1, name.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

// One line with the path, one per shard key and its group, then the seal over them.
std::string
encode(const index_delete::Intent& intent)
{
	std::string content = intent.path + "\n";
	for (std::size_t k = 0; k < intent.keys.size(); ++k) {
		assert(k < intent.groups.size() && intent.groups[k] != 0);
		content += intent.keys[k] + strings::format("\t{:x}", intent.groups[k]) + "\n";
	}
	return content + seal(content);
}

// The intent in `bytes`, or nothing when they are not whole: the seal is missing or does not match, a line is empty,
// or a key names no group.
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
			// A key, then the group its drop is keyed by, after a tab.
			const auto tab = line.rfind('\t');
			if (tab == std::string_view::npos) {
				return std::nullopt;
			}
			intent.keys.emplace_back(line.substr(0, tab));
			std::uint64_t group = 0;
			const auto hex = line.substr(tab + 1);
			const auto [end, ec] = std::from_chars(hex.data(), hex.data() + hex.size(), group, 16);
			if (ec != std::errc{} || end != hex.data() + hex.size() || group == 0) {
				return std::nullopt;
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
	if (index_delete::step) {   // no seam's frame when no test set one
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

// What the process caches of the index at `path`: its schemas and settings.
void
forget_caches(const std::string& path)
{
	XapiandManager::manager(true)->schemas->forget(path);
	XapiandManager::invalidate_settings(path);
}

}  // namespace


bool
index_delete::intent_file(std::string_view name) noexcept
{
	return name.starts_with(leave_prefix);
}


std::string
index_delete::write_intent(const std::string& dropped, const Intent& intent)
{
	const fs::path dir(dropped);
	if (!fs::is_directory(dir)) {
		fs::create_directories(dir);
		sync_directory(dir.parent_path());
	}
	const auto name = intent_name(intent.path);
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
		if (other_intent(name)) {
			L_WARNING("The deleted indexes' directory holds {}, an intent of a kind this version does not run: no delete resumes from it, and its index may be left half-deleted and serving; delete it again (the file is left as it is)", repr(entry.path().string()));
			continue;
		}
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
		found.push_back(std::move(*intent));
	}
	return found;
}


namespace {

using NodeId = std::uint64_t;

constexpr auto nudge_deadline = std::chrono::seconds(5);   // a peer's ask past a request's bound: `unrequested`'s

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

// The local steps past the first drop, unrequested: the first key's drop to its end (`first`: its pin began it), each
// later key's, the settings documents, the caches, then the intent. Every step takes "not found" as done, so a start
// runs it again after a crash anywhere; each drop is keyed by the group its intent names.
task::task<bool>
drop_rest(DatabasePool& pool, const index_delete::Intent& intent, bool first)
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
	co_await at("dropped");
	std::vector<std::string> ids{intent.path};
	if (intent.keys.size() > 1) {
		ids.insert(ids.end(), intent.keys.begin(), intent.keys.end());
	}
	// `.xapiand/indexes` is node-local: its schema never asks the root, so no wait takes this bound.
	DatabaseHandler db_handler(co_await XapiandManager::resolve_index_endpoints(Endpoint{".xapiand/indexes"}, cluster::unrequested, true), cluster::unrequested, DB_OPEN | DB_WRITABLE);
	for (const auto& id : ids) {
		try {
			co_await db_handler.delete_document(id, UNKNOWN_REVISION, false);
			found = true;
		} catch (const engine::Error& error) {
			if (error.kind != engine::errc::not_found && error.kind != engine::errc::doc_not_found) { throw; }
		}
	}
	co_await at("settings");
	forget_caches(intent.path);
	co_await at("forgotten");
	co_await in_chore(pool, [&] { remove_intent(intent.file); });
	co_await at("removed");
	co_return found;
}

// A holder's local delete under its gate, from its intent on (docs/mechanisms/index-delete.md): the first key's pin
// ends by `bound` or `cancel`, and a failure there drops nothing, a `fresh` intent (this delete's own) going with it.
// Past it the rest is unrequested; a failure there keeps the intent and raises internal. True when something of the
// index was there.
task::task<bool>
drop_intent(DatabasePool& pool, const index_delete::Intent& intent, task::cancel_token cancel, cluster::WaitBound bound, bool fresh)
{
	bool first = false;
	std::exception_ptr failure;
	try {
		co_await at("intent");
		if (!intent.keys.empty()) {
			co_await pool.begin_drop(Endpoint(intent.keys[0]), bound, std::move(cancel), intent.groups.empty() ? 0 : intent.groups[0]);
			first = true;
		}
	} catch (const engine::Error& error) {
		if (error.kind != engine::errc::not_found) {
			failure = std::current_exception();
		}
	} catch (...) {
		failure = std::current_exception();
	}
	if (failure) {
		if (fresh) {
			co_await in_chore(pool, [&] { remove_intent(intent.file); });
		}
		std::rethrow_exception(failure);
	}
	std::string why;
	try {
		co_return co_await drop_rest(pool, intent, first);
	} catch (...) {
		why = failure_text();
	}
	forget_caches(intent.path);   // a create after the gate reads the settings anew
	throw engine::Error(engine::errc::internal, strings::format("The delete of index {} began and did not finish ({}): its intent stays for the next start", repr(intent.path), why));
}

// A leave's intent and local steps: each key keyed by the record's group.
task::task<bool>
drop_holding(DatabasePool& pool, const std::string& path, std::vector<std::string> keys, std::vector<std::uint64_t> groups, task::cancel_token cancel, cluster::WaitBound bound)
{
	index_delete::Intent intent;
	intent.path = path;
	intent.keys = std::move(keys);
	intent.groups = std::move(groups);
	co_await in_chore(pool, [&] { intent.file = index_delete::write_intent(pool.dropped_directory(), intent); });
	co_return co_await drop_intent(pool, intent, std::move(cancel), bound, true);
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
// The ack and the erase are replaces at the stamp read, under that gate; an ack answered unknown is read back: a
// tombstone no longer naming this node (or no record) is the ack made, else it is sent once more. False when the
// tombstone does not name this node (left already, or no delete).
task::task<bool>
leave(DatabasePool& pool, cluster::Server& server, const std::string& path, cluster::WaitBound bound)
{
	const NodeId self = server.node();
	int sends = 0;
	int unknowns = 0;   // acks answered unknown: each may have committed, the next read tells
	bool left = false;  // the last such ack was this node's leave
	for (int attempt = 0; attempt < 16; ++attempt) {
		cluster::membership::RootRead read;
		std::vector<NodeId> holders;
		bool mine = false;
		cluster::membership::AttributesAnswer acked;
		{
			auto gate = co_await pool.gates().remove(path, bound, {});
			read = co_await server.read(path, bound);
			if (read.outcome == cluster::membership::RootRead::Outcome::unknown) {
				unanswered(path, unknowns != 0 ? "the leave's ack" : "the leave");
			}
			if (read.outcome != cluster::membership::RootRead::Outcome::present) {
				co_return left;   // absent: erased, by this node's ack when one was answered unknown
			}
			auto named = cluster::tombstone_holders(read.record->attributes);
			if (!named) {
				co_return left;
			}
			holders = std::move(*named);
			mine = std::find(holders.begin(), holders.end(), self) != holders.end();
			if (!mine && !holders.empty()) {
				co_return left;   // not named: left already (by this leave's ack, when it was answered unknown)
			}
			if (unknowns == 2) {
				unanswered(path, "the leave's ack");   // sent twice, neither read back
			}
			if (mine) {
				std::vector<std::uint64_t> groups;
				for (const auto& shard : read.record->shards) {
					groups.push_back(shard.group);
				}
				co_await drop_holding(pool, path, shard_keys(path, *read.record), std::move(groups), {}, bound);
				holders.erase(std::find(holders.begin(), holders.end(), self));
			}
			co_await at("acking");
			// The holders less this node; none left: the replace is the erase (the root stores no empty tombstone).
			// Under the gate: a writer it holds back meets no tombstone that still names this node.
			const auto deadline = bound.deadline();
			acked = co_await index_delete::send_root_write<cluster::membership::AttributesAnswer>("ack", path, sends++, deadline,
				[&] { return server.replace_attributes(path, read.stamp(), cluster::tombstone(std::move(holders)), deadline); });
		}
		if (acked.outcome == cluster::membership::AttributesAnswer::Outcome::unknown) {
			++unknowns;
			left = mine;
			continue;
		}
		if (acked.outcome == cluster::membership::AttributesAnswer::Outcome::applied) {
			co_return mine;
		}
	}
	throw engine::Error(engine::errc::not_available, strings::format("The leave of index {} kept conflicting at the root", repr(path)));
}

std::mutex leaving_mtx;
std::set<std::string, std::less<>> leaving;   // the paths a leave of this node runs for, under leaving_mtx: met joins none
SingleFlight<std::string, bool> leaves;       // this node's leave of a path: one runs, the others join it

// This node's leave of `path`, one per path: a caller while one runs joins it until `token`, and its answer is that
// leave's.
task::task<bool>
leave_once(DatabasePool& pool, cluster::Server& server, const std::string& path, cluster::WaitBound bound, task::cancel_token token)
{
	co_return co_await leaves.run(path, [&]() -> task::task<bool> {
		{
			std::lock_guard<std::mutex> lk(leaving_mtx);
			leaving.insert(path);
		}
		struct Unmark {
			const std::string& path;
			~Unmark() {
				std::lock_guard<std::mutex> lk(leaving_mtx);
				leaving.erase(path);
			}
		} unmark{path};
		co_return co_await leave(pool, server, path, bound);
	}, [] { return std::optional<bool>(); }, std::move(token));
}

// Each holder asked to leave at once, this node inline, no gate held; each answers by `bound`, a peer's ask by 5 s at
// most. This node's leave runs once per path: while one runs (met's, another request's) the nudge joins it by `bound`.
task::task<void>
nudge(DatabasePool& pool, cluster::Server& server, const std::string& path, const std::vector<NodeId>& holders, cluster::WaitBound bound)
{
	std::vector<task::task<void>> asks;
	const auto deadline = std::min(bound.deadline(), std::chrono::steady_clock::now() + nudge_deadline);
	for (const auto node : holders) {
		if (node == server.node()) {
			asks.push_back([](DatabasePool& pool, cluster::Server& server, std::string path, cluster::WaitBound bound) -> task::task<void> {
				const Expiry expiry(pool.gates().timers(), bound, {});
				try {
					co_await leave_once(pool, server, path, bound, expiry.token());
				} catch (...) {
					L_INFO("This node's leave of index {} did not finish: {}", repr(path), failure_text());
				}
			}(pool, server, path, bound));
			continue;
		}
		if (index_delete::asking) {
			index_delete::asking(node, deadline);
		}
		if (server.up(node)) {
			asks.push_back([](cluster::Server& server, NodeId node, std::string path, std::chrono::steady_clock::time_point deadline) -> task::task<void> {
				cluster::rpc::Relayed relay;
				relay.verb = "DELETE";
				relay.path = "/" + path + "/";
				const auto home = task::current();
				auto asked = co_await server.ask(node, cluster::rpc::Method::forward_write, relay.encode(), deadline);
				co_await task::schedule_on{home};
				if (asked.failure) {
					L_INFO("Node {} did not leave index {} when asked ({}): it leaves at its next start or request", node, repr(path), asked.failure->message());
				}
			}(server, node, path, deadline));
		}
	}
	co_await task::when_all(std::move(asks));
}

}  // namespace


// The process's switch for the fault seam (XAPIAND_ROOT_WRITE_FAULT), which a cluster test sets on every node.
std::function<index_delete::Fault(std::string_view, std::string_view, int, std::chrono::steady_clock::time_point)> index_delete::fault = [] {
	const char* text = std::getenv("XAPIAND_ROOT_WRITE_FAULT");
	const std::string_view mode = text != nullptr ? text : "";
	const auto injected = mode == "committed" ? Fault::committed : mode == "lost" ? Fault::lost : Fault::none;
	decltype(index_delete::fault) seam;
	if (injected != Fault::none) {
		seam = [injected](std::string_view write, std::string_view, int send, std::chrono::steady_clock::time_point) {
			return write == "tombstone" && send == 0 ? injected : Fault::none;
		};
	}
	return seam;
}();


task::task<bool>
index_delete::run(DatabasePool& pool, const std::string& path, cluster::WaitBound bound, task::cancel_token cancel, bool coordinator)
{
	L_CALL("index_delete::run({})", repr(path));

	if (auto* server = cluster_of(path)) {
		using Outcome = cluster::membership::RootRead::Outcome;
		constexpr std::string_view unknown_outcome = "the delete (its outcome is unknown: a retry deletes it or finds it deleted)";
		int sends = 0;
		int unknowns = 0;   // tombstones answered unknown: each may have committed, the next read tells
		std::uint64_t sent = 0;   // the group of the record the last tombstone was sent at
		// After any send, unknown or conflict (a write placed whose read found the record moved: maybe its own commit),
		// a tombstone, no record or a record made anew is a delete made: this one's, or a racing one's (204 both).
		for (int attempt = 0; attempt < 16; ++attempt) {
			auto read = co_await server->read(path, bound);
			if (read.outcome == Outcome::unknown) {
				unanswered(path, sends != 0 ? unknown_outcome : "the delete: nothing is deleted");   // the first: before any step
			}
			if (!coordinator) {
				co_return co_await leave(pool, *server, path, bound);   // a peer's ask: its own leave, ordered by the gate (R6)
			}
			if (read.outcome == Outcome::absent) {
				co_await at("absent");
				co_return sends != 0;   // erased since a tombstone was sent; else 404, no step, a create meanwhile kept
			}
			if (auto holders = cluster::tombstone_holders(read.record->attributes)) {
				co_await nudge(pool, *server, path, *holders, bound);   // deleted already: its holders are asked again
				co_return sends != 0;   // this delete's tombstone, or a concurrent one's: deleted either way
			}
			if (sends != 0 && read.stamp().group != sent) {
				co_return true;   // made anew: erased since a tombstone was sent, which only a delete does
			}
			if (unknowns == 2) {
				unanswered(path, unknown_outcome);   // sent twice, neither read back
			}
			const auto holders = holders_of(*read.record);
			if (holders.empty()) {
				// An empty tombstone is the erase: the record would go with its replicas left.
				throw engine::Error(engine::errc::internal, strings::format("The root's record of index {} names no member: it is not deleted", repr(path)));
			}
			co_await at("tombstoning");
			const auto deadline = bound.deadline();
			sent = read.stamp().group;
			auto committed = co_await index_delete::send_root_write<cluster::membership::AttributesAnswer>("tombstone", path, sends++, deadline,
				[&] { return server->replace_attributes(path, read.stamp(), cluster::tombstone(holders), deadline); });
			if (committed.outcome == cluster::membership::AttributesAnswer::Outcome::unknown) {
				++unknowns;   // read again: the tombstone is a replace at the stamp read, so at most one send applies
				co_await at("unknown");
				continue;
			}
			if (committed.outcome == cluster::membership::AttributesAnswer::Outcome::conflict) {
				continue;
			}
			co_await at("committed");
			co_await nudge(pool, *server, path, holders, bound);
			co_return true;
		}
		throw engine::Error(engine::errc::not_available, strings::format("The delete of index {} kept conflicting at the root: nothing is deleted", repr(path)));
	}

	// A node-local index (or a pool with no cluster server): no record, the delete by path, inline under its gate.
	std::vector<std::string> keys;
	const auto endpoints = co_await XapiandManager::resolve_index_endpoints(Endpoint(path), bound);
	for (const auto& endpoint : endpoints) {
		if (!endpoint.is_local()) {
			THROW(ClientError, "Index {} has a shard on another node: only a node's own indexes are deleted", repr(path));
		}
		keys.push_back(endpoint.path);
	}
	auto gate = co_await pool.gates().remove(path, bound, cancel);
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
	co_return co_await drop_intent(pool, intent, std::move(cancel), bound, true);   // the gate held to its end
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
		if (leaving.contains(path)) {
			return;
		}
	}
	pool.run_detached([](DatabasePool& pool, cluster::Server& server, std::string path) -> task::task<void> {
		try {
			co_await leave_once(pool, server, path, cluster::unrequested, {});   // detached: the request has its answer
		} catch (...) {
			L_INFO("This node's leave of index {} did not finish: {}", repr(path), failure_text());
		}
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
				co_await leave_once(pool, *server, path, cluster::unrequested, {});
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
	L_INFO("Resuming the delete of the index {}", repr(intent.path));
	try {
		co_await drop_intent(pool, intent, {}, cluster::unrequested, false);   // a resumed intent: no request waits on it
	} catch (...) {
		L_EXC("The delete of the index {} did not finish: its intent stays for the next start", repr(intent.path));
	}
	gate.release();
}
