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

#include "database/replica_list.h"

#include <algorithm>     // for std::min, std::max
#include <cerrno>        // for EWOULDBLOCK
#include <cstdio>        // for std::snprintf
#include <set>           // for std::set
#include <span>          // for std::span
#include <system_error>  // for std::system_error
#include <utility>       // for std::pair
#include <vector>        // for std::vector

#include <sys/stat.h>    // for stat

#include "completion/posix.h"          // for kronuz::journal::PosixIO
#include "database/shard_group.h"      // for GroupMarker, GROUP_MARKER, read_marker
#include "engine/error.h"              // for engine::Error
#include "engine/strata/io_options.h"  // for engine::strata::posix_io_options
#include "logger.h"                    // for L_ERR
#include "repr.hh"                     // for repr

namespace jl = kronuz::journal;


namespace {

// L2: the journal's identity names the format, so another one is told apart at recovery. Format 2: a `pending` entry
// carries its marker's bytes.
constexpr jl::Identity IDENTITY{'X', 'R', 'P', 'L', 2};
constexpr std::size_t SLOT = 24;
constexpr std::size_t PUT_HEAD = 20;      // 'P', group, member, state, path length
constexpr std::size_t ERASE_BYTES = 9;    // 'E', group
// A checkpoint's paths are addressed by four bytes (L2), so the artifact is bounded past them and the slots.
constexpr std::uint64_t MAX_ARTIFACT = 16ull << 30;

void put_le(std::string& s, std::uint64_t v, int bytes) {
	for (int b = 0; b < bytes; ++b) {
		s.push_back(static_cast<char>(v >> (8 * b)));
	}
}

std::uint64_t get_le(const char* p, int bytes) {
	std::uint64_t v = 0;
	for (int b = bytes - 1; b >= 0; --b) {
		v = (v << 8) | static_cast<std::uint8_t>(p[b]);
	}
	return v;
}

bool valid_state(std::uint8_t state) {
	return state >= 1 && state <= 3;
}

// What follows a put's path, in a record and in a checkpoint's paths: a `pending` entry's marker, its length (2)
// then its bytes; nothing for any other.
void put_marker(std::string& s, const ReplicaList::Entry& e) {
	if (e.state == ReplicaList::State::pending) {
		put_le(s, e.marker.size(), 2);
		s += e.marker;
	}
}

// The bytes a checkpoint's paths hold for `e`: its path, then its marker (put_marker).
std::size_t stored_bytes(const ReplicaList::Entry& e) {
	return e.path.size() + (e.state == ReplicaList::State::pending ? 2 + e.marker.size() : 0);
}

// The marker that follows a path ending at `at` in `bytes` (`end` bounds it), for a `state` entry; `at` moves past it.
std::string take_marker(std::string_view bytes, std::size_t& at, std::size_t end, ReplicaList::State state, const char* what) {
	if (state != ReplicaList::State::pending) {
		return {};
	}
	if (end - at < 2) {
		throw jl::Corruption(what);
	}
	const auto len = static_cast<std::size_t>(get_le(&bytes[at], 2));
	if (len == 0 || end - at - 2 < len) {
		throw jl::Corruption(what);
	}
	std::string marker(bytes.substr(at + 2, len));
	at += 2 + len;
	return marker;
}

void encode_put(std::string& s, const ReplicaList::Entry& e) {
	s.push_back('P');
	put_le(s, e.group, 8);
	put_le(s, e.member, 8);
	s.push_back(static_cast<char>(e.state));
	put_le(s, e.path.size(), 2);
	s += e.path;
	put_marker(s, e);
}

void encode_erase(std::string& s, std::uint64_t group) {
	s.push_back('E');
	put_le(s, group, 8);
}

// Applies a batch's records to `changes`; throws jl::Corruption for bytes that are not records.
void replay(std::string_view batch, std::map<std::uint64_t, std::optional<ReplicaList::Entry>>& changes) {
	for (std::size_t at = 0; at < batch.size();) {
		if (batch[at] == 'P' && batch.size() - at >= PUT_HEAD) {
			ReplicaList::Entry e;
			e.group = get_le(&batch[at + 1], 8);
			e.member = get_le(&batch[at + 9], 8);
			const auto state = static_cast<std::uint8_t>(batch[at + 17]);
			const auto len = static_cast<std::size_t>(get_le(&batch[at + 18], 2));
			if (!valid_state(state) || batch.size() - at - PUT_HEAD < len) {
				throw jl::Corruption("a put record is damaged");
			}
			e.state = static_cast<ReplicaList::State>(state);
			e.path.assign(batch.substr(at + PUT_HEAD, len));
			at += PUT_HEAD + len;
			e.marker = take_marker(batch, at, batch.size(), e.state, "a put record's marker is damaged");
			changes[e.group] = std::move(e);
		} else if (batch[at] == 'E' && batch.size() - at >= ERASE_BYTES) {
			changes[get_le(&batch[at + 1], 8)] = std::nullopt;
			at += ERASE_BYTES;
		} else {
			throw jl::Corruption("a record is damaged");
		}
	}
}

void read_exact(jl::ArtifactReader& reader, std::uint64_t at, char* to, std::size_t n) {
	while (n != 0) {
		const auto got = reader.read_at(at, std::span<char>(to, std::min<std::size_t>(n, jl::detail::artifact_chunk_size)));
		if (got == 0) {
			throw jl::Corruption("the checkpoint is short");
		}
		at += got;
		to += got;
		n -= got;
	}
}

// One slot of a checkpoint; its path is read apart.
struct Slot {
	std::uint64_t group, member;
	std::uint32_t offset;
	std::size_t length;
	ReplicaList::State state;
};

Slot decode_slot(const char* s) {
	const auto state = static_cast<std::uint8_t>(s[22]);
	if (!valid_state(state)) {
		throw jl::Corruption("a checkpoint slot is damaged");
	}
	return {get_le(s, 8), get_le(s + 8, 8), static_cast<std::uint32_t>(get_le(s + 16, 4)), static_cast<std::size_t>(get_le(s + 20, 2)), static_cast<ReplicaList::State>(state)};
}

// A whole checkpoint's bytes, checked: its count, its slots in group order, and every path and marker inside its
// paths.
std::string read_checkpoint(jl::ArtifactReader& reader, std::uint64_t& count) {
	const auto length = reader.descriptor().length;
	std::string bytes(length, '\0');
	read_exact(reader, 0, bytes.data(), length);
	if (length < 8) {
		throw jl::Corruption("the checkpoint is short");
	}
	count = get_le(bytes.data(), 8);
	if (count > (length - 8) / SLOT) {
		throw jl::Corruption("the checkpoint's count is past its bytes");
	}
	const auto paths = length - 8 - count * SLOT;
	std::uint64_t previous = 0;
	for (std::uint64_t k = 0; k < count; ++k) {
		const auto slot = decode_slot(bytes.data() + 8 + k * SLOT);
		if ((k != 0 && slot.group <= previous) || std::uint64_t(slot.offset) + slot.length > paths) {
			throw jl::Corruption("a checkpoint slot is damaged");
		}
		std::size_t at = 8 + count * SLOT + slot.offset + slot.length;
		take_marker(bytes, at, length, slot.state, "a checkpoint's marker is damaged");
		previous = slot.group;
	}
	return bytes;
}

ReplicaList::Entry slot_entry(const std::string& bytes, std::uint64_t count, std::uint64_t k) {
	const auto slot = decode_slot(bytes.data() + 8 + k * SLOT);
	std::size_t at = 8 + count * SLOT + slot.offset;
	ReplicaList::Entry e{slot.group, slot.member, slot.state, bytes.substr(at, slot.length)};
	at += slot.length;
	e.marker = take_marker(bytes, at, bytes.size(), slot.state, "a checkpoint's marker is damaged");
	return e;
}

// Every entry of the checkpoint `bytes` with `changes` over it, in group order.
void merge(const std::string& bytes, std::uint64_t count, const std::map<std::uint64_t, std::optional<ReplicaList::Entry>>& changes, const std::function<void(const ReplicaList::Entry&)>& fn) {
	auto it = changes.begin();
	const auto flush_changes_below = [&](std::uint64_t group, bool all) {
		for (; it != changes.end() && (all || it->first < group); ++it) {
			if (it->second) {
				fn(*it->second);
			}
		}
	};
	for (std::uint64_t k = 0; k < count; ++k) {
		const auto group = get_le(bytes.data() + 8 + k * SLOT, 8);
		flush_changes_below(group, false);
		if (it != changes.end() && it->first == group) {
			if (it->second) {
				fn(*it->second);
			}
			++it;
			continue;
		}
		fn(slot_entry(bytes, count, k));
	}
	flush_changes_below(0, true);
}


constexpr std::uint64_t MAX_PATH_BYTES = 0xffffffffull;   // a slot's four-byte path offset (L2)

void put_slot(std::string& s, std::uint64_t group, std::uint64_t member, std::uint64_t offset, std::size_t length, ReplicaList::State state) {
	put_le(s, group, 8);
	put_le(s, member, 8);
	put_le(s, offset, 4);
	put_le(s, length, 2);
	s.push_back(static_cast<char>(state));
	s.push_back('\0');
}

// The checkpoint of `old` (a checkpoint's bytes, `count` slots) with `changes` over it.
std::string encode_checkpoint(const std::string& old, std::uint64_t count, const std::map<std::uint64_t, std::optional<ReplicaList::Entry>>& changes, const std::string& name) {
	std::vector<ReplicaList::Entry> entries;
	std::uint64_t path_bytes = 0;
	merge(old, count, changes, [&](const ReplicaList::Entry& e) {
		path_bytes += stored_bytes(e);
		entries.push_back(e);
	});
	if (path_bytes > MAX_PATH_BYTES) {
		throw std::length_error("The replica list " + name + " holds more path bytes than a checkpoint addresses");
	}
	std::string bytes;
	bytes.reserve(8 + entries.size() * SLOT + path_bytes);
	put_le(bytes, entries.size(), 8);
	std::uint64_t offset = 0;
	for (const auto& e : entries) {
		put_slot(bytes, e.group, e.member, offset, e.path.size(), e.state);
		offset += stored_bytes(e);
	}
	for (const auto& e : entries) {
		bytes += e.path;
		put_marker(bytes, e);
	}
	return bytes;
}

// `bytes` (a checkpoint) with `delta` over it in one pass over its slots: a kept slot is copied, its path and marker
// where they were; a put's are appended past the old paths. Paths need not follow the slots' order.
std::string apply_delta(const std::string& bytes, const std::map<std::uint64_t, std::optional<ReplicaList::Entry>>& delta, const std::string& name) {
	const auto count = get_le(bytes.data(), 8);
	const auto paths = bytes.size() - 8 - count * SLOT;
	std::string slots, extra;
	slots.reserve((count + delta.size()) * SLOT);
	std::uint64_t n = 0;
	auto it = delta.begin();
	const auto put_delta = [&](const ReplicaList::Entry& e) {
		put_slot(slots, e.group, e.member, paths + extra.size(), e.path.size(), e.state);
		extra += e.path;
		put_marker(extra, e);
		++n;
	};
	for (std::uint64_t k = 0; k < count; ++k) {
		const char* slot = bytes.data() + 8 + k * SLOT;
		const auto group = get_le(slot, 8);
		for (; it != delta.end() && it->first < group; ++it) {
			if (it->second) {
				put_delta(*it->second);
			}
		}
		if (it != delta.end() && it->first == group) {
			if (it->second) {
				put_delta(*it->second);
			}
			++it;
			continue;
		}
		slots.append(slot, SLOT);
		++n;
	}
	for (; it != delta.end(); ++it) {
		if (it->second) {
			put_delta(*it->second);
		}
	}
	if (paths + extra.size() > MAX_PATH_BYTES) {
		throw std::length_error("The replica list " + name + " holds more path bytes than a checkpoint addresses");
	}
	std::string out;
	out.reserve(8 + slots.size() + paths + extra.size());
	put_le(out, n, 8);
	out += slots;
	out.append(bytes, 8 + count * SLOT, paths);
	out += extra;
	return out;
}

}  // namespace


