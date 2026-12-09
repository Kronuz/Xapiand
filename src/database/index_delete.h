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

#pragma once

// Deleting an index whole (DELETE, docs/mechanisms/index-delete.md): the gate that orders a delete against the
// index's writes, the durable intent a start finishes, and the routine the view and the start both run.

#include <atomic>               // for std::atomic
#include <cstddef>              // for std::size_t
#include <functional>           // for std::function, std::less
#include <map>                  // for std::map
#include <memory>               // for std::shared_ptr
#include <mutex>                // for std::mutex
#include <string>               // for std::string
#include <string_view>          // for std::string_view
#include <vector>               // for std::vector

#include "task.hh"              // for task::task, task::event, task::cancel_token

class DatabasePool;

namespace kronuz::journal {
class PosixIO;
}


// A gate per index path, there only while something holds or awaits it: a write holds it shared, a delete
// exclusive. A waiting delete stops new writes, so writes cannot starve it; a read holds nothing and only waits
// while a delete holds or awaits its path.
class IndexGates {
public:
	class hold {
	public:
		hold() = default;
		hold(hold&& other) noexcept;
		hold& operator=(hold&& other) noexcept;
		hold(const hold&) = delete;
		hold& operator=(const hold&) = delete;
		~hold() { release(); }

		const std::string& path() const noexcept { return path_; }
		void release() noexcept;

	private:
		friend class IndexGates;
		hold(IndexGates* gates, std::string path, bool exclusive) noexcept;
		IndexGates* gates_ = nullptr;
		std::string path_;
		bool exclusive_ = false;
	};

	// Held by a write to the index at `path`, from before its resolve to the end of its request.
	task::task<hold> write(std::string path);
	// Held by a write a request learns of while it holds another gate (a foreign schema's index): it waits only while
	// a delete holds `path`, never behind one that awaits it, so it cannot close a cycle of waits.
	task::task<hold> enter(std::string path);
	// Held by a delete of the index at `path`, once the writes that hold it have ended.
	task::task<hold> remove(std::string path);
	// Held by a delete at once, where nothing can hold the gate yet (a start's pending delete).
	hold claim(std::string path);
	// Waits while a delete holds or awaits `path`: a read sees the index before the delete or after it.
	task::task<void> pass(std::string_view path);

	// Whether a delete holds `path`: nothing may create the index there now.
	bool deleting(std::string_view path) const;

	// The paths with a gate now.
	std::size_t size() const;

private:
	struct entry {
		std::size_t writers = 0;    // holding it shared
		std::size_t removers = 0;   // awaiting it exclusive
		bool removing = false;      // held exclusive
		std::shared_ptr<task::event> changed;   // set, and replaced, when the entry changes; what waiters await
		bool idle() const noexcept { return writers == 0 && removers == 0 && !removing; }
	};

	mutable std::mutex mtx_;
	std::map<std::string, entry, std::less<>> entries_;   // under mtx_
	std::atomic<std::size_t> removes_{0};                  // deletes holding or awaiting a gate; read by pass()

	void release(const std::string& path, bool exclusive) noexcept;
	// The event a waiter of `e` awaits (under mtx_).
	static std::shared_ptr<task::event> waiting(entry& e);
	// Takes `e`'s event for the caller to set once the lock is released (under mtx_).
	static std::shared_ptr<task::event> changed(entry& e) noexcept;
};


namespace index_delete {

// Test seam: awaited at each step of a delete (`intent`, `shard` after each shard's drop, `dropped`, `settings`,
// `forgotten`, `removed`); a crash test kills the process there.
inline std::function<task::task<void>(std::string_view step)> step;

// Deletes the index at `path` whole, holding its gate: its shards, then its settings documents, then what the
// process caches of it, between a synced intent written before and removed after. False when nothing of it was
// there. A shard on another node raises ClientError. In a cluster the receiving node coordinates: every other node
// the root's record names drops its replicas first (a relayed DELETE, run here with `coordinator` false: no record,
// no relays), then this node's, then the record goes; a node that does not answer raises not_available, the record
// kept, so a retry finishes the delete.
task::task<bool> run(DatabasePool& pool, const std::string& path, task::cancel_token cancel = {}, bool coordinator = true);

// A delete a start found pending: its index's path and shard keys, as its intent recorded them.
struct Intent {
	std::string path;
	std::vector<std::string> keys;
	std::string file;
};

// Writes the intent before anything of its index is deleted, as strata's files are written under the flush mode: the
// bytes ordered before the name, the name before the delete's first drop. Returns its file.
std::string write_intent(const std::string& dropped, const Intent& intent);

// The whole intents in the deleted indexes' directory `dropped`. One that is not whole (no seal, or a CRC that does
// not match) is left as it is, with a warning: no delete resumes from it.
std::vector<Intent> intents(const std::string& dropped);

// Test seam: called on each IO an intent's write or removal builds, before it opens a file.
inline std::function<void(kronuz::journal::PosixIO& io)> intent_io;

// Whether `name`, a file in the deleted indexes' directory, is an intent's.
bool intent_file(std::string_view name) noexcept;

// Finishes a delete a start found pending, holding its gate (claimed before anything was served).
task::task<void> finish(DatabasePool& pool, IndexGates::hold gate, Intent intent);

}  // namespace index_delete
