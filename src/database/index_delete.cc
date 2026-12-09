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

#include <chrono>                          // for std::chrono::seconds
#include <cstdint>                         // for std::uint64_t
#include <exception>                       // for std::exception_ptr, std::rethrow_exception
#include <filesystem>                      // for std::filesystem
#include <fstream>                         // for std::ifstream
#include <iterator>                        // for std::istreambuf_iterator
#include <optional>                        // for std::optional
#include <set>                             // for std::set
#include <utility>                         // for std::exchange, std::move

#include "cluster/server.h"                // for cluster::Server
#include "completion/posix.h"              // for kronuz::journal::PosixIO, kronuz::journal::File
#include "crc32c/crc32c.hh"                // for kronuz::crc32c::crc32c
#include "database/handler.h"              // for DatabaseHandler
#include "database/pool.h"                 // for DatabasePool
#include "database/schemas_lru.h"          // for SchemasLRU::forget
#include "database/utils.h"                // for UNKNOWN_REVISION
#include "endpoint.h"                      // for Endpoint
#include "engine/error.h"                  // for engine::Error, engine::errc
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

constexpr std::string_view intent_prefix = "index.";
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

// The intent's file name: the path's FNV-1a hash, so a name of any length fits.
std::string
intent_name(std::string_view path)
{
	std::uint64_t h = 0xcbf29ce484222325ULL;
	for (const unsigned char c : path) {
		h = (h ^ c) * 0x100000001b3ULL;
	}
	return strings::format("{}{:016x}", intent_prefix, h);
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
	for (const auto& key : intent.keys) {
		content += key + "\n";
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
		(first ? intent.path : intent.keys.emplace_back()) = std::string(line);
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

// Every other node the root's record of `path` names drops its replicas, through a relayed DELETE (forward_write to
// that node, served there by `run` with no coordinator). True when the root records the index. A node the directory
// holds down, or one that does not answer 2xx or 404, raises not_available: the record stays for the retry.
task::task<bool>
drop_elsewhere(const std::string& path)
{
	auto* server = XapiandManager::manager(true)->cluster_server.get();
	if (server == nullptr || node_local(path)) {
		co_return false;
	}
	const auto home = task::current();
	const auto shards = co_await server->shards(path);
	std::set<cluster::NodeId> nodes;
	for (const auto& shard : shards) {
		nodes.insert(shard.replicas.begin(), shard.replicas.end());
	}
	nodes.erase(server->node());
	cluster::rpc::Relayed relay;
	relay.verb = "DELETE";
	relay.path = "/" + path + "/";
	for (const auto node : nodes) {
		std::string failed;
		if (!server->up(node)) {
			failed = "it is down";
		} else {
			auto asked = co_await server->ask(node, cluster::rpc::Method::forward_write, relay.encode(), cluster::rpc::Clock::now() + std::chrono::seconds(30));
			if (asked.failure) {
				failed = asked.failure->message();
			} else {
				const auto status = cluster::rpc::Answer::decode(asked.envelope).status;
				if (status >= 300 && status != 404) {
					failed = strings::format("it answered {}", status);
				}
			}
		}
		if (!failed.empty()) {
			co_await task::schedule_on{home};
			throw engine::Error(engine::errc::not_available, strings::format("Node {} did not drop its replicas of index {} ({}): it is not deleted", node, repr(path), failed));
		}
	}
	co_await task::schedule_on{home};
	co_return !shards.empty();
}

// The delete past its intent: the other nodes' replicas (a coordinator's), then this node's shards, then the record
// (a coordinator's), then the settings documents, then the caches, then the intent. Every step takes "not found" as
// done, so a start runs it again after a crash anywhere. `cancel` ends only the first drop's wait for its pin, and then
// the delete leaves nothing behind.
task::task<bool>
finish_holding(DatabasePool& pool, const index_delete::Intent& intent, task::cancel_token cancel, bool coordinator)
{
	co_await at("intent");
	bool found = false;
	if (coordinator) {
		std::exception_ptr refused;
		try {
			found = co_await drop_elsewhere(intent.path);
		} catch (...) {
			refused = std::current_exception();
		}
		if (refused) {
			co_await in_chore(pool, [&] { remove_intent(intent.file); });   // nothing here was dropped yet
			std::rethrow_exception(refused);
		}
	}
	bool dropping = found;
	std::exception_ptr cancelled;   // before any drop: the delete leaves nothing, its intent included
	for (const auto& key : intent.keys) {
		try {
			co_await pool.drop_local(Endpoint(key), dropping ? task::cancel_token{} : cancel);
			found = true;
		} catch (const engine::Error& error) {
			if (error.kind != engine::errc::not_found) { throw; }
		} catch (const task::cancelled&) {
			if (dropping) { throw; }
			cancelled = std::current_exception();
			break;
		}
		dropping = true;
		co_await at("shard");
	}
	if (cancelled) {
		co_await in_chore(pool, [&] { remove_intent(intent.file); });
		std::rethrow_exception(cancelled);
	}
	if (coordinator) {
		co_await pool.drop_record(intent.path);
	}
	co_await at("dropped");
	{
		std::vector<std::string> ids{intent.path};
		if (intent.keys.size() > 1) {
			ids.insert(ids.end(), intent.keys.begin(), intent.keys.end());
		}
		DatabaseHandler db_handler(co_await XapiandManager::resolve_index_endpoints(Endpoint{".xapiand/indexes"}, true), DB_OPEN | DB_WRITABLE);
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
	XapiandManager::manager(true)->schemas->forget(intent.path);
	XapiandManager::invalidate_settings(intent.path);
	co_await at("forgotten");
	co_await in_chore(pool, [&] { remove_intent(intent.file); });
	co_await at("removed");
	co_return found;
}

}  // namespace


bool
index_delete::intent_file(std::string_view name) noexcept
{
	return name.starts_with(intent_prefix);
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


task::task<bool>
index_delete::run(DatabasePool& pool, const std::string& path, task::cancel_token cancel, bool coordinator)
{
	L_CALL("index_delete::run({})", repr(path));

	auto gate = co_await pool.gates().remove(path);
	Intent intent;
	intent.path = path;
	for (const auto& endpoint : co_await XapiandManager::resolve_index_endpoints(Endpoint(path), false)) {
		if (!endpoint.is_local()) {
			THROW(ClientError, "Index {} has a shard on another node: only a node's own indexes are deleted", repr(path));
		}
		intent.keys.push_back(endpoint.path);
	}
	co_await in_chore(pool, [&] { intent.file = write_intent(pool.dropped_directory(), intent); });
	co_return co_await finish_holding(pool, intent, std::move(cancel), coordinator);
}


task::task<void>
index_delete::finish(DatabasePool& pool, IndexGates::hold gate, Intent intent)
{
	L_INFO("Finishing the delete of the index {}", repr(intent.path));
	try {
		co_await finish_holding(pool, intent, {}, true);
	} catch (...) {
		L_EXC("The delete of the index {} did not finish: its intent stays for the next start", repr(intent.path));
	}
	gate.release();
}
