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

#include "database/shard_group.h"

#include <algorithm>               // for std::max, std::find
#include <cerrno>                  // for ESTALE
#include <chrono>                  // for std::chrono
#include <condition_variable>      // for std::condition_variable
#include <cstdlib>                 // for std::getenv, std::strtoull
#include <cstring>                 // for std::memcpy
#include <filesystem>              // for std::filesystem::create_directories
#include <format>                  // for std::format
#include <memory_resource>         // for std::pmr::unsynchronized_pool_resource
#include <random>                  // for std::random_device
#include <span>                    // for std::span
#include <stdexcept>               // for std::logic_error, std::invalid_argument
#include <system_error>            // for std::system_error
#include <thread>                  // for std::this_thread
#include <unordered_map>           // for std::pmr::unordered_map
#include <utility>                 // for std::move
#include <variant>                 // for std::get_if

#include "cluster/groups.h"        // for cluster::Groups
#include "completion/posix.h"      // for kronuz::journal::PosixIO
#include "crc32c/crc32c.hh"        // for kronuz::crc32c::crc32c
#include "database/data.h"         // for Data, ct_type_t
#include "database/utils.h"        // for DB_SLOT_VERSION
#include "engine/document.h"       // for engine::Document
#include "engine/error.h"          // for engine::Error, engine::errc
#include "engine/host.h"           // for engine::sleep_for
#include "engine/strata/document.h"  // for engine::strata::read_log_form, engine::strata::set_value
#include "engine/strata/io_options.h"  // for engine::strata::posix_io_options
#include "engine/strata/shard.h"   // for engine::strata::append_logged
#include "log.h"                    // for L_WARNING, L_DEBUG
#include "repr.hh"                 // for repr
#include "reserved/fields.h"       // for VERSION_FIELD_NAME
#include "serialize.h"             // for Serialize::version
#include "thread.hh"               // for set_thread_name
#include "varint.hh"               // for varint::leb128


namespace {

namespace cs = kronuz::consensus;

constexpr char STATE_MAGIC[2] = {'X', 'G'};
constexpr std::uint8_t STATE_VERSION = 2;

engine::WriteOp
write_op(CommandOp op)
{
	switch (op) {
		case CommandOp::add: return engine::WriteOp::add;
		case CommandOp::replace: return engine::WriteOp::replace;
		case CommandOp::replace_key: return engine::WriteOp::replace_key;
		case CommandOp::erase: return engine::WriteOp::erase;
		case CommandOp::erase_key: return engine::WriteOp::erase_key;
		case CommandOp::set_metadata: break;
	}
	return engine::WriteOp::none;
}

// A chunk or final entry applies only in the term its id names (D12): placed in another, a leader change cut its
// command, whose files a higher term's first entry retired.
bool
in_its_term(std::uint64_t id, std::uint64_t term)
{
	return chunked_term(id) == term;
}

// Whether a blob of `command` is in its upload stream.
bool
names_upload(const Command& command)
{
	for (const auto& write : command.writes) {
		for (const auto& blob : write.blobs) {
			if (blob.record.staged && blob.record.stream == CommandStream::upload) {
				return true;
			}
		}
	}
	return false;
}

// The volume an upload chunk of `id` writes: its upload's, or the next number when this is its first.
std::uint64_t
upload_volume(const ShardGroupState& s, std::uint64_t id)
{
	const auto it = s.open.find(id);
	return it != s.open.end() && it->second.upload != 0 ? it->second.upload : s.next;
}

}  // namespace


CommandWrite
command_write(const engine::PreparedWrite& prepared, const engine::Document* doc)
{
	CommandWrite w;
	switch (prepared.op) {
		case engine::WriteOp::add: w.op = CommandOp::add; break;
		case engine::WriteOp::replace: w.op = CommandOp::replace; break;
		case engine::WriteOp::replace_key: w.op = CommandOp::replace_key; break;
		case engine::WriteOp::erase: w.op = CommandOp::erase; break;
		case engine::WriteOp::erase_key: w.op = CommandOp::erase_key; break;
		case engine::WriteOp::none: throw std::logic_error("command_write: a write with nothing to apply");
	}
	w.did = prepared.did;
	w.key = prepared.key;
	w.expected = prepared.expected;
	if (doc != nullptr) {
		doc->serialize_into(w.document.bytes, prepared);   // the write's changes, never written into the document
	}
	return w;
}


std::string
volume_name(std::uint64_t volume)
{
	return "vol-" + std::to_string(volume);
}


std::string
staging_name(std::uint64_t id)
{
	return "stage-" + std::to_string(id);
}


std::string
place_stored(std::string bytes, const std::vector<StoredPlace>& places)
{
	if (bytes.empty() || places.empty()) {
		return bytes;
	}
	Data data(std::move(bytes));
	for (const auto& place : places) {
		data.update(ct_type_t(place.ct_type), static_cast<ssize_t>(place.volume), static_cast<size_t>(place.offset), static_cast<size_t>(place.size));
	}
	data.flush();
	// The locators just set come last, so a codec set in place moves no other locator's bytes.
	bool typed = false;
	for (auto& locator : data) {
		for (const auto& place : places) {
			const auto type = static_cast<Locator::Type>(place.type);
			if (type != Locator::Type::stored && locator.ct_type.to_string() == place.ct_type) {
				locator.type = type;
				typed = true;
			}
		}
	}
	if (typed) {
		data.flush();
	}
	return data.serialize();
}


std::uint8_t
stored_type(std::string_view bytes, std::string_view ct_type)
{
	const Data data{std::string(bytes)};
	for (const auto& locator : data) {
		if (locator.ct_type.to_string() == ct_type) {
			return static_cast<std::uint8_t>(locator.type);
		}
	}
	return static_cast<std::uint8_t>(Locator::Type::stored);
}


