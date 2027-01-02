/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 * Copyright (c) 2015-2020 Dubalu LLC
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

#include "database/shard.h"

#include <algorithm>              // for std::move
#include <array>                  // for std::array
#include <atomic>                 // for std::atomic
#include <cassert>                // for assert
#include <chrono>                 // for std::chrono::milliseconds
#include <cstdint>                // for std::uint64_t
#include <cstdlib>                // for std::getenv, std::strtoull
#include <exception>              // for std::exception_ptr
#include <stdexcept>              // for std::runtime_error
#include <functional>             // for std::function
#include <limits>                 // for std::numeric_limits
#include <mutex>                  // for std::lock_guard
#include <optional>                // for std::optional
#include <sys/types.h>            // for uint32_t, uint8_t, ssize_t
#include <unistd.h>               // for unlink

#include "at_end.h"               // for at_end::assert_none
#include "database/data.h"        // for Locator
#include "database/flags.h"       // for readable_flags, DB_*
#include "database/pool.h"        // for ShardEndpoint
#include "database/restore_batch.h" // for RestoreBatcher, restore_results
#include "cluster/groups.h"       // for cluster::Groups
#include "cluster/server.h"       // for cluster::Server::stopping
#include "database/shard_group.h" // for ShardGroup, GroupMarker
#include "database/handler.h"     // for committer
#include "database/utils.h"       // for DB_SLOT_VERSION
#include "engine/chores.h"          // for engine::Chores
#include "engine/host.h"            // for engine::Host, engine::sleep_for
#include "engine/open.h"            // for engine::OpenOptions
#include "engine/strata/shard.h"    // for engine::strata::borrow
#include "engine/sync.h"            // for engine::sync_wait
#include "xapiand_exception.h"            // for THROW, Error, MSG_Error, Exception, DocNot...
#include "index_resolver_lru.h"   // for IndexSettings
#include "length.h"               // for serialize_string
#include "log.h"                  // for L_CALL
#include "manager.h"              // for XapiandManager
#include "msgpack.h"              // for MsgPack
#include "random.hh"              // for random_int
#include "repr.hh"                // for repr
#include "reserved/fields.h"      // for ID_FIELD_NAME
#include "serialize.h"             // for Serialize::floating
#include "xapiand_strings.hh"             // for strings::from_delta, strings::format

#ifdef XAPIAND_RANDOM_ERRORS
#include "random.hh"                // for random_real
#include "opts.h"                   // for opts.random_errors_db
#define RANDOM_ERRORS_DB_THROW(error, ...) \
	if (opts.random_errors_db) { \
		auto prob = random_real(0, 1); \
		if (prob < opts.random_errors_db) { \
			throw error(__VA_ARGS__); \
		} \
	}
#else
#define RANDOM_ERRORS_DB_THROW(...)
#endif


// #undef L_DEBUG
// #define L_DEBUG L_GREY
// #undef L_CALL
// #define L_CALL L_STACKED_DIM_GREY
// #undef L_DATABASE
// #define L_DATABASE L_SLATE_BLUE
// #undef L_DATABASE_WRAP_BEGIN
// #define L_DATABASE_WRAP_BEGIN L_DELAYED_100
// #undef L_DATABASE_WRAP_END
// #define L_DATABASE_WRAP_END L_DELAYED_N_UNLOG


// The version a write requires, as its document asks for it in the version slot.
static inline std::optional<engine::rev>
expected_version(const engine::Document& doc)
{
	auto serialized = doc.get_value(DB_SLOT_VERSION);
	if (serialized.empty()) {
		return std::nullopt;
	}
	return Unserialize::version(serialized);
}


// The end of the `n` msgpack values at `p`, or nullptr when they run past `end` or hold an encoding the MsgPack
// tree would not write back as it is (not the shortest form, a float32, a bin or an ext): the tree decides those.
static const char*
skip_values(const char* p, const char* end, std::uint64_t n)
{
	auto read = [&](int bytes, std::uint64_t& v) {
		if (end - p < bytes) {
			return false;
		}
		v = 0;
		for (int i = 0; i < bytes; ++i) {
			v = (v << 8) | static_cast<unsigned char>(*p++);
		}
		return true;
	};
	while (n > 0) {
		if (p >= end) {
			return nullptr;
		}
		const auto c = static_cast<unsigned char>(*p++);
		--n;
		std::uint64_t v = 0, skip = 0;
		if (c <= 0x7f || c >= 0xe0) {
			continue;                                         // fixint
		} else if (c <= 0x8f) {
			n += 2 * (c & 0x0f);                              // fixmap
			continue;
		} else if (c <= 0x9f) {
			n += c & 0x0f;                                    // fixarray
			continue;
		} else if (c <= 0xbf) {
			skip = c & 0x1f;                                  // fixstr
		} else {
			switch (c) {
				case 0xc0: case 0xc2: case 0xc3:              // nil, false, true
					continue;
				case 0xcb:                                    // float64
					skip = 8;
					break;
				case 0xcc: case 0xcd: case 0xce: case 0xcf: { // uint8-64, written only past the shorter forms
					const int bytes = 1 << (c - 0xcc);
					if (!read(bytes, v) || (bytes == 1 ? v < 0x80 : v >> (4 * bytes) == 0)) {
						return nullptr;
					}
					continue;
				}
				case 0xd0: case 0xd1: case 0xd2: case 0xd3: { // int8-64: negative, past the shorter forms
					const int bytes = 1 << (c - 0xd0);
					if (!read(bytes, v)) {
						return nullptr;
					}
					const auto d = static_cast<std::int64_t>(v << (64 - 8 * bytes)) >> (64 - 8 * bytes);
					const auto shorter = bytes == 1 ? std::int64_t{-32} : -(std::int64_t{1} << (4 * bytes - 1));
					if (d >= shorter) {
						return nullptr;
					}
					continue;
				}
				case 0xd9:                                    // str8, 16, 32
					if (!read(1, skip) || skip < 32) {
						return nullptr;
					}
					break;
				case 0xda:
					if (!read(2, skip) || skip < 0x100) {
						return nullptr;
					}
					break;
				case 0xdb:
					if (!read(4, skip) || skip < 0x10000) {
						return nullptr;
					}
					break;
				case 0xdc: case 0xde:                         // array16, map16
					if (!read(2, v) || v < 16) {
						return nullptr;
					}
					n += c == 0xde ? 2 * v : v;
					continue;
				case 0xdd: case 0xdf:                         // array32, map32
					if (!read(4, v) || v < 0x10000) {
						return nullptr;
					}
					n += c == 0xdf ? 2 * v : v;
					continue;
				default:
					return nullptr;
			}
		}
		if (static_cast<std::uint64_t>(end - p) < skip) {
			return nullptr;
		}
		p += skip;
	}
	return p;
}


// What patch_version found in a record's main object.
enum class Patched { absent, patched, other };


// The packed `object` with its top-level `_version` value replaced by `version` into `out`, the bytes the MsgPack tree
// writes for that edit; `absent` when it has no `_version`, `other` when only the tree can say (not a map of distinct
// string keys, or an encoding skip_values refuses).
static Patched
patch_version(std::string_view object, std::uint64_t version, std::string& out)
{
	const char* p = object.data();
	const char* end = p + object.size();
	if (p == end) {
		return Patched::other;
	}
	const auto c = static_cast<unsigned char>(*p++);
	std::uint64_t pairs = 0;
	if (c >= 0x80 && c <= 0x8f) {
		pairs = c & 0x0f;
	} else if (c == 0xde || c == 0xdf) {
		const int bytes = c == 0xde ? 2 : 4;
		if (end - p < bytes) {
			return Patched::other;
		}
		for (int i = 0; i < bytes; ++i) {
			pairs = (pairs << 8) | static_cast<unsigned char>(*p++);
		}
		if (pairs < (c == 0xde ? 16U : 0x10000U)) {
			return Patched::other;
		}
	} else {
		return Patched::other;
	}
	std::array<std::string_view, 64> keys;
	if (pairs > keys.size()) {
		return Patched::other;
	}
	const char* value = nullptr;
	const char* value_end = nullptr;
	for (std::uint64_t k = 0; k < pairs; ++k) {
		const char* key = p;
		if (p == end) {
			return Patched::other;
		}
		const auto kc = static_cast<unsigned char>(*key);
		if (!((kc >= 0xa0 && kc <= 0xbf) || (kc >= 0xd9 && kc <= 0xdb))) {
			return Patched::other;   // a key that is not a string: the tree throws
		}
		p = skip_values(p, end, 1);
		if (p == nullptr) {
			return Patched::other;
		}
		const std::size_t header = kc <= 0xbf ? 1 : 1 + (std::size_t{1} << (kc - 0xd9));
		keys[k] = std::string_view(key + header, static_cast<std::size_t>(p - key) - header);
		for (std::uint64_t j = 0; j < k; ++j) {
			if (keys[j] == keys[k]) {
				return Patched::other;   // a repeated key: the tree keeps the last value in the first's place
			}
		}
		const char* at = p;
		p = skip_values(p, end, 1);
		if (p == nullptr) {
			return Patched::other;
		}
		if (keys[k] == VERSION_FIELD_NAME) {
			value = at;
			value_end = p;
		}
	}
	if (p != end) {
		return Patched::other;
	}
	if (value == nullptr) {
		return Patched::absent;
	}
	struct Sink {
		std::string& s;
		void write(const char* data, std::size_t size) { s.append(data, size); }
	};
	out.clear();
	out.reserve(object.size() + 8);
	out.append(object.data(), static_cast<std::size_t>(value - object.data()));
	Sink sink{out};
	msgpack::packer<Sink>(sink).pack_uint64(version);
	out.append(value_end, static_cast<std::size_t>(end - value_end));
	return Patched::patched;
}


// The record a write stores (D3.3): `record` with the write's new version embedded, the record compressed once;
// none when it stays as it is. The version is patched into the packed object; the MsgPack tree edits the objects
// patch_version leaves to it (and all of them under the test seam).
static std::optional<std::string>
finalise_write(std::string_view record, const engine::WriteResult& info)
{
	Data data{std::string(record)};
	const auto* main_locator = data.get("");
	const bool raw = main_locator != nullptr && main_locator->type == Locator::Type::inplace;   // prepare leaves it raw
	std::string patched;
	auto found = Patched::other;
	if (main_locator != nullptr && !ShardEndpoint::seam_finalise_tree.load(std::memory_order_relaxed)) {
		found = patch_version(main_locator->data(), info.version, patched);
	}
	switch (found) {
		case Patched::patched:
			data.update("", std::move(patched));
			break;
		case Patched::absent:
			if (!raw) {
				return std::nullopt;
			}
			data.update("", std::string(main_locator->data()));
			break;
		case Patched::other: {
			bool data_modified = false;
			auto data_obj = data.get_obj();
			auto it = data_obj.find(VERSION_FIELD_NAME);
			if (it != data_obj.end()) {
				auto& value = it.value();
				value = info.version;
				data_modified = true;
			}
			if (!data_modified && !raw) {
				return std::nullopt;
			}
			data.set_obj(data_obj);
			break;
		}
	}
	data.flush();
	return data.serialize();
}


// A RESTORE's write prepared in the turn's ordering pass and encoded after it (indexing-throughput T3): what prepare
// decided and the blobs its command carries; the document stays where the slice holds it.
struct DeferredWrite {
	engine::PreparedWrite prepared;
	std::vector<CommandBlob> blobs;
	bool finalised = false;   // prepare finalised it (seam_finalise_in_prepare)
};


