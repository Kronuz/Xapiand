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

#pragma once

#include <cassert>                 // for assert
#include <cstddef>                 // for std::size_t
#include <cstdint>                 // for std::uint32_t
#include <memory_resource>         // for std::pmr containers
#include <span>                    // for std::span
#include <string>                  // for std::string
#include <string_view>             // for std::string_view
#include <vector>                  // for std::vector

#include "prospect/reader.hh"      // for prospect::term_entry
#include "prospect/values.hh"      // for prospect::slot_value
#include "strata/core/reader.hh"   // for strata::view_storage

#include "engine/document.h"       // for Document


// The strata implementation of the engine seam. Only files in this directory name strata or prospect.
namespace engine::strata {

// One term of a document: its field, its bytes in the document's arena, its within-document frequency, and its
// positions as a chain through the document's position nodes, in arrival order.
struct DocTerm {
	static constexpr std::uint32_t none = 0xffffffffu;
	std::uint32_t field = 0;       // index into the document's fields
	std::uint32_t offset = 0;
	std::uint32_t size = 0;
	termcount wdf = 0;
	std::uint32_t hash = 0;
	std::uint32_t first = none;
	std::uint32_t last = none;
	std::uint32_t count = 0;
};

// A field of a document: its name, the widest kind the document asked for, and how many terms it has. Allocator-aware,
// so the document's vector puts the name in the document's resource.
struct DocField {
	using allocator_type = std::pmr::polymorphic_allocator<>;

	std::pmr::string name;
	FieldKind kind = FieldKind::boolean;
	std::uint32_t term_count = 0;

	explicit DocField(const allocator_type& alloc = {}) : name(alloc) { }
	DocField(const DocField& other, const allocator_type& alloc) : name(other.name, alloc), kind(other.kind), term_count(other.term_count) { }
	DocField(DocField&& other, const allocator_type& alloc) : name(std::move(other.name), alloc), kind(other.kind), term_count(other.term_count) { }
	DocField(const DocField&) = default;
	DocField(DocField&&) noexcept = default;
	DocField& operator=(const DocField&) = default;
	DocField& operator=(DocField&&) = default;
};

// A value of a document: its slot and bytes, in the document's resource like `DocField::name`.
struct DocValue {
	using allocator_type = std::pmr::polymorphic_allocator<>;

	valueno slot = 0;
	std::pmr::string bytes;

	explicit DocValue(const allocator_type& alloc = {}) : bytes(alloc) { }
	DocValue(valueno s, std::string_view b, const allocator_type& alloc = {}) : slot(s), bytes(b, alloc) { }
	DocValue(const DocValue& other, const allocator_type& alloc) : slot(other.slot), bytes(other.bytes, alloc) { }
	DocValue(DocValue&& other, const allocator_type& alloc) : slot(other.slot), bytes(std::move(other.bytes), alloc) { }
	DocValue(const DocValue&) = default;
	DocValue(DocValue&&) noexcept = default;
	DocValue& operator=(const DocValue&) = default;
	DocValue& operator=(DocValue&&) = default;
};

// The document of the strata implementation: its terms by field, values, stored data and key, held in
// memory until the shard hands them to the index.
class StrataDocument final : public Document::Native {
public:
	using allocator_type = std::pmr::polymorphic_allocator<>;

	explicit StrataDocument(const allocator_type& alloc = {});
	// A copy in `alloc`'s resource, every container exact.
	StrataDocument(const StrataDocument& other, const allocator_type& alloc);
	// The seal follows the contents (Native's moves): the move assignment asserts its target is not sealed.
	StrataDocument(StrataDocument&&) noexcept = default;
	StrataDocument& operator=(StrataDocument&&) = default;

	allocator_type get_allocator() const noexcept { return terms_.get_allocator(); }

	void add_term(const Field& field, std::string_view term, termcount wdf_inc) override;
	void add_boolean_term(const Field& field, std::string_view term) override;
	void set_key(std::string_view key) override;
	void add_posting(const Field& field, std::string_view term, termpos position, termcount wdf_inc) override;
	void add_value(valueno slot, std::string_view value) override;
	std::string get_value(valueno slot) const override;
	void set_data(std::string_view data) override;
	std::string_view get_data() const override;
	std::string serialize() const override;
	void serialize_into(std::string& out, const PreparedWrite& prepared) const override;
	void terms(const TermSink& sink) const override;
	std::size_t held_bytes() const noexcept override;
	Document::NativePtr clone_into(std::pmr::memory_resource* resource) const override;
	void clear() noexcept override;
#ifdef ENGINE_CENSUS
	std::size_t census_values() const override;
#endif

