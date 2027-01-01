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

#include "index_resolver_lru.h"
#include "engine/error.h"                              // for engine::Error, engine::errc

#include "database/flags.h"       // for  DB_*
#include "database/handler.h"     // for DatabaseHandler
#include "database/pool.h"        // for DatabasePool::post_detached
#include "database/utils.h"       // for UNKNOWN_REVISION
#include "engine/host.h"          // for engine::Host
#include "index_path.h"           // for index_path::internal
#include "manager.h"              // XapiandManager::resolve_index_endpoints
#include "opts.h"                 // for opts::*
#include "reserved/schema.h"      // RESERVED_*
#include "reserved/fields.h"      // ID_FIELD_NAME, ...
#include "serialize.h"            // for KEYWORD_STR



#define L_SHARDS L_NOTHING

// #undef L_CALL
// #define L_CALL L_STACKED_DIM_GREY
// #undef L_SHARDS
// #define L_SHARDS L_DARK_SLATE_BLUE


IndexSettingsShard::IndexSettingsShard() :
	version(UNKNOWN_REVISION),
	modified(false)
{
}

IndexSettings::IndexSettings() :
	version(UNKNOWN_REVISION),
	loaded(false),
	saved(false),
	modified(false),
	num_shards(0),
	num_replicas_plus_master(0)
{
}


IndexSettings::IndexSettings(engine::rev version, bool loaded, bool saved, bool modified, size_t num_shards, size_t num_replicas_plus_master, const std::vector<IndexSettingsShard>& shards) :
	version(version),
	loaded(loaded),
	saved(saved),
	modified(modified),
	num_shards(num_shards),
	num_replicas_plus_master(num_replicas_plus_master),
	shards(shards)
{
#ifndef NDEBUG
	size_t replicas_size = 0;
	for (auto& shard : shards) {
		auto replicas_size_ = shard.nodes.size();
		assert(replicas_size_ != 0 && (!replicas_size || replicas_size == replicas_size_));
		replicas_size = replicas_size_;
	}
#endif
}


std::string
IndexSettings::__repr__() const {
	std::vector<std::string> qq;
	for (auto& ss : shards) {
		std::vector<std::string> q;
		for (auto& s : ss.nodes) {
			q.push_back(repr(s));
		}
		qq.push_back(strings::format("[{}]", strings::join(q, ", ")));
	}
	return strings::format("[{}]", strings::join(qq, ", "));
}


constexpr int CONFLICT_RETRIES = 10;   // Number of tries for resolving version conflicts


void
settle_replicas(IndexSettings& index_settings, std::vector<std::shared_ptr<const Node>>& nodes, size_t num_replicas_plus_master)
{
	L_CALL("settle_replicas(<index_settings>, {})", num_replicas_plus_master);

	size_t total_nodes = Node::total_nodes();
	if (num_replicas_plus_master > total_nodes) {
		num_replicas_plus_master = total_nodes;
	}
	for (auto& shard : index_settings.shards) {
		auto shard_nodes_size = shard.nodes.size();
		assert(shard_nodes_size);
		if (shard_nodes_size < num_replicas_plus_master) {
			std::unordered_set<std::string> used;
			for (size_t i = 0; i < shard_nodes_size; ++i) {
				used.insert(strings::lower(shard.nodes[i]));
			}
			if (nodes.empty()) {
				nodes = Node::nodes();
			}
			auto primary = strings::lower(shard.nodes[0]);
			size_t idx = 0;
			for (const auto& node : nodes) {
				if (node->lower_name() == primary) {
					break;
				}
				++idx;
			}
			auto nodes_size = nodes.size();
			for (auto n = shard_nodes_size; n < num_replicas_plus_master; ++n) {
				std::shared_ptr<const Node> node;
				do {
					node = nodes[++idx % nodes_size];
					assert(idx < nodes_size * 2);
				} while (used.count(node->lower_name()));
				shard.nodes.push_back(node->name());
				used.insert(node->lower_name());
			}
			shard.modified = true;
			index_settings.saved = false;
		} else if (shard_nodes_size > num_replicas_plus_master) {
			assert(num_replicas_plus_master);
			shard.nodes.resize(num_replicas_plus_master);
			shard.modified = true;
			index_settings.saved = false;
		}
	}
}


