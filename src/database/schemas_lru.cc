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

#include "database/schemas_lru.h"

#include <cassert>                                // for assert
#include <chrono>                                 // for std::chrono_literals
#include <tuple>                                  // for std::tie

#include "database/flags.h"                       // for has_db_create_or_open
#include "database/handler.h"                     // for DatabaseHandler
#include "database/index_delete.h"                // for IndexGates
#include "database/pool.h"                        // for DatabasePool::gates
#include "database/utils.h"                       // for unsharded_path
#include "index_path.h"                            // for index_path::internal
#include "log.h"                                  // for L_CALL
#include "manager.h"                              // for XapiandManager::resolve_index_endpoints
#include "opts.h"                                 // for opts.schema_versions_size
#include "reserved/schema.h"                      // for RESERVED_RECURSE, RESERVED_FOREIGN, ...
#include "serialize.h"                            // for KEYWORD_STR
#include "xapiand_strings.hh"                             // for strings::format, strings::replace
#include "url_parser.h"                           // for urldecode

#define L_SCHEMA L_NOTHING


// #undef L_DEBUG
// #define L_DEBUG L_GREY
// #undef L_CALL
// #define L_CALL L_STACKED_DIM_GREY
// #undef L_SCHEMA
// #define L_SCHEMA L_STACKED_GREY

using namespace std::chrono_literals;


static const MsgPack non_strict({{ RESERVED_STRICT, false }});


template <typename ErrorType>
static inline std::pair<const MsgPack*, const MsgPack*>
validate_schema(const MsgPack& object, const char* prefix, std::string& foreign_uri, std::string& foreign_path, std::string& foreign_id)
{
	L_CALL("validate_schema({})", repr(object.to_string()));

	auto checked = Schema::check<ErrorType>(object, prefix, true);
	if (checked.first) {
		foreign_uri = checked.first->str();
		std::string_view foreign_path_view, foreign_id_view;
		split_path_id(foreign_uri, foreign_path_view, foreign_id_view);
		if (foreign_path_view.empty() || foreign_id_view.empty()) {
			THROW(ErrorType, "{}'{}' must contain index and docid [{}]", prefix, RESERVED_FOREIGN, repr(foreign_uri));
		}
		foreign_path = urldecode(foreign_path_view);
		foreign_id = urldecode(foreign_id_view);
	}
	return checked;
}


static inline bool
compare_schema(const MsgPack& a, const MsgPack& b)
{
	return a == b;
}


// The gate of a user index a foreign schema's read or save may create, held for the call (docs/mechanisms/index-delete.md).
// `held` is the request's own index, whose gate it holds: a path after it is taken in order, waiting its turn behind a
// delete; any other path, or any inside another foreign call (`held` null), waits only while a delete holds it.
static task::task<IndexGates::hold>
foreign_gate(const Endpoint& endpoint, int flags, const std::string* held, const cluster::WaitBound& bound)
{
	const std::string path(unsharded_path(endpoint.path).first);
	if (!has_db_create_or_open(flags) || index_path::internal(path)) {
		co_return IndexGates::hold{};
	}
	auto& gates = XapiandManager::manager(true)->database_pool->gates();
	if (held != nullptr && path > *held) {
		co_return co_await gates.write(path, bound, {});
	}
	co_return co_await gates.enter(path, bound, {});
}


static inline task::task<std::pair<engine::rev, MsgPack>>
load_shared(std::string_view id, const Endpoint& endpoint, int read_flags, std::shared_ptr<std::unordered_set<std::string>> context, task::budget* budget, const cluster::WaitBound& bound, const std::string* held)
{
	L_CALL("load_shared({}, {}, {}, {})", repr(id), repr(endpoint.to_string()), read_flags, context ? std::to_string(context->size()) : "nullptr");

	auto path = endpoint.path;
	if (!context) {
		context = std::make_shared<std::unordered_set<std::string>>();
	}
	if (context->size() > MAX_SCHEMA_RECURSION) {
		THROW(ClientError, "Maximum recursion reached: {}", endpoint.to_string());
	}
	if (!context->insert(path).second) {
		if (path == ".xapiand/indexes") {
			// Return initial schema for the reserved indexes database (chicken and egg problem)
			co_return std::make_pair(0, MsgPack::MAP());
		}
		THROW(ClientError, "Cyclic schema reference detected: {}", endpoint.to_string());
	}
	try {
		const auto gate = co_await foreign_gate(endpoint, read_flags, held, bound);
		auto endpoints = co_await XapiandManager::resolve_index_endpoints(endpoint, bound);
		if (endpoints.empty()) {
			THROW(ClientError, "Cannot resolve endpoint: {}", endpoint.to_string());
		}
		// A load never creates: a missing index answers not_found, and the save that follows places it.
		DatabaseHandler _db_handler(endpoints, bound, (read_flags & ~engine::DB_ACTION_MASK) | DB_OPEN, context);
		_db_handler.budget = budget;
		engine::rev version;
		auto document = co_await _db_handler.get_document(id);
		auto obj = co_await document.get_obj();
		auto it = obj.find(VERSION_FIELD_NAME);
		if (it != obj.end()) {
			auto& version_val = it.value();
			if (!version_val.is_number()) {
				THROW(Error, "Inconsistency in '{}' for {}: Invalid version number", VERSION_FIELD_NAME, repr(endpoint.to_string()));
			}
			version = version_val.u64();
		} else {
			auto version_ser = co_await document.get_value(DB_SLOT_VERSION);
			if (version_ser.empty()) {
				THROW(Error, "Inconsistency in '{}' for {}: No version number", VERSION_FIELD_NAME, repr(endpoint.to_string()));
			}
			version = Unserialize::version(version_ser);
		}
		obj = obj[SCHEMA_FIELD_NAME];
		Schema::check<Error>(obj, "Foreign schema is invalid: ", false);
		context->erase(path);
		co_return std::make_pair(version, obj);
	} catch (...) {
		context->erase(path);
		throw;
	}
}


static inline task::task<std::pair<engine::rev, MsgPack>>
save_shared(std::string_view id, const MsgPack& schema, engine::rev version, const Endpoint& endpoint, std::shared_ptr<std::unordered_set<std::string>> context, const cluster::WaitBound& bound, const std::string* held)
{
	L_CALL("save_shared({}, {}, {}. {}, {})", repr(id), schema.to_string(), version, repr(endpoint.to_string()), context ? std::to_string(context->size()) : "nullptr");

	Schema::check<ClientError>(schema, "Foreign schema is invalid: ", false);

	auto& path = endpoint.path;
	if (!context) {
		context = std::make_shared<std::unordered_set<std::string>>();
	}
	if (context->size() > MAX_SCHEMA_RECURSION) {
		THROW(ClientError, "Maximum recursion reached: {}", endpoint.to_string());
	}
	if (!context->insert(path).second) {
		if (path == ".xapiand/indexes") {
			// Ignore the reserved indexes database (chicken and egg problem)
			co_return std::make_pair(0, schema);
		}
		THROW(ClientError, "Cyclic schema reference detected: {}", endpoint.to_string());
	}
	try {
		const auto gate = co_await foreign_gate(endpoint, DB_CREATE_OR_OPEN | DB_WRITABLE, held, bound);
		auto endpoints = co_await XapiandManager::resolve_index_endpoints(endpoint, bound, true, &non_strict, true);   // a save creates: it places its index
		if (endpoints.empty()) {
			THROW(ClientError, "Cannot resolve endpoint: {}", endpoint.to_string());
		}
		DatabaseHandler _db_handler(endpoints, bound, DB_CREATE_OR_OPEN | DB_WRITABLE, context);
		// FIXME: Process the subfields instead of ignoring.
		// Built before the co_await: GCC 13 hits an internal compiler error on an initializer-list temporary inside it.
		MsgPack patch({
			{ RESERVED_IGNORE, SCHEMA_FIELD_NAME },
			{ SCHEMA_FIELD_NAME, schema },
		});
		auto updated = co_await _db_handler.update(id, version, false, true, patch, false, msgpack_type);
		auto obj = std::move(updated.second);
		obj = obj[SCHEMA_FIELD_NAME];
		context->erase(path);
		co_return std::make_pair(updated.first.version, obj);
	} catch (...) {
		context->erase(path);
		throw;
	}
}


