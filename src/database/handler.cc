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

#include "database/handler.h"

#include <algorithm>                        // for min, move
#include <atomic>                           // for std::atomic
#include <array>                            // for std::array
#include <cassert>                          // for assert
#include <cctype>                           // for tolower
#include <cmath>                            // for std::llround
#include <cstring>                          // for std::strlen
#include <chrono>                           // for std::chrono::steady_clock
#include <exception>                        // for std::exception
#include <functional>                       // for std::hash, std::equal_to
#include <limits>                           // for std::numeric_limits
#include <new>                              // for std::bad_alloc
#include <optional>                         // for std::optional
#include <span>                             // for std::span
#include <string>                           // for std::string
#include <string_view>                      // for std::string_view
#include <unordered_map>                    // for std::unordered_map
#include <unordered_set>                    // for std::unordered_set
#include <tuple>                            // for std::tie
#include <utility>                          // for std::move
#if defined(__SANITIZE_ADDRESS__)
#define REGION_ASAN 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define REGION_ASAN 1
#endif
#endif
#ifdef REGION_ASAN
#include <sanitizer/asan_interface.h>       // for __asan_poison_memory_region
#endif

#include "cast.h"                           // for Cast
#include "lua/exception.h"               // for lua::Error
#include "database/command.h"               // for COMMAND_ENTRY_BYTES
#include "cluster/deadline.h"              // for cluster::WaitBound, cluster::unrequested
#include "cluster/fan_out.h"               // for cluster::fan_out
#include "database/lock.h"                  // for lock_shard
#include "database/schema.h"                // for Schema, required_spc_t
#include "exception_engine.h"                     // for QueryParserError
#include "database/schemas_lru.h"           // for SchemasLRU
#include "database/shard.h"                 // for Shard
#include "database/shard_group.h"           // for ShardGroup, propose_entry, next_chunked_id
#include "database/utils.h"                 // for split_path_id, UNKNOWN_REVISION, make_msgpack_unpacker
#include "consensus/driver.h"               // for kronuz::consensus::superseded
#include "strata/group/answer.hh"           // for strata::group::answer, ack
#include "stopper.h"                       // for StopWordsMismatchError
#include "database/wide_search.h"           // for wide_search::pins
#include "xapiand_exception.h"                      // for ClientError
#include "sha256.h"                         // for SHA256
#include "io.hh"                            // for io::write (for MsgPack::serialize)
#include "length.h"                         // for serialize_string, unserialize_string
#include "log.h"                            // for L_CALL
#include "msgpack.h"                        // for MsgPack
#include "msgpack_patcher.h"                // for apply_patch
#include "multivalue/geospatialrange.h"     // for GeoSpatialRange
#include "multivalue/range.h"               // for MultipleValueRange, MultipleValueGE, MultipleValueLE
#include "multivalue/keymaker.h"            // for Multi_MultiValueKeyMaker
#include "opts.h"                           // for opts::
#include "engine/host_asio.h"               // for engine::AsioHost, engine::counted
#include "engine/open.h"                    // for engine::check
#include "engine/search.h"                  // for engine::search, prepare
#include "engine/strata/document.h"      // for engine::strata::StrataDocument::key
#include "engine/sync.h"                    // for engine::sync_wait
#include "query_dsl.h"                      // for QueryDSL
#include "random.hh"                        // for random_int
#include "rapidjson/document.h"             // for Document
#include "repr.hh"                          // for repr
#include "more_like_this.h"                 // for mlt::document_terms, mlt::to_info
#include "reserved/query_dsl.h"             // for RESERVED_QUERYDSL_*
#include "reserved/schema.h"                // for RESERVED_*
#include "response.h"                       // for RESPONSE_*
#include "script.h"                         // for Script
#include "xapiand_strings.hh"                       // for strings::from_bytes
#include "serialize.h"                      // for cast, serialize, type
#include "server/http_utils.h"              // for catch_http_errors
#include "work_pool.hh"                     // for WorkPool::threads

#ifdef XAPIAND_LUA
#include "lua/processor.h"                  // for lua namespace
#endif


// #undef L_DEBUG
// #define L_DEBUG L_GREY
// #undef L_CALL
// #define L_CALL L_STACKED_DIM_GREY
// #undef L_INDEX
// #define L_INDEX L_CHOCOLATE


constexpr int SCHEMA_RETRIES   = 10;   // Number of tries for schema operations
constexpr int CONFLICT_RETRIES = 10;   // Number of tries for resolving version conflicts

constexpr size_t NON_STORED_SIZE_LIMIT = 1024 * 1024;

const std::string dump_documents_header("xapiand-dump-docs");


engine::docid
to_docid(std::string_view document_id)
{
	L_CALL("to_docid({})", document_id);

	if (document_id.size() > 1 && document_id[0] == '&') {
		document_id.remove_prefix(1);
		try {
			return static_cast<engine::docid>(strict_stoull(document_id));
		} catch (const std::invalid_argument& er) {
			THROW(ClientError, "Value {} cannot be cast to integer [{}]", repr(document_id), er.what());
		} catch (const std::out_of_range& er) {
			THROW(ClientError, "Value {} cannot be cast to integer [{}]", repr(document_id), er.what());
		}
	}
	return static_cast<engine::docid>(0);
}


bool
has_document_id(const MsgPack& document_id)
{
	switch (document_id.get_type()) {
		case MsgPack::Type::UNDEFINED:
		case MsgPack::Type::NIL:
			return false;
		case MsgPack::Type::STR:
			return !document_id.empty();
		case MsgPack::Type::BOOLEAN:
			return document_id.boolean();
		default:
			return true;
	}
}


std::uint64_t
numeric_id(std::string_view key)
{
	if (key.size() < 2 || key[0] != 'N') {
		return 0;
	}
	const auto id = Unserialize::id(key.substr(1));
	return id && *id >= 1 && *id <= MAX_NUMERIC_ID ? *id : 0;
}


std::string
numeric_key(std::uint64_t id)
{
	return document_key(Serialize::id(id), 'N');  // the key a PUT of the integer id names
}


std::size_t
id_bucket(std::string_view key)
{
	if (const auto id = numeric_id(key); id != 0) {
		return static_cast<std::size_t>((id - 1) % ID_BUCKETS);
	}
	return static_cast<std::size_t>(key_placement_hash(key) % ID_BUCKETS);
}


std::size_t
bucket_shard(std::size_t bucket, std::size_t n_shards)
{
	return bucket % n_shards;
}


std::size_t
id_shard(std::string_view key, std::size_t n_shards)
{
	return n_shards > 1 ? bucket_shard(id_bucket(key), n_shards) : 0;
}


std::uint64_t
next_auto_id(std::uint64_t high, std::size_t shard_num, std::size_t n_shards)
{
	// Within ID_BUCKETS steps every bucket comes once, so a shard that owns one finds it.
	for (std::uint64_t id = high + 1, last = high + ID_BUCKETS; id <= last && id <= MAX_NUMERIC_ID; ++id) {
		if (bucket_shard(static_cast<std::size_t>((id - 1) % ID_BUCKETS), n_shards) == shard_num) {
			return id;
		}
	}
	return 0;
}


// The version a write expects: none for UNKNOWN_REVISION.
static std::optional<engine::rev>
expected_of(engine::rev document_ver)
{
	return document_ver == UNKNOWN_REVISION ? std::nullopt : std::optional<engine::rev>(document_ver);
}


static void
inject_blob(Data& data, const MsgPack& obj)
{
	auto blob_it = obj.find(RESERVED_BLOB);
	if (blob_it == obj.end()) {
		THROW(ClientError, "Data inconsistency, objects in '{}' must contain '{}'", RESERVED_DATA, RESERVED_BLOB);
	}
	auto& blob_value = blob_it.value();
	if (!blob_value.is_string()) {
		THROW(ClientError, "Data inconsistency, '{}' must be a string", RESERVED_BLOB);
	}

	auto content_type_it = obj.find(RESERVED_CONTENT_TYPE);
	if (content_type_it == obj.end()) {
		THROW(ClientError, "Data inconsistency, objects in '{}' must contain '{}'", RESERVED_DATA, RESERVED_CONTENT_TYPE);
	}
	auto& content_type_value = content_type_it.value();
	auto ct_type = ct_type_t(content_type_value.is_string() ? content_type_value.str_view() : "");
	if (ct_type.empty()) {
		THROW(ClientError, "Data inconsistency, '{}' must be a valid content type string", RESERVED_CONTENT_TYPE);
	}

	std::string_view type;
	auto type_it = obj.find(RESERVED_TYPE);
	if (type_it == obj.end()) {
		type = "inplace";
	} else {
		auto& type_value = type_it.value();
		if (!type_value.is_string()) {
			THROW(ClientError, "Data inconsistency, '{}' must be either \"inplace\" or \"stored\"", RESERVED_TYPE);
		}
		type = type_value.str_view();
	}

	if (type == "inplace") {
		auto blob = blob_value.str_view();
		if (blob.size() > NON_STORED_SIZE_LIMIT) {
			THROW(ClientError, "Non-stored object has a size limit of {}", strings::from_bytes(NON_STORED_SIZE_LIMIT));
		}
		data.update(ct_type, blob);
	} else if (type == "stored") {
		data.update(ct_type, -1, 0, 0, blob_value.str_view());
	} else {
		THROW(ClientError, "Data inconsistency, '{}' must be either \"inplace\" or \"stored\"", RESERVED_TYPE);
	}
}


static void
inject_data(Data& data, const MsgPack& obj)
{
	auto data_it = obj.find(RESERVED_DATA);
	if (data_it != obj.end()) {
		auto& _data = data_it.value();
		switch (_data.get_type()) {
			case MsgPack::Type::STR: {
				auto blob = _data.str_view();
				if (blob.size() > NON_STORED_SIZE_LIMIT) {
					THROW(ClientError, "Non-stored object has a size limit of {}", strings::from_bytes(NON_STORED_SIZE_LIMIT));
				}
				data.update("application/octet-stream", blob);
				break;
			}
			case MsgPack::Type::NIL:
			case MsgPack::Type::UNDEFINED:
				data.erase("application/octet-stream");
				break;
			case MsgPack::Type::MAP:
				inject_blob(data, _data);
				break;
			case MsgPack::Type::ARRAY:
				for (auto& blob : _data) {
					inject_blob(data, blob);
				}
				break;
			default:
				THROW(ClientError, "Data inconsistency, '{}' must be an array or an object", RESERVED_DATA);
		}
	}
}


MsgPack
document_id_of(const MsgPack& body)
{
	auto f_it = body.find(ID_FIELD_NAME);
	if (f_it == body.end()) {
		return MsgPack();
	}
	const auto& field = f_it.value();
	if (!field.is_map()) {
		return field;
	}
	auto fv_it = field.find(RESERVED_VALUE);
	return fv_it == field.end() ? MsgPack() : fv_it.value();
}


// Takes the `_op_type` out of an object: its value, "index" when it has none.
static std::string
take_op_type(MsgPack& body)
{
	std::string op_type = "index";
	auto f_it = body.find(RESERVED_OP_TYPE);
	if (f_it != body.end()) {
		op_type = f_it.value().as_str();
		body.erase(f_it);
	}
	return op_type;
}


// Finishes a prepared document: its record, raw (finalise_write compresses it once, in the shard's turn), and the
// version the write asks for. After Schema::index, which reads `data` for a script's old document; `data` is left as
// it was.
static void
finish_prepared(std::tuple<std::string, engine::Document, MsgPack>& prepared, const Data& data, engine::rev document_ver)
{
	auto& doc = std::get<1>(prepared);
	if (auto record = data.record_with(std::get<2>(prepared)); !record.empty()) {
		doc.set_data(std::move(record));
	}
	if (document_ver != UNKNOWN_REVISION) {
		doc.add_value(DB_SLOT_VERSION, Serialize::version(document_ver));
	} else if (!data.version.empty()) {
		doc.add_value(DB_SLOT_VERSION, data.version);
	}
}


// Offers a schema change made over `old_schema`: false when another change came first (the prepare runs again).
static task::task<bool>
offer_schema(DatabaseHandler* db_handler, std::shared_ptr<const MsgPack> old_schema, std::shared_ptr<const MsgPack> new_schema)
{
	if (!new_schema) {
		co_return true;
	}
	auto manager = XapiandManager::manager();
	co_return manager && co_await manager->schemas->set(db_handler, old_schema, new_schema);
}


/*
 *  ____        _        _                    _   _                 _ _
 * |  _ \  __ _| |_ __ _| |__   __ _ ___  ___| | | | __ _ _ __   __| | | ___ _ __
 * | | | |/ _` | __/ _` | '_ \ / _` / __|/ _ \ |_| |/ _` | '_ \ / _` | |/ _ \ '__|
 * | |_| | (_| | || (_| | |_) | (_| \__ \  __/  _  | (_| | | | | (_| | |  __/ |
 * |____/ \__,_|\__\__,_|_.__/ \__,_|___/\___|_| |_|\__,_|_| |_|\__,_|_|\___|_|
 *
 */


DatabaseHandler::DatabaseHandler(cluster::WaitBound bound)
	: flags(0),
	  bound_(bound) { }


DatabaseHandler::DatabaseHandler(const Endpoints& endpoints_, cluster::WaitBound bound, int flags_, std::shared_ptr<std::unordered_set<std::string>> context_)
	: flags(flags_),
	  endpoints(endpoints_),
	  context(std::move(context_)),
	  bound_(bound) { }


namespace {

std::atomic<std::uint64_t> read_schemas_built_{0};

// The read Schema each thread built over an index's cached schema, by index: a read of the same version (the cache's
// MsgPack, by identity, with its origin) shares it instead of building its own. Readers call only its const members;
// a new version replaces the index's entry, and the map clears at its limit.
class ReadSchemas {
	static constexpr std::size_t limit = 64;
	struct Built {
		std::string origin;
		std::shared_ptr<Schema> schema;
	};
	struct Hash {
		using is_transparent = void;
		std::size_t operator()(std::string_view key) const noexcept { return std::hash<std::string_view>{}(key); }
	};
	std::unordered_map<std::string, Built, Hash, std::equal_to<>> built;

public:
	std::shared_ptr<Schema> get(std::string_view index, std::shared_ptr<const MsgPack> schema, std::string origin) {
		auto it = built.find(index);
		if (it != built.end() && it->second.schema->get_const_schema() == schema && it->second.origin == origin) {
			return it->second.schema;
		}
		const auto* version = schema.get();
		auto schema_ptr = std::make_shared<Schema>(std::move(schema), nullptr, origin);
		if (schema_ptr->get_const_schema().get() != version) {
			return schema_ptr;   // a corrupt schema, read as the initial one: no version to share
		}
		if (it == built.end()) {
			if (built.size() >= limit) {
				built.clear();
			}
			it = built.emplace(std::string(index), Built{}).first;
		}
		it->second = Built{std::move(origin), schema_ptr};
		read_schemas_built_.fetch_add(1, std::memory_order_relaxed);
		return schema_ptr;
	}
};

thread_local ReadSchemas read_schemas;

}  // namespace


std::uint64_t
DatabaseHandler::read_schemas_built() noexcept
{
	return read_schemas_built_.load(std::memory_order_relaxed);
}


task::task<std::shared_ptr<Schema>>
DatabaseHandler::get_schema(const MsgPack* obj)
{
	L_CALL("DatabaseHandler::get_schema(<obj>)");

	auto manager = XapiandManager::manager();
	if (!manager) {
		co_return nullptr;
	}
	auto s = co_await manager->schemas->get(this, obj);
	const auto index = unsharded_path(endpoints[0].path).first;
	const bool writable = (flags & DB_WRITABLE) != 0;
	std::shared_ptr<Schema> schema_ptr;
	if (obj == nullptr && !writable && !std::get<1>(s)) {
		schema_ptr = read_schemas.get(index, std::move(std::get<0>(s)), std::move(std::get<2>(s)));
	} else {
		schema_ptr = std::make_shared<Schema>(std::move(std::get<0>(s)), std::move(std::get<1>(s)), std::move(std::get<2>(s)));
	}
	schema_ptr->check_stop_words(index, writable);
	co_return schema_ptr;
}


void
DatabaseHandler::reset(const Endpoints& endpoints_, int flags_, const std::shared_ptr<std::unordered_set<std::string>>& context_)
{
	L_CALL("DatabaseHandler::reset({}, {:#x})", repr(endpoints_.to_string()), flags_);

	if (endpoints_.empty()) {
		THROW(ClientError, "It is expected at least one endpoint");
	}

	if (endpoints != endpoints_ || flags != flags_) {
		endpoints = endpoints_;
		flags = flags_;
	}

	context = context_;
}


task::task<MsgPack>
DatabaseHandler::check()
{
	L_CALL("DatabaseHandler::check()");

	MsgPack errors = MsgPack::MAP();
	for (size_t n = 0; n < endpoints.size(); ++n) {
		if (routed_shard && n != *routed_shard) {
			continue;   // a routed part checks its shard: the others may be placed on other nodes
		}
		auto& endpoint = endpoints[n];
		try {
			// The check runs in the index's turn, on the engine the node has open.
			lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
			co_await lk_shard.pin();
			auto result = co_await lk_shard->check();
			if (result.failure.empty()) {
				errors[endpoint.path] = result.errors;
			} else {
				errors[endpoint.path] = result.failure;
			}
		} catch (...) {
			L_EXC("Check: Unknown error");
			errors[endpoint.path] = "Unknown error";
		}
	}
	co_return MsgPack{
		{"errors", errors},
	};
}


task::task<std::unique_ptr<MsgPack>>
DatabaseHandler::call_script(const MsgPack& object, const std::string& term_id, const Script& script, const Data& data)
{
#ifdef XAPIAND_LUA
	auto doc = std::make_unique<MsgPack>(object);

	MsgPack old_doc;
	if (data.version.empty()) {
		Data current_data;
		try {
			auto current_document = co_await get_document_term(term_id);
			current_data = Data(co_await current_document.get_data());
			data.version = co_await current_document.get_value(DB_SLOT_VERSION);  // update version in data
		} catch (const engine::Error& error) {
			if (!engine::is_missing(error.kind)) { throw; }
		}
		old_doc = current_data.get_obj();
	} else {
		old_doc = data.get_obj();
	}

	L_INDEX("Script: call({}, {})", doc->to_string(4), old_doc.to_string(4));

	// Compiled and run without a wait between: the processor is this thread's own.
	auto processor = co_await lua::Processor::compile(script, bound_);
	co_await (*processor)(method, *doc, old_doc, script.get_params(), budget);
	co_return doc;
#else
	THROW(ClientError, "Script type 'lua' (Lua scripting) not available.");
	co_return nullptr;
#endif
}


task::task<std::tuple<std::string, engine::Document, MsgPack>>
DatabaseHandler::prepare(const MsgPack& document_id, engine::rev document_ver, const MsgPack& obj, Data& data, size_t seq)
{
	L_CALL("DatabaseHandler::prepare({}, {}, <data>, <seq>)", repr(document_id.to_string()), obj.to_string());

	std::tuple<std::string, engine::Document, MsgPack> prepared;

	if (document_ver != UNKNOWN_REVISION && !data.version.empty()) {
		const auto current = Unserialize::version(data.version);
		if (document_ver != current) {
			throw engine::version_conflict(current);  // early; the shard checks it again in the write's turn
		}
	}

	for (int t = SCHEMA_RETRIES; t >= 0; --t) {
		schema = co_await get_schema(&obj);
		L_INDEX("Prepare {}: {} using schema {}", repr(document_id.to_string()), obj.to_string(), schema->to_string());
		prepared = co_await schema->index(obj, document_id, *this, data, mint_seq(seq));
		if (co_await update_schema()) {
			break;
		}
		if (t == 0) {
			THROW(Error, "Cannot update schema while preparing: Too many retries");
		}
	}

	finish_prepared(prepared, data, document_ver);
	co_return prepared;
}