/*
 *  ____        _        _                    _____           _             _       _
 * |  _ \  __ _| |_ __ _| |__   __ _ ___  ___| ____|_ __   __| |_ __   ___ (_)_ __ | |_
 * | | | |/ _` | __/ _` | '_ \ / _` / __|/ _ \  _| | '_ \ / _` | '_ \ / _ \| | '_ \| __|
 * | |_| | (_| | || (_| | |_) | (_| \__ \  __/ |___| | | | (_| | |_) | (_) | | | | | |_
 * |____/ \__,_|\__\__,_|_.__/ \__,_|___/\___|_____|_| |_|\__,_| .__/ \___/|_|_| |_|\__|
 *                                                             |_|
 * the parts that touch the engine and the group
 */

ShardEndpoint::ShardEndpoint(DatabasePool& database_pool_, std::string_view path_) :
	Endpoint(path_),
	database_pool(database_pool_),
	revision(0),
	chores(std::make_unique<IndexChores>(*database_pool_.work_pool_)),
	modified(false),
	applied_(0)
{
}


std::string
ShardEndpoint::outstanding()
{
	if (!turn.try_lock()) {
		return "the turn is held or awaited";
	}
	turn.unlock();
	return {};
}


ShardEndpoint::~ShardEndpoint()
{
	at_end::assert_none("ShardEndpoint", outstanding());
	if (group_) {
		database_pool.measure_closed(path, *group_);   // an open that failed past its listing
	}
}


// The open's catch-up reads, on the chore, the chunked commands still open and the id counter the log holds.
void
ShardEndpoint::ready_at(const ShardGroupState& state, prospect::index& applied, std::vector<std::uint64_t>& left_open, std::string& high)
{
	left_open.clear();
	high.clear();
	for (const auto& chunked : state.open) {
		left_open.push_back(chunked.first);
	}
	if (const auto it = applied.metadata().find(std::string(ID_HIGH_METADATA)); it != applied.metadata().end()) {
		high = it->second;
	}
}


// The id counter raised to the log's at a ready point: a follower's applies do not raise it.
void
ShardEndpoint::raise_to_log(const std::string& high)
{
	if (!high.empty()) {
		const auto logged = MsgPack::unserialize(high).u64();
		if (logged > id_high_) {
			id_high_ = logged;
			id_high_moved_ = true;
		}
	}
	id_high_logged_ = id_high_;
}


// Under the turn, before a write issues an id or proposes: the ready point of the term this replica leads in, run
// once per term (a lone LOCAL voter's never moves); a replica that does not lead refuses not_leader with its hint.
task::task<void>
ShardEndpoint::ensure_ready()
{
	if (!group_ || ready_in_turn_ || (ready_term_ != 0 && group_->marker.cluster == LOCAL_CLUSTER)) {
		co_return;
	}
	leadership_reads.fetch_add(1, std::memory_order_relaxed);
	const auto lead = co_await leadership(*group_);
	if (lead.term == 0) {
		throw NotLeader(lead.leader, "The shard's replica here does not lead its group");
	}
	if (lead.term == ready_term_) {
		co_return;
	}
	if (group_->marker.cluster != LOCAL_CLUSTER) {
		L_NOTICE("The index {} leads its group in term {}: its ready point runs (last in term {})", repr(to_string()), lead.term, ready_term_);
	}
	auto left_open = std::make_shared<std::vector<std::uint64_t>>();
	auto high = std::make_shared<std::string>();
	const auto term = co_await ready_point(*group_,
		[this, left_open, high](const ShardGroupState& state, prospect::index& applied) {
			ready_at(state, applied, *left_open, *high);
		},
		[left_open] { return *left_open; });
	raise_to_log(*high);
	ready_term_ = term;
}


void
ShardEndpoint::note_failure(const engine::Error& error) noexcept
{
	switch (error.kind) {
		case engine::errc::closed:
		case engine::errc::reopen:
		case engine::errc::corrupt:
		case engine::errc::database:
			stale_.store(true, std::memory_order_release);
			break;
		default:
			break;
	}
}


// The largest id a float `_id` holds with every integer below it: 2^53.
inline constexpr std::uint64_t MAX_FLOAT_ID = std::uint64_t{1} << 53;

// An issued numeric id's changes to a new document, as the write's arguments (D3.3): its stored `_id` (in its
// placeholder's type) in `args.record`, its id slot, and its key, returned, which is the one a PUT of that id names
// (an integer's and an equal float's are one), so the log and the stored data carry the id too. The record stays
// raw for finalise_write to compress once.
static std::string
issue_id(const engine::Document& doc, std::uint64_t issued, engine::WriteArgs& args)
{
	Data data{std::string(doc.get_data())};
	auto obj = data.get_obj();
	if (auto it = obj.find(ID_FIELD_NAME); it != obj.end()) {
		auto& value = it.value();
		switch (value.get_type()) {
			case MsgPack::Type::POSITIVE_INTEGER:
				value = issued;
				break;
			case MsgPack::Type::NEGATIVE_INTEGER:
				value = static_cast<int64_t>(issued);
				break;
			case MsgPack::Type::FLOAT:
				if (issued > MAX_FLOAT_ID) {
					throw engine::Error(engine::errc::invalid, "No numeric id is left to issue");
				}
				value = static_cast<double>(issued);
				break;
			default:
				break;
		}
		data.set_obj(obj, false);
		data.flush();
		args.record = data.serialize();
	}
	args.id_slot = Serialize::positive(issued);  // the id slot's value, as index_item gives it
	return numeric_key(issued);
}


void
ShardEndpoint::raise_id_high(std::uint64_t id) noexcept
{
	if (id > id_high_) {
		id_high_ = id;
		id_high_moved_ = true;
	}
}


namespace {

bool
has_bundle_files(kronuz::journal::IO& directory)
{
	for (auto cursor = directory.scan_directory(); auto name = cursor->next();) {
		if (name->starts_with(strata::group::bundle_detail::prefix)) {
			return true;
		}
	}
	return false;
}

// Whether the index holds state: strata applied a log position, or the file set has files.
bool
holds_state(kronuz::journal::IO& directory, prospect::index& index)
{
	return index.applied().index != 0 || has_bundle_files(directory);
}


// The debounce's own call (committer_commit), run on the control loop that posted it.
task::task<void>
fire_autocommit(Endpoint endpoint)
{
	committer_commit(std::move(endpoint));
	co_return;
}

}  // namespace


// Schedules the owed checkpoint's autocommit (docs/mechanisms/shard-checkpoint.md), never on the caller's thread:
// `now` posted to the control loop, else on the debounce. A refusal means the stop began (the control cleared, the
// debounce stopped): it schedules nothing, and the close checkpoints what applied.
static void
owe_autocommit(DatabasePool& pool, const Endpoint& endpoint, bool now)
{
	if (!now) {
		(void)XapiandManager::schedule_autocommit(endpoint);
		return;
	}
	auto fire = fire_autocommit(endpoint);
	(void)pool.post_detached(fire);
}


// The open's work (open_payload, x-pool D6), in the catalog's open chore with the slot `opening`: nobody else is on
// the index, so the open holds no turn and runs its chores inline. The engine then takes the index's chores, and the
// group recovers last. A throw fails the open, and the catalog destroys this entry, then the index.
void
ShardEndpoint::open_blocking(kronuz::journal::IO& directory, prospect::index& index)
{
	L_CALL("ShardEndpoint::open_blocking()");

	L_DATABASE("Opening shard {}", repr(to_string()));

	engine::OpenOptions options;
	options.chores = &engine::inline_chores();
	options.host = true;
	options.background = &database_pool.executor();
	index_ = &index;
	readers_ = index.reader();
	engine_ = engine::strata::borrow(index, readers_, path, options);

	{
		std::lock_guard<std::mutex> lk(mtx);
		uuid_ = engine_->uuid();
	}
	set_revision(engine_->revision());
	modified.store(false, std::memory_order_relaxed);
	{
		// The id counter as the last commit left it; the group's catch-up below raises it to the log's.
		const auto stored = engine::sync_wait(engine_->metadata(std::string(ID_HIGH_METADATA)));
		id_high_ = stored.empty() ? 0 : MsgPack::unserialize(stored).u64();
		id_high_moved_ = false;
	}

	engine_->use_chores(chores.get());

	// The group last: it recovers on the index as the open left it (D169), and its failed open fails this one.
	if (auto* groups = database_pool.groups()) {
		// The marker names the group (D3): a new index with none founds it now, before its row.
		std::optional<GroupMarker> marker;
		if (auto io = database_pool.marker_io(path)) {
			marker = read_marker(*io);
		}
		if (marker && marker->state != GroupMarker::State::live) {
			throw engine::Error(engine::errc::not_available, "The index " + to_string() + " is being deleted");
		}
		if (!marker) {
			if (holds_state(directory, index)) {
				const auto reason = "The index " + to_string() + " holds state but no group marker: restore it from a dump";
				L_ERR("{}", reason);
				throw engine::Error(engine::errc::corrupt, reason);
			}
			marker = database_pool.found(path, cluster::unrequested);   // the open is shared work: each pin bounds its own wait (D208)
		}
		refuse_without_journal(*groups, *marker, directory, index);
		group_ = std::make_unique<ShardGroup>(*groups, *marker, database_pool.take_closed(marker->group), directory, index, database_pool.log_bytes());
		auto* eng = &dynamic_cast<engine::strata::Shard&>(*engine_);
		group_->app.applied = [eng] { eng->applied_by_group(); };
		group_->app.freed = [this] {
			// A position of the commits with no turn: it owes a checkpoint; the next write's, or the reopen, unlinks the file.
			freed_.fetch_add(1);
			applied_.fetch_add(1);
			modified.store(true);
			XapiandManager::schedule_autocommit(*this);
		};
		group_->owe = [this](bool now) {
			// Past half the log's bound, at any role: the autocommit, whose end owes it again while the log is past half
			// (docs/mechanisms/shard-checkpoint.md).
			L_INFO("The index {} owes a checkpoint: {} bytes and {} entries applied past its last", repr(to_string()),
				group_->log_bytes(), group_->log_entries());
			applied_.fetch_add(1);
			modified.store(true);
			owe_autocommit(database_pool, *this, now);
		};
		group_->on_checkpoint = [eng] { eng->checkpointed(); };
		group_->checkpoint_in_turn = [this](task::cancel_token cancel) { return checkpoint_in_turn(std::move(cancel)); };
		std::uint64_t recovered_bundle = 0, recovered_head = 0;   // P_b and P_H (replication-group.md, "Recovery")
		try {
			group_->group.open_blocking();
			// Read before the open lists the index: no checkpoint moves them yet.
			recovered_bundle = group_->group.recovered().position;
			recovered_head = group_->group.durable_head().index;
			group_chores_on();
			group_->stored();
			if (DatabasePool::create_step) {
				DatabasePool::create_step("row", path);
			}
			database_pool.listed_live(marker->group);   // L3: the row exists and the group is stored
			database_pool.measure_open(path, *group_);
			group_->settled(false);   // a replay past half owes a checkpoint, which the listed index can now take
		} catch (const strata::group::group_fenced& exc) {
			// strata fenced its own open before the file set's recovery (an index older than its journal's bundle,
			// P_b > P_H) and tore the group down: nothing was written, and every open refuses the same way.
			group_.reset();
			L_ERR("The index {} refuses to open: {}", repr(to_string()), exc.what());
			throw engine::Error(engine::errc::corrupt, "The index " + to_string() + " refuses to open: " + exc.what());
		}
		try {
			if (group_->group.damaged()) {
				throw engine::Error(engine::errc::corrupt, group_->group.damage_reason());
			}
			// What the log committed before the open is applied before anything is served, and reads see it; the id
			// counter is the log's.
			std::vector<std::uint64_t> left_open;
			std::string high;
			std::uint64_t term = 0;
			try {
				term = group_->catch_up([&](const ShardGroupState& state, prospect::index& applied) {
					ready_at(state, applied, left_open, high);
				});
			} catch (const NotLeader&) {
				// A replica that does not lead keeps its group open and serves what it applied; its ready point is owed
				// to its first write in a term it leads (ensure_ready).
				if (!group_->group.readable()) {
					L_INFO("The index {} serves while it replays to strata's durable head {} from its bundle at {}: its stored "
						"blobs wait for the replay", repr(to_string()), recovered_head, recovered_bundle);
				}
				return;
			}
			// The ready point (A9): the chunked commands this term's earlier proposers left open are aborted.
			group_->abort_open(left_open);
			raise_to_log(high);
			id_high_moved_ = false;
			ready_term_ = term;
			if (group_->marker.cluster != LOCAL_CLUSTER) {
				L_NOTICE("The index {} leads its group in term {}: its ready point ran at the open", repr(to_string()), term);
			}
		} catch (...) {
			refuse_opened_group(std::current_exception());
		}
	}
}