	// The key that names the document, empty when it has none.
	std::string_view key() const noexcept { return key_; }
	// The frequencies the host gave the key field's terms: they count in the document's length but are
	// not postings (the key is the index's, not a term).
	termcount key_wdf() const noexcept { return key_wdf_; }
	std::string_view data() const noexcept { return data_; }
	// The fields that have terms, in the order they first arrived.
	const std::pmr::vector<DocField>& fields() const noexcept { return fields_; }
	// Every term of every field, in the order they first arrived.
	const std::pmr::vector<DocTerm>& terms() const noexcept { return terms_; }
	// The terms grouped by field: order[starts[f] .. starts[f + 1]) are the indexes into terms() of field f's, in the
	// order they arrived.
	struct Grouped {
		std::vector<std::uint32_t> order;
		std::vector<std::uint32_t> starts;
	};
	void group(Grouped& out) const;
	// The field of this name, or null.
	const DocField* field(std::string_view name) const noexcept;
	// The term under a field, or null.
	const DocTerm* find_term(const DocField& field, std::string_view bytes) const noexcept;
	const DocTerm* find_term(std::string_view field, std::string_view bytes) const noexcept;
	std::string_view term_bytes(const DocTerm& term) const noexcept { return std::string_view(bytes_).substr(term.offset, term.size); }
	// Replaces `out` with the term's positions, increasing and without repeats.
	void positions_into(const DocTerm& term, std::vector<termpos>& out) const;
	// Writes the term's positions, increasing and without repeats, into `out` (room for `term.count`); their number.
	std::size_t positions_into(const DocTerm& term, termpos* out) const;
	std::vector<termpos> positions_of(const DocTerm& term) const;
	// The values, by slot.
	const std::pmr::vector<DocValue>& values() const noexcept { return values_; }

	// The version this document was written at: the shard stamps it when it writes, the log keeps it,
	// and replay reads it back. 0 until written.
	rev version() const noexcept { return version_; }
	void stamp(rev version) noexcept {
		assert(writable());   // D3.3: the version is the write's argument, never the pended document's
		version_ = version;
		replayed_ = false;
	}
	// True for a document read from the log: the shard applies it only if the index is not already at
	// its version.
	bool replayed() const noexcept { return replayed_; }

	// Replaces this document's content with what `serialized` holds. Raises errc::syntax on bytes
	// that are not a serialized document.
	void unserialize_from(std::string_view serialized);

private:
	// The term under a field, created empty when absent; the field's kind widens to the call's.
	DocTerm& term_of(const Field& field, std::string_view term);
	std::size_t field_of(const Field& field);
	DocTerm& intern(std::size_t field, std::string_view bytes);
	void rebuild(std::size_t slots);
	// Writes the log form into `out` (any sink with push_back and append): serialize's, with the given changes.
	template <typename Out>
	void write_log_form(Out& out, rev version, std::string_view key, std::string_view data, std::span<const DocValue* const> values) const;
	void push_position(DocTerm& term, termpos position);

	std::pmr::vector<DocField> fields_;
	std::pmr::vector<DocTerm> terms_;
	std::pmr::vector<std::uint32_t> table_;  // open addressing over (field, bytes): a term's index plus one, 0 when empty
	std::pmr::string bytes_;                // the bytes of every term
	struct Node {
		termpos position;
		std::uint32_t next;
	};
	std::pmr::vector<Node> nodes_;          // the positions of every term, chained per term
	std::pmr::vector<std::uint32_t> slot_;  // the host's field id to its index in fields_ plus one, 0 when not seen
	std::pmr::vector<DocValue> values_;     // sorted by slot
	std::pmr::string data_;
	std::pmr::string key_;
	termcount key_wdf_ = 0;
	rev version_ = 0;
	bool replayed_ = false;
};

// An empty native in `resource`.
Document::NativePtr new_native(std::pmr::memory_resource* resource = std::pmr::get_default_resource());

// The document the journal's bytes hold.
Document unserialize_document(std::string_view serialized);

// A field of a log form read in place: its terms in the log's order, `length` the sum of their wdf.
struct LogField {
	std::string_view name;
	FieldKind kind = FieldKind::boolean;
	std::span<const prospect::term_entry> terms;
	std::uint64_t length = 0;
};

// A document's log form (StrataDocument::serialize's format) read in place: its bytes are views of the log form,
// its arrays and positions come from a `strata::view_storage`, so it lives as long as both.
struct LogDocument {
	rev version = 0;
	std::string_view key;
	termcount key_wdf = 0;
	std::string_view data;
	std::span<prospect::slot_value> values;   // by slot, none empty
	std::span<const LogField> fields;
};

// Reads `serialized` in place, checked as unserialize_from checks it but for a term twice in a field, which the
// index checks (its parts are not `checked`). Raises errc::syntax on bytes that are not a serialized document.
LogDocument read_log_form(std::string_view serialized, ::strata::view_storage& storage);

// Sets `slot`'s value to `bytes`, borrowed, taking a new array from `storage` when the document has no value there.
void set_value(LogDocument& doc, valueno slot, std::string_view bytes, ::strata::view_storage& storage);

// The strata document inside an engine document of this implementation.
StrataDocument& strata_document(Document& doc);
const StrataDocument& strata_document(const Document& doc);

}  // namespace engine::strata