task::task<std::tuple<std::string, engine::Document, MsgPack>>
DatabaseHandler::prepare(const MsgPack& document_id, engine::rev document_ver, bool stored, const MsgPack& body, const ct_type_t& ct_type)
{
	L_CALL("DatabaseHandler::prepare({}, {}, {}, {}/{})", repr(document_id.to_string()), stored, repr(body.to_string()), ct_type.first, ct_type.second);

	if (!has_db_writable(flags)) {
		THROW(Error, "Database is read-only");
	}

	Data data;
	switch (body.get_type()) {
		case MsgPack::Type::STR:
			if (stored) {
				data.update(ct_type, -1, 0, 0, body.str_view());
			} else {
				auto blob = body.str_view();
				if (blob.size() > NON_STORED_SIZE_LIMIT) {
					THROW(ClientError, "Non-stored object has a size limit of {}", strings::from_bytes(NON_STORED_SIZE_LIMIT));
				}
				data.update(ct_type, blob);
			}
			co_return co_await prepare(document_id, document_ver, MsgPack::MAP(), data);
		case MsgPack::Type::NIL:
		case MsgPack::Type::UNDEFINED:
			data.erase(ct_type);
			co_return co_await prepare(document_id, document_ver, MsgPack::MAP(), data);
		case MsgPack::Type::MAP:
			inject_data(data, body);
			co_return co_await prepare(document_id, document_ver, body, data);
		default:
			THROW(ClientError, "Indexed object must be a JSON, a MsgPack or a blob, is {}", enum_name(body.get_type()));
	}
}


task::task<DocumentInfo>
DatabaseHandler::index(engine::docid did, const MsgPack& document_id, engine::rev document_ver, const MsgPack& obj, Data& data, bool commit, const UploadedBlob* upload)
{
	L_CALL("DatabaseHandler::index({}, {}, {}, <data>, {})", repr(document_id.to_string()), document_ver, repr(obj.to_string()), commit);

	auto prepared = co_await prepare(document_id, document_ver, obj, data);
	auto& term_id = std::get<0>(prepared);
	auto& doc = std::get<1>(prepared);
	auto& data_obj = std::get<2>(prepared);

	engine::WriteResult info;
	bool placed = false;
	if (did) {
		assert(term_id != NEW_NUMERIC_KEY);
		try {
			info = co_await replace_document(did, std::move(doc), commit, true, true, upload);
			placed = true;
		} catch (const engine::Error& error) {
			// Erased or moved since the lookup: placed afresh, not put back where it was found.
			if (error.kind != engine::errc::doc_not_found) { throw; }
		}
	}
	if (!placed) {
		info = co_await replace_document_term(term_id, std::move(doc), commit, true, upload);
	}

	auto it = data_obj.find(ID_FIELD_NAME);
	if (it != data_obj.end() && term_id == NEW_NUMERIC_KEY) {
		data_obj.erase(it);
	}

	co_return std::make_pair(std::move(info), std::move(data_obj));
}


task::task<DocumentInfo>
DatabaseHandler::index(const MsgPack& document_id, engine::rev document_ver, bool stored, const MsgPack& body, bool commit, const ct_type_t& ct_type)
{
	L_CALL("DatabaseHandler::index({}, {}, {}, {}, {}/{})", repr(document_id.to_string()), stored, repr(body.to_string()), commit, ct_type.first, ct_type.second);

	if (!has_db_writable(flags)) {
		THROW(Error, "Database is read-only");
	}

	const auto term_id = has_document_id(document_id) ? co_await get_prefixed_term_id(document_id) : std::string();

	int t = CONFLICT_RETRIES;
	while (true) {
		try {
			Data data;
			engine::docid did = 0;
			if (!term_id.empty()) {
				try {
					did = co_await written_docid_term(term_id);
				} catch (const engine::Error& error) {
					if (!engine::is_missing(error.kind)) { throw; }
				}
			}

			switch (body.get_type()) {
				case MsgPack::Type::STR:
					if (stored) {
						data.update(ct_type, -1, 0, 0, body.str_view());
					} else {
						auto blob = body.str_view();
						if (blob.size() > NON_STORED_SIZE_LIMIT) {
							THROW(ClientError, "Non-stored object has a size limit of {}", strings::from_bytes(NON_STORED_SIZE_LIMIT));
						}
						data.update(ct_type, blob);
					}
					co_return co_await index(did, document_id, document_ver, MsgPack::MAP(), data, commit);
				case MsgPack::Type::NIL:
				case MsgPack::Type::UNDEFINED:
					data.erase(ct_type);
					co_return co_await index(did, document_id, document_ver, MsgPack::MAP(), data, commit);
				case MsgPack::Type::MAP:
					inject_data(data, body);
					co_return co_await index(did, document_id, document_ver, body, data, commit);
				default:
					THROW(ClientError, "Indexed object must be a JSON, a MsgPack or a blob, is {}", enum_name(body.get_type()));
			}
		} catch (const engine::Error& error) {
			if (error.kind != engine::errc::version_conflict || --t == 0 || document_ver != UNKNOWN_REVISION) { throw; }
		}
	}
}


task::task<DatabaseHandler::UploadedBlob>
DatabaseHandler::upload_stored(const MsgPack& document_id, size_t size, BodyChunks& body)
{
	L_CALL("DatabaseHandler::upload_stored({}, {})", repr(document_id.to_string()), size);

	if (!has_db_writable(flags)) {
		THROW(Error, "Database is read-only");
	}
	if (!has_document_id(document_id)) {
		THROW(ClientError, "A blob too big to buffer needs a document id in the URL");
	}
	if (size == 0) {
		THROW(ClientError, "A streamed blob has at least a byte");
	}

	// The blob goes to the group of the shard the document is indexed in, so that shard is known first: the one its
	// id's bucket names.
	const auto term_id = co_await get_prefixed_term_id(document_id);
	const size_t shard_num = id_shard(term_id, endpoints.size());

	lock_shard lk_shard(endpoints[shard_num], flags, turn_token(), bound_);
	co_await lk_shard.pin();
	auto* group = lk_shard->group();
	if (group == nullptr) {
		THROW(Error, "The index has no group to upload a blob to");
	}
	// Through the shard's group (D12): the body streams as chunk entries into a volume of the upload's own, and
	// index_uploaded() proposes the document as its final entry. A failed stream proposed its abort.
	UploadedBlob blob;
	blob.upload = std::make_shared<ChunkedUpload>(co_await next_chunked_id(*group), size);
	blob.size = size;
	blob.shard = shard_num;
	co_await propose_upload(group_proposer(*group, Proposer::pinned, turn_token()), *blob.upload, body);
	co_return blob;
}


task::task<DocumentInfo>
DatabaseHandler::index_uploaded(const MsgPack& document_id, engine::rev document_ver, const ct_type_t& ct_type, const UploadedBlob& blob, bool commit)
{
	L_CALL("DatabaseHandler::index_uploaded({}, {}, {}/{})", repr(document_id.to_string()), document_ver, ct_type.first, ct_type.second);

	if (!has_db_writable(flags)) {
		THROW(Error, "Database is read-only");
	}

	// The document is the upload's final entry; one never proposed (a failure before it) is aborted, so its volume is
	// freed.
	std::exception_ptr failed;
	try {
		co_return co_await index_uploaded_through_group(document_id, document_ver, ct_type, blob, commit);
	} catch (...) {
		failed = std::current_exception();
	}
	if (!blob.upload->finished()) {
		blob.upload->finish();
		try {
			lock_shard lk_shard(endpoints[blob.shard], flags, turn_token(), bound_);
			co_await lk_shard.pin();
			if (auto* group = lk_shard->group()) {
				co_await propose_abort(group_proposer(*group, Proposer::pinned, turn_token()), blob.upload->id());
			}
		} catch (...) {
			L_EXC("Unable to abort an upload whose document was not indexed");
		}
	}
	std::rethrow_exception(failed);
}


task::task<DocumentInfo>
DatabaseHandler::index_uploaded_through_group(const MsgPack& document_id, engine::rev document_ver, const ct_type_t& ct_type, const UploadedBlob& blob, bool commit)
{
	const auto term_id = co_await get_prefixed_term_id(document_id);
	int t = CONFLICT_RETRIES;
	while (true) {
		try {
			Data data;
			engine::docid did = 0;
			try {
				did = co_await written_docid_term(term_id);
			} catch (const engine::Error& error) {
				if (!engine::is_missing(error.kind)) { throw; }
			}
			// A placeholder at volume 0: apply places the record in the upload's volume (ShardApplication).
			data.update(ct_type, 0, 0, blob.size);
			co_return co_await index(did, document_id, document_ver, MsgPack::MAP(), data, commit, &blob);
		} catch (const engine::Error& error) {
			// A conflict at prepare proposed nothing: the upload is still open for the retry.
			if (error.kind != engine::errc::version_conflict || --t == 0 || document_ver != UNKNOWN_REVISION || blob.upload->finished()) { throw; }
		}
	}
}


task::task<DocumentInfo>
DatabaseHandler::patch(const MsgPack& document_id, engine::rev document_ver, bool create, const MsgPack& patches, bool commit)
{
	L_CALL("DatabaseHandler::patch({}, {}, {}, {})", repr(document_id.to_string()), document_ver, repr(patches.to_string()), commit);

	if (!has_db_writable(flags)) {
		THROW(Error, "Database is read-only");
	}

	if (!patches.is_map() && !patches.is_array()) {
		THROW(ClientError, "Patches must be a JSON or MsgPack");
	}

	if (!has_document_id(document_id)) {
		THROW(ClientError, "Document must have an 'id'");
	}

	const auto term_id = co_await get_prefixed_term_id(document_id);

	int t = CONFLICT_RETRIES;
	while (true) {
		try {
			Data data;
			engine::docid did = 0;
			try {
				auto current_document = co_await get_document_term(term_id);
				did = current_document.get_docid();
				data = Data(co_await current_document.get_data(), co_await current_document.get_value(DB_SLOT_VERSION));
			} catch (const engine::Error& error) {
				if (!engine::is_missing(error.kind)) { throw; }
				if (document_ver != UNKNOWN_REVISION && document_ver != 0) {
					throw engine::version_conflict(0);  // the version is checked before the document is missing
				}
				if (!create) {
					throw;
				}
			}
			auto obj = data.get_obj();
			obj.erase(VERSION_FIELD_NAME);  // discard any saved version

			apply_patch(patches, obj);
			auto it = obj.find(ID_FIELD_NAME);
			if (it != obj.end() && it + 1 != obj.end()) {
				auto id_field = it.value();
				obj.erase(it);
				obj[ID_FIELD_NAME] = std::move(id_field);
			}
			inject_data(data, obj);
			co_return co_await index(did, document_id, document_ver, obj, data, commit);
		} catch (const engine::Error& error) {
			if (error.kind != engine::errc::version_conflict || --t == 0 || document_ver != UNKNOWN_REVISION) { throw; }
		}
	}
}


task::task<DocumentInfo>
DatabaseHandler::update(const MsgPack& document_id, engine::rev document_ver, bool stored, bool create, const MsgPack& body, bool commit, const ct_type_t& ct_type)
{
	L_CALL("DatabaseHandler::update({}, {}, {}, <body:{}>, {}, {}/{})", repr(document_id.to_string()), document_ver, stored, enum_name(body.get_type()), commit, ct_type.first, ct_type.second);

	if (!has_db_writable(flags)) {
		THROW(Error, "Database is read-only");
	}

	if (!has_document_id(document_id)) {
		THROW(ClientError, "Document must have an 'id'");
	}

	const auto term_id = co_await get_prefixed_term_id(document_id);

	int t = CONFLICT_RETRIES;
	while (true) {
		try {
			Data data;
			engine::docid did = 0;
			try {
				auto current_document = co_await get_document_term(term_id);
				did = current_document.get_docid();
				data = Data(co_await current_document.get_data(), co_await current_document.get_value(DB_SLOT_VERSION));
			} catch (const engine::Error& error) {
				if (!engine::is_missing(error.kind)) { throw; }
				if (document_ver != UNKNOWN_REVISION && document_ver != 0) {
					throw engine::version_conflict(0);  // the version is checked before the document is missing
				}
				if (!create) {
					throw;
				}
			}
			auto obj = data.get_obj();
			obj.erase(VERSION_FIELD_NAME);  // discard any saved version

			switch (body.get_type()) {
				case MsgPack::Type::STR:
					if (stored) {
						data.update(ct_type, -1, 0, 0, body.str_view());
					} else {
						auto blob = body.str_view();
						if (blob.size() > NON_STORED_SIZE_LIMIT) {
							THROW(ClientError, "Non-stored object has a size limit of {}", strings::from_bytes(NON_STORED_SIZE_LIMIT));
						}
						data.update(ct_type, blob);
					}
					co_return co_await index(did, document_id, document_ver, obj, data, commit);
				case MsgPack::Type::NIL:
				case MsgPack::Type::UNDEFINED:
					data.erase(ct_type);
					co_return co_await index(did, document_id, document_ver, obj, data, commit);
				case MsgPack::Type::MAP:
					if (stored) {
						THROW(ClientError, "Objects of this type cannot be put in storage");
					}
					if (obj.empty()) {
						inject_data(data, body);
						co_return co_await index(did, document_id, document_ver, body, data, commit);
					} else {
						obj.update(body);
						auto it = obj.find(ID_FIELD_NAME);
						if (it != obj.end() && it + 1 != obj.end()) {
							auto id_field = it.value();
							obj.erase(it);
							obj[ID_FIELD_NAME] = std::move(id_field);
						}
						inject_data(data, obj);
						co_return co_await index(did, document_id, document_ver, obj, data, commit);
					}
				default:
					THROW(ClientError, "Indexed object must be a JSON, a MsgPack or a blob, is {}", enum_name(body.get_type()));
			}

			co_return co_await index(did, document_id, document_ver, obj, data, commit);
		} catch (const engine::Error& error) {
			if (error.kind != engine::errc::version_conflict || --t == 0 || document_ver != UNKNOWN_REVISION) { throw; }
		}
	}
}


task::task<void>
DatabaseHandler::update_schema(const MsgPack& obj)
{
	L_CALL("DatabaseHandler::update_schema({}, {})", repr(obj.to_string()));

	bool was_foreign_obj;
	for (int t = SCHEMA_RETRIES; t >= 0; --t) {
		schema = co_await get_schema();
		was_foreign_obj = schema->update(obj);
		L_INDEX("Schema to update: {} {}", repr(schema->to_string()), was_foreign_obj ? "(foreign)" : "(local)");
		if (co_await update_schema()) {
			break;
		}
		if (t == 0) {
			THROW(Error, "Cannot update schema: Too many retries");
		}
	}

	if (was_foreign_obj) {
		MsgPack o = obj;
		o[RESERVED_TYPE] = "object";
		o.erase(RESERVED_FOREIGN);
		for (int t = SCHEMA_RETRIES; t >= 0; --t) {
			schema = co_await get_schema();
			was_foreign_obj = schema->update(o);
			L_INDEX("Schema to update: {} (local)", repr(schema->to_string()));
			if (co_await update_schema()) {
				break;
			}
			if (t == 0) {
				THROW(Error, "Cannot update foreign schema: Too many retries");
			}
		}
	}
}


task::task<void>
DatabaseHandler::write_schema(const MsgPack& obj)
{
	L_CALL("DatabaseHandler::write_schema({}, {})", repr(obj.to_string()));

	bool was_foreign_obj;
	for (int t = SCHEMA_RETRIES; t >= 0; --t) {
		schema = co_await get_schema();
		was_foreign_obj = schema->write(obj);
		L_INDEX("Schema to write: {} {}", repr(schema->to_string()), was_foreign_obj ? "(foreign)" : "(local)");
		if (co_await update_schema()) {
			break;
		}
		if (t == 0) {
			THROW(Error, "Cannot write schema: Too many retries");
		}
	}

	if (was_foreign_obj) {
		MsgPack o = obj;
		o[RESERVED_TYPE] = "object";
		o.erase(RESERVED_FOREIGN);
		for (int t = SCHEMA_RETRIES; t >= 0; --t) {
			schema = co_await get_schema();
			was_foreign_obj = schema->write(o);
			L_INDEX("Schema to write: {} (local)", repr(schema->to_string()));
			if (co_await update_schema()) {
				break;
			}
			if (t == 0) {
				THROW(Error, "Cannot write foreign schema: Too many retries");
			}
		}
	}
}


task::task<MsgPack>
DatabaseHandler::_dump_document(engine::docid did, const Data& data) {
	auto main_locator = data.get("");
	auto obj = main_locator != nullptr ? MsgPack::unserialize(main_locator->data()) : MsgPack::MAP();
	for (auto& locator : data) {
		switch (locator.type) {
			case Locator::Type::inplace:
			case Locator::Type::lz4_compressed_inplace:
			case Locator::Type::zstd_compressed_inplace: {
				if (!locator.ct_type.empty()) {
					obj[RESERVED_DATA].push_back(MsgPack({
						{ "_content_type", locator.ct_type.to_string() },
						{ "_type", "inplace" },
						{ "_blob", locator.data() },
					}));
				}
				break;
			}
			case Locator::Type::stored:
			case Locator::Type::lz4_compressed_stored:
			case Locator::Type::zstd_compressed_stored: {
				auto stored = co_await storage_get_stored(locator, did);
				obj[RESERVED_DATA].push_back(MsgPack({
					{ "_content_type", unserialize_string_at(STORED_CONTENT_TYPE, stored) },
					{ "_type", "stored" },
					{ "_blob", unserialize_string_at(STORED_BLOB, stored) },
				}));
				break;
			}
		}
	}
	co_return obj;
}


task::task<MsgPack>
DatabaseHandler::dump_document(engine::docid did)
{
	L_CALL("DatabaseHandler::dump_document()");

	auto document = get_document(did);
	co_return co_await _dump_document(did, Data(co_await document.get_data()));
}


task::task<MsgPack>
DatabaseHandler::dump_document(std::string_view document_id)
{
	L_CALL("DatabaseHandler::dump_document()");

	auto did = co_await get_docid(document_id);
	if (did == 0) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}
	co_return co_await dump_document(did);
}


namespace {

// How many documents a dump reads from a shard before it writes them out.
constexpr size_t DUMP_PAGE = 256;

// The sink of a dump's page throws it to end the scan at the page's size.
struct PageFull { };

// One page of a shard's documents, from `initial`: the shard's docid and data of each. `more` says the shard has
// documents beyond the page. A failure is retried the way a read is, from the page's start.
task::task<std::vector<std::pair<engine::docid, std::string>>>
dump_page(lock_shard& lk_shard, engine::docid initial, bool& more)
{
	std::vector<std::pair<engine::docid, std::string>> page;
	for (int t = DB_RETRIES; t >= 0; --t) {
		page.clear();
		more = false;
		try {
			auto* eng = co_await lk_shard->engine_for_read();
			co_await eng->scan(initial, [&](const engine::DocView& doc) {
				if (page.size() == DUMP_PAGE) {
					more = true;
					throw PageFull{};
				}
				page.emplace_back(doc.did(), doc.data());
			});
			break;
		} catch (const PageFull&) {
			break;
		} catch (const engine::Error& error) {
			lk_shard->retry_read(error, t);
		}
		co_await lk_shard->reopen();
	}
	co_return page;
}

}  // namespace