// An index that holds state (strata applied a log position, or the file set has files) whose group the journal does
// not hold: its journal was lost or moved. A new group would restart the log and the file set over that state
// (deleting its blob volumes, writing new records where old locators point), so the open refuses and touches nothing.
void
ShardEndpoint::refuse_without_journal(cluster::Groups& groups, const GroupMarker& marker, kronuz::journal::IO& directory, prospect::index& index)
{
	const auto id = marker.group;
	if (groups.holds(id)) {
		return;
	}
	if (!holds_state(directory, index)) {
		return;   // a new index: its group is created
	}
	const auto applied = index.applied().index;
	const bool files = has_bundle_files(directory);
	const auto reason = strings::format("The journal in {} holds no group {:016x} for index {}, which holds state (applied through {}{}): put back the journal this index last stopped with, never an older copy, or restore the index from a dump", repr(groups.directory().string()), id, repr(to_string()), applied, files ? ", blob volumes" : "");
	L_ERR("{}", reason);
	throw engine::Error(engine::errc::corrupt, reason);
}


// After the group's open, a failure (a damaged replica, a catch-up that throws) closes the group on its loop before
// the open fails: the catalog then destroys a group no longer attached. A damaged group's close skips its
// checkpoints; its own error is the damage again, so the refusal names the first cause.
[[noreturn]] void
ShardEndpoint::refuse_opened_group(std::exception_ptr failed)
{
	std::string reason;
	try {
		std::rethrow_exception(failed);
	} catch (const std::exception& exc) {
		reason = exc.what();
	} catch (...) {
		reason = "unknown error";
	}
	if (group_->group.damaged()) {
		reason = group_->group.damage_reason();
	}
	L_ERR("The index {} refuses to open: {}", repr(to_string()), reason);
	database_pool.measure_closed(path, *group_);
	try {
		group_->group.close_blocking();
	} catch (...) {
		// The damage, or a failed checkpoint: the refusal below is the open's answer.
	}
	try {
		group_->closing();  // after the close, which the transport carries (cluster-membership.md, "A group's close")
	} catch (...) {
	}
	group_chores_off();
	group_.reset();
	throw engine::Error(engine::errc::corrupt, "The index " + to_string() + " refuses to open: " + reason);
}


// The group's close, once: the pool's shutdown's (close_for_shutdown) or the catalog's close_payload, before the
// index's close. The group checkpoints what it applied and keeps its closed record for a reopen in this process. A
// throw (fenced, a failed checkpoint) leaves its log and last bundle standing. A finishing pool's close stages its
// table record, which the journal host's stop commits with the others' (docs/mechanisms/clean-close.md (c)): a clean
// group's close then writes and syncs nothing.
void
ShardEndpoint::close_group()
{
	if (!group_ || std::exchange(group_closed_, true)) {
		return;
	}
	database_pool.measure_closed(path, *group_);   // the close's checkpoints cover what it applied; a reopen recounts
	auto& group = group_->group;
	struct Off {
		ShardEndpoint& entry;
		~Off() {
			try {
				entry.group_->closing();  // after the close, which the transport carries
			} catch (...) {
			}
			entry.group_chores_off();
		}
	} off{*this};   // a close that throws leaves the group closed too: the index closes regardless
	L_INFO("The index {} closes its group with {} bytes and {} entries applied past its last checkpoint (at most {} bytes)",
		repr(to_string()), group_->log_bytes(), group_->log_entries(), group_->peak_bytes.load(std::memory_order_relaxed));
	group.close_blocking(database_pool.finishing() ? kronuz::journal::Close::deferred : kronuz::journal::Close::now);
	database_pool.keep_closed(group.id(), group.closed_record());
}


// The rule of the pool's shutdown (docs/mechanisms/pool-shutdown.md): a group closes under its index's turn before
// the catalog's close chore takes the chore bit. Its close catches up to the commit index with no peer and idles the
// group's chore, so no apply reads off the lease (strata index.hh, check_in) while the close's chores run. The turn
// skips the ack=none barrier, which at a leader of several copies waits for a quorum.
task::task<bool>
ShardEndpoint::close_for_shutdown(task::cancel_token cancel)
{
	if (!group_) {
		co_return true;
	}
	Turn turn;
	try {
		turn = co_await take_turn(DB_WRITABLE, cluster::unrequested, std::move(cancel), TurnUse::shutdown);
	} catch (const task::cancelled&) {
	} catch (const engine::Error& exc) {
		if (exc.kind != engine::errc::busy) {
			throw;
		}
	}
	if (!turn) {
		co_return false;   // its holder still has it
	}
	close_group();   // blocks the closer's thread, a sync_wait's, on the group's loop and chore
	co_return true;
}


engine::Chores&
ShardEndpoint::index_chores() noexcept
{
	return group_chores_ ? static_cast<engine::Chores&>(*group_chores_) : *chores;
}


void
ShardEndpoint::group_chores_on()
{
	group_chores_ = std::make_unique<GroupChores>(group_->chore());
	engine_->use_chores(group_chores_.get());
}


void
ShardEndpoint::group_chores_off() noexcept
{
	engine_->use_chores(chores.get());
	group_chores_.reset();
}


ShardEndpoint::InlineEngine::InlineEngine(ShardEndpoint& entry, const char* why) :
	entry_(entry),
	blocking_(why)
{
	entry_.engine_->use_chores(&engine::inline_chores());
	engines_inline_.fetch_add(1, std::memory_order_relaxed);
}


ShardEndpoint::InlineEngine::~InlineEngine()
{
	entry_.engine_->use_chores(&entry_.index_chores());
	engines_inline_.fetch_sub(1, std::memory_order_relaxed);
}


// The catalog's commit chore (x-pool D7): no pin is held, so the turn is free, and the engine's chores run inline,
// since this runs in a chore of the pool its group is on.
void
ShardEndpoint::commit_blocking()
{
	L_CALL("ShardEndpoint::commit_blocking()");

	if (group_closed_) {
		return;   // the group's close checkpointed what it could; what it did not, its log replays at the next open
	}
	if (group_chores_) {
		// An open group owns its durability: commit_group, the ordered path, runs once the chore's lease is released;
		// a finished merge's output alone goes through the same checkpoint, the autocommit's settle_merges.
		if (modified.load() || index_->merge_output_unsynced()) {
			(void)(schedule_group_commit ? schedule_group_commit(*this) : XapiandManager::schedule_autocommit(*this));
		}
		return;
	}
	if (!modified.load()) {
		// Nothing applied since the last commit: no revision (C25). A finished merge's output is all
		// the index has to sync, which its commit does without a new revision.
		if (index_->merge_output_unsynced()) {
			index_->commit();
		}
		return;
	}
	const bool locked = turn.try_lock();
	assert(locked && "the catalog's commit chore runs with no pin, so with no turn held");
	struct Unlock {
		ShardEndpoint& entry;
		bool locked;
		~Unlock() {
			if (locked) {
				entry.turn.unlock();
			}
		}
	} unlock{*this, locked};
	InlineEngine inline_engine(*this, "the catalog's commit chore runs on a worker");
	engine::sync_wait(do_commit(*engine_));
	if (freed_.load() != freed_covered_) {
		modified.store(true);   // a freed file owes a group checkpoint (commit_group's); strata unlinks it one later
		return;
	}
	committed_ = applied_.load();
}


/*
 * Commit: one at a time, coalesced by position.
 */

// A joiner awaits its own wake, which the flight's end or the joiner's bound or token sets, whichever comes first.
struct ShardEndpoint::CommitFlight {
	std::uint64_t covers = 0;  // the writes applied when the commit started
	bool skipped = false;      // its turn skipped the ack=none barrier (the autocommit's, D1): no `any` commit joins it
	std::vector<std::shared_ptr<task::event>> wakes;   // the joiners waiting, under the endpoint's mtx
	bool ended = false;        // under the endpoint's mtx, after error and changed
	std::exception_ptr error;
	bool changed = false;
};


// A test's switch (XAPIAND_OWED_CHECKPOINT_FAILS_ONCE): the first owed checkpoint's turn in the process fails, a
// non-busy error before the checkpoint, as a barrier refused on a lost lead does.
static bool
owed_checkpoint_fails()
{
	static const bool armed = std::getenv("XAPIAND_OWED_CHECKPOINT_FAILS_ONCE") != nullptr;
	static std::atomic<bool> thrown{false};
	return armed && !thrown.exchange(true);
}


// A test's switch (XAPIAND_SKIPPED_FLIGHT_HOLD_MS): how long the autocommit's commit flight whose turn skipped its
// ack=none barrier waits, published, before its checkpoint (on the control loop's timers), so a request's commit issued
// meanwhile meets it in flight.
static std::chrono::milliseconds
skipped_flight_hold()
{
	static const auto hold = [] {
		const char* text = std::getenv("XAPIAND_SKIPPED_FLIGHT_HOLD_MS");
		return std::chrono::milliseconds(text != nullptr ? std::strtoull(text, nullptr, 10) : 0);
	}();
	return hold;
}


task::task<bool>
ShardEndpoint::commit(int flags, cluster::WaitBound bound, task::cancel_token cancel, TurnUse use)
{
	L_CALL("ShardEndpoint::commit(({}))", readable_flags(flags));

	if (!modified.load()) {
		L_DATABASE("Commit on shard {} was discarded, because there are not changes", repr(to_string()));
		co_return false;
	}

	// The caller's writes were all applied before this call: a commit that began after they were, and has
	// not finished, covers them. One that began earlier may not, so the caller waits for its own turn.
	const auto mine = applied_.load();
	std::shared_ptr<CommitFlight> joined;
	auto wake = std::make_shared<task::event>();
	{
		std::lock_guard<std::mutex> lk(this->mtx);
		if (commit_flight_ && commit_flight_->covers >= mine && (use == TurnUse::chore || !commit_flight_->skipped)) {
			joined = commit_flight_;
			joined->wakes.push_back(wake);
		}
	}
	if (joined) {
		// The flight is another holder's (the autocommit's, `unrequested`): this call waits for it as it would for the
		// turn, by turn_deadline(bound) or `cancel`, and the flight goes on without it.
		{
			std::optional<task::deadline<engine::Host>> expiry;
			task::cancel_token token = cancel;
			if (auto* host = engine::Host::current()) {
				expiry.emplace(*host, turn_deadline(bound), cancel);
				token = expiry->token();
			}
			task::cancel_callback leave(token, [w = wake.get()] { w->set(); });
			co_await *wake;
		}
		bool ended = false;
		{
			std::lock_guard<std::mutex> lk(this->mtx);
			ended = joined->ended;
			if (!ended) {
				std::erase(joined->wakes, wake);
			}
		}
		if (!ended) {
			if (cancel.requested()) {
				throw task::cancelled{};
			}
			throw engine::Error(engine::errc::busy, "The index is busy: the commit it joined did not end in time");
		}
		if (joined->error) {
			std::rethrow_exception(joined->error);
		}
		co_return joined->changed;
	}

	auto turn_ = co_await take_turn(flags, bound, std::move(cancel), use);
	if (group_ && group_->owed.load() && owed_checkpoint_fails()) {
		throw std::runtime_error("The owed checkpoint fails once (XAPIAND_OWED_CHECKPOINT_FAILS_ONCE)");
	}
	if (committed_ >= mine || !modified.load()) {
		co_return false;  // a commit that ran while this one waited covers it
	}
	auto flight = std::make_shared<CommitFlight>();
	flight->covers = applied_.load();
	flight->skipped = unapplied_;   // still set under the turn: take_turn skipped its barrier
	{
		std::lock_guard<std::mutex> lk(this->mtx);
		commit_flight_ = flight;
	}
	std::exception_ptr error;
	bool changed = false;
	try {
		if (const auto hold = skipped_flight_hold(); use == TurnUse::chore && flight->skipped && hold.count() != 0) {
			L_INFO("The index {} holds its skipped commit flight for {} ms (XAPIAND_SKIPPED_FLIGHT_HOLD_MS)", repr(to_string()),
				hold.count());
			(void)co_await task::sleep_for(hold, task::cancel_token{});
		}
		changed = group_ ? co_await commit_group() : co_await do_commit(*engine_);
		committed_ = flight->covers;
	} catch (const engine::Error& exc) {
		note_failure(exc);
		error = std::current_exception();
	} catch (...) {
		error = std::current_exception();
	}
	std::vector<std::shared_ptr<task::event>> wakes;
	{
		std::lock_guard<std::mutex> lk(this->mtx);
		commit_flight_.reset();
		flight->error = error;
		flight->changed = changed;
		flight->ended = true;
		wakes.swap(flight->wakes);
	}
	for (auto& joiner : wakes) {
		joiner->set();
	}
	if (error) {
		std::rethrow_exception(error);
	}
	co_return changed;
}