std::vector<IndexSettingsShard>
calculate_shards(size_t routing_key, std::vector<std::shared_ptr<const Node>>& nodes, size_t num_shards)
{
	L_CALL("calculate_shards({}, {})", routing_key, num_shards);

	std::vector<IndexSettingsShard> shards;
	if (Node::total_nodes()) {
		if (routing_key < num_shards) {
			routing_key += num_shards;
		}
		for (size_t s = 0; s < num_shards; ++s) {
			IndexSettingsShard shard;
			if (nodes.empty()) {
				nodes = Node::nodes();
			}
			size_t idx = (routing_key - s) % nodes.size();
			auto node = nodes[idx];
			shard.nodes.push_back(node->name());
			shard.modified = true;
			shards.push_back(std::move(shard));
		}
	}
	return shards;
}


task::task<void>
save_shards(const std::string& unsharded_normalized_path, size_t num_replicas_plus_master, IndexSettingsShard& shard)
{
	L_CALL("save_shards(<shard>)");

	if (shard.modified) {
		Endpoint endpoint(".xapiand/indexes");
		auto endpoints = co_await XapiandManager::resolve_index_endpoints(endpoint, cluster::unrequested, true);
		assert(!endpoints.empty());
		// `.xapiand/indexes` is node-local: its schema never asks the root, so no wait takes this bound.
		DatabaseHandler db_handler(endpoints, cluster::unrequested, DB_CREATE_OR_OPEN | DB_WRITABLE);
		MsgPack obj({
			{ RESERVED_IGNORE, SCHEMA_FIELD_NAME },
			{ ID_FIELD_NAME, {
				{ RESERVED_TYPE,  KEYWORD_STR },
			} },
			{ "number_of_shards", {
				{ RESERVED_INDEX, "none" },
				{ RESERVED_TYPE,  "positive" },
			} },
			{ "number_of_replicas", {
				{ RESERVED_INDEX, "none" },
				{ RESERVED_TYPE,  "positive" },
				{ RESERVED_VALUE, num_replicas_plus_master - 1 },
			} },
			{ "shards", {
				{ RESERVED_INDEX, "field_terms" },
				{ RESERVED_TYPE,  "array/keyword" },
				{ RESERVED_VALUE, shard.nodes },
			} },
		});
		auto info = (co_await db_handler.update(unsharded_normalized_path, shard.version, false, true, obj, false, msgpack_type)).first;
		shard.version = info.version;
		shard.modified = false;
	}
}


task::task<void>
save_settings(const std::string& unsharded_normalized_path, IndexSettings& index_settings)
{
	L_CALL("save_settings(<index_settings>)");

	assert(index_settings.shards.size() == index_settings.num_shards);

	bool settings_saved_old = index_settings.saved;

	if (index_settings.num_shards == 1) {
		co_await save_shards(unsharded_normalized_path, index_settings.num_replicas_plus_master, index_settings.shards[0]);
		index_settings.saved = true;
		index_settings.loaded = true;
	} else if (index_settings.num_shards != 0) {
		if (!index_settings.shards[0].nodes.empty()) {
			if (index_settings.modified) {
				Endpoint endpoint(".xapiand/indexes");
				auto endpoints = co_await XapiandManager::resolve_index_endpoints(endpoint, cluster::unrequested, true);
				assert(!endpoints.empty());
				// `.xapiand/indexes` is node-local: its schema never asks the root, so no wait takes this bound.
				DatabaseHandler db_handler(endpoints, cluster::unrequested, DB_CREATE_OR_OPEN | DB_WRITABLE);
				MsgPack obj({
					{ RESERVED_IGNORE, SCHEMA_FIELD_NAME },
					{ ID_FIELD_NAME, {
						{ RESERVED_TYPE,  KEYWORD_STR },
					} },
					{ "number_of_shards", {
						{ RESERVED_INDEX, "none" },
						{ RESERVED_TYPE,  "positive" },
						{ RESERVED_VALUE, index_settings.num_shards },
					} },
					{ "number_of_replicas", {
						{ RESERVED_INDEX, "none" },
						{ RESERVED_TYPE,  "positive" },
						{ RESERVED_VALUE, index_settings.num_replicas_plus_master - 1 },
					} },
					{ "shards", {
						{ RESERVED_INDEX, "field_terms" },
						{ RESERVED_TYPE,  "array/keyword" },
					} },
				});
				auto info = (co_await db_handler.update(unsharded_normalized_path, index_settings.version, false, true, obj, false, msgpack_type)).first;
				index_settings.version = info.version;
				index_settings.modified = false;
			}
		}
		size_t shard_num = 0;
		for (auto& shard : index_settings.shards) {
			if (!shard.nodes.empty()) {
				auto shard_normalized_path = strings::format("{}/.__{}", unsharded_normalized_path, ++shard_num);
				co_await save_shards(shard_normalized_path, index_settings.num_replicas_plus_master, shard);
			}
		}
		index_settings.saved = true;
		index_settings.loaded = true;
	}
}