task::task<MsgPack>
DatabaseHandler::dump_documents()
{
	L_CALL("DatabaseHandler::dump_documents()");

	L_DATABASE_WRAP_BEGIN("DatabaseHandler::dump_documents:BEGIN {{endpoint:{}, flags:({})}}", repr(to_string()), readable_flags(flags));
	L_DATABASE_WRAP_END("DatabaseHandler::dump_documents:END {{endpoint:{}, flags:({})}}", repr(to_string()), readable_flags(flags));

	auto docs = MsgPack::ARRAY();

	size_t n_shards = endpoints.size();

	for (size_t shard_num = 0; shard_num < n_shards; ++shard_num) {
		if (routed_shard && shard_num != *routed_shard) {
			continue;   // a routed part dumps its shard: the others may be placed on other nodes
		}
		lock_shard lk_shard(endpoints[shard_num], flags, turn_token(), bound_);
		co_await lk_shard.pin();

		engine::docid initial = 1;
		bool more = true;
		while (more) {
			auto page = co_await dump_page(lk_shard, initial, more);
			for (auto& [shard_did, data] : page) {
				engine::docid did = (shard_did - 1) * n_shards + shard_num + 1;  // unshard number and shard docid to docid in multi-db
				docs.push_back(co_await _dump_document(did, Data(std::move(data))));
			}
			if (!page.empty()) {
				initial = page.back().first + 1;
			}
		}
	}

	co_return docs;
}


task::task<std::string>
DatabaseHandler::dump_documents(int fd)
{
	L_CALL("DatabaseHandler::dump_documents(<fd>)");

	L_DATABASE_WRAP_BEGIN("DatabaseHandler::dump_documents:BEGIN {{endpoint:{}, flags:({})}}", repr(to_string()), readable_flags(flags));
	L_DATABASE_WRAP_END("DatabaseHandler::dump_documents:END {{endpoint:{}, flags:({})}}", repr(to_string()), readable_flags(flags));

	SHA256 sha256;

	size_t n_shards = endpoints.size();

	size_t shard_num = 0;
	for (auto& endpoint : endpoints) {
		lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
		co_await lk_shard.pin();

		engine::docid initial = 1;
		bool more = true;
		while (more) {
			auto page = co_await dump_page(lk_shard, initial, more);
			for (auto& [shard_did, data] : page) {
				engine::docid did = (shard_did - 1) * n_shards + shard_num + 1;  // unshard number and shard docid to docid in multi-db
				auto obj = co_await _dump_document(did, Data(std::move(data)));
				std::string obj_ser = obj.serialize();
				ssize_t w = io::write(fd, obj_ser.data(), obj_ser.size());
				if (w < 0) THROW(Error, "Cannot write to file [{}]", fd);
				sha256.add(obj_ser.data(), obj_ser.size());
			}
			if (!page.empty()) {
				initial = page.back().first + 1;
			}
		}

		++shard_num;
	}

	co_return sha256.getHash();
}


task::task<std::string>
DatabaseHandler::restore_documents(const Endpoint& endpoint, int fd)
{
	L_CALL("DatabaseHandler::restore_documents({}, <fd>)", repr(endpoint.to_string()));

	SHA256 sha256;
	msgpack::unpacker unpacker = make_msgpack_unpacker();   // refuses a body nested deeper than MAX_JSON_DEPTH
	query_field_t query_field;
	query_field.commit = true;
	std::optional<DocIndexer> indexer;
	std::exception_ptr error;
	try {
		while (true) {
			auto manager = XapiandManager::manager();
			if (!manager || manager->is_detaching()) {
				break;
			}
			manager.reset();

			unpacker.reserve_buffer(1024);
			auto bytes = io::read(fd, unpacker.buffer(), unpacker.buffer_capacity());
			if (bytes < 0) THROW(Error, "Cannot read from file [{}]", fd);
			sha256.add(unpacker.buffer(), bytes);
			unpacker.buffer_consumed(bytes);

			std::vector<MsgPack> batch;
			msgpack::object_handle result;
			while (unpacker.next(result)) {
				batch.emplace_back(result.get());
			}
			for (auto& obj : batch) {   // a dump holds maps (or arrays of them): anything else is not a dump
				if (obj.is_array()) {
					for (auto& o : obj) {
						if (!o.is_map()) THROW(ClientError, "Restore object has an unsupported type: {} (the file is not a dump)", enum_name(o.get_type()));
					}
				} else if (!obj.is_map()) {
					THROW(ClientError, "Restore object has an unsupported type: {} (the file is not a dump)", enum_name(obj.get_type()));
				}
			}
			if (!indexer && !batch.empty()) {
				// Resolved as RESTORE resolves it: writable, the first object as its settings, which saves the
				// index's settings and shard records in .xapiand/indexes before its documents are written.
				auto endpoints = co_await XapiandManager::resolve_index_endpoints(endpoint, cluster::unrequested, true, &batch.front(), true);   // the command line's restore
				if (endpoints.empty()) {
					throw engine::Error(engine::errc::network, "Endpoint node not available");
				}
				L_INFO("Restoring into: {}", repr(endpoints.to_string()));
				// The command line's restore has no reactor to free: its prepares run where they are awaited.
				indexer.emplace(endpoints, cluster::unrequested, DB_CREATE_OR_OPEN | DB_WRITABLE | DB_RESTORE | DB_DISABLE_AUTOCOMMIT, false, false, query_field, engine::inline_chores());
			}
			if (indexer) {
				co_await indexer->index(batch);
			}

			if (!bytes) {
				break;
			}
		}
	} catch (...) {
		error = std::current_exception();
	}
	if (indexer) {
		co_await indexer->commit();   // what was indexed stays, whatever ended the stream
	}
	if (error) {
		std::rethrow_exception(error);
	}
	co_return sha256.getHash();
}


task::task<std::tuple<std::string, engine::Document, MsgPack>>
DatabaseHandler::prepare_document(MsgPack& body, size_t seq)
{
	L_CALL("DatabaseHandler::prepare_document(<body>, <seq>)");

	if (!has_db_writable(flags)) {
		THROW(Error, "Database is read-only");
	}

	if (!body.is_map()) {
		THROW(ClientError, "Object must be a JSON or MsgPack");
	}

	const auto document_id = document_id_of(body);
	const auto op_type = take_op_type(body);

	// A line's `_op_type` is the method its script sees ("PATCH"); an `index` line keeps the handler's.
	struct LineMethod {
		std::string& slot;
		std::string saved;
		~LineMethod() { slot = std::move(saved); }
	} line_method{method, method};
	if (op_type != "index") {
		method = op_type;
		std::transform(method.begin(), method.end(), method.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
	}

	if (op_type == "index") {
		Data data;
		inject_data(data, body);

		co_return co_await prepare(document_id, UNKNOWN_REVISION, body, data, seq);
	}

	if (op_type == "patch") {
		if (!has_document_id(document_id)) {
			THROW(ClientError, "Document must have an 'id'");
		}

		const auto term_id = co_await get_prefixed_term_id(document_id);

		Data data;
		try {
			auto current_document = co_await get_document_term(term_id);
			data = Data(co_await current_document.get_data(), co_await current_document.get_value(DB_SLOT_VERSION));
		} catch (const engine::Error& error) {
			if (!engine::is_missing(error.kind)) { throw; }
		}
		auto obj = data.get_obj();
		apply_patch(body, obj);

		co_return co_await prepare(document_id, UNKNOWN_REVISION, body, data, seq);
	}

	if (op_type == "update" || op_type == "merge") {
		if (!has_document_id(document_id)) {
			THROW(ClientError, "Document must have an 'id'");
		}

		const auto term_id = co_await get_prefixed_term_id(document_id);

		Data data;
		try {
			auto current_document = co_await get_document_term(term_id);
			data = Data(co_await current_document.get_data(), co_await current_document.get_value(DB_SLOT_VERSION));
		} catch (const engine::Error& error) {
			if (!engine::is_missing(error.kind)) { throw; }
		}
		auto obj = data.get_obj();

		if (obj.empty()) {
			inject_data(data, body);
			co_return co_await prepare(document_id, UNKNOWN_REVISION, body, data, seq);
		} else {
			obj.update(body);
			inject_data(data, obj);
			co_return co_await prepare(document_id, UNKNOWN_REVISION, obj, data, seq);
		}
	}

	THROW(ClientError, "Invalid operation type: {}", repr(op_type));
}


namespace {

// The indexes found to agree with the stop words lists, by path. The lists are fixed for the process and a schema
// written here records the current ones, so the verdict stands: a wide search over a small schema pool loads each
// schema once, not once per search. Bounded by the working set of a wide search; a full set starts over.
class AgreeingIndexes {
	std::mutex mtx;
	std::size_t limit = 65536;
	std::unordered_set<std::string> paths;

public:
	bool has(const std::string& path) {
		std::lock_guard<std::mutex> lk(mtx);
		return paths.contains(path);
	}

	std::size_t size() {
		std::lock_guard<std::mutex> lk(mtx);
		return paths.size();
	}

	void reset(std::size_t new_limit) {
		std::lock_guard<std::mutex> lk(mtx);
		limit = new_limit;
		paths.clear();
	}

	void add(const std::string& path) {
		std::lock_guard<std::mutex> lk(mtx);
		if (paths.size() >= limit) {
			paths.clear();
		}
		paths.insert(path);
	}
};

AgreeingIndexes agreeing_indexes;

// Checks the schema the cache holds for `handler`'s index against the stop words lists it recorded.
task::task<void>
check_stop_words_of(DatabaseHandler& handler, std::string_view index)
{
	auto manager = XapiandManager::manager();
	if (!manager) {
		co_return;
	}
	const std::string path(index);
	if (agreeing_indexes.has(path)) {
		co_return;
	}
	auto schema = co_await manager->schemas->get(&handler, nullptr);
	Schema::check_cached_stop_words(index, std::get<0>(schema));
	agreeing_indexes.add(path);
}

}  // namespace


size_t
agreeing_indexes_size()
{
	return agreeing_indexes.size();
}


void
reset_agreeing_indexes(size_t limit)
{
	agreeing_indexes.reset(limit);
}


task::task<std::tuple<engine::SearchResult, MsgPack, engine::Query>>
DatabaseHandler::get_mset(const query_field_t& query_field, const MsgPack* qdsl, engine::MatchSpy* aggs, const mlt::Similar* similar)
{
	L_CALL("DatabaseHandler::get_mset({}, {})", repr(strings::join(query_field.query, " & ")), qdsl ? repr(qdsl->to_string()) : "null");

	schema = co_await get_schema();

	// get_schema checked the first index; each other index the search covers answers to its own record.
	for (size_t i = 1, n = endpoints.size(); i < n; ++i) {
		const auto index = unsharded_path(endpoints[i].path).first;
		if (index == unsharded_path(endpoints[i - 1].path).first) {
			continue;
		}
		try {
			DatabaseHandler other(Endpoints(endpoints[i]), bound_, flags, context);
			other.budget = budget;
			co_await check_stop_words_of(other, index);
		} catch (const StopWordsMismatchError&) {
			throw;
		} catch (...) {
			// An index that does not load (a pattern may name one that is gone) is the search's to report.
		}
	}

	engine::doccount first = query_field.offset;
	engine::doccount maxitems = query_field.limit;
	engine::doccount check_at_least = query_field.check_at_least;

	QueryDSL query_object(schema);

	engine::Query query;
	std::unique_ptr<Multi_MultiValueKeyMaker> sorter;

	if (qdsl && qdsl->find(RESERVED_QUERYDSL_SORT) != qdsl->end()) {
		auto value = qdsl->at(RESERVED_QUERYDSL_SORT);
		sorter = query_object.get_sorter(value);
	}

	auto qdsl_query = (qdsl && qdsl->find(RESERVED_QUERYDSL_QUERY) != qdsl->end())
		? qdsl->at(RESERVED_QUERYDSL_QUERY)
		: query_object.make_dsl_query(query_field);
	L_DEBUG("qdsl: {}", qdsl_query.to_string());

	mlt::Resolved resolved;
	co_await mlt::resolve(*this, qdsl_query, resolved);
	{
		const mlt::Resolved::Scope scope(resolved);
		query = query_object.get_query(qdsl_query);
	}
	if (similar != nullptr) {
		query = co_await mlt::similar_query(*this, std::move(query), *similar);
	}
	L_DEBUG("query: {}", query.description());

	if (qdsl && qdsl->find(RESERVED_QUERYDSL_OFFSET) != qdsl->end()) {
		auto value = qdsl->at(RESERVED_QUERYDSL_OFFSET);
		if (value.is_integer()) {
			first = value.as_u64();
		} else {
			THROW(ClientError, "The {} must be a unsigned int", RESERVED_QUERYDSL_OFFSET);
		}
	}

	if (qdsl && qdsl->find(RESERVED_QUERYDSL_LIMIT) != qdsl->end()) {
		auto value = qdsl->at(RESERVED_QUERYDSL_LIMIT);
		if (value.is_integer()) {
			maxitems = value.as_u64();
		} else {
			THROW(ClientError, "The {} must be a unsigned int", RESERVED_QUERYDSL_LIMIT);
		}
	}

	if (qdsl && qdsl->find(RESERVED_QUERYDSL_CHECK_AT_LEAST) != qdsl->end()) {
		auto value = qdsl->at(RESERVED_QUERYDSL_CHECK_AT_LEAST);
		if (value.is_integer()) {
			check_at_least = value.as_u64();
		} else {
			THROW(ClientError, "The {} must be a unsigned int", RESERVED_QUERYDSL_CHECK_AT_LEAST);
		}
	}

	if (query_field.count) {
		// A count returns only the total, so the search ranks and scores no hit; its sorter is built (and checked) but not used.
		first = 0;
		maxitems = 0;
	}

	// Configure sorter.
	if (!query_field.sort.empty()) {
		if (!sorter) {
			sorter = std::make_unique<Multi_MultiValueKeyMaker>();
		}
		for (std::string_view sort : query_field.sort) {
			size_t pos = sort.find(':');
			if (pos != std::string_view::npos) {
				auto field = sort.substr(0, pos);
				auto value = sort.substr(pos + 1);
				// A leading '-' sorts descending; the metric and icase parameters tune a string field's similarity.
				const bool descending = field[0] == '-';
				if (descending) {
					field = field.substr(1, field.size());
				}
				MsgPack properties({{ RESERVED_VALUE, value }});
				if (!query_field.metric.empty()) {
					properties[RESERVED_QUERYDSL_METRIC] = query_field.metric;
				}
				if (descending) {
					properties[RESERVED_QUERYDSL_ORDER] = QUERYDSL_DESC;
				}
				if (query_field.icase) {
					properties[RESERVED_QUERYDSL_ICASE] = true;
				}
				const MsgPack sort_obj({{ field, std::move(properties) }});

				query_object.get_sorter(sorter, sort_obj);
			} else {
				query_object.get_sorter(sorter, sort);
			}
		}
	}

	// Get the collapse key to use for queries.
	engine::valueno collapse_key = engine::BAD_VALUENO;
	engine::doccount collapse_max = 0;
	if (!query_field.collapse.empty()) {
		const auto field_spc = schema->get_slot_field(query_field.collapse);
		collapse_key = field_spc.slot;
		collapse_max = query_field.collapse_max;
	}

	engine::DocidOrder order = engine::DocidOrder::ascending;

	if (aggs) {
		// Aggregations see only the documents the engine checks: every match on every shard,
		// whatever `check_at_least` asks (no value is larger), so they are never a sample.
		check_at_least = engine::CHECK_ALL;
	}

	auto mset = co_await get_mset(
		query,
		first,
		maxitems,
		check_at_least,
		query_field.count ? nullptr : sorter.get(),
		collapse_key,
		collapse_max,
		order,
		aggs);
	co_return std::make_tuple(std::move(mset), std::move(qdsl_query), std::move(query));
}




task::task<engine::SearchResult>
DatabaseHandler::get_mset(
	const engine::Query& query,
	engine::doccount first,
	engine::doccount maxitems,
	engine::doccount check_at_least,
	const engine::KeyMaker* sorter,
	engine::valueno collapse_key,
	engine::doccount collapse_max,
	engine::DocidOrder order,
	engine::MatchSpy* aggs
	)
{
	L_CALL("DatabaseHandler::get_mset({}, {}, {}, {})", query.description(), first, maxitems, check_at_least);

	// The engine reads the text of the query here, once, before any database is checked out.
	auto prepared = engine::prepare(query);
	co_return co_await match(*prepared, first, maxitems, check_at_least, sorter, collapse_key, collapse_max, order, aggs);
}


SplitHitId
split_hit_id(engine::hitid did, size_t shards)
{
	if (did == 0u || shards == 0u) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}
	const auto shard_did = (did - 1) / shards + 1;
	if (shard_did > std::numeric_limits<engine::docid>::max()) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}
	return {static_cast<size_t>((did - 1) % shards), static_cast<engine::docid>(shard_did)};
}


void
check_search_fanout(size_t shards, size_t max_search_indexes)
{
	if (shards > max_search_indexes) {
		throw engine::Error(engine::errc::invalid, strings::format("A search can read at most {} indexes (--max-search-indexes) and this one names {}; narrow the index pattern", max_search_indexes, shards));
	}
}


size_t
search_batch_indexes()
{
	// What the pool keeps open (soft_open): a batch never holds more (CT-R39).
	auto manager = XapiandManager::manager();
	const auto open = manager && manager->database_pool ? std::max<size_t>(1, manager->database_pool->soft_open())
		: static_cast<size_t>(std::max<ssize_t>(1, opts.database_pool_size));
	if (opts.concurrent_search_indexes > 0) {
		return std::min(static_cast<size_t>(opts.concurrent_search_indexes), open);
	}
	// A reactor's share of the open indexes the pool holds.
	const auto reactors = static_cast<size_t>(std::max<ssize_t>(1, opts.num_http_servers));
	return std::max<size_t>(1, open / reactors);
}


namespace {

// The indexes searches hold open right now, and the most there have been at once.
std::atomic<size_t> pinned_now{0};
std::atomic<size_t> pinned_most{0};

// Counts a batch's indexes while the batch holds them.
class PinCount {
	size_t n;

public:
	explicit PinCount(size_t n) : n(n) {
		const auto now = pinned_now.fetch_add(n, std::memory_order_relaxed) + n;
		auto most = pinned_most.load(std::memory_order_relaxed);
		while (most < now && !pinned_most.compare_exchange_weak(most, now, std::memory_order_relaxed)) { }
	}
	~PinCount() { pinned_now.fetch_sub(n, std::memory_order_relaxed); }
	PinCount(const PinCount&) = delete;
	PinCount& operator=(const PinCount&) = delete;
};

}  // namespace


size_t
search_pinned_indexes(bool most)
{
	return (most ? pinned_most : pinned_now).load(std::memory_order_relaxed);
}


