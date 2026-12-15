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

#include <atomic>                // for std::atomic
#include <cstdint>               // for std::uint64_t
#include <functional>            // for std::function
#include <memory>                // for std::shared_ptr
#include <mutex>                 // for std::mutex
#include <optional>              // for std::optional
#include <string>                // for std::string
#include <string_view>           // for std::string_view

#include "cluster/deadline.h"         // for cluster::WaitBound
#include "database/schema.h"
#include "endpoint.h"
#include "lru.h"
#include "msgpack.h"
#include "single_flight.h"           // for SingleFlight
#include "task.hh"                // for task::task
#include "engine/types.h"                  // for engine::rev, docid


constexpr size_t MAX_SCHEMA_RECURSION = 10;


class DatabaseHandler;


// Where a cluster keeps an index's schema: the root's index record, its attributes the schema's MsgPack bytes
// (docs/design/shard-group-host/schema-record.md). A change is a replace conditioned on the record's stamp, the first
// shard's group id and the record's version: a re-created index restarts its version under a new group id.
class SchemaRecords {
public:
	struct Record {
		// local: a cluster of one with its port closed, or a node-local index: the shards' metadata holds the schema.
		// unknown: the root did not answer (or no node runs), or holds no record of the index.
		enum class State : std::uint8_t { local, present, unknown };
		State state = State::local;
		std::uint64_t group = 0;
		std::uint64_t version = 0;
		std::string attributes;  // present's; empty: the initial schema
		std::shared_ptr<void> saving;  // local, writable: held while a metadata save may run (cluster::SchemaMoves)
	};
	struct Replaced {
		enum class Outcome : std::uint8_t { unknown, applied, conflict };
		Outcome outcome = Outcome::unknown;
		Record current;  // applied, conflict: the record as read after it
	};
	virtual ~SchemaRecords() = default;
	// `writable`: the caller may save a changed schema while it keeps the answer. The root is asked until `deadline`.
	virtual task::task<Record> read(std::string index, bool writable, std::chrono::steady_clock::time_point deadline) = 0;
	// The root is asked until `deadline`, as read() is.
	virtual task::task<Replaced> replace(std::string index, std::uint64_t group, std::uint64_t version, std::string attributes,
		std::chrono::steady_clock::time_point deadline) = 0;
};


class SchemasLRU {
	mutable std::mutex schemas_mtx;
	lru::aging_lru<std::string, std::shared_ptr<const MsgPack>> schemas;

	mutable std::mutex versions_mtx;
	lru::aging_lru<std::string, engine::rev> versions;

	// What a metadata flight yields: the stored schema document, or that the cache holds the schema now.
	struct MetadataRead {
		std::string ser;
		bool cached = false;
	};

	// One metadata read, and one foreign-schema read, per schema at a time: concurrent first uses of a
	// schema await the one load (D11). Each load puts its schema in the cache before its flight ends.
	// Bumped by each forget(); a call that read before the bump puts nothing in the cache (docs/mechanisms/index-delete.md).
	std::atomic<std::uint64_t> epoch_{0};
	// The cache's slot for `key`, or `unseen`, a slot the cache never serves, once a forget ran since `epoch`. Under
	// schemas_mtx.
	std::shared_ptr<const MsgPack>& slot(const std::string& key, std::uint64_t epoch, std::shared_ptr<const MsgPack>& unseen);

	SingleFlight<std::string, MetadataRead> metadata_loads;
	SingleFlight<std::string, std::pair<engine::rev, MsgPack>> foreign_loads;

	task::task<MetadataRead> load_metadata(
		const std::string& local_schema_path, const Endpoints& endpoints, int read_flags,
		std::shared_ptr<std::unordered_set<std::string>> context, task::budget* budget, const cluster::WaitBound& bound,
		const std::string& foreign_uri, std::string_view endpoints_path, const std::shared_ptr<const MsgPack>& new_schema, std::uint64_t epoch);
	std::optional<MetadataRead> cached_metadata(const std::string& local_schema_path);