engine::rev
settings_version(const Endpoint& endpoint, const MsgPack& obj, std::string_view version_ser)
{
	auto it = obj.find(VERSION_FIELD_NAME);
	if (it != obj.end()) {
		auto& version_val = it.value();
		if (!version_val.is_number()) {
			THROW(Error, "Inconsistency in '{}' configured for {}: Invalid version number", VERSION_FIELD_NAME, repr(endpoint.to_string()));
		}
		return version_val.u64();
	}
	if (version_ser.empty()) {
		THROW(Error, "Inconsistency in '{}' configured for {}: No version number", VERSION_FIELD_NAME, repr(endpoint.to_string()));
	}
	return Unserialize::version(version_ser);
}


IndexSettingsShard
load_replicas(const Endpoint& endpoint, const MsgPack& obj, std::string_view version_ser)
{
	L_CALL("load_replicas(<obj>)");

	IndexSettingsShard shard;
	shard.version = settings_version(endpoint, obj, version_ser);

	auto it = obj.find("shards");
	if (it != obj.end()) {
		auto& replicas_val = it.value();
		if (!replicas_val.is_array()) {
			THROW(Error, "Inconsistency in 'shards' configured for {}: Invalid array", repr(endpoint.to_string()));
		}
		for (auto& node_name_val : replicas_val) {
			if (!node_name_val.is_string()) {
				THROW(Error, "Inconsistency in 'shards' configured for {}: Invalid node name", repr(endpoint.to_string()));
			}
			shard.nodes.push_back(node_name_val.str());
		}
	}

	return shard;
}


task::task<IndexSettings>
load_settings(const std::string& unsharded_normalized_path)
{
	L_CALL("load_settings(<index_endpoints>, {})", repr(unsharded_normalized_path));

	auto nodes = Node::nodes();
	assert(!nodes.empty());

	Endpoint endpoint(".xapiand/indexes");

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			IndexSettings index_settings;

			auto endpoints = co_await XapiandManager::resolve_index_endpoints(endpoint, cluster::unrequested, true);
			if(endpoints.empty()) {
				continue;
			}

			// `.xapiand/indexes` is node-local: its schema never asks the root, so no wait takes this bound.
			DatabaseHandler db_handler(endpoints, cluster::unrequested, DB_CREATE_OR_OPEN | DB_WRITABLE);
			auto document = co_await db_handler.get_document(unsharded_normalized_path);
			auto obj = co_await document.get_obj();
			auto version_ser = co_await document.get_value(DB_SLOT_VERSION);
			index_settings.version = settings_version(endpoint, obj, version_ser);

			auto it = obj.find("number_of_replicas");
			if (it != obj.end()) {
				auto& n_replicas_val = it.value();
				if (!n_replicas_val.is_number()) {
					THROW(Error, "Inconsistency in 'number_of_replicas' configured for {}: Invalid number", repr(endpoint.to_string()));
				}
				index_settings.num_replicas_plus_master = n_replicas_val.u64() + 1;
			}

			it = obj.find("number_of_shards");
			if (it != obj.end()) {
				auto& n_shards_val = it.value();
				if (!n_shards_val.is_number()) {
					THROW(Error, "Inconsistency in 'number_of_shards' configured for {}: Invalid number", repr(endpoint.to_string()));
				}
				index_settings.num_shards = n_shards_val.u64();
				size_t replicas_size = 0;
				for (size_t shard_num = 1; shard_num <= index_settings.num_shards; ++shard_num) {
					auto shard_normalized_path = strings::format("{}/.__{}", unsharded_normalized_path, shard_num);
					auto replica_document = co_await db_handler.get_document(shard_normalized_path);
					auto replica_obj = co_await replica_document.get_obj();
					auto shard = load_replicas(endpoint, replica_obj, co_await replica_document.get_value(DB_SLOT_VERSION));
					auto replicas_size_ = shard.nodes.size();
					if (replicas_size_ == 0 || replicas_size_ > index_settings.num_replicas_plus_master || (replicas_size && replicas_size != replicas_size_)) {
						THROW(Error, "Inconsistency in number of replicas configured for {}", repr(endpoint.to_string()));
					}
					replicas_size = replicas_size_;
					index_settings.shards.push_back(std::move(shard));
				}
			}

			if (!index_settings.num_shards) {
				auto shard = load_replicas(endpoint, obj, version_ser);
				auto replicas_size_ = shard.nodes.size();
				if (replicas_size_ == 0 || replicas_size_ > index_settings.num_replicas_plus_master) {
					THROW(Error, "Inconsistency in number of replicas configured for {}", repr(endpoint.to_string()));
				}
				index_settings.shards.push_back(std::move(shard));
				index_settings.num_shards = 1;
			}

			index_settings.loaded = true;
			co_return index_settings;
		} catch (const engine::Error& error) {
			if (engine::is_missing(error.kind)) { break; }
			if (error.kind != engine::errc::not_available || t == 0) { throw; }
		}
	}

	co_return IndexSettings{};
}


