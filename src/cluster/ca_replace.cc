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

#include "cluster/ca_replace.h"

#include <cerrno>   // for errno, EINTR
#include <cstdlib>  // for std::getenv
#include <ctime>    // for std::time_t
#include <fstream>  // for std::ifstream
#include <thread>   // for std::this_thread::sleep_for

#include <fcntl.h>     // for open, O_RDONLY, O_NONBLOCK, O_CLOEXEC
#include <sys/stat.h>  // for fstat, S_ISREG
#include <unistd.h>    // for read, close

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/x509v3.h>

namespace cluster {

namespace ct = kronuz::consensus::transport;

void CaClock::observe(std::uint64_t generation, CaStep step, Clock::time_point start) {
	if (generation == generation_ && step == step_)
		return;
	generation_ = generation;
	step_ = step;
	start_ = progress_ = start;
	signed_.clear();
}

CaDecision CaClock::decide(const std::vector<CaMember>& members, Clock::time_point now, Clock::duration trusting, Clock::duration resigning,
						   Clock::duration drained) {
	CaDecision d;
	if (step_ == CaStep::trusting) {
		for (const auto& m : members)
			if (m.report.trusts < generation_)
				d.behind.push_back(m.node);
		if (d.behind.empty())
			d.advance = CaAdvance::resign;
		else if (now - start_ >= trusting)
			d.advance = CaAdvance::resign, d.deadline = true;
	} else if (step_ == CaStep::resigning) {
		for (const auto& m : members) {
			if (!m.up)
				continue;
			if (m.report.signed_by < generation_)
				d.behind.push_back(m.node);
			else if (signed_.insert(m.node).second)
				progress_ = now;
		}
		if (d.behind.empty()) {
			if (now - progress_ >= drained)  // the last renewed member's old links ended (ca-replace.md, F4)
				d.advance = CaAdvance::settle;
		} else if (now - progress_ >= resigning)
			d.advance = CaAdvance::settle, d.deadline = true;
	}
	return d;
}

namespace {

[[maybe_unused]] std::optional<std::uint64_t> env_number(const char* name) {
	const char* text = std::getenv(name);
	if (!text || !*text)
		return std::nullopt;
	std::uint64_t n = 0;
	for (const char* p = text; *p; ++p) {
		if (*p < '0' || *p > '9')
			return std::nullopt;
		n = n * 10 + std::uint64_t(*p - '0');
	}
	return n;
}

std::string_view step_word(CaAdvance a) {
	return a == CaAdvance::resign ? "resigning" : "settled";
}

std::string nodes_text(const std::vector<std::uint64_t>& nodes) {
	std::string out;
	for (const auto n : nodes)
		out += (out.empty() ? "" : ", ") + std::to_string(n);
	return out.empty() ? "none" : out;
}

} // namespace

CaSwitches ca_switches() {
	CaSwitches s;
#ifdef XAPIAND_CLUSTER_TEST_SWITCHES
	if (const auto n = env_number("XAPIAND_CLUSTER_CA_DEADLINE"); n && *n)
		s.deadline = std::chrono::seconds(*n);
	if (const auto n = env_number("XAPIAND_CLUSTER_CA_WINDOW_MS"))
		s.window = std::chrono::milliseconds(*n);
	if (const auto n = env_number("XAPIAND_CLUSTER_CA_DRAINED_MS"))
		s.drained = std::chrono::milliseconds(*n);
#endif
	return s;
}

bool ca_held([[maybe_unused]] const std::filesystem::path& state, [[maybe_unused]] std::string_view point) {
#ifdef XAPIAND_CLUSTER_TEST_SWITCHES
	if (state.empty())
		return false;
	std::ifstream in(state / "ca-hold");
	for (std::string word; in >> word;)
		if (word == point)
			return true;
	return false;
#else
	return false;
#endif
}

void ca_at([[maybe_unused]] const std::filesystem::path& state, [[maybe_unused]] std::string_view point) {
#ifdef XAPIAND_CLUSTER_TEST_SWITCHES
	if (state.empty())
		return;
	std::error_code ec;
	if (point.empty())
		std::filesystem::remove(state / "ca-at", ec);
	else
		std::ofstream(state / "ca-at") << point << '\n';
#endif
}

void ca_wait([[maybe_unused]] const std::filesystem::path& state, [[maybe_unused]] std::string_view point) {
#ifdef XAPIAND_CLUSTER_TEST_SWITCHES
	if (!ca_held(state, point))
		return;
	ca_at(state, point);
	while (ca_held(state, point))
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	ca_at(state, {});
#endif
}

CaDriver::CaDriver(asio::any_io_executor home, Options options, Hooks hooks)
	: timer_(home), options_(std::move(options)), hooks_(std::move(hooks)) {}

void CaDriver::start() {
	if (running_)
		return;
	running_ = true;
	arm();
}

void CaDriver::stop() {
	running_ = false;
	*alive_ = false;
	timer_.cancel();
}

void CaDriver::arm() {
	if (!running_)
		return;
	timer_.expires_after(options_.interval);
	timer_.async_wait([this, alive = alive_](const std::error_code& ec) {
		if (!ec && *alive)
			tick();
	});
}

void CaDriver::committed(const ClusterRecord& r) {
	term_ = hooks_.full_at();  // this leader just committed: the clock is its term's
	committed_.emplace(std::pair(r.ca_generation, r.step()), Clock::now());
	clock_.observe(r.ca_generation, r.step(), committed_->second);
	known_ = true;
	behind_.clear();
}

std::optional<CaDriver::Clock::time_point> CaDriver::term() const {
	return hooks_.leads() ? hooks_.full_at() : std::nullopt;
}

void CaDriver::forget() {
	leading_ = known_ = false;  // a later election starts from its own full_at
	committed_.reset();
	clock_ = CaClock{};
}

CaDriver::Status CaDriver::status() const {
	Status s;
	s.known = known_ && leading_;
	s.generation = clock_.generation();
	s.step = clock_.step();
	s.start = clock_.start();
	s.progress = clock_.progress();
	s.drained = options_.drained;
	s.behind = behind_;
	s.left = left_;
	return s;
}

void CaDriver::tick() {
	const auto term = this->term();
	if (!term || term != term_)
		forget();  // off the lead, or a later election (one between ticks too)
	term_ = term;
	if (!term) {
		arm();
		return;
	}
	leading_ = true;
	if (busy_ || Clock::now() < *term) {
		arm();
		return;
	}
	busy_ = true;
	hooks_.record([this, alive = alive_, term = *term](std::optional<ClusterRecord> r) {
		if (!*alive)
			return;
		busy_ = false;
		// The read can answer after the lead moved: decide only in the term that issued it.
		if (r && !r->cas.empty() && this->term() == term) {
			const auto here = std::pair(r->ca_generation, r->step());
			clock_.observe(here.first, here.second, committed_ && committed_->first == here ? committed_->second : term);
			known_ = true;
			decided(*r);
		}
		arm();
	});
}

void CaDriver::decided(const ClusterRecord& r) {
	const auto d = clock_.decide(hooks_.members(), Clock::now(), options_.trusting, options_.resigning, options_.drained);
	behind_ = d.behind;
	if (d.advance == CaAdvance::none)
		return;
	if (ca_held(options_.state, r.step() == CaStep::trusting ? "trusting" : "resigning"))
		return;
	busy_ = true;
	const auto from = r.step();
	hooks_.advance(r.ca_generation, from, [this, alive = alive_, d](std::optional<ClusterRecord> after) {
		if (!*alive)
			return;
		busy_ = false;
		if (!after)
			return;  // the record moved, or no commit: the next tick reads it again
		if (d.deadline)
			left_ = d.behind;
		else if (after->step() == CaStep::settled)
			left_.clear();
		committed(*after);
		const auto line = "cluster: CA generation " + std::to_string(after->ca_generation) + " " + std::string(step_word(d.advance)) +
						  (d.deadline ? " at its deadline, leaving behind node(s) " + nodes_text(d.behind) : std::string());
		hooks_.log(d.deadline, line);
	});
}

namespace {

struct Bio {
	BIO* p;
	explicit Bio(std::string_view text) : p(BIO_new_mem_buf(text.data(), int(text.size()))) {}
	~Bio() { BIO_free(p); }
};

std::size_t count_of(std::string_view text, std::string_view what) {
	std::size_t n = 0;
	for (auto at = text.find(what); at != std::string_view::npos; at = text.find(what, at + what.size()))
		++n;
	return n;
}

std::string time_text(const ASN1_TIME* t) {
	struct tm tm {};
	if (!t || ASN1_TIME_to_tm(t, &tm) != 1)
		return "?";
	char out[32];
	std::strftime(out, sizeof out, "%Y-%m-%dT%H:%M:%SZ", &tm);
	return out;
}

// Why `cert` with `key` cannot be a replacement's CA, or empty.
std::string ca_refusal(X509* cert, EVP_PKEY* key, const ClusterRecord& current, std::chrono::seconds lifetime) {
	if (X509_check_private_key(cert, key) != 1)
		return "the key is not the certificate's";
	if (X509_check_issued(cert, cert) != X509_V_OK || X509_verify(cert, X509_get0_pubkey(cert)) != 1)
		return "not self-signed";
	if (X509_check_ca(cert) < 1 || !(X509_get_extension_flags(cert) & EXFLAG_KUSAGE) || !(X509_get_key_usage(cert) & KU_KEY_CERT_SIGN))
		return "not CA:TRUE with keyCertSign";
	if (!X509_get0_subject_key_id(cert))
		return "no subjectKeyIdentifier";
	char group[64] = {};
	if (EVP_PKEY_get_base_id(key) != EVP_PKEY_EC || EVP_PKEY_get_group_name(key, group, sizeof group, nullptr) != 1 ||
		std::string_view(group) != "prime256v1")
		return "not P-256";
	if (X509_cmp_current_time(X509_get0_notBefore(cert)) > 0 || X509_cmp_current_time(X509_get0_notAfter(cert)) < 0)
		return "not valid now";
	std::time_t until = std::time(nullptr) + std::time_t(lifetime.count());
	if (X509_cmp_time(X509_get0_notAfter(cert), &until) < 0)
		return "its notAfter is less than one certificate lifetime away";
	const auto pins = bundle_pins(current.bundle(), "the cluster record");
	if (std::find(pins.begin(), pins.end(), ct::key_pin(cert)) != pins.end())
		return "the key of a CA in the bundle";
	return {};
}

} // namespace

CaRead read_ca_file(const std::filesystem::path& path) {
	const auto refused = [&](std::string_view why) { return CaRead{std::nullopt, path.string() + " " + std::string(why)}; };
	// O_NONBLOCK: opening a FIFO returns at once, so fstat refuses it rather than blocking the socket's thread.
	const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return refused("does not read");
	struct Close {
		int fd;
		~Close() { ::close(fd); }
	} const close{fd};
	struct stat st {};
	if (::fstat(fd, &st) != 0)
		return refused("does not read");
	if (!S_ISREG(st.st_mode))
		return refused("is not a regular file");
	std::string text;
	char chunk[4096];
	for (;;) {
		const auto n = ::read(fd, chunk, sizeof chunk);
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
			return refused("does not read");
		if (n == 0)
			break;
		if (text.size() + std::size_t(n) > ca_file_cap)
			return refused("is larger than " + std::to_string(ca_file_cap / 1024) + " KiB");
		text.append(chunk, std::size_t(n));
	}
	return CaRead{CaFile{path.string(), std::move(text)}, {}};
}

NewCa new_ca(const kronuz::consensus::Identity& cluster, const std::optional<CaFile>& file, const ClusterRecord& current,
			 std::chrono::seconds lifetime) {
	const OpensslErrors scope;  // an operator's file refused at the root leader's loop
	NewCa out;
	if (!file) {
		const auto ca = ct::found_ca(cluster, "Xapiand cluster", std::chrono::hours(24 * 365 * 10));
		out.entry = {ct::certificate_pem(ca.certificate.get()), ct::key_pem(ca.key.get())};
		return out;
	}
	const auto& all = file->text;
	if (count_of(all, "-----BEGIN CERTIFICATE-----") != 1 || count_of(all, "PRIVATE KEY-----") != 2) {
		out.refusal = file->name + " holds no one certificate and one private key";
		return out;
	}
	std::unique_ptr<X509, void (*)(X509*)> cert(PEM_read_bio_X509(Bio(all).p, nullptr, nullptr, nullptr), X509_free);
	std::unique_ptr<EVP_PKEY, void (*)(EVP_PKEY*)> key(PEM_read_bio_PrivateKey(Bio(all).p, nullptr, nullptr, nullptr), EVP_PKEY_free);
	if (!cert || !key) {
		out.refusal = file->name + " holds no one certificate and one private key";
		return out;
	}
	if (auto why = ca_refusal(cert.get(), key.get(), current, lifetime); !why.empty()) {
		out.refusal = file->name + ": " + why;
		return out;
	}
	out.entry = {ct::certificate_pem(cert.get()), ct::key_pem(key.get())};
	return out;
}

std::string ca_line(const std::string& pem) {
	const auto c = pem_certificate(pem);
	if (!c)
		return {};
	char subject[256] = {};
	X509_NAME_oneline(X509_get_subject_name(c.get()), subject, sizeof subject);
	return bundle_detail::pin_hex(ct::key_pin(c.get())) + "\t" + subject + "\t" + time_text(X509_get0_notAfter(c.get()));
}

std::string describe_ca(const ClusterRecord& r, const CaDriver::Status& s, const std::vector<CaMember>& members) {
	const auto step = r.step();
	std::string out = "generation " + std::to_string(r.ca_generation) + "\nstep " + name(step) + "\nsince " + std::to_string(r.ca_since) + "\n";
	if (s.known && s.step == step && s.generation == r.ca_generation && step == CaStep::resigning) {
		const auto since = CaDriver::Clock::now() - s.progress;
		out += "progress " + std::to_string(std::chrono::duration_cast<std::chrono::seconds>(since).count()) + " s ago\n";
		if (s.behind.empty() && since < s.drained)  // every up member signed: the old links drain
			out += "settles in " + std::to_string(std::chrono::duration_cast<std::chrono::seconds>(s.drained - since).count() + 1) + " s\n";
	}
	for (std::size_t i = 0; i < r.cas.size(); ++i) {
		const bool signs = &r.cas[i] == r.signer();
		out += "ca\t" + ca_line(r.cas[i].certificate) + "\t" + (signs ? "signs" : "trusted until settled") + "\n";
	}
	for (const auto& m : members)
		out += "member\t" + std::to_string(m.node) + "\t" + (m.up ? "up" : "down") + "\ttrusts " + std::to_string(m.report.trusts) + "\tsigned " +
			   std::to_string(m.report.signed_by) + "\n";
	out += "behind " + nodes_text(s.known ? s.behind : std::vector<std::uint64_t>{}) + "\n";
	out += "left " + nodes_text(s.left) + "\n";
	return out;
}

} // namespace cluster