// Pins the indexes [begin, end) of the search and searches them, reopening them on a stale read. This is
// the one place that decides how a batch's indexes are held (a use of each registry entry, each engine
// refreshed once), so the search reads what was applied before it. A path named twice is pinned once and searched at
// both positions: a second pin of a key would wait for itself while its index is replaced.
task::task<engine::BatchResult>
DatabaseHandler::search_batch(size_t begin, size_t end, const engine::SearchRequest& request)
{
	std::vector<size_t> first;      // the first position of each shard
	std::vector<size_t> shard_of;   // the shard of each position
	shard_of.reserve(end - begin);
	for (auto i = begin; i < end; ++i) {
		const auto it = std::find_if(first.begin(), first.end(), [&](size_t f) { return endpoints[f].path == endpoints[i].path; });
		shard_of.push_back(static_cast<size_t>(it - first.begin()));
		if (it == first.end()) {
			first.push_back(i);
		}
	}
	// A wide search's batch takes its place under the node's bound on pinned indexes before it pins them, waiting
	// until the request's deadline at most (A8 W3).
	wide_search::Pins::Hold hold;
	if (endpoints.size() > search_batch_indexes()) {
		auto token = turn_token();
		std::optional<task::deadline<engine::Host>> expiry;
		if (auto* host = engine::Host::current(); host != nullptr && bound_.requested()) {
			expiry.emplace(*host, bound_.deadline(), token);
			token = expiry->token();
		}
		try {
			hold = co_await wide_search::pins().take(first.size(), std::move(token));
		} catch (const task::cancelled&) {
			if (expiry && expiry->expired()) {
				throw engine::Error(engine::errc::not_available, "The search's indexes were not free to pin by the request's deadline");
			}
			throw;
		}
	}
	std::vector<lock_shard> shards;
	shards.reserve(first.size());
	for (const auto i : first) {
		if (budget != nullptr) {
			co_await budget->checkpoint();
		}
		shards.emplace_back(endpoints[i], flags, turn_token(), bound_);
	}
	{
		// The batch's pins run together, so its reopens fill the pool's lanes (cheap-reopen D3).
		std::vector<task::task<void>> pins;
		pins.reserve(shards.size());
		for (auto& shard : shards) {
			pins.push_back(shard.pin());
		}
		co_await task::when_all(std::move(pins));
	}
	PinCount pinned(shards.size());
	engine::BatchResult batch;
	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			// A shard whose index doesn't exist is skipped (multi-index search over a missing one).
			std::vector<engine::Shard*> found(shards.size(), nullptr);   // each shard's engine; null when missing
			for (size_t s = 0; s < shards.size(); ++s) {
				if (budget != nullptr) {
					co_await budget->checkpoint();
				}
				try {
					found[s] = co_await shards[s]->engine_for_read();
				} catch (const engine::Error& error) {
					if (error.kind != engine::errc::not_found) { throw; }
				}
			}
			std::vector<engine::Shard*> engines;
			engines.reserve(shard_of.size());
			std::vector<std::uint32_t> indexes;   // the index of each shard found
			batch.positions.clear();
			for (size_t i = 0; i < shard_of.size(); ++i) {
				if (found[shard_of[i]] == nullptr) {
					continue;
				}
				engines.push_back(found[shard_of[i]]);
				batch.positions.push_back(begin + i);
				if (!request.index_of.empty()) {
					indexes.push_back(request.index_of[i]);
				}
			}
			if (engines.empty()) {
				break;  // nothing to search -> empty result
			}

			auto searched = request;
			searched.index_of = indexes;
			batch.result = co_await engine::search(engines, searched);
			break;
		} catch (const QueryParserError& exc) {
			THROW(ClientError, exc.what());
		} catch (const SerializationError& exc) {
			THROW(ClientError, exc.what());
		} catch (const QueryDslError& exc) {
			THROW(ClientError, exc.what());
		} catch (const engine::Error& error) {
			switch (error.kind) {
				case engine::errc::reopen:
				case engine::errc::opening:
				case engine::errc::not_found:
				case engine::errc::not_available:
				case engine::errc::timeout:
				case engine::errc::network:
				case engine::errc::closed:
					if (t == 0) { throw; }
					break;
				case engine::errc::syntax:
					THROW(ClientError, error.description());
				default:
					throw;
			}
		}
		for (auto& shard : shards) {
			co_await shard->reopen();
		}
	}
	co_return batch;
}


// The cluster a search fans out through (cluster-release D10): an open cluster's, for indexes the root records; null
// for a closed cluster of one (its indexes have no record) and for the node's own indexes.
static cluster::Server*
fan_out_server(const Endpoints& endpoints)
{
	auto manager = XapiandManager::manager();
	auto* server = manager ? manager->cluster_server.get() : nullptr;
	if (server == nullptr || !cluster::open(*server) || endpoints.empty() || node_local(unsharded_path(endpoints[0].path).first)) {
		return nullptr;
	}
	return server;
}




// The indexes of `endpoints`, each once, in their order: what the fan-out numbers.
static std::vector<std::string>
fanned_indexes(const Endpoints& endpoints)
{
	std::vector<std::string> indexes;
	for (const auto& endpoint : endpoints) {
		auto index = std::string(unsharded_path(endpoint.path).first);
		if (indexes.empty() || indexes.back() != index) {
			indexes.push_back(std::move(index));
		}
	}
	return indexes;
}


task::task<engine::SearchResult>
DatabaseHandler::match(
	const engine::PreparedQuery& query,
	engine::doccount first,
	engine::doccount maxitems,
	engine::doccount check_at_least,
	const engine::KeyMaker* sorter,
	engine::valueno collapse_key,
	engine::doccount collapse_max,
	engine::DocidOrder order,
	engine::MatchSpy* aggs
	)
{
	L_CALL("DatabaseHandler::match({}, {}, {}, {})", query.description(), first, maxitems, check_at_least);

	if (query.empty()) {
		co_return engine::SearchResult{};
	}

	engine::SearchRequest request;
	request.query = &query;
	request.first = first;
	request.maxitems = maxitems;
	request.check_at_least = check_at_least;
	request.sorter = sorter;
	request.collapse_key = collapse_key;
	request.collapse_max = collapse_max;
	request.order = order;
	request.spy = aggs;
	request.budget = budget;

	// Only a runaway search is refused; a wide one is walked in batches, which hold at most
	// `search_batch_indexes()` indexes open at once.
	check_search_fanout(endpoints.size(), static_cast<size_t>(opts.max_search_indexes));

	// The engine feeds each batch into one search; the batches' results merge into the top of the whole.
	const engine::BatchRunner run = [this](size_t begin, size_t end, const engine::SearchRequest& batch_request) {
		return search_batch(begin, end, batch_request);
	};
	// The shards of one index weigh against that index's statistics together, and no other's.
	std::vector<std::uint32_t> index_of;
	index_of.reserve(endpoints.size());
	std::string_view last;
	for (const auto& endpoint : endpoints) {
		const auto index = unsharded_path(endpoint.path).first;
		if (index_of.empty() || index != last) {
			index_of.push_back(index_of.empty() ? 0 : index_of.back() + 1);
			last = index;
		} else {
			index_of.push_back(index_of.back());
		}
	}
	fanned.reset();
	if (auto* server = fan_out_server(endpoints)) {
		auto indexes = fanned_indexes(endpoints);
		std::vector<engine::valueno> slots;
		if (hit_documents) {
			slots = {(co_await get_schema())->get_slot_field(ID_FIELD_NAME).slot, DB_SLOT_VERSION};
		}
		try {
			auto out = co_await cluster::fan_out(*server, std::move(indexes), request, flags, std::move(slots), bound_);
			auto result = std::move(out.result);
			fanned = std::move(out);
			co_return result;
		} catch (const engine::Error& error) {
			if (error.kind == engine::errc::syntax) {
				THROW(ClientError, error.description());
			}
			throw;
		}
	}
	co_return co_await engine::search_batched(endpoints.size(), search_batch_indexes(), index_of, run, request);
}


task::task<bool>
DatabaseHandler::update_schema()
{
	L_CALL("DatabaseHandler::update_schema()");

	auto mod_schema = schema->get_modified_schema();
	co_return co_await offer_schema(this, schema->get_const_schema(), std::move(mod_schema));
}


task::task<std::string>
DatabaseHandler::get_prefixed_term_id(const MsgPack& document_id)
{
	L_CALL("DatabaseHandler::get_prefixed_term_id({})", repr(document_id.to_string()));

	assert(has_document_id(document_id));

	schema = co_await get_schema();

	std::string unprefixed_term_id;
	auto spc_id = schema->get_data_id();
	auto id_type = spc_id.get_type();
	if (id_type == FieldType::empty) {
		// Search like namespace.
		const auto type_ser = Serialize::guess_id(document_id);
		id_type = type_ser.first;
		if (id_type == FieldType::text) {
			id_type = FieldType::keyword;
		}
		spc_id.set_type(id_type);
		spc_id.flags.bool_term = true;
		unprefixed_term_id = type_ser.second;
	} else {
		unprefixed_term_id = Serialize::id(spc_id, Cast::cast(id_type, document_id));
	}
	co_return document_key(unprefixed_term_id, spc_id.get_ctype());
}


task::task<std::vector<std::string>>
DatabaseHandler::get_metadata_keys()
{
	L_CALL("DatabaseHandler::get_metadata_keys()");

	assert(!endpoints.empty());
	std::vector<std::string> keys;
	const auto targets = metadata_endpoints();
	auto valid = targets.size();
	std::exception_ptr eptr;
	for (auto& endpoint : targets) {
		lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
		co_await lk_shard.pin();
		try {
			keys = co_await lk_shard->get_metadata_keys();
			if (!keys.empty()) {
				break;
			}
		} catch (const engine::Error& error) {
			lk_shard->collect_failure(error, eptr, valid, false);
		}
	}
	if (eptr && !valid) {
		std::rethrow_exception(eptr);
	}
	co_return keys;
}


task::task<std::string>
DatabaseHandler::get_metadata(const std::string& key)
{
	L_CALL("DatabaseHandler::get_metadata({})", repr(key));

	assert(!endpoints.empty());
	assert(!key.empty());
	std::string value;
	const auto targets = metadata_endpoints();
	auto valid = targets.size();
	std::exception_ptr eptr;
	for (auto& endpoint : targets) {
		lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
		co_await lk_shard.pin();
		try {
			value = co_await lk_shard->get_metadata(key);
			if (!value.empty()) {
				break;
			}
		} catch (const engine::Error& error) {
			lk_shard->collect_failure(error, eptr, valid, false);
		}
	}
	if (eptr && !valid) {
		std::rethrow_exception(eptr);
	}
	co_return value;
}


task::task<std::string>
DatabaseHandler::get_metadata(std::string_view key)
{
	assert(!key.empty());
	co_return co_await get_metadata(std::string(key));
}


task::task<void>
DatabaseHandler::set_metadata(const std::string& key, const std::string& value, bool commit)
{
	L_CALL("DatabaseHandler::set_metadata({}, {}, {})", repr(key), repr(value), commit);

	assert(!endpoints.empty());
	assert(!key.empty());
	const auto targets = metadata_endpoints();
	auto valid = targets.size();
	std::exception_ptr eptr;
	for (auto& endpoint : targets) {
		lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
		co_await lk_shard.pin();
		try {
			co_await lk_shard->set_metadata(key, value, commit);
		} catch (const engine::Error& error) {
			lk_shard->collect_failure(error, eptr, valid, true);
		}
	}
	if (eptr && !valid) {
		std::rethrow_exception(eptr);
	}
}


task::task<void>
DatabaseHandler::set_metadata(std::string_view key, std::string_view value, bool commit)
{
	assert(!key.empty());
	co_await set_metadata(std::string(key), std::string(value), commit);
}


Document
DatabaseHandler::get_document(engine::hitid did)
{
	L_CALL("DatabaseHandler::get_document((engine::hitid){})", did);

	return Document(did, this);
}


task::task<Document>
DatabaseHandler::get_document(std::string_view document_id)
{
	L_CALL("DatabaseHandler::get_document((std::string){})", repr(document_id));

	auto did = to_docid(document_id);
	if (did != 0u) {
		co_return get_document(did);
	}

	const auto term_id = co_await get_prefixed_term_id(document_id);
	did = co_await get_docid_term(term_id);
	if (did == 0) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}
	co_return Document(did, this);
}


task::task<Document>
DatabaseHandler::get_document_term(const std::string& term_id)
{
	L_CALL("DatabaseHandler::get_document_term({})", repr(term_id));

	auto did = co_await get_docid_term(term_id);
	if (did == 0) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}
	co_return Document(did, this);
}


task::task<engine::docid>
DatabaseHandler::get_docid(std::string_view document_id)
{
	L_CALL("DatabaseHandler::get_docid({})", repr(document_id));

	auto did = to_docid(document_id);
	if (did != 0u) {
		co_return did;
	}

	const auto term_id = co_await get_prefixed_term_id(document_id);
	co_return co_await get_docid_term(term_id);
}


task::task<engine::docid>
DatabaseHandler::get_docid_term(const std::string& term)
{
	L_CALL("DatabaseHandler::get_docid_term({})", repr(term));

	co_return co_await find_docid_term(term, false);
}


task::task<engine::docid>
DatabaseHandler::written_docid_term(const std::string& term)
{
	L_CALL("DatabaseHandler::written_docid_term({})", repr(term));

	co_return co_await find_docid_term(term, true);
}


task::task<engine::docid>
DatabaseHandler::find_docid_term(const std::string& term, bool written)
{
	assert(!term.empty());
	assert(!endpoints.empty());

	engine::docid did = 0;

	size_t n_shards = endpoints.size();

	std::exception_ptr eptr;

	// Every placement routes by id_shard, so the document is read there first: a hit is one read. Only a document
	// written under an earlier rule, or straight to a shard, sits elsewhere, so a miss reads the other shards in order.
	const size_t routed = id_shard(term, n_shards);
	const size_t read = routed_shard ? 1 : n_shards;   // a routed index places every id in its shard
	for (size_t i = 0; i < read; ++i) {
		const size_t shard_num = i == 0 ? routed : i <= routed ? i - 1 : i;
		lock_shard lk_shard(endpoints[shard_num], flags, turn_token(), bound_);
		co_await lk_shard.pin();
		key_reads.fetch_add(1, std::memory_order_relaxed);

		for (int t = DB_RETRIES; t >= 0; --t) {
			try {
				engine::docid shard_did = 0;
				if (written) {
					shard_did = co_await lk_shard->written_key(term);
				} else {
					shard_did = co_await (co_await lk_shard->engine_for_read())->find_key(term);
				}
				if (shard_did != 0) {
					did = (shard_did - 1) * n_shards + shard_num + 1;  // unshard number and shard docid to docid in multi-db
					co_return did;
				}
				break;
			} catch (const engine::Error& error) {
				if (error.kind == engine::errc::not_available) {
					eptr = std::current_exception(); break;
				}
				lk_shard->retry_read(error, t);
			}
			try {
				co_await lk_shard->reopen();
			} catch (const engine::Error& error) {
				if (error.kind != engine::errc::not_available) { throw; }
				eptr = std::current_exception(); break;
			}
		}
	}

	if (eptr) {
		std::rethrow_exception(eptr);
	}

	co_return 0;   // no shard holds it: a miss is a value, not a throw
}


task::task<void>
DatabaseHandler::delete_document(engine::docid did, engine::rev document_ver, bool commit)
{
	L_CALL("DatabaseHandler::delete_document({}, {}, {})", did, document_ver, commit);

	assert(!endpoints.empty());
	size_t n_shards = endpoints.size();
	size_t shard_num = (did - 1) % n_shards;  // docid in the multi-db to shard number
	engine::docid shard_did = (did - 1) / n_shards + 1;  // docid in the multi-db to the docid in the shard
	auto& endpoint = endpoints[shard_num];
	lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
	co_await lk_shard.pin();
	co_await lk_shard->delete_document(shard_did, commit, expected_of(document_ver));
}


task::task<void>
DatabaseHandler::delete_document(std::string_view document_id, engine::rev document_ver, bool commit)
{
	L_CALL("DatabaseHandler::delete_document({}, {}, {})", repr(document_id), document_ver, commit);

	auto did = to_docid(document_id);
	if (did != 0u) {
		co_await delete_document(did, document_ver, commit);
		co_return;
	}

	const auto term_id = co_await get_prefixed_term_id(document_id);
	co_await delete_document_term(term_id, document_ver, commit);
}


task::task<void>
DatabaseHandler::delete_document_term(const std::string& term, engine::rev document_ver, bool commit)
{
	L_CALL("DatabaseHandler::delete_document_term({})", repr(term));

	assert(!endpoints.empty());

	size_t n_shards = endpoints.size();

	// The found docid only picks the shard: the erase is by key in that shard's turn, which checks
	// the version of the document the key names then, not of whatever holds the docid.
	size_t shard_num = 0;
	if (n_shards > 1) {
		engine::docid did = 0;
		try {
			did = co_await written_docid_term(term);
		} catch (const engine::Error& error) {
			if (!engine::is_missing(error.kind)) { throw; }
		}
		shard_num = did != 0u ? (did - 1) % n_shards : id_shard(term, n_shards);  // a hit id's shard, else the id's
	}

	auto& endpoint = endpoints[shard_num];
	lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
	co_await lk_shard.pin();
	co_await lk_shard->delete_document_term(term, commit, expected_of(document_ver));
}


task::task<std::pair<size_t, std::uint64_t>>
DatabaseHandler::new_id_shard(std::uint64_t floor)
{
	if (routed_shard) {
		co_return std::make_pair(*routed_shard, floor);   // its counter and the floor suffice: buckets are per shard
	}
	const size_t n_shards = endpoints.size();
	std::vector<bool> active(n_shards, false);
	for (size_t n = 0; n < n_shards; ++n) {
		lock_shard lk_shard(endpoints[n], flags, turn_token(), bound_);
		co_await lk_shard.pin();
		auto node = lk_shard->node();
		if (node && node->is_active()) {
			try {
				floor = std::max(floor, (co_await lk_shard->written_load()).second);
				active[n] = true;
			} catch (...) {}
		}
	}
	for (std::uint64_t id = floor + 1, last = floor + ID_BUCKETS; id <= last && id <= MAX_NUMERIC_ID; ++id) {
		if (const auto shard = bucket_shard(static_cast<std::size_t>((id - 1) % ID_BUCKETS), n_shards); active[shard]) {
			co_return std::make_pair(shard, floor);
		}
	}
	co_return std::make_pair(size_t{0}, floor);   // none active, or no id left: the shard's write fails it
}


namespace {

// The chunked upload a write through shard `shard_num` names, if any: its final entry goes to the group whose
// chunks hold the blob, so a document placed in another shard is refused before anything is proposed.
ChunkedUpload*
uploaded_into(const DatabaseHandler::UploadedBlob* upload, size_t shard_num)
{
	if (upload == nullptr) {
		return nullptr;
	}
	if (upload->shard != shard_num) {
		THROW(ClientError, "The document goes to shard {} but its blob is in shard {}", shard_num, upload->shard);
	}
	return upload->upload.get();
}

}  // namespace


task::task<engine::WriteResult>
DatabaseHandler::replace_document(engine::docid did, engine::Document&& doc, bool commit, bool version, bool must_exist, const UploadedBlob* upload)
{
	L_CALL("DatabaseHandler::replace_document({}, <doc>, {}, {})", did, commit, version);

	assert(!endpoints.empty());
	size_t n_shards = endpoints.size();
	size_t shard_num = (did - 1) % n_shards;  // docid in the multi-db to shard number
	engine::docid shard_did = (did - 1) / n_shards + 1;  // docid in the multi-db to the docid in the shard
	auto* chunked = uploaded_into(upload, shard_num);
	auto& endpoint = endpoints[shard_num];
	lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
	co_await lk_shard.pin();
	auto info = co_await lk_shard->replace_document(shard_did, std::move(doc), commit, version, must_exist, chunked);
	if (info.did != 0) {   // none before an ack=none write applies
		info.did = did;
	}
	co_return info;
}