std::string
read_stored(kronuz::journal::IO& directory, std::uint8_t type, std::uint64_t volume, std::uint64_t offset, std::uint64_t size)
{
	std::unique_ptr<kronuz::journal::File> file;
	try {
		file = directory.open_existing_read_only(std::string(strata::group::bundle_detail::prefix) + volume_name(volume));
	} catch (const std::system_error& exc) {
		// completion's answer for a name that kept moving past its reopens: a retry reads the new inode (a 503).
		// An absent volume (ENOENT) is lost data and keeps its logged 500.
		if (exc.code() == std::error_condition(ESTALE, std::generic_category())) {
			throw engine::Error(engine::errc::not_available, "A stored blob's volume kept moving under the read", exc.what());
		}
		throw;
	}
	std::string record(static_cast<std::size_t>(size), '\0');
	for (std::size_t done = 0; done < record.size();) {
		const auto got = file->read_at(offset + done, std::span<char>(record.data() + done, record.size() - done));
		if (got == 0) {
			throw engine::Error(engine::errc::corrupt, "A stored blob's record ends before its locator's size");
		}
		done += got;
	}
	if (static_cast<Locator::Type>(type) != Locator::Type::zstd_compressed_stored) {
		return record;
	}
	Locator locator{ct_type_t()};
	locator.type = Locator::Type::zstd_compressed_stored;
	locator.raw = record;
	locator.size = record.size();
	return std::string(locator.data());
}


BlobPlacement
place_blobs(const ShardGroupState& state, const Command& command, std::uint64_t id)
{
	BlobPlacement out;
	out.after = state;
	auto& s = out.after;
	out.at.reserve(command.writes.size());
	for (const auto& write : command.writes) {
		auto& at = out.at.emplace_back();
		at.reserve(write.blobs.size());
		for (const auto& blob : write.blobs) {
			const auto& record = blob.record;
			if (record.staged && record.stream == CommandStream::upload) {
				const auto it = state.open.find(id);
				if (it == state.open.end() || it->second.upload == 0) {
					throw engine::Error(engine::errc::corrupt, "A blob names an upload its command never streamed");
				}
				at.emplace_back(it->second.upload, record.offset);
				continue;
			}
			const auto size = record.size();
			if (s.length > 0 && s.length + size > VOLUME_BYTES) {
				out.sealed.push_back(s.volume);
				s.volume = s.next++;
				s.length = 0;
			}
			at.emplace_back(s.volume, s.length);
			s.length += size;
		}
	}
	return out;
}



namespace {

// A test's switch (XAPIAND_GROUP_APPLY_HOLD=SECONDS): the first write with blobs a group applies waits on its chore
// until a stored blob's read meets a replica that is not readable (blob_read_arrives), at most SECONDS, so that read
// lands inside the replay (tests/test_blob_visibility_http.py). Inert when unset.
std::chrono::seconds
apply_hold() noexcept
{
	static const auto hold = [] {
		const char* text = std::getenv("XAPIAND_GROUP_APPLY_HOLD");
		return std::chrono::seconds(text != nullptr ? std::strtoull(text, nullptr, 10) : 0);
	}();
	return hold;
}

std::atomic<std::uint64_t> unreadable_reads{0};   // stored blob reads that met a replica not readable, while armed
std::atomic<bool> hold_done{false};


void
hold_apply()
{
	if (apply_hold().count() == 0 || hold_done.load(std::memory_order_acquire)) {
		return;
	}
	const auto until = std::chrono::steady_clock::now() + apply_hold();
	while (unreadable_reads.load(std::memory_order_acquire) == 0 && std::chrono::steady_clock::now() < until) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	if (!hold_done.exchange(true, std::memory_order_acq_rel)) {
		const auto met = unreadable_reads.load(std::memory_order_acquire);
		if (met != 0) {
			L_INFO("A group's apply held at its first write with blobs resumes: a stored blob's read met the replica not "
				"readable (XAPIAND_GROUP_APPLY_HOLD)");
		} else {
			L_INFO("A group's apply held at its first write with blobs resumes after {} s with no stored blob's read "
				"(XAPIAND_GROUP_APPLY_HOLD)", apply_hold().count());
		}
	}
}

}  // namespace


void
blob_read_arrives(ShardGroup* shard_group) noexcept
{
	if (apply_hold().count() != 0 && shard_group != nullptr && !shard_group->group.readable()) {
		unreadable_reads.fetch_add(1, std::memory_order_acq_rel);
	}
}

