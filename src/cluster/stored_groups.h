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

// The groups a loop stores (docs/design/shard-group-host.md, D6), open or closed, each with this
// node's member incarnation in it. A million closed groups per node is the design point (T12), so
// the ids sit in an open-addressed set of their own (8 B a slot, load 0.5-0.75) and the incarnation
// is the set's usual one, the first stored, unless a small table names another.

#pragma once

#include <algorithm>  // for std::max
#include <cstddef>    // for std::size_t
#include <vector>     // for std::vector

#include <consensus/transport/host_transport.h>  // for GroupId, GroupTable

namespace cluster {

class StoredGroups {
  public:
	using GroupId = kronuz::consensus::transport::GroupId;
	using NodeId = kronuz::consensus::NodeId;

	bool contains(GroupId id) const noexcept { return position(id) != npos; }
	std::size_t size() const noexcept { return size_; }
	// The incarnation `id` is stored as; meaningful only for a stored id.
	NodeId incarnation(GroupId id) const noexcept {
		const auto* other = others_.find(id);
		return other ? *other : usual_;
	}
	// Room for `n` ids at load 0.75, in one rehash: a bulk store's (keep's) size.
	void reserve(std::size_t n) {
		if (n * 4 > slots_.size() * 3) {
			rehash(std::max<std::size_t>(16, (n * 4 + 2) / 3 + 1));
		}
	}
	// Stores `id` (never 0) as `incarnation`, or restores it as another.
	void set(GroupId id, NodeId incarnation) {
		if (size_ == 0) {
			usual_ = incarnation;
		}
		if (!contains(id)) {
			if ((size_ + 1) * 4 > slots_.size() * 3) {
				rehash(std::max<std::size_t>(16, (size_ + 1) * 2));
			}
			slots_[free_slot(id)] = id;
			++size_;
		}
		if (incarnation == usual_) {
			others_.erase(id);
		} else {
			others_[id] = incarnation;
		}
	}
	bool erase(GroupId id) {
		auto hole = position(id);
		if (hole == npos) {
			return false;
		}
		const auto n = slots_.size();
		for (auto j = next(hole); slots_[j]; j = next(j)) {
			if ((j + n - home(slots_[j])) % n >= (j + n - hole) % n) {
				slots_[hole] = slots_[j];
				hole = j;
			}
		}
		slots_[hole] = 0;
		others_.erase(id);
		if (--size_ == 0) {
			std::vector<GroupId>().swap(slots_);
		} else if (slots_.size() > 16 && size_ * 8 < slots_.size()) {
			rehash(size_ * 2);
		}
		return true;
	}
	// Calls f(id, incarnation) for every stored id.
	template <class F> void each(F f) const {
		for (const auto id : slots_) {
			if (id) {
				f(id, incarnation(id));
			}
		}
	}

  private:
	static constexpr std::size_t npos = ~std::size_t{0};
	// splitmix64's finalizer, then (h * n) >> 64: a slot without a division.
	std::size_t home(GroupId id) const noexcept {
		auto h = id;
		h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ull;
		h = (h ^ (h >> 27)) * 0x94d049bb133111ebull;
		h ^= h >> 31;
		return std::size_t((static_cast<unsigned __int128>(h) * slots_.size()) >> 64);
	}
	std::size_t next(std::size_t i) const noexcept { return i + 1 == slots_.size() ? 0 : i + 1; }
	std::size_t position(GroupId id) const noexcept {
		if (slots_.empty()) {
			return npos;
		}
		for (auto i = home(id);; i = next(i)) {
			if (slots_[i] == id) {
				return i;
			}
			if (!slots_[i]) {
				return npos;
			}
		}
	}
	std::size_t free_slot(GroupId id) const noexcept {
		auto i = home(id);
		while (slots_[i]) {
			i = next(i);
		}
		return i;
	}
	void rehash(std::size_t n) {
		std::vector<GroupId> old(n, 0);
		old.swap(slots_);
		for (const auto id : old) {
			if (id) {
				slots_[free_slot(id)] = id;
			}
		}
	}

	std::vector<GroupId> slots_;  // 0: a free slot
	std::size_t size_ = 0;
	NodeId usual_ = 0;
	kronuz::consensus::transport::GroupTable<NodeId> others_;
};

}  // namespace cluster
