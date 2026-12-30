/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 * Copyright (c) 2015-2019 Dubalu LLC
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

#include "config.h"

#include <algorithm>                         // for std::fill, std::max
#include <atomic>                            // for std::atomic
#include <cassert>                           // for assert
#include <chrono>                            // for std::chrono
#include <cstdint>                           // for std::uint64_t
#include <functional>                        // for std::function
#include <memory>                            // for std::shared_ptr, std::make_shared
#include <memory_resource>                   // for std::pmr::memory_resource
#include <mutex>                             // for std::mutex
#include <optional>                          // for std::optional
#include <span>                              // for std::span
#include <stddef.h>                          // for size_t
#include <string>                            // for std::string
#include <string_view>                       // for std::string_view
#include <unordered_map>                     // for std::unordered_map
#include <unordered_set>                     // for std::unordered_set
#include <utility>                           // for std::pair
#include <vector>                            // for std::vector

#include "cluster/deadline.h"               // for cluster::WaitBound
#include "cluster/search.h"                 // for cluster::FanoutResult
#include "database/command.h"                // for Command, CommandBytes, COMMAND_ENTRY_BYTES
#include "database/flags.h"                  // for DB_*
#include "endpoint.h"                        // for Endpoints
#include "engine/callbacks.h"                // for engine::KeyMaker, engine::MatchSpy
#include "engine/chores.h"                   // for engine::Chores
#include "engine/document.h"                 // for engine::Document
#include "engine/query.h"                    // for engine::Query
#include "engine/search.h"                   // for engine::SearchRequest, SearchResult
#include "engine/shard.h"                    // for engine::TermName, TermStatisticsResult
#include "engine/types.h"                    // for engine::WriteResult
#include "msgpack.h"                         // for MsgPack
#include "opts.h"                            // for opts::*
#include "task.hh"                           // for task::task
#include "engine/types.h"                  // for engine::rev, docid


class Data;
class Shard;
class Script;
class Locator;
class Database;
class DatabaseHandler;
class Document;
namespace mlt { struct Similar; }
class Schema;
class SchemasLRU;
struct ct_type_t;
struct query_field_t;
class ChunkedUpload;
struct ShardGroup;
enum class Proposer;

namespace strata::group {
struct answer;
enum class ack : std::uint8_t;
}  // namespace strata::group


engine::docid to_docid(std::string_view document_id);

// Whether a document id is given: a missing or null id, an empty string or false is none; a number is one, 0 included.
bool has_document_id(const MsgPack& document_id);

// The id an object names: its `_id`, or the `_value` of an `_id` map; undefined when it names none.
MsgPack document_id_of(const MsgPack& body);

class Schema;
class DatabaseHandler;

// The prepare of a plain `index` object against `schema`, as a RESTORE's prepare chore runs it.
std::tuple<std::string, engine::Document, MsgPack> prepare_plain(Schema& schema, DatabaseHandler& placement, MsgPack& body, std::size_t seq, std::pmr::memory_resource* resource = std::pmr::get_default_resource());

// The key of a new document whose numeric id the shard issues: a numeric key always has a value after its 'N'.
inline constexpr std::string_view NEW_NUMERIC_KEY = "N";

// Ids route to fixed buckets and buckets to shards (docs/design/one-id.md, D85).
inline constexpr std::size_t ID_BUCKETS = 1024;

// The shard metadata key of its id counter, a MessagePack integer.
inline constexpr std::string_view ID_HIGH_METADATA = "_id_high";

// The largest numeric id with a bucket, the counter's bound: the largest integer every integer id type stores (an
// integer field's `_id` is an int64). The numeric key names every int64 and uint64 exactly (Serialize::id).
inline constexpr std::uint64_t MAX_NUMERIC_ID = (std::uint64_t{1} << 63) - 1;

// The integer id a numeric key names, from 1 to MAX_NUMERIC_ID, else 0 (0, -1, 1.5 or 2^63 are placed by hash).
std::uint64_t numeric_id(std::string_view key);

// The key a PUT of the integer id names, in an index whose ids are integers or positive.
std::string numeric_key(std::uint64_t id);

// An id's bucket: (N - 1) % ID_BUCKETS for a numeric id N, else its key's placement hash modulo ID_BUCKETS.
std::size_t id_bucket(std::string_view key);

// The bucket-to-shard table of an index of n shards.
std::size_t bucket_shard(std::size_t bucket, std::size_t n_shards);

// The shard a new document with this key goes to.
std::size_t id_shard(std::string_view key, std::size_t n_shards);