void
ShardApplication::effects(const state& s, const strata::group::entry& e, strata::group::file_set& files)
{
	resolved_ = Resolved{e.index, std::nullopt, 0};
	// An open chunked command of a lower term fails at the first entry of a higher one (D12): its files retire.
	for (const auto& [id, open] : s.open) {
		if (chunked_term(id) < e.term) {
			resolved_.freed = true;
			files.retire(staging_name(id), e.index);
			if (open.upload != 0) {
				files.retire(volume_name(open.upload), e.index);
			}
		}
	}
	if (e.kind != cs::EntryKind::Command) {
		return;
	}
	auto decoded = decode_entry(e.command);
	if (const auto* chunk = std::get_if<CommandChunk>(&decoded)) {
		if (in_its_term(chunk->id, e.term)) {
			const auto name = chunk->stream == CommandStream::staging ? staging_name(chunk->id) : volume_name(upload_volume(s, chunk->id));
			files.write(name, chunk->offset, chunk->bytes);
		}
		return;
	}
	std::uint64_t id = 0;
	Command command;
	if (auto* final = std::get_if<CommandFinal>(&decoded)) {
		const auto it = s.open.find(final->id);
		if (it == s.open.end() || !in_its_term(final->id, e.term)) {
			return;   // its chunks were retired, or never applied: the command fails
		}
		id = final->id;
		command = std::move(final->command);
		auto read_staged = [&](CommandBytes& part) {
			if (part.staged && part.stream == CommandStream::staging) {
				part.bytes = files.read(staging_name(id), part.offset, static_cast<std::size_t>(part.length));
				if (part.bytes.size() != part.length) {
					throw engine::Error(engine::errc::corrupt, "A chunked command's staging is shorter than its final entry names");
				}
				part.staged = false;
				part.offset = part.length = 0;
			}
		};
		for (auto& write : command.writes) {
			read_staged(write.document);
			for (auto& blob : write.blobs) {
				read_staged(blob.record);
			}
		}
	} else {
		command = std::move(std::get<Command>(decoded));
	}
	// Each in-place record at the offset the state names; a volume rotated out is sealed after its last record.
	const auto placement = place_blobs(s, command, id);
	if (std::any_of(command.writes.begin(), command.writes.end(), [](const auto& write) { return !write.blobs.empty(); })) {
		hold_apply();
	}
	for (std::size_t w = 0; w < command.writes.size(); ++w) {
		for (std::size_t b = 0; b < command.writes[w].blobs.size(); ++b) {
			const auto& record = command.writes[w].blobs[b].record;
			if (!record.staged && !record.bytes.empty()) {
				const auto [volume, offset] = placement.at[w][b];
				files.write(volume_name(volume), offset, record.bytes);
			}
		}
	}
	for (const auto volume : placement.sealed) {
		files.seal(volume_name(volume));
	}
	if (id != 0) {
		resolved_.freed = resolved_.freed || command.writes.empty();   // an abort
		files.retire(staging_name(id), e.index);
		if (const auto upload = s.open.at(id).upload; upload != 0) {
			// Complete and named: immutable from here. Named by no blob (an abort): its space is freed.
			if (names_upload(command)) {
				files.seal(volume_name(upload));
			} else {
				files.retire(volume_name(upload), e.index);
			}
		}
	}
	resolved_.command = std::move(command);
	resolved_.id = id;
}


const ShardApplication::Resolved&
ShardApplication::resolved(const state&, const strata::group::entry& e) const
{
	if (resolved_.index != e.index) {
		throw std::logic_error("ShardApplication: an entry's transaction or advance before its effects");
	}
	return resolved_;
}


bool
ShardApplication::transaction(const state& s, const strata::group::entry& e, prospect::transaction& t) const
{
	// A test's switch (XAPIAND_GROUP_APPLY_DELAY_US): each write's apply waits this long first, on the group's chore,
	// so a test's shutdown begins while ack=none writes still apply.
	static const auto delay = [] {
		const char* text = std::getenv("XAPIAND_GROUP_APPLY_DELAY_US");
		return std::chrono::microseconds(text != nullptr ? std::strtoull(text, nullptr, 10) : 0);
	}();
	const auto& r = resolved(s, e);
	if (!r.command) {
		return false;
	}
	const auto& command = *r.command;
	std::optional<BlobPlacement> placement;   // placed at the first write with blobs: a command of none allocates none
	// A key's version after this command's writes so far, its keys views of the command; nodes and buckets kept per
	// thread, so a refill allocates none.
	thread_local std::pmr::unsynchronized_pool_resource written_pool;
	thread_local std::pmr::unordered_map<std::string_view, engine::rev> written(&written_pool);
	written.clear();
	for (std::size_t w = 0; w < command.writes.size(); ++w) {
		if (delay.count() != 0) {
			delayed_writes.fetch_add(1, std::memory_order_relaxed);
			std::this_thread::sleep_for(delay);
		}
		const auto& write = command.writes[w];
		if (write.document.staged) {
			throw engine::Error(engine::errc::corrupt, "A command's document is in an upload stream");
		}
		if (write.op == CommandOp::set_metadata) {
			auto& op = t.ops.emplace_back();
			op.type = write.document.bytes.empty() ? prospect::operation::delete_meta : prospect::operation::set_meta;
			op.meta_key = write.key;
			op.meta_value = write.document.bytes;
			continue;
		}
		const auto op = write_op(write.op);
		if (write.document.bytes.empty()) {
			if (write.op == CommandOp::erase_key) {
				written[write.key] = 0;
			}
			engine::strata::append_logged(t, op, write.did, write.key, write.expected, nullptr, index_->fields());
			continue;
		}
		// The document's log form read in place: its views borrow the command and t.storage until the apply returns.
		auto doc = engine::strata::read_log_form(write.document.bytes, t.storage);
		// The version a replace by key lands at. An unconditional one (a RESTORE's, D17) was prepared ahead of the
		// entries before it: the key's version here, after this command's earlier writes, decides, as strata's does.
		std::optional<engine::rev> stamp;
		if (write.op == CommandOp::replace_key) {
			engine::rev landing = 1;
			if (write.expected) {
				landing = *write.expected + 1;
			} else if (const auto it = written.find(write.key); it != written.end()) {
				landing = it->second + 1;
			} else if (const auto found = index_->find_key(write.key)) {
				landing = static_cast<engine::rev>(found->second) + 1;
			}
			written[write.key] = landing;
			if (landing != doc.version) {
				stamp = landing;
				engine::strata::set_value(doc, DB_SLOT_VERSION, t.storage.copy(Serialize::version(landing)), t.storage);
			}
		}
		if (!write.blobs.empty() || stamp) {
			std::string bytes(doc.data);
			if (!write.blobs.empty()) {
				// The blobs' locators, from the placement: a function of the log on every replica.
				if (!placement) {
					placement = place_blobs(s, command, r.id);
				}
				std::vector<StoredPlace> places;
				places.reserve(write.blobs.size());
				for (std::size_t b = 0; b < write.blobs.size(); ++b) {
					const auto& blob = write.blobs[b];
					const auto [volume, offset] = placement->at[w][b];
					places.push_back({blob.ct_type, stored_type(bytes, blob.ct_type), volume, offset, blob.record.size()});
				}
				bytes = place_stored(std::move(bytes), places);
			}
			if (stamp) {
				Data data(std::move(bytes));
				auto obj = data.get_obj();
				if (auto it = obj.find(VERSION_FIELD_NAME); it != obj.end()) {
					it.value() = *stamp;
					data.set_obj(obj);
				}
				data.flush();
				bytes = data.serialize();
			}
			doc.data = t.storage.copy(bytes);
		}
		engine::strata::append_logged(t, op, write.did, write.key, write.expected, &doc, index_->fields());
	}
	return !t.ops.empty();
}