task::task<engine::WriteResult>
DatabaseHandler::replace_document_term(const std::string& term, engine::Document&& doc, bool commit, bool version, const UploadedBlob* upload, std::uint64_t id_floor)
{
	L_CALL("DatabaseHandler::replace_document_term({}, <doc>, {}, {}, {})", repr(term), commit, version, id_floor);

	assert(!endpoints.empty());

	size_t n_shards = endpoints.size();

	size_t shard_num = 0;
	IdPlacement placement;   // a new numeric id's, an argument of the write (D3.3)
	if (n_shards == 1) {
		placement.floor = id_floor;
	} else {
		std::uint64_t floor = 0;
		if (term == NEW_NUMERIC_KEY) {
			// A new numeric id goes to its bucket's shard, which issues it above the floor and its counter.
			std::tie(shard_num, floor) = co_await new_id_shard(id_floor);
		} else {
			try {
				// A document that exists (in any shard) is replaced where it is.
				auto did = co_await written_docid_term(term);
				if (did != 0u) {
					// Written in the shard's turn only while it is still there: else it is placed afresh.
					co_return co_await replace_document(did, std::move(doc), commit, version, true, upload);
				}
			} catch (const engine::Error& error) {
				if (!engine::is_missing(error.kind)) { throw; }
			}
			// A new one goes to the shard its id's bucket names.
			shard_num = id_shard(term, n_shards);
		}
		placement = {shard_num, n_shards, floor};
	}

	auto* chunked = uploaded_into(upload, shard_num);
	auto& endpoint = endpoints[shard_num];
	lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
	co_await lk_shard.pin();
	auto info = co_await lk_shard->replace_document_term(term, std::move(doc), commit, version, chunked, placement);
	if (info.did != 0) {   // none before an ack=none write applies
		info.did = (info.did - 1) * n_shards + shard_num + 1;  // unshard number and shard docid to docid in multi-db
	}
	co_return info;
}


task::task<MsgPack>
DatabaseHandler::get_document_info(std::string_view document_id, bool raw_data, bool human)
{
	L_CALL("DatabaseHandler::get_document_info({}, {}, {})", repr(document_id), raw_data, human);

	auto document = co_await get_document(document_id);
	const auto data = Data(co_await document.get_data());

	MsgPack info;

	auto did = document.get_docid();
	info[RESPONSE_DOCID] = did;

	auto version = co_await document.get_value(DB_SLOT_VERSION);
	if (!version.empty()) {
		info[RESPONSE_VERSION] = Unserialize::version(version);
	}

	size_t n_shards = endpoints.size();
	if (n_shards != 1) {
		size_t shard_num = (did - 1) % n_shards;  // docid in the multi-db to shard number
		info[RESPONSE_SHARD] = shard_num + 1;
		info[RESPONSE_ENDPOINT] = endpoints[shard_num].to_string();
	}

	if (raw_data) {
		info[RESPONSE_RAW_DATA] = data.serialize();
	}

	auto& info_data = info[RESPONSE_DATA];
	if (!data.empty()) {
		for (auto& locator : data) {
			switch (locator.type) {
				case Locator::Type::inplace:
				case Locator::Type::lz4_compressed_inplace:
				case Locator::Type::zstd_compressed_inplace:
					if (locator.ct_type.empty()) {
						info_data.push_back(MsgPack({
							{ RESPONSE_CONTENT_TYPE, MSGPACK_CONTENT_TYPE },
							{ RESPONSE_TYPE, "inplace" },
						}));
					} else {
						info_data.push_back(MsgPack({
							{ RESPONSE_CONTENT_TYPE, locator.ct_type.to_string() },
							{ RESPONSE_TYPE, "inplace" },
						}));
					}
					break;
				case Locator::Type::stored:
				case Locator::Type::lz4_compressed_stored:
				case Locator::Type::zstd_compressed_stored:
					MsgPack locator_info = {
						{ RESPONSE_CONTENT_TYPE, locator.ct_type.to_string() },
						{ RESPONSE_TYPE, "stored" },
						{ RESPONSE_VOLUME, locator.volume },
						{ RESPONSE_OFFSET, locator.offset },
					};
					if (human) {
						locator_info[RESPONSE_SIZE] = strings::from_bytes(locator.size);
					} else {
						locator_info[RESPONSE_SIZE] = locator.size;
					}
					info_data.push_back(std::move(locator_info));
					break;
			}
		}
	}

	info[RESPONSE_VALUES] = co_await document.get_values();
	info[mlt::INFO_TERMS] = mlt::to_info(co_await mlt::document_terms(*this, document_id));

	co_return info;
}


task::task<engine::Document>
DatabaseHandler::rebuild_document(std::string_view document_id)
{
	L_CALL("DatabaseHandler::rebuild_document({})", repr(document_id));

	if (!routed_shard && to_docid(document_id) == 0 && fan_out_server(endpoints) != nullptr) {
		// The document's shard may live on another node: a search for its key reads it where it is.
		auto top = co_await rebuild_top(engine::Query::term(std::string(engine::KEY_FIELD), co_await get_prefixed_term_id(MsgPack(document_id))), 1);
		if (top.empty()) {
			throw engine::Error(engine::errc::doc_not_found, "Document not found");
		}
		co_return std::move(top.front());
	}
	auto document = co_await get_document(document_id);
	co_return co_await rebuild(Data(co_await document.get_data(), co_await document.get_value(DB_SLOT_VERSION)));
}


task::task<engine::Document>
DatabaseHandler::rebuild(Data data)
{
	auto obj = data.get_obj();
	obj.erase(VERSION_FIELD_NAME);
	auto prepared = co_await prepare(document_id_of(obj), UNKNOWN_REVISION, obj, data);
	co_return std::move(std::get<1>(prepared));
}


task::task<std::vector<engine::Document>>
DatabaseHandler::rebuild_top(const engine::Query& query, engine::doccount maxitems)
{
	L_CALL("DatabaseHandler::rebuild_top({}, {})", query.description(), maxitems);

	const bool asked = hit_documents;
	hit_documents = true;
	engine::SearchResult top;
	try {
		top = co_await get_mset(query, 0, maxitems);
	} catch (...) {
		hit_documents = asked;
		throw;
	}
	hit_documents = asked;
	std::vector<engine::Document> documents;
	documents.reserve(top.hits.size());
	const bool read = fanned && fanned->documents.size() == top.hits.size();
	for (std::size_t h = 0; h < top.hits.size(); ++h) {
		if (read) {
			auto hit = cluster::HitDocument::decode(fanned->documents[h]);
			const auto version = hit.values.size() > 1 ? std::move(hit.values[1]) : std::string();
			documents.push_back(co_await rebuild(Data(std::move(hit.data), std::string(version))));
		} else {
			documents.push_back(co_await rebuild_document("&" + std::to_string(top.hits[h].did)));
		}
	}
	co_return documents;
}


task::task<engine::Document>
DatabaseHandler::analyze(const MsgPack& obj)
{
	L_CALL("DatabaseHandler::analyze({})", repr(obj.to_string()));

	Data data;
	// A nonzero seq mints the id without reading the shards (Schema::index).
	auto prepared = co_await prepare(MsgPack(), UNKNOWN_REVISION, obj, data, 1);
	co_return std::move(std::get<1>(prepared));
}


task::task<engine::TermStatisticsResult>
DatabaseHandler::get_term_statistics(std::span<const engine::TermName> terms)
{
	L_CALL("DatabaseHandler::get_term_statistics({})", terms.size());

	engine::TermStatisticsResult total;
	total.terms.resize(terms.size());
	if (auto* server = fan_out_server(endpoints)) {
		// A recorded index's shards may live on other nodes: the search's statistics round sums every shard's.
		std::vector<engine::Query> leaves;
		leaves.reserve(terms.size());
		for (const auto& name : terms) {
			leaves.push_back(engine::Query::term(std::string(name.field), std::string(name.term)));
		}
		const auto query = engine::prepare(leaves.empty() ? engine::Query::match_all() : engine::Query::combine(engine::Op::OR, std::move(leaves)));
		const auto out = co_await cluster::fan_out_statistics(*server, fanned_indexes(endpoints), *query, flags, bound_);
		if (!out.failed.empty()) {
			const auto& first = out.failed.front();
			throw engine::Error(engine::errc::not_available, strings::format("No replica of {} shard {} answered its term statistics: {}", first.index, first.shard + 1, first.reason));
		}
		for (const auto& sum : out.sums) {
			total.doc_count += static_cast<engine::doccount>(sum.documents);
			for (size_t i = 0; i < terms.size(); ++i) {
				if (const auto* found = sum.find(terms[i].field, terms[i].term)) {
					total.terms[i].df += static_cast<engine::doccount>(found->df);
					total.terms[i].cf += found->cf;
				}
			}
		}
		co_return total;
	}
	for (auto& endpoint : endpoints) {
		lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
		co_await lk_shard.pin();
		const auto shard = co_await lk_shard->get_term_statistics(terms);
		total.doc_count += shard.doc_count;
		for (size_t i = 0; i < terms.size() && i < shard.terms.size(); ++i) {
			total.terms[i].df += shard.terms[i].df;
			total.terms[i].cf += shard.terms[i].cf;
		}
	}
	co_return total;
}


task::task<MsgPack>
DatabaseHandler::get_database_info()
{
	L_CALL("DatabaseHandler::get_database_info()");

	assert(!endpoints.empty());
	const auto shard_info = [&](const Endpoint& endpoint) -> task::task<MsgPack> {
		lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
		co_await lk_shard.pin();
		auto stats = co_await (co_await lk_shard->engine_for_read())->stats();
		co_return MsgPack{
			{ RESPONSE_ENDPOINT, endpoint.path },
			{ RESPONSE_UUID, stats.uuid },
			{ RESPONSE_REVISION, stats.revision },
			{ RESPONSE_DOC_COUNT, stats.doc_count },
			{ RESPONSE_LAST_ID, stats.lastdocid },
			{ RESPONSE_DOC_DEL, stats.lastdocid - stats.doc_count },
			{ RESPONSE_AV_LENGTH, stats.avlength },
			{ RESPONSE_DOC_LEN_LOWER, stats.doclen_lower },
			{ RESPONSE_DOC_LEN_UPPER, stats.doclen_upper },
			{ RESPONSE_HAS_POSITIONS, stats.has_positions },
		};
	};
	if (endpoints.size() == 1 || routed_shard) {
		co_return co_await shard_info(endpoints[routed_shard.value_or(0)]);   // a routed part answers its shard's
	}
	std::vector<MsgPack> infos;
	infos.reserve(endpoints.size());
	for (auto& endpoint : endpoints) {
		infos.push_back(co_await shard_info(endpoint));
	}
	co_return merge_database_info(endpoints, infos);
}


MsgPack
DatabaseHandler::merge_database_info(const Endpoints& endpoints, const std::vector<MsgPack>& infos)
{
	MsgPack shards = MsgPack::ARRAY();
	for (auto& endpoint : endpoints) {
		shards.append(endpoint.path);
	}

	engine::doccount doc_count = 0;
	engine::docid lastdocid = 0;
	bool has_positions = false;
	std::uint64_t total_length = 0;
	engine::termcount doclength_lower_bound = 0;
	engine::termcount doclength_upper_bound = 0;

	size_t n_shards = endpoints.size();

	size_t shard_num = 0;
	for (const auto& info : infos) {
		const auto shard_doc_count = static_cast<engine::doccount>(info.at(RESPONSE_DOC_COUNT).as_u64());
		doc_count += shard_doc_count;
		auto shard_lastdocid = static_cast<engine::docid>(info.at(RESPONSE_LAST_ID).as_u64());
		engine::docid did = (shard_lastdocid - 1) * n_shards + shard_num + 1;  // unshard number and shard docid to docid in multi-db
		lastdocid = std::max(lastdocid, did);
		has_positions = has_positions || info.at(RESPONSE_HAS_POSITIONS).as_boolean();
		auto old_total_length = total_length;
		total_length += static_cast<std::uint64_t>(std::llround(info.at(RESPONSE_AV_LENGTH).as_f64() * shard_doc_count));   // the shard's average times its count
		if (total_length < old_total_length) {
			throw engine::Error(engine::errc::database, "Total document length overflowed!");
		}
		const auto shard_doclen_lower = static_cast<engine::termcount>(info.at(RESPONSE_DOC_LEN_LOWER).as_u64());
		engine::termcount shard_doclength_lower_bound = -shard_doclen_lower;
		doclength_lower_bound = std::max(doclength_lower_bound, shard_doclength_lower_bound);
		doclength_upper_bound = std::max(doclength_upper_bound, static_cast<engine::termcount>(info.at(RESPONSE_DOC_LEN_UPPER).as_u64()));
		++shard_num;
	}
	double average_length = doc_count == 0 ? 0.0 : total_length / double(doc_count);

	return MsgPack{
		{ RESPONSE_ENDPOINT , unsharded_path(endpoints[0].path).first },
		{ RESPONSE_DOC_COUNT, doc_count },
		{ RESPONSE_LAST_ID, lastdocid },
		{ RESPONSE_DOC_DEL, lastdocid - doc_count },
		{ RESPONSE_AV_LENGTH, average_length },
		{ RESPONSE_DOC_LEN_LOWER,  doclength_lower_bound },
		{ RESPONSE_DOC_LEN_UPPER, doclength_upper_bound },
		{ RESPONSE_HAS_POSITIONS, has_positions },
		{ "shards", shards },
	};
}


task::task<std::string>
DatabaseHandler::storage_get_stored(const Locator& locator, engine::docid did)
{
	L_CALL("DatabaseHandler::storage_get_stored()");

	assert(!endpoints.empty());
	size_t n_shards = endpoints.size();
	size_t shard_num = (did - 1) % n_shards;  // docid in the multi-db to shard number
	auto& endpoint = endpoints[shard_num];
	lock_shard lk_shard(endpoint, flags, turn_token(), bound_);
	co_await lk_shard.pin();
	co_return co_await lk_shard->storage_get_stored(locator);
}


task::task<bool>
DatabaseHandler::commit()
{
	L_CALL("DatabaseHandler::commit()");

	assert(!endpoints.empty());
	bool ret = true;
	auto valid = endpoints.size();
	std::exception_ptr eptr;
	for (size_t n = 0; n < endpoints.size(); ++n) {
		if (routed_shard && n != *routed_shard) {
			continue;   // a routed handler wrote its shard only: the others may be placed on other nodes
		}
		lock_shard lk_shard(endpoints[n], flags, turn_token(), bound_);
		co_await lk_shard.pin();
		try {
			ret = co_await lk_shard->commit() || ret;
		} catch (const engine::Error& error) {
			lk_shard->collect_failure(error, eptr, valid, true);
		}
	}
	if (eptr && !valid) {
		std::rethrow_exception(eptr);
	}
	co_return ret;
}


task::task<void>
DatabaseHandler::reopen()
{
	L_CALL("DatabaseHandler::reopen()");

	for (size_t n = 0; n < endpoints.size(); ++n) {
		if (routed_shard && n != *routed_shard) {
			continue;   // a routed handler touches its shard only: the others may be placed on other nodes
		}
		lock_shard lk_shard(endpoints[n], flags, turn_token(), bound_);
		co_await lk_shard.pin();
		co_await lk_shard->reopen();
	}
}


task::task<MsgPack>
DatabaseHandler::unserialize_term_id(std::string_view term_id)
{
	L_CALL("DatabaseHandler::unserialize_term_id({})", repr(term_id));

	assert(!term_id.empty());
	if (term_id.size() < 2) {
		THROW(SerializationError, "Term cannot be unserialized");
	}
	auto type = term_id[0];
	term_id.remove_prefix(1);
	switch (type) {
		case 'U':
			co_return Unserialize::MsgPack(FieldType::uuid, term_id);
		case 'K':
			co_return Unserialize::MsgPack(FieldType::keyword, term_id);
		case 'S':
			co_return Unserialize::MsgPack(FieldType::text, term_id);
		case 'B':
			co_return Unserialize::MsgPack(FieldType::boolean, term_id);
		case 'G':
			co_return Unserialize::MsgPack(FieldType::geo, term_id);
		case 'N':
			co_return Unserialize::id((co_await get_schema())->get_slot_field(ID_FIELD_NAME).get_type(), term_id);
		case 'D':
		case 'T': {
			// These three types need further information, get such from the schema.
			auto field_type = (co_await get_schema())->get_slot_field(ID_FIELD_NAME).get_type();
			co_return Unserialize::MsgPack(field_type, term_id);
		}
		default:
			THROW(SerializationError, "Term type: {} is an unknown type", type);
	}
}


/*
 * Chunked commands (docs/design/cluster-release.md D12)
 */

namespace {

[[noreturn]] void
chunked_cut()
{
	throw engine::Error(engine::errc::not_available, "A chunked command was cut by a leader change: retry it whole");
}

// An entry of chunked command `id` outside its id's term: a higher term's first entry retired the command.
void
check_chunked_term(std::uint64_t id, const strata::group::answer& answer)
{
	if (answer.placement.term != chunked_term(id)) {
		chunked_cut();
	}
}

// A chunk entry at ack::none, checked against its command's term.
task::task<void>
propose_chunk(const ProposeEntry& propose, std::uint64_t id, std::string entry)
{
	check_chunked_term(id, co_await propose(std::move(entry), strata::group::ack::none));
}

// The final entry at `level`: a superseded placement is a cut too.
task::task<strata::group::answer>
propose_final(const ProposeEntry& propose, std::uint64_t id, std::string entry, strata::group::ack level)
{
	strata::group::answer answer;
	bool superseded = false;
	try {
		answer = co_await propose(std::move(entry), level);
	} catch (const kronuz::consensus::superseded&) {
		superseded = true;
	}
	if (superseded) {
		chunked_cut();
	}
	check_chunked_term(id, answer);
	co_return answer;
}

}  // namespace


ProposeEntry
group_proposer(ShardGroup& shard_group, Proposer proposer, task::cancel_token cancel)
{
	return [&shard_group, proposer, cancel](std::string entry, strata::group::ack level) { return propose_entry(shard_group, std::move(entry), level, proposer, cancel); };
}


ChunkedUpload::ChunkedUpload(std::uint64_t id, std::uint64_t size, std::size_t limit)
	: id_(id),
	  size_(size),
	  limit_(limit)
{
	if (size == 0) {
		throw engine::Error(engine::errc::invalid, "A chunked upload has at least a byte");
	}
	if (chunk_capacity(id, size, limit) == 0) {
		throw engine::Error(engine::errc::invalid, "The entry limit leaves no room for a chunk's bytes");
	}
}


std::string
ChunkedUpload::chunk(std::size_t n)
{
	auto entry = encode_entry(CommandChunk{id_, CommandStream::upload, offset_, std::string_view(pending_).substr(0, n)});
	pending_.erase(0, n);
	offset_ += n;
	return entry;
}


std::vector<std::string>
ChunkedUpload::append(std::string_view bytes)
{
	if (bytes.size() > size_ - received()) {
		THROW(ClientError, "The blob is longer than its Content-Length");
	}
	std::vector<std::string> entries;
	while (!bytes.empty()) {
		const auto capacity = chunk_capacity(id_, offset_, limit_);
		const auto take = std::min(bytes.size(), capacity - pending_.size());
		pending_.append(bytes.substr(0, take));
		bytes.remove_prefix(take);
		if (pending_.size() == capacity) {
			entries.push_back(chunk(capacity));
		}
	}
	return entries;
}


std::vector<std::string>
ChunkedUpload::end()
{
	if (received() != size_) {
		THROW(ClientError, "The blob is shorter than its Content-Length");
	}
	std::vector<std::string> entries;
	if (!pending_.empty()) {
		entries.push_back(chunk(pending_.size()));
	}
	return entries;
}