MsgPack
shards_to_obj(const std::vector<IndexSettingsShard>& shards)
{
	MsgPack nodes = MsgPack::ARRAY();
	for (auto& shard : shards) {
		MsgPack node_replicas = MsgPack::ARRAY();
		for (auto name : shard.nodes) {
			auto node = Node::get_node(name);
			node_replicas.append(MsgPack({
				{ "node", node ? MsgPack(node->name()) : MsgPack::NIL() },
			}));
		}
		nodes.append(std::move(node_replicas));
	}
	return nodes;
}


IndexResolverLRU::IndexResolverLRU(ssize_t resolver_cache_size, std::chrono::milliseconds resolver_cache_timeout)
	: resolve_index_lru(resolver_cache_size, resolver_cache_timeout)
{
}


// The settings of an index just read, as the resolver takes them: a missing replica asks to rebuild, no settings at all
// are the defaults of a new index.
static void
initialize_loaded([[maybe_unused]] const std::string& unsharded_normalized_path, IndexSettings& index_settings, bool& rebuild)
{
	if (!index_settings.shards.empty()) {
		for (auto& shard : index_settings.shards) {
			if (shard.nodes.empty()) {
				rebuild = true;  // There were missing replicas, rebuild!
				break;
			}
		}
		L_SHARDS("Node settings for {} loaded", unsharded_normalized_path);
	} else {
		index_settings.num_shards = opts.num_shards;
		index_settings.num_replicas_plus_master = opts.num_replicas + 1;
		index_settings.modified = true;
		index_settings.saved = false;
		L_SHARDS("Node settings for {} initialized", unsharded_normalized_path);
	}
}


// Places the shards of a new index on nodes, and settles the replicas of all.
static void
place_shards(const std::string& unsharded_normalized_path, IndexSettings& index_settings)
{
	L_SHARDS("    Configuring {} replicas for {} shards", index_settings.num_replicas_plus_master - 1, index_settings.num_shards);

	std::vector<std::shared_ptr<const Node>> node_nodes;
	if (index_settings.shards.empty()) {
		size_t routing_key = jump_consistent_hash(unsharded_normalized_path, Node::total_nodes());
		index_settings.shards = calculate_shards(routing_key, node_nodes, index_settings.num_shards);
		assert(!index_settings.shards.empty());
		index_settings.modified = true;
		index_settings.saved = false;
	}
	settle_replicas(index_settings, node_nodes, index_settings.num_replicas_plus_master);
}


// Puts the settings of an index, and of each of its shards, in the cache.
void
IndexResolverLRU::store_settings(const std::string& unsharded_normalized_path, const IndexSettings& index_settings, std::uint64_t epoch)
{
	std::lock_guard<std::mutex> lk(resolve_index_lru_mtx);
	if (epoch_.load(std::memory_order_acquire) != epoch) {
		return;   // read before an invalidation: maybe of a deleted index
	}
	resolve_index_lru[unsharded_normalized_path] = std::make_shared<const IndexSettings>(
		index_settings.version,
		index_settings.loaded,
		index_settings.saved,
		index_settings.modified,
		index_settings.num_shards,
		index_settings.num_replicas_plus_master,
		index_settings.shards);
	size_t shard_num = 0;
	for (auto& shard : index_settings.shards) {
		assert(!shard.nodes.empty());
		auto shard_normalized_path = strings::format("{}/.__{}", unsharded_normalized_path, ++shard_num);
		std::vector<IndexSettingsShard> shard_shards;
		shard_shards.push_back(shard);
		resolve_index_lru[shard_normalized_path] = std::make_shared<const IndexSettings>(
			shard.version,
			index_settings.loaded,
			index_settings.saved,
			shard.modified,
			1,
			index_settings.num_replicas_plus_master,
			shard_shards);
	}
}


// Posts a settings flight's work to the pool's control loop (D208): false, leaving `work`, with no loop to run it.
static bool
post_detached(task::task<void>& work)
{
	const auto& manager = XapiandManager::manager();
	return manager && manager->database_pool && manager->database_pool->post_detached(work);
}