void
ShardApplication::advance(state& s, const strata::group::entry& e)
{
	const auto& r = resolved(s, e);
	std::optional<CommandChunk> chunk;
	if (e.kind == cs::EntryKind::Command && !r.command) {
		auto decoded = decode_entry(e.command);
		if (const auto* c = std::get_if<CommandChunk>(&decoded)) {
			if (in_its_term(c->id, e.term)) {
				chunk = *c;
			}
		}
	}
	if (r.command) {
		s = place_blobs(s, *r.command, r.id).after;
		if (r.id != 0) {
			s.open.erase(r.id);
		}
		if (applied) {
			applied();
		}
	}
	std::erase_if(s.open, [&](const auto& open) { return chunked_term(open.first) < e.term; });
	if (r.freed && freed) {
		freed();
	}
	if (chunk) {
		auto& open = s.open[chunk->id];
		if (chunk->stream == CommandStream::upload && open.upload == 0) {
			open.upload = s.next++;
		}
	}
	if (advanced) {
		advanced(e.command.size());
	}
}


std::string
ShardApplication::encode(const state& s) const
{
	std::string out(STATE_MAGIC, sizeof(STATE_MAGIC));
	out.push_back(static_cast<char>(STATE_VERSION));
	char buf[varint::leb128::max_bytes];
	auto put = [&](std::uint64_t value) { out.append(buf, varint::leb128::encode(buf, value)); };
	put(s.volume);
	put(s.length);
	put(s.next);
	put(s.open.size());
	for (const auto& [id, open] : s.open) {
		put(id);
		put(open.upload);
	}
	return out;
}


ShardApplication::state
ShardApplication::decode(std::string_view bytes) const
{
	auto bad = [] { throw engine::Error(engine::errc::corrupt, "Bad shard group state"); };
	if (bytes.size() < 3 || bytes[0] != STATE_MAGIC[0] || bytes[1] != STATE_MAGIC[1] || static_cast<std::uint8_t>(bytes[2]) != STATE_VERSION) {
		bad();
	}
	const char* p = bytes.data() + 3;
	const char* end = bytes.data() + bytes.size();
	auto get = [&] {
		std::uint64_t value = 0;
		if (!varint::leb128::decode(&p, end, value)) {
			bad();
		}
		return value;
	};
	state s;
	s.volume = get();
	s.length = get();
	s.next = get();
	for (auto count = get(); count > 0; --count) {
		const auto id = get();
		s.open[id].upload = get();
	}
	if (p != end || s.volume == 0 || s.next <= s.volume) {
		bad();
	}
	return s;
}


/*
 * The replica's marker and the shard groups' options (docs/design/shard-group-host.md, D3, D4).
 */

namespace {

namespace jn = kronuz::journal;

constexpr std::string_view MARKER_MAGIC = "XGRP";
constexpr std::uint8_t MARKER_VERSION = 2;

void
put_be(std::string& out, std::uint64_t v)
{
	for (int i = 7; i >= 0; --i) {
		out.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
	}
}

std::uint64_t
get_be(std::string_view in, std::size_t at)
{
	std::uint64_t v = 0;
	for (std::size_t i = 0; i != 8; ++i) {
		v = (v << 8) | static_cast<unsigned char>(in[at + i]);
	}
	return v;
}

[[noreturn]] void
bad_marker(std::string_view why)
{
	throw engine::Error(engine::errc::corrupt, "The replica's group marker is damaged: " + std::string(why));
}

}  // namespace


std::string
encode_marker(const GroupMarker& marker)
{
	std::string out(MARKER_MAGIC);
	out.push_back(static_cast<char>(MARKER_VERSION));
	out.push_back(static_cast<char>(marker.state));
	out.push_back(static_cast<char>(marker.role));
	out.append(marker.cluster.data(), marker.cluster.size());
	put_be(out, marker.group);
	put_be(out, marker.incarnation);
	put_be(out, marker.member);
	const bool founder = marker.role == GroupMarker::Role::founder;
	if (founder ? marker.voters.empty() || marker.voters.size() > MARKER_VOTERS ||
					  std::find(marker.voters.begin(), marker.voters.end(), marker.member) == marker.voters.end()
				: !marker.voters.empty()) {
		throw std::invalid_argument("A group marker's voters: a founder's name it, 1 to 64; a joiner's none");
	}
	out.push_back(static_cast<char>(marker.voters.size()));
	for (const auto voter : marker.voters) {
		put_be(out, voter);
	}
	const auto crc = kronuz::crc32c::crc32c(out);
	for (int i = 3; i >= 0; --i) {
		out.push_back(static_cast<char>((crc >> (8 * i)) & 0xff));
	}
	return out;
}


