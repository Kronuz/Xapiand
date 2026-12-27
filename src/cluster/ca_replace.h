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

// The cluster's CA bundle (docs/design/ca-replace.md D2, D3, D5): one or two CA certificates as
// PEM, newest first, never one CA twice. The record, the directory answer and ca.pem hold it; each
// decoder refuses the same shapes here.

#pragma once

#include <algorithm>    // for std::find, std::max
#include <filesystem>   // for std::filesystem::path
#include <functional>   // for std::function
#include <set>          // for std::set
#include <cctype>       // for std::isspace
#include <chrono>       // for std::chrono::milliseconds
#include <cstdint>      // for std::uint64_t
#include <memory>       // for std::unique_ptr
#include <optional>     // for std::optional
#include <stdexcept>    // for std::runtime_error
#include <string>       // for std::string
#include <string_view>  // for std::string_view
#include <vector>       // for std::vector

#include <openssl/err.h>
#include <openssl/pem.h>

#include <asio/any_io_executor.hpp>
#include <asio/steady_timer.hpp>

#include <consensus/transport/admission_join.h>  // for join_detail::Certificate
#include <consensus/transport/founding.h>        // for certificate_pem
#include <consensus/transport/tls.h>             // for key_pin, Fingerprint

#include "cluster/tokens.h"  // for CaStep

namespace cluster {

// A bundle's bound: the CA in use and, mid-replacement, the one it replaces.
inline constexpr std::size_t max_bundle = 2;

// Leaves the thread's OpenSSL error queue as it found it: a check that fails on a transport loop
// must not leave an error for the loop's next SSL_read, which SSL_get_error would report as fatal.
class OpensslErrors {
public:
	OpensslErrors() noexcept { ERR_set_mark(); }
	~OpensslErrors() { ERR_pop_to_mark(); }
	OpensslErrors(const OpensslErrors&) = delete;
	OpensslErrors& operator=(const OpensslErrors&) = delete;
};

namespace bundle_detail {

inline std::string pin_hex(const kronuz::consensus::transport::Fingerprint& pin) {
	static constexpr char digits[] = "0123456789abcdef";
	std::string out;
	for (const auto b : pin) {
		out += digits[b >> 4];
		out += digits[b & 15];
	}
	return out;
}

// The certificates of PEM `text`, in order; throws naming `what` when anything else is in it (a
// key, another block, text between blocks).
inline std::vector<kronuz::consensus::transport::join_detail::Certificate> certificates(std::string_view text, std::string_view what) {
	namespace jd = kronuz::consensus::transport::join_detail;
	const OpensslErrors scope;
	const auto refused = [&] { return std::runtime_error(std::string(what) + ": not a sequence of PEM certificates"); };
	std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(text.data(), int(text.size())), BIO_free);
	if (!bio)
		throw std::runtime_error(std::string(what) + ": no memory to read it");
	std::vector<jd::Certificate> out;
	for (;;) {
		char* rest = nullptr;
		const long size = BIO_get_mem_data(bio.get(), &rest);
		std::string_view left(rest, std::size_t(size));
		while (!left.empty() && std::isspace(static_cast<unsigned char>(left.front())))
			left.remove_prefix(1);
		if (left.empty())
			return out;
		if (!left.starts_with("-----BEGIN "))
			throw refused();
		char* name = nullptr;
		char* header = nullptr;
		unsigned char* data = nullptr;
		long n = 0;
		if (PEM_read_bio(bio.get(), &name, &header, &data, &n) != 1)
			throw refused();
		const bool certificate = std::string_view(name) == PEM_STRING_X509 && !*header;
		auto c = certificate ? jd::certificate_of(std::string_view(reinterpret_cast<const char*>(data), std::size_t(n))) : nullptr;
		OPENSSL_free(name);
		OPENSSL_free(header);
		OPENSSL_free(data);
		if (!c || !X509_get0_pubkey(c.get()))  // a damaged key, too: no pin names it
			throw refused();
		out.push_back(std::move(c));
	}
}

} // namespace bundle_detail

// The first certificate of PEM `pem`, null when none reads.
inline kronuz::consensus::transport::join_detail::Certificate pem_certificate(std::string_view pem) {
	const OpensslErrors scope;
	std::unique_ptr<BIO, decltype(&BIO_free)> in(BIO_new_mem_buf(pem.data(), int(pem.size())), BIO_free);
	return kronuz::consensus::transport::join_detail::Certificate(in ? PEM_read_bio_X509(in.get(), nullptr, nullptr, nullptr) : nullptr);
}