// A test's switch (XAPIAND_COMMIT_PAST_BUNDLE): each checkpoint a commit or a merge's settle takes commits strata at the
// group's applied head on its chore and publishes no bundle, as a checkpoint whose publication a kill or a refusal cut
// leaves: strata's durable head past the last bundle (P_H > P_b), which the reopen replays. A commit's cuts the measure,
// so nothing owes again.
static bool
commit_past_bundle()
{
	static const bool armed = std::getenv("XAPIAND_COMMIT_PAST_BUNDLE") != nullptr;
	return armed;
}


task::task<bool>
ShardEndpoint::commit_group()
{
	if (!modified.load()) {
		co_return false;
	}
	auto& eng = dynamic_cast<engine::strata::Shard&>(*engine_);
	const auto covers = applied_.load();
	const auto freed = freed_.load();
	const bool owed = group_->owed.load();
	try {
		if (commit_past_bundle()) {
			const auto bytes = group_->applied_bytes.load();
			const auto entries = group_->applied_entries.load();
			std::uint64_t head = 0, bundle = 0;
			co_await index_chores().run(engine::ChoreClass::flush, [&] {
				index_->check_in();
				index_->commit();
				head = group_->group.applied();
				bundle = group_->group.recovered().position;
				group_->on_checkpoint();
			});
			group_->cut(bytes, entries);
			L_INFO("The index {} commits strata at {} past its last bundle at {} (XAPIAND_COMMIT_PAST_BUNDLE)", repr(to_string()),
				head, bundle);
		} else {
			co_await checkpoint(*group_);
		}
	} catch (...) {
		eng.rethrow_failure();   // a fenced index is the catalog's to replace (x-pool D2)
	}
	if (owed) {
		// `unapplied_` still set under the turn: take_turn skipped its ack=none barrier (D1).
		L_INFO("The index {} checkpointed what it owed: {} bytes applied past it{}", repr(to_string()), group_->log_bytes(),
			unapplied_ ? ", its ack=none barrier skipped" : "");
	}
	freed_covered_ = freed;
	modified.store(applied_.load() != covers);   // a file freed meanwhile (app.freed) owes the next checkpoint
	set_revision(eng.revision());
	group_checkpoints.fetch_add(1, std::memory_order_relaxed);
	co_return true;
}


task::task<void>
ShardEndpoint::checkpoint_in_turn(task::cancel_token cancel)
{
	auto turn_ = co_await take_turn(DB_WRITABLE, cluster::unrequested, std::move(cancel));
	co_await checkpoint(*group_);
}


task::task<bool>
ShardEndpoint::settle_merges(int flags)
{
	L_CALL("ShardEndpoint::settle_merges(({}))", readable_flags(flags));

	auto turn_ = co_await take_turn(flags, cluster::unrequested, {}, TurnUse::chore);
	// A merge's output commits alone (no revision, C25) only where nothing else is uncommitted: under an open group, at
	// the head its last checkpoint published. The group's chore runs no apply meanwhile.
	const auto settle = [this] {
		if (index_->merge_output_unsynced() && (!group_ || group_->group.applied() <= group_->checkpointed.load(std::memory_order_acquire))) {
			index_->commit();
		}
		return index_->merges_pending() != 0 || index_->merge_output_unsynced();
	};
	bool pending = false;
	bool owed = false;
	co_await index_chores().run(engine::ChoreClass::flush, [&] {
		index_->check_in();   // publishes the merges that finished
		pending = settle();
		owed = group_ && index_->merge_output_unsynced();
	});
	if (owed && commit_past_bundle()) {
		// The switch's checkpoint: strata commits the output and every entry applied, and no bundle publishes.
		std::uint64_t head = 0, bundle = 0;
		co_await index_chores().run(engine::ChoreClass::flush, [&] {
			index_->commit();
			head = group_->group.applied();
			bundle = group_->group.recovered().position;
			pending = settle();
		});
		L_INFO("The index {} commits a merge's output at {} past its last bundle at {} (XAPIAND_COMMIT_PAST_BUNDLE)",
			repr(to_string()), head, bundle);
	} else if (owed) {
		// Entries applied past the last checkpoint: the group's checkpoint publishes them, its commit the output too.
		co_await checkpoint(*group_);
		co_await index_chores().run(engine::ChoreClass::flush, [&] { pending = settle(); });
	}
	co_return pending;
}


task::task<bool>
ShardEndpoint::do_commit(engine::Shard& eng)
{
	L_CALL("ShardEndpoint::do_commit()");

	if (!modified.load()) {
		co_return false;
	}

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	const auto prior_revision = eng.revision();
	if (id_high_moved_ && !group_) {
		co_await eng.set_metadata(std::string(ID_HIGH_METADATA), MsgPack(id_high_).serialize());  // durable with its documents
	}
	co_await eng.commit(engine::Transaction::none);
	id_high_moved_ = false;
	modified.store(false, std::memory_order_relaxed);
	const auto current_revision = eng.revision();
	if (prior_revision == current_revision) {
		L_DATABASE("Commit on shard {} was discarded, because it turned out not to change the revision", repr(to_string()));
		co_return false;
	}
	assert(current_revision == prior_revision + 1);
	L_DATABASE("Commit on shard {}: {} -> {}", repr(to_string()), prior_revision, current_revision);
	set_revision(current_revision);
	co_return true;
}


/*
 * The writes. Each runs under the index's turn: its proposal through the group (or the engine's apply without one)
 * and the counters are one unit.
 */

namespace {

// A write's level (D4): `quorum` answers once this replica applied it, with its verdict; `none` once it is placed.
strata::group::ack
ack_of(bool at_placement) noexcept
{
	return at_placement ? strata::group::ack::none : strata::group::ack::quorum;
}

// A turn holder's proposer: an entry's quorum wait ends by `quorum` (the holder's deadline, placed_in_turn), its
// placement by `placed` alone, so an abort after a quorum wait that ended still proposes.
ProposeEntry
in_turn_proposer(ShardGroup& shard_group, task::cancel_token quorum, task::cancel_token placed)
{
	return [&shard_group, quorum = std::move(quorum), placed = std::move(placed)](std::string entry, strata::group::ack level) {
		return propose_entry(shard_group, std::move(entry), level, Proposer::in_turn, level == strata::group::ack::quorum ? quorum : placed);
	};
}

// A command through the shard's group (D3), chunked past the entry limit (D12) with an id of the term the loop sees
// now; each entry proposed on the group's loop, the answer on the caller's scheduler.
task::task<strata::group::answer>
propose(ShardGroup& shard_group, const Command& command, strata::group::ack level, task::cancel_token quorum, task::cancel_token placed)
{
	const auto id = co_await next_chunked_id(shard_group);
	const auto entries = in_turn_proposer(shard_group, std::move(quorum), std::move(placed));
	co_return co_await propose_command(entries, command, id, level);
}

// An upload's final entry (D12): the command of the document that names its blob, proposed once. A second raises
// errc::not_available: the first ended the upload's id whatever it applied.
task::task<strata::group::answer>
propose_upload_command(ShardGroup& shard_group, ChunkedUpload& upload, const Command& command, strata::group::ack level, task::cancel_token quorum, task::cancel_token placed)
{
	if (upload.finished()) {
		throw engine::Error(engine::errc::not_available, "The blob's upload ended: send it again");
	}
	upload.finish();
	const auto entries = in_turn_proposer(shard_group, std::move(quorum), std::move(placed));
	co_return co_await propose_upload_final(entries, upload, command, level);
}

// What the proposer of a write hears once its replica applied it: the verdict's refusal, or the result prepare
// predicted, checked against it.
engine::WriteResult
landed(engine::Shard& eng, const engine::PreparedWrite& prepared, const strata::group::answer& answer)
{
	if (!answer.applied) {
		throw engine::Error(engine::errc::not_available, "The write was not applied: retry it");
	}
	return dynamic_cast<engine::strata::Shard&>(eng).landed(prepared, *answer.applied);
}

// A command write of the id counter's metadata (docs/design/one-id.md).
CommandWrite
id_high_write(std::uint64_t high)
{
	CommandWrite write;
	write.op = CommandOp::set_metadata;
	write.key = std::string(ID_HIGH_METADATA);
	write.document.bytes = MsgPack(high).serialize();
	return write;
}

bool
is_stored(const Locator& locator) noexcept
{
	return locator.type == Locator::Type::stored || locator.type == Locator::Type::lz4_compressed_stored || locator.type == Locator::Type::zstd_compressed_stored;
}

// Whether a document names a stored blob: its record lives in a group's file set, so it needs the index's group.
bool
names_stored(const engine::Document& doc)
{
	const auto bytes = doc.get_data();
	if (bytes.empty()) {
		return false;
	}
	const Data data{std::string(bytes)};
	return std::any_of(data.begin(), data.end(), [](const Locator& locator) { return is_stored(locator); });
}

// A document's new stored blobs as its command's records (D3): each compressed here, at prepare, so every voter
// writes the same bytes, and its locator left a placeholder at volume 0 of the record's codec and size, which apply
// places. A placeholder already at volume 0 is `upload`'s: its record is the upload stream. The placed record is the
// write's `args.record` (D3.3): the document never changes, so a retry stages from it again.
std::vector<CommandBlob>
stage_blobs(const engine::Document& doc, const ChunkedUpload* upload, engine::WriteArgs& args)
{
	std::vector<CommandBlob> blobs;
	std::string bytes(args.record ? std::string_view(*args.record) : doc.get_data());
	if (bytes.empty()) {
		return blobs;
	}
	std::vector<StoredPlace> places;
	{
		const Data data{std::string(bytes)};
		for (const auto& locator : data) {
			if (!is_stored(locator)) {
				continue;
			}
			auto ct_type = locator.ct_type.to_string();
			if (!locator.raw.empty()) {
				Locator packed{locator.ct_type};
				packed.type = Locator::Type::zstd_compressed_stored;
				packed.data(locator.data());
				auto& blob = blobs.emplace_back();
				blob.ct_type = ct_type;
				blob.record.bytes = std::string(packed.raw);
				places.push_back({std::move(ct_type), static_cast<std::uint8_t>(packed.type), 0, 0, blob.record.bytes.size()});
			} else if (locator.volume == 0) {
				if (upload == nullptr) {
					throw engine::Error(engine::errc::invalid, "A stored blob names no record");
				}
				blobs.push_back({std::move(ct_type), upload->record()});
			}
		}
	}
	if (!places.empty()) {
		args.record = place_stored(std::move(bytes), places);
	}
	return blobs;
}

}  // namespace


