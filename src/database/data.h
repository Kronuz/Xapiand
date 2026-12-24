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

#include <cstddef>                                // for std::size_t
#include <cstdint>
#include <memory>                                 // for std::construct_at, std::destroy_n
#include <new>                                    // for std::launder
#include <string>
#include <string_view>
#include <utility>                                // for std::forward, std::move
#include <vector>                                 // for std::vector
#include <set>                                    // for std::set


class MsgPack;


constexpr int STORED_CONTENT_TYPE  = 0;
constexpr int STORED_BLOB          = 1;

constexpr char DATABASE_DATA_HEADER_MAGIC        = 0x11;
constexpr char DATABASE_DATA_FOOTER_MAGIC        = 0x15;

constexpr std::string_view DATABASE_DATA_EMPTY     = std::string_view("\x11\x00\x15", 3);
constexpr std::string_view DATABASE_DATA_MAP       = std::string_view("\x11\x03\x00\x00\x80\x00\x15", 7);
constexpr std::string_view DATABASE_DATA_UNDEFINED = std::string_view("\x11\x05\x00\x00\xd4\x00\x00\x00\x15", 9);

constexpr std::string_view ANY_CONTENT_TYPE               = "*/*";
constexpr std::string_view HTML_CONTENT_TYPE              = "text/html";
constexpr std::string_view TEXT_CONTENT_TYPE              = "text/plain";
constexpr std::string_view JSON_CONTENT_TYPE              = "application/json";
constexpr std::string_view X_JSON_CONTENT_TYPE            = "application/x-json";
constexpr std::string_view YAML_CONTENT_TYPE              = "application/yaml";
constexpr std::string_view X_YAML_CONTENT_TYPE            = "application/x-yaml";
constexpr std::string_view NDJSON_CONTENT_TYPE            = "application/ndjson";
constexpr std::string_view X_NDJSON_CONTENT_TYPE          = "application/x-ndjson";
constexpr std::string_view MSGPACK_CONTENT_TYPE           = "application/msgpack";
constexpr std::string_view X_MSGPACK_CONTENT_TYPE         = "application/x-msgpack";
constexpr std::string_view FORM_URLENCODED_CONTENT_TYPE   = "application/www-form-urlencoded";
constexpr std::string_view X_FORM_URLENCODED_CONTENT_TYPE = "application/x-www-form-urlencoded";


struct ct_type_t {
	std::string first;
	std::string second;

	ct_type_t() = default;

	ct_type_t(const std::string& first, const std::string& second);

	ct_type_t(std::string_view ct_type_str);

	ct_type_t(const char* ct_type_str);

	bool operator==(const ct_type_t& other) const noexcept;

	bool operator!=(const ct_type_t& other) const noexcept;

	bool operator<(const ct_type_t& other) const noexcept;

	void clear() noexcept;

	bool empty() const noexcept;

	std::string to_string() const;
};


extern const ct_type_t no_type;
extern const ct_type_t any_type;
extern const ct_type_t html_type;
extern const ct_type_t text_type;
extern const ct_type_t json_type;
extern const ct_type_t x_json_type;
extern const ct_type_t yaml_type;
extern const ct_type_t x_yaml_type;
extern const ct_type_t ndjson_type;
extern const ct_type_t x_ndjson_type;
extern const ct_type_t msgpack_type;
extern const ct_type_t x_msgpack_type;
extern const std::vector<const ct_type_t*> msgpack_serializers;


struct Accept {
	int position;
	double priority;

	ct_type_t ct_type;
	int indent;

	Accept(int position, double priority, ct_type_t ct_type, int indent);
};


template <typename T>
struct accept_preference_comp {
	constexpr bool operator()(const T& l, const T& r) const noexcept {
		if (l.priority == r.priority) {
			return l.position < r.position;
		}
		return l.priority > r.priority;
	}
};