// The SPKI pins of `cas` (one PEM certificate each), refusing, named by `what`, an entry that is
// not exactly one certificate, more than max_bundle, or one CA twice. Empty for none.
inline std::vector<kronuz::consensus::transport::Fingerprint> bundle_pins(const std::vector<std::string>& cas, std::string_view what) {
	if (cas.size() > max_bundle)
		throw std::runtime_error(std::string(what) + ": " + std::to_string(cas.size()) + " CAs, past " + std::to_string(max_bundle));
	std::vector<kronuz::consensus::transport::Fingerprint> pins;
	for (const auto& pem : cas) {
		auto certificates = bundle_detail::certificates(pem, what);
		if (certificates.size() != 1)
			throw std::runtime_error(std::string(what) + ": an entry holds " + std::to_string(certificates.size()) + " certificates, not one");
		const auto pin = kronuz::consensus::transport::key_pin(certificates.front().get());
		if (std::find(pins.begin(), pins.end(), pin) != pins.end())
			throw std::runtime_error(std::string(what) + ": the CA " + bundle_detail::pin_hex(pin) + " twice");
		pins.push_back(pin);
	}
	return pins;
}

// PEM `text` (ca.pem, Joined::ca) as a bundle: one PEM entry per certificate, in order, checked as
// bundle_pins checks; throws naming `what`, for none too.
inline std::vector<std::string> split_bundle(std::string_view text, std::string_view what) {
	std::vector<std::string> cas;
	for (const auto& c : bundle_detail::certificates(text, what))
		cas.push_back(kronuz::consensus::transport::certificate_pem(c.get()));
	if (cas.empty())
		throw std::runtime_error(std::string(what) + ": no certificate");
	bundle_pins(cas, what);
	return cas;
}

// The bundle as ca.pem holds it: the entries one after another.
inline std::string bundle_text(const std::vector<std::string>& cas) {
	std::string text;
	for (const auto& pem : cas)
		text += pem;
	return text;
}

// The position in `cas` of the CA whose key signed `leaf` (its signature alone, no validity), or
// nullopt for none: "the leaf is under" that CA.
inline std::optional<std::size_t> issuer_index(const X509* leaf, const std::vector<std::string>& cas) {
	if (!leaf)
		return std::nullopt;
	const OpensslErrors scope;  // the leaf fails every CA before its issuer's
	for (std::size_t i = 0; i < cas.size(); ++i) {
		const auto ca = pem_certificate(cas[i]);
		if (ca && X509_verify(const_cast<X509*>(leaf), X509_get0_pubkey(ca.get())) == 1)
			return i;
	}
	return std::nullopt;
}

// D4: what a keepalive reports of the loaded state: `trusts`, the generation of the loaded
// directory bundle (0 before one); `signed_by`, G under its first CA, G - 1 under its second, else 0.
struct CaReport {
	std::uint64_t trusts = 0, signed_by = 0;
	bool operator==(const CaReport&) const = default;
};
inline CaReport ca_report(std::uint64_t generation, std::optional<std::size_t> issuer) {
	if (!generation)
		return {};
	const std::uint64_t by = !issuer ? 0 : *issuer == 0 ? generation : *issuer == 1 ? generation - 1 : 0;
	return {generation, by};
}

// D1: the renewal window W, max(`floor`, members x `per_member`).
inline std::chrono::milliseconds renewal_window(std::size_t members, std::chrono::milliseconds floor, std::chrono::microseconds per_member) {
	return std::max(floor, std::chrono::duration_cast<std::chrono::milliseconds>(per_member * std::int64_t(members)));
}

// D8's invariant after a trust, save or load with a directory applied: a round's delay after the
// event that made it true, or nullopt for "armed at R". `under_signer`: the loaded leaf is under the
// bundle's first CA; `u` in [0, 1) is the signer pin's draw.
inline std::optional<std::chrono::milliseconds> invariant_due(CaStep step, bool under_signer, double u, std::chrono::milliseconds w) {
	if (step == CaStep::trusting || under_signer)
		return std::nullopt;
	if (step == CaStep::settled)
		return std::chrono::milliseconds(0);
	return std::chrono::milliseconds(std::int64_t(double(w.count()) * u));
}