GroupMarker
decode_marker(std::string_view bytes)
{
	const auto voters = bytes.size() > 47 ? static_cast<std::size_t>(static_cast<std::uint8_t>(bytes[47])) : 0;
	const auto size = GROUP_MARKER_BYTES + 8 * voters;
	if (bytes.size() != size) {
		bad_marker(std::format("{} bytes, not {}", bytes.size(), size));
	}
	if (bytes.substr(0, 4) != MARKER_MAGIC) {
		bad_marker("no magic");
	}
	std::uint32_t crc = 0;
	for (std::size_t i = size - 4; i != size; ++i) {
		crc = (crc << 8) | static_cast<unsigned char>(bytes[i]);
	}
	if (crc != kronuz::crc32c::crc32c(bytes.substr(0, size - 4))) {
		bad_marker("checksum");
	}
	if (static_cast<std::uint8_t>(bytes[4]) != MARKER_VERSION) {
		bad_marker(std::format("version {}", static_cast<unsigned>(static_cast<std::uint8_t>(bytes[4]))));
	}
	GroupMarker m;
	const auto state = static_cast<std::uint8_t>(bytes[5]);
	const auto role = static_cast<std::uint8_t>(bytes[6]);
	if (state != 1 && state != 2) {
		bad_marker("state");
	}
	if (role != 1 && role != 2) {
		bad_marker("role");
	}
	m.state = static_cast<GroupMarker::State>(state);
	m.role = static_cast<GroupMarker::Role>(role);
	std::memcpy(m.cluster.data(), bytes.data() + 7, m.cluster.size());
	m.group = get_be(bytes, 23);
	m.incarnation = get_be(bytes, 31);
	m.member = get_be(bytes, 39);
	if (m.group == 0 || m.member == 0) {
		bad_marker("group or member 0");
	}
	for (std::size_t i = 0; i != voters; ++i) {
		m.voters.push_back(get_be(bytes, 48 + 8 * i));
	}
	const bool named = std::find(m.voters.begin(), m.voters.end(), m.member) != m.voters.end();
	if (m.role == GroupMarker::Role::founder ? voters > MARKER_VOTERS || !named : voters != 0) {
		bad_marker("voters");
	}
	return m;
}


std::optional<GroupMarker>
read_marker(jn::IO& directory)
{
	auto bytes = read_file(directory, GROUP_MARKER, GROUP_MARKER_BYTES + 8 * MARKER_VOTERS + 1);
	if (!bytes) {
		return std::nullopt;
	}
	return decode_marker(*bytes);
}


bool
member_gone(const GroupMembership& membership, std::uint64_t member, std::uint64_t node) noexcept
{
	if (membership.next_incarnation <= member) {
		return false;
	}
	for (const auto& [incarnation, at] : membership.members) {
		if (incarnation == member && at == node) {
			return false;
		}
	}
	return true;
}


void
write_marker(jn::IO& directory, const GroupMarker& marker)
{
	write_file(directory, GROUP_MARKER, encode_marker(marker));
}


std::optional<std::string>
read_file(jn::IO& directory, std::string_view name, std::size_t limit)
{
	std::unique_ptr<jn::File> file;
	try {
		file = directory.open_existing_read_only(name);
	} catch (const std::system_error& exc) {
		if (exc.code() == std::errc::no_such_file_or_directory) {
			return std::nullopt;
		}
		throw;
	}
	std::string bytes(limit, '\0');
	std::size_t at = 0;
	while (at < bytes.size()) {
		const auto n = file->read_at(at, std::span<char>(bytes.data() + at, bytes.size() - at));
		if (n == 0) {
			break;
		}
		at += n;
	}
	bytes.resize(at);
	return bytes;
}


void
write_file(jn::IO& directory, std::string_view name, std::string_view bytes)
{
	const auto tmp = std::string(name) + ".tmp";
	try {
		directory.remove(tmp);   // a crash's leftover
	} catch (const std::system_error& exc) {
		if (exc.code() != std::errc::no_such_file_or_directory) {
			throw;
		}
	}
	{
		auto file = directory.create_exclusive(tmp);
		for (std::size_t at = 0; at < bytes.size();) {
			at += file->write_at(at, bytes.substr(at));
		}
		file->sync();
	}
	directory.replace(tmp, name);
	directory.sync_directory();
}


kronuz::consensus::GroupOptions
shard_group_options(const GroupMarker& marker, std::size_t log_bytes)
{
	kronuz::consensus::GroupOptions o;
	o.configuration.cluster = marker.cluster;
	o.configuration.local = marker.member;
	o.configuration.voters = marker.voters;   // a founder's founding voters, at every open (RFTHARD2); a joiner's none
	// One configuration id per group incarnation, the same at every founder: 'G', the group id and the incarnation's
	// low 56 bits, big-endian (cluster::install_of).
	o.configuration.configuration[0] = 'G';
	for (int i = 0; i != 8; ++i) {
		o.configuration.configuration[std::size_t(1 + i)] = static_cast<char>((marker.group >> (8 * (7 - i))) & 0xff);
	}
	for (int i = 0; i != 7; ++i) {
		o.configuration.configuration[std::size_t(9 + i)] = static_cast<char>((marker.incarnation >> (8 * (6 - i))) & 0xff);
	}
	o.admission = jn::AdmissionLimits{{1ull << 30, 1u << 20}, {1u << 20, 16}, {96ull << 20, 64}, 64, 3};
	o.limits.command_bytes = COMMAND_ENTRY_BYTES;
	o.limits.rpc_bytes = 2 * COMMAND_ENTRY_BYTES;
	o.limits.log_bytes = log_bytes;
	o.limits.log_entries = LOG_ENTRIES;
	o.timing.quiesce = true;
	// A learner behind the log's base installs the leader's checkpoint: strata's bundle, as the root's.
	o.snapshots = kronuz::consensus::SnapshotLimits{1, 1u << 20, 2};
	return o;
}


