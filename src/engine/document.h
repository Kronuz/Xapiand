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

#include <cassert>                // for assert
#include <cstddef>                 // for std::size_t
#include <cstdint>                 // for std::uint32_t, std::uint8_t
#include <functional>              // for std::function
#ifdef ENGINE_CENSUS
#include <map>                     // for std::map
#endif
#include <memory>                  // for std::unique_ptr
#include <memory_resource>         // for std::pmr::memory_resource, std::pmr::polymorphic_allocator
#include <new>                     // for placement new
#include <span>                    // for std::span
#include <string>                  // for std::string
#include <string_view>             // for std::string_view
#include <utility>                 // for std::exchange, std::move
#include <vector>                  // for std::vector

#include "engine/types.h"          // for docid, termcount, termpos, valueno


namespace engine {

// The field of a document's id: its terms are the document's key (the id's type character and its
// bytes). A document names its key with set_key; a term of this field is the key's (a query for it
// finds the document), and holds no postings of its own. The key's bytes are the host's.
inline constexpr std::string_view KEY_FIELD = "_id";

// What a field holds, which is the most its postings need to keep: `boolean` the documents that
// have a term (wdf 0), `terms` also the frequencies, `text` also the positions.
enum class FieldKind : std::uint8_t {
	boolean,
	terms,
	text,
};

// A field of one document: a name the host gives it (any bytes, matched exactly) and the widest
// kind the document asked for.
// Its name lives in the document's resource (allocator-aware, so a document's copy into a resource moves it there).
struct PreparedWrite;

struct Field {
	using allocator_type = std::pmr::polymorphic_allocator<>;

	std::pmr::string name;
	FieldKind kind = FieldKind::terms;
	std::uint32_t id = 0;  // the FieldRef that names it in its document: a native may index its fields by it

	Field() = default;
	Field(std::string_view name, FieldKind kind, std::uint32_t id, const allocator_type& alloc = {}) : name(name, alloc), kind(kind), id(id) { }
	Field(const Field& other, const allocator_type& alloc) : name(other.name, alloc), kind(other.kind), id(other.id) { }
	Field(Field&& other, const allocator_type& alloc) : name(std::move(other.name), alloc), kind(other.kind), id(other.id) { }
	Field(const Field&) = default;
	Field(Field&&) noexcept = default;
	Field& operator=(const Field&) = default;
	Field& operator=(Field&&) = default;
};

// A field as a document hands it out: valid for the document that made it.
struct FieldRef {
	std::uint32_t id = 0;
};

// Called for each term of a document: its field's name, its bytes, its within-document frequency and
// its positions (increasing, without repeats; empty for a term without them). The views are valid only
// during the call. The key is not a term (set_key).
using TermSink = std::function<void(std::string_view field, std::string_view term, termcount wdf, std::span<const termpos> positions)>;

// A document under construction: its terms, values and stored data, owned by the caller. A term
// is a field and the bytes under it.
//
// The document is built straight into the engine's own representation, so a shard writes it
// without converting it and nothing is built twice. The representation is opaque here; the engine
// that made it is the only one that reads it back.
// A document lives in a memory resource (docs/design/indexing-allocations.md, D3.1): the heap by default, or a
// scope the caller names (a pending generation's region). A copy into a resource is exact, and a move keeps the
// source's resource.
class Document {
public:
	using allocator_type = std::pmr::polymorphic_allocator<>;

	class Native;

	// Destroys a native through the resource it was made in.
	struct NativeDeleter {
		std::pmr::memory_resource* resource = nullptr;
		std::size_t size = 0;
		void operator()(Native* native) const noexcept;
	};
	using NativePtr = std::unique_ptr<Native, NativeDeleter>;

	// The engine's side of a document: the calls below, over its own storage. The engine defines it.
	class Native {
	public:
		virtual ~Native() = default;