// The gate of the index at `path` a settings save holds (docs/mechanisms/index-delete.md): entered, as a write a request
// learns of holds it, so it waits only while a delete holds the path (busy past `bound`), and at once where the
// request holds the path's gate already. None with no pool (a test's resolver).
static task::task<IndexGates::hold>
save_gate(const std::string& path, const cluster::WaitBound& bound)
{
	const auto& manager = XapiandManager::manager();
	if (!manager || !manager->database_pool || index_path::internal(path)) {
		co_return IndexGates::hold{};
	}
	co_return co_await manager->database_pool->gates().enter(path, bound, {});
}


// A request's wait on detached settings work, `wait(token)`, ended by its bound: busy (a 503 with Retry-After) past
// the deadline, the work going on. `unrequested` arms no token: the work's own waits bound it.
template <typename Wait>
static task::task<IndexSettings>
bounded(const cluster::WaitBound& bound, std::string_view path, std::string_view what, Wait wait)
{
	std::optional<task::deadline<engine::Host>> expiry;
	task::cancel_token token;
	if (auto* host = engine::Host::current(); host != nullptr && bound.requested()) {
		expiry.emplace(*host, bound.deadline(), task::cancel_token{});
		token = expiry->token();
	}
	try {
		co_return co_await wait(token);
	} catch (const task::cancelled&) {
		if (token.reason() != task::cancel_reason::deadline) {
			throw;
		}
	}
	throw engine::Error(engine::errc::busy, strings::format("The {} of index {} did not end by the request's deadline", what, repr(path)));
}


// Saves the settings of an index and puts them in the cache, as the call that saves them would, before its flight
// ends: a request answered busy while it runs finds them saved.
task::task<IndexSettings>
IndexResolverLRU::save_and_publish(const std::string& unsharded_normalized_path, IndexSettings index_settings, std::uint64_t epoch, std::shared_ptr<IndexGates::hold> gate)
{
	(void)gate;   // held to this frame's end
	if (before_settings_save) {
		co_await before_settings_save();
	}
	co_await save_settings(unsharded_normalized_path, index_settings);
	store_settings(unsharded_normalized_path, index_settings, epoch);
	co_return index_settings;
}


// Reads the settings of an index, places a new index's shards, and puts them in the cache, as the call that needs them
// would, before the flight ends.
task::task<IndexSettings>
IndexResolverLRU::load_and_publish(const std::string& unsharded_normalized_path)
{
	const auto epoch = epoch_.load(std::memory_order_acquire);
	auto index_settings = co_await load_settings(unsharded_normalized_path);
	if (before_settings_store) {
		co_await before_settings_store();
	}
	bool rebuild = false;
	initialize_loaded(unsharded_normalized_path, index_settings, rebuild);
	if (rebuild || index_settings.shards.empty()) {
		place_shards(unsharded_normalized_path, index_settings);
	}
	store_settings(unsharded_normalized_path, index_settings, epoch);
	co_return index_settings;
}


std::optional<IndexSettings>
IndexResolverLRU::cached_settings(const std::string& unsharded_normalized_path)
{
	std::lock_guard<std::mutex> lk(resolve_index_lru_mtx);
	auto it = resolve_index_lru.find(unsharded_normalized_path);
	if (it != resolve_index_lru.end() && !it->second->shards.empty()) {
		return *it->second;
	}
	return std::nullopt;
}


// A request's own settings (its body's `_settings`) and strictness (its `_strict` over the server's).
static const MsgPack*
request_settings(const MsgPack* request, bool& strict)
{
	if (request == nullptr || !request->is_map()) {
		return nullptr;
	}
	auto strict_it = request->find(RESERVED_STRICT);
	if (strict_it != request->end()) {
		auto& strict_val = strict_it.value();
		if (!strict_val.is_boolean()) {
			THROW(ClientError, "Data inconsistency, '{}' must be boolean", RESERVED_STRICT);
		}
		strict = strict_val.as_boolean();
	}
	auto settings_it = request->find(RESERVED_SETTINGS);
	return settings_it != request->end() ? &settings_it.value() : nullptr;
}