const char*
reject_reason(kronuz::consensus::RejectReason reason) noexcept
{
	using R = kronuz::consensus::RejectReason;
	switch (reason) {
		case R::Busy: return "busy";
		case R::NotLeader: return "not the leader";
		case R::NotReady: return "not ready";
		case R::LogFull: return "the log is full";
		case R::TooLarge: return "the entry is too large";
		case R::DuplicateRequest: return "a duplicate request";
		case R::InvalidCheckpoint: return "an invalid checkpoint";
		case R::InvalidRepair: return "an invalid repair";
		case R::LeaderMustTransfer: return "the leader must transfer";
		case R::InvalidMembership: return "an invalid membership";
		case R::InvalidTarget: return "an invalid target";
		case R::Current: return "current";
	}
	return "refused";
}


engine::errc
refusal_kind(kronuz::consensus::RejectReason reason) noexcept
{
	using R = kronuz::consensus::RejectReason;
	const bool passes = reason == R::LogFull || reason == R::Busy || reason == R::NotLeader || reason == R::NotReady;
	return passes ? engine::errc::busy : engine::errc::internal;
}


std::exception_ptr
read_refusal(kronuz::consensus::RejectReason reason, std::uint64_t leader)
{
	using R = kronuz::consensus::RejectReason;
	auto text = std::string("The shard's group refused the read: ") + reject_reason(reason);
	if (reason == R::NotLeader || reason == R::NotReady) {
		return std::make_exception_ptr(NotLeader(leader, std::move(text)));
	}
	// A leader that must transfer stops leading: the read passes with time, at the next leader.
	const auto kind = reason == R::LeaderMustTransfer ? engine::errc::busy : refusal_kind(reason);
	return std::make_exception_ptr(engine::Error(kind, std::move(text)));
}


namespace {

// Runs `work` on `scheduler` and blocks the calling thread until it ends, rethrowing its error. The loop drops
// `work`'s frame and every reference to the error before it signals: the caller wakes as the error's only owner.
void
run_blocking(task::scheduler_ref scheduler, task::task<void> work)
{
	std::mutex mtx;
	std::condition_variable cv;
	bool done = false;
	std::exception_ptr error;
	task::spawn(scheduler, [](task::task<void> work, std::mutex& mtx, std::condition_variable& cv, bool& done, std::exception_ptr& error) -> task::task<void> {
		std::exception_ptr failed;
		try {
			auto running = std::move(work);
			co_await std::move(running);   // its frame, whose promise keeps the error, ends with this block
		} catch (...) {
			failed = std::current_exception();
		}
		std::lock_guard<std::mutex> lk(mtx);
		error = std::move(failed);
		done = true;
		cv.notify_one();   // under the lock: the waiter's frame outlives it
	}(std::move(work), mtx, cv, done, error));
	std::unique_lock<std::mutex> lk(mtx);
	cv.wait(lk, [&] { return done; });
	if (error) {
		std::rethrow_exception(error);
	}
}

// On the group's loop: the term this replica leads in (0 when it does not) and the leader its driver knows.
Leadership
leadership_here(ShardGroup& shard_group)
{
	auto& group = shard_group.group;
	Leadership lead;
	if (const auto state = group.owner().driver().state(group.id())) {
		lead.leader = std::uint64_t(state->leader);
		if (state->role == kronuz::consensus::Role::Leader) {
			lead.term = std::uint64_t(state->term);
		}
	}
	return lead;
}


// On the group's loop: the ready point's read (the leader's barrier, `at` on the chore), answering the term this
// replica led in through it. A lead that came or moved during the read (a lone voter's election finishing under it)
// reads again in the term it leads now, at most `reads` times; a replica that does not lead raises NotLeader.
task::task<std::uint64_t>
read_caught_up(ShardGroup& shard_group, const std::function<void(const ShardGroupState&, prospect::index&)>& at)
{
	namespace cs = kronuz::consensus;
	constexpr int reads = 3;
	auto& group = shard_group.group;
	for (int read = 1;; ++read) {
		const auto before = leadership_here(shard_group);
		try {
			co_await group.read_applied([&](prospect::index& index) {
				if (at) {
					at(group.state(), index);   // on the chore, between two entries
				}
				return true;
			});
		} catch (const cs::rejected& rejected) {
			std::rethrow_exception(read_refusal(rejected.reason, leadership_here(shard_group).leader));
		}
		co_await task::schedule_on{group.owner().scheduler()};
		const auto after = leadership_here(shard_group);
		if (after.term != 0 && after.term == before.term) {
			co_return after.term;
		}
		if (after.term == 0 || read == reads) {
			throw NotLeader(after.leader, "The shard's leadership moved during its ready point");
		}
	}
}

task::task<void>
propose_aborts(ShardGroup& shard_group, std::vector<std::uint64_t> ids)
{
	for (const auto id : ids) {
		try {
			co_await shard_group.group.propose(encode_entry(CommandFinal{id, Command{}}), strata::group::ack::none);
		} catch (...) {
			// Not placed: the next term's first entry retires the command instead.
		}
	}
}

}  // namespace


std::uint64_t
ShardGroup::catch_up(const std::function<void(const ShardGroupState&, prospect::index&)>& at)
{
	std::uint64_t term = 0;
	run_blocking(group.owner().scheduler(), [](ShardGroup& g, const std::function<void(const ShardGroupState&, prospect::index&)>& at, std::uint64_t& term) -> task::task<void> {
		term = co_await read_caught_up(g, at);
	}(*this, at, term));
	return term;
}