// The automatic id shard `shard_num` of n issues after `high`: the smallest id above it in a bucket the shard owns;
// 0 when none is left up to MAX_NUMERIC_ID.
std::uint64_t next_auto_id(std::uint64_t high, std::size_t shard_num, std::size_t n_shards);

using DocumentInfo = std::pair<engine::WriteResult, MsgPack>;


// Where a hit across `shards` shards lives: the shard's position and the document's docid in that shard
// (hit id = (docid - 1) * shards + shard + 1). A hit id is a docid handle, never a document's _id. A hit id is 64 bits wide, a
// shard's docid 32: an id with no such docid, or 0, raises errc::doc_not_found.
struct SplitHitId {
	size_t shard;
	engine::docid did;
};
SplitHitId split_hit_id(engine::hitid did, size_t shards);

// Refuses a search over more shards than `max_search_indexes`, the runaway cap: a wider search is walked in
// batches, but the walk itself has a cost nobody asked for. Throws errc::invalid (a 400) naming the limit; the
// request is the client's to narrow, so retrying it cannot help. 0 is no limit (a tool that never ran main()).
void check_search_fanout(size_t shards, size_t max_search_indexes);

// The most indexes one search holds open at once: `--concurrent-search-indexes`, else a reactor's share of the
// indexes the pool holds open (the pool size over the reactors, at least 1).
size_t search_batch_indexes();

// The indexes a search found to agree with the stop words lists and remembers, and a reset that forgets them and
// sets the bound at which the set starts over (65,536 by default; a test lowers it).
size_t agreeing_indexes_size();
void reset_agreeing_indexes(size_t limit = 65536);

// The indexes searches hold open now, or the most they have held at once since the process started.
size_t search_pinned_indexes(bool most);

class DatabaseHandler {
	friend class Document;
	friend class Schema;
	friend class SchemasLRU;

	int flags;
	Endpoints endpoints;

	std::shared_ptr<Schema> schema;

	std::shared_ptr<std::unordered_set<std::string>> context;

	cluster::WaitBound bound_;

public:
	// The time slice a search of this handler runs in (a request's budget); null runs a search to its end
	// where it is awaited. Not owned.
	task::budget* budget = nullptr;

	// What this handler's cluster waits (the schema record's read and save, a script's foreign read, the search's
	// fan-out) end by: its bound's deadline.
	std::chrono::steady_clock::time_point cluster_deadline() const { return bound_.deadline(); }
	// The bound its maker stated: a request's deadline, a part's, an RPC's, or cluster::unrequested.
	const cluster::WaitBound& bound() const { return bound_; }
	// A stream's next part: its waits end by `bound` from here on.
	void part(cluster::WaitBound bound) { bound_ = bound; }

	// In an open cluster a search reads each index's shards where they are (cluster-release D10): `hit_documents`, set
	// before the search, has each part read its hits' documents (data, `_id` and version), which `fanned` then holds
	// by hit with the search's `_shards` account; `fanned` is empty for a search of this node's own shards.
	bool hit_documents = false;
	std::optional<cluster::FanoutResult> fanned;

	// The budget's token, which the index uses this handler makes pass to their turn waits (empty without one).
	task::cancel_token turn_token() const { return budget != nullptr ? budget->token() : task::cancel_token{}; }

	// The method of the write a script runs for, its `_method` ("PUT", "RESTORE"); empty for the node's own writes.
	std::string method;

	// Reads of a key in a shard that by-id lookups made, one per key and shard (tests count them).
	static inline std::atomic<std::uint64_t> key_reads{0};

	// The shard the router chose for the request's document (docs/mechanisms/shard-groups.md, "Write routing"), set
	// by the views of an index the root records: an id lives in its id's shard, a miss there is a miss, and a new
	// document goes to this one; an index view's part (info, dump, check, commit, metadata) touches this shard only.
	// None: no record, every shard is this node's and a miss reads the others.
	std::optional<size_t> routed_shard;

	// An index's info from its shards' single-shard infos, in shard order: what get_database_info answers for a
	// multi-shard index, here or merged from the shards' holders.
	static MsgPack merge_database_info(const Endpoints& endpoints, const std::vector<MsgPack>& infos);