		virtual void add_term(const Field& field, std::string_view term, termcount wdf_inc) = 0;
		virtual void add_boolean_term(const Field& field, std::string_view term) = 0;
		virtual void set_key(std::string_view key) = 0;
		virtual void add_posting(const Field& field, std::string_view term, termpos position, termcount wdf_inc) = 0;
		virtual void add_value(valueno slot, std::string_view value) = 0;
		virtual std::string get_value(valueno slot) const = 0;
		virtual void set_data(std::string_view data) = 0;
		virtual std::string_view get_data() const = 0;
		virtual std::string serialize() const = 0;
		// The log form as `prepared` writes it (D3.3), into `out`: Document::serialize_into.
		virtual void serialize_into(std::string& out, const PreparedWrite& prepared) const = 0;
		// Calls the sink for each term, in the order the terms first arrived.
		virtual void terms(const TermSink& sink) const = 0;
		// The heap bytes the document holds, itself included (a Document owns it through a pointer): its storage's
		// capacity, the stored data included.
		virtual std::size_t held_bytes() const noexcept = 0;
		// A copy of this native in `resource`, every container exact.
		virtual NativePtr clone_into(std::pmr::memory_resource* resource) const = 0;
		// Empties the native, keeping its storage.
		virtual void clear() noexcept = 0;

		// D3.3's guard, Debug only: a pended document is sealed at its generation's swap and every mutator asserts it
		// is not. The seal follows the contents: a move carries it and unseals its source, a copy starts unsealed, and
		// every assignment, copy or move, asserts its target is not sealed.
		void seal() noexcept {
#ifndef NDEBUG
			sealed_ = true;
#endif
		}
		bool writable() const noexcept {
#ifndef NDEBUG
			return !sealed_;
#else
			return true;
#endif
		}

#ifdef ENGINE_CENSUS
		// Calls visit(field name + term, wdf, positions) for each term in that order; the number of values set.
		void census_terms(const std::function<void(std::string_view, termcount, std::size_t)>& visit) const {
			std::map<std::string, std::pair<termcount, std::size_t>> sorted;
			terms([&](std::string_view field, std::string_view term, termcount wdf, std::span<const termpos> positions) {
				sorted.emplace(std::string(field).append(term), std::pair{wdf, positions.size()});
			});
			for (const auto& [spelled, counts] : sorted) {
				visit(spelled, counts.first, counts.second);
			}
		}
		virtual std::size_t census_values() const = 0;
#endif

	protected:
		Native() noexcept = default;
		Native(const Native&) noexcept { }
		Native(Native&& other) noexcept { take_seal(other); }
		Native& operator=(const Native&) noexcept {
			assert(writable());
			return *this;
		}
		Native& operator=(Native&& other) noexcept {
			assert(writable());
			take_seal(other);
			return *this;
		}

	private:
		void take_seal([[maybe_unused]] Native& other) noexcept {
#ifndef NDEBUG
			sealed_ = std::exchange(other.sealed_, false);
#endif
		}

#ifndef NDEBUG
		bool sealed_ = false;
#endif
	};

	// An empty document, on the heap or in `resource`. Defined in document.cc.
	Document();
	explicit Document(std::pmr::memory_resource* resource);
	explicit Document(NativePtr native) : native_(std::move(native)) { }
	// A copy of `other` in `resource`: every container exact, so it holds no growth.
	Document(const Document& other, std::pmr::memory_resource* resource);
	Document(Document&&) noexcept = default;
	// Adopts the source's resource and native: containers over two resources would copy element by element. The
	// target is moved from or not sealed (D3.3), and the seal comes with the source's native.
	Document& operator=(Document&& other) noexcept {
		assert(moved_from() || native_->writable());
		if (this != &other) {
			this->~Document();
			::new (static_cast<void*>(this)) Document(std::move(other));
		}
		assert(resource() == other.resource());
		return *this;
	}
	~Document() = default;

	// Seals the document (D3.3): from here on nothing writes it, which every mutator asserts in a Debug build.
	void seal() noexcept {
		native_->seal();
	}

	// The resource the document's storage comes from.
	std::pmr::memory_resource* resource() const noexcept { return fields_.get_allocator().resource(); }

	// True for a document moved from: it holds nothing, in no resource's storage.
	bool moved_from() const noexcept { return native_ == nullptr; }