template <class Propose>
task::task<strata::group::answer>
ShardEndpoint::placed_in_turn(Propose propose)
{
	// A quorum wait ends only at its token (strata group-propose-wait.md): the request's deadline, or `unrequested`'s
	// from here, bounds it even when no quorum and no new leader ever answer it.
	std::optional<task::deadline<engine::Host>> expiry;
	auto quorum = turn_cancel_;
	if (auto* host = engine::Host::current()) {
		expiry.emplace(*host, turn_bound_.deadline(), turn_cancel_);
		quorum = expiry->token();
	}
	try {
		co_return co_await propose(std::move(quorum));
	} catch (const task::cancelled&) {
		unapplied_ = true;
		throw;
	} catch (const engine::Error& exc) {
		if (exc.kind == engine::errc::timeout) {
			unapplied_ = true;   // an unknown outcome (propose_entry): its entry may still apply
		}
		throw;
	}
}


// A test's switch (XAPIAND_TURN_HOLD names a file): a group write that finds the file removes it and waits
// XAPIAND_TURN_HOLD_MS (2000) in its turn, past its schema record read and its prepare, before its proposal.
static std::chrono::milliseconds
turn_hold()
{
	static const char* const path = std::getenv("XAPIAND_TURN_HOLD");
	static const auto hold = [] {
		const char* text = std::getenv("XAPIAND_TURN_HOLD_MS");
		return std::chrono::milliseconds(text != nullptr ? std::strtoull(text, nullptr, 10) : 2000);
	}();
	return path != nullptr && ::unlink(path) == 0 ? hold : std::chrono::milliseconds(0);
}


task::task<strata::group::answer>
ShardEndpoint::propose_in_turn(const Command& command, strata::group::ack level, ChunkedUpload* upload)
{
	return placed_in_turn([this, &command, level, upload](task::cancel_token quorum) {
		return upload != nullptr ? propose_upload_command(*group_, *upload, command, level, std::move(quorum), turn_cancel_)
			: propose(*group_, command, level, std::move(quorum), turn_cancel_);
	});
}


task::task<strata::group::answer>
ShardEndpoint::propose_in_turn(std::string entry, strata::group::ack level)
{
	return placed_in_turn([this, entry = std::move(entry), level](task::cancel_token quorum) mutable {
		return in_turn_proposer(*group_, std::move(quorum), turn_cancel_)(std::move(entry), level);
	});
}


task::task<engine::WriteResult>
ShardEndpoint::write_document(engine::Shard& eng, engine::WriteOp op, engine::docid did, std::string key, engine::Document* doc, engine::WriteArgs args, ChunkedUpload* upload, DeferredWrite* deferred, bool at_placement)
{
	co_await ensure_ready();
	if (group_ == nullptr) {
		if (upload != nullptr || deferred != nullptr || (doc != nullptr && names_stored(*doc))) {
			throw engine::Error(engine::errc::invalid, "A stored blob, a chunked upload or a batch needs the index's group");
		}
		const auto prepared = co_await eng.prepare(op, did, key, doc, std::move(args));
		if (doc == nullptr || prepared.op == engine::WriteOp::none) {
			co_return co_await eng.apply(prepared, doc);
		}
		auto logged = doc->logged(prepared);   // never the pended document (D3.3)
		co_return co_await eng.apply(prepared, &logged);
	}
	auto blobs = doc != nullptr ? stage_blobs(*doc, upload, args) : std::vector<CommandBlob>();
	auto prepared = co_await eng.prepare(op, did, key, doc, std::move(args));
	if (deferred != nullptr) {
		deferred->blobs = std::move(blobs);
		deferred->prepared = std::move(prepared);
		co_return deferred->prepared.result;
	}
	Command command;
	command.writes.push_back(command_write(prepared, doc));
	command.writes.back().blobs = std::move(blobs);
	// The id counter this write moves goes in its command, so it is durable with the document.
	const auto high = std::max(id_high_, op == engine::WriteOp::replace_key ? numeric_id(key) : std::uint64_t{0});
	if (high > id_high_logged_) {
		command.writes.push_back(id_high_write(high));
	}
	const auto level = ack_of(at_placement);
	if (const auto hold = turn_hold(); hold.count() != 0) {
		L_INFO("The index {} holds a write's turn for {} ms before its proposal (XAPIAND_TURN_HOLD)", repr(to_string()), hold.count());
		co_await engine::sleep_for(hold);   // on the host's timers: a debug build's request scheduler has none
	}
	const auto answer = co_await propose_in_turn(command, level, upload);
	id_high_logged_ = std::max(id_high_logged_, high);
	if (at_placement) {
		unapplied_ = true;   // the turn's next holder waits for its apply
		engine::WriteResult placed;
		placed.term = prepared.result.term;   // no docid or version: its verdict is not known yet
		co_return placed;
	}
	co_return landed(eng, prepared, answer);
}


task::task<engine::WriteResult>
ShardEndpoint::do_add(engine::Shard& eng, engine::Document&& doc, bool version_, bool at_placement)
{
	L_CALL("ShardEndpoint::do_add(<doc>, {})", version_);

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	engine::WriteArgs args;
	args.finalise = [](const engine::Document&, std::string_view record, engine::WriteResult& result) { return finalise_write(record, result); };
	if (version_) {
		args.expected_version = expected_version(doc);
	}

	engine::WriteResult info;
	try {
		info = co_await write_document(eng, engine::WriteOp::add, 0, std::string(), &doc, std::move(args), nullptr, nullptr, at_placement);
	} catch (const engine::Error& error) {
		note_failure(error);
		throw;
	}
	applied_.fetch_add(1, std::memory_order_relaxed);
	modified.store(true, std::memory_order_relaxed);
	co_return info;
}


task::task<engine::WriteResult>
ShardEndpoint::do_replace(engine::Shard& eng, engine::docid shard_did, engine::Document&& doc, bool version_, bool must_exist, ChunkedUpload* upload, bool at_placement)
{
	L_CALL("ShardEndpoint::do_replace({}, <doc>, {})", shard_did, version_);

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	engine::WriteResult info;
	info.did = shard_did;

	engine::WriteArgs args;
	args.must_exist = must_exist;
	args.finalise = [](const engine::Document&, std::string_view record, engine::WriteResult& result) { return finalise_write(record, result); };
	if (version_) {
		args.expected_version = expected_version(doc);
	}

	try {
		info = co_await write_document(eng, engine::WriteOp::replace, shard_did, std::string(), &doc, std::move(args), upload, nullptr, at_placement);
	} catch (const engine::Error& error) {
		note_failure(error);
		throw;
	}
	applied_.fetch_add(1, std::memory_order_relaxed);
	modified.store(true, std::memory_order_relaxed);
	co_return info;
}


task::task<engine::WriteResult>
ShardEndpoint::do_replace_term(engine::Shard& eng, const std::string& term, engine::Document&& doc, bool version_, ChunkedUpload* upload, DeferredWrite* deferred, bool at_placement, IdPlacement placement)
{
	L_CALL("ShardEndpoint::do_replace_term({}, <doc>, {})", repr(term), version_);
	co_await ensure_ready();

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	std::string key = term;
	std::uint64_t issued = 0;
	engine::WriteArgs args;
	if (term == NEW_NUMERIC_KEY) {
		// A new numeric id: issued from the counter, in a bucket this shard owns of the shards the handler placed it in
		// (the floor is the other shards' counters).
		issued = next_auto_id(std::max(id_high_, placement.floor), placement.shard, placement.shards);
		if (issued == 0) {
			throw engine::Error(engine::errc::invalid, "No numeric id is left to issue");
		}
		key = issue_id(doc, issued, args);  // before the blobs' push, whose record the log keeps
		raise_id_high(issued);  // taken even if the write fails: a retry gets the next one
	}

	if (version_) {
		args.expected_version = expected_version(doc);
	}
	if (issued != 0 && !args.expected_version) {
		args.expected_version = 0;  // a counter behind an existing id conflicts, never overwrites
	}

	engine::WriteResult info;
	info.term = key;
	if (deferred == nullptr || seam_finalise_in_prepare.load(std::memory_order_relaxed)) {
		args.finalise = [](const engine::Document&, std::string_view record, engine::WriteResult& result) { return finalise_write(record, result); };
	}
	if (deferred != nullptr) {
		deferred->finalised = static_cast<bool>(args.finalise);   // else the slice's encode finalises it
	}
	try {
		info = co_await write_document(eng, engine::WriteOp::replace_key, 0, key, &doc, std::move(args), upload, deferred, at_placement);
	} catch (const engine::Error& error) {
		note_failure(error);
		throw;
	}
	if (issued == 0) {
		raise_id_high(numeric_id(key));  // an explicit numeric id advances the counter past it
	}
	applied_.fetch_add(1, std::memory_order_relaxed);
	modified.store(true, std::memory_order_relaxed);
	co_return info;
}


task::task<void>
ShardEndpoint::do_delete(engine::Shard& eng, engine::docid shard_did, std::optional<engine::rev> expected_, bool at_placement)
{
	L_CALL("ShardEndpoint::do_delete({})", shard_did);

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	try {
		engine::WriteArgs args;
		args.expected_version = expected_;
		co_await write_document(eng, engine::WriteOp::erase, shard_did, std::string(), nullptr, std::move(args), nullptr, nullptr, at_placement);
	} catch (const engine::Error& error) {
		note_failure(error);
		throw;
	}
	applied_.fetch_add(1, std::memory_order_relaxed);
	modified.store(true, std::memory_order_relaxed);
}


task::task<void>
ShardEndpoint::do_delete_term(engine::Shard& eng, const std::string& term, std::optional<engine::rev> expected_, bool at_placement)
{
	L_CALL("ShardEndpoint::do_delete_term({})", repr(term));

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	try {
		engine::WriteArgs args;
		args.expected_version = expected_;
		co_await write_document(eng, engine::WriteOp::erase_key, 0, term, nullptr, std::move(args), nullptr, nullptr, at_placement);
	} catch (const engine::Error& error) {
		note_failure(error);
		throw;
	}
	applied_.fetch_add(1, std::memory_order_relaxed);
	modified.store(true, std::memory_order_relaxed);
}


task::task<void>
ShardEndpoint::do_set_metadata(engine::Shard& eng, const std::string& key, const std::string& value)
{
	L_CALL("ShardEndpoint::do_set_metadata({}, {})", repr(key), repr(value));
	co_await ensure_ready();

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	try {
		if (group_) {
			CommandWrite write;
			write.op = CommandOp::set_metadata;
			write.key = key;
			write.document.bytes = value;
			Command command;
			command.writes.push_back(std::move(write));
			landed(eng, engine::PreparedWrite{}, co_await propose_in_turn(command, strata::group::ack::quorum));
		} else {
			co_await eng.set_metadata(key, value);
		}
	} catch (const engine::Error& error) {
		note_failure(error);
		throw;
	}
	applied_.fetch_add(1, std::memory_order_relaxed);
	modified.store(true, std::memory_order_relaxed);
}


task::task<void>
ShardEndpoint::do_add_spelling(engine::Shard& eng, const std::string& word, engine::termcount freqinc)
{
	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	try {
		co_await eng.add_spelling(word, freqinc);
	} catch (const engine::Error& error) {
		note_failure(error);
		throw;
	}
	applied_.fetch_add(1, std::memory_order_relaxed);
	modified.store(true, std::memory_order_relaxed);
}