	task::task<std::pair<engine::rev, MsgPack>> load_foreign(
		const std::string& foreign_uri, std::string_view foreign_id, const Endpoint& foreign_endpoint, int read_flags,
		std::shared_ptr<std::unordered_set<std::string>> context, task::budget* budget, const cluster::WaitBound& bound,
		std::uint64_t epoch, const std::string* held);
	std::optional<std::pair<engine::rev, MsgPack>> cached_foreign(const std::string& foreign_uri);

	std::atomic<SchemaRecords*> records_{nullptr};

	// The schema the root's record holds (cached by its stamp), saved there when this call changes it: the local
	// schema of a cluster's index. `base` is the schema a set() changed; a base other than the record's fails, as a
	// refused replace does, with the record's schema. The save asks the root until `deadline`.
	task::task<std::pair<bool, std::shared_ptr<const MsgPack>>> record_schema(
		const char* prefix, bool writable, const SchemaRecords::Record& record, std::string_view index,
		const std::shared_ptr<const MsgPack>& wanted, const std::shared_ptr<const MsgPack>* base, std::uint64_t epoch,
		std::chrono::steady_clock::time_point deadline);
	std::shared_ptr<const MsgPack> recorded(std::string_view index, const SchemaRecords::Record& record, std::uint64_t epoch);

	task::task<std::tuple<bool, std::shared_ptr<const MsgPack>, std::string, std::string>>
	_update(
		const char* prefix,
		bool writable,
		const std::shared_ptr<const MsgPack>& new_schema, const MsgPack* schema_obj,
		const Endpoints& endpoints, int read_flags, std::shared_ptr<std::unordered_set<std::string>> context,
		task::budget* budget,   // the caller's: its token ends the schema reads' turn waits
		const cluster::WaitBound& bound,   // the caller's (its fan-out's): the record read ends by it
		const std::shared_ptr<const MsgPack>* base = nullptr);

public:
	// Test seams, awaited when a first use missed the cache and is about to claim the load.
	std::function<task::task<void>()> before_metadata_claim;
	std::function<task::task<void>()> before_foreign_claim;
	std::function<task::task<void>()> after_metadata_flight;
	// Test seam, awaited by a foreign load between its read and its insert.
	std::function<task::task<void>()> before_foreign_insert;

	SchemasLRU(ssize_t max_size, std::chrono::milliseconds max_age);

	// The records a running cluster node reads and replaces schemas in; null (a single server, or the node stopped):
	// every index's shards keep its schema in their metadata.
	void records(SchemaRecords* records) noexcept { records_.store(records, std::memory_order_release); }

	task::task<std::tuple<std::shared_ptr<const MsgPack>, std::unique_ptr<MsgPack>, std::string>> get(DatabaseHandler* db_handler, const MsgPack* obj);

	// The schema `db_handler`'s index keeps in its metadata, as a root record's attributes (empty: the initial schema):
	// the default link to `.xapiand/indexes` is held resolved, any other foreign link as the link.
	task::task<std::string> metadata_attributes(DatabaseHandler* db_handler);

	task::task<bool> set(DatabaseHandler* db_handler, std::shared_ptr<const MsgPack>& old_schema, const std::shared_ptr<const MsgPack>& new_schema);

	void updated(const std::string& uri, engine::rev version);

	// Drops what the cache holds for the index at `path`, which a DELETE removed: its local schema and its default
	// foreign schema, so a new index there loads its own (docs/mechanisms/index-delete.md).
	void forget(std::string_view path);

	void cleanup();

	// Reads of schemas started (metadata and foreign), calls that awaited a read in flight, and the ones
	// awaiting one now.
	std::uint64_t loads() const noexcept { return metadata_loads.loads() + foreign_loads.loads(); }
	std::uint64_t joined() const noexcept { return metadata_loads.joined() + foreign_loads.joined(); }
	std::uint64_t waiting() const noexcept { return metadata_loads.waiting() + foreign_loads.waiting(); }

	std::string __repr__() const;

	std::string dump_schemas(int level = 1) const;
};
