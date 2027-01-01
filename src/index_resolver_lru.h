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

#include <atomic>                             // for std::atomic
#include <cstdint>                            // for std::uint64_t
#include <functional>                         // for std::function
#include <mutex>                              // for mutex, lock_guard, uniqu...
#include <optional>                           // for std::optional
#include <string>                             // for std::string
#include <string_view>                        // for std::string_view
#include <vector>                             // for std::vector
#include <memory>                             // for std::shared_ptr

#include "cluster/deadline.h"                 // for cluster::WaitBound
#include "database/index_delete.h"            // for IndexGates::hold
#include "endpoint.h"                         // for Endpoint
#include "lru.h"                              // for lru::lru
#include "msgpack.h"                          // for MsgPack, object::object
#include "node.h"                             // for Node
#include "single_flight.h"                    // for SingleFlight
#include "task.hh"                            // for task::task
#include "engine/types.h"                  // for engine::rev, docid


struct IndexSettings;


struct IndexSettingsShard {
	engine::rev version;
	bool modified;

	std::vector<std::string> nodes;

	IndexSettingsShard();
};


// A settings record's version: its `_version`, else the version slot's serialized value (`version_ser`).
engine::rev settings_version(const Endpoint& endpoint, const MsgPack& obj, std::string_view version_ser);

// A shard settings record's replica list and version.
IndexSettingsShard load_replicas(const Endpoint& endpoint, const MsgPack& obj, std::string_view version_ser);


struct IndexSettings {
	engine::rev version;
	bool loaded;
	bool saved;
	bool modified;

	size_t num_shards;
	size_t num_replicas_plus_master;
	std::vector<IndexSettingsShard> shards;

	IndexSettings();

	IndexSettings(engine::rev version, bool loaded, bool saved, bool modified, size_t num_shards, size_t num_replicas_plus_master, const std::vector<IndexSettingsShard>& shards);

	std::string __repr__() const;
};


// The settings a writable resolve makes of an index's `current` ones for a request (its body: `_settings`, `_strict`),
// or the refusal it raises; writes nothing. A create runs it before its place.
IndexSettings requested_settings(IndexSettings current, const MsgPack* request);


class IndexResolverLRU {

public:
	// Test seam, awaited when a first use missed the cache and is about to claim the read.
	std::function<task::task<void>()> before_settings_claim;
	// Test seam, awaited by a settings read (a first use's load, a reload) between its read and its insert.
	std::function<task::task<void>()> before_settings_store;
	// Test seam, awaited by a settings save's detached work before it writes.
	std::function<task::task<void>()> before_settings_save;

	IndexResolverLRU(ssize_t resolver_cache_size, std::chrono::milliseconds resolver_cache_timeout);

	// `bound`, required: the caller's waits on the shared load and on its save end by it (busy past it), the work going
	// on (docs/mechanisms/request-deadline.md, "Shared settings loads and saves").
	task::task<IndexSettings> resolve_index_settings(std::string_view normalized_slashed_path, cluster::WaitBound bound, bool writable, const MsgPack* settings, bool reload, bool rebuild, bool clear);
	task::task<Endpoints> resolve_index_endpoints(const Endpoint& endpoint, cluster::WaitBound bound, bool writable, const MsgPack* settings);
	// A read's endpoints from the cache, with no frame and no copy of the settings: nullopt where the cache holds no
	// settings for the index, the index is internal or the request names settings; resolve_index_endpoints then reads.
	std::optional<Endpoints> cached_endpoints(const Endpoint& endpoint, const MsgPack* settings);
	// Reads cached_endpoints answered, for tests (tests/test_query_fixed_cost.cc).
	std::uint64_t read_hits() const noexcept { return read_hits_.load(std::memory_order_relaxed); }

	void invalidate_settings(const std::string& uri);

	// Reads of an index's settings started, calls that awaited a read in flight, and the ones awaiting one now.
	std::uint64_t loads() const noexcept { return settings_loads.loads(); }
	std::uint64_t joined() const noexcept { return settings_loads.joined(); }
	std::uint64_t waiting() const noexcept { return settings_loads.waiting(); }

private:
	// The map's lock guards O(log n) lookups and inserts and is never held across a read (D11).
	std::mutex resolve_index_lru_mtx;
	// Each entry is replaced whole or erased, never changed in place: a hit shares it.
	lru::aging_lru<std::string, std::shared_ptr<const IndexSettings>> resolve_index_lru;
	std::atomic<std::uint64_t> read_hits_{0};

	// Concurrent first uses of an index await one read of its settings, which puts them in the cache before it ends; the
	// read runs detached, each use awaiting it by its bound.
	SingleFlight<std::string, IndexSettings> settings_loads;
	// A request's own reload of an index's settings, detached and awaited by its bound: a flight of its own, by number.
	SingleFlight<std::uint64_t, IndexSettings> settings_own;
	std::atomic<std::uint64_t> own_{0};
	// Saves of an index's settings, one at a time by index: a request joins the save in flight, then saves its own
	// settings over the saved ones only where they differ.
	SingleFlight<std::string, IndexSettings> settings_saves;

	task::task<IndexSettings> load_and_publish(const std::string& unsharded_normalized_path);
	// Saves `index_settings` and puts them in the cache (refused once an invalidation ran after `epoch`), holding the
	// index's `gate` until it ends.
	task::task<IndexSettings> save_and_publish(const std::string& unsharded_normalized_path, IndexSettings index_settings, std::uint64_t epoch, std::shared_ptr<IndexGates::hold> gate);
	std::optional<IndexSettings> cached_settings(const std::string& unsharded_normalized_path);
	// Bumped by each invalidation; a call that read before the bump puts nothing in the cache
	// (docs/mechanisms/index-delete.md).
	std::atomic<std::uint64_t> epoch_{0};

	void store_settings(const std::string& unsharded_normalized_path, const IndexSettings& index_settings, std::uint64_t epoch);
};