	// Schema::index's `seq` for a document: it mints a new id in shard seq % n (0: the least used), so a routed
	// document's goes to its routed shard.
	size_t mint_seq(size_t seq) const { return routed_shard ? *routed_shard + endpoints.size() : seq; }

private:
	// The shards metadata lives in: every shard, or the routed one (a recorded index keeps it in its first).
	std::span<const Endpoint> metadata_endpoints() const {
		return routed_shard ? std::span<const Endpoint>(&endpoints[*routed_shard], 1) : std::span<const Endpoint>(endpoints.data(), endpoints.size());
	}

#ifdef XAPIAND_LUA
	static std::mutex documents_mtx;
	static std::unordered_map<std::string, std::shared_ptr<std::pair<std::string, const Data>>> documents;
#endif

	task::task<std::unique_ptr<MsgPack>> call_script(const MsgPack& object, const std::string& term_id, const Script& script, const Data& data);

	task::task<std::tuple<std::string, engine::Document, MsgPack>> prepare(const MsgPack& document_id, engine::rev document_ver, const MsgPack& obj, Data& data, size_t idx = 0);

public:
	struct UploadedBlob;

private:
	// `upload`, if any, is the streamed blob the document names (index_uploaded).
	task::task<DocumentInfo> index(engine::docid did, const MsgPack& document_id, engine::rev document_ver, const MsgPack& obj, Data& data, bool commit, const UploadedBlob* upload = nullptr);

	// index_uploaded() of a blob streamed through the shard's group: the document is the upload's final entry.
	task::task<DocumentInfo> index_uploaded_through_group(const MsgPack& document_id, engine::rev document_ver, const ct_type_t& ct_type, const UploadedBlob& blob, bool commit);

	// The docid holding the term, read in the shard its id routes to (id_shard) and, on a miss with no routed_shard,
	// in the others, from the published views or (written) as the writes left them.
	task::task<engine::docid> find_docid_term(const std::string& term, bool written);

	// Where a new numeric id goes, as an explicit id does: the shard its bucket names, for the first id above `floor`
	// and every shard's counter whose shard is active; and that raised floor. The routed_shard, if any, with `floor`.
	task::task<std::pair<size_t, std::uint64_t>> new_id_shard(std::uint64_t floor);

	// Pins the indexes [begin, end) of the endpoints and searches them: one batch of a wide search.
	task::task<engine::BatchResult> search_batch(size_t begin, size_t end, const engine::SearchRequest& request);

	// The match proper, on a query the engine already read.
	task::task<engine::SearchResult> match(
		const engine::PreparedQuery& query,
		engine::doccount first,
		engine::doccount maxitems,
		engine::doccount check_at_least,
		const engine::KeyMaker* sorter,
		engine::valueno collapse_key,
		engine::doccount collapse_max,
		engine::DocidOrder order,
		engine::MatchSpy* aggs);

	task::task<bool> update_schema();

	task::task<MsgPack> _dump_document(engine::docid did, const Data& data);

public:
	// `bound`: what its cluster waits end by, which every maker states (docs/mechanisms/shard-groups.md, "One request
	// deadline"). Without endpoints, reset() gives them.
	explicit DatabaseHandler(cluster::WaitBound bound);
	DatabaseHandler(const Endpoints& endpoints_, cluster::WaitBound bound, int flags_ = 0, std::shared_ptr<std::unordered_set<std::string>> context_ = nullptr);

	// A read (no `obj`, not writable) shares the Schema its thread built over the same cached schema version; any other
	// call builds its own, which it may change.
	task::task<std::shared_ptr<Schema>> get_schema(const MsgPack* obj = nullptr);
	// The read Schemas built and kept for sharing, in every thread.
	static std::uint64_t read_schemas_built() noexcept;

	void reset(const Endpoints& endpoints_, int flags_ = 0, const std::shared_ptr<std::unordered_set<std::string>>& context_ = nullptr);

	task::task<MsgPack> check();

	task::task<std::tuple<std::string, engine::Document, MsgPack>> prepare(const MsgPack& document_id, engine::rev document_ver, bool stored, const MsgPack& body, const ct_type_t& ct_type);

	task::task<DocumentInfo> index(const MsgPack& document_id, engine::rev document_ver, bool stored, const MsgPack& body, bool commit, const ct_type_t& ct_type);

	// The chunks of a body being uploaded, read one at a time.
	class BodyChunks {
	public:
		virtual ~BodyChunks() = default;
		// The next chunk into `chunk`; false at the end of the body.
		virtual task::task<bool> next(std::string& chunk) = 0;
	};

	// A streamed blob: the chunked command of its shard's group whose chunks hold it (D12). Its final entry is the
	// document's write, or its abort.
	struct UploadedBlob {
		size_t size = 0;
		size_t shard = 0;   // the shard whose group holds it
		std::shared_ptr<ChunkedUpload> upload;
	};