	// Empties the document, keeping its storage: a builder reused document after document.
	void clear() noexcept {
		assert(native_->writable());
		native_->clear();
		fields_.clear();
		table_.clear();
	}

	// The field of this name, declared by the first call; a later call with a wider kind widens it.
	FieldRef field(std::string_view name, FieldKind kind = FieldKind::terms);

	// Adds wdf_inc to the within-document frequency of the term under the field, creating the
	// term if needed. The term may be empty: it marks that the document has the field.
	void add_term(FieldRef field, std::string_view term, termcount wdf_inc = 1) {
		native_->add_term(at(field), term, wdf_inc);
	}

	// Makes sure the term exists under the field, without changing its frequency.
	void add_boolean_term(FieldRef field, std::string_view term) {
		native_->add_boolean_term(at(field), term);
	}

	// Makes the key the document's: the one string that names the document for replace-by-key,
	// whatever else it is used for. The key is built by the host (database/utils.h document_key); the
	// document also has it as a boolean term of the key field.
	void set_key(std::string_view key) {
		native_->set_key(key);
	}

	// Adds a position to the term under the field, and wdf_inc to its frequency.
	void add_posting(FieldRef field, std::string_view term, termpos position, termcount wdf_inc = 1) {
		native_->add_posting(at(field), term, position, wdf_inc);
	}

	// Sets the value of a slot; an empty value removes it.
	void add_value(valueno slot, std::string_view value) {
		native_->add_value(slot, value);
	}

	// The value of a slot, empty when unset.
	std::string get_value(valueno slot) const {
		return native_->get_value(slot);
	}

	void set_data(std::string_view data) {
		native_->set_data(data);
	}

	// The stored record, a view valid until the document changes.
	std::string_view get_data() const {
		return native_->get_data();
	}

	// Calls the sink for each term, in the order the terms first arrived.
	void terms(const TermSink& sink) const {
		native_->terms(sink);
	}

	// The heap bytes the document holds, its engine's form and its field table: what a pending write holds of it.
	std::size_t held_bytes() const noexcept {
		auto bytes = native_->held_bytes() + fields_.capacity() * sizeof(Field) + table_.capacity() * sizeof(std::uint32_t);
		for (const auto& field : fields_) {
			bytes += heap_bytes(field.name);
		}
		return bytes;
	}

	// The bytes a string holds past its own object: none while it is short enough to live inside it.
	template <typename Allocator>
	static std::size_t heap_bytes(const std::basic_string<char, std::char_traits<char>, Allocator>& s) noexcept {
		return s.capacity() > std::basic_string<char, std::char_traits<char>, Allocator>().capacity() ? s.capacity() + 1 : 0;
	}

	// The engine's own form of the document, for the engine that made it.
	Native& native() noexcept { return *native_; }
	const Native& native() const noexcept { return *native_; }

	// The stored form of a document, as the journal keeps it. Defined by the engine.
	std::string serialize() const {
		return native_->serialize();
	}

	// The log form a write stores (D3.3): this document with `prepared`'s changes (its key for a replace by key,
	// its version in the document and in the version slot, an issued id's slot, its record), written once into
	// `out` at its exact size. The document itself stays as it is.
	void serialize_into(std::string& out, const PreparedWrite& prepared) const {
		native_->serialize_into(out, prepared);
	}
	static Document unserialize(std::string_view serialized);

	// The document a write's log form carries, on the heap: what an apply with no group reads (D3.3).
	Document logged(const PreparedWrite& prepared) const;

private:
	// The field a ref names; a ref from another document, or a default one on an empty document, is
	// out of contract and trips the assert in a debug build.
	const Field& at(FieldRef field) const {
		assert(field.id < fields_.size());
		return fields_[field.id];
	}

	void rebuild(std::size_t slots);

	NativePtr native_;
	std::pmr::vector<Field> fields_;          // by FieldRef::id
	std::pmr::vector<std::uint32_t> table_;  // open addressing over the names past the first few: an id plus one, 0 when empty
};

inline void
Document::NativeDeleter::operator()(Native* native) const noexcept
{
	native->~Native();
	resource->deallocate(native, size);
}

}  // namespace engine