CommandBytes
ChunkedUpload::record() const
{
	return CommandBytes{{}, true, CommandStream::upload, 0, size_};
}


std::string
ChunkedUpload::final_entry(const Command& command) const
{
	return encode_entry(CommandFinal{id_, command}, limit_);
}


std::string
abort_entry(std::uint64_t id)
{
	return encode_entry(CommandFinal{id, Command{}});
}


task::task<strata::group::answer>
propose_command(const ProposeEntry& propose, const Command& command, std::uint64_t id, strata::group::ack level, std::size_t limit)
{
	auto entries = split_command(command, id, limit);
	if (entries.size() == 1) {
		co_return co_await propose(std::move(entries.front()), level);
	}
	std::exception_ptr failed;
	try {
		for (std::size_t i = 0; i + 1 < entries.size(); ++i) {
			co_await propose_chunk(propose, id, std::move(entries[i]));
		}
		co_return co_await propose_final(propose, id, std::move(entries.back()), level);
	} catch (...) {
		failed = std::current_exception();
	}
	co_await propose_abort(propose, id);
	std::rethrow_exception(failed);
}


task::task<void>
propose_upload(const ProposeEntry& propose, ChunkedUpload& upload, DatabaseHandler::BodyChunks& body)
{
	bool proposed = false;
	std::exception_ptr failed;
	try {
		std::string bytes;
		while (co_await body.next(bytes)) {
			for (auto& entry : upload.append(bytes)) {
				proposed = true;
				co_await propose_chunk(propose, upload.id(), std::move(entry));
			}
			bytes.clear();
		}
		for (auto& entry : upload.end()) {
			proposed = true;
			co_await propose_chunk(propose, upload.id(), std::move(entry));
		}
		co_return;
	} catch (...) {
		failed = std::current_exception();
	}
	if (proposed) {
		co_await propose_abort(propose, upload.id());
	}
	std::rethrow_exception(failed);
}


task::task<strata::group::answer>
propose_upload_final(const ProposeEntry& propose, const ChunkedUpload& upload, const Command& command, strata::group::ack level)
{
	std::exception_ptr failed;
	try {
		co_return co_await propose_final(propose, upload.id(), upload.final_entry(command), level);
	} catch (...) {
		failed = std::current_exception();
	}
	co_await propose_abort(propose, upload.id());
	std::rethrow_exception(failed);
}


task::task<bool>
propose_abort(const ProposeEntry& propose, std::uint64_t id)
{
	try {
		co_await propose(abort_entry(id), strata::group::ack::none);
		co_return true;
	} catch (...) {
		co_return false;
	}
}


/*
 *  ____             ___           _
 * |  _ \  ___   ___|_ _|_ __   __| | _____  _____ _ __
 * | | | |/ _ \ / __|| || '_ \ / _` |/ _ \ \/ / _ \ '__|
 * | |_| | (_) | (__ | || | | | (_| |  __/>  <  __/ |
 * |____/ \___/ \___|___|_| |_|\__,_|\___/_/\_\___|_|
 *
 */

// One admitted object of a RESTORE stream and what its prepare left. `prepared` is the prepare's own tuple, moved in:
// a default one would hold a zone of its own and receive a copy. A pending write holds no `obj`: its parsed body
// stays in the run, whose next round's chores free it, or with the update it came from (docs/perf/memory-floor.md).
struct DocIndexer::Admitted {
	std::size_t idx;
	std::optional<MsgPack> obj;
	std::optional<std::tuple<std::string, engine::Document, MsgPack>> prepared;
	std::exception_ptr error;                      // the prepare's failure: the object's result
	std::shared_ptr<const MsgPack> changed;        // the schema its prepare left, when it changed the schema
	int offers = 0;                                // its schema changes refused so far
	std::uint64_t id_floor = 0;                    // a new numeric id's: the largest explicit numeric id after it
	std::size_t error_bytes = 0;                   // what `error` holds, measured by `fail` (Limits)

	// Sets the object's failure (none with null) and measures what it holds.
	void fail(std::exception_ptr e) noexcept {
		error = std::move(e);
		error_bytes = error ? held_by(error) : 0;
	}

	// The thrown object (ERROR_OBJECT, its header and a located exception's short type included) and its strings: a
	// located exception's message and context, made now so the measure holds when its result is recorded, and
	// `runtime_error`'s copy of `what()`.
	static constexpr std::size_t ERROR_OBJECT = 512;
	static_assert(sizeof(Exception) + 128 <= ERROR_OBJECT, "the runtime's exception header is under 128 bytes");
	static std::size_t string_bytes(std::size_t length) noexcept {
		return length > std::string().capacity() ? length + 1 : 0;
	}
	static std::size_t held_by(const std::exception_ptr& e) noexcept {
		try {
			std::rethrow_exception(e);
		} catch (const Exception& exc) {
			return ERROR_OBJECT + string_bytes(std::strlen(exc.get_message())) + string_bytes(std::strlen(exc.get_context())) + std::strlen(exc.what()) + 1;
		} catch (const BaseException& exc) {
			return ERROR_OBJECT + string_bytes(std::strlen(exc.get_message())) + string_bytes(std::strlen(exc.get_context()));
		} catch (const std::exception& exc) {
			return ERROR_OBJECT + std::strlen(exc.what()) + 1;
		} catch (...) {
			return ERROR_OBJECT;
		}
	}

	// The prepared document's key: empty with no prepare (none yet, or a failed one) or one that left nothing.
	const std::string& term() const noexcept {
		static const std::string none;
		return prepared ? std::get<0>(*prepared) : none;
	}
};


DocIndexer::DocIndexer(const Endpoints& endpoints, cluster::WaitBound bound, int flags, bool echo, bool comments, const query_field_t& query_field, engine::Chores& chores, task::budget* budget) :
	endpoints(endpoints),
	flags(flags),
	chores(chores),
	echo(echo),
	comments(comments),
	first(query_field.offset),
	maxitems(query_field.limit),
	db_handler(endpoints, bound, flags)
{
	db_handler.budget = budget;
	db_handler.method = "RESTORE";   // a restore's lines, from a request or the command line
}


namespace {

// catch_http_errors for a task: the status and message an exception of the awaited work maps to.
template <typename F>
task::task<http_errors_t>
co_catch_http_errors(F work)
{
	std::exception_ptr error;
	try {
		co_await work();
	} catch (...) {
		error = std::current_exception();
	}
	co_return catch_http_errors([&] {
		if (error) {
			std::rethrow_exception(error);
		}
		return 0;
	});
}


// A msgpack stream that appends to a string.
struct StringStream {
	std::string& out;

	void write(const char* data, std::size_t size) {
		out.append(data, size);
	}
};

using StringPacker = msgpack::packer<StringStream>;

void
pack_str(StringPacker& pk, std::string_view str)
{
	pk.pack_str(static_cast<uint32_t>(str.size()));
	pk.pack_str_body(str.data(), static_cast<uint32_t>(str.size()));
}


// How long a prepare chore runs before it gives its worker back (docs/perf/x7-loop-stalls.md, D5).
constexpr auto PREPARE_SLICE = std::chrono::milliseconds(1);


// Whether an object's prepare reads the stored document or updates the schema as it fetches it (the design's D1):
// it is prepared on the loop, after every earlier object of its stream has applied, or for an update of an id
// (merges_stored) every earlier write of that id. It reads the map's raw pairs, as `find` would (a repeated key's
// last value wins), so the loop builds no MsgPack tree of the object.
bool
reads_stored(const MsgPack& obj)
{
	if (!obj.is_map()) {
		return false;
	}
	const msgpack::object raw(obj);
	const msgpack::object* op_type = nullptr;
	bool script_or_schema = false;
	for (const auto& kv : std::span(raw.via.map.ptr, raw.via.map.size)) {
		if (kv.key.type != msgpack::type::STR) {
			THROW(msgpack::type_error, "MAP keys must be of type STR");
		}
		const std::string_view key(kv.key.via.str.ptr, kv.key.via.str.size);
		if (key == RESERVED_OP_TYPE) {
			op_type = &kv.val;
		} else if (key == RESERVED_SCRIPT || key == RESERVED_SCHEMA) {
			script_or_schema = true;
		}
	}
	if (op_type != nullptr && !(op_type->type == msgpack::type::STR && std::string_view(op_type->via.str.ptr, op_type->via.str.size) == "index")) {
		return true;
	}
	return script_or_schema;
}


// Whether an object reads its own id's stored document and nothing else: an `update`, `merge` or `patch` with no
// script or schema. Its prepare waits only for the earlier writes of its id.
bool
merges_stored(const MsgPack& obj)
{
	if (!obj.is_map()) {
		return false;
	}
	const msgpack::object raw(obj);
	bool merges = false;
	for (const auto& kv : std::span(raw.via.map.ptr, raw.via.map.size)) {
		if (kv.key.type != msgpack::type::STR) {
			return false;
		}
		const std::string_view key(kv.key.via.str.ptr, kv.key.via.str.size);
		if (key == RESERVED_OP_TYPE) {
			const std::string_view op = kv.val.type == msgpack::type::STR ? std::string_view(kv.val.via.str.ptr, kv.val.via.str.size) : std::string_view();
			merges = op == "update" || op == "merge" || op == "patch";
		} else if (key == RESERVED_SCRIPT || key == RESERVED_SCHEMA) {
			return false;
		}
	}
	return merges;
}


// Whether an object is an update of its id (`update`, `merge` or `patch`, with or without a script or schema): it
// applies to whatever document the id names when it runs, a pending new id's too (the serial model).
bool
updates_an_id(const MsgPack& obj)
{
	if (!obj.is_map()) {
		return false;
	}
	const msgpack::object raw(obj);
	bool updates = false;
	for (const auto& kv : std::span(raw.via.map.ptr, raw.via.map.size)) {
		if (kv.key.type == msgpack::type::STR && std::string_view(kv.key.via.str.ptr, kv.key.via.str.size) == RESERVED_OP_TYPE) {
			const std::string_view op = kv.val.type == msgpack::type::STR ? std::string_view(kv.val.via.str.ptr, kv.val.via.str.size) : std::string_view();
			updates = op == "update" || op == "merge" || op == "patch";
		}
	}
	return updates;
}


// The bytes the pending writes hold, per child that writes them, past which they are written: what bounds the
// prepared documents a RESTORE holds, and still a log entry's worth or more of batch commands per shard (a document
// holds a few times its serialized bytes). Each flush is a proposal of its own with a fixed cost: at 8 MiB a C-logs
// request of 1,000 documents takes two (docs/perf/memory-floor.md).
constexpr std::size_t PENDING_BYTES = 8 * COMMAND_ENTRY_BYTES;


}  // namespace


// The seam's failing prepare: an object whose `seams.fail_on_field` is a string fails with it as its message.
static void
fail_as_seamed(const MsgPack& body)
{
	const auto& field = DocIndexer::seams.fail_on_field;
	if (field.empty() || !body.is_map()) {
		return;
	}
	if (auto it = body.find(field); it != body.end() && it.value().is_string()) {
		THROW(ClientError, "{}", it.value().str_view());
	}
}


// The prepare of a plain `index` object against `schema`, in a chore: DatabaseHandler::prepare once its schema is
// fetched. `Schema::index` is CPU only here: no script (no call_script), and `seq` is never 0 (no lock_shard).
std::tuple<std::string, engine::Document, MsgPack>
prepare_plain(Schema& schema, DatabaseHandler& placement, MsgPack& body, std::size_t seq, std::pmr::memory_resource* resource)
{
	fail_as_seamed(body);
	const auto document_id = document_id_of(body);
	take_op_type(body);
	Data data;
	inject_data(data, body);
	auto prepared = engine::sync_wait(schema.index(body, document_id, placement, data, placement.mint_seq(seq), resource));
	finish_prepared(prepared, data, UNKNOWN_REVISION);
	return prepared;
}


thread_local Region::Lease* Region::lease_ = nullptr;


namespace {

// The released regions' blocks of Region::BLOCK bytes, taken before the heap. Never destroyed: a region may be
// released after static destruction begins. Under ASan a spare is poisoned, so a use after its region's release
// still reports.
struct RegionSpares {
	std::mutex mutex;
	std::vector<void*> blocks;
	std::atomic<std::size_t> bytes{0};
};

RegionSpares& region_spares() noexcept
{
	static auto* spares = new RegionSpares;
	return *spares;
}

#ifdef REGION_ASAN
void poison_spare(void* at, bool poisoned) noexcept
{
	if (poisoned) {
		__asan_poison_memory_region(at, Region::BLOCK);
	} else {
		__asan_unpoison_memory_region(at, Region::BLOCK);
	}
}
#else
void poison_spare(void*, bool) noexcept { }
#endif

}  // namespace


std::size_t
Region::spare_bytes() noexcept
{
	return region_spares().bytes.load(std::memory_order_relaxed);
}


Region::Lease::Lease(Region& region) noexcept : region_(region), outer_(lease_)
{
	lease_ = this;
}


Region::Lease::~Lease()
{
	assert(lease_ == this);   // released on the thread that took it, innermost first
	lease_ = outer_;
	if (end_ - at_ >= 64) {
		std::lock_guard lk(region_.mutex_);
		region_.tails_.emplace_back(at_, end_);
	}
}


void*
Region::block(std::size_t bytes)
{
	void* at = nullptr;
	if (bytes == BLOCK) {
		auto& spares = region_spares();
		std::lock_guard lk(spares.mutex);
		if (!spares.blocks.empty()) {
			at = spares.blocks.back();
			spares.blocks.pop_back();
			spares.bytes.fetch_sub(BLOCK, std::memory_order_relaxed);
			poison_spare(at, false);
		}
	}
	if (at == nullptr) {
		at = ::operator new(bytes);
		heap_blocks.fetch_add(1, std::memory_order_relaxed);
	}
	blocks_.emplace_back(at, bytes);
	taken_.fetch_add(bytes, std::memory_order_relaxed);
	const auto live = live_bytes.fetch_add(bytes, std::memory_order_relaxed) + bytes;
	for (auto peak = peak_bytes.load(std::memory_order_relaxed); live > peak && !peak_bytes.compare_exchange_weak(peak, live, std::memory_order_relaxed);) { }
	return at;
}


std::pair<char*, char*>
Region::take(std::size_t bytes)
{
	for (auto it = tails_.begin(); it != tails_.end(); ++it) {
		if (static_cast<std::size_t>(it->second - it->first) >= bytes) {
			const auto tail = *it;
			tails_.erase(it);
			return tail;
		}
	}
	auto* at = static_cast<char*>(block(BLOCK));
	return {at, at + BLOCK};
}


void*
Region::do_allocate(std::size_t bytes, std::size_t align)
{
	assert(!sealed_.load(std::memory_order_relaxed));   // nothing allocates in a region after its swap (L1.5)
	const auto bump = [bytes, align](std::pair<char*, char*>& span) -> void* {
		if (span.first == nullptr) {
			return nullptr;
		}
		auto* at = reinterpret_cast<char*>((reinterpret_cast<std::uintptr_t>(span.first) + align - 1) & ~(std::uintptr_t{align} - 1));
		if (at > span.second || static_cast<std::size_t>(span.second - at) < bytes) {
			return nullptr;
		}
		span.first = at + bytes;
		return at;
	};
	if (lease_ != nullptr && &lease_->region_ == this) {
		std::pair<char*, char*> span{lease_->at_, lease_->end_};
		auto* at = bump(span);
		if (at == nullptr) {
			std::lock_guard lk(mutex_);
			if (bytes + align > BLOCK) {
				return block(bytes);   // a block of its own; the lease keeps its tail
			}
			span = take(bytes + align);   // the tail it leaves is smaller than this allocation
			at = bump(span);
		}
		lease_->at_ = span.first;
		lease_->end_ = span.second;
		return at;
	}
	std::lock_guard lk(mutex_);
	if (auto* at = bump(shared_)) {
		return at;
	}
	if (bytes + align > BLOCK) {
		return block(bytes);
	}
	shared_ = take(bytes + align);
	return bump(shared_);
}


void
Region::release() noexcept
{
	std::lock_guard lk(mutex_);
	auto& spares = region_spares();
	std::unique_lock spares_lk(spares.mutex);
	const auto taken = taken_.load(std::memory_order_relaxed);
	const auto live = live_bytes.fetch_sub(taken, std::memory_order_relaxed) - taken;
	for (auto [at, bytes] : blocks_) {
		if (bytes == BLOCK && spares.bytes.load(std::memory_order_relaxed) + BLOCK <= live) {
			try {
				spares.blocks.push_back(at);
				spares.bytes.fetch_add(BLOCK, std::memory_order_relaxed);
				poison_spare(at, true);
				continue;
			} catch (const std::bad_alloc&) { }
		}
		::operator delete(at, bytes);
	}
	// No region holds what the spares exceed: they go back to the heap (none when no region is live).
	while (spares.bytes.load(std::memory_order_relaxed) > live) {
		poison_spare(spares.blocks.back(), false);
		::operator delete(spares.blocks.back(), BLOCK);
		spares.blocks.pop_back();
		spares.bytes.fetch_sub(BLOCK, std::memory_order_relaxed);
	}
	spares_lk.unlock();
	blocks_.clear();
	tails_.clear();
	shared_ = {nullptr, nullptr};
	taken_.store(0, std::memory_order_relaxed);
}


DocIndexer::~DocIndexer() = default;


task::task<void>
DocIndexer::index(std::vector<MsgPack>& batch)
{
	co_await take(batch, false);
}