// The foreign link a single server's index starts with: its schema in the reserved indexes database.
static std::string
default_foreign(std::string_view path)
{
	return strings::format(".xapiand/indexes/{}", strings::replace(path, "/", "%2F"));
}


// The schema document of an index as stored in its metadata; empty when the index or the metadata is missing.
static task::task<std::string>
read_metadata(Endpoints endpoints, int read_flags, std::shared_ptr<std::unordered_set<std::string>> context, task::budget* budget, const cluster::WaitBound& bound)
{
	try {
		DatabaseHandler db_handler(endpoints, bound, read_flags, std::move(context));
		db_handler.budget = budget;   // the caller's token ends the read's turn wait
		co_return co_await db_handler.get_metadata(std::string_view(RESERVED_SCHEMA));
	} catch (const engine::Error& error) {
		if (!engine::is_missing(error.kind)) { throw; }
	}
	co_return std::string();
}


// The schema stored metadata stands for: its document, or when there is none, a link to the foreign schema.
static std::shared_ptr<const MsgPack>
schema_of_metadata([[maybe_unused]] const char* prefix, const std::string& schema_ser, const std::string& foreign_uri, std::string_view endpoints_path, [[maybe_unused]] const std::string& local_schema_path, const std::shared_ptr<const MsgPack>& new_schema)
{
	std::shared_ptr<const MsgPack> schema_ptr;
	if (schema_ser.empty()) {
		if (!foreign_uri.empty()) {
			schema_ptr = std::make_shared<MsgPack>(MsgPack({
				{ RESERVED_TYPE, "foreign/object" },
				{ RESERVED_FOREIGN, foreign_uri },
			}));
			schema_ptr->lock();
			L_SCHEMA("{}" + LIGHT_CORAL + "Schema [{}] couldn't be loaded from metadata, create a new foreign link (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
		} else if (endpoints_path != ".xapiand/nodes") {
			// Implement foreign schemas in the reserved indexes database by default:
			schema_ptr = std::make_shared<MsgPack>(MsgPack({
				{ RESERVED_TYPE, "foreign/object" },
				{ RESERVED_FOREIGN, default_foreign(endpoints_path) },
			}));
			schema_ptr->lock();
			L_SCHEMA("{}" + LIGHT_CORAL + "Local Schema [{}] couldn't be loaded from metadata, create a new default foreign link (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
		} else if (new_schema) {
			schema_ptr = new_schema;
			L_SCHEMA("{}" + LIGHT_CORAL + "Local Schema [{}] couldn't be loaded from metadata, create from new schema (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
		} else {
			schema_ptr = Schema::get_initial_schema();
			L_SCHEMA("{}" + LIGHT_CORAL + "Local Schema [{}] couldn't be loaded from metadata, create a new initial schema (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
		}
	} else {
		schema_ptr = std::make_shared<const MsgPack>(MsgPack::unserialize(schema_ser));
		schema_ptr->lock();
		schema_ptr->set_flags(1);
		L_SCHEMA("{}" + GREEN + "Local Schema [{}] was loaded from metadata (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
	}
	return schema_ptr;
}


// Reads the metadata of a first use and puts its schema in the cache, as the call that needs it would, before the flight ends.
task::task<SchemasLRU::MetadataRead>
SchemasLRU::load_metadata(const std::string& local_schema_path, const Endpoints& endpoints, int read_flags, std::shared_ptr<std::unordered_set<std::string>> context, task::budget* budget, const cluster::WaitBound& bound, const std::string& foreign_uri, std::string_view endpoints_path, const std::shared_ptr<const MsgPack>& new_schema, std::uint64_t epoch)
{
	MetadataRead read;
	read.ser = co_await read_metadata(endpoints, read_flags, std::move(context), budget, bound);
	auto schema_ptr = schema_of_metadata("", read.ser, foreign_uri, endpoints_path, local_schema_path, new_schema);
	std::shared_ptr<const MsgPack> unseen;
	std::lock_guard<std::mutex> lk(schemas_mtx);
	auto& schema = slot(local_schema_path, epoch, unseen);
	if (!schema) {
		schema = std::move(schema_ptr);
	}
	co_return read;
}


std::optional<SchemasLRU::MetadataRead>
SchemasLRU::cached_metadata(const std::string& local_schema_path)
{
	std::lock_guard<std::mutex> lk(schemas_mtx);
	if (schemas[local_schema_path]) {
		MetadataRead read;
		read.cached = true;
		return read;
	}
	return std::nullopt;
}


// Reads a foreign schema and puts it in the cache before the flight ends.
task::task<std::pair<engine::rev, MsgPack>>
SchemasLRU::load_foreign(const std::string& foreign_uri, std::string_view foreign_id, const Endpoint& foreign_endpoint, int read_flags, std::shared_ptr<std::unordered_set<std::string>> context, task::budget* budget, const cluster::WaitBound& bound, std::uint64_t epoch, const std::string* held)
{
	auto shared = co_await load_shared(foreign_id, foreign_endpoint, read_flags, std::move(context), budget, bound, held);
	if (before_foreign_insert) {
		co_await before_foreign_insert();
	}
	auto schema_ptr = std::make_shared<const MsgPack>(shared.second);
	schema_ptr->lock();
	schema_ptr->set_flags(shared.first);
	std::shared_ptr<const MsgPack> unseen;
	std::lock_guard<std::mutex> lk(schemas_mtx);
	auto& schema = slot(foreign_uri, epoch, unseen);
	if (!schema) {
		schema = std::move(schema_ptr);
	}
	co_return shared;
}


std::optional<std::pair<engine::rev, MsgPack>>
SchemasLRU::cached_foreign(const std::string& foreign_uri)
{
	std::shared_ptr<const MsgPack> schema_ptr;
	{
		std::lock_guard<std::mutex> lk(schemas_mtx);
		schema_ptr = schemas[foreign_uri];
	}
	if (!schema_ptr) {
		return std::nullopt;
	}
	{
		std::lock_guard<std::mutex> lk(versions_mtx);
		auto version_it = versions.find(foreign_uri);
		if (version_it != versions.end() && version_it->second > schema_ptr->get_flags()) {
			return std::nullopt;   // flagged outdated
		}
	}
	return std::make_pair(schema_ptr->get_flags(), *schema_ptr);
}


SchemasLRU::SchemasLRU(ssize_t max_size, std::chrono::milliseconds max_age) :
	schemas(max_size, max_age),
	versions(opts.schema_versions_size, max_age)
{
}


// The cache's key of the schema a record holds: its stamp, so a re-created index (its version restarted under a new
// group id) never reads the schema an earlier one cached.
static std::string
record_key(std::string_view index, const SchemaRecords::Record& record)
{
	std::string key(index);
	key.push_back('\0');   // no path holds it: a cluster key never meets a path's
	key += strings::format("{}:{}", record.group, record.version);
	return key;
}


std::shared_ptr<const MsgPack>
SchemasLRU::recorded(std::string_view index, const SchemaRecords::Record& record, std::uint64_t epoch)
{
	const auto key = record_key(index, record);
	{
		std::lock_guard<std::mutex> record_lk(schemas_mtx);
		const auto it = schemas.find(key);
		if (it != schemas.end() && it->second) {
			return it->second;
		}
	}
	std::shared_ptr<const MsgPack> schema_ptr;
	if (record.attributes.empty()) {
		schema_ptr = Schema::get_initial_schema();
	} else {
		schema_ptr = std::make_shared<const MsgPack>(MsgPack::unserialize(record.attributes));
		schema_ptr->lock();
	}
	schema_ptr->set_flags(record.version);
	std::shared_ptr<const MsgPack> unseen;
	std::lock_guard<std::mutex> record_lk(schemas_mtx);
	auto& schema = slot(key, epoch, unseen);
	if (!schema) {
		schema = schema_ptr;
	}
	return schema ? schema : schema_ptr;
}


task::task<std::pair<bool, std::shared_ptr<const MsgPack>>>
SchemasLRU::record_schema([[maybe_unused]] const char* prefix, bool writable, const SchemaRecords::Record& record, std::string_view index, const std::shared_ptr<const MsgPack>& wanted, const std::shared_ptr<const MsgPack>* base, std::uint64_t epoch, std::chrono::steady_clock::time_point deadline)
{
	using State = SchemaRecords::Record::State;
	using Outcome = SchemaRecords::Replaced::Outcome;
	const auto unavailable = [&] {
		return engine::Error(engine::errc::not_available, strings::format("The root's record of {} is not available; try again shortly", repr(index)));
	};
	if (record.state != State::present) {
		if (writable) {
			throw unavailable();
		}
		co_return std::make_pair(false, wanted ? wanted : Schema::get_initial_schema());
	}
	auto current = recorded(index, record, epoch);
	if (!wanted || wanted == current || compare_schema(*wanted, *current)) {
		co_return std::make_pair(false, std::move(current));
	}
	std::string uri, path, id;
	validate_schema<Error>(*wanted, "Schema metadata is corrupt: ", uri, path, id);
	if (uri.empty()) {
		validate_schema<Error>(*current, "Schema metadata is corrupt: ", uri, path, id);
		if (!uri.empty()) {
			co_return std::make_pair(false, std::move(current));   // a linked schema changes in its foreign document
		}
	}
	if (!writable) {
		co_return std::make_pair(false, wanted);
	}
	if (base && *base && *base != current && !compare_schema(**base, *current)) {
		L_SCHEMA("{}" + DARK_RED + "Record Schema [{}] changed since it was read (version {})", prefix, repr(index), current->get_flags());
		co_return std::make_pair(true, std::move(current));
	}
	// The record stands where a single node's default schema document is, so a change merges into it as that
	// document's save does (save_shared's update): a PUT naming some fields keeps the others. A link replaces it.
	std::shared_ptr<const MsgPack> next = wanted;
	if (uri.empty()) {
		auto merged = std::make_shared<MsgPack>(*current);
		merged->update(*wanted);
		if (compare_schema(*merged, *current)) {
			co_return std::make_pair(false, std::move(current));
		}
		merged->lock();
		next = std::move(merged);
	}
	auto* records = records_.load(std::memory_order_acquire);
	if (records == nullptr) {
		throw unavailable();
	}
	// A save answered unknown is read back: the record holding the bytes sent, at a newer version of its group, is the
	// save made; at the stamp sent, it is sent once more; at another stamp, it is a conflict.
	const auto attributes = next->serialize();
	SchemaRecords::Replaced replaced;
	for (int send = 0; send != 2; ++send) {
		replaced = co_await index_delete::send_root_write<SchemaRecords::Replaced>("schema", index, send, deadline,
			[&] { return records->replace(std::string(index), record.group, record.version, attributes, deadline); });
		if (replaced.outcome != Outcome::unknown) {
			break;
		}
		auto current = co_await records->read(std::string(index), true, deadline);
		if (current.state != State::present) {
			throw unavailable();
		}
		if (current.group != record.group || current.version != record.version) {
			const bool made = current.group == record.group && current.version > record.version && current.attributes == attributes;
			replaced = {made ? Outcome::applied : Outcome::conflict, std::move(current)};
			break;
		}
	}
	if (replaced.outcome == Outcome::unknown || replaced.current.state != State::present) {
		throw unavailable();
	}
	if (replaced.outcome == Outcome::conflict) {
		L_SCHEMA("{}" + DARK_RED + "Record Schema [{}] was replaced at version {} first: read again", prefix, repr(index), replaced.current.version);
		co_return std::make_pair(true, recorded(index, replaced.current, epoch));
	}
	next->set_flags(replaced.current.version);
	{
		std::shared_ptr<const MsgPack> unseen;
		std::lock_guard<std::mutex> record_lk(schemas_mtx);
		auto& schema = slot(record_key(index, replaced.current), epoch, unseen);
		if (!schema) {
			schema = next;
		}
	}
	L_SCHEMA("{}" + YELLOW_GREEN + "Record Schema [{}] was saved in the root's record (version {}): " + DIM_GREY + "{}", prefix, repr(index), next->get_flags(), repr(next->to_string()));
	co_return std::make_pair(false, next);
}


task::task<std::tuple<bool, std::shared_ptr<const MsgPack>, std::string, std::string>>
SchemasLRU::_update([[maybe_unused]] const char* prefix, bool writable, const std::shared_ptr<const MsgPack>& new_schema, const MsgPack* schema_obj, const Endpoints& endpoints, int read_flags, std::shared_ptr<std::unordered_set<std::string>> context, task::budget* budget, const cluster::WaitBound& bound, const std::shared_ptr<const MsgPack>* base)
{
	L_CALL("SchemasLRU::_update({}, {}, {}, {}, {}, {}, <context>)", repr(prefix), writable, new_schema ? repr(new_schema->to_string()) : "nullptr", schema_obj ? repr(schema_obj->to_string()) : "nullptr", repr(endpoints.to_string()), read_flags);

	// Before any read: what this call caches is refused once a forget runs after this (a delete's, forget()).
	const auto epoch = epoch_.load(std::memory_order_acquire);

	std::string foreign_uri, foreign_path, foreign_id;
	std::shared_ptr<const MsgPack> schema_ptr;

	bool failure = false;

	// We first try to load schema from the LRU cache
	std::shared_ptr<const MsgPack> local_schema_ptr;
	const auto endpoints_path = unsharded_path(endpoints[0].path).first;
	// The gate this call's request holds, its index's; none known inside another foreign call (foreign_gate).
	const std::string own_path(endpoints_path);
	const std::string* const held = context && !context->empty() ? nullptr : &own_path;
	const auto local_schema_path = std::string(endpoints_path) + "/";  // FIXME: This should remain a string_view, but LRU's std::unordered_map cannot find std::string_view directly!
	L_SCHEMA("{}" + LIGHT_GREY + "[{}]{}{}{}", prefix, repr(local_schema_path), new_schema ? " new_schema=" : schema_obj ? " schema_obj=" : "", new_schema ? repr(new_schema->to_string()) : schema_obj ? repr(schema_obj->to_string()) : "", writable ? " (writable)" : "");
	{
		std::lock_guard<std::mutex> lk(schemas_mtx);
		local_schema_ptr = schemas[local_schema_path];
	}

	if (new_schema) {
		// Now we check if the schema points to a foreign schema
		validate_schema<Error>(*new_schema, "Schema metadata is corrupt: ", foreign_uri, foreign_path, foreign_id);
	} else if (schema_obj) {
		// Check if passed object specifies a foreign schema
		validate_schema<ClientError>(*schema_obj, "Schema metadata is corrupt: ", foreign_uri, foreign_path, foreign_id);
	}

	// A cluster's index keeps its schema in the root's record (docs/design/shard-group-host/schema-record.md); any
	// other, in its shards' metadata.
	SchemaRecords::Record record;
	if (auto* records = records_.load(std::memory_order_acquire)) {
		record = co_await records->read(own_path, writable, bound.deadline());
	}
	const bool outermost = !context || context->empty();
	if (record.state != SchemaRecords::Record::State::local) {
		std::shared_ptr<const MsgPack> wanted = new_schema;
		if (!foreign_uri.empty()) {
			wanted = std::make_shared<const MsgPack>(MsgPack({
				{ RESERVED_TYPE, "foreign/object" },
				{ RESERVED_FOREIGN, foreign_uri },
			}));
			wanted->lock();
		}
		std::tie(failure, schema_ptr) = co_await record_schema(prefix, writable, record, own_path, wanted, base, epoch, bound.deadline());
	} else {
		// check if the schema hasn't been flagged as outdated
		bool local_outdated = false;
		if (local_schema_ptr) {
			std::lock_guard<std::mutex> lk(versions_mtx);
			auto version_it = versions.find(local_schema_path);
			if (version_it != versions.end()) {
				engine::rev latest_version = version_it->second;
				engine::rev schema_version = local_schema_ptr->get_flags();
				if (latest_version <= schema_version) {
					versions.erase(version_it);
				} else {
					local_outdated = true;
				}
			}
		}

		// A first use (nothing cached, nothing outdated) outside any nested load awaits the load already in
		// flight for the schema: a nested load never joins one, so no load can wait on itself.
		const bool first_use = outermost && !local_schema_ptr;

		// A schema that isn't in the cache, or is outdated, is read from its metadata
		std::string schema_ser;
		if (!local_schema_ptr || local_outdated) {
			if (local_outdated) {
				L_SCHEMA("{}" + DARK_TURQUOISE + "Local Schema [{}] is outdated, try reloading from metadata", prefix, repr(local_schema_path));
			} else {
				L_SCHEMA("{}" + DARK_TURQUOISE + "Local Schema [{}] not found in cache, try loading from metadata", prefix, repr(local_schema_path));
			}
			if (first_use) {
				if (before_metadata_claim) {
					co_await before_metadata_claim();
				}
				auto read = co_await metadata_loads.run(
					strings::format("{}:{}", local_schema_path, read_flags),
					[&] { return load_metadata(local_schema_path, endpoints, read_flags, context, budget, bound, foreign_uri, endpoints_path, new_schema, epoch); },
					[&] { return cached_metadata(local_schema_path); },
					budget ? budget->token() : task::cancel_token{});   // a joiner leaves when its request does
				if (after_metadata_flight) {
					co_await after_metadata_flight();
				}
				if (read.cached) {
					// A load that ended before this call claimed one put the schema in the cache.
					{
						std::lock_guard<std::mutex> lk(schemas_mtx);
						local_schema_ptr = schemas[local_schema_path];
					}
					if (!local_schema_ptr) {
						read.ser = co_await read_metadata(endpoints, read_flags, context, budget, bound);   // evicted since
					}
				}
				schema_ser = std::move(read.ser);
			} else {
				schema_ser = co_await read_metadata(endpoints, read_flags, context, budget, bound);
			}
		}

		// Whatever was passed by the user doesn't specify a foreign schema,
		// or there it wasn't passed anything.
		if (local_schema_ptr && !local_outdated) {
			// Schema was in the cache
			L_SCHEMA("{}" + DARK_GREEN + "Schema [{}] found in cache (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), local_schema_ptr->get_flags(), repr(local_schema_ptr->to_string()));
			if (!foreign_uri.empty()) {
				schema_ptr = std::make_shared<MsgPack>(MsgPack({
					{ RESERVED_TYPE, "foreign/object" },
					{ RESERVED_FOREIGN, foreign_uri },
				}));
				if (schema_ptr == local_schema_ptr || compare_schema(*schema_ptr, *local_schema_ptr)) {
					schema_ptr = local_schema_ptr;
					L_SCHEMA("{}" + GREEN + "Local Schema [{}] already had the same foreign link in the LRU (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
				} else {
					schema_ptr->lock();
					assert(schema_ptr);
					std::shared_ptr<const MsgPack> unseen;
					std::lock_guard<std::mutex> lk(schemas_mtx);
					auto& schema = slot(local_schema_path, epoch, unseen);
					if (!schema || schema == local_schema_ptr) {
						schema = schema_ptr;
						L_SCHEMA("{}" + GREEN + "Local Schema [{}] added new foreign link to the LRU (version {}): " + DIM_GREY + "{} --> {}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(local_schema_ptr->to_string()), repr(schema_ptr->to_string()));
					} else {
						local_schema_ptr = schema;
						assert(local_schema_ptr);
						if (schema_ptr == local_schema_ptr || compare_schema(*schema_ptr, *local_schema_ptr)) {
							schema_ptr = local_schema_ptr;
							L_SCHEMA("{}" + GREEN + "Local Schema [{}] couldn't add new foreign link but it already was the same foreign link in the LRU (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
						} else {
							L_SCHEMA("{}" + DARK_RED + "Local Schema [{}] couldn't add new foreign link to the LRU (version {}): " + DIM_GREY + "{} ==> {}", prefix, repr(local_schema_path), local_schema_ptr->get_flags(), repr(schema_ptr->to_string()), repr(local_schema_ptr->to_string()));
							schema_ptr = local_schema_ptr;
							failure = true;
						}
					}
				}
			} else {
				schema_ptr = local_schema_ptr;
			}
		} else {
			// The schema just read
			schema_ptr = schema_of_metadata(prefix, schema_ser, foreign_uri, endpoints_path, local_schema_path, new_schema);
			assert(schema_ptr);
			std::shared_ptr<const MsgPack> unseen;
			std::lock_guard<std::mutex> lk(schemas_mtx);
			auto& schema = slot(local_schema_path, epoch, unseen);
			if (!schema || schema == local_schema_ptr) {
				schema = schema_ptr;
				L_SCHEMA("{}" + GREEN + "Local Schema [{}] was added to LRU (version {}): " + DIM_GREY + "{} --> {}", prefix, repr(local_schema_path), schema_ptr->get_flags(), local_schema_ptr ? repr(local_schema_ptr->to_string()) : "nullptr", repr(schema_ptr->to_string()));
				local_schema_ptr = schema;
			} else {
				local_schema_ptr = schema;
				// Read object couldn't be stored in cache,
				// so we use the schema now currently in cache
				assert(local_schema_ptr);
				if (schema_ptr == local_schema_ptr || compare_schema(*schema_ptr, *local_schema_ptr)) {
					schema_ptr = local_schema_ptr;
					L_SCHEMA("{}" + GREEN + "Local Schema [{}] already had the same object in the LRU (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
				} else {
					L_SCHEMA("{}" + DARK_RED + "Local Schema [{}] couldn't be added to LRU (version {}): " + DIM_GREY + "{} ==> {}", prefix, repr(local_schema_path), local_schema_ptr->get_flags(), repr(schema_ptr->to_string()), repr(local_schema_ptr->to_string()));
					schema_ptr = local_schema_ptr;
					failure = true;
				}
			}
		}

		// If we still need to save the metadata, we save it:
		if (writable && schema_ptr->get_flags() == 0) {
			try {
				DatabaseHandler _db_handler(endpoints, bound, DB_CREATE_OR_OPEN | DB_WRITABLE, context);
				// Try writing (only if there's no metadata there alrady)
				if (!local_schema_ptr || (schema_ptr == local_schema_ptr || compare_schema(*schema_ptr, *local_schema_ptr))) {
					std::string schema_ser;
					try {
						schema_ser = co_await _db_handler.get_metadata(std::string_view(RESERVED_SCHEMA));
					} catch (const engine::Error& error) {
						if (!engine::is_missing(error.kind)) { throw; }
					}
					if (schema_ser.empty()) {
						co_await _db_handler.set_metadata(RESERVED_SCHEMA, schema_ptr->serialize());
						schema_ptr->set_flags(1);
						L_SCHEMA("{}" + YELLOW_GREEN + "Local Schema [{}] new metadata was written (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
					} else if (local_schema_ptr && schema_ser == local_schema_ptr->serialize()) {
						co_await _db_handler.set_metadata(RESERVED_SCHEMA, schema_ptr->serialize());
						schema_ptr->set_flags(1);
						L_SCHEMA("{}" + YELLOW_GREEN + "Local Schema [{}] metadata was overwritten (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
					} else {
						local_schema_ptr = schema_ptr;
						schema_ptr = std::make_shared<const MsgPack>(MsgPack::unserialize(schema_ser));
						schema_ptr->lock();
						schema_ptr->set_flags(1);
						assert(schema_ptr);
						std::shared_ptr<const MsgPack> unseen;
						std::lock_guard<std::mutex> lk(schemas_mtx);
						auto& schema = slot(local_schema_path, epoch, unseen);
						if (!schema || schema == local_schema_ptr) {
							schema = schema_ptr;
							L_SCHEMA("{}" + DARK_RED + "Local Schema [{}] metadata wasn't overwritten, it was reloaded and added to LRU (version {}): " + DIM_GREY + "{} --> {}", prefix, repr(local_schema_path), schema_ptr->get_flags(), local_schema_ptr ? repr(local_schema_ptr->to_string()) : "nullptr", repr(schema_ptr->to_string()));
						} else {
							local_schema_ptr = schema;
							assert(local_schema_ptr);
							if (schema_ptr == local_schema_ptr || compare_schema(*schema_ptr, *local_schema_ptr)) {
								schema_ptr = local_schema_ptr;
								L_SCHEMA("{}" + DARK_RED + "Local Schema [{}] metadata wasn't overwritten, it was reloaded but already had the same object in the LRU (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
							} else {
								L_SCHEMA("{}" + DARK_RED + "Local Schema [{}] metadata wasn't overwritten, it was reloaded but couldn't be added to LRU (version {}): " + DIM_GREY + "{} ==> {}", prefix, repr(local_schema_path), local_schema_ptr->get_flags(), repr(schema_ptr->to_string()), repr(local_schema_ptr->to_string()));
								schema_ptr = local_schema_ptr;
							}
						}
						failure = true;
					}
				} else {
					co_await _db_handler.set_metadata(RESERVED_SCHEMA, schema_ptr->serialize());
					schema_ptr->set_flags(1);
					L_SCHEMA("{}" + YELLOW_GREEN + "Local Schema [{}] metadata was written (version {}): " + DIM_GREY + "{}", prefix, repr(local_schema_path), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
				}
			} catch (...) {
				L_EXC("Error saving local schema: endpoint:{}", repr(endpoints.to_string()));
				if (local_schema_ptr && (schema_ptr != local_schema_ptr && *schema_ptr != *local_schema_ptr)) {
					// On error, try reverting
					assert(local_schema_ptr);
					std::shared_ptr<const MsgPack> unseen;
					std::lock_guard<std::mutex> lk(schemas_mtx);
					auto& schema = slot(local_schema_path, epoch, unseen);
					if (!schema || schema == schema_ptr) {
						schema = local_schema_ptr;
						L_SCHEMA("{}" + RED + "Local Schema [{}] metadata couldn't be written, and was reverted: " + DIM_GREY + "{} --> {}", prefix, repr(local_schema_path), repr(schema_ptr->to_string()), local_schema_ptr ? repr(local_schema_ptr->to_string()) : "nullptr");
					} else {
						schema_ptr = schema;
						L_SCHEMA("{}" + RED + "Local Schema [{}] metadata couldn't be written, and couldn't be reverted: " + DIM_GREY + "{} ==> {}", prefix, repr(local_schema_path), local_schema_ptr ? repr(local_schema_ptr->to_string()) : "nullptr", repr(schema_ptr->to_string()));
					}
				} else {
					L_SCHEMA("{}" + RED + "Local Schema [{}] metadata couldn't be written: " + DIM_GREY + "{}", prefix, repr(local_schema_path), repr(schema_ptr->to_string()));
				}
				throw;
			}
		}
	}

	if (!new_schema || foreign_uri.empty()) {
		bool save_schema = false;
		// Now we check if the schema points to a foreign schema
		validate_schema<Error>(*schema_ptr, "Schema metadata is corrupt: ", foreign_uri, foreign_path, foreign_id);
		if (!foreign_uri.empty()) {
			// FOREIGN Schema, get from the cache or load from `foreign_path/foreign_id` endpoint:
			std::shared_ptr<const MsgPack> foreign_schema_ptr;
			{
				std::lock_guard<std::mutex> lk(schemas_mtx);
				foreign_schema_ptr = schemas[foreign_uri];
			}

			// check if the schema hasn't been flagged as outdated
			bool foreign_outdated = false;
			if (foreign_schema_ptr) {
				std::lock_guard<std::mutex> lk(versions_mtx);
				auto version_it = versions.find(foreign_uri);
				if (version_it != versions.end()) {
					engine::rev latest_version = version_it->second;
					engine::rev schema_version = foreign_schema_ptr->get_flags();
					if (latest_version <= schema_version) {
						versions.erase(version_it);
					} else {
						foreign_outdated = true;
					}
				}
			}

			if (foreign_schema_ptr && !foreign_outdated && (!new_schema || compare_schema(*new_schema, *foreign_schema_ptr))) {
				// Same Foreign Schema was in the cache
				schema_ptr = foreign_schema_ptr;
				assert(schema_ptr);
				L_SCHEMA("{}" + DARK_GREEN + "Foreign Schema [{}] found in cache (version {}): " + DIM_GREY + "{}", prefix, repr(foreign_uri), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
				save_schema = schema_ptr->get_flags() == 0;
			} else if (new_schema) {
				if (foreign_schema_ptr) {
					new_schema->set_flags(foreign_schema_ptr->get_flags());
					if (foreign_outdated) {
						L_SCHEMA("{}" + DARK_TURQUOISE + "Foreign Schema [{}] is outdated, try using new schema", prefix, repr(foreign_uri));
					} else {
						L_SCHEMA("{}" + DARK_TURQUOISE + "Foreign Schema [{}] found in cache, but it was different so try using new schema", prefix, repr(foreign_uri));
					}
				} else {
					L_SCHEMA("{}" + DARK_TURQUOISE + "Foreign Schema [{}] not found in cache, try using new schema", prefix, repr(foreign_uri));
				}
				schema_ptr = new_schema;
				assert(schema_ptr);
				std::shared_ptr<const MsgPack> unseen;
				std::lock_guard<std::mutex> lk(schemas_mtx);
				auto& schema = slot(foreign_uri, epoch, unseen);
				if (!schema || schema == foreign_schema_ptr) {
					if (!context || context->find(foreign_path) == context->end()) {
						schema = schema_ptr;
						L_SCHEMA("{}" + GREEN + "Foreign Schema [{}] new schema was added to LRU (version {}): " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), schema_ptr->get_flags(), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr", repr(schema_ptr->to_string()));
						foreign_schema_ptr = schema;
						save_schema = true;
					} else {
						L_SCHEMA("{}" + DARK_GREEN + "Foreign Schema [{}] new schema wasn't added to LRU (version {}): " + DIM_GREY + "{}", prefix, repr(foreign_uri), schema_ptr->get_flags(), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr");
					}
				} else {
					foreign_schema_ptr = schema;
					assert(foreign_schema_ptr);
					if (schema_ptr == foreign_schema_ptr || compare_schema(*schema_ptr, *foreign_schema_ptr)) {
						foreign_schema_ptr->set_flags(schema_ptr->get_flags());
						schema_ptr = foreign_schema_ptr;
						L_SCHEMA("{}" + GREEN + "Foreign Schema [{}] already had the same object in LRU: " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()));
					} else {
						L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] new schema couldn't be added to LRU: " + DIM_GREY + "{} ==> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr");
						schema_ptr = foreign_schema_ptr;
						failure = true;
					}
				}
			} else {
				// Foreign Schema needs to be read
				if (foreign_schema_ptr) {
					if (foreign_outdated) {
						L_SCHEMA("{}" + DARK_TURQUOISE + "Foreign Schema [{}] is outdated, try using new schema", prefix, repr(foreign_uri));
					} else {
						L_SCHEMA("{}" + DARK_TURQUOISE + "Foreign Schema [{}] found in cache, but it was different so try loading from {} id={}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id));
					}
				} else {
					L_SCHEMA("{}" + DARK_TURQUOISE + "Foreign Schema [{}] not found in cache, try loading from {} id={}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id));
				}
				try {
					const Endpoint foreign_endpoint(foreign_path);   // load_shared keeps a reference to it while it runs
					std::pair<engine::rev, MsgPack> shared;
					if (outermost && !foreign_schema_ptr) {
						if (before_foreign_claim) {
							co_await before_foreign_claim();
						}
						shared = co_await foreign_loads.run(
							strings::format("{}:{}", foreign_uri, read_flags),
							[&] { return load_foreign(foreign_uri, foreign_id, foreign_endpoint, read_flags, context, budget, bound, epoch, held); },
							[&] { return cached_foreign(foreign_uri); },
							budget ? budget->token() : task::cancel_token{});
					} else {
						shared = co_await load_shared(foreign_id, foreign_endpoint, read_flags, context, budget, bound, held);
					}
					schema_ptr = std::make_shared<const MsgPack>(shared.second);
					schema_ptr->lock();
					schema_ptr->set_flags(shared.first);
					L_SCHEMA("{}" + GREEN + "Foreign Schema [{}] was loaded (version {}): " + DIM_GREY + "{}", prefix, repr(foreign_uri), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
				} catch (const ClientError&) {
					L_SCHEMA("{}" + RED + "Foreign Schema [{}] couldn't be loaded (client error)", prefix, repr(foreign_uri));
					throw;
				} catch (const Error&) {
					L_EXC("Error loading foreign schema");
					if (new_schema) {
						L_SCHEMA("{}" + LIGHT_CORAL + "Foreign Schema [{}] couldn't be loaded (error), create from new schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), new_schema->to_string());
						schema_ptr = new_schema;
					} else {
						auto initial_schema_ptr = Schema::get_initial_schema();
						L_SCHEMA("{}" + LIGHT_CORAL + "Foreign Schema [{}] couldn't be loaded (error), create a new initial schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), repr(initial_schema_ptr->to_string()));
						schema_ptr = initial_schema_ptr;
					}
				} catch (const engine::Error& error) {
					switch (error.kind) {
						case engine::errc::doc_not_found: {
							if (new_schema) {
								L_SCHEMA("{}" + LIGHT_CORAL + "Foreign Schema [{}] couldn't be loaded (document was not found), create from new schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), new_schema->to_string());
								schema_ptr = new_schema;
							} else {
								auto initial_schema_ptr = Schema::get_initial_schema();
								L_SCHEMA("{}" + LIGHT_CORAL + "Foreign Schema [{}] couldn't be loaded (document was not found), create a new initial schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), repr(initial_schema_ptr->to_string()));
								schema_ptr = initial_schema_ptr;
							}
							break;
						}
						case engine::errc::not_found: {
							if (new_schema) {
								L_SCHEMA("{}" + LIGHT_CORAL + "Foreign Schema [{}] couldn't be loaded (database was not there), create from new schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), new_schema->to_string());
								schema_ptr = new_schema;
							} else {
								auto initial_schema_ptr = Schema::get_initial_schema();
								L_SCHEMA("{}" + LIGHT_CORAL + "Foreign Schema [{}] couldn't be loaded (database was not there), create a new initial schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), repr(initial_schema_ptr->to_string()));
								schema_ptr = initial_schema_ptr;
							}
							break;
						}
						default:
							throw;
					}
				}
				assert(schema_ptr);
				std::shared_ptr<const MsgPack> unseen;
				std::lock_guard<std::mutex> lk(schemas_mtx);
				auto& schema = slot(foreign_uri, epoch, unseen);
				if (!schema || schema == foreign_schema_ptr) {
					if (!context || context->find(foreign_path) == context->end()) {
						schema = schema_ptr;
						L_SCHEMA("{}" + GREEN + "Foreign Schema [{}] was added to LRU (version {}): " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), schema_ptr->get_flags(), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr", repr(schema_ptr->to_string()));
						foreign_schema_ptr = schema;
					} else {
						L_SCHEMA("{}" + DARK_GREEN + "Foreign Schema [{}] wasn't added to LRU (version {}): " + DIM_GREY + "{}", prefix, repr(foreign_uri), schema_ptr->get_flags(), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr");
					}
				} else {
					foreign_schema_ptr = schema;
					assert(foreign_schema_ptr);
					if (schema_ptr == foreign_schema_ptr || compare_schema(*schema_ptr, *foreign_schema_ptr)) {
						schema_ptr = foreign_schema_ptr;
						L_SCHEMA("{}" + GREEN + "Foreign Schema [{}] couldn't be added but already was the same object in LRU: " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()));
					} else {
						L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] couldn't be added to LRU: " + DIM_GREY + "{} ==> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr");
						schema_ptr = foreign_schema_ptr;
						failure = true;
					}
				}
			}
			// If we still need to save the schema document, we save it:
			engine::rev schema_version = foreign_schema_ptr ? foreign_schema_ptr->get_flags() : UNKNOWN_REVISION;
			if (writable && save_schema) {
				// Reverts the saved schema and rethrows; called from a catch block.
				auto save_failed = [&] {
					L_EXC("Error saving foreign schema: endpoint:{}, id:{}, version: {}", repr(foreign_path), repr(foreign_id), schema_version);
					if (foreign_schema_ptr != schema_ptr) {
						// On error, try reverting
						assert(foreign_schema_ptr);
						std::shared_ptr<const MsgPack> unseen;
						std::lock_guard<std::mutex> lk(schemas_mtx);
						auto& schema = slot(foreign_uri, epoch, unseen);
						if (!schema || schema == schema_ptr) {
							schema = foreign_schema_ptr;
							L_SCHEMA("{}" + RED + "Foreign Schema [{}] couldn't be saved, and was reverted: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr");
						} else {
							schema_ptr = schema;
							L_SCHEMA("{}" + RED + "Foreign Schema [{}] couldn't be saved, and couldn't be reverted: " + DIM_GREY + "{} ==> {}", prefix, repr(foreign_uri), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr", repr(schema_ptr->to_string()));
						}
					} else {
						L_SCHEMA("{}" + RED + "Foreign Schema [{}] couldn't be saved: " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()));
					}
					throw;
				};
				bool version_conflict = false;
				try {
					auto shared = co_await save_shared(foreign_id, *schema_ptr, schema_version, Endpoint(foreign_path), context, bound, held);
					schema_ptr = std::make_shared<const MsgPack>(shared.second);
					assert(schema_ptr);
					schema_ptr->lock();
					schema_version = shared.first;
					schema_ptr->set_flags(schema_version);

					{
						std::shared_ptr<const MsgPack> unseen;
						std::lock_guard<std::mutex> lk(schemas_mtx);
						auto& schema = slot(foreign_uri, epoch, unseen);
						if (!schema || schema == foreign_schema_ptr) {
							schema = schema_ptr;
							L_SCHEMA("{}" + GREEN + "Foreign Schema [{}] was saved and added to LRU (version {}): " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), schema_ptr->get_flags(), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr", repr(schema_ptr->to_string()));
							foreign_schema_ptr = schema;
						} else {
							foreign_schema_ptr = schema;
							assert(foreign_schema_ptr);
							if (schema_ptr == foreign_schema_ptr || compare_schema(*schema_ptr, *foreign_schema_ptr)) {
								schema_ptr = foreign_schema_ptr;
								L_SCHEMA("{}" + GREEN + "Foreign Schema [{}] was saved and couldn't be added but already was the same object in LRU: " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()));
							} else {
								L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] was saved and couldn't be added to LRU: " + DIM_GREY + "{} ==> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr");
								schema_ptr = foreign_schema_ptr;
								failure = true;
							}
						}
					}

					L_SCHEMA("{}" + YELLOW_GREEN + "Foreign Schema [{}] was saved to {} id={} (version {}): " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
				} catch (const engine::Error& error) {
					if (error.kind != engine::errc::version_conflict) {
						save_failed();
					}
					version_conflict = true;
				} catch (...) {
					save_failed();
				}
				if (version_conflict) {
					// Foreign Schema needs to be read
					L_SCHEMA("{}" + RED + "Foreign Schema [{}] couldn't be saved to {} id={} (version {}): " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
					try {
						auto shared = co_await load_shared(foreign_id, Endpoint(foreign_path), DB_CREATE_OR_OPEN | DB_WRITABLE, context, budget, bound, held);
						schema_ptr = std::make_shared<const MsgPack>(shared.second);
						schema_ptr->lock();
						schema_version = shared.first;
						schema_ptr->set_flags(schema_version);
						L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] {} id={} was reloaded (version {}): " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), schema_ptr->get_flags(), repr(schema_ptr->to_string()));
					} catch (const ClientError&) {
						L_SCHEMA("{}" + RED + "Foreign Schema [{}] {} id={} couldn't be reloaded (client error)", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id));
						throw;
					} catch (const Error&) {
						L_EXC("Error loading foreign schema");
						if (new_schema) {
							L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] {} id={} couldn't be reloaded (error), create from new schema: " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), repr(schema_ptr->to_string()), new_schema->to_string());
							schema_ptr = new_schema;
						} else {
							auto initial_schema_ptr = Schema::get_initial_schema();
							L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] {} id={} couldn't be reloaded (error), create a new initial schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), repr(schema_ptr->to_string()), repr(initial_schema_ptr->to_string()));
							schema_ptr = initial_schema_ptr;
						}
					} catch (const engine::Error& error) {
						switch (error.kind) {
							case engine::errc::doc_not_found: {
								if (new_schema) {
									L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] {} id={} couldn't be reloaded (document was not found), create from new schema: " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), repr(schema_ptr->to_string()), new_schema->to_string());
									schema_ptr = new_schema;
								} else {
									auto initial_schema_ptr = Schema::get_initial_schema();
									L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] {} id={} couldn't be reloaded (document was not found), create a new initial schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), repr(schema_ptr->to_string()), repr(initial_schema_ptr->to_string()));
									schema_ptr = initial_schema_ptr;
								}
								break;
							}
							case engine::errc::not_found: {
								if (new_schema) {
									L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] {} id={} couldn't be reloaded (database was not there), create from new schema: " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), repr(schema_ptr->to_string()), new_schema->to_string());
									schema_ptr = new_schema;
								} else {
									auto initial_schema_ptr = Schema::get_initial_schema();
									L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] {} id={} couldn't be reloaded (database was not there), create a new initial schema: " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), repr(foreign_path), repr(foreign_id), repr(schema_ptr->to_string()), repr(initial_schema_ptr->to_string()));
									schema_ptr = initial_schema_ptr;
								}
								break;
							}
							default:
								throw;
						}
					}
					assert(schema_ptr);
					std::shared_ptr<const MsgPack> unseen;
					std::lock_guard<std::mutex> lk(schemas_mtx);
					auto& schema = slot(foreign_uri, epoch, unseen);
					if (!schema || schema == foreign_schema_ptr) {
						if (!context || context->find(foreign_path) == context->end()) {
							schema = schema_ptr;
							L_SCHEMA("{}" + ORANGE + "Foreign Schema [{}] for new initial schema was added to LRU (version {}): " + DIM_GREY + "{} --> {}", prefix, repr(foreign_uri), schema_ptr->get_flags(), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr", repr(schema_ptr->to_string()));
							foreign_schema_ptr = schema;
						} else {
							L_SCHEMA("{}" + DARK_ORANGE + "Foreign Schema [{}] for new initial schema wasn't added to LRU (version {}): " + DIM_GREY + "{}", prefix, repr(foreign_uri), schema_ptr->get_flags(), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr");
						}
					} else {
						foreign_schema_ptr = schema;
						assert(foreign_schema_ptr);
						if (schema_ptr == foreign_schema_ptr || compare_schema(*schema_ptr, *foreign_schema_ptr)) {
							foreign_schema_ptr->set_flags(schema_ptr->get_flags());
							schema_ptr = foreign_schema_ptr;
							L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] for new initial schema already had the same object in the LRU: " + DIM_GREY + "{}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()));
						} else {
							L_SCHEMA("{}" + DARK_RED + "Foreign Schema [{}] for new initial schema couldn't be added to LRU: " + DIM_GREY + "{} ==> {}", prefix, repr(foreign_uri), repr(schema_ptr->to_string()), foreign_schema_ptr ? repr(foreign_schema_ptr->to_string()) : "nullptr");
							schema_ptr = foreign_schema_ptr;
						}
					}
					failure = true;
				}
			}
		}
	}

	co_return std::make_tuple(failure, std::move(schema_ptr), std::move(local_schema_path), std::move(foreign_uri));
}


task::task<std::tuple<std::shared_ptr<const MsgPack>, std::unique_ptr<MsgPack>, std::string>>
SchemasLRU::get(DatabaseHandler* db_handler, const MsgPack* obj)
{
	/**
	 * Returns schema, mut_schema and foreign_uri
	 */
	L_CALL("SchemasLRU::get(<db_handler>, {})", obj ? repr(obj->to_string()) : "nullptr");

	assert(db_handler);
	assert(!db_handler->endpoints.empty());

	bool writable = false;
	const MsgPack* schema_obj = nullptr;
	if (obj && obj->is_map()) {
		const auto it = obj->find(RESERVED_SCHEMA);
		if (it != obj->end()) {
			writable = has_db_writable(db_handler->flags);
			schema_obj = &it.value();
		}
	}

	auto up = co_await _update("GET: ", writable, nullptr, schema_obj, db_handler->endpoints, DB_OPEN, db_handler->context, db_handler->budget, db_handler->bound());
	auto schema_ptr = std::get<1>(up);
	auto foreign_uri = std::get<3>(up);

	if (schema_obj && schema_obj->is_map()) {
		MsgPack o = *schema_obj;
		// Initialize schema (non-foreign, non-recursive, ensure there's "schema"):
		o.erase(RESERVED_FOREIGN);
		auto it = o.find(RESERVED_TYPE);
		if (it != o.end()) {
			auto &type = it.value();
			auto sep_types = required_spc_t::get_types(type.str_view());
			sep_types[SPC_FOREIGN_TYPE] = FieldType::empty;
			type = required_spc_t::get_str_type(sep_types);
		}
		Schema schema(schema_ptr, nullptr, "");
		schema.update(o);
		std::unique_ptr<MsgPack> mut_schema;
		schema.swap(mut_schema);
		if (mut_schema) {
			co_return std::make_tuple(std::move(schema_ptr), std::move(mut_schema), std::move(foreign_uri));
		}
	}

	co_return std::make_tuple(std::move(schema_ptr), nullptr, std::move(foreign_uri));
}


task::task<std::string>
SchemasLRU::metadata_attributes(DatabaseHandler* db_handler)
{
	assert(db_handler);
	assert(!db_handler->endpoints.empty());

	auto [schema_ptr, mut_schema, foreign_uri] = co_await get(db_handler, nullptr);
	const auto path = unsharded_path(db_handler->endpoints[0].path).first;
	if (!foreign_uri.empty() && foreign_uri != default_foreign(path)) {
		MsgPack link({
			{ RESERVED_TYPE, "foreign/object" },
			{ RESERVED_FOREIGN, foreign_uri },
		});
		co_return link.serialize();
	}
	if (compare_schema(*schema_ptr, *Schema::get_initial_schema())) {
		co_return std::string();
	}
	co_return schema_ptr->serialize();
}


task::task<bool>
SchemasLRU::set(DatabaseHandler* db_handler, std::shared_ptr<const MsgPack>& old_schema, const std::shared_ptr<const MsgPack>& new_schema)
{
	L_CALL("SchemasLRU::set(<db_handler>, <old_schema>, {})", new_schema ? repr(new_schema->to_string()) : "nullptr");

	assert(db_handler);
	assert(!db_handler->endpoints.empty());

	bool writable = has_db_writable(db_handler->flags);
	auto up = co_await _update("SET: ", writable, new_schema, nullptr, db_handler->endpoints, db_handler->flags, db_handler->context, db_handler->budget, db_handler->bound(), &old_schema);
	auto failure = std::get<0>(up);
	auto schema_ptr = std::get<1>(up);

	if (failure) {
		old_schema = schema_ptr;
		co_return false;
	}
	co_return true;
}


void
SchemasLRU::updated(const std::string& uri, engine::rev version)
{
	L_CALL("SchemasLRU::updated({}, {})", repr(uri), version);

	if (!version) {
		return;
	}

	std::lock_guard<std::mutex> lk(versions_mtx);
	auto emplaced = versions.emplace(uri, version);
	auto& it = emplaced.first;
	auto& latest_version = it->second;
	if (latest_version < version) {
		latest_version = version;
		if (!emplaced.second) {
			it.relink();
		}
		L_SCHEMA("Schema {} updated schema version! {{latest_version:{}}}", repr(uri), latest_version);
	}
}


std::shared_ptr<const MsgPack>&
SchemasLRU::slot(const std::string& key, std::uint64_t epoch, std::shared_ptr<const MsgPack>& unseen)
{
	if (epoch_.load(std::memory_order_acquire) != epoch) {
		return unseen;
	}
	return schemas[key];
}


void
SchemasLRU::forget(std::string_view path)
{
	L_CALL("SchemasLRU::forget({})", repr(path));

	epoch_.fetch_add(1, std::memory_order_acq_rel);   // before the erase: a load that read before it caches nothing

	const std::string keys[] = {
		std::string(path) + "/",
		default_foreign(path),
	};
	{
		std::lock_guard<std::mutex> lk(schemas_mtx);
		for (const auto& key : keys) {
			schemas.erase(key);
		}
	}
	{
		std::lock_guard<std::mutex> lk(versions_mtx);
		for (const auto& key : keys) {
			versions.erase(key);
		}
	}
}


void
SchemasLRU::cleanup()
{
	L_CALL("SchemasLRU::cleanup()");

	{
		std::lock_guard<std::mutex> lk(schemas_mtx);
		schemas.trim();
	}

	{
		std::lock_guard<std::mutex> lk(versions_mtx);
		versions.trim();
	}
}


std::string
SchemasLRU::__repr__() const
{
	std::lock_guard<std::mutex> versions_lk(versions_mtx);
	return strings::format(STEEL_BLUE + "<SchemasLRU {{versions:{}}}>", versions.size());
}


std::string
SchemasLRU::dump_schemas(int level) const
{
	std::string indent;
	for (int l = 0; l < level; ++l) {
		indent += "    ";
	}

	std::string ret;
	ret += indent;
	ret += __repr__();
	ret.push_back('\n');

	{
		std::lock_guard<std::mutex> schemas_lk(schemas_mtx);
		std::lock_guard<std::mutex> versions_lk(versions_mtx);
		for (auto schema_it = schemas.begin(); schema_it != schemas.end(); ++schema_it) {
			auto& schema = *schema_it;
			ret += indent + indent;
			if (schema.second) {
				engine::rev schema_version = schema.second->get_flags();
				std::string outdated;
				auto version_it = versions.find(schema.first);
				if (version_it != versions.end() && version_it->second > schema_version) {
					if (schema_it.expiration() > std::chrono::steady_clock::now() + 10s) {
						outdated = " " + DARK_STEEL_BLUE + "(outdated)" + STEEL_BLUE;
					} else {
						outdated = " " + DARK_ORANGE + "(outdated)" + STEEL_BLUE;
					}
				}
				ret += strings::format("<Schema {} {{version:{}}}{}>", repr(schema.first), schema_version, outdated);
			} else {
				ret += strings::format("<Schema {} {{version:" + RED + "??" + STEEL_BLUE + "}}>", repr(schema.first));
			}
			ret.push_back('\n');
		}
	}

	return ret;
}