// D8 "At start", no directory applied: cell 1, the leaf under no CA of the bundle: at once; cell 1's
// token clause (N15) and cell 2, two CAs and the leaf not under the first: u x W0 after the start;
// cell 3: nullopt, armed at R.
inline std::optional<std::chrono::milliseconds> start_due(std::size_t bundle, std::optional<std::size_t> issuer, bool token_outside, double u,
														  std::chrono::milliseconds w0) {
	if (!issuer)
		return std::chrono::milliseconds(0);
	if (token_outside || (bundle == 2 && *issuer != 0))
		return std::chrono::milliseconds(std::int64_t(double(w0.count()) * u));
	return std::nullopt;
}

// D7's bundle source for a save, in order: the applied directory's; else the saved ca.pem,
// byte-equal, unless the token's pin is outside it and `offer` (Joined::ca, PEM) holds that CA:
// then [the token's CA, the saved first]; else the offer's.
inline std::vector<std::string> save_source(const std::optional<std::vector<std::string>>& applied,
											const std::optional<std::vector<std::string>>& saved,
											const std::optional<kronuz::consensus::transport::Fingerprint>& token_pin, std::string_view offer) {
	if (applied)
		return *applied;
	const auto offered = [&] { return offer.empty() ? std::vector<std::string>{} : split_bundle(offer, "the member's offer"); };
	if (!saved)
		return offered();
	if (!token_pin)
		return *saved;
	const auto pins = bundle_pins(*saved, "the saved bundle");
	if (std::find(pins.begin(), pins.end(), *token_pin) != pins.end())
		return *saved;
	for (const auto& pem : offered()) {
		const auto c = pem_certificate(pem);
		if (c && kronuz::consensus::transport::key_pin(c.get()) == *token_pin)
			return {pem, saved->front()};
	}
	return *saved;
}

// D1's driver at the root leader. One member as the leader's keepalive table holds it: `up`, not
// down there (the leader itself is up), and its last report since this leader's election.
struct CaMember {
	std::uint64_t node = 0;
	bool up = false;
	CaReport report;
};

enum class CaAdvance : std::uint8_t { none, resign, settle };
struct CaDecision {
	CaAdvance advance = CaAdvance::none;
	bool deadline = false;              // advanced by the step's deadline, leaving `behind`
	std::vector<std::uint64_t> behind;  // trusting: members not trusting G; resigning: up nodes not signed under G
};

// The step a leader drives, on its own steady clock (N12): `start` is the step's commit at this
// leader, else this leader's full_at; `progress` the last time an up node's `signed` reached G.
class CaClock {
  public:
	using Clock = std::chrono::steady_clock;
	// The committed record's generation and step; a step other than the held one starts at `start`.
	void observe(std::uint64_t generation, CaStep step, Clock::time_point start);
	// trusting: every member trusts G (down ones count as not), else `trusting` after the start;
	// resigning: every up node signed under G and `drained` passed since the last progress (their old
	// links ended), else `resigning` after the last progress.
	CaDecision decide(const std::vector<CaMember>& members, Clock::time_point now, Clock::duration trusting, Clock::duration resigning,
					  Clock::duration drained);
	std::uint64_t generation() const noexcept { return generation_; }
	CaStep step() const noexcept { return step_; }
	Clock::time_point start() const noexcept { return start_; }
	Clock::time_point progress() const noexcept { return progress_; }

  private:
	std::uint64_t generation_ = 0;
	CaStep step_ = CaStep::settled;
	Clock::time_point start_{}, progress_{};
	std::set<std::uint64_t> signed_;  // up nodes seen signed under G during this step
};

// Test builds' switches (XAPIAND_CLUSTER_TEST_SWITCHES); release builds read none. Both deadlines,
// XAPIAND_CLUSTER_CA_DEADLINE seconds; W fixed at XAPIAND_CLUSTER_CA_WINDOW_MS (per member 0); the
// rotation bound at XAPIAND_CLUSTER_CA_DRAINED_MS.
struct CaSwitches {
	std::optional<std::chrono::seconds> deadline;
	std::optional<std::chrono::milliseconds> window, drained;
};
CaSwitches ca_switches();
// A test build's hold at `point`: true while `state`/ca-hold holds that word. False in a release build.
bool ca_held(const std::filesystem::path& state, std::string_view point);
// A test build's marker: `state`/ca-at names the point a hold stopped at (empty `point` removes it).
void ca_at(const std::filesystem::path& state, std::string_view point);
// Blocks the calling thread while held at `point`, ca-at naming it (a writer's hold between file writes).
void ca_wait(const std::filesystem::path& state, std::string_view point);