struct ReplicaList::Base {
	std::optional<jl::ArtifactReader> reader;
	std::uint64_t count = 0;
};


ReplicaList::ReplicaList(std::shared_ptr<jl::IO> io, std::string name, Post post) :
	io_(std::move(io)),
	name_(std::move(name)),
	post_(std::move(post)),
	base_(std::make_unique<Base>())
{
	journal_ = std::make_unique<jl::Journal>(io_, 64u << 20, MAX_ARTIFACT);
	try {
		journal_->create(IDENTITY);
		return;
	} catch (const std::system_error& exc) {
		if (exc.code() != std::errc::file_exists) {
			throw;
		}
	}
	journal_ = std::make_unique<jl::Journal>(io_, 64u << 20, MAX_ARTIFACT);
	// Another format is refused before any of its bytes are decoded: a rebuild (Q8) writes the list again.
	const auto refuse_another = [&](const jl::Identity& identity) {
		if (identity != IDENTITY) {
			throw Damaged("The replica list " + name_ + " is of another format (" + std::to_string(static_cast<unsigned>(static_cast<std::uint8_t>(identity[4]))) +
				", not " + std::to_string(IDENTITY[4]) + "): `xapiand replicas rebuild` writes it again");
		}
	};
	try {
		std::vector<std::string> batches;   // the tail past the checkpoint, decoded once its format is known
		const auto frontier = journal_->recover(
			[&](std::uint64_t, std::string_view batch) { batches.emplace_back(batch); },
			[&](const jl::Frontier& at, jl::ArtifactReader& checkpoint, std::span<jl::ArtifactReader>) {
				refuse_another(at.identity);
				std::uint64_t count = 0;
				read_checkpoint(checkpoint, count);
				base_->count = count;
				base_->reader.emplace(std::move(checkpoint));
			});
		refuse_another(frontier.identity);
		for (const auto& batch : batches) {
			replay(batch, changes_);
		}
	} catch (const Damaged&) {
		throw;
	} catch (const jl::Corruption& exc) {
		throw Damaged("The replica list " + name_ + " is damaged: " + exc.what());
	} catch (const std::system_error& exc) {
		if (exc.code() == std::errc::no_such_file_or_directory) {
			throw Damaged("The replica list " + name_ + " is damaged: " + exc.what());
		}
		throw;
	}
}