void
ShardGroup::abort_open(const std::vector<std::uint64_t>& ids)
{
	if (!ids.empty()) {
		run_blocking(group.owner().scheduler(), propose_aborts(*this, ids));
	}
}


namespace {

// Raises `count` to `at` unless it is already past it.
void
raise(std::atomic<std::size_t>& count, std::size_t at) noexcept
{
	for (auto now = count.load(); now < at && !count.compare_exchange_weak(now, at);) {
	}
}

}  // namespace


task::task<void>
checkpoint(ShardGroup& shard_group)
{
	const auto home = task::current();
	co_await task::schedule_on{shard_group.group.owner().scheduler()};
	std::exception_ptr error;
	try {
		// What applied before the capture is behind the bundle once it publishes.
		const auto bytes = shard_group.applied_bytes.load();
		const auto entries = shard_group.applied_entries.load();
		const auto published = co_await shard_group.group.checkpoint();
		shard_group.checkpointed.store(published.through, std::memory_order_release);
		shard_group.cut(bytes, entries);
		if (shard_group.on_checkpoint) {
			// On the chore, between two applies, under the caller's turn: no peer is awaited (shard-checkpoint.md).
			co_await task::schedule_on{shard_group.chore()};
			shard_group.on_checkpoint();
		}
	} catch (const kronuz::consensus::closed&) {
		error = std::make_exception_ptr(engine::Error(engine::errc::not_available, "The shard's group is closing"));
	} catch (...) {
		error = std::current_exception();
	}
	co_await task::schedule_on{home};
	if (error) {
		std::rethrow_exception(error);
	}
}


namespace {

ShardGroup::group_type::config
shard_config(const GroupMarker& marker, std::optional<std::string> closed, const prospect::index& index, std::size_t log_bytes)
{
	ShardGroup::group_type::config c;
	c.id = marker.group;
	c.options = shard_group_options(marker, log_bytes);
	c.identity = index.manifest().uuid;
	c.closed = std::move(closed);
	return c;
}

}  // namespace


ShardGroup::ShardGroup(cluster::Groups& groups_, const GroupMarker& marker_, std::optional<std::string> closed, kronuz::journal::IO& directory_,
					   prospect::index& index, std::size_t log_bytes) :
	LogMeasure(log_bytes),
	app(index),
	chore_scheduler(groups_.chore(marker_.group)),
	group(groups_.loop_of(marker_.group), shard_config(marker_, std::move(closed), index, log_bytes), directory_, index, app, chore_scheduler),
	groups(&groups_),
	marker(marker_),
	directory(&directory_)
{
	app.advanced = [this](std::size_t bytes) { counted(bytes); };
}


void
LogMeasure::counted(std::size_t bytes)
{
	applied_bytes.fetch_add(bytes);
	applied_entries.fetch_add(1);
	const auto now = log_bytes();
	if (now > peak_bytes.load(std::memory_order_relaxed)) {
		peak_bytes.store(now, std::memory_order_relaxed);   // only the chore writes it
	}
	if (owes() && !owed.exchange(true) && owe) {
		owe(true);
	}
}


void
LogMeasure::cut(std::size_t bytes, std::size_t entries) noexcept
{
	raise(cut_bytes, bytes);
	raise(cut_entries, entries);
}


bool
LogMeasure::settle() noexcept
{
	owed.store(false);
	return owes() && !owed.exchange(true);
}


void
LogMeasure::settled(bool failed)
{
	if (settle() && owe) {
		owe(!failed);   // no further apply may come to owe it (a full log, a replica alone)
	}
}


namespace {

task::task<bool>
call(std::function<void()> fn)
{
	fn();
	co_return true;
}

}  // namespace


task::task<void>
GroupChores::run(engine::ChoreClass, std::function<void()> fn)
{
	(void)co_await within(call(std::move(fn)));
}

void
ShardGroup::stored()
{
	run_blocking(group.owner().scheduler(), [](ShardGroup& g) -> task::task<void> {
		auto* sg = &g.group;
		g.groups->store(g.marker.group, g.marker.member, cluster::Groups::shard_open(g.marker.cluster, g.marker.group),
						[sg](std::string_view name) { return sg->serve(name); });
		co_return;
	}(*this));
}


void
ShardGroup::closing()
{
	run_blocking(group.owner().scheduler(), [](ShardGroup& g) -> task::task<void> {
		g.groups->closing(g.marker.group);
		co_return;
	}(*this));
}


ShardGroup::~ShardGroup() = default;