task::task<engine::termcount>
ShardEndpoint::do_remove_spelling(engine::Shard& eng, const std::string& word, engine::termcount freqdec)
{
	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	engine::termcount result = 0;
	try {
		result = co_await eng.remove_spelling(word, freqdec);
	} catch (const engine::Error& error) {
		note_failure(error);
		throw;
	}
	applied_.fetch_add(1, std::memory_order_relaxed);
	modified.store(true, std::memory_order_relaxed);
	co_return result;
}


/*
 * The blobs: records apply wrote in the group's file set (D16), read in chores.
 */

std::string
ShardEndpoint::storage_read_blocking(const Locator& locator)
{
	assert(locator.type == Locator::Type::stored || locator.type == Locator::Type::lz4_compressed_stored || locator.type == Locator::Type::zstd_compressed_stored);
	assert(locator.volume != -1);

	if (!group_) {
		throw engine::Error(engine::errc::invalid, "A stored blob needs the index's group");
	}
	auto blob = read_stored(*group_->directory, static_cast<std::uint8_t>(locator.type), static_cast<std::uint64_t>(locator.volume), locator.offset, locator.size);
	return serialize_strings({ locator.ct_type.to_string(), blob });
}



/*
 *   ____  _                   _
 *  / ___|| |__   __ _ _ __ __| |
 *  \___ \| '_ \ / _` | '__/ _` |
 *   ___) | | | | (_| | | | (_| |
 *  |____/|_| |_|\__,_|_|  \__,_|
 *
 */

Shard::Shard(IndexPin pin, int flags_, task::cancel_token cancel_, cluster::WaitBound bound_)
	: pin_(std::move(pin)),
	  pool_(pin_.pool()),
	  path_(pin_->path),
	  flags(flags_),
	  cancel(std::move(cancel_)),
	  bound(bound_)
{
}


Shard::Shard(DatabasePool& pool, std::string path, int flags_, task::cancel_token cancel_, cluster::WaitBound bound_)
	: pool_(&pool),
	  path_(std::move(path)),
	  missing_(true),
	  flags(flags_),
	  cancel(std::move(cancel_)),
	  bound(bound_)
{
}


ShardEndpoint&
Shard::endpoint() const
{
	if (!pin_) {
		if (missing_) {
			throw engine::Error(engine::errc::not_found, "No such database: " + path_);
		}
		throw engine::Error(engine::errc::closed, "Database has been closed");
	}
	return pin_.entry();
}


std::shared_ptr<const Node>
Shard::node() const
{
	return pin_ ? endpoint().node() : Endpoint(path_).node();
}


void
Shard::release() noexcept
{
	// A use ends with no map made outside the index's lease (x-pool D12).
	assert(!pin_ || pin_->index_ == nullptr || pin_->index_->unleased_maps() == 0);
	if (pin_ && pin_->stale_.load(std::memory_order_acquire)) {
		pin_.reopen();   // a write found the index unusable: the catalog replaces it once its holders let go
	}
}


task::task<void>
Shard::ready(bool use)
{
	if (!pin_) {
		pin_ = co_await pool_->pin(Endpoint(path_), flags, bound, cancel, use);
		missing_ = false;
	}
}


engine::Shard&
Shard::engine()
{
	return endpoint().engine();
}


task::task<engine::Shard*>
Shard::engine_for_read()
{
	co_await ready();
	if (has_db_linearizable(flags)) {
		co_await endpoint().caught_up(bound, cancel);   // read=linearizable (D4): every write committed before the read is applied
	}
	co_await endpoint().fresh(flags, bound, cancel);
	co_return &endpoint().engine();
}


task::task<engine::docid>
Shard::written_key(const std::string& term)
{
	co_await ready();
	auto turn = co_await endpoint().take_turn(flags, bound, cancel);
	co_await endpoint().ensure_ready();
	co_return co_await endpoint().engine().written_key(term);
}


task::task<std::pair<engine::doccount, std::uint64_t>>
Shard::written_load()
{
	co_await ready();
	auto turn = co_await endpoint().take_turn(flags, bound, cancel);
	auto& entry = endpoint();
	co_await entry.ensure_ready();
	co_return std::make_pair(co_await entry.engine().written_count(), entry.id_high_);
}


task::task<std::vector<engine::docid>>
Shard::written_keys(const std::vector<std::string>& terms)
{
	co_await ready();
	auto turn = co_await endpoint().take_turn(flags, bound, cancel);
	co_await endpoint().ensure_ready();
	auto& eng = endpoint().engine();
	std::vector<engine::docid> dids;
	dids.reserve(terms.size());
	for (const auto& term : terms) {
		dids.push_back(co_await eng.written_key(term));
	}
	co_return dids;
}


static void schedule_autocommit(const Shard& shard, bool asked = false);


task::task<void>
Shard::apply_slice(engine::Chores& chores, std::vector<SliceWrite>& writes, std::size_t& at, std::chrono::nanoseconds slice, std::unordered_set<std::string>& missed_terms)
{
	L_CALL("Shard::apply_slice(<{} writes>, {})", writes.size(), at);

	assert(is_writable());
	assert(is_write_active());

	if (endpoint().group() != nullptr) {
		try {
			co_await restore_slice(chores, writes, at, slice, missed_terms);
		} catch (...) {
			schedule_autocommit(*this);   // a cut slice's proposed writes still get their autocommit
			throw;
		}
		co_await finish_write(false);
		co_return;
	}

	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto& entry = endpoint();
		co_await chores.run(engine::ChoreClass::flush, [&] {
			ShardEndpoint::InlineEngine inline_engine(entry, "a RESTORE's apply slice writes on a worker in the index's turn");
			if (DocIndexer::seams.throw_in_slice.exchange(false)) {
				throw engine::Error(engine::errc::internal, "Test seam: the apply slice throws");
			}
			auto& eng = entry.engine();
			const auto until = std::chrono::steady_clock::now() + slice;
			const auto first = at;
			const auto limit = DocIndexer::seams.writes_per_slice.load(std::memory_order_relaxed);   // a test's fixed slice
			while (at < writes.size()) {
				auto& write = writes[at++];
				if (missed_terms.count(write.term) != 0) {
					write.missed = true;   // a later write of a term whose document left: in input order, after it
				} else if (const auto& stale_term = DocIndexer::seams.stale_on_term; !stale_term.empty() && write.term.ends_with(stale_term)) {
					const engine::Error error(engine::errc::reopen, "Test seam: a write marks the index stale");
					entry.note_failure(error);
					write.error = std::make_exception_ptr(error);
				} else if (write.shard_did != 0) {
					try {
						write.info = engine::sync_wait(entry.do_replace(eng, write.shard_did, std::move(write.doc), false, true));
					} catch (const engine::Error& error) {
						if (engine::is_missing(error.kind)) {
							write.missed = true;   // gone since placement: placed afresh by the caller (B1)
							missed_terms.insert(write.term);
						} else {
							write.error = std::current_exception();
						}
					} catch (...) {
						write.error = std::current_exception();
					}
				} else {
					try {
						write.info = engine::sync_wait(entry.do_replace_term(eng, write.term, std::move(write.doc), false, nullptr, nullptr, false, write.placement));
					} catch (...) {
						write.error = std::current_exception();
					}
				}
				if (write.error && entry.stale_.load(std::memory_order_acquire)) {
					break;   // the index must be replaced: the later writes reopen it, as one request each would
				}
				if (limit != 0 ? at - first >= limit : std::chrono::steady_clock::now() >= until) {
					break;
				}
			}
		});
	}
	co_await finish_write(false);
}


// One of a RESTORE slice's encode chores: what it throws, as a cancelled chore's awaiter gets, goes to `failed`.
static task::task<void>
encode_chore(engine::Chores& chores, std::function<void()> fn, std::exception_ptr& failed)
{
	try {
		co_await chores.run(engine::ChoreClass::flush, std::move(fn));
	} catch (...) {
		failed = std::current_exception();
	}
}