ReplicaList::~ReplicaList()
{
	try {
		std::unique_lock<std::mutex> lk(mtx_);
		cv_.wait(lk, [this] { return !checkpointing_; });
		if (!fenced_) {
			write_until(lk, queued_);
		}
	} catch (const std::exception& exc) {
		L_ERR("The replica list {} did not write its last changes ({}): the next start reads what it acknowledged", name_, exc.what());
	}
}


void
ReplicaList::fail_if_fenced() const
{
	if (fenced_) {
		throw std::runtime_error("The replica list " + name_ + " failed a write: it takes no more changes until the next start");
	}
}


void
ReplicaList::acquire_writer(std::unique_lock<std::mutex>& lk)
{
	cv_.wait(lk, [this] { return !writing_ || fenced_; });
	fail_if_fenced();
	writing_ = true;
}


void
ReplicaList::release_writer(std::unique_lock<std::mutex>&) noexcept
{
	writing_ = false;
	cv_.notify_all();
}


void
ReplicaList::append_queue(std::unique_lock<std::mutex>& lk)
{
	const auto batch = std::move(queue_);
	queue_.clear();
	const auto upto = queued_;
	lk.unlock();
	try {
		if (step) {
			step("batch");
		}
		std::lock_guard<std::mutex> owner(journal_mtx_);
		journal_->append_batch(batch);
	} catch (...) {
		lk.lock();
		fenced_ = true;
		throw;
	}
	lk.lock();
	written_ = upto;
}