using accept_set_t = std::set<Accept, accept_preference_comp<Accept>>;


// A few elements inline and the rest on the heap, contiguous either way: a record holds its main object and rarely
// more (docs/design/indexing-allocations.md, D3.4). Once past N, every element moves to the heap until clear().
template <typename T, std::size_t N>
class InlineVector {
	alignas(T) unsigned char inline_[N * sizeof(T)];
	std::size_t inline_size_ = 0;
	std::vector<T> heap_;   // every element, while more than N are held

	T* inline_data() noexcept { return std::launder(reinterpret_cast<T*>(inline_)); }
	const T* inline_data() const noexcept { return std::launder(reinterpret_cast<const T*>(inline_)); }

	void spill() {
		heap_.reserve(2 * N);
		for (std::size_t i = 0; i < inline_size_; ++i) {
			heap_.push_back(std::move(inline_data()[i]));
		}
		std::destroy_n(inline_data(), inline_size_);
		inline_size_ = 0;
	}

public:
	InlineVector() noexcept = default;

	InlineVector(const InlineVector& other) {
		for (const auto& v : other) {
			emplace_back(v);
		}
	}

	InlineVector(InlineVector&& other) noexcept : heap_(std::move(other.heap_)) {
		for (std::size_t i = 0; i < other.inline_size_; ++i) {
			std::construct_at(inline_data() + i, std::move(other.inline_data()[i]));
		}
		inline_size_ = other.inline_size_;
		other.clear();
	}

	InlineVector& operator=(const InlineVector& other) {
		if (this != &other) {
			clear();
			for (const auto& v : other) {
				emplace_back(v);
			}
		}
		return *this;
	}

	InlineVector& operator=(InlineVector&& other) noexcept {
		if (this != &other) {
			clear();
			heap_ = std::move(other.heap_);
			for (std::size_t i = 0; i < other.inline_size_; ++i) {
				std::construct_at(inline_data() + i, std::move(other.inline_data()[i]));
			}
			inline_size_ = other.inline_size_;
			other.clear();
		}
		return *this;
	}

	~InlineVector() { std::destroy_n(inline_data(), inline_size_); }

	template <typename... Args>
	T& emplace_back(Args&&... args) {
		if (heap_.empty()) {
			if (inline_size_ < N) {
				auto* v = std::construct_at(inline_data() + inline_size_, std::forward<Args>(args)...);
				++inline_size_;
				return *v;
			}
			T v(std::forward<Args>(args)...);   // built before the spill: args may name an element
			spill();
			return heap_.emplace_back(std::move(v));
		}
		return heap_.emplace_back(std::forward<Args>(args)...);
	}

	// Empties it; the heap keeps its capacity.
	void clear() noexcept {
		std::destroy_n(inline_data(), inline_size_);
		inline_size_ = 0;
		heap_.clear();
	}

	T* begin() noexcept { return heap_.empty() ? inline_data() : heap_.data(); }
	T* end() noexcept { return begin() + size(); }
	const T* begin() const noexcept { return heap_.empty() ? inline_data() : heap_.data(); }
	const T* end() const noexcept { return begin() + size(); }
	std::size_t size() const noexcept { return heap_.empty() ? inline_size_ : heap_.size(); }
	bool empty() const noexcept { return size() == 0; }
	T& operator[](std::size_t i) noexcept { return begin()[i]; }
	const T& operator[](std::size_t i) const noexcept { return begin()[i]; }
};


class Locator {
	std::string _raw_holder;
	mutable std::string _raw_decompressed;

public:
	enum class Type : uint8_t {
		inplace,
		stored,
		lz4_compressed_inplace,
		lz4_compressed_stored,
		zstd_compressed_inplace,
		zstd_compressed_stored,
	};

	Type type;

	ct_type_t ct_type;

	std::string_view raw;

	ssize_t volume;
	size_t offset;
	size_t size;