// Applies a request's settings to an index's current ones and raises each refusal of a resolve, the strict ones only
// when it writes. Writes nothing (docs/mechanisms/index-delete.md, "Refusals before the place").
static void
apply_settings(IndexSettings& index_settings, const MsgPack* settings, bool strict, bool writable, bool& rebuild)
{
	if (settings == nullptr) {
		if (writable && strict && !index_settings.loaded) {
			THROW(MissingTypeError, "Index settings are missing");
		}
		return;
	}

	auto num_shards = index_settings.num_shards;
	auto num_replicas_plus_master = index_settings.num_replicas_plus_master;

	auto num_shards_it = settings->find("number_of_shards");
	if (num_shards_it != settings->end()) {
		auto& num_shards_val = num_shards_it.value();
		if (!num_shards_val.is_number()) {
			THROW(ClientError, "Data inconsistency, 'number_of_shards' must be integer");
		}
		num_shards = num_shards_val.u64();
		if (num_shards == 0 || num_shards > 9999UL) {
			THROW(ClientError, "Invalid 'number_of_shards' setting");
		}
	} else if (writable && strict && !index_settings.loaded) {
		THROW(MissingTypeError, "Value of 'number_of_shards' is missing");
	}

	auto num_replicas_it = settings->find("number_of_replicas");
	if (num_replicas_it != settings->end()) {
		auto& num_replicas_val = num_replicas_it.value();
		if (!num_replicas_val.is_number()) {
			THROW(ClientError, "Data inconsistency, 'number_of_replicas' must be numeric");
		}
		num_replicas_plus_master = num_replicas_val.u64() + 1;
		if (num_replicas_plus_master == 0 || num_replicas_plus_master > 9999UL) {
			THROW(ClientError, "Invalid 'number_of_replicas' setting");
		}
	} else if (writable && strict && !index_settings.loaded) {
		THROW(MissingTypeError, "Value of 'number_of_replicas' is missing");
	}

	// Loaded settings always have their shards; the ones a create checks against its record have only their count.
	if (index_settings.loaded && num_shards != index_settings.num_shards) {
		THROW(ClientError, "It is not allowed to change 'number_of_shards' setting");
	}
	if (!index_settings.shards.empty() && (num_shards != index_settings.num_shards || num_replicas_plus_master != index_settings.num_replicas_plus_master)) {
		rebuild = true;
	}

	if (index_settings.num_replicas_plus_master != num_replicas_plus_master) {
		index_settings.num_replicas_plus_master = num_replicas_plus_master;
		index_settings.modified = true;
		index_settings.saved = false;
	}

	if (index_settings.num_shards != num_shards) {
		index_settings.num_shards = num_shards;
		index_settings.modified = true;
		index_settings.saved = false;
		index_settings.shards.clear();
	}
}


IndexSettings
requested_settings(IndexSettings current, const MsgPack* request)
{
	auto strict = opts.strict;
	const auto* settings = request_settings(request, strict);
	bool rebuild = false;
	apply_settings(current, settings, strict, true, rebuild);
	return current;
}