// apply_slice() through the index's group (D17), in the turn: chores prepare the slice's writes in input order, each
// an unconditional replace by key whose key, docid, version and new id are decided there, its record left unencoded;
// up to `encode_chores` chores then encode them at once (finalise_write, the command write), each a contiguous run;
// one chore adds them in input order to RestoreBatcher's commands of as many writes as fit one log entry and encodes
// each entry. Each command is then proposed in input order at the use's level, and at quorum its verdict assigns its
// writes' docids and versions; at ack=none it answers once placed, with neither.
task::task<void>
Shard::restore_slice(engine::Chores& chores, std::vector<SliceWrite>& writes, std::size_t& at, std::chrono::nanoseconds slice, std::unordered_set<std::string>& missed_terms)
{
	auto turn = co_await endpoint().take_turn(flags, bound, cancel);
	auto& entry = endpoint();
	co_await entry.ensure_ready();   // the chores' prepares and written reads run only where the writes prepare
	entry.ready_in_turn_ = true;   // once per turn: the term is compared again before the slice proposes
	struct ReadyInTurn {
		ShardEndpoint& entry;
		~ReadyInTurn() { entry.ready_in_turn_ = false; }
	} ready_in_turn{entry};
	struct Batch {
		Command command;                   // the writes' keys, and their bytes when `entry` is empty
		std::vector<std::size_t> writes;   // their positions in `writes`, in the command's order
		std::string entry;                 // the command's one log entry; empty when it is chunked
	};
	std::vector<Batch> batches;
	RestoreBatcher batcher;
	std::vector<std::size_t> filling;
	const auto close = [&](Command command) {
		Batch batch{std::move(command), std::exchange(filling, {}), {}};
		if (ShardEndpoint::seam_tap.load(std::memory_order_relaxed)) {
			std::lock_guard<std::mutex> lk(ShardEndpoint::seam_tap_mtx);
			for (const auto& write : batch.command.writes) {
				Command alone{batch.command.schema_version, {write}};
				alone.writes.front().did = 0;   // prepare's prediction, which the slice's bounds move
				ShardEndpoint::seam_tapped.push_back(encode_entry(alone, std::numeric_limits<std::size_t>::max()));
			}
		}
		if (auto entries = split_command(batch.command, 0); entries.size() == 1) {
			batch.entry = std::move(entries.front());
			for (auto& write : batch.command.writes) {
				std::string().swap(write.document.bytes);   // the entry holds them
				write.blobs.clear();
			}
		}
		batches.push_back(std::move(batch));
	};
	// Chores of `slice` each prepare the writes until the sub-run ends, so each proposal, and the group's syncs it
	// waits for, carries a full entry's worth of writes but the last. A test's fixed slice is one chore. A chore that
	// fails after the first ends the slice with the writes before it, which are proposed.
	struct Deferred {
		std::size_t position;   // in `writes`
		DeferredWrite write;
		CommandWrite command;   // its encode's
		bool encoded = false;
		std::exception_ptr failed;
	};
	std::vector<Deferred> deferred;
	const auto first = at;
	const auto limit = DocIndexer::seams.writes_per_slice.load(std::memory_order_relaxed);   // a test's fixed slice
	bool ended = false;   // a write left the index to be replaced
	bool done = false;    // the slice's last chore ran
	std::exception_ptr cut;
	std::uint64_t carried = 0;   // the id counter the slice's last command carries, durable with its writes
	const auto close_open = [&] {
		if (auto closed = batcher.flush()) {
			if (entry.id_high_ > entry.id_high_logged_) {
				carried = entry.id_high_;
				closed->writes.push_back(id_high_write(carried));
			}
			close(std::move(*closed));
		}
	};
	const auto prepare = [&] {
		ShardEndpoint::InlineEngine inline_engine(entry, "a RESTORE's apply slice prepares on a worker in the index's turn");
		if (DocIndexer::seams.throw_in_slice.exchange(false)) {
			throw engine::Error(engine::errc::internal, "Test seam: the apply slice throws");
		}
		auto& eng = entry.engine();
		const auto until = std::chrono::steady_clock::now() + slice;
		while (at < writes.size()) {
			const auto position = at++;
			auto& write = writes[position];
			if (missed_terms.count(write.term) != 0) {
				write.missed = true;   // a later write of a term whose document left: in input order, after it
			} else if (const auto& stale_term = DocIndexer::seams.stale_on_term; !stale_term.empty() && write.term.ends_with(stale_term)) {
				const engine::Error error(engine::errc::reopen, "Test seam: a write marks the index stale");
				entry.note_failure(error);
				write.error = std::make_exception_ptr(error);
			} else if (write.shard_did != 0 && engine::sync_wait(eng.written_key(write.term)) != write.shard_did) {
				write.missed = true;   // gone from its docid since placement (erased, or written again): placed afresh (B1)
				missed_terms.insert(write.term);
			} else {
				try {
					Deferred one{position, {}, {}, false, nullptr};
					write.info = engine::sync_wait(entry.do_replace_term(eng, write.term, std::move(write.doc), false, nullptr, &one.write, false, write.placement));
					deferred.push_back(std::move(one));
				} catch (...) {
					write.error = std::current_exception();
				}
			}
			if (write.error && entry.stale_.load(std::memory_order_acquire)) {
				ended = true;   // the index must be replaced: the later writes reopen it, as one request each would
				break;
			}
			if (limit != 0 ? at - first >= limit : std::chrono::steady_clock::now() >= until) {
				break;
			}
		}
		done = ended || limit != 0 || at >= writes.size();
	};
	for (bool first_chore = true; !done; first_chore = false) {
		try {
			co_await chores.run(engine::ChoreClass::flush, prepare);
		} catch (...) {
			if (first_chore) {
				throw;
			}
			cut = std::current_exception();
			break;
		}
	}
	entry.ready_in_turn_ = false;
	// The encode: runs of at least 32 writes, in at most `encode_chores` chores at once. A write whose encode throws,
	// or whose chore failed, fails alone, its ids left taken (a gap, never reused).
	if (const auto n = deferred.size(); n != 0) {
		const std::size_t most = std::max(1u, ShardEndpoint::encode_chores.load(std::memory_order_relaxed));
		const auto k = std::min<std::size_t>(most, (n + 31) / 32);
		const auto run = (n + k - 1) / k;
		std::vector<std::exception_ptr> chore_failed(k);
		std::vector<task::task<void>> encodes;
		encodes.reserve(k);
		for (std::size_t c = 0; c < k; ++c) {
			encodes.push_back(encode_chore(chores, [&deferred, &writes, c, from = c * run, to = std::min(n, (c + 1) * run)] {
				if (int at_chore = static_cast<int>(c); ShardEndpoint::seam_encode_chore_fails.compare_exchange_strong(at_chore, -1)) {
					throw task::cancelled();
				}
				for (auto i = from; i < to; ++i) {
					auto& one = deferred[i];
					auto& doc = writes[one.position].doc;
					try {
						if (int at_write = static_cast<int>(i); ShardEndpoint::seam_encode_throws_at.compare_exchange_strong(at_write, -1)) {
							throw engine::Error(engine::errc::internal, "Test seam: a deferred write's encode throws");
						}
						// The encode starts from the record prepare left and writes finalise's back into it (N20).
						auto& prepared = one.write.prepared;
						if (!one.write.finalised) {
							if (auto record = finalise_write(prepared.record ? std::string_view(*prepared.record) : doc.get_data(), prepared.result)) {
								prepared.record = std::move(record);
							}
						}
						one.command = command_write(prepared, &doc);
						one.command.blobs = std::move(one.write.blobs);
						one.encoded = true;
					} catch (...) {
						one.failed = std::current_exception();
					}
				}
			}, chore_failed[c]));
		}
		co_await task::when_all(std::move(encodes));
		bool any = false;
		for (std::size_t i = 0; i < n; ++i) {
			auto& one = deferred[i];
			if (one.encoded) {
				any = true;
			} else {
				auto& write = writes[one.position];
				write.error = one.failed ? one.failed : chore_failed[i / run];
				write.info = engine::WriteResult{};
			}
		}
		if (any) {
			try {
				co_await chores.run(engine::ChoreClass::flush, [&] {
					for (auto& one : deferred) {
						if (one.encoded) {
							if (auto closed = batcher.add(std::move(one.command), 0)) {
								close(std::move(*closed));
							}
							filling.push_back(one.position);
						}
					}
					close_open();
				});
			} catch (...) {
				// No command is proposed; the trailing id counter below still logs the ids the slice took.
				const auto failed = std::current_exception();
				for (auto& one : deferred) {
					if (one.encoded) {
						writes[one.position].error = failed;
						writes[one.position].info = engine::WriteResult{};
					}
				}
				batches.clear();
				carried = 0;
			}
		}
	}
	// A term that moved since the turn's ready point fails every batch unproposed, as a refusal would.
	std::exception_ptr moved;
	if (!batches.empty() && entry.group()->marker.cluster != LOCAL_CLUSTER) {
		entry.leadership_reads.fetch_add(1, std::memory_order_relaxed);
		auto lead = co_await leadership(*entry.group());
		if (entry.seam_term_moves.exchange(false)) {
			++lead.term;   // the seam answers the next term, as a re-election would
		}
		if (lead.term == 0 || lead.term != entry.ready_term_) {
			moved = std::make_exception_ptr(NotLeader(lead.leader, "The shard's group changed term during a RESTORE slice"));
		}
	}
	auto& eng = entry.engine();
	const bool at_placement = has_db_ack_none(flags);
	const auto level = ack_of(at_placement);
	bool last_failed = false;
	for (auto& batch : batches) {
		std::exception_ptr failed;
		try {
			if (moved) {
				std::rethrow_exception(moved);
			}
			auto proposing = batch.entry.empty() ? entry.propose_in_turn(batch.command, level)
				: entry.propose_in_turn(std::move(batch.entry), level);
			const auto answer = co_await std::move(proposing);
			if (at_placement) {
				entry.unapplied_ = true;
				for (const auto position : batch.writes) {
					writes[position].info = engine::WriteResult{0, 0, std::move(writes[position].info.term)};
				}
				continue;
			}
			landed(eng, engine::PreparedWrite{}, answer);   // a refusal raises for the whole batch
			const auto results = restore_results(batch.command, *answer.applied);
			for (std::size_t i = 0; i < batch.writes.size(); ++i) {
				writes[batch.writes[i]].info = results[i];
			}
		} catch (...) {
			failed = std::current_exception();
		}
		last_failed = failed != nullptr;
		if (failed) {
			for (const auto position : batch.writes) {
				writes[position].error = failed;
			}
		}
	}
	if (carried != 0 && !last_failed) {
		entry.id_high_logged_ = std::max(entry.id_high_logged_, carried);   // the last command carried it
	}
	if (!moved && entry.id_high_ > entry.id_high_logged_) {
		// The ids the slice issued or wrote that no command carried, durable once this lands; a failure leaves it
		// to the next write's command.
		const auto high = entry.id_high_;
		Command command;
		command.writes.push_back(id_high_write(high));
		try {
			const auto answer = co_await entry.propose_in_turn(command, level);
			if (at_placement) {
				entry.unapplied_ = true;
			} else {
				landed(eng, engine::PreparedWrite{}, answer);
			}
			entry.id_high_logged_ = std::max(entry.id_high_logged_, high);
		} catch (...) {
			L_EXC("The id counter of a RESTORE's slice was not logged");
		}
	}
	if (cut) {
		std::rethrow_exception(cut);   // the next write fails, as a slice failing before it would fail it
	}
}


task::task<bool>
Shard::reopen()
{
	// A reopen may wait for the index's replacement, which waits for its views: a held view could be one.
	engine::check_no_view_held("an open");
	const bool held = static_cast<bool>(pin_);
	const bool replaced = stale_ || !pin_ || pin_->stale_.load(std::memory_order_acquire);
	if (std::exchange(stale_, false) || (pin_ && pin_->stale_.load(std::memory_order_acquire))) {
		pin_.reopen();   // the catalog replaces the index once its other holders let go (x-pool D2)
	}
	co_await ready(!held);   // the re-pin of a pin handed back is not a use (CT-R31)
	co_return replaced;
}


void
Shard::retry_read(const engine::Error& error, int t)
{
	switch (engine::read_fate(error.kind)) {
		case engine::fate::retry_close:
			if (t == 0) { stale_ = true; throw; }
			return;
		case engine::fate::close_retry:
			stale_ = true;
			if (t == 0) { throw; }
			return;
		case engine::fate::close_fail:
			stale_ = true;
			throw;
		case engine::fate::fail:
			throw;
	}
}


void
Shard::collect_failure(const engine::Error& error, std::exception_ptr& eptr, size_t& valid, bool writes)
{
	auto fate = engine::read_fate(error.kind);
	if (writes && error.kind == engine::errc::reopen) {
		fate = engine::fate::close_fail;
	}
	switch (fate) {
		case engine::fate::retry_close:
			eptr = std::current_exception();
			--valid;
			return;
		case engine::fate::close_retry:
			stale_ = true;
			eptr = std::current_exception();
			--valid;
			return;
		case engine::fate::close_fail:
			stale_ = true;
			throw;
		case engine::fate::fail:
			throw;
	}
}


task::task<bool>
Shard::commit()
{
	L_CALL("Shard::commit()");

	assert(is_writable());
	assert(is_write_active());

	const auto changed = co_await endpoint().commit(flags, bound, cancel);
	if (changed) {
		ShardEndpoint::requested_checkpoints.fetch_add(1, std::memory_order_relaxed);
	}
	co_return changed;
}


// What follows a write that did not commit: the debounced autocommit, unless its flags turn it off (`asked`: its
// writes asked for a commit, which the autocommit stands in for).
static void
schedule_autocommit(const Shard& shard, bool asked)
{
	if ((asked || shard.is_autocommit_active()) && shard.endpoint().is_modified()) {
		if (!XapiandManager::schedule_autocommit(shard.endpoint())) {
			committer_commit(Endpoint(shard.endpoint()));   // no control loop to wait on (the shutdown began): commit now
		}
	}
}


// A step after a write was logged whose wait did not end in time: its turn (busy), its group's apply or its group
// (not_available). The step is left to what follows the write, logged; the write is not failed.
static bool
deferred(const Shard& shard, const engine::Error& error, std::string_view step, std::string_view to)
{
	if (error.kind != engine::errc::busy && error.kind != engine::errc::not_available) {
		return false;
	}
	L_WARNING("The {} of a write on {} did not end in time and was left to {}: {}", step, repr(shard.endpoint().to_string()), to, error.description());
	return true;
}


// What follows a write: its refresh level (D4), then its commit when it asked for one, else the debounced
// autocommit. The write is logged by now, and applied unless it was answered at placement (ack=none): refresh=true
// and refresh=wait_for wait for that apply. A read refreshes a shard its writes left dirty first (Q-F27 (a)), so
// on the leader's replica a write is visible to every read once applied: wait_for asks no more, and refresh=true
// refreshes now, so no read pays it. A step whose wait does not end in time does not fail the write, which a client
// would retry (and an add without an id would then duplicate): the write stands, the next read refreshes it, the
// autocommit commits it, and the client is told it succeeded.
task::task<void>
Shard::finish_write(bool commit_)
{
	if (has_db_refresh(flags) || has_db_refresh_wait_for(flags)) {
		try {
			if (has_db_ack_none(flags)) {
				co_await endpoint().caught_up(bound, cancel);
			}
			if (has_db_refresh(flags)) {
				co_await endpoint().fresh(flags, bound, cancel);
			}
		} catch (const engine::Error& error) {
			if (!deferred(*this, error, "refresh", "the next read")) {
				throw;
			}
		}
	}
	if (!commit_) {
		schedule_autocommit(*this);
		co_return;
	}
	co_await commit_writes();
}


