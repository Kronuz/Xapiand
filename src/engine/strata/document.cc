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

#include "engine/strata/document.h"
#include <algorithm>               // for std::sort, std::unique
#include <cstdint>                 // for std::uint8_t, std::uint64_t
#include <cstring>                 // for std::memcpy

#include "database/utils.h"        // for DB_SLOT_VERSION, DB_SLOT_ID
#include "engine/error.h"          // for Error, errc
#include "engine/shard.h"          // for PreparedWrite
#include "serialize.h"             // for Serialize::version


namespace engine::strata {

namespace {

// Formats 1 and 2 (a flat term, no fields) are named but no longer read.
constexpr std::uint8_t serial_version = 3;

void
put(std::string& out, std::uint64_t value)
{
	while (value >= 0x80) {
		out.push_back(static_cast<char>(value | 0x80));
		value >>= 7;
	}
	out.push_back(static_cast<char>(value));
}


void
put(std::string& out, std::string_view bytes)
{
	put(out, bytes.size());
	out.append(bytes);
}


[[noreturn]] void
malformed(const char* what)
{
	throw Error(errc::syntax, std::string("Bad serialized document: ") + what);
}


// A reader over serialized bytes that never reads past the end.
class Cursor {
public:
	explicit Cursor(std::string_view bytes) : bytes_(bytes) { }

	std::uint64_t number() {
		std::uint64_t value = 0;
		for (unsigned shift = 0; shift < 64; shift += 7) {
			if (bytes_.empty()) {
				malformed("truncated number");
			}
			const auto byte = static_cast<std::uint8_t>(bytes_.front());
			bytes_.remove_prefix(1);
			if (shift == 63 && byte > 1) {
				malformed("number out of range");
			}
			value |= static_cast<std::uint64_t>(byte & 0x7f) << shift;
			if (!(byte & 0x80)) {
				return value;
			}
		}
		malformed("number out of range");
	}

	// A count of entries that each take at least `each` more bytes: it cannot exceed what is left.
	std::size_t count(std::size_t each = 1) {
		const auto n = number();
		if (n > bytes_.size() / each) {
			malformed("count exceeds the input");
		}
		return static_cast<std::size_t>(n);
	}

	std::string_view bytes() {
		const auto n = number();
		if (n > bytes_.size()) {
			malformed("truncated string");
		}
		auto result = bytes_.substr(0, n);
		bytes_.remove_prefix(n);
		return result;
	}

	std::uint8_t byte() {
		if (bytes_.empty()) {
			malformed("truncated");
		}
		const auto result = static_cast<std::uint8_t>(bytes_.front());
		bytes_.remove_prefix(1);
		return result;
	}