task::task<strata::group::answer>
propose_entry(ShardGroup& shard_group, std::string entry, strata::group::ack level, Proposer proposer, task::cancel_token cancel)
{
	namespace cs = kronuz::consensus;
	const auto home = task::current();
	co_await task::schedule_on{shard_group.group.owner().scheduler()};
	std::exception_ptr error;
	std::optional<strata::group::answer> out;
	// A proposal refused for a full log waits on a checkpoint that cuts it, run in the turn (T1) and taking the turn
	// when it holds only a pin, then proposes again: other writers may refill what the cut freed, so it waits on as
	// many as it meets. Each step retires a command's worth of the cut log, so the next proposal fits once one cut.
	for (;;) {
		bool full = false;
		try {
			out.emplace(co_await shard_group.group.propose(entry, level, cancel));
		} catch (const cs::closed&) {
			error = std::make_exception_ptr(engine::Error(engine::errc::not_available, "The shard's group is closing"));
		} catch (const cs::compacted&) {
			// An install's image covered the placement unapplied here: the entry there may be this write's or another
			// term's. An unknown outcome is a 504, never a retry-safe 503 (docs/mechanisms/shard-rpc.md).
			error = std::make_exception_ptr(engine::Error(engine::errc::timeout, "The write's outcome is unknown: an install covered its placement, and the write may have applied"));
		} catch (const task::cancelled&) {
			// Consensus's answer for a proposal its token ended: an accepted entry may still commit (DRIVER.md).
			error = std::make_exception_ptr(engine::Error(engine::errc::timeout, cancel.reason() == task::cancel_reason::deadline
				? "The write's outcome is unknown: its deadline passed before its quorum answered, and the write may still apply"
				: "The write's outcome is unknown: its proposal was cancelled before its quorum answered, and the write may still apply"));
		} catch (const cs::rejected& rejected) {
			if (rejected.reason == cs::RejectReason::LogFull) {
				full = true;
			} else if (rejected.reason == cs::RejectReason::NotLeader) {
				const auto state = shard_group.group.owner().driver().state(shard_group.group.id());
				error = std::make_exception_ptr(NotLeader(state ? std::uint64_t(state->leader) : 0, "The shard's group refused the write: not the leader"));
			} else {
				error = std::make_exception_ptr(engine::Error(refusal_kind(rejected.reason), std::string("The shard's group refused the write: ") + reject_reason(rejected.reason)));
			}
		} catch (...) {
			error = std::current_exception();
		}
		if (!full) {
			break;
		}
		co_await task::schedule_on{home};
		try {
			co_await (proposer == Proposer::in_turn ? checkpoint(shard_group) : shard_group.checkpoint_in_turn(cancel));
		} catch (...) {
			error = std::current_exception();
			break;
		}
		co_await task::schedule_on{shard_group.group.owner().scheduler()};
	}
	co_await task::schedule_on{home};
	if (error) {
		std::rethrow_exception(error);
	}
	if (proposer == Proposer::in_turn && shard_group.owes()) {
		// The pressure trigger: a holder of the turn pays the owed checkpoint before the turn passes on (L1). The
		// write stands whatever it answers; a failed checkpoint leaves the owed autocommit to pay it (`owed`).
		try {
			co_await checkpoint(shard_group);
		} catch (const std::exception& exc) {
			L_DEBUG("The pressure checkpoint of group {} failed: {}", shard_group.group.id(), exc.what());
		} catch (...) {
			L_DEBUG("The pressure checkpoint of group {} failed", shard_group.group.id());
		}
	}
	co_return std::move(*out);
}


task::task<void>
caught_up(ShardGroup& shard_group, task::cancel_token cancel)
{
	const auto home = task::current();
	co_await task::schedule_on{shard_group.group.owner().scheduler()};
	std::exception_ptr error;
	try {
		co_await shard_group.group.read_applied([](prospect::index&) { return true; }, std::move(cancel));
	} catch (const kronuz::consensus::closed&) {
		error = std::make_exception_ptr(engine::Error(engine::errc::not_available, "The shard's group is closing"));
	} catch (const kronuz::consensus::rejected& rejected) {
		error = read_refusal(rejected.reason, leadership_here(shard_group).leader);
	} catch (...) {
		error = std::current_exception();
	}
	co_await task::schedule_on{home};
	if (error) {
		std::rethrow_exception(error);
	}
}


task::task<void>
readable(ShardGroup& shard_group, std::chrono::steady_clock::time_point deadline, task::cancel_token cancel)
{
	// The group offers readable() and no waiter: only a reopen's replay holds it false, so the rare read that meets it
	// polls, one atomic load a millisecond.
	constexpr auto poll = std::chrono::milliseconds(1);
	auto& group = shard_group.group;
	while (!group.readable()) {
		if (cancel.requested()) {
			throw task::cancelled{};
		}
		if (group.damaged()) {
			throw engine::Error(engine::errc::corrupt, group.damage_reason());
		}
		if (std::chrono::steady_clock::now() >= deadline) {
			throw engine::Error(engine::errc::not_available, "The shard's replica here replays its log (applied through " +
				std::to_string(group.applied()) + "): its stored blobs are not readable yet");
		}
		co_await engine::sleep_for(poll);
	}
}


task::task<Leadership>
leadership(ShardGroup& shard_group)
{
	const auto home = task::current();
	co_await task::schedule_on{shard_group.group.owner().scheduler()};
	const auto lead = leadership_here(shard_group);
	co_await task::schedule_on{home};
	co_return lead;
}


task::task<std::uint64_t>
ready_point(ShardGroup& shard_group, std::function<void(const ShardGroupState&, prospect::index&)> at, std::function<std::vector<std::uint64_t>()> left_open)
{
	const auto home = task::current();
	co_await task::schedule_on{shard_group.group.owner().scheduler()};
	std::uint64_t term = 0;
	std::exception_ptr error;
	try {
		term = co_await read_caught_up(shard_group, at);
		co_await propose_aborts(shard_group, left_open ? left_open() : std::vector<std::uint64_t>{});
	} catch (const kronuz::consensus::closed&) {
		error = std::make_exception_ptr(engine::Error(engine::errc::not_available, "The shard's group is closing"));
	} catch (...) {
		error = std::current_exception();
	}
	co_await task::schedule_on{home};
	if (error) {
		std::rethrow_exception(error);
	}
	co_return term;
}


task::task<std::uint64_t>
next_chunked_id(ShardGroup& shard_group)
{
	const auto home = task::current();
	auto& group = shard_group.group;
	co_await task::schedule_on{group.owner().scheduler()};
	std::uint64_t id = 0;
	if (const auto state = group.owner().driver().state(group.id())) {
		if (!shard_group.ids || shard_group.ids->term() != state->term) {
			shard_group.ids.emplace(state->term, std::max(state->committed, state->applied));
		}
		id = shard_group.ids->next();
	}
	co_await task::schedule_on{home};
	if (id == 0) {
		throw engine::Error(engine::errc::not_available, "The shard's group is not open");
	}
	co_return id;
}