	// Streams a blob of `size` bytes from `body` as chunk entries of the group of the shard that document
	// `document_id` goes to. The document is indexed afterwards, with index_uploaded(), as the upload's final entry.
	// An upload that fails, or whose body ends short, is aborted, so its volume is freed. Raises ClientError (a 4xx)
	// when the blob cannot be stored: no size, or no document id to name its shard before it is indexed.
	task::task<UploadedBlob> upload_stored(const MsgPack& document_id, size_t size, BodyChunks& body);

	// index() of a `stored` document whose blob upload_stored() wrote.
	task::task<DocumentInfo> index_uploaded(const MsgPack& document_id, engine::rev document_ver, const ct_type_t& ct_type, const UploadedBlob& blob, bool commit);
	task::task<DocumentInfo> patch(const MsgPack& document_id, engine::rev document_ver, bool create, const MsgPack& patches, bool commit);
	task::task<DocumentInfo> update(const MsgPack& document_id, engine::rev document_ver, bool stored, bool create, const MsgPack& body, bool commit, const ct_type_t& ct_type);

	task::task<void> update_schema(const MsgPack& obj);
	task::task<void> write_schema(const MsgPack& obj);


	// `similar`, when given, is ?nearest or ?fuzzy (src/more_like_this.h).
	task::task<std::tuple<engine::SearchResult, MsgPack, engine::Query>> get_mset(const query_field_t& e, const MsgPack* qdsl, engine::MatchSpy* aggs, const mlt::Similar* similar = nullptr);
	task::task<engine::SearchResult> get_mset(
		const engine::Query& query = engine::Query::match_all(),
		engine::doccount first = 0,
		engine::doccount maxitems = 10,
		engine::doccount check_at_least = 0,
		const engine::KeyMaker* sorter = nullptr,
		engine::valueno collapse_key = engine::BAD_VALUENO,
		engine::doccount collapse_max = 0,
		engine::DocidOrder order = engine::DocidOrder::ascending,
		engine::MatchSpy* aggs = nullptr);

	task::task<MsgPack> dump_document(engine::docid did);
	task::task<MsgPack> dump_document(std::string_view document_id);
	task::task<MsgPack> dump_documents();
	task::task<std::string> dump_documents(int fd);
	// Restores a dump read from the descriptor into the index `endpoint`, blocking: the CLI's main thread runs it.
	// The index resolves as RESTORE resolves it, from the dump's first object.
	static task::task<std::string> restore_documents(const Endpoint& endpoint, int fd);

	task::task<std::tuple<std::string, engine::Document, MsgPack>> prepare_document(MsgPack& obj, size_t idx);

	task::task<std::string> get_prefixed_term_id(const MsgPack& document_id);

	task::task<std::vector<std::string>> get_metadata_keys();
	task::task<std::string> get_metadata(const std::string& key);
	task::task<std::string> get_metadata(std::string_view key);
	task::task<void> set_metadata(const std::string& key, const std::string& value, bool commit = false);
	task::task<void> set_metadata(std::string_view key, std::string_view value, bool commit = false);

	// By id the document is a handle: it reads the index when its data is asked for. By a term, the document must
	// exist (errc::doc_not_found otherwise).
	Document get_document(engine::hitid did);
	task::task<Document> get_document(std::string_view document_id);
	task::task<Document> get_document_term(const std::string& term);
	// The docid of the document with the id or term, 0 when none has it.
	task::task<engine::docid> get_docid(std::string_view document_id);
	task::task<engine::docid> get_docid_term(const std::string& term);
	// get_docid_term() as a write places a document: each shard as its writes left it, in its turn, flushing none.
	task::task<engine::docid> written_docid_term(const std::string& term);

	// A delete with a version (not UNKNOWN_REVISION) removes the document only while it has that version, 0 for one
	// that does not exist; else it raises errc::version_conflict with the current version.
	task::task<void> delete_document(engine::docid did, engine::rev document_ver, bool commit = false);
	task::task<void> delete_document(std::string_view document_id, engine::rev document_ver, bool commit = false);
	task::task<void> delete_document_term(const std::string& term, engine::rev document_ver, bool commit = false);

	// `upload`, if any, is the streamed blob the document names: the document must go to its shard.
	task::task<engine::WriteResult> replace_document(engine::docid did, engine::Document&& doc, bool commit = false, bool version = true, bool must_exist = false, const UploadedBlob* upload = nullptr);
	// A new numeric id (NEW_NUMERIC_KEY) goes above `id_floor`: the largest explicit numeric id written after it.
	task::task<engine::WriteResult> replace_document_term(const std::string& term, engine::Document&& doc, bool commit = false, bool version = true, const UploadedBlob* upload = nullptr, std::uint64_t id_floor = 0);

