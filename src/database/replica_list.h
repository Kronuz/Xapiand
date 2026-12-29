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

#include <condition_variable>  // for std::condition_variable
#include <cstdint>             // for std::uint8_t, std::uint64_t
#include <filesystem>          // for std::filesystem::path
#include <functional>          // for std::function
#include <map>                 // for std::map
#include <memory>              // for std::shared_ptr, std::unique_ptr
#include <mutex>               // for std::mutex
#include <optional>            // for std::optional
#include <stdexcept>           // for std::runtime_error
#include <string>              // for std::string
#include <string_view>         // for std::string_view
#include <vector>              // for std::vector

#include "completion/io.h"     // for kronuz::journal::IO
#include "journal/journal.h"   // for kronuz::journal::Journal, ArtifactReader


// The node's replica list (docs/design/shard-group-host/start-store.md, L1-L8): for each group this node holds, its
// member incarnation, a state and the index path, in a journal of its own. A start reads it instead of walking the
// data directory; a frame for a closed group finds its path in it (L5). The marker stays the replica's truth (D3)
// once its entry is `live`; a `pending` entry carries the marker's bytes, which a start writes again when a cut lost
// them (L3), and an entry goes after its marker is removed.
class ReplicaList {
public:
	enum class State : std::uint8_t {
		pending = 1,    // its marker may not exist yet
		live = 2,       // its marker was found live after its row
		dropping = 3,   // its tombstone may exist
	};

	struct Entry {
		std::uint64_t group = 0;
		std::uint64_t member = 0;
		State state = State::pending;
		std::string path;
		std::string marker;   // `pending`'s alone: the marker's bytes (L2), which a start writes again (L4)
		bool operator==(const Entry&) const = default;
	};

	// A list whose acknowledged records or checkpoint do not decode: the node stops naming it (Q8).
	class Damaged : public std::runtime_error {
	public:
		using std::runtime_error::runtime_error;
	};
	// A list a running node holds (its owner lock): the offline rebuild refuses it.
	class Busy : public std::runtime_error {
	public:
		using std::runtime_error::runtime_error;
	};

	// Runs a checkpoint off the caller's thread (L6); empty runs it on the thread whose change made it due.
	using Post = std::function<void(std::function<void()>)>;

	// The longest path an entry holds (L2's two-byte length).
	static constexpr std::size_t MAX_PATH = 65535;
	// Changes past the checkpoint that make the next one due: this many, or 1/64 of the list (L6).
	static constexpr std::size_t CHECKPOINT_CHANGES = 4096;

	// Opens the list in `io`'s directory, `name` in its errors, creating it when the directory holds none. Throws
	// Damaged for a list that does not recover.
	ReplicaList(std::shared_ptr<kronuz::journal::IO> io, std::string name, Post post = {});
	// Writes what is queued (stop); a failure is logged, and the next start reads the acknowledged prefix.
	~ReplicaList();

	ReplicaList(const ReplicaList&) = delete;
	ReplicaList& operator=(const ReplicaList&) = delete;

	// Sets (group's) entry. `wait`: returns once it is durable, with every record queued before it in the same batch
	// (L3: a found's and a drop's barrier). Otherwise it is written with the next durable batch, checkpoint or stop.
	// A `pending` entry carries its marker's bytes and no other does: std::invalid_argument otherwise.
	void put(const Entry& entry, bool wait);
	// Removes `group`'s entry, written as an unwaited put is.
	void erase(std::uint64_t group);
	// The `pending` entry this process put for `group` and has not turned `live`. No IO.
	std::optional<Entry> owed(std::uint64_t group);
	// The replica (group, member) this process put `pending` turns `live`, unwaited (L3), its marker durable by then;
	// any other is left as it is. No IO.
	void promote(std::uint64_t group, std::uint64_t member);
	// `group`'s entry: the changes past the checkpoint, else a binary search of the checkpoint's slots (L5).
	std::optional<Entry> lookup(std::uint64_t group);
	// Every entry, in group order, as of the call. Reads the whole checkpoint once: a start's and a rebuild's pass.
	void for_each(const std::function<void(const Entry&)>& fn);
	// Writes every queued record durably.
	void flush();
	// Publishes a checkpoint of the list as of now; the changes made meanwhile stay past it (L6). One at a time.
	void checkpoint();

	// The entries the last checkpoint holds, and the changes past it.
	std::size_t checkpointed();
	std::size_t changes();

	// Test seam: called with no lock held at each step with its name: "batch" and "checkpoint" before each is written,
	// "encoded" once a checkpoint's bytes are made and before it is published.
	std::function<void(std::string_view step)> step;

private:
	struct Base;

	// Appends the queue as one batch; the caller holds the writer's role and `lk`.
	void append_queue(std::unique_lock<std::mutex>& lk);
	// Writes the queue until `ticket` is durable; `lk` holds mtx_.
	void write_until(std::unique_lock<std::mutex>& lk, std::uint64_t ticket);
	// Takes the writer's role: no batch or checkpoint publish runs beside it.
	void acquire_writer(std::unique_lock<std::mutex>& lk);
	void release_writer(std::unique_lock<std::mutex>& lk) noexcept;
	// Queues a record and applies it to the changes past the checkpoint; mtx_ held.
	void queue(const Entry* put, std::uint64_t group);
	// Posts a checkpoint when the changes reached L6's bound and none runs; mtx_ held.
	void maybe_checkpoint(std::unique_lock<std::mutex>& lk);
	void fail_if_fenced() const;
	// The checkpoint, with checkpointing_ taken by its caller; clears it.
	void run_checkpoint();

	std::shared_ptr<kronuz::journal::IO> io_;
	std::string name_;
	Post post_;
	std::unique_ptr<kronuz::journal::Journal> journal_;

	std::mutex mtx_;
	std::condition_variable cv_;
	std::string queue_;                // encoded records not yet written
	std::uint64_t queued_ = 0;         // records queued, ever
	std::uint64_t written_ = 0;        // records durable, ever
	bool writing_ = false;             // a batch or a checkpoint's publish holds the journal
	bool checkpointing_ = false;       // one checkpoint at a time
	bool fenced_ = false;              // a write failed: the journal fenced itself
	std::map<std::uint64_t, std::optional<Entry>> changes_;   // past the checkpoint; nullopt: erased
	std::map<std::uint64_t, Entry> owed_;                     // put `pending` by this process, not yet `live`

	// The journal's one owner (journal.h: "single-owner"): every call into journal_ or the checkpoint's reader holds
	// it, since each one, a read too, updates the journal's session. Taken before mtx_, never while holding it.
	std::mutex journal_mtx_;
	std::unique_ptr<Base> base_;       // the checkpoint's reader and count: changed holding journal_mtx_ and mtx_
};


// What a rebuild listed (Q8 (b)).
struct ReplicaRebuild {
	std::size_t live = 0;                // live markers, listed `live`
	std::size_t dropping = 0;            // tombstones, listed `dropping`
	std::size_t directories = 0;         // directories the walk read
	std::vector<std::string> skipped;    // markers left out, each with why
};

// Q8 (b), offline (`xapiand replicas rebuild`): one walk of the data directory `root` lists every replica by its
// marker, and a fresh list replaces `<root>/<journal>.replicas`. Paths are relative to `root`, as a node's are. Throws
// ReplicaList::Busy while a node holds the list; the old list stays until the fresh one is whole.
ReplicaRebuild rebuild_replica_list(const std::filesystem::path& root, const std::string& journal);