task::task<void>
DocIndexer::take(std::vector<MsgPack>& batch, bool close)
{
	L_CALL("DocIndexer::take(<{} objects>, {})", batch.size(), close);

	// The handler the prepare chores place new ids with (read only while they run). On a reactor the writes run in
	// chores, one child per shard and at most `children` at once; the prepares take the pool's other workers but its
	// reserve, which flushes never take. With no reactor (the CLI) every write takes the serial path.
	DatabaseHandler placement(endpoints, db_handler.bound(), flags);
	placement.routed_shard = db_handler.routed_shard;
	auto* host = dynamic_cast<engine::AsioHost*>(engine::Host::current());
	const bool parallel = host != nullptr && &chores != &engine::inline_chores() && !seams.serial.load(std::memory_order_relaxed);
	const std::size_t n_shards = endpoints.size();
	std::size_t threads = 1;
	if (auto manager = XapiandManager::manager(); manager && manager->database_pool) {
		threads = manager->database_pool->work_pool().threads();
	}
	const std::size_t workers = threads > 1 ? threads - 1 : 1;
	const std::size_t children = parallel ? std::min(n_shards, std::max<std::size_t>(1, workers / 2)) : 0;
	const std::size_t width = workers > children ? workers - children : 1;

	std::vector<Admitted> run;   // the plain objects since the last barrier, in input order

	// Admits the stream's next object (offset, limit): its result's index, or none.
	const auto admit = [this](const MsgPack& obj) -> std::optional<std::size_t> {
		if (!obj.is_map()) {
			L_ERR("Indexing object has an unsupported type: {}", enum_name(obj.get_type()));
			return std::nullopt;
		}
		if (first) {
			--first;
			return std::nullopt;
		}
		if (!maxitems) {
			return std::nullopt;
		}
		--maxitems;
		const auto idx = _idx++;
		++_total;
		if (_at.size() <= idx) {
			_at.resize(idx + 1);
		}
		return idx;
	};

	// Records object `idx`'s result, the bytes `pack` writes: each value packed as the MsgPack it stands for.
	const auto put = [this](std::size_t idx, auto&& pack) {
		const auto offset = _packed.size();
		StringStream stream{_packed};
		StringPacker pk(stream);
		pack(pk);
		_at[idx] = {offset, _packed.size() - offset};
	};

	// Records an object's failure: its status, its status's name and the error.
	const auto put_error = [this, &put](std::size_t idx, const http_errors_t& errors) {
		if (errors.error_code >= 500) {
			_unwritten_status = std::max(_unwritten_status, static_cast<unsigned>(errors.error_code));
		}
		put(idx, [&](StringPacker& pk) {
			pk.pack_map(3);
			pack_str(pk, RESPONSE_STATUS);
			pk.pack(msgpack::object(static_cast<unsigned>(errors.error_code)));
			pack_str(pk, RESPONSE_TYPE);
			pack_str(pk, http_status_str(errors.error_code));
			pack_str(pk, RESPONSE_MESSAGE);
			pack_str(pk, errors.error);
		});
	};

	// Prepares an object on the loop, reading the stored document as its prepare needs.
	const auto prepare_inline = [this](Admitted& one) -> task::task<void> {
		one.fail(nullptr);   // a chore's failure in an earlier round is not this prepare's
		one.prepared.reset();
		try {
			fail_as_seamed(*one.obj);
			one.prepared.emplace(co_await db_handler.prepare_document(*one.obj, one.idx + 1));
		} catch (...) {
			one.fail(std::current_exception());
		}
	};

	// Records a write's outcome, `error` or `info` (its docid in the multi-db): the object's result.
	const auto record = [this, &put, &put_error](Admitted& one, std::exception_ptr error, engine::WriteResult info) -> task::task<void> {
		auto& term_id = std::get<0>(*one.prepared);
		auto& data_obj = std::get<2>(*one.prepared);
		const MsgPack* id = nullptr;   // the object's own id, or `unserialized`
		std::optional<MsgPack> unserialized;
		auto index_errors = co_await co_catch_http_errors([&]() -> task::task<void> {
			if (error) {
				std::rethrow_exception(error);
			}
			if (term_id == NEW_NUMERIC_KEY) {
				unserialized = co_await db_handler.unserialize_term_id(info.term);
				id = &*unserialized;
			} else {
				auto it_id = data_obj.find(ID_FIELD_NAME);
				if (it_id == data_obj.end()) {
					unserialized = co_await db_handler.unserialize_term_id(info.term);
					id = &*unserialized;
				} else {
					id = &it_id.value();
				}
			}
			++_indexed;
		});
		if (index_errors.error_code != HTTP_STATUS_OK) {
			put_error(one.idx, index_errors);
			co_return;
		}
		put(one.idx, [&](StringPacker& pk) {
			const bool applied = info.version != 0;   // an ack=none write answers before it applies: no version or docid
			pk.pack_map(echo && applied ? (comments ? 4 : 2) : 1);
			pack_str(pk, ID_FIELD_NAME);
			pk.pack(msgpack::object(*id));
			if (echo && applied) {
				pack_str(pk, VERSION_FIELD_NAME);
				pk.pack(msgpack::object(info.version));
				if (comments) {
					pack_str(pk, RESPONSE_xDOCID);
					pk.pack(msgpack::object(info.did));
					size_t n_shards = endpoints.size();
					size_t shard_num = (info.did - 1) % n_shards;
					pack_str(pk, RESPONSE_xSHARD);
					pk.pack(msgpack::object(shard_num + 1));
				}
			}
		});
	};

	// Records an object's prepare and applies its document in the shard's turn (the serial path): the object's result.
	const auto apply = [this, &record, &put, &put_error](Admitted& one) -> task::task<void> {
		++_processed;
		if (one.error) {
			put_error(one.idx, catch_http_errors([&] {
				if (one.error) {
					std::rethrow_exception(one.error);
				}
				return 0;
			}));
			co_return;
		}
		++_prepared;

		auto& term_id = std::get<0>(*one.prepared);
		auto& doc = std::get<1>(*one.prepared);
		auto& data_obj = std::get<2>(*one.prepared);
		if (!term_id.empty()) {
			std::exception_ptr error;
			engine::WriteResult info;
			try {
				info = co_await db_handler.replace_document_term(term_id, std::move(doc), false, false, nullptr, one.id_floor);
			} catch (...) {
				error = std::current_exception();
			}
			co_await record(one, error, info);
			co_return;
		}
		put(one.idx, [&](StringPacker& pk) {
			pk.pack(msgpack::object(data_obj));   // undefined when the object left nothing
		});
	};

	// An object per slice at most: the request gives its reactor back when its slice is spent.
	const auto checkpoint = [this]() -> task::task<void> {
		if (db_handler.budget != nullptr) {
			co_await db_handler.budget->checkpoint();
		}
	};

	const auto apply_serial = [&](std::vector<Admitted>& objs, std::size_t from, std::size_t to) -> task::task<void> {
		for (auto i = from; i < to; ++i) {
			co_await apply(objs[i]);
			co_await checkpoint();
		}
	};

	// The writes of [from, to), none a new numeric id of a sharded index, in their shards' turns (fix (c),
	// docs/perf/x7-loop-stalls.md): placed first, then one sub-run per shard in input order, written in chores by
	// at most `children` child tasks, each holding one turn at a time.
	const auto apply_shards = [&](std::vector<Admitted>& objs, std::size_t from, std::size_t to) -> task::task<void> {
		// Placement, by find_docid_term's rules: each term is read in the shard its id routes to, then in the others
		// while not found; a shard's read retries and reopens, and a shard that is not available fails only the terms
		// no other shard holds. A term whose pin or read failed otherwise (busy, corrupt) takes the serial path after
		// the join: each its own turn.
		std::vector<std::string> terms;
		std::unordered_map<std::string, std::size_t> term_at;
		for (auto j = from; j < to; ++j) {
			auto& one = objs[j];
			if (const auto& term = one.term(); !one.error && !term.empty()) {
				if (term_at.emplace(term, terms.size()).second) {
					terms.push_back(term);
				}
			}
		}
		std::vector<std::pair<std::size_t, engine::docid>> found(terms.size(), {0, 0});   // shard + 1, its docid
		std::vector<std::exception_ptr> failed(terms.size());
		std::vector<bool> serial(terms.size(), false);
		if (n_shards > 1) {
			std::exception_ptr unavailable;
			bool missing = false;   // the lookup met a missing index: the rest are placed afresh, as the serial path
			// Each shard is asked first for the ids routed to it, then, in a second pass, for the ids not found yet; a
			// routed index (held) places every id in its shard, so it has no second pass.
			const std::size_t passes = db_handler.routed_shard ? 1 : 2;
			for (std::size_t step = 0; step < passes * n_shards && !missing; ++step) {
				const std::size_t shard = step % n_shards;
				const bool routed = step < n_shards;
				std::vector<std::string> ask;
				std::vector<std::size_t> ask_at;
				for (std::size_t k = 0; k < terms.size(); ++k) {
					if (found[k].first == 0 && !failed[k] && !serial[k] && (id_shard(terms[k], n_shards) == shard) == routed) {
						ask.push_back(terms[k]);
						ask_at.push_back(k);
					}
				}
				if (ask.empty()) {
					continue;
				}
				try {
					lock_shard lk_shard(endpoints[shard], flags, db_handler.turn_token(), db_handler.bound());
					co_await lk_shard.pin();
					DatabaseHandler::key_reads.fetch_add(ask.size(), std::memory_order_relaxed);
					for (int t = DB_RETRIES; t >= 0; --t) {
						try {
							if (std::size_t busy = shard + 1; seams.busy_placement_shard.compare_exchange_strong(busy, 0)) {
								throw engine::Error(engine::errc::busy, "Test seam: a placement read times out busy");
							}
							const auto dids = co_await lk_shard->written_keys(ask);
							for (std::size_t m = 0; m < dids.size(); ++m) {
								if (dids[m] != 0) {
									found[ask_at[m]] = {shard + 1, dids[m]};
								}
							}
							break;
						} catch (const engine::Error& error) {
							if (error.kind == engine::errc::not_available) {
								unavailable = std::current_exception();
								break;
							}
							lk_shard->retry_read(error, t);
						}
						try {
							co_await lk_shard->reopen();
						} catch (const engine::Error& error) {
							if (error.kind != engine::errc::not_available) {
								throw;
							}
							unavailable = std::current_exception();
							break;
						}
					}
				} catch (const engine::Error& error) {
					if (!engine::is_missing(error.kind)) {
						for (auto k : ask_at) {
							serial[k] = true;
						}
					} else {
						missing = true;
					}
				} catch (...) {
					for (auto k : ask_at) {
						serial[k] = true;
					}
				}
			}
			if (unavailable && !missing) {
				for (std::size_t k = 0; k < terms.size(); ++k) {
					if (found[k].first == 0 && !serial[k]) {
						failed[k] = unavailable;
					}
				}
			}
		}

		// One sub-run per shard, in input order; `slot[j - from]` is an object's write (shard, position), if any.
		std::vector<std::vector<SliceWrite>> subruns(n_shards);
		std::vector<std::pair<std::size_t, std::size_t>> slot(to - from, {n_shards, 0});
		std::vector<std::exception_ptr> placement_error(to - from);
		std::vector<bool> placement_serial(to - from, false);
		std::vector<std::unordered_set<std::string>> seen(n_shards);
		for (auto j = from; j < to; ++j) {
			auto& one = objs[j];
			const auto& term = one.term();
			if (one.error || term.empty()) {
				continue;
			}
			const auto k = term_at[term];
			if (failed[k]) {
				placement_error[j - from] = failed[k];
				continue;
			}
			if (serial[k]) {
				placement_serial[j - from] = true;
				continue;
			}
			SliceWrite write;
			write.idx = j;
			write.term = term;
			std::size_t shard = 0;
			if (found[k].first != 0) {
				shard = found[k].first - 1;
				write.shard_did = found[k].second;
				write.doc = std::move(std::get<1>(*one.prepared));
			} else {
				write.doc = std::move(std::get<1>(*one.prepared));
				if (term == NEW_NUMERIC_KEY) {   // of an index of one shard: the others' take the serial path
					write.placement = {0, 1, one.id_floor};
				} else if (n_shards > 1) {
					// A new one goes to the shard its id's bucket names.
					shard = id_shard(term, n_shards);
					write.placement = {shard, n_shards, 0};
				}
			}
			if (!seen[shard].insert(term).second) {
				stats.repeated_in_subrun.fetch_add(1, std::memory_order_relaxed);
			}
			slot[j - from] = {shard, subruns[shard].size()};
			subruns[shard].push_back(std::move(write));
		}

		if (seams.after_placement) {
			co_await seams.after_placement(db_handler);
		}

		std::vector<std::size_t> order;
		for (std::size_t shard = 0; shard < n_shards; ++shard) {
			if (!subruns[shard].empty()) {
				order.push_back(shard);
			}
		}
		std::size_t next = 0;
		std::size_t active = 0;
		const auto child = [&]() -> task::task<void> {
			while (next < order.size()) {
				const auto shard = order[next++];
				auto& writes = subruns[shard];
				std::unordered_set<std::string> missed;
				std::size_t at = 0;
				while (at < writes.size()) {
					bool counted_in = false;
					try {
						lock_shard lk_shard(endpoints[shard], flags, db_handler.turn_token(), db_handler.bound());
						co_await lk_shard.pin();
						counted_in = true;
						++active;
						if (active > stats.peak_children.load(std::memory_order_relaxed)) {
							stats.peak_children.store(active, std::memory_order_relaxed);
						}
						co_await lk_shard->apply_slice(chores, writes, at, PREPARE_SLICE, missed);
						if (seams.after_slice) {
							co_await seams.after_slice(db_handler, writes[at - 1].term, writes[at - 1].missed);
						}
						--active;
						counted_in = false;
					} catch (...) {
						if (counted_in) {
							--active;
						}
						// A pin, turn or slice that fails before its next write fails that write alone; the rest retry.
						const auto error = std::current_exception();
						const std::size_t failed_writes = 1;
						if (at >= writes.size()) {
							if (!writes.back().error) {
								writes.back().error = error;   // the slice's completion failed after its last write
							}
						}
						for (const auto stop = std::min(writes.size(), at + failed_writes); at < stop; ++at) {
							writes[at].error = error;
						}
					}
				}
			}
		};
		std::vector<task::task<void>> kids;
		const auto n_kids = std::min(children, order.size());
		kids.reserve(n_kids);
		for (std::size_t c = 0; c < n_kids; ++c) {
			kids.push_back(engine::counted(*host, child()));   // each child a task of its own: one turn at a time
		}
		co_await task::when_all(std::move(kids));

		// Results in input order; a write missed since placement, and every later write of its term (the design
		// review's B1), and every write of a term whose placement failed, take the serial path after them, in input order.
		std::vector<std::size_t> deferred;
		for (auto j = from; j < to; ++j) {
			auto& one = objs[j];
			const auto [w_shard, w_pos] = slot[j - from];
			if (placement_error[j - from]) {
				++_processed;
				++_prepared;
				co_await record(one, placement_error[j - from], {});
			} else if (placement_serial[j - from]) {
				deferred.push_back(j);
				continue;
			} else if (w_shard == n_shards) {
				co_await apply(one);   // a failed prepare, or an object with nothing to write
			} else if (auto& write = subruns[w_shard][w_pos]; write.missed) {
				std::get<1>(*one.prepared) = std::move(write.doc);
				deferred.push_back(j);
				continue;
			} else {
				++_processed;
				++_prepared;
				auto info = write.info;
				if (info.did != 0) {   // none before an ack=none write applies
					info.did = (info.did - 1) * n_shards + w_shard + 1;  // unshard number and shard docid to docid in multi-db
				}
				co_await record(one, write.error, info);
			}
			co_await checkpoint();
		}
		for (auto j : deferred) {
			stats.deferred.fetch_add(1, std::memory_order_relaxed);
			co_await apply(objs[j]);
			co_await checkpoint();
		}
	};

	// The writes of [from, to): in parallel by shard on a reactor, split at each new numeric id of a sharded index
	// (its shard is its id's bucket's above every counter, which the earlier writes raise), which takes the serial
	// path after a join. A new numeric id goes above every explicit numeric id after it in the range, whose objects
	// are not written yet, and above `later`: the ids of the objects after the range the indexer holds.
	const auto apply_range = [&](std::vector<Admitted>& objs, std::size_t from, std::size_t to, std::uint64_t later) -> task::task<void> {
		for (auto j = to; j-- > from;) {
			auto& one = objs[j];
			if (const auto& term = one.term(); !one.error && !term.empty()) {
				if (term == NEW_NUMERIC_KEY) {
					one.id_floor = later;
				} else {
					later = std::max(later, numeric_id(term));
				}
			}
		}
		if (!parallel) {
			co_await apply_serial(objs, from, to);
			co_return;
		}
		stats.children.store(children, std::memory_order_relaxed);
		if (to - from > stats.largest_range.load(std::memory_order_relaxed)) {
			stats.largest_range.store(to - from, std::memory_order_relaxed);
		}
		const auto new_numeric = [&](std::size_t j) {
			return n_shards > 1 && !objs[j].error && objs[j].term() == NEW_NUMERIC_KEY;
		};
		auto i = from;
		while (i < to) {
			auto end = i;
			while (end < to && !new_numeric(end)) {
				++end;
			}
			if (end > i) {
				co_await apply_shards(objs, i, end);
			}
			if (end < to) {
				stats.serial_after_join.fetch_add(1, std::memory_order_relaxed);
				co_await apply_serial(objs, end, end + 1);
				++end;
			}
			i = end;
		}
	};

	// Writes the pending updates, in input order, as the run's writes are: batch commands by shard. Their objects are
	// freed in a chore, as the run's are. Their new numeric ids go above `later`, the largest explicit numeric id of
	// the objects after them that the indexer holds.
	const auto apply_pending = [&](std::uint64_t later = 0) -> task::task<void> {
		if (_pending.empty() && _region->taken() == 0) {
			co_return;
		}
		// L1.1: the region rotates with the pending set, before the first co_await; it is released after them.
#ifndef NDEBUG
		for (const auto& one : run) {   // L1: a live document of the region is a pending one
			assert(!one.prepared || std::get<1>(*one.prepared).moved_from() || std::get<1>(*one.prepared).resource() != _region.get());
		}
#endif
		if (seams.at_swap) {
			seams.at_swap(*this);
		}
		// The region is taken first, so it outlives its documents on every exit, an unwind included (N12).
		auto region = std::exchange(_region, std::make_unique<Region>());
		auto objs = std::exchange(_pending, {});
		const auto swapped = region->taken();
		region->seal();
#ifndef NDEBUG
		for (auto& one : objs) {   // D3.3: the apply never writes a pended document; its mutators assert it
			if (one.prepared && !std::get<1>(*one.prepared).moved_from()) {
				std::get<1>(*one.prepared).seal();
			}
		}
#endif
		_region_charged = 0;
		_pending_terms.clear();
		_pending_bytes = 0;
		std::exception_ptr failed;
		try {
			if (!objs.empty()) {
				co_await apply_range(objs, 0, objs.size(), later);
			}
		} catch (...) {
			failed = std::current_exception();
		}
		co_await chores.run(engine::ChoreClass::flush, [&objs, &region, swapped] {
			objs.clear();
			const auto grown = region->taken() - swapped;   // none: the apply never writes its documents (D3.3, L1.5)
			for (auto seen = stats.largest_apply_growth.load(std::memory_order_relaxed); grown > seen && !stats.largest_apply_growth.compare_exchange_weak(seen, grown, std::memory_order_relaxed);) { }
			region.reset();
		});
		if (failed) {
			std::rethrow_exception(failed);
		}
	};

	// An object joins the pending writes, its parsed body left in `one`; true when they reached their bound. It is
	// charged what it holds outside the region (D3, Limits): itself, its key, its prepared body's and its schema's
	// first zone chunk, and its document when that is not in the region, whose growth `pend_range` charges.
	const auto bound_seam = seams.pending_bytes.load(std::memory_order_relaxed);
	const auto pending_bound = bound_seam != 0 ? bound_seam : PENDING_BYTES * std::max<std::size_t>(1, children);
	const auto pend = [this, pending_bound](Admitted& one) {
		const auto& term = one.term();
		_pending_bytes += sizeof(Admitted) + engine::Document::heap_bytes(term) + MSGPACK_ZONE_CHUNK_SIZE * ((one.prepared ? 1 : 0) + (one.changed ? 1 : 0)) + one.error_bytes;
		if (one.prepared) {
			// L1.5: a document is the current region's or the heap's.
			assert(std::get<1>(*one.prepared).resource() == _region.get() || std::get<1>(*one.prepared).resource() == std::pmr::get_default_resource());
			if (const auto& doc = std::get<1>(*one.prepared); doc.resource() != _region.get()) {
				_pending_bytes += doc.held_bytes();
			}
		}
		if (!one.error && !term.empty()) {
			const auto& doc = std::get<1>(*one.prepared);
			// The key's view is the native object's (it stays in place) or the constant's, never the term's.
			const auto key = static_cast<const engine::strata::StrataDocument&>(doc.native()).key();
			assert(key == term || term == NEW_NUMERIC_KEY);
			_pending_terms.insert(term == NEW_NUMERIC_KEY ? NEW_NUMERIC_KEY : key);
		}
		_pending.push_back(Admitted{one.idx, std::nullopt, std::move(one.prepared), one.error, std::move(one.changed), one.offers, 0, one.error_bytes});
		return _pending_bytes >= pending_bound;
	};

	// The numeric id an object names, read before its prepare as `merge_key` reads its key: 0 for none or another
	// type, or one the schema cannot read (its prepare fails it).
	const auto named_id = [this](const MsgPack& obj) -> task::task<std::uint64_t> {
		std::uint64_t id = 0;
		if (obj.is_map()) {
			if (const auto document_id = document_id_of(obj); has_document_id(document_id)) {
				try {
					id = numeric_id(co_await db_handler.get_prefixed_term_id(document_id));
				} catch (...) {
					id = 0;
				}
			}
		}
		co_return id;
	};

	// A round of the run (the design's Rounds): chores pull its objects in input order from `next`, each against a
	// Schema of its own over `snapshot`, until a slice is spent or an object changes the schema.
	struct Round {
		std::shared_ptr<const MsgPack> snapshot;
		std::string origin;
		std::atomic<std::size_t> next{0};
		std::atomic<std::size_t> changed{0};   // the first object whose prepare changed the schema
		std::atomic<std::size_t> free_next{0};   // the objects pended before the round, whose parsed bodies its
		std::size_t free_to = 0;                 // chores free in [free_next, free_to)
	};

	// Starts a round at `from` on the current schema; false when the schema has a script, whose objects all read
	// the stored document, or cannot be read: each object's own prepare then reads it, and its failure is the result.
	const auto fetch = [&](Round& round, std::size_t from) -> task::task<bool> {
		std::shared_ptr<Schema> schema;
		try {
			schema = co_await db_handler.get_schema();
		} catch (...) {
			co_return false;
		}
		if (!schema->get_data_script().is_undefined()) {
			co_return false;
		}
		round.snapshot = schema->get_const_schema();
		round.origin = std::string(schema->get_origin());
		round.next = from;
		round.changed = run.size();
		co_return true;
	};

	// The round's chores. They touch nothing loop-bound, so they overlap the apply of the objects before them.
	const auto pull_round = [&](Round& round) -> task::task<void> {
		auto* region = _region.get();   // L1.2: no swap runs during a round
		const auto pull = [&] {
			Region::Lease lease(*region);
			std::size_t freed = 0;
			for (auto k = round.free_next.fetch_add(1, std::memory_order_relaxed); k < round.free_to; k = round.free_next.fetch_add(1, std::memory_order_relaxed)) {
				run[k].obj.reset();
				++freed;
			}
			stats.freed_in_rounds.fetch_add(freed, std::memory_order_relaxed);
			Schema own(round.snapshot, nullptr, round.origin);
			const auto until = std::chrono::steady_clock::now() + PREPARE_SLICE;
			const auto count = seams.objects_per_prepare.load(std::memory_order_relaxed);   // a test's fixed range
			std::size_t taken = 0;
			for (;;) {
				const auto j = round.next.fetch_add(1, std::memory_order_relaxed);
				if (j >= run.size() || j > round.changed.load(std::memory_order_relaxed)) {
					return;
				}
				auto& one = run[j];
				one.fail(nullptr);
				one.prepared.reset();
				try {
					one.prepared.emplace(prepare_plain(own, placement, *one.obj, one.idx + 1, region));
				} catch (...) {
					one.fail(std::current_exception());
				}
				one.changed = own.get_modified_schema();
				if (one.changed) {
					auto seen = round.changed.load(std::memory_order_relaxed);
					while (j < seen && !round.changed.compare_exchange_weak(seen, j, std::memory_order_relaxed)) { }
					return;
				}
				if (count != 0 ? ++taken >= count : std::chrono::steady_clock::now() >= until) {
					return;
				}
			}
		};
		std::vector<task::task<void>> pulls;
		if (width > stats.widest_round.load(std::memory_order_relaxed)) {
			stats.widest_round.store(width, std::memory_order_relaxed);
		}
		pulls.reserve(width);
		for (std::size_t w = 0; w < width; ++w) {
			pulls.push_back(chores.run(engine::ChoreClass::flush, pull));
		}
		co_await task::when_all(std::move(pulls));
	};

	// Accepts the round's objects up to its first schema change and offers that change, with no apply in flight (a
	// task holds one turn at most): changes commit in input order, and every later object is prepared again in the
	// next round, on the new schema. Returns the end of the accepted objects.
	const auto accept = [&](Round& round) -> task::task<std::size_t> {
		auto stop = std::min(round.next.load(), run.size());
		const auto first_change = round.changed.load();
		if (first_change < stop) {
			stop = first_change + 1;
			auto& one = run[first_change];
			bool offered = false;
			try {
				offered = co_await offer_schema(&db_handler, round.snapshot, one.changed);
			} catch (...) {
				one.fail(std::current_exception());   // the schema's write failure is this object's result
				offered = true;
			}
			if (!offered) {
				if (++one.offers <= SCHEMA_RETRIES) {
					stop = first_change;   // prepared again, on the schema that came first
				} else {
					try {
						THROW(Error, "Cannot update schema while preparing: Too many retries");
					} catch (...) {
						one.fail(std::current_exception());
					}
				}
			}
		}
		co_return stop;
	};

	// Prepares the run, in input order, into the pending writes; a round's chores overlap the writes its pending
	// bound starts. A schema's script reads each object's stored document: those objects are written one by one.
	const auto apply_run = [&]() -> task::task<void> {
		const auto pend_range = [&](std::size_t from, std::size_t to) {
			const auto taken = _region->taken();   // the region's growth since its last charge (Limits)
			if (taken - _region_charged > stats.largest_round.load(std::memory_order_relaxed)) {
				stats.largest_round.store(taken - _region_charged, std::memory_order_relaxed);
			}
			_pending_bytes += taken - _region_charged;
			_region_charged = taken;
			bool full = _pending_bytes >= pending_bound;
			for (auto j = from; j < to; ++j) {
				full = pend(run[j]) || full;
			}
			return full;
		};
		Round round;
		std::size_t at = 0;
		std::size_t stop = 0;
		bool plain = !run.empty();
		if (plain) {
			plain = co_await fetch(round, 0);
		}
		// L1.3: the objects past `stop` a chore prepared go while their region is the current one.
		const auto drop_stragglers = [&](Round& round) {
			std::size_t dropped = 0;
			for (auto j = stop, end = std::min(round.next.load(), run.size()); j < end; ++j) {
				dropped += run[j].prepared ? 1 : 0;
				run[j].prepared.reset();
			}
			stats.stragglers.fetch_add(dropped, std::memory_order_relaxed);
		};
		if (plain) {
			co_await pull_round(round);
			stop = co_await accept(round);
			drop_stragglers(round);
		}
		while (plain && stop < run.size()) {
			plain = co_await fetch(round, stop);   // the schema the accepted objects left
			if (!plain) {
				break;
			}
			const bool full = pend_range(at, stop);
			round.free_next = at;   // a whole body chunk can be one run: its pending objects' bodies go now
			round.free_to = stop;
			if (full) {
				co_await task::when_all(apply_pending(), pull_round(round));
			} else {
				co_await pull_round(round);
			}
			at = stop;
			stop = co_await accept(round);
			drop_stragglers(round);
		}
		// Under a schema's script the rest of the run is written one by one: `later[k]` is the largest explicit numeric
		// id of run[stop + k] on, which each new numeric id written before them goes above.
		std::vector<std::uint64_t> later;
		if (stop < run.size()) {
			later.assign(run.size() - stop + 1, 0);
			for (auto j = run.size(); j-- > stop;) {
				const auto id = co_await named_id(*run[j].obj);
				later[j - stop] = std::max(later[j - stop + 1], id);
			}
		}
		if (pend_range(at, stop) || stop < run.size()) {
			co_await apply_pending(later.empty() ? 0 : later[0]);
		}
		for (at = stop; at < run.size(); ++at) {   // the schema's script reads each object's stored document
			co_await prepare_inline(run[at]);
			run[at].id_floor = later[at - stop + 1];
			co_await apply(run[at]);
			co_await checkpoint();
		}
		// The run's objects are freed in a chore: each is a tree of MsgPack bodies and zones, thousands per batch.
		if (!run.empty()) {
			co_await chores.run(engine::ChoreClass::flush, [&run] { run.clear(); });
		}
	};

	// The key an update of an id writes, read before its prepare: none for any other object that reads the stored
	// document, which waits for every earlier write.
	const auto merge_key = [this](const MsgPack& obj) -> task::task<std::string> {
		std::string key;
		if (merges_stored(obj)) {
			if (const auto document_id = document_id_of(obj); has_document_id(document_id)) {
				try {
					key = co_await db_handler.get_prefixed_term_id(document_id);
				} catch (...) {
					key.clear();   // an id the schema cannot read: its prepare fails it
				}
			}
		}
		co_return key;
	};

	const auto take_one = [&](MsgPack&& obj) -> task::task<void> {
		if (!reads_stored(obj)) {
			if (auto idx = admit(obj)) {
				run.push_back(Admitted{*idx, std::move(obj), {}, {}, {}});
			}
			co_return;
		}
		co_await apply_run();   // D1: the earlier plain objects are prepared, in input order, before its read
		auto idx = admit(obj);
		if (!idx) {
			co_return;
		}
		Admitted one{*idx, std::move(obj), {}, {}, {}};
		const auto key = co_await merge_key(*one.obj);
		// Its read sees every earlier write of its id: a new id's document (no key yet) could be it too.
		if (const bool new_pending = _pending_terms.contains(NEW_NUMERIC_KEY); key.empty() || _pending_terms.contains(key) || new_pending) {
			// The pending new ids go above the id it names, but an update's (it applies to what the id names then).
			const auto later = new_pending && !updates_an_id(*one.obj) ? co_await named_id(*one.obj) : 0;
			co_await apply_pending(later);
		}
		co_await prepare_inline(one);
		const auto& term = one.term();
		if (!one.error && !term.empty() && term == key) {
			// An update joins the pending writes. Its term is the key read before its prepare: a pending write set
			// the schema's id type, so the two can differ only with nothing pending.
			if (pend(one)) {
				co_await apply_pending();
			}
			co_return;
		}
		if (!one.error && !term.empty()) {
			co_await apply_pending();
		}
		co_await apply(one);
		co_await checkpoint();
	};

	for (auto& obj : batch) {
		if (obj.is_array()) {
			for (auto& o : obj) {
				co_await take_one(std::move(o));
				co_await checkpoint();
			}
		} else {
			co_await take_one(std::move(obj));
			co_await checkpoint();
		}
	}
	if (db_handler.budget != nullptr) {
		db_handler.budget->rearm_light(STREAM_SLICES);   // the takes' slices are not the apply's: it starts light
	}
	co_await apply_run();   // the batch's last run is prepared before the next batch's objects
	if (close) {
		co_await apply_pending();
	}
}