	task::task<MsgPack> get_document_info(std::string_view document_id, bool raw_data, bool human);

	// The document as indexing builds it from what is stored for it: the terms it was indexed with,
	// recomputed through the schema (docs/mechanisms/more-like-this.md); nothing is written.
	task::task<engine::Document> rebuild_document(std::string_view document_id);

	// The top `maxitems` hits of `query`, each rebuilt as rebuild_document builds it, from where the search found it
	// (a fanned-out search reads its hits' documents on the nodes holding them).
	task::task<std::vector<engine::Document>> rebuild_top(const engine::Query& query, engine::doccount maxitems);

	// The document indexing builds for `obj`, as a new document of no id would be; nothing is written.
	task::task<engine::Document> analyze(const MsgPack& obj);

	// The document indexing builds from a stored document's data and version; nothing is written.
	task::task<engine::Document> rebuild(Data data);

	// The terms' frequencies and the document count over the handler's shards, as relevance weights read them.
	task::task<engine::TermStatisticsResult> get_term_statistics(std::span<const engine::TermName> terms);
	task::task<MsgPack> get_database_info();

	task::task<std::string> storage_get_stored(const Locator& locator, engine::docid did);

	task::task<bool> commit();
	task::task<void> reopen();

	task::task<MsgPack> unserialize_term_id(std::string_view term_id);
};


// A shard's commands through its replication group, chunked past the entry limit (docs/design/cluster-release.md
// D12; contract xapiand:chunked-command). ShardEndpoint's propose path is their caller (journal-replaces-wal core
// step d); tests drive them through a strata::group.

// Proposes one entry to the shard's group at a level and answers what its proposer heard.
using ProposeEntry = std::function<task::task<strata::group::answer>(std::string entry, strata::group::ack level)>;

// A blob streamed through the group into a volume of its own (D12): its bytes as chunk entries of the upload
// stream, each entry within `limit`, then the final entry of the command that names it, or its abort.
class ChunkedUpload {
	std::uint64_t id_;
	std::uint64_t size_;
	std::size_t limit_;
	std::uint64_t offset_ = 0;   // the stream's bytes in entries so far
	std::string pending_;        // the bytes of the next chunk
	bool finished_ = false;

	std::string chunk(std::size_t n);

public:
	ChunkedUpload(std::uint64_t id, std::uint64_t size, std::size_t limit = COMMAND_ENTRY_BYTES);

	std::uint64_t id() const noexcept {
		return id_;
	}

	std::uint64_t size() const noexcept {
		return size_;
	}

	std::uint64_t received() const noexcept {
		return offset_ + pending_.size();
	}

	// The chunk entries `bytes` completes; a partial chunk waits for more or for end(). Raises ClientError past
	// the upload's size.
	std::vector<std::string> append(std::string_view bytes);

	// The last chunk entry, if bytes wait for one. Raises ClientError when the body ended short of the size.
	std::vector<std::string> end();

	// The record of the blob the final entry's write names: the upload stream's [0, size).
	CommandBytes record() const;

	// The final entry of `command`, whose write names record(). Raises errc::invalid past the entry limit.
	std::string final_entry(const Command& command) const;

	// Whether its final entry or its abort was proposed: its id applies nothing more after that entry.
	bool finished() const noexcept {
		return finished_;
	}

	void finish() noexcept {
		finished_ = true;
	}
};

// The entry that ends chunked command `id` applying nothing: its staging and its upload retire.
std::string abort_entry(std::uint64_t id);

// Proposes `command` at `level` (D12): its entry alone when it fits `limit`, else chunks of `id` into its staging
// stream at ack::none, then its final entry at `level`. A command cut by a leader change (an entry placed outside
// its id's term, or superseded) applied nothing and raises errc::not_available: the request is retried whole. A
// failure after the first chunk proposes the abort before it raises.
task::task<strata::group::answer> propose_command(const ProposeEntry& propose, const Command& command, std::uint64_t id,
	strata::group::ack level, std::size_t limit = COMMAND_ENTRY_BYTES);

// Streams `body` into `upload` at ack::none. A failure proposes the abort before it raises: a body past or short of
// the size raises ClientError, a leader change errc::not_available.
task::task<void> propose_upload(const ProposeEntry& propose, ChunkedUpload& upload, DatabaseHandler::BodyChunks& body);