void
ReplicaList::write_until(std::unique_lock<std::mutex>& lk, std::uint64_t ticket)
{
	while (written_ < ticket) {
		fail_if_fenced();
		if (writing_) {
			cv_.wait(lk);
			continue;
		}
		writing_ = true;
		try {
			append_queue(lk);
		} catch (...) {
			release_writer(lk);
			throw;
		}
		release_writer(lk);
	}
}


void
ReplicaList::queue(const Entry* put, std::uint64_t group)
{
	fail_if_fenced();
	if (put != nullptr) {
		if (put->path.size() > MAX_PATH) {
			throw std::length_error("The replica list " + name_ + " holds paths of at most 65535 bytes");
		}
		if ((put->state == State::pending) == put->marker.empty() || put->marker.size() > MAX_PATH) {
			throw std::invalid_argument("The replica list " + name_ + ": a pending entry carries its marker's bytes, and no other does");
		}
		encode_put(queue_, *put);
		changes_[group] = *put;
		if (put->state == State::pending) {
			owed_[group] = *put;
		} else {
			owed_.erase(group);
		}
	} else {
		encode_erase(queue_, group);
		changes_[group] = std::nullopt;
		owed_.erase(group);
	}
	++queued_;
}


void
ReplicaList::maybe_checkpoint(std::unique_lock<std::mutex>& lk)
{
	if (checkpointing_ || changes_.size() < std::max<std::size_t>(CHECKPOINT_CHANGES, base_->count / 64)) {
		return;
	}
	checkpointing_ = true;   // run_checkpoint clears it
	const auto run = [this] {
		try {
			run_checkpoint();
		} catch (const std::exception& exc) {
			L_ERR("The replica list {} did not publish a checkpoint: {}", name_, exc.what());
		}
	};
	if (post_) {
		post_(run);
	} else {
		lk.unlock();
		run();
		lk.lock();
	}
}