task::task<bool>
Shard::commit_writes()
{
	try {
		co_return co_await commit();
	} catch (const engine::Error& error) {
		if (!deferred(*this, error, "commit", "the autocommit")) {
			throw;
		}
	}
	schedule_autocommit(*this, true);
	co_return false;
}


task::task<void>
Shard::delete_document(engine::docid shard_did, bool commit_, std::optional<engine::rev> expected_)
{
	L_CALL("Shard::delete_document({}, {})", shard_did, commit_);

	assert(is_writable());
	assert(is_write_active());

	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto* eng = &endpoint().engine();
		co_await endpoint().do_delete(*eng, shard_did, expected_, has_db_ack_none(flags));
	}
	co_await finish_write(commit_);
}


task::task<void>
Shard::delete_document_term(const std::string& term, bool commit_, std::optional<engine::rev> expected_)
{
	L_CALL("Shard::delete_document_term({}, {})", repr(term), commit_);

	assert(is_writable());
	assert(is_write_active());

	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto* eng = &endpoint().engine();
		co_await endpoint().do_delete_term(*eng, term, expected_, has_db_ack_none(flags));
	}
	co_await finish_write(commit_);
}


task::task<engine::WriteResult>
Shard::add_document(engine::Document&& doc, bool commit_, bool version_)
{
	L_CALL("Shard::add_document(<doc>, {}, {})", commit_, version_);

	assert(is_writable());
	assert(is_write_active());

	engine::WriteResult info;
	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto* eng = &endpoint().engine();
		info = co_await endpoint().do_add(*eng, std::move(doc), version_, has_db_ack_none(flags));
	}
	co_await finish_write(commit_);
	co_return info;
}


task::task<engine::WriteResult>
Shard::replace_document(engine::docid shard_did, engine::Document&& doc, bool commit_, bool version_, bool must_exist, ChunkedUpload* upload)
{
	L_CALL("Shard::replace_document({}, <doc>, {}, {})", shard_did, commit_, version_);

	assert(is_writable());
	assert(is_write_active());

	engine::WriteResult info;
	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto* eng = &endpoint().engine();
		info = co_await endpoint().do_replace(*eng, shard_did, std::move(doc), version_, must_exist, upload, has_db_ack_none(flags));
	}
	co_await finish_write(commit_);
	co_return info;
}


task::task<engine::WriteResult>
Shard::replace_document_term(const std::string& term, engine::Document&& doc, bool commit_, bool version_, ChunkedUpload* upload, IdPlacement placement)
{
	L_CALL("Shard::replace_document_term({}, <doc>, {}, {})", repr(term), commit_, version_);

	assert(is_writable());
	assert(is_write_active());

	engine::WriteResult info;
	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto* eng = &endpoint().engine();
		info = co_await endpoint().do_replace_term(*eng, term, std::move(doc), version_, upload, nullptr, has_db_ack_none(flags), placement);
	}
	co_await finish_write(commit_);
	co_return info;
}


ShardGroup*
Shard::group() const
{
	return endpoint().group();
}


task::task<void>
Shard::add_spelling(const std::string& word, engine::termcount freqinc, bool commit_)
{
	L_CALL("Shard::add_spelling(<word, <freqinc>, {})", commit_);

	assert(is_writable());
	assert(is_write_active());

	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto* eng = &endpoint().engine();
		co_await endpoint().do_add_spelling(*eng, word, freqinc);
	}
	co_await finish_write(commit_);
}


task::task<engine::termcount>
Shard::remove_spelling(const std::string& word, engine::termcount freqdec, bool commit_)
{
	L_CALL("Shard::remove_spelling(<word>, <freqdec>, {})", commit_);

	assert(is_writable());
	assert(is_write_active());

	engine::termcount result;
	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto* eng = &endpoint().engine();
		result = co_await endpoint().do_remove_spelling(*eng, word, freqdec);
	}
	co_await finish_write(commit_);
	co_return result;
}


task::task<void>
Shard::set_metadata(const std::string& key, const std::string& value, bool commit_)
{
	L_CALL("Shard::set_metadata({}, {}, {})", repr(key), repr(value), commit_);

	assert(is_writable());
	assert(is_write_active());

	{
		auto turn = co_await endpoint().take_turn(flags, bound, cancel);
		auto* eng = &endpoint().engine();
		co_await endpoint().do_set_metadata(*eng, key, value);   // a schema's or a setting's: at quorum, whatever the write's level
	}
	co_await finish_write(commit_);
}


task::task<engine::CheckResult>
Shard::check()
{
	L_CALL("Shard::check()");

	co_await ready();
	auto turn = co_await endpoint().take_turn(flags, bound, cancel);
	co_return co_await endpoint().engine().check();
}


task::task<std::unique_ptr<engine::DocView>>
Shard::get_view(engine::docid shard_did)
{
	L_CALL("Shard::get_view({})", shard_did);

	std::unique_ptr<engine::DocView> doc;

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			auto* eng = co_await engine_for_read();
			doc = co_await eng->get(shard_did);
			break;
		} catch (const engine::Error& error) {
			retry_read(error, t);
		}
		co_await reopen();
	}

	co_return doc;
}


task::task<engine::TermStatisticsResult>
Shard::get_term_statistics(std::span<const engine::TermName> terms)
{
	L_CALL("Shard::get_term_statistics({})", terms.size());

	engine::TermStatisticsResult result;

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			auto* eng = co_await engine_for_read();
			result = co_await eng->term_statistics(terms);
			break;
		} catch (const engine::Error& error) {
			retry_read(error, t);
		}
		co_await reopen();
	}

	co_return result;
}


task::task<std::string>
Shard::get_metadata(const std::string& key)
{
	L_CALL("Shard::get_metadata({})", repr(key));

	std::string value;

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			auto* eng = co_await engine_for_read();
			value = co_await eng->metadata(key);
			break;
		} catch (const engine::Error& error) {
			if (error.kind == engine::errc::invalid) { break; }
			retry_read(error, t);
		}
		co_await reopen();
	}

	co_return value;
}


task::task<std::vector<std::string>>
Shard::get_metadata_keys()
{
	L_CALL("Shard::get_metadata_keys()");

	std::vector<std::string> values;

	RANDOM_ERRORS_DB_THROW(engine::Error, engine::errc::database, "Random Error");

	for (int t = DB_RETRIES; t >= 0; --t) {
		try {
			auto* eng = co_await engine_for_read();
			values = co_await eng->metadata_keys();
			break;
		} catch (const engine::Error& error) {
			if (error.kind == engine::errc::invalid) { break; }
			retry_read(error, t);
		}
		values.clear();
		co_await reopen();
	}

	co_return values;
}


task::task<std::string>
Shard::storage_get_stored(const Locator& locator)
{
	L_CALL("Shard::storage_get_stored()");

	std::string value;
	co_await ready();
	blob_read_arrives(endpoint().group());   // a test's handshake, inert unless XAPIAND_GROUP_APPLY_HOLD is set
	if (auto* group = endpoint().group()) {
		co_await ::readable(*group, bound.deadline(), cancel);   // the volume holds every record the index names
	}
	co_await endpoint().chores->run(engine::ChoreClass::query, [&] { value = endpoint().storage_read_blocking(locator); });
	co_return value;
}


std::string
Shard::to_string() const
{
	return pin_ ? endpoint().to_string() : Endpoint(path_).to_string();
}


std::string
Shard::__repr__() const
{
	return strings::format(STEEL_BLUE + "<Shard {} ({}){}>",
		repr(to_string()),
		readable_flags(flags),
		is_writable() ? " " + DARK_STEEL_BLUE + "(writable)" + STEEL_BLUE : "");
}


// The debounced autocommit of an index: a commit in its own turn, under a chore's pin, then its merges settled. A busy
// index's merges are published and synced here, since no write's turn may come. Every end settles the owed
// checkpoint's attempt (docs/mechanisms/shard-checkpoint.md): pinned, on the pinned group; with no pin (the index not
// open, a slot closing, the server stopping), as a failure on the group the pool still lists open, if any, which this
// autocommit's endpoint schedules again once the listing unlocks.
// A test's switch (XAPIAND_AUTOCOMMIT_DELAY_MS): how long every autocommit waits before it pins its index.
static std::chrono::milliseconds
autocommit_delay()
{
	static const auto delay = [] {
		const char* text = std::getenv("XAPIAND_AUTOCOMMIT_DELAY_MS");
		return std::chrono::milliseconds(text != nullptr ? std::strtoull(text, nullptr, 10) : 0);
	}();
	return delay;
}


// A test's switch (XAPIAND_OWED_PIN_EMPTY_ONCE): the first owed autocommit's pin in the process answers empty, as a
// resident pin on a slot `closing` does before its close is refused.
static bool
owed_pin_empties(const IndexPin& entry)
{
	static const bool armed = std::getenv("XAPIAND_OWED_PIN_EMPTY_ONCE") != nullptr;
	static std::atomic<bool> emptied{false};
	return armed && entry && entry->group() != nullptr && entry->group()->owed.load() && !emptied.exchange(true);
}


task::task<bool>
autocommit(DatabasePool& pool, Endpoint endpoint)
{
	if (const auto delay = autocommit_delay(); delay.count() != 0) {
		auto* manager = XapiandManager::manager(true).get();
		auto* server = manager != nullptr ? manager->cluster_server.get() : nullptr;
		if (!co_await task::sleep_for(delay, server != nullptr ? server->stopping() : task::cancel_token{})) {
			if (pool.settled_unpinned(endpoint.path)) {
				owe_autocommit(pool, endpoint, false);   // the server stops: on the debounce until it stops, then the close
			}
			co_return false;
		}
	}
	auto entry = co_await pool.pin_chore(endpoint);
	if (owed_pin_empties(entry)) {
		L_INFO("Autocommit of {} finds its pin empty (XAPIAND_OWED_PIN_EMPTY_ONCE)", repr(endpoint.to_string()));
		entry = IndexPin();
	}
	if (!entry) {
		if (pool.settled_unpinned(endpoint.path)) {
			// A close that is refused keeps the group: it owes again on the debounce. Unmarked, the next attempt's
			// pinned end marks it if it still owes (shard-checkpoint.md, A2).
			L_DEBUG("Autocommit of {} finds no pin: its open group owes its checkpoint again", repr(endpoint.to_string()));
			owe_autocommit(pool, endpoint, false);
		}
		co_return false;
	}
	const auto start = std::chrono::steady_clock::now();
	std::string error;
	bool pending = false;
	try {
		co_await entry->commit(DB_OPEN | DB_WRITABLE, cluster::unrequested, {}, ShardEndpoint::TurnUse::chore);
		pending = co_await entry->settle_merges(DB_OPEN | DB_WRITABLE);
	} catch (const engine::Error& exc) {
		pending = exc.kind == engine::errc::busy;   // the turn did not come: try again later
		error = exc.description();
	} catch (const Exception& exc) {
		error = exc.get_message();
	} catch (const std::exception& exc) {
		error = exc.what();
	}
	const auto end = std::chrono::steady_clock::now();
	if (error.empty()) {
		L_DEBUG("Autocommit of {} succeeded after {}", repr(entry->to_string()), strings::from_delta(start, end));
	} else {
		L_WARNING("Autocommit of {} failed after {}: {}", repr(entry->to_string()), strings::from_delta(start, end), error);
	}
	if (auto* group = entry->group()) {
		group->settled(!error.empty());   // every end leaves an owed checkpoint scheduled (shard-checkpoint.md)
	}
	co_return pending;
}