// The upload's final entry for `command` at `level`, which applies it; cut as propose_command's are.
task::task<strata::group::answer> propose_upload_final(const ProposeEntry& propose, const ChunkedUpload& upload,
	const Command& command, strata::group::ack level);

// Proposes the abort of a command whose proposer gives it up (a failed prepare, a lost client); answers whether the
// group placed it, and never raises. One never ended stays open until a higher term retires it.
task::task<bool> propose_abort(const ProposeEntry& propose, std::uint64_t id);


// What a RESTORE's run met (tests assert their case occurred): the largest range applied at once, the writes of an id
// already written in the same sub-run, the most shards applying at once, the objects that took the serial path
// after a join (a new numeric id), and the writes deferred by a miss between placement and apply or a failed placement.
struct DocIndexerStats {
	std::atomic<std::size_t> largest_range{0};
	std::atomic<std::size_t> repeated_in_subrun{0};
	std::atomic<std::size_t> peak_children{0};
	std::atomic<std::size_t> serial_after_join{0};
	std::atomic<std::size_t> deferred{0};
	std::atomic<std::size_t> children{0};   // the cap of the latest parallel run
	std::atomic<std::size_t> freed_in_rounds{0};   // parsed bodies a run's prepare chores freed before its end
	std::atomic<std::size_t> stragglers{0};   // documents prepared past a round's schema change, dropped (L1.3)
	std::atomic<std::size_t> largest_round{0};   // the most region bytes one charge counted (Limits' R)
	std::atomic<std::size_t> widest_round{0};   // the most chores one round ran (Limits' `width`)
	std::atomic<std::size_t> largest_apply_growth{0};   // the most a region grew after its swap: none, it is sealed (L1.5)

	void reset() noexcept {
		largest_range = 0;
		repeated_in_subrun = 0;
		peak_children = 0;
		serial_after_join = 0;
		deferred = 0;
		children = 0;
		freed_in_rounds = 0;
		stragglers = 0;
		largest_round = 0;
		widest_round = 0;
		largest_apply_growth = 0;
	}
};

// Test seams (tests/test_loop_yield.cc), inert unless set: the objects a prepare chore takes instead of its
// time slice, a step awaited on the loop with the RESTORE's handler between a range's placement and its apply,
// one apply slice that throws before its writes, every write on the serial path (the model of a run), and the writes
// an apply slice takes, with a step awaited on the loop between two slices (the turn released) given the term of the
// slice's last write and whether it missed, the shard (plus one) whose next placement read times out busy, and the
// pending writes' bound in bytes (1: each round of objects is written before the next).
// The keys of an indexer's pending writes (docs/design/indexing-allocations.md, D3.5): views of each document's key
// in its native object, which stays in place when the pending writes move, or of NEW_NUMERIC_KEY; open addressing
// over a power-of-two table kept across generations, so a generation's keys allocate nothing once it has grown.
class PendingKeys {
	std::vector<std::string_view> slots_;   // an empty view is a free slot: no key is empty
	std::size_t size_ = 0;

	std::size_t slot_of(std::string_view key) const noexcept {
		const auto mask = slots_.size() - 1;
		auto i = std::hash<std::string_view>{}(key) & mask;
		while (!slots_[i].empty() && slots_[i] != key) {
			i = (i + 1) & mask;
		}
		return i;
	}

public:
	bool contains(std::string_view key) const noexcept {
		return !slots_.empty() && !slots_[slot_of(key)].empty();
	}

	// Adds a key, viewed: its bytes must stay in place until clear().
	void insert(std::string_view key) {
		assert(!key.empty());
		if (2 * (size_ + 1) > slots_.size()) {
			std::vector<std::string_view> old(std::max<std::size_t>(64, 2 * slots_.size()));
			old.swap(slots_);
			size_ = 0;
			for (auto k : old) {
				if (!k.empty()) {
					slots_[slot_of(k)] = k;
					++size_;
				}
			}
		}
		auto& slot = slots_[slot_of(key)];
		if (slot.empty()) {
			slot = key;
			++size_;
		}
	}

	// Forgets every key; the table keeps its size.
	void clear() noexcept {
		if (size_ != 0) {
			std::fill(slots_.begin(), slots_.end(), std::string_view());
			size_ = 0;
		}
	}

	std::size_t size() const noexcept { return size_; }
};