void
ReplicaList::put(const Entry& entry, bool wait)
{
	std::unique_lock<std::mutex> lk(mtx_);
	queue(&entry, entry.group);
	if (wait) {
		write_until(lk, queued_);
	}
	maybe_checkpoint(lk);
}


void
ReplicaList::erase(std::uint64_t group)
{
	std::unique_lock<std::mutex> lk(mtx_);
	queue(nullptr, group);
	maybe_checkpoint(lk);
}


std::optional<ReplicaList::Entry>
ReplicaList::owed(std::uint64_t group)
{
	std::lock_guard<std::mutex> lk(mtx_);
	const auto it = owed_.find(group);
	if (it == owed_.end()) {
		return std::nullopt;
	}
	return it->second;
}


void
ReplicaList::promote(std::uint64_t group, std::uint64_t member)
{
	std::unique_lock<std::mutex> lk(mtx_);
	const auto it = owed_.find(group);
	if (it == owed_.end() || it->second.member != member) {
		return;
	}
	auto entry = it->second;
	entry.state = State::live;
	entry.marker.clear();
	queue(&entry, group);
	maybe_checkpoint(lk);
}


void
ReplicaList::flush()
{
	std::unique_lock<std::mutex> lk(mtx_);
	write_until(lk, queued_);
}


std::optional<ReplicaList::Entry>
ReplicaList::lookup(std::uint64_t group)
{
	{
		std::lock_guard<std::mutex> lk(mtx_);
		if (const auto it = changes_.find(group); it != changes_.end()) {
			return it->second;
		}
	}
	// Not past the checkpoint: the checkpoint read now holds it, a later one too, since a checkpoint takes a change
	// out of changes_ only once it holds it.
	std::lock_guard<std::mutex> owner(journal_mtx_);
	if (!base_->reader) {
		return std::nullopt;
	}
	auto& reader = *base_->reader;
	std::uint64_t lo = 0, hi = base_->count;
	char s[SLOT];
	while (lo < hi) {
		const auto mid = lo + (hi - lo) / 2;
		read_exact(reader, 8 + mid * SLOT, s, SLOT);
		const auto slot = decode_slot(s);
		if (slot.group == group) {
			const auto at = 8 + base_->count * SLOT + slot.offset;
			Entry e{slot.group, slot.member, slot.state, std::string(slot.length, '\0')};
			read_exact(reader, at, e.path.data(), slot.length);
			if (slot.state == State::pending) {
				char len[2];
				read_exact(reader, at + slot.length, len, 2);
				e.marker.resize(static_cast<std::size_t>(get_le(len, 2)));
				read_exact(reader, at + slot.length + 2, e.marker.data(), e.marker.size());
			}
			return e;
		}
		if (slot.group < group) {
			lo = mid + 1;
		} else {
			hi = mid;
		}
	}
	return std::nullopt;
}


void
ReplicaList::for_each(const std::function<void(const Entry&)>& fn)
{
	std::map<std::uint64_t, std::optional<Entry>> changes;
	std::string bytes;
	std::uint64_t count = 0;
	{
		std::lock_guard<std::mutex> owner(journal_mtx_);
		{
			std::lock_guard<std::mutex> lk(mtx_);
			changes = changes_;
		}
		if (base_->reader) {
			bytes = read_checkpoint(*base_->reader, count);
		}
	}
	merge(bytes, count, changes, fn);
}


void
ReplicaList::checkpoint()
{
	{
		std::unique_lock<std::mutex> lk(mtx_);
		cv_.wait(lk, [this] { return !checkpointing_; });
		checkpointing_ = true;
	}
	run_checkpoint();
}


