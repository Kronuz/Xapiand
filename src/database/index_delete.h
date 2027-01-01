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
#include <chrono>               // for std::chrono::milliseconds
#include <cstdint>              // for std::uint64_t
#include <cstddef>              // for std::size_t
#include <functional>           // for std::function, std::less
#include <map>                  // for std::map
#include <memory>               // for std::shared_ptr
#include <mutex>                // for std::mutex
#include <string>               // for std::string
#include <string_view>          // for std::string_view
#include <utility>              // for std::move
#include <vector>               // for std::vector

#include "cluster/deadline.h"   // for cluster::WaitBound
#include "task.hh"              // for task::task, task::event, task::cancel_token

class DatabasePool;

namespace engine {
class Host;
}

namespace kronuz::journal {
class PosixIO;
}


// A gate per index path, there only while something holds or awaits it: a write holds it shared, a delete
// exclusive. A waiting delete stops new writes, so writes cannot starve it; a read holds nothing and only waits
// while a delete holds or awaits its path. A waiter ends by its bound's deadline (busy, a 503) or its token
// (docs/mechanisms/request-deadline.md, "The index gate's waits end"); an `unrequested` one by its token alone.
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

	// The deadlines' timers run on `timers` (the pool's control loop).
	explicit IndexGates(engine::Host& timers) noexcept : timers_(timers) {}
	engine::Host& timers() const noexcept { return timers_; }

	// Held by a write to the index at `path`, from before its resolve to the end of its request.
	task::task<hold> write(std::string path, cluster::WaitBound bound, task::cancel_token cancel);
	// Held by a write a request learns of while it holds another gate (a foreign schema's index): it waits only while
	// a delete holds `path`, never behind one that awaits it, so it cannot close a cycle of waits.
	task::task<hold> enter(std::string path, cluster::WaitBound bound, task::cancel_token cancel);
	// Held by a delete of the index at `path`, once the writes that hold it have ended.
	task::task<hold> remove(std::string path, cluster::WaitBound bound, task::cancel_token cancel);
	// Held by a delete at once, where nothing can hold the gate yet (a start's pending delete).
	hold claim(std::string path);
	// Waits while a delete holds or awaits `path`: a read sees the index before the delete or after it.
	task::task<void> pass(std::string_view path, cluster::WaitBound bound, task::cancel_token cancel);
	// Whether no delete holds or awaits any gate: a read passes every gate at once (pass's first load).
	bool quiet() const noexcept { return removes_.load(std::memory_order_acquire) == 0; }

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

	engine::Host& timers_;
	mutable std::mutex mtx_;
	std::map<std::string, entry, std::less<>> entries_;   // under mtx_
	std::atomic<std::size_t> removes_{0};                  // deletes holding or awaiting a gate; read by pass()

	void release(const std::string& path, bool exclusive) noexcept;
	// The event a waiter of `e` awaits (under mtx_).
	static std::shared_ptr<task::event> waiting(entry& e);
	// Takes `e`'s event for the caller to set once the lock is released (under mtx_).
	static std::shared_ptr<task::event> changed(entry& e) noexcept;
	// Awaits `wait`, `path`'s event, until it is set or `token` is requested: the token's callback takes the event from
	// the entry while it is still the entry's and sets it, so the entry's other waiters wake and wait on a fresh one.
	task::task<void> await(std::string_view path, std::shared_ptr<task::event> wait, const task::cancel_token& token);
};


namespace index_delete {

// Test seam: awaited at each step of a delete (`intent`, `shard` after each shard's drop, `dropped`, `settings`,
// `forgotten`, `removed`; a leave's `acking`, under its gate, before its ack; `absent`, a cluster delete that read no
// record, before it answers; `tombstoning`, before each tombstone send; `unknown`, after one answered unknown); a
// crash test kills the process there.
class Seam {
public:
	using Fn = std::function<task::task<void>(std::string_view step)>;

	Seam& operator=(Fn fn) {
		auto held = fn ? std::make_shared<Fn>(std::move(fn)) : nullptr;
		std::lock_guard lk(mtx_);
		fn_ = std::move(held);
		return *this;
	}
	Seam& operator=(std::nullptr_t) { return *this = Fn{}; }
	explicit operator bool() const { return static_cast<bool>(held()); }

	// Keeps the callable alive until its coroutine ends, so a test may clear the seam while a step is suspended.
	task::task<void> operator()(std::string_view at) const {
		if (const auto fn = held()) {
			co_await (*fn)(at);
		}
	}

private:
	std::shared_ptr<Fn> held() const {
		std::lock_guard lk(mtx_);
		return fn_;
	}