	bool done() const noexcept { return bytes_.empty(); }

private:
	std::string_view bytes_;
};

}  // namespace


namespace {

// A short-input hash of a term's bytes, 8 at a time.
std::uint32_t
hash_of(std::string_view bytes) noexcept
{
	constexpr std::uint64_t mul = 0x9e3779b97f4a7c15ULL;
	std::uint64_t h = bytes.size() * mul;
	const char* p = bytes.data();
	std::size_t n = bytes.size();
	for (; n >= 8; n -= 8, p += 8) {
		std::uint64_t w;
		std::memcpy(&w, p, 8);
		h = (h ^ w) * mul;
		h ^= h >> 29;
	}
	if (n) {
		std::uint64_t w = 0;
		std::memcpy(&w, p, n);
		h = (h ^ w) * mul;
		h ^= h >> 29;
	}
	return static_cast<std::uint32_t>(h ^ (h >> 32));
}

// Up to this many terms a field is searched by its hashes in order, with no table.
constexpr std::size_t linear_terms = 8;

}  // namespace


namespace {

// The hash of a term under a field.
std::uint32_t
mix(std::uint32_t hash, std::size_t field) noexcept
{
	hash ^= static_cast<std::uint32_t>(field) * 0x9e3779b1u;
	return hash ^ (hash >> 15);
}

}  // namespace


void
StrataDocument::rebuild(std::size_t slots)
{
	table_.assign(slots, 0);
	const std::size_t mask = slots - 1;
	for (std::size_t i = 0; i < terms_.size(); ++i) {
		auto at = terms_[i].hash & mask;
		while (table_[at]) {
			at = (at + 1) & mask;
		}
		table_[at] = static_cast<std::uint32_t>(i + 1);
	}
}


const DocTerm*
StrataDocument::find_term(const DocField& field, std::string_view bytes) const noexcept
{
	const auto index = static_cast<std::size_t>(&field - fields_.data());
	const auto hash = mix(hash_of(bytes), index);
	if (table_.empty()) {
		for (const auto& t : terms_) {
			if (t.hash == hash && t.field == index && term_bytes(t) == bytes) {
				return &t;
			}
		}
		return nullptr;
	}
	const std::size_t mask = table_.size() - 1;
	for (auto at = hash & mask; table_[at]; at = (at + 1) & mask) {
		const auto& t = terms_[table_[at] - 1];
		if (t.hash == hash && t.field == index && term_bytes(t) == bytes) {
			return &t;
		}
	}
	return nullptr;
}


const DocTerm*
StrataDocument::find_term(std::string_view field_name, std::string_view bytes) const noexcept
{
	const auto* f = field(field_name);
	return f ? find_term(*f, bytes) : nullptr;
}


DocTerm&
StrataDocument::intern(std::size_t field, std::string_view bytes)
{
	const auto hash = mix(hash_of(bytes), field);
	if (table_.empty()) {
		for (auto& t : terms_) {
			if (t.hash == hash && t.field == field && term_bytes(t) == bytes) {
				return t;
			}
		}
	} else {
		const std::size_t mask = table_.size() - 1;
		for (auto at = hash & mask; table_[at]; at = (at + 1) & mask) {
			auto& t = terms_[table_[at] - 1];
			if (t.hash == hash && t.field == field && term_bytes(t) == bytes) {
				return t;
			}
		}
	}
	if (bytes_.size() + bytes.size() > 0xfffffff0u) {
		throw Error(errc::invalid, "The document's terms are too large");
	}
	auto& added = terms_.emplace_back();
	added.field = static_cast<std::uint32_t>(field);
	added.offset = static_cast<std::uint32_t>(bytes_.size());
	added.size = static_cast<std::uint32_t>(bytes.size());
	added.hash = hash;
	bytes_.append(bytes);
	++fields_[field].term_count;
	if (terms_.size() > linear_terms) {
		if (table_.size() < terms_.size() * 2) {
			rebuild(std::max<std::size_t>(table_.size() * 2, 64));
		} else {
			const std::size_t mask = table_.size() - 1;
			auto at = hash & mask;
			while (table_[at]) {
				at = (at + 1) & mask;
			}
			table_[at] = static_cast<std::uint32_t>(terms_.size());
		}
	}
	return added;
}


void
StrataDocument::group(Grouped& out) const
{
	out.starts.assign(fields_.size() + 1, 0);
	for (std::size_t f = 0; f < fields_.size(); ++f) {
		out.starts[f + 1] = out.starts[f] + fields_[f].term_count;
	}
	out.order.resize(terms_.size());
	std::vector<std::uint32_t> next(out.starts.begin(), out.starts.end() - 1);
	for (std::size_t i = 0; i < terms_.size(); ++i) {
		out.order[next[terms_[i].field]++] = static_cast<std::uint32_t>(i);
	}
}


void
StrataDocument::push_position(DocTerm& term, termpos position)
{
	const auto index = static_cast<std::uint32_t>(nodes_.size());
	nodes_.push_back({position, DocTerm::none});
	if (term.last == DocTerm::none) {
		term.first = index;
	} else {
		nodes_[term.last].next = index;
	}
	term.last = index;
	++term.count;
}


std::size_t
StrataDocument::positions_into(const DocTerm& term, termpos* out) const
{
	std::size_t n = 0;
	bool increasing = true;
	for (auto at = term.first; at != DocTerm::none; at = nodes_[at].next) {
		const auto position = nodes_[at].position;
		increasing = increasing && (n == 0 || out[n - 1] < position);
		out[n++] = position;
	}
	if (!increasing) {
		std::sort(out, out + n);
		n = static_cast<std::size_t>(std::unique(out, out + n) - out);
	}
	return n;
}


void
StrataDocument::positions_into(const DocTerm& term, std::vector<termpos>& out) const
{
	out.resize(term.count);
	out.resize(positions_into(term, out.data()));
}


std::vector<termpos>
StrataDocument::positions_of(const DocTerm& term) const
{
	std::vector<termpos> out;
	positions_into(term, out);
	return out;
}


const DocField*
StrataDocument::field(std::string_view name) const noexcept
{
	for (const auto& f : fields_) {
		if (f.name == name) {
			return &f;
		}
	}
	return nullptr;
}


std::size_t
StrataDocument::field_of(const Field& field)
{
	constexpr std::uint32_t cached_ids = 1024;  // the host numbers a document's fields from 0
	const auto id = field.id;
	const std::string_view name = field.name;
	if (id < slot_.size() && slot_[id] && fields_[slot_[id] - 1].name == name) {
		return slot_[id] - 1;
	}
	std::size_t index = 0;
	while (index < fields_.size() && fields_[index].name != name) {
		++index;
	}
	if (index == fields_.size()) {
		fields_.emplace_back();
		fields_.back().name.assign(field.name);
	}
	if (id < cached_ids) {
		if (id >= slot_.size()) {
			slot_.resize(id + 1, 0);
		}
		slot_[id] = static_cast<std::uint32_t>(index + 1);
	}
	return index;
}


DocTerm&
StrataDocument::term_of(const Field& field, std::string_view term)
{
	const auto index = field_of(field);
	auto& f = fields_[index];
	f.kind = std::max(f.kind, field.kind);
	return intern(index, term);
}


void
StrataDocument::add_term(const Field& field, std::string_view term, termcount wdf_inc)
{
	assert(writable());   // D3.3: nothing writes a sealed document
	if (field.name == KEY_FIELD) {
		key_wdf_ += wdf_inc;
		return;
	}
	term_of(field, term).wdf += wdf_inc;
}


void
StrataDocument::add_boolean_term(const Field& field, std::string_view term)
{
	add_term(field, term, 0);
}


void
StrataDocument::set_key(std::string_view key)
{
	assert(writable());
	key_.assign(key);
}


void
StrataDocument::add_posting(const Field& field, std::string_view term, termpos position, termcount wdf_inc)
{
	assert(writable());
	if (field.name == KEY_FIELD) {
		key_wdf_ += wdf_inc;
		return;
	}
	auto& entry = term_of(field, term);
	entry.wdf += wdf_inc;
	push_position(entry, position);
}


namespace {

// The first value at or past a slot.
template <typename Values>
auto
value_at(Values& values, valueno slot) noexcept
{
	return std::lower_bound(values.begin(), values.end(), slot, [](const auto& value, valueno s) { return value.slot < s; });
}

}  // namespace


StrataDocument::StrataDocument(const allocator_type& alloc) :
	fields_(alloc), terms_(alloc), table_(alloc), bytes_(alloc), nodes_(alloc), slot_(alloc), values_(alloc), data_(alloc), key_(alloc)
{
}


StrataDocument::StrataDocument(const StrataDocument& other, const allocator_type& alloc) :
	fields_(other.fields_, alloc),
	terms_(other.terms_, alloc),
	table_(other.table_, alloc),
	bytes_(other.bytes_, alloc),
	nodes_(other.nodes_, alloc),
	slot_(other.slot_, alloc),
	values_(other.values_, alloc),
	data_(other.data_, alloc),
	key_(other.key_, alloc),
	key_wdf_(other.key_wdf_),
	version_(other.version_),
	replayed_(other.replayed_)
{
}


Document::NativePtr
StrataDocument::clone_into(std::pmr::memory_resource* resource) const
{
	void* at = resource->allocate(sizeof(StrataDocument));
	try {
		return Document::NativePtr(::new (at) StrataDocument(*this, resource), {resource, sizeof(StrataDocument)});
	} catch (...) {
		resource->deallocate(at, sizeof(StrataDocument));
		throw;
	}
}


void
StrataDocument::clear() noexcept
{
	assert(writable());
	fields_.clear();
	terms_.clear();
	table_.clear();
	bytes_.clear();
	nodes_.clear();
	slot_.clear();
	values_.clear();
	data_.clear();
	key_.clear();
	key_wdf_ = 0;
	version_ = 0;
	replayed_ = false;
}


void
StrataDocument::add_value(valueno slot, std::string_view value)
{
	assert(writable());
	auto it = value_at(values_, slot);
	const bool found = it != values_.end() && it->slot == slot;
	if (value.empty()) {
		if (found) {
			values_.erase(it);
		}
	} else if (found) {
		it->bytes.assign(value);
	} else {
		values_.emplace(it, slot, value);
	}
}


std::string
StrataDocument::get_value(valueno slot) const
{
	auto it = value_at(values_, slot);
	return it != values_.end() && it->slot == slot ? std::string(it->bytes) : std::string();
}


void
StrataDocument::set_data(std::string_view data)
{
	assert(writable());
	data_.assign(data);
}


std::string_view
StrataDocument::get_data() const
{
	return data_;
}


std::size_t
StrataDocument::held_bytes() const noexcept
{
	auto bytes = sizeof(*this) + fields_.capacity() * sizeof(DocField) + terms_.capacity() * sizeof(DocTerm) +
		table_.capacity() * sizeof(std::uint32_t) + nodes_.capacity() * sizeof(Node) + slot_.capacity() * sizeof(std::uint32_t) +
		values_.capacity() * sizeof(DocValue) + Document::heap_bytes(bytes_) + Document::heap_bytes(data_) + Document::heap_bytes(key_);
	for (const auto& field : fields_) {
		bytes += Document::heap_bytes(field.name);
	}
	for (const auto& value : values_) {
		bytes += Document::heap_bytes(value.bytes);
	}
	return bytes;
}


namespace {

// Counts the bytes a log form takes, as a sink of write_log_form.
struct SizeSink {
	std::size_t size = 0;
	void push_back(char) noexcept { ++size; }
	void append(std::string_view bytes) noexcept { size += bytes.size(); }
};

void
put(SizeSink& out, std::uint64_t value) noexcept
{
	do {
		++out.size;
		value >>= 7;
	} while (value != 0);
}

void
put(SizeSink& out, std::string_view bytes) noexcept
{
	put(out, bytes.size());
	out.size += bytes.size();
}

// The thread's scratch for a log form's positions and groups, its capacity kept across documents.
struct LogScratch {
	std::vector<termpos> positions;
	StrataDocument::Grouped grouped;
	std::vector<const DocValue*> values;
	std::vector<DocValue> changed;
};

LogScratch&
log_scratch()
{
	thread_local LogScratch scratch;
	return scratch;
}

}  // namespace


// format, written version, key, key frequency, data, values (slot, bytes), fields (name, kind, terms (term, wdf,
// positions as increasing deltas)).
template <typename Out>
void
StrataDocument::write_log_form(Out& out, rev version, std::string_view key, std::string_view data, std::span<const DocValue* const> values) const
{
	auto& scratch = log_scratch();
	out.push_back(static_cast<char>(serial_version));
	put(out, version);
	put(out, key);
	put(out, key_wdf_);
	put(out, data);
	put(out, values.size());
	for (const auto* value : values) {
		put(out, value->slot);
		put(out, std::string_view(value->bytes));
	}
	put(out, fields_.size());
	for (std::size_t f = 0; f < fields_.size(); ++f) {
		const auto& field = fields_[f];
		put(out, std::string_view(field.name));
		out.push_back(static_cast<char>(field.kind));
		put(out, field.term_count);
		for (auto at = scratch.grouped.starts[f]; at < scratch.grouped.starts[f + 1]; ++at) {
			const auto& info = terms_[scratch.grouped.order[at]];
			put(out, term_bytes(info));
			put(out, info.wdf);
			positions_into(info, scratch.positions);
			put(out, scratch.positions.size());
			termpos previous = 0;
			for (auto position : scratch.positions) {
				put(out, position - previous);
				previous = position;
			}
		}
	}
}


std::string
StrataDocument::serialize() const
{
	auto& scratch = log_scratch();
	group(scratch.grouped);
	scratch.values.clear();
	for (const auto& value : values_) {
		scratch.values.push_back(&value);
	}
	std::string out;
	write_log_form(out, version_, key_, data_, scratch.values);
	return out;
}


void
StrataDocument::serialize_into(std::string& out, const PreparedWrite& prepared) const
{
	auto& scratch = log_scratch();
	group(scratch.grouped);
	// The values with the write's: the version slot always (its stamp), an issued id's slot when it has one.
	scratch.changed.clear();
	scratch.changed.emplace_back(DB_SLOT_VERSION, Serialize::version(prepared.result.version));
	if (!prepared.id_slot.empty()) {
		scratch.changed.emplace_back(DB_SLOT_ID, prepared.id_slot);
	}
	std::sort(scratch.changed.begin(), scratch.changed.end(), [](const auto& a, const auto& b) { return a.slot < b.slot; });
	scratch.values.clear();
	auto change = scratch.changed.begin();
	for (const auto& value : values_) {
		for (; change != scratch.changed.end() && change->slot < value.slot; ++change) {
			scratch.values.push_back(&*change);
		}
		if (change != scratch.changed.end() && change->slot == value.slot) {
			scratch.values.push_back(&*change++);
		} else {
			scratch.values.push_back(&value);
		}
	}
	for (; change != scratch.changed.end(); ++change) {
		scratch.values.push_back(&*change);
	}
	const std::string_view key = prepared.op == WriteOp::replace_key ? std::string_view(prepared.key) : std::string_view(key_);
	const std::string_view data = prepared.record ? std::string_view(*prepared.record) : std::string_view(data_);
	SizeSink size;
	write_log_form(size, prepared.result.version, key, data, scratch.values);
	out.clear();
	out.reserve(size.size);
	write_log_form(out, prepared.result.version, key, data, scratch.values);
}


void
StrataDocument::unserialize_from(std::string_view serialized)
{
	assert(writable());
	Cursor in(serialized);
	const auto format = in.byte();
	if (format == 1 || format == 2) {
		malformed("formats 1 and 2 predate fields and are no longer read");
	}
	if (format != serial_version) {
		malformed("unknown version");
	}
	StrataDocument result(get_allocator());
	result.version_ = in.number();
	result.replayed_ = result.version_ != 0;
	result.key_.assign(in.bytes());
	const auto key_wdf = in.number();
	if (key_wdf > 0xffffffffULL) {
		malformed("key frequency out of range");
	}
	result.key_wdf_ = static_cast<termcount>(key_wdf);
	result.data_.assign(in.bytes());
	for (auto n = in.count(2); n; --n) {
		const auto slot = in.number();
		if (slot > 0xffffffffULL) {
			malformed("value slot out of range");
		}
		const auto value = in.bytes();
		if (value.empty()) {
			malformed("empty value");
		}
		result.add_value(static_cast<valueno>(slot), value);
	}
	for (auto f = in.count(3); f; --f) {
		const auto name = in.bytes();
		const auto kind = in.byte();
		if (name.empty() || name == KEY_FIELD) {
			malformed("field name");
		}
		if (kind > static_cast<std::uint8_t>(FieldKind::text)) {
			malformed("field kind");
		}
		if (result.field(name)) {
			malformed("field twice");
		}
		const auto field = result.fields_.size();
		auto& added_field = result.fields_.emplace_back();
		added_field.name.assign(name);
		added_field.kind = static_cast<FieldKind>(kind);
		for (auto n = in.count(3); n; --n) {
			const auto term = in.bytes();
			const auto wdf = in.number();
			if (wdf > 0xffffffffULL) {
				malformed("wdf out of range");
			}
			const auto before = result.terms_.size();
			auto& info = result.intern(field, term);
			if (result.terms_.size() == before) {
				malformed("term twice");
			}
			info.wdf = static_cast<termcount>(wdf);
			std::uint64_t position = 0;
			for (auto p = in.count(); p; --p) {
				position += in.number();
				if (position > 0xffffffffULL) {
					malformed("position out of range");
				}
				result.push_position(info, static_cast<termpos>(position));
			}
		}
	}
	if (!in.done()) {
		malformed("trailing bytes");
	}
	*this = std::move(result);
}


void
StrataDocument::terms(const TermSink& sink) const
{
	std::vector<termpos> positions;
	for (const auto& info : terms_) {
		positions_into(info, positions);
		sink(fields_[info.field].name, term_bytes(info), info.wdf, positions);
	}
}


#ifdef ENGINE_CENSUS
std::size_t
StrataDocument::census_values() const
{
	return values_.size();
}
#endif


Document::NativePtr
new_native(std::pmr::memory_resource* resource)
{
	void* at = resource->allocate(sizeof(StrataDocument));
	return Document::NativePtr(::new (at) StrataDocument(resource), {resource, sizeof(StrataDocument)});
}


LogDocument
read_log_form(std::string_view serialized, ::strata::view_storage& storage)
{
	Cursor in(serialized);
	const auto format = in.byte();
	if (format == 1 || format == 2) {
		malformed("formats 1 and 2 predate fields and are no longer read");
	}
	if (format != serial_version) {
		malformed("unknown version");
	}
	LogDocument doc;
	doc.version = in.number();
	doc.key = in.bytes();
	const auto key_wdf = in.number();
	if (key_wdf > 0xffffffffULL) {
		malformed("key frequency out of range");
	}
	doc.key_wdf = static_cast<termcount>(key_wdf);
	doc.data = in.bytes();
	doc.values = storage.take<prospect::slot_value>(in.count(2));
	for (std::size_t v = 0; v < doc.values.size(); ++v) {
		const auto slot = in.number();
		if (slot > 0xffffffffULL) {
			malformed("value slot out of range");
		}
		if (v > 0 && slot <= doc.values[v - 1].slot) {
			malformed("values out of order");   // serialize writes them by slot, each once
		}
		doc.values[v] = {static_cast<std::uint32_t>(slot), in.bytes()};
		if (doc.values[v].bytes.empty()) {
			malformed("empty value");
		}
	}
	const auto fields = storage.take<LogField>(in.count(3));
	for (std::size_t f = 0; f < fields.size(); ++f) {
		auto& field = fields[f];
		field.name = in.bytes();
		const auto kind = in.byte();
		if (field.name.empty() || field.name == KEY_FIELD) {
			malformed("field name");
		}
		if (kind > static_cast<std::uint8_t>(FieldKind::text)) {
			malformed("field kind");
		}
		for (std::size_t g = 0; g < f; ++g) {
			if (fields[g].name == field.name) {
				malformed("field twice");
			}
		}
		field.kind = static_cast<FieldKind>(kind);
		const auto terms = storage.take<prospect::term_entry>(in.count(3));
		for (auto& term : terms) {
			term.term = in.bytes();
			const auto wdf = in.number();
			if (wdf > 0xffffffffULL) {
				malformed("wdf out of range");
			}
			term.wdf = static_cast<std::uint32_t>(wdf);
			field.length += wdf;
			const auto positions = storage.take<std::uint32_t>(in.count());
			std::uint64_t position = 0;
			for (auto& at : positions) {
				position += in.number();
				if (position > 0xffffffffULL) {
					malformed("position out of range");
				}
				at = static_cast<std::uint32_t>(position);
			}
			term.positions = positions;
		}
		field.terms = terms;
	}
	doc.fields = fields;
	if (!in.done()) {
		malformed("trailing bytes");
	}
	return doc;
}


void
set_value(LogDocument& doc, valueno slot, std::string_view bytes, ::strata::view_storage& storage)
{
	const auto it = value_at(doc.values, slot);
	if (it != doc.values.end() && it->slot == slot) {
		it->bytes = bytes;
		return;
	}
	const auto at = static_cast<std::size_t>(it - doc.values.begin());
	const auto values = storage.take<prospect::slot_value>(doc.values.size() + 1);
	std::copy(doc.values.begin(), it, values.begin());
	values[at] = {slot, bytes};
	std::copy(it, doc.values.end(), values.begin() + static_cast<std::ptrdiff_t>(at) + 1);
	doc.values = values;
}


Document
unserialize_document(std::string_view serialized)
{
	Document doc;
	strata_document(doc).unserialize_from(serialized);
	return doc;
}


StrataDocument&
strata_document(Document& doc)
{
	return static_cast<StrataDocument&>(doc.native());
}


const StrataDocument&
strata_document(const Document& doc)
{
	return static_cast<const StrataDocument&>(doc.native());
}

}  // namespace engine::strata