void
ReplicaList::run_checkpoint()
{
	std::unique_lock<std::mutex> lk(mtx_, std::defer_lock);
	try {
		// The changes as of now and the checkpoint under them, encoded with no lock held: puts and erases go on.
		std::map<std::uint64_t, std::optional<Entry>> frozen;
		std::string old;
		std::uint64_t old_count = 0;
		{
			std::lock_guard<std::mutex> owner(journal_mtx_);
			lk.lock();
			frozen = changes_;
			lk.unlock();
			if (base_->reader) {
				old = read_checkpoint(*base_->reader, old_count);
			}
		}
		std::string bytes = encode_checkpoint(old, old_count, frozen, name_);
		old.clear();
		old.shrink_to_fit();
		if (step) {
			step("encoded");
		}

		// The publish covers the journal's whole sequence (journal's rule), so it holds the writer's role, and the
		// changes made while it encoded are merged in: a pass over the slots, their paths appended.
		lk.lock();
		acquire_writer(lk);
		try {
			if (written_ < queued_) {
				append_queue(lk);
			}
			const auto now = changes_;
			lk.unlock();
			std::map<std::uint64_t, std::optional<Entry>> delta;
			for (const auto& [group, value] : now) {
				if (const auto it = frozen.find(group); it == frozen.end() || it->second != value) {
					delta.emplace(group, value);
				}
			}
			if (!delta.empty()) {
				bytes = apply_delta(bytes, delta, name_);
			}
			const auto count = get_le(bytes.data(), 8);
			if (step) {
				step("checkpoint");
			}
			{
				// The publish, its verification and the swap, as the journal's owner: a lookup waits for them.
				std::lock_guard<std::mutex> owner(journal_mtx_);
				auto builder = journal_->prepare_artifact();
				for (std::size_t at = 0; at < bytes.size(); at += jl::detail::artifact_chunk_size) {
					builder.append_chunk(std::string_view(bytes).substr(at, jl::detail::artifact_chunk_size));
				}
				auto artifact = builder.finish();
				journal_->publish_checkpoint(artifact, std::span<const jl::PreparedArtifact>{}, journal_->frontier().sequence);
				bytes.clear();
				bytes.shrink_to_fit();
				auto verifier = journal_->begin_artifact_verification(artifact);
				if (!verifier) {
					throw std::runtime_error("The replica list " + name_ + " could not open its checkpoint");
				}
				std::string chunk(jl::detail::artifact_chunk_size, '\0');
				while (verifier->offset() < verifier->descriptor().length) {
					verifier->read_next(std::span<char>(chunk.data(), chunk.size()));
				}
				auto reader = std::move(*verifier).finish();
				lk.lock();
				base_->reader.emplace(std::move(reader));
				base_->count = count;
				// What the checkpoint holds leaves the changes; a change queued since stays past it.
				for (const auto& [group, value] : now) {
					if (const auto it = changes_.find(group); it != changes_.end() && it->second == value) {
						changes_.erase(it);
					}
				}
				lk.unlock();
			}
			for (bool complete = false; !complete;) {
				std::lock_guard<std::mutex> owner(journal_mtx_);
				complete = journal_->reclaim_step().complete;
			}
		} catch (...) {
			if (lk.owns_lock()) {
				lk.unlock();
			}
			bool fenced = false;
			{
				std::lock_guard<std::mutex> owner(journal_mtx_);
				fenced = journal_->fenced();
			}
			lk.lock();
			fenced_ = fenced_ || fenced;
			release_writer(lk);
			throw;
		}
		lk.lock();
		release_writer(lk);
	} catch (...) {
		if (!lk.owns_lock()) {
			lk.lock();
		}
		checkpointing_ = false;
		cv_.notify_all();
		throw;
	}
	checkpointing_ = false;
	cv_.notify_all();
}


std::size_t
ReplicaList::checkpointed()
{
	std::lock_guard<std::mutex> lk(mtx_);
	return base_->count;
}


std::size_t
ReplicaList::changes()
{
	std::lock_guard<std::mutex> lk(mtx_);
	return changes_.size();
}