	mutable std::mutex mtx_;
	std::shared_ptr<Fn> fn_;
};
inline Seam step;

// Test seam: awaited by a delete's gate wait with its path once it counts itself (later writes wait behind it) and
// before its first check, so a test holds it awake past its deadline.
inline Seam counted;

// Test seam: called with each peer holder a nudge asks to leave and the ask's deadline, before the ask (a holder down
// is not asked).
inline std::function<void(std::uint64_t node, std::chrono::steady_clock::time_point deadline)> asking;

// Test seam: asked at each send of a root write conditioned on a stamp (`tombstone`, a delete's; `ack`, a leave's;
// `schema`, a schema save) with its index's path, the send's number in its write (0 first) and its deadline:
// `committed` sends it and drops its answer as unknown, `lost` answers unknown unsent. Unset by a test, it is the
// process's switch XAPIAND_ROOT_WRITE_FAULT (`committed` or `lost`): each tombstone's first send.
enum class Fault : std::uint8_t { none, committed, lost };
extern std::function<Fault(std::string_view write, std::string_view path, int send, std::chrono::steady_clock::time_point deadline)> fault;

// Send `n` of a root write, `send()`, under `fault`; a send after the first is never made past `deadline`: unknown.
template <typename Answer, typename Send>
task::task<Answer> send_root_write(std::string_view write, std::string_view path, int n, std::chrono::steady_clock::time_point deadline, Send send)
{
	if (n > 0 && std::chrono::steady_clock::now() >= deadline) {
		co_return Answer{};
	}
	const auto injected = fault ? fault(write, path, n, deadline) : Fault::none;
	if (injected == Fault::lost) {
		co_return Answer{};
	}
	auto answer = co_await send();
	co_return injected == Fault::committed ? Answer{} : std::move(answer);
}

// Deletes the index at `path` whole. A recorded index, a cluster of one's included, is a committed intent (docs/design/
// shard-group-host/routed-write.md, "The cluster delete"): one root write tombstones the record, no gate held, and each
// holder named leaves (`leave`); false when the record is a tombstone already. `coordinator` false is a holder asked to
// leave (a relayed DELETE): false when the tombstone does not name it. A root that reads no record answers false and
// touches nothing (N9). A root that does not answer raises not_available before anything is dropped. A tombstone, or
// a leave's ack, answered unknown is read back within `bound`: a tombstone, no record or a record made anew is the
// delete made (true), as after a tombstone that conflicted; a tombstone no longer naming this node is the ack made;
// else it is sent once more at the stamp read, and a second unknown raises not_available. A record naming no member
// raises internal. A node-local index (or a pool with no cluster server) is deleted by path, its replicas
// all here (a shard on another node raises ClientError), inline under its gate held to its end: its intent, its
// shards, its settings documents, its caches, then the intent removed. Its first pin waits by `bound` or `cancel`,
// and then nothing is dropped (not_available, or task::cancelled) and no intent is left; a failure past it keeps the
// intent for the next start and raises internal. Its intent names each key's live group, so a resume never deletes
// an index created after it.
task::task<bool> run(DatabasePool& pool, const std::string& path, cluster::WaitBound bound, task::cancel_token cancel = {}, bool coordinator = true);

// A request at this node met `path`'s tombstone naming `holders`: when this node is one, it leaves, detached, one
// leave per path at a time.
void met(DatabasePool& pool, const std::string& path, const std::vector<std::uint64_t>& holders);

// Asks `path`'s tombstone `holders` to leave and waits for their answers (each by `bound`, a peer's ask by 5 s at most;
// this node's leave only when none runs here already), then reads the record: true once the tombstone is gone. It never sleeps: a request's reactor has no timers.
task::task<bool> gone(DatabasePool& pool, const std::string& path, const std::vector<std::uint64_t>& holders, cluster::WaitBound bound);

// A start's leaves: every index whose tombstone names this node, retried each second for 30 s while the root does not
// answer or a leave fails, and never past the cluster server's stop.
task::task<void> reconcile(DatabasePool& pool);

// A holder's local delete a start found pending (a leave, or a node-local delete): its index's path and shard keys,
// as its intent recorded them. It never touches the record.
struct Intent {
	std::string path;
	std::vector<std::string> keys;
	std::vector<std::uint64_t> groups;   // per key, the group its drop is keyed by (none 0 on disk; 0 in memory: any)
	std::string file;
};

// Writes the intent before anything of its index is deleted, as strata's files are written under the flush mode: the
// bytes ordered before the name, the name before the delete's first drop. Returns its file.
std::string write_intent(const std::string& dropped, const Intent& intent);

// The whole intents in the deleted indexes' directory `dropped`. One that is not whole (no seal, a CRC that does not
// match, a key with no group), or of a kind this version does not run, is left as it is, with a warning: no delete
// resumes from it.
std::vector<Intent> intents(const std::string& dropped);

// Test seam: called on each IO an intent's write or removal builds, before it opens a file.
inline std::function<void(kronuz::journal::PosixIO& io)> intent_io;

// Whether `name`, a file in the deleted indexes' directory, is an intent's.
bool intent_file(std::string_view name) noexcept;

// Finishes a delete a start found pending, holding its gate (claimed before anything was served): its local steps only,
// the record left to the root's tombstone (the start's `reconcile` acks a leave).
task::task<void> finish(DatabasePool& pool, IndexGates::hold gate, Intent intent);

}  // namespace index_delete
