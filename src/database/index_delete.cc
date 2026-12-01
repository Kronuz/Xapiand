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

#include <cerrno>                          // for errno
#include <cstdint>                         // for std::uint64_t
#include <exception>                       // for std::exception_ptr, std::rethrow_exception
#include <filesystem>                      // for std::filesystem
#include <fstream>                         // for std::ifstream
#include <system_error>                    // for std::system_error
#include <utility>                         // for std::exchange, std::move

#include <fcntl.h>                         // for open, O_WRONLY
#include <unistd.h>                        // for fsync, write, close, unlink

#include "completion/posix.h"              // for kronuz::journal::PosixIO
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

void
sync_directory(const fs::path& dir)
{
	kronuz::journal::PosixIO(dir.empty() ? fs::path(".") : dir, engine::strata::posix_io_options()).sync_directory();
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

// Writes the intent of deleting `intent.path`, synced, before anything of the index is deleted: one line with the
// path, then one per shard key.
std::string
write_intent(const std::string& dropped, const index_delete::Intent& intent)
{
	const fs::path dir(dropped);
	if (!fs::is_directory(dir)) {
		fs::create_directories(dir);
		sync_directory(dir.parent_path());
	}
	const auto file = (dir / intent_name(intent.path)).string();
	const auto tmp = file + ".tmp";
	std::string content = intent.path + "\n";
	for (const auto& key : intent.keys) {
		content += key + "\n";
	}
	const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		throw std::system_error(errno, std::generic_category(), "Writing " + repr(tmp));
	}
	const char* p = content.data();
	std::size_t left = content.size();
	while (left != 0) {
		const auto n = ::write(fd, p, left);
		if (n < 0) {
			if (errno == EINTR) { continue; }
			const int error = errno;
			::close(fd);
			throw std::system_error(error, std::generic_category(), "Writing " + repr(tmp));
		}
		p += n;
		left -= static_cast<std::size_t>(n);
	}
	if (::fsync(fd) != 0) {
		const int error = errno;
		::close(fd);
		throw std::system_error(error, std::generic_category(), "Syncing " + repr(tmp));
	}
	::close(fd);
	if (::rename(tmp.c_str(), file.c_str()) != 0) {
		throw std::system_error(errno, std::generic_category(), "Renaming " + repr(tmp));
	}
	sync_directory(dir);
	return file;
}

void
remove_intent(const std::string& file)
{
	if (::unlink(file.c_str()) != 0 && errno != ENOENT) {
		throw std::system_error(errno, std::generic_category(), "Removing " + repr(file));
	}
	sync_directory(fs::path(file).parent_path());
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

// The delete past its intent: each shard, then the settings documents, then the caches, then the intent. Every step
// takes "not found" as done, so a start runs it again after a crash anywhere. `cancel` ends only the first drop's wait
// for its pin, and then the delete leaves nothing behind.
task::task<bool>
finish_holding(DatabasePool& pool, const index_delete::Intent& intent, task::cancel_token cancel)
{
	co_await at("intent");
	bool found = false;
	bool dropping = false;
	std::exception_ptr cancelled;   // before any drop: the delete leaves nothing, its intent included
	for (const auto& key : intent.keys) {
		try {
			co_await pool.drop(Endpoint(key), dropping ? task::cancel_token{} : cancel);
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
		Intent intent;
		intent.file = entry.path().string();
		std::ifstream in(intent.file);
		std::string line;
		if (!std::getline(in, intent.path) || intent.path.empty()) {
			L_WARNING("The deleted indexes' directory holds an intent {} without its index: left as it is", repr(intent.file));
			continue;
		}
		while (std::getline(in, line)) {
			if (!line.empty()) {
				intent.keys.push_back(std::move(line));
			}
		}
		found.push_back(std::move(intent));
	}
	return found;
}


task::task<bool>
index_delete::run(DatabasePool& pool, const std::string& path, task::cancel_token cancel)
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
	co_return co_await finish_holding(pool, intent, std::move(cancel));
}


task::task<void>
index_delete::finish(DatabasePool& pool, IndexGates::hold gate, Intent intent)
{
	L_INFO("Finishing the delete of the index {}", repr(intent.path));
	try {
		co_await finish_holding(pool, intent, {});
	} catch (...) {
		L_EXC("The delete of the index {} did not finish: its intent stays for the next start", repr(intent.path));
	}
	gate.release();
}