namespace {

namespace fs = std::filesystem;

// The walk of a rebuild: every directory under `root` but the journal's own, each marker read once. A directory with
// a marker is a replica; its `strata` holds the engine's files and no index. Symlinks are followed, each directory
// read once.
struct RebuildWalk {
	const fs::path& root;
	std::set<std::string> journal_dirs;
	std::string journal_prefix;   // `<journal>.replicas.`: a rebuild's and a swap's directories
	std::set<std::pair<dev_t, ino_t>> seen;
	std::map<std::uint64_t, ReplicaList::Entry> entries;
	ReplicaRebuild result;

	void walk(const fs::path& dir, const std::string& rel) {
		struct stat st;
		if (::stat(dir.c_str(), &st) != 0 || !seen.emplace(st.st_dev, st.st_ino).second) {
			return;
		}
		++result.directories;
		const bool replica = !rel.empty() && fs::is_regular_file(dir / GROUP_MARKER);
		if (replica) {
			list(dir, rel);
		}
		for (const auto& entry : fs::directory_iterator(dir)) {
			const auto name = entry.path().filename().string();
			if ((replica && name == "strata") || !entry.is_directory()) {
				continue;
			}
			const auto path = rel.empty() ? name : rel + "/" + name;
			if (journal_dirs.contains(path) || path.starts_with(journal_prefix)) {
				continue;
			}
			walk(entry.path(), path);
		}
	}

	void list(const fs::path& dir, const std::string& rel) {
		std::optional<GroupMarker> marker;
		try {
			kronuz::journal::PosixIO io(dir, engine::strata::posix_io_options());
			marker = read_marker(io);
		} catch (const engine::Error& exc) {
			result.skipped.push_back(repr(rel) + ": its marker is damaged (" + exc.description() + ")");
			return;
		}
		if (!marker) {
			return;
		}
		const bool live = marker->state == GroupMarker::State::live;
		const ReplicaList::Entry e{marker->group, marker->member, live ? ReplicaList::State::live : ReplicaList::State::dropping, rel};
		const auto [it, added] = entries.emplace(e.group, e);
		if (!added) {
			char group[17];
			std::snprintf(group, sizeof group, "%016llx", static_cast<unsigned long long>(e.group));
			result.skipped.push_back(repr(rel) + ": group " + group + " is also at " + repr(it->second.path));
			return;
		}
		++(live ? result.live : result.dropping);
	}
};

}  // namespace


ReplicaRebuild
rebuild_replica_list(const fs::path& root, const std::string& journal)
{
	const auto base = root.empty() ? fs::path(".") : root;
	const auto options = engine::strata::posix_io_options();
	const auto list = base / (journal + ".replicas");
	// A running node holds its list's owner lock: the rebuild takes it and keeps it through the swap.
	std::unique_ptr<jl::PosixIO> held_io;
	std::unique_ptr<jl::OwnerLock> held;
	if (fs::exists(list / "owner.lock")) {
		held_io = std::make_unique<jl::PosixIO>(list, options);
		try {
			held = held_io->acquire_owner(false);
		} catch (const std::system_error& exc) {
			if (exc.code().value() == EWOULDBLOCK) {
				throw ReplicaList::Busy("A node holds the replica list " + repr(list.string()) + ": stop it before the rebuild");
			}
			throw;
		}
	}

	RebuildWalk walk{base, {journal, journal + ".replicas", journal + ".deleted"}, journal + ".replicas.", {}, {}, {}};
	walk.walk(base, "");

	const auto made = base / (journal + ".replicas.rebuild");
	fs::remove_all(made);
	fs::create_directories(made);
	{
		ReplicaList fresh(std::make_shared<jl::PosixIO>(made, options), repr(made.string()));
		for (const auto& [group, e] : walk.entries) {
			fresh.put(e, false);
		}
		fresh.flush();
		fresh.checkpoint();
	}
	const auto parent = list.parent_path().empty() ? fs::path(".") : list.parent_path();
	jl::PosixIO(parent, options).sync_directory();
	// The old list moves aside before the fresh one takes its name; a start that finds only the old one refuses
	// (DatabasePool::open_replica_io), so a cut swap is run again, never started on an empty list.
	const auto old = base / (journal + ".replicas.old");
	if (fs::exists(list)) {
		fs::remove_all(old);
		fs::rename(list, old);
	}
	fs::rename(made, list);
	jl::PosixIO(parent, options).sync_directory();
	held.reset();
	held_io.reset();
	fs::remove_all(old);
	return std::move(walk.result);
}