// A pending generation's storage (docs/design/indexing-allocations.md, D1, L1): blocks of 64 KiB, each prepare chore
// bump-allocating in a block of its own (a Lease) and handing its unused tail back when it ends; nothing is freed
// before the whole region is. An allocation with no lease on its thread takes the lock. A released region's blocks
// are spares, taken before the heap by the next regions; the spares never pass the live regions' bytes, so with no
// region live none are kept (docs/perf/footprint-regression.md, "The Region").
class Region final : public std::pmr::memory_resource {
public:
	static constexpr std::size_t BLOCK = 64 * 1024;

	Region() = default;
	~Region() override { release(); }
	Region(const Region&) = delete;
	Region& operator=(const Region&) = delete;

	// The bytes of the blocks the region took from the heap: what it holds.
	std::size_t taken() const noexcept { return taken_.load(std::memory_order_relaxed); }

	// Frees every block; nothing may point into them.
	void release() noexcept;

	// Closes the region to allocations at its swap (L1.5): nothing grows it after, and in Debug an allocation asserts.
	void seal() noexcept { sealed_.store(true, std::memory_order_relaxed); }

	// This thread's block of the region for one synchronous section (a chore's prepares).
	class Lease {
	public:
		explicit Lease(Region& region) noexcept;
		~Lease();
		Lease(const Lease&) = delete;
		Lease& operator=(const Lease&) = delete;

	private:
		friend class Region;
		Region& region_;
		Lease* outer_;
		char* at_ = nullptr;
		char* end_ = nullptr;
	};

	// Every live region's bytes, and their high-water mark since a test reset it.
	static inline std::atomic<std::size_t> live_bytes{0};
	static inline std::atomic<std::size_t> peak_bytes{0};
	// The blocks the regions took from the heap, and the spares' bytes: at most `live_bytes` after any release.
	static inline std::atomic<std::size_t> heap_blocks{0};
	static std::size_t spare_bytes() noexcept;

private:
	void* do_allocate(std::size_t bytes, std::size_t align) override;
	void do_deallocate(void*, std::size_t, std::size_t) noexcept override { }
	bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }

	// Under the lock: a returned tail of at least `bytes`, else a new block of at least BLOCK.
	std::pair<char*, char*> take(std::size_t bytes);
	void* block(std::size_t bytes);

	std::mutex mutex_;
	std::vector<std::pair<void*, std::size_t>> blocks_;
	std::vector<std::pair<char*, char*>> tails_;
	std::pair<char*, char*> shared_{nullptr, nullptr};   // the allocations with no lease
	std::atomic<std::size_t> taken_{0};
	std::atomic<bool> sealed_{false};
	static thread_local Lease* lease_;
};


class DocIndexer;

struct DocIndexerSeams {
	std::atomic<std::size_t> objects_per_prepare{0};
	std::atomic<std::size_t> writes_per_slice{0};
	std::function<task::task<void>(DatabaseHandler&)> after_placement;
	std::function<task::task<void>(DatabaseHandler&, const std::string& term, bool missed)> after_slice;
	std::atomic<bool> throw_in_slice{false};
	std::string stale_on_term;   // a write of a term ending so fails as a stale-marking error
	std::atomic<bool> serial{false};
	std::atomic<std::size_t> busy_placement_shard{0};
	std::atomic<std::size_t> pending_bytes{0};
	std::string fail_on_field;   // an object whose field so named is a string fails its prepare with that message
	std::function<void(const DocIndexer&)> at_swap;   // called at each swap, before the rotation
};


// The bulk indexer of a RESTORE: prepares the objects of a stream in chores of the RESTORE's group and applies
// each to its shard, in order, on the reactor that serves the request (docs/design/phase7c.md D12). It owns no
// thread and waits for none: it yields when its slice is spent, and the parse of the next batch runs beside it.
class DocIndexer {
	struct Admitted;   // an admitted object of the stream and its prepare (handler.cc)

	Endpoints endpoints;
	int flags;
	engine::Chores& chores;

	bool echo;
	bool comments;
	engine::doccount first;
	engine::doccount maxitems;

	DatabaseHandler db_handler;

	size_t _prepared = 0;
	size_t _processed = 0;
	size_t _indexed = 0;
	size_t _total = 0;
	size_t _idx = 0;
	unsigned _unwritten_status = 0;   // the highest 5xx an object's result carries: the server left it unwritten
	// The objects' results, MessagePack-packed into one buffer: `_at[idx]` is object idx's (offset, size) there,
	// size 0 until it is recorded. A MsgPack per object would hold a zone of its own (8 KB), all freed in one turn.
	std::string _packed;
	std::vector<std::pair<size_t, size_t>> _at;