	template <typename C, typename = std::enable_if_t<not std::is_same<Locator, std::decay_t<C>>::value>>
	Locator(C&& ct_type) :
		type(Type::zstd_compressed_inplace),
		ct_type(std::forward<C>(ct_type)),
		volume(-1),
		offset(0),
		size(0) { }

	template <typename C, typename = std::enable_if_t<not std::is_same<Locator, std::decay_t<C>>::value>>
	Locator(C&& ct_type, ssize_t volume, size_t offset, size_t size) :
		type(Type::stored),
		ct_type(std::forward<C>(ct_type)),
		volume(volume),
		offset(volume == -1 ? 0 : offset),
		size(volume == -1 ? 0 : size) { }

	// A copy or a move views its own holder where the source viewed the source's.
	Locator(const Locator& other);
	Locator(Locator&& other) noexcept;
	Locator& operator=(const Locator& other);
	Locator& operator=(Locator&& other) noexcept;

	void data(std::string_view new_data);

	void data(std::string&& new_data);

	std::string_view data() const;

	static Locator unserialize(std::string_view locator_str);

	// Appends its serialized form to `out`; nothing when it has no data.
	void serialize_into(std::string& out) const;

	// How many records this process has zstd-compressed (tests count a write's compressions).
	static std::uint64_t compressions() noexcept;

	bool operator==(const Locator& other) const noexcept;

	bool operator!=(const Locator& other) const noexcept;

	bool operator<(const Locator& other) const noexcept;
};


class Data {
public:
	using Locators = InlineVector<Locator, 2>;

private:
	std::string serialized;
	Locators locators;

	Locators pending;

	void feed(std::string&& new_serialized, std::string&& new_version);

	// Reads the locators from `serialized`: each views these bytes.
	void parse();

	void flush(const Locators& ops);

public:
	mutable std::string version;

	Data();
	Data(std::string&& serialized);
	Data(std::string&& serialized, std::string&& version);
	Data(Data&& other);
	Data(const Data& other);

	Data& operator=(Data&& other);
	Data& operator=(const Data& other);

	template <typename C>
	void update(C&& ct_type) {
		pending.emplace_back(std::forward<C>(ct_type));
	}

	template <typename C, typename S>
	void update(C&& ct_type, S&& data) {
		auto& locator = pending.emplace_back(std::forward<C>(ct_type));
		locator.data(std::forward<S>(data));
	}

	template <typename C>
	void update(C&& ct_type, ssize_t volume, size_t offset, size_t size) {
		pending.emplace_back(std::forward<C>(ct_type), volume, offset, size);
	}

	template <typename C, typename S>
	void update(C&& ct_type, ssize_t volume, size_t offset, size_t size, S&& data) {
		auto& locator = pending.emplace_back(std::forward<C>(ct_type), volume, offset, size);
		locator.data(std::forward<S>(data));
	}

	template <typename C>
	void erase(C&& ct_type) {
		pending.emplace_back(std::forward<C>(ct_type));
	}

	void flush();

	const std::string& serialize() const;

	bool operator==(const Data& other) const noexcept;

	const Locator& operator[](size_t pos) const;

	bool empty() const;

	size_t size() const;

	Locator* begin();

	Locator* end();

	const Locator* begin() const;

	const Locator* end() const;

	const Locator* get(const ct_type_t& ct_type) const;

	MsgPack get_obj() const;

	// Sets the main object; `compress` false keeps it raw for a later writer to compress once.
	void set_obj(const MsgPack& object, bool compress = true);

	// The record `set_obj(object, false)` then `flush()` would leave, as `serialize()` returns it, with this data
	// unchanged: built in the thread's scratch and copied out once (docs/design/indexing-allocations.md, D3.4).
	std::string record_with(const MsgPack& object) const;

	std::pair<const Locator*, const Accept*> get_accepted(const accept_set_t& accept_set, const ct_type_t& mime_type = {}) const;
};