size_t
DocIndexer::pending() const noexcept
{
	return _pending.size();
}


size_t
DocIndexer::pending_held_bytes() const noexcept
{
	return _pending_bytes;
}


void
DocIndexer::for_each_pending(const std::function<void(const PendingView&)>& fn) const
{
	for (const auto& one : _pending) {
		fn(PendingView{one.term(), one.prepared ? &std::get<1>(*one.prepared) : nullptr, one.prepared.has_value(), one.changed != nullptr, one.error_bytes});
	}
}


size_t
DocIndexer::admitted_size() noexcept
{
	return sizeof(Admitted);
}


size_t
DocIndexer::pending_bodies() const noexcept
{
	return static_cast<size_t>(std::count_if(_pending.begin(), _pending.end(), [](const Admitted& one) { return one.obj.has_value(); }));
}


MsgPack
DocIndexer::results() const
{
	std::string packed;
	packed.reserve(5 + _packed.size() + _at.size());
	StringStream stream{packed};
	StringPacker pk(stream);
	pk.pack_array(static_cast<uint32_t>(_at.size()));
	for (const auto& [offset, size] : _at) {
		if (size == 0) {
			pk.pack_map(0);
		} else {
			packed.append(_packed, offset, size);
		}
	}
	return MsgPack::unserialize(packed);
}


task::task<void>
DocIndexer::commit()
{
	L_CALL("DocIndexer::commit()");

	if (!_pending.empty()) {
		std::vector<MsgPack> none;
		co_await take(none, true);
	}
	// With the autocommit on, each write's finish scheduled it: an acknowledged write is durable in the log.
	if (_indexed != 0 && has_db_disable_autocommit(flags)) {
		DatabaseHandler committer(endpoints, db_handler.bound(), flags);
		committer.routed_shard = db_handler.routed_shard;
		co_await committer.commit();
	}
}


/*
 *  ____                                        _
 * |  _ \  ___   ___ _   _ _ __ ___   ___ _ __ | |_
 * | | | |/ _ \ / __| | | | '_ ` _ \ / _ \ '_ \| __|
 * | |_| | (_) | (__| |_| | | | | | |  __/ | | | |_
 * |____/ \___/ \___|\__,_|_| |_| |_|\___|_| |_|\__|
 *
 */

Document::Document()
	: did(0),
	  db_handler(nullptr) { }


Document::Document(engine::hitid did_, DatabaseHandler* db_handler_)
	: did(did_),
	  db_handler(db_handler_) { }


engine::docid
Document::get_docid()
{
	if (did > std::numeric_limits<engine::docid>::max()) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}
	return static_cast<engine::docid>(did);
}


task::task<std::string>
Document::serialize()
{
	L_CALL("Document::serialize()");

	std::string serialized;

	if (db_handler == nullptr) {
		co_return serialized;
	}

	if (did == 0u) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}

	int flags = db_handler->flags;
	auto& endpoints = db_handler->endpoints;
	assert(!endpoints.empty());
	size_t n_shards = endpoints.size();
	const auto where = split_hit_id(did, n_shards);
	const size_t shard_num = where.shard;
	const engine::docid shard_did = where.did;
	auto& endpoint = endpoints[shard_num];

	lock_shard lk_shard(endpoint, flags, db_handler->turn_token(), db_handler->bound());
	co_await lk_shard.pin();

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			auto doc = co_await lk_shard->get_view(shard_did);
			serialized = doc->serialize();
			break;
		} catch (const engine::Error& error) {
			lk_shard->retry_read(error, t);
		}
		co_await lk_shard->reopen();
	}

	co_return serialized;
}


task::task<std::string>
Document::get_value(engine::valueno slot)
{
	L_CALL("Document::get_value({})", slot);

	std::string value;

	if (db_handler == nullptr) {
		co_return value;
	}

	if (did == 0u) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}

	int flags = db_handler->flags;
	auto& endpoints = db_handler->endpoints;
	assert(!endpoints.empty());
	size_t n_shards = endpoints.size();
	const auto where = split_hit_id(did, n_shards);
	const size_t shard_num = where.shard;
	const engine::docid shard_did = where.did;
	auto& endpoint = endpoints[shard_num];

	lock_shard lk_shard(endpoint, flags, db_handler->turn_token(), db_handler->bound());
	co_await lk_shard.pin();

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			auto doc = co_await lk_shard->get_view(shard_did);
			value = doc->value(slot);
			break;
		} catch (const engine::Error& error) {
			lk_shard->retry_read(error, t);
		}
		co_await lk_shard->reopen();
	}

	co_return value;
}


task::task<std::string>
Document::get_data()
{
	L_CALL("Document::get_data()");

	std::string data;

	if (db_handler == nullptr) {
		co_return data;
	}

	if (did == 0u) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}

	int flags = db_handler->flags;
	auto& endpoints = db_handler->endpoints;
	assert(!endpoints.empty());
	size_t n_shards = endpoints.size();
	const auto where = split_hit_id(did, n_shards);
	const size_t shard_num = where.shard;
	const engine::docid shard_did = where.did;
	auto& endpoint = endpoints[shard_num];

	lock_shard lk_shard(endpoint, flags, db_handler->turn_token(), db_handler->bound());
	co_await lk_shard.pin();

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			auto doc = co_await lk_shard->get_view(shard_did);
			data = doc->data();
			break;
		} catch (const engine::Error& error) {
			lk_shard->retry_read(error, t);
		}
		co_await lk_shard->reopen();
	}

	co_return data;
}


task::task<bool>
Document::validate()
{
	L_CALL("Document::validate()");

	if (db_handler == nullptr) {
		co_return false;
	}

	if (did == 0u) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}

	int flags = db_handler->flags;
	auto& endpoints = db_handler->endpoints;
	assert(!endpoints.empty());
	size_t n_shards = endpoints.size();
	const auto where = split_hit_id(did, n_shards);
	const size_t shard_num = where.shard;
	const engine::docid shard_did = where.did;
	auto& endpoint = endpoints[shard_num];

	lock_shard lk_shard(endpoint, flags, db_handler->turn_token(), db_handler->bound());
	co_await lk_shard.pin();

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			co_await lk_shard->get_view(shard_did);
			break;
		} catch (const engine::Error& error) {
			lk_shard->retry_read(error, t);
		}
		co_await lk_shard->reopen();
	}

	co_return true;
}


task::task<MsgPack>
Document::get_values()
{
	L_CALL("get_values()");

	MsgPack values;

	if (db_handler == nullptr) {
		co_return values;
	}

	if (did == 0u) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}

	int flags = db_handler->flags;
	auto& endpoints = db_handler->endpoints;
	assert(!endpoints.empty());
	size_t n_shards = endpoints.size();
	const auto where = split_hit_id(did, n_shards);
	const size_t shard_num = where.shard;
	const engine::docid shard_did = where.did;
	auto& endpoint = endpoints[shard_num];

	lock_shard lk_shard(endpoint, flags, db_handler->turn_token(), db_handler->bound());
	co_await lk_shard.pin();

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			auto doc = co_await lk_shard->get_view(shard_did);
			doc->values([&](engine::valueno slot, std::string_view value) {
				values[std::to_string(slot)] = value;
			});
			break;
		} catch (const engine::Error& error) {
			lk_shard->retry_read(error, t);
		}
		co_await lk_shard->reopen();
	}

	co_return values;
}


task::task<MsgPack>
Document::get_value(std::string_view slot_name)
{
	L_CALL("Document::get_value({})", repr(slot_name));

	if (db_handler != nullptr) {
		auto slot_field = (co_await db_handler->get_schema())->get_slot_field(slot_name);
		co_return Unserialize::MsgPack(slot_field.get_type(), co_await get_value(slot_field.slot));
	}
	co_return MsgPack::NIL();
}


task::task<MsgPack>
Document::get_obj()
{
	L_CALL("Document::get_obj()");

	auto data = Data(co_await get_data());
	co_return data.get_obj();
}


task::task<MsgPack>
Document::get_field(std::string_view slot_name)
{
	L_CALL("Document::get_field({})", repr(slot_name));

	co_return get_field(slot_name, co_await get_obj());
}


MsgPack
Document::get_field(std::string_view slot_name, const MsgPack& obj)
{
	L_CALL("Document::get_field({}, <obj>)", repr(slot_name));

	auto itf = obj.find(slot_name);
	if (itf != obj.end()) {
		const auto& value = itf.value();
		if (value.is_map()) {
			auto itv = value.find(RESERVED_VALUE);
			if (itv != value.end()) {
				return itv.value();
			}
		}
		return value;
	}

	return MsgPack::NIL();
}


// The autocommit, armed again while a merge of the index is pending (x-pool D8): the busy index's merges then publish
// and sync with no write to take its turn.
static task::task<void>
autocommit_and_rearm(DatabasePool& pool, Endpoint endpoint)
{
	if (co_await autocommit(pool, endpoint)) {
		XapiandManager::schedule_autocommit(endpoint);
	}
}


void
committer_commit(Endpoint endpoint) {
	// The autocommit's timer only starts the commit: it is a task of the index, and takes its turn.
	auto manager = XapiandManager::manager();
	if (!manager || !manager->database_pool) {
		return;
	}
	manager->database_pool->run_detached(autocommit_and_rearm(*manager->database_pool, endpoint));
}