task::task<IndexSettings>
IndexResolverLRU::resolve_index_settings(std::string_view normalized_path, cluster::WaitBound bound, bool writable, const MsgPack* settings, bool reload, bool rebuild, bool clear)
{
	L_CALL("IndexResolverLRU::resolve_index_settings({}, {}, {}, {}, {}, {})", repr(normalized_path), writable, settings ? settings->to_string() : "null", reload, rebuild, clear);

	// Before any read: what this call caches is refused once an invalidation runs after this.
	const auto epoch = epoch_.load(std::memory_order_acquire);

	auto strict = opts.strict;
	settings = request_settings(settings, strict);

	IndexSettings index_settings;

	if (strings::startswith(normalized_path, ".xapiand/")) {
		// Everything inside .xapiand lives on the local node.
		if (settings) {
			THROW(ClientError, "Cannot modify settings of cluster indexes.");
		}

		IndexSettingsShard shard;
		shard.nodes.push_back(Node::get_local_node()->name());

		if (normalized_path == ".xapiand/indexes") {
			// The reserved indexes database has the default number of shards
			for (size_t i = 0; i < opts.num_shards; ++i) {
				index_settings.shards.push_back(shard);
			}
			index_settings.num_shards = opts.num_shards;
		} else {
			// Everything else inside .xapiand has a single shard
			// (.xapiand/nodes, .xapiand/indexes/.__N, .xapiand/* etc.)
			index_settings.shards.push_back(shard);
			index_settings.num_shards = 1;
		}

		co_return index_settings;
	}

	std::unique_lock<std::mutex> lk(resolve_index_lru_mtx);

	auto it_e = resolve_index_lru.end();
	auto it = it_e;

	if (!settings && !reload && !rebuild && !clear) {
		it = resolve_index_lru.find(std::string(normalized_path));
		if (it != it_e) {
			index_settings = *it->second;
			if (!writable || index_settings.saved) {
				co_return index_settings;
			}
		}
	}

	bool store_lru = false;

	auto unsharded = unsharded_path(normalized_path);
	std::string unsharded_normalized_path = std::string(unsharded.first);

	if (!reload) {
		it = resolve_index_lru.find(unsharded_normalized_path);
	}

	if (it != it_e) {
		if (clear) {
			resolve_index_lru.erase(it);
			co_return IndexSettings{};
		}
		index_settings = *it->second;
		lk.unlock();
		L_SHARDS("Node settings for {} loaded from LRU", unsharded_normalized_path);
	} else {
		lk.unlock();
		if (reload) {
			// A reload wants the settings as they are now: its own read, joined by its bound.
			index_settings = co_await bounded(bound, unsharded_normalized_path, "settings reload", [&](const task::cancel_token& token) {
				return settings_own.join(
					++own_,
					[this, path = unsharded_normalized_path]() -> task::task<IndexSettings> {
						auto loaded = co_await load_settings(path);
						if (before_settings_store) {
							co_await before_settings_store();
						}
						co_return loaded;
					},
					[] { return std::optional<IndexSettings>(); },
					post_detached, token);
			});
		} else {
			if (before_settings_claim) {
				co_await before_settings_claim();
			}
			index_settings = co_await bounded(bound, unsharded_normalized_path, "settings load", [&](const task::cancel_token& token) {
				return settings_loads.join(
					unsharded_normalized_path,
					[this, path = unsharded_normalized_path] { return load_and_publish(path); },
					[this, path = unsharded_normalized_path] { return cached_settings(path); },
					post_detached, token);
			});
		}
		store_lru = true;
		initialize_loaded(unsharded_normalized_path, index_settings, rebuild);
	}

	assert(Node::total_nodes());

	apply_settings(index_settings, settings, strict, writable, rebuild);

	if (rebuild || index_settings.shards.empty()) {
		place_shards(unsharded_normalized_path, index_settings);

		store_lru = true;
	}

	if (!index_settings.shards.empty()) {
		if (writable && !index_settings.saved) {
			// Saves of an index's settings take turns: this request joins the one in flight, or runs its own, then puts
			// its settings over what was saved and saves again only if they change it. The save runs to its end
			// detached, waited for by this request's bound; it holds the index's gate, so a delete waits for it.
			while (!index_settings.saved) {
				auto gate = std::make_shared<IndexGates::hold>(co_await save_gate(unsharded_normalized_path, bound));
				index_settings = co_await bounded(bound, unsharded_normalized_path, "settings save", [&](const task::cancel_token& token) {
					return settings_saves.join(
						unsharded_normalized_path,
						[this, path = unsharded_normalized_path, unsaved = index_settings, epoch, gate] { return save_and_publish(path, unsaved, epoch, gate); },
						[] { return std::optional<IndexSettings>(); },
						post_detached, token);
				});
				rebuild = false;
				apply_settings(index_settings, settings, strict, writable, rebuild);
				if (rebuild) {
					place_shards(unsharded_normalized_path, index_settings);
				}
			}
		} else if (store_lru) {
			store_settings(unsharded_normalized_path, index_settings, epoch);
		}

		IndexSettings shard_settings;
		{
			size_t shard_num = 0;
			for (auto& shard : index_settings.shards) {
				assert(!shard.nodes.empty());
				auto shard_normalized_path = strings::format("{}/.__{}", unsharded_normalized_path, ++shard_num);
				if (shard_normalized_path == normalized_path) {
					std::vector<IndexSettingsShard> shard_shards;
					shard_shards.push_back(shard);
					shard_settings = IndexSettings(
						shard.version,
						index_settings.loaded,
						index_settings.saved,
						shard.modified,
						1,
						index_settings.num_replicas_plus_master,
						shard_shards);
					break;
				}
			}
		}

		if (!shard_settings.shards.empty()) {
			co_return shard_settings;
		}
	}
	co_return index_settings;
}


