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

#include "cluster/membership_admission.h"

#include <algorithm>  // for std::max
#include <limits>     // for std::numeric_limits

namespace cluster::membership {

std::string encode(const AdmissionRecord& r) {
	std::string out;
	for (std::uint64_t v : {r.record, r.offered, r.offer_boot, r.boot})
		for (int i = 0; i < 8; ++i)
			out.push_back(char(v >> (8 * i)));
	return out;
}

AdmissionRecord decode_admission(std::string_view bytes) noexcept {
	AdmissionRecord r;
	if (bytes.size() < 32)
		return r;
	std::uint64_t* fields[] = {&r.record, &r.offered, &r.offer_boot, &r.boot};
	for (int f = 0; f < 4; ++f)
		for (int i = 0; i < 8; ++i)
			*fields[f] |= std::uint64_t(static_cast<unsigned char>(bytes[std::size_t(f * 8 + i)])) << (8 * i);
	return r;
}

AdmitAnswer admit(AdmissionRecord& node, std::uint64_t& next, std::uint64_t boot, std::uint64_t number) noexcept {
	// Numbers come from `next`, so the largest one has no offer above it and is never issued.
	if (number < node.record || number == std::numeric_limits<std::uint64_t>::max()) {
		return {Admission::stale, 0};
	}
	if (node.offered != 0 && number == node.offered && boot == node.offer_boot) {
		node.record = number;
		node.offered = node.offer_boot = 0;
		node.boot = boot;
		return {Admission::admitted, number};
	}
	// Above the record, the presented number and every number issued.
	next = std::max({next, node.record + 1, number + 1});
	node.offered = next++;
	node.offer_boot = boot;
	return {Admission::offer, node.offered};
}

ColdAnswer cold_check(const AdmissionRecord& copy, std::uint64_t number) noexcept {
	if (number < copy.record) {
		return ColdAnswer::stale;
	}
	if (number == copy.record || (copy.offered != 0 && number == copy.offered)) {
		return ColdAnswer::accepted;
	}
	return ColdAnswer::wait;
}

BootCheck check_hello(const Hello& h, std::uint64_t admitted, bool leading, bool heard, std::uint64_t version) noexcept {
	if (!h.boot) {
		return BootCheck::admitted;
	}
	if (leading) {
		if (!admitted || h.boot == admitted) {
			return BootCheck::admitted;
		}
		// A hello claiming an admission this record replaced is C1's; else the window decides.
		return h.directory || heard ? BootCheck::duplicate : BootCheck::admitted;
	}
	if (!h.directory || h.directory > version) {
		return BootCheck::admitted;  // unadmitted, it finds the leader through members; or newer than here
	}
	return admitted && h.boot != admitted ? BootCheck::duplicate : BootCheck::admitted;
}

bool DuplicateClock::ends(std::uint64_t by, std::uint64_t election, std::chrono::steady_clock::time_point now,
						  std::chrono::steady_clock::duration retry) noexcept {
	// Another leader starts the clock again, and so does a named election other than the clock's: a
	// start an unnamed refusal took (window 0) is provisional until the first named answer.
	if (since && (by != from || (election != 0 && election != window))) {
		since.reset();
	}
	if (!since) {
		since = now;
		from = by;
		window = election;
	}
	return now - *since >= retry;
}

RootGate::Moved RootGate::hello(std::uint64_t peer, std::uint64_t boot, std::uint64_t admitted) {
	boots_[peer] = boot;
	return settle(peer, admitted);
}

RootGate::Moved RootGate::cold(std::uint64_t peer, std::uint64_t boot, std::uint64_t admitted) {
	cold_[peer] = boot;
	return settle(peer, admitted);
}

RootGate::Moved RootGate::admitted(std::uint64_t peer, std::uint64_t admitted) {
	return settle(peer, admitted);
}

std::vector<std::uint64_t> RootGate::peers() const {
	std::vector<std::uint64_t> out;
	out.reserve(boots_.size());
	for (const auto& [peer, boot] : boots_) {
		out.push_back(peer);
	}
	return out;
}

RootGate::Moved RootGate::settle(std::uint64_t peer, std::uint64_t admitted) {
	const auto boot = boots_.find(peer);
	const auto accepted = cold_.find(peer);
	const bool open = boot != boots_.end() && boot->second &&
		((accepted != cold_.end() && accepted->second == boot->second) || admitted == boot->second);
	if (open == (passing_.count(peer) != 0)) {
		return std::nullopt;
	}
	if (open) {
		passing_.insert(peer);
	} else {
		passing_.erase(peer);
	}
	return open;
}

const char* name(Admission a) noexcept {
	switch (a) {
		case Admission::offer: return "offer";
		case Admission::admitted: return "admitted";
		case Admission::stale: return "stale";
	}
	return "?";
}

const char* name(ColdAnswer a) noexcept {
	switch (a) {
		case ColdAnswer::accepted: return "accepted";
		case ColdAnswer::stale: return "stale";
		case ColdAnswer::wait: return "wait";
	}
	return "?";
}

const char* name(BootCheck c) noexcept {
	switch (c) {
		case BootCheck::admitted: return "admitted";
		case BootCheck::duplicate: return "duplicate";
	}
	return "?";
}

} // namespace cluster::membership