class CaDriver {
  public:
	using Clock = CaClock::Clock;
	struct Options {
		std::chrono::milliseconds interval{500};
		Clock::duration trusting = std::chrono::minutes(10), resigning = std::chrono::minutes(10);
		// The life of a stale link after a rotation: drain_by (Renewal::Options) plus one handshake
		// deadline (consensus ConnectionOptions::handshake); settle waits it after the last progress.
		Clock::duration drained = std::chrono::seconds(30) + std::chrono::seconds(5);
		std::filesystem::path state;  // a test build's holds
	};
	// On the home loop. `record` reads the committed cluster record at the leader (nullopt off it);
	// `advance` commits the step after (generation, from), nullopt when the record moved.
	struct Hooks {
		std::function<bool()> leads;
		std::function<std::optional<Clock::time_point>()> full_at;  // nullopt: no keepalive table yet
		std::function<std::vector<CaMember>()> members;             // non-retired, this node included
		std::function<void(std::function<void(std::optional<ClusterRecord>)>)> record;
		std::function<void(std::uint64_t, CaStep, std::function<void(std::optional<ClusterRecord>)>)> advance;
		std::function<void(bool warning, const std::string&)> log;
	};
	CaDriver(asio::any_io_executor home, Options options, Hooks hooks);
	CaDriver(const CaDriver&) = delete;
	CaDriver& operator=(const CaDriver&) = delete;
	// On the home loop: ticks every interval while this node leads the root; stop() ends it.
	void start();
	void stop();
	// On the home loop: this leader committed `r`'s step now (`ca replace` or its own advance).
	void committed(const ClusterRecord& r);
	struct Status {
		bool known = false;  // this leader observed the record since its election
		std::uint64_t generation = 0;
		CaStep step = CaStep::settled;
		Clock::time_point start{}, progress{};
		Clock::duration drained{};
		std::vector<std::uint64_t> behind, left;  // behind now; the members the last deadline left behind
	};
	Status status() const;

  private:
	void arm();
	void tick();
	void decided(const ClusterRecord& r);
	// This leader's term, its full_at; nullopt off the lead. The clock belongs to one term.
	std::optional<Clock::time_point> term() const;
	void forget();

	asio::steady_timer timer_;
	Options options_;
	Hooks hooks_;
	CaClock clock_;
	bool running_ = false, busy_ = false, leading_ = false, known_ = false;
	std::optional<std::pair<std::pair<std::uint64_t, CaStep>, Clock::time_point>> committed_;  // a commit here: its step and time
	std::vector<std::uint64_t> behind_, left_;
	std::optional<Clock::time_point> term_;  // the term clock_ and committed_ belong to
	std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

// An operator's CA file (`--ca FILE`) as read: its name, for refusals, and its bytes.
struct CaFile {
	std::string name;
	std::string text;
};
// Reads `path` on the calling thread (the control socket's, never a loop): a regular file of at most
// `ca_file_cap` bytes (one certificate and its key are under 2 KiB). Else no file, and `refusal`
// names the path and why: it does not read, is not a regular file, or is larger than the cap.
inline constexpr std::size_t ca_file_cap = 64 * 1024;
struct CaRead {
	std::optional<CaFile> file;
	std::string refusal;
};
CaRead read_ca_file(const std::filesystem::path& path);
// D11: the CA a replacement adds, generated (P-256, ten years, as founding) or the one in `file`
// (one certificate and its key, PEM); `refusal` names why not, and the entry is then empty.
struct NewCa {
	CaEntry entry;
	std::string refusal;
};
NewCa new_ca(const kronuz::consensus::Identity& cluster, const std::optional<CaFile>& file, const ClusterRecord& current,
			 std::chrono::seconds lifetime);
// D11's `cluster ca` text: the generation, the step and since when, each CA, the members behind.
std::string describe_ca(const ClusterRecord& r, const CaDriver::Status& s, const std::vector<CaMember>& members);
// A CA's SHA-256 of its SPKI, subject and notAfter, tab-separated; empty when it does not read.
std::string ca_line(const std::string& pem);

} // namespace cluster
