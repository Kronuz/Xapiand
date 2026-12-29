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

/*
 * A boot's admission (docs/design/cluster-membership.md M7, rule "above" of its model
 * m7_admission.py; docs/mechanisms/cluster-membership.md). Each process start is a boot that
 * presents the admission number its directory saved. The root leader answers `stale` below the
 * node's record and otherwise commits a fresh offer above both; the node saves the offer and
 * presents it, and only the boot the offer was made to completes it as the new record. So every
 * directory older than the last confirm holds less than the record. Pure functions over the
 * root's node record: the caller commits the record they change.
 */

#pragma once

#include <chrono>   // for std::chrono::steady_clock
#include <map>      // for std::map
#include <set>      // for std::set
#include <cstdint>  // for std::uint8_t, std::uint32_t, std::uint64_t
#include <optional>  // for std::optional
#include <string>   // for std::string
#include <string_view>  // for std::string_view
#include <vector>   // for std::vector

namespace cluster::membership {

// A node's admission fields in the root's directory (M1's Node record).
struct AdmissionRecord {
	std::uint64_t record = 0;      // the confirmed admission number
	std::uint64_t offered = 0;     // the pending offer, 0 for none
	std::uint64_t offer_boot = 0;  // the boot the pending offer was made to
	std::uint64_t boot = 0;        // the admitted boot, 0 after a clean stop
	bool operator==(const AdmissionRecord&) const = default;
};

// The fields as the root's node record keeps them (its `attributes`): four little-endian u64s;
// empty or short reads as none.
std::string encode(const AdmissionRecord& r);
AdmissionRecord decode_admission(std::string_view bytes) noexcept;

enum class Admission : std::uint8_t {
	offer,     // save `number` and present it
	admitted,  // `number` is the record; the boot may open groups
	stale,     // an older copy of the directory: empty it and rejoin as a new node
};

struct AdmitAnswer {
	Admission outcome;
	std::uint64_t number = 0;  // the offer, or the record once admitted; 0 when stale
	bool operator==(const AdmitAnswer&) const = default;
};

// One of the three steps, a root leader's command: `boot` presents `number`. `next` is the
// cluster record's next admission number; both it and `node` are committed with the answer.
// A number above the record means the record lags (a root salvage lost a refresh or the join, F17)
// and gets an offer like any other.
AdmitAnswer admit(AdmissionRecord& node, std::uint64_t& next, std::uint64_t boot, std::uint64_t number) noexcept;

// A root voter's answer to another voter while the root has no leader, against its own copy of
// that voter's record: `wait` means the copy may lag and only a leader decides.
enum class ColdAnswer : std::uint8_t { accepted, stale, wait };
ColdAnswer cold_check(const AdmissionRecord& copy, std::uint64_t number) noexcept;

// A transport hello's boot against the admitted one, each end checking its peer's (the
// transport's check_boot): `duplicate` travels in the acceptor's refusing hello and ends the
// boot at the dialer.
enum class BootCheck : std::uint32_t { admitted = 0, duplicate = 1 };

struct Hello {
	std::uint64_t boot = 0;       // the peer's boot, 0 for none
	std::uint64_t directory = 0;  // the directory version that admitted it, 0 before admission
};

// At the root leader: `admitted` is the root record's boot and `heard` the liveness table's
// duplicate() for this boot; an unadmitted boot may present while the admitted one is silent.
// At a member: `admitted` is the boot in the directory it holds at `version`; a hello admitted at
// a newer version passes (the member fetches it; the leader answers a replaced boot, C1).
BootCheck check_hello(const Hello& h, std::uint64_t admitted, bool leading, bool heard, std::uint64_t version) noexcept;

// A boot's `duplicate` answers before admission, timed per leader window: refused once `retry`
// passed since the first answer of one leader's election, which outlasts that leader's 2 s window
// for a supervisor's restart. An answer names its leader (`from`) and its election (`window`, 0 for
// a hello's refusal, which names none); another leader or election starts the clock again, and a
// start from a hello's refusal is provisional: the first answer naming an election starts it again
// (docs/mechanisms/membership-admission.md).
struct DuplicateClock {
	std::optional<std::chrono::steady_clock::time_point> since;
	std::uint64_t from = 0, window = 0;
	// Counts one `duplicate` answer; true once the boot is refused.
	bool ends(std::uint64_t from, std::uint64_t window, std::chrono::steady_clock::time_point now,
			  std::chrono::steady_clock::duration retry) noexcept;
	void reset() noexcept { *this = {}; }
};

// M7's root gate (cluster-membership.md, "Root replicas"): a peer's root frames pass while the
// boot its last hello carried is the one a `cold` answer here accepted or the directory admitted
// (`admitted`, 0 for none). The last hello per peer wins: the transport's last check_boot call
// per peer names the boot that links (consensus c4d1833). Each call answers the peer's new state
// when it changed.
class RootGate {
  public:
	using Moved = std::optional<bool>;
	Moved hello(std::uint64_t peer, std::uint64_t boot, std::uint64_t admitted);
	Moved cold(std::uint64_t peer, std::uint64_t boot, std::uint64_t admitted);
	Moved admitted(std::uint64_t peer, std::uint64_t admitted);  // a directory applied
	bool passes(std::uint64_t peer) const { return passing_.count(peer) != 0; }
	std::vector<std::uint64_t> peers() const;  // each peer a hello named

  private:
	Moved settle(std::uint64_t peer, std::uint64_t admitted);
	std::map<std::uint64_t, std::uint64_t> boots_, cold_;
	std::set<std::uint64_t> passing_;
};

const char* name(Admission a) noexcept;
const char* name(ColdAnswer a) noexcept;
const char* name(BootCheck c) noexcept;

} // namespace cluster::membership