// The endpoints of `index_settings`' shards for `endpoint` (one shard when `sharded`, its path a shard's): each shard's
// first active node; a write's inactive first node asks to rebuild when `retry`, a read's falls to the next.
static void
endpoints_of(Endpoints& endpoints, const IndexSettings& index_settings, const Endpoint& endpoint, const std::string& unsharded_normalized_path, bool sharded, bool writable, bool retry, bool& rebuild)
{
	const auto n_shards = index_settings.shards.size();
	size_t shard_num = 0;
	for (const auto& shard : index_settings.shards) {
		auto path = n_shards == 1 ? unsharded_normalized_path : strings::format("{}/.__{}", unsharded_normalized_path, ++shard_num);
		if (!sharded || path == endpoint.path) {
			Endpoint node_endpoint;
			for (const auto& name : shard.nodes) {
				const auto node = Node::get_node(name);
				node_endpoint = Endpoint(path, node);
				if (writable) {
					if (Node::is_active(node)) {
						L_SHARDS("Active writable node used (of {} nodes) {}", Node::total_nodes(), node ? node->__repr__() : "null");
						break;
					}
					rebuild = retry;
					break;
				} else {
					if (Node::is_active(node)) {
						L_SHARDS("Active node used (of {} nodes) {}", Node::total_nodes(), node ? node->__repr__() : "null");
						break;
					}
					L_SHARDS("Inactive node ignored (of {} nodes) {}", Node::total_nodes(), node ? node->__repr__() : "null");
				}
			}
			endpoints.add(node_endpoint);
			if (rebuild || sharded) {
				break;
			}
		}
	}
}


std::optional<Endpoints>
IndexResolverLRU::cached_endpoints(const Endpoint& endpoint, const MsgPack* settings)
{
	auto strict = opts.strict;
	if (request_settings(settings, strict) != nullptr) {
		return std::nullopt;   // the request's settings apply: resolve_index_settings reads them
	}
	const auto unsharded = unsharded_path(endpoint.path);
	if (strings::startswith(unsharded.first, ".xapiand/")) {
		return std::nullopt;   // never cached: resolve_index_settings makes them
	}
	const std::string unsharded_normalized_path(unsharded.first);
	std::shared_ptr<const IndexSettings> index_settings;
	{
		std::lock_guard<std::mutex> lk(resolve_index_lru_mtx);
		const auto it = resolve_index_lru.find(unsharded_normalized_path);
		if (it == resolve_index_lru.end()) {
			return std::nullopt;
		}
		index_settings = it->second;
	}
	read_hits_.fetch_add(1, std::memory_order_relaxed);
	Endpoints endpoints;
	bool rebuild = false;
	endpoints_of(endpoints, *index_settings, endpoint, unsharded_normalized_path, unsharded.second, false, false, rebuild);
	return endpoints;
}


task::task<Endpoints>
IndexResolverLRU::resolve_index_endpoints(const Endpoint& endpoint, cluster::WaitBound bound, bool writable, const MsgPack* settings)
{
	L_CALL("IndexResolverLRU::resolve_index_endpoints({}, {}, {})", repr(endpoint.to_string()), writable, settings ? settings->to_string() : "null");

	auto unsharded = unsharded_path(endpoint.path);
	std::string unsharded_normalized_path_holder;
	if (unsharded.second) {
		unsharded_normalized_path_holder = std::string(unsharded.first);
	}
	auto& unsharded_normalized_path = unsharded.second ? unsharded_normalized_path_holder : endpoint.path;

	bool rebuild = false;
	int t = CONFLICT_RETRIES;
	while (true) {
		try {
			Endpoints endpoints;

			const auto index_settings = co_await resolve_index_settings(unsharded_normalized_path, bound, writable, settings, t != CONFLICT_RETRIES, rebuild, false);
			bool retry = !rebuild;
			rebuild = false;

			endpoints_of(endpoints, index_settings, endpoint, unsharded_normalized_path, unsharded.second, writable, retry, rebuild);

			if (!rebuild) {
				co_return endpoints;
			}
		} catch (const engine::Error& error) {
			if (error.kind != engine::errc::version_conflict || --t == 0) { throw; }
		}
	}
}


void
IndexResolverLRU::invalidate_settings(const std::string& uri)
{
	L_CALL("IndexResolverLRU::invalidate_settings({})", repr(uri));

	epoch_.fetch_add(1, std::memory_order_acq_rel);   // before the erase: a load that read before it caches nothing
	std::unique_lock<std::mutex> lk(resolve_index_lru_mtx);
	Endpoint endpoint(uri);
	auto unsharded = unsharded_path(endpoint.path);
	std::string unsharded_normalized_path = std::string(unsharded.first);
	auto it_e = resolve_index_lru.end();
	auto it = resolve_index_lru.find(unsharded_normalized_path);
	if (it != it_e) {
		const auto num_shards = it->second->num_shards;
		if (num_shards > 1) {
			for (size_t i = 1; i <= num_shards; ++i) {
				resolve_index_lru.erase(strings::format("{}/.__{}", unsharded_normalized_path, i));
			}
		}
		resolve_index_lru.erase(it);
	}
}
