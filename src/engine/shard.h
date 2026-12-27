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

#include <cstddef>                 // for std::size_t
#include <cstdint>                 // for std::uint8_t
#include <functional>              // for std::function
#include <memory>                  // for std::unique_ptr
#include <optional>                // for std::optional
#include <span>                    // for std::span
#include <string>                  // for std::string
#include <string_view>             // for std::string_view
#include <typeinfo>                // for std::bad_cast
#include <vector>                  // for std::vector

#include "engine/chores.h"         // for Chores
#include "engine/doc_view.h"       // for DocView
#include "engine/document.h"       // for Document
#include "engine/types.h"          // for docid, rev, termcount, WriteResult
#include "task.hh"                 // for task::task


namespace engine {

// How a commit treats an open transaction.
enum class Transaction : std::uint8_t {
	none,
	flushed,
	unflushed,
};

// What a document write needs beyond the document.
struct WriteArgs {
	// True when the shard is the local copy; false when it is a remote proxy, which versions and
	// numbers documents itself.
	bool local = true;

	// The version the stored document must have; 0 means the document must not exist yet.
	// Empty accepts any.
	std::optional<rev> expected_version;

	// For replace: the keyed document must still be at the id. When it is not, the write is checked as one to no
	// document (an expected version answers version_conflict) and answers errc::doc_not_found instead of creating it.
	bool must_exist = false;

	// The document's changes made before prepare (D3.3): its record when the caller rewrote it (an issued id's, the
	// placed blobs' locators), and an issued id's slot value. Prepare moves them into the PreparedWrite.
	std::optional<std::string> record;
	std::string id_slot;

	// Called once the target document and its new version are known, with the record the write stores so far: the
	// record it returns replaces it (the version embedded in the data), none keeps it. It may set the result's term.
	// It never changes the document.
	std::function<std::optional<std::string>(const Document&, std::string_view record, WriteResult&)> finalise;
};

// The kind of a document write.
enum class WriteOp : std::uint8_t {
	none,           // nothing to apply: a WAL replay's line the index already holds
	add,            // a new document under a new id
	replace,        // the document at an id
	replace_key,    // the document holding a key
	erase,          // the document at an id, removed
	erase_key,      // the document holding a key, removed
};

// A write once prepared (cluster-release D3): where it lands, what the index must hold for it to apply, and the
// changes it makes to its document, which prepare and apply never write into the document itself (D3.3):
// Document::serialize_into writes them into the log form. Applying it is a function of these and the index.
struct PreparedWrite {
	WriteOp op = WriteOp::none;
	docid did = 0;                // the id it addresses or lands at
	std::string key;              // the key it addresses (replace_key, erase_key), the document's key for replace_key
	std::optional<rev> expected;  // the version apply requires the target to have; 0 means absent
	WriteResult result;           // the id, version and key term it lands at; the version is the document's stamp
	std::optional<std::string> record;   // the record the write stores, when not the document's own
	std::string id_slot;          // an issued id's slot value (DB_SLOT_ID), empty for none
	bool replayed = false;        // a WAL replay's line (its crash point)
};

// What a shard knows about itself, read in one call.
struct Stats {
	std::string uuid;
	rev revision = 0;
	docid lastdocid = 0;
	doccount doc_count = 0;
	std::uint64_t total_length = 0;
	termcount doclen_lower = 0;
	termcount doclen_upper = 0;
	double avlength = 0;
	bool has_positions = false;
};

// A term by its field's name and bytes, for term_statistics.
struct TermName {
	std::string_view field;
	std::string_view term;
};

// How often a term occurs: the documents that hold it and the sum of its frequencies.
struct TermStatistics {
	doccount df = 0;
	std::uint64_t cf = 0;
	bool operator==(const TermStatistics&) const = default;
};

// The statistics relevance weights read, as of one snapshot: the documents and each term's
// frequencies, deleted documents included until a merge drops them, as scoring counts them.
struct TermStatisticsResult {
	doccount doc_count = 0;
	std::vector<TermStatistics> terms;    // one per term asked, in that order
};

// The engine's own integrity check of a shard. `errors` counts what the check found; `failure` says why the
// check could not run or did not pass.
struct CheckResult {
	std::size_t errors = 0;
	std::string failure;
};

// Called for each document of a scan; the view and its strings are valid only during the call.
using ScanSink = std::function<void(const DocView&)>;

// One shard of an index: the write, read and lifecycle slice. Every operation that can block on I/O
// returns a task. The referenced arguments must outlive the task. Writes, refreshes, commits and the
// other operations that change the index are made by one task at a time: the host serializes them (the
// index's turn). Reads (find_key, get, scan, stats, metadata, doc_count and search) take no turn: each
// reads one published view of the index, as of the last refresh, and never waits for a write. The written
// reads (written_key, written_count) are made in the turn and read what the writes applied, flushed or not.
class Shard {
public:
	virtual ~Shard() = default;

	// A write is a prepare and an apply. Prepare checks it against the index as the writes left it, resolves
	// its id and version, and finalises it into the PreparedWrite; it changes neither the index nor `doc` (null
	// for an erase). Apply writes it, refusing it when the index no longer holds what prepare expected
	// (version_conflict), with the document its log form carries (Document::logged, D3.3). A replicated shard
	// prepares on the leader and applies the prepared write, with the log form's bytes, on every voter.
	virtual task::task<PreparedWrite> prepare(WriteOp op, docid did, const std::string& key, Document* doc, WriteArgs args) = 0;
	virtual task::task<WriteResult> apply(const PreparedWrite& prepared, Document* doc) = 0;