	// The prepared objects not yet written, in input order: the plain runs and the updates of an id. Written together,
	// so their batch commands fill log entries and share the group's syncs: before an update of a pending id or any
	// other stored read is prepared, at their bound, and at the commit. Kept across batches: a body chunk holds a few
	// objects. Each holds what its prepare left, not its parsed object. `_pending_terms` are their keys,
	// `_pending_bytes` what they hold in memory (their bound's measure).
	// `_region` holds their documents (D1): declared first, so it outlives them; `_region_charged` is the part of
	// its bytes `_pending_bytes` counts already.
	std::unique_ptr<Region> _region = std::make_unique<Region>();
	std::size_t _region_charged = 0;
	std::vector<Admitted> _pending;
	PendingKeys _pending_terms;
	size_t _pending_bytes = 0;

	// index(), and with `close` the writes still pending.
	task::task<void> take(std::vector<MsgPack>& batch, bool close);

public:
	// A stream's next batch, a part with its own bound (RESTORE, docs/mechanisms/shard-groups.md).
	void part(cluster::WaitBound bound) { db_handler.part(bound); }
	// The light slices a body chunk gets for its apply, after its objects are taken (D82).
	static constexpr unsigned STREAM_SLICES = 4;
	static inline DocIndexerSeams seams;
	static inline DocIndexerStats stats;   // every RESTORE's, summed; tests reset it
	// `chores` runs the prepares (the RESTORE's group); `budget` is the request's time slice (null: the work runs
	// without yielding).
	DocIndexer(const Endpoints& endpoints, cluster::WaitBound bound, int flags, bool echo, bool comments, const query_field_t& query_field, engine::Chores& chores, task::budget* budget = nullptr);

	~DocIndexer();

	DocIndexer(const DocIndexer&) = delete;
	DocIndexer& operator=(const DocIndexer&) = delete;

	// DatabaseHandler::routed_shard for its writes.
	void route(std::optional<size_t> shard) { db_handler.routed_shard = shard; }

	// Takes the objects of a batch in order (an array is the objects it holds): skips the first `offset`
	// of the stream, stops after `limit`, prepares and applies the rest, and records a result for each.
	task::task<void> index(std::vector<MsgPack>& batch);

	// Writes what is pending, then checkpoints what was indexed when the autocommit is off (a restore's `?commit`);
	// with it on, the autocommit checkpoints it.
	task::task<void> commit();

	size_t prepared() const noexcept {
		return _prepared;
	}

	size_t processed() const noexcept {
		return _processed;
	}

	size_t indexed() const noexcept {
		return _indexed;
	}

	size_t total() const noexcept {
		return _total;
	}

	// The highest server error (5xx) among the objects' results, 0 if none: an object the server failed to write
	// makes the RESTORE's own answer that status, never a 200.
	unsigned unwritten_status() const noexcept {
		return _unwritten_status;
	}

	// The results, one per object in input order, as one array: an object not yet recorded is an empty map.
	MsgPack results() const;

	// The writes pending, the bytes they hold as their bound counts them, and those of them that hold their parsed
	// object (tests: none does).
	size_t pending() const noexcept;
	size_t pending_held_bytes() const noexcept;
	// What each pending write holds, as `pend` sees it, and the current region: the charge's identity test.
	struct PendingView {
		const std::string& term;
		const engine::Document* doc;   // null for a failed prepare
		bool body;
		bool changed;
		std::size_t error_bytes;
	};
	void for_each_pending(const std::function<void(const PendingView&)>& fn) const;
	std::size_t region_taken() const noexcept { return _region->taken(); }
	const std::pmr::memory_resource* region_resource() const noexcept { return _region.get(); }
	static std::size_t admitted_size() noexcept;
	size_t pending_bodies() const noexcept;
};


class Document {
	engine::hitid did;   // across the shards of the handler's endpoints

	DatabaseHandler* db_handler;

public:
	Document();
	Document(engine::hitid did_, DatabaseHandler* db_handler_);

	Document(const Document& doc_) = default;
	Document& operator=(const Document& doc_) = default;

	engine::docid get_docid();
	task::task<bool> validate();

	task::task<std::string> serialize();
	task::task<std::string> get_value(engine::valueno slot);
	task::task<std::string> get_data();
	task::task<MsgPack> get_values();

	task::task<MsgPack> get_value(std::string_view slot_name);
	task::task<MsgPack> get_obj();
	task::task<MsgPack> get_field(std::string_view slot_name);
	static MsgPack get_field(std::string_view slot_name, const MsgPack& obj);
};


void committer_commit(Endpoint endpoint);