	// Appends a document under a new id.
	task::task<WriteResult> add(Document& doc, WriteArgs args) {
		return write(WriteOp::add, 0, std::string(), &doc, std::move(args));
	}

	// Replaces the document with that id, creating it if absent.
	task::task<WriteResult> replace(docid did, Document& doc, WriteArgs args) {
		return write(WriteOp::replace, did, std::string(), &doc, std::move(args));
	}

	// Replaces the document holding the key term, creating it if absent.
	task::task<WriteResult> replace_by_key(const std::string& key, Document& doc, WriteArgs args) {
		return write(WriteOp::replace_key, 0, key, &doc, std::move(args));
	}

	// Removes a document; the version check is skipped when expected_version is empty.
	task::task<void> erase(docid did, bool local, std::optional<rev> expected_version) {
		WriteArgs args;
		args.local = local;
		args.expected_version = expected_version;
		co_await write(WriteOp::erase, did, std::string(), nullptr, std::move(args));
	}

	// Removes the document holding the key term and returns its id.
	task::task<docid> erase_by_key(const std::string& key, bool local, std::optional<rev> expected_version) {
		WriteArgs args;
		args.local = local;
		args.expected_version = expected_version;
		co_return (co_await write(WriteOp::erase_key, 0, key, nullptr, std::move(args))).did;
	}

	virtual task::task<void> commit(Transaction transaction) = 0;
	virtual task::task<void> begin_transaction(bool flushed) = 0;
	virtual task::task<void> commit_transaction() = 0;
	virtual task::task<void> cancel_transaction() = 0;

	virtual task::task<void> set_metadata(const std::string& key, const std::string& value) = 0;
	virtual task::task<void> add_spelling(const std::string& word, termcount increment) = 0;
	virtual task::task<termcount> remove_spelling(const std::string& word, termcount decrement) = 0;

	// Reopens at the latest revision; false when it was already the latest.
	virtual task::task<bool> reopen() = 0;

	// Counts and bounds as of the shard's current snapshot.
	virtual task::task<Stats> stats() = 0;

	// The frequencies of the terms as the shard's relevance weights read them, from one snapshot.
	virtual task::task<TermStatisticsResult> term_statistics(std::span<const TermName> terms) = 0;

	// The id of the document holding the key term; 0 when none does.
	virtual task::task<docid> find_key(const std::string& key) = 0;

	// Where a write places a document, read in the index's turn with no refresh: the id of the document
	// holding the key term (0 when none does) and the live documents, as the writes left them.
	virtual task::task<docid> written_key(const std::string& key) = 0;
	virtual task::task<doccount> written_count() = 0;

	// One stored document; raises doc_not_found when there is none.
	virtual task::task<std::unique_ptr<DocView>> get(docid did) = 0;

	// Calls the sink for every document with an id of at least `from`, in id order.
	virtual task::task<void> scan(docid from, const ScanSink& sink) = 0;

	// A metadata value (empty when absent) and every metadata key.
	virtual task::task<std::string> metadata(const std::string& key) = 0;
	virtual task::task<std::vector<std::string>> metadata_keys() = 0;

	// Host mode (a shard opened with a Chores): the device work of a write is a chore, and a read
	// sees what was applied only after refresh(). dirty() tells whether something was applied since.
	virtual bool dirty() const noexcept = 0;
	virtual task::task<void> refresh() = 0;

	// Housekeeping of an idle index: publishes finished merges and frees what is queued for removal.
	virtual task::task<void> reclaim() = 0;
	virtual std::size_t merges_pending() const noexcept = 0;

	// Changes where the device work of later calls runs (a host switches from inline to its pool once the
	// index is opened and its log replayed). Call it when no call is in flight.
	virtual void use_chores(Chores* chores) noexcept = 0;

	// Commits what is pending and releases the index; later calls raise `closed`. It ends when the
	// readers that hold a view of the index have let go of it, or raises `busy` when they do not in time.
	// A host that serializes operations on the index calls the two halves apart: begin_close under its
	// turn, finish_close after it released the turn, so a close never holds the turn while readers drain.
	task::task<void> close() {
		if (!co_await begin_close()) {
			co_await finish_close();
		}
	}

	// Commits what is pending and stops new readers. True when no reader held a view and the index is
	// released; false when finish_close must wait for the readers.
	virtual task::task<bool> begin_close() = 0;

	// Waits for the readers that hold a view to let go of it (`busy` when they do not in time), then
	// releases the index. It needs no turn: after begin_close nothing else uses the index.
	virtual task::task<void> finish_close() = 0;

	// The integrity check of the open index (a chore, under the host's turn).
	virtual task::task<CheckResult> check() = 0;

	// Cheap state of a local shard, read from memory.
	virtual rev revision() const = 0;
	virtual doccount doc_count() const = 0;
	virtual std::string uuid() const = 0;

private:
	task::task<WriteResult> write(WriteOp op, docid did, std::string key, Document* doc, WriteArgs args) {
		const auto prepared = co_await prepare(op, did, key, doc, std::move(args));
		if (doc == nullptr || prepared.op == WriteOp::none) {
			co_return co_await apply(prepared, doc);
		}
		auto logged = doc->logged(prepared);
		co_return co_await apply(prepared, &logged);
	}
};

}  // namespace engine
