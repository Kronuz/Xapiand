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

#include "cluster/cert_renewal.h"

#include <algorithm>  // for std::min
#include <ctime>      // for std::time_t
#include <thread>     // for std::this_thread (MUTANT)
#include <utility>    // for std::move

#include <asio/post.hpp>
#include <openssl/pem.h>
#include <openssl/ssl.h>

namespace cluster {

namespace {

namespace ct = kronuz::consensus::transport;

// What a round needs from the files and the resolver, read off the loop.
struct Prepared {
	std::optional<RenewalRequest> request;
	std::vector<asio::ip::tcp::endpoint> endpoints;
	std::string error;
};

// A round's outcome: the issued identity, or the last refusal; `retired` and `unknown` end it early.
struct Exchanged {
	std::optional<ct::Joined> joined;
	std::string why;
	bool retired = false, unknown = false;
};

std::string named(const asio::ip::tcp::endpoint& at) {
	return (at.address().is_v6() ? "[" + at.address().to_string() + "]" : at.address().to_string()) + ":" + std::to_string(at.port());
}

// Asks each endpoint in turn until one issues; values only, so a stopped Renewal is never touched.
task::task<Exchanged> exchange(asio::any_io_executor executor, task::scheduler_ref loop, std::vector<asio::ip::tcp::endpoint> endpoints,
							   RenewalRequest request, std::string name, NodeId node, std::chrono::milliseconds bound) {
	Exchanged out;
	out.why = "no member to ask";
	for (const auto& at : endpoints) {
		try {
			out.joined = co_await join_exchange(executor, loop, at, request.token, request.key, name, node, bound);
			co_return out;
		} catch (const JoinRefused& e) {
			if (e.fault == ct::JoinFault::refused && e.reason == "retired") {
				out.retired = true;
				out.why = named(at) + ": " + e.what();
				co_return out;
			}
			out.unknown = e.fault == ct::JoinFault::token;  // the root holds no node with this key
			out.why = named(at) + ": " + e.what();
			if (e.fault == ct::JoinFault::issued)  // consensus checks the issued certificate on this node's clock and CA
				out.why += " (clock skew past the issuer's backdate, min(1 h, L/12), or a CA this node does not hold)";
			if (out.unknown)
				co_return out;
		} catch (const std::exception& e) {
			out.why = named(at) + ": " + e.what();
		}
	}
	co_return out;
}

// The notBefore of a PEM certificate, nullopt when it does not read.
std::optional<std::chrono::system_clock::time_point> valid_from(const std::string& pem) {
	std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.data(), int(pem.size())), BIO_free);
	const std::unique_ptr<X509, decltype(&X509_free)> c(bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr, X509_free);
	const auto times = renewal_times(c.get(), 0.0);
	return times ? std::optional(times->begins) : std::nullopt;
}

std::optional<std::chrono::system_clock::time_point> valid_until(const std::string& pem) {
	std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.data(), int(pem.size())), BIO_free);
	const std::unique_ptr<X509, decltype(&X509_free)> c(bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr, X509_free);
	const auto times = renewal_times(c.get(), 0.0);
	return times ? std::optional(times->expires) : std::nullopt;
}

std::string utc(std::chrono::system_clock::time_point at) {
	const std::time_t t = std::chrono::system_clock::to_time_t(at);
	std::tm tm{};
	gmtime_r(&t, &tm);
	char text[32];
	std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%SZ", &tm);
	return text;
}

} // namespace

Renewal::Renewal(asio::any_io_executor home, task::scheduler_ref tasks, asio::any_io_executor writer, Options options,
				 std::shared_ptr<asio::ssl::context> tls, std::function<std::vector<PeerAddress>()> targets,
				 std::function<void(std::shared_ptr<asio::ssl::context>)> reload)
	: home_(home), writer_(std::move(writer)), tasks_(tasks), options_(std::move(options)), targets_(std::move(targets)),
	  reload_(std::move(reload)), tls_(std::move(tls)), timer_(home), random_(std::random_device{}()) {}

Renewal::~Renewal() {
	*alive_ = false;
}

void Renewal::log(bool warning, const std::string& line) const {
	if (on_log)
		on_log(warning, line);
}

void Renewal::start() {
	if (started_)
		return;
	started_ = true;
	arm(std::exchange(tls_, nullptr));
	if (times_ && times_->begins > options_.now())
		log(true, "cluster: node " + std::to_string(options_.node) + "'s certificate is valid from " + utc(times_->begins) +
					  ", ahead of this node's clock: clock skew");
}

void Renewal::stop() {
	*alive_ = false;
	state_ = State::stopped;
	timer_.cancel();
}

// The current certificate's times, a fresh jitter for it, and the wait for its R.
void Renewal::arm(const std::shared_ptr<asio::ssl::context>& tls) {
	const X509* leaf = tls ? SSL_CTX_get0_certificate(tls->native_handle()) : nullptr;
	times_ = renewal_times(leaf, std::uniform_real_distribution<double>(0.0, 1.0)(random_));
	if (!times_) {
		state_ = State::stopped;
		log(true, "cluster: node " + std::to_string(options_.node) + "'s certificate has no readable validity: it is never renewed");
		return;
	}
	state_ = State::armed;
	pause_ = std::chrono::milliseconds(1000);
	wait(times_->renew);
}

void Renewal::wait(std::chrono::system_clock::time_point until) {
	const auto now = options_.now();
	if (until <= now) {
		round();
		return;
	}
	const auto delay = std::min<std::chrono::system_clock::duration>(until - now, options_.recheck);
	timer_.expires_after(std::chrono::duration_cast<std::chrono::steady_clock::duration>(delay));
	timer_.async_wait([this, alive = alive_, until](const asio::error_code& e) {
		if (!e && *alive)
			wait(until);  // the wall clock re-read: a step moves R within `recheck`
	});
}

void Renewal::round() {
	state_ = State::due;
	auto targets = targets_ ? targets_() : std::vector<PeerAddress>{};
	asio::post(writer_, [this, home = home_, alive = alive_, targets = std::move(targets), state = options_.state, cluster = options_.cluster]() mutable {
		// A read and a resolve may block: off the loop, touching nothing of `this` until home.
		Prepared p;
		try {
			p.request = renewal_request(state, cluster);
		} catch (const std::exception& e) {
			p.error = e.what();
		}
		for (const auto& t : targets) {
			try {
				const auto addresses = ct::system_resolver(t.host);
				if (!addresses.empty())
					p.endpoints.emplace_back(addresses.front(), t.port);
			} catch (const std::exception&) {
			}
		}
		asio::post(home, [this, alive, p = std::move(p)]() mutable {
			if (!*alive || state_ != State::due)
				return;
			if (!p.request) {
				failed(p.error, false);
				return;
			}
			if (local && leads && leads()) {
				from_copy(std::move(*p.request), "it leads the root");
				return;
			}
			auto request = *p.request;
			task::spawn(tasks_, exchange(home_, tasks_, std::move(p.endpoints), std::move(*p.request), options_.name, options_.node, options_.exchange),
						[this, alive, request = std::move(request)](std::exception_ptr e, std::optional<Exchanged> x) mutable {
							if (!*alive || state_ != State::due)
								return;
							if (e || !x) {
								failed("the exchange failed", false);
							} else if (x->retired) {
								state_ = State::stopped;
								log(true, "cluster: node " + std::to_string(options_.node) + "'s renewal is refused: retired (" + x->why + ")");
							} else if (x->joined) {
								issued(std::move(*x->joined));
							} else if (x->unknown || !local || !cold_ready || !cold_ready()) {
								failed(x->why, x->unknown);
							} else {
								from_copy(std::move(request), std::move(x->why));  // every target failed at a root voter hearing no leader
							}
						});
		});
	});
}

// In process, from the root's copy: a leader's own renewal, or the cold path's.
void Renewal::from_copy(RenewalRequest request, std::string why) {
	local(std::move(request), [this, alive = alive_, why = std::move(why)](Issued i) {
		if (!*alive || state_ != State::due)
			return;
		if (i.retired) {
			state_ = State::stopped;
			log(true, "cluster: node " + std::to_string(options_.node) + "'s renewal is refused: retired (" + i.why + ")");
		} else if (i.joined) {
			log(false, "cluster: node " + std::to_string(options_.node) + " renews from its copy of the root: " + why);
			issued(std::move(*i.joined));
		} else {
			failed(why + "; from its copy of the root: " + i.why, false);
		}
	});
}

// An issued identity: checked on this node's clock, saved on the writer, then every holder reloaded.
void Renewal::issued(ct::Joined joined) {
	const auto now = options_.now();
	if (const auto from = valid_from(joined.certificate); !from || *from > now) {
		const auto ahead = from ? std::chrono::duration_cast<std::chrono::milliseconds>(*from - now).count() : 0;
		failed("clock skew: the issued certificate is valid from " + (from ? utc(*from) : std::string("?")) + ", " +
				   std::to_string(ahead) + " ms ahead of this node's clock; nothing saved", false);
		return;
	}
	// An answer no later than the current certificate (an issuer's cached one) would arm a renewal already due.
	if (const auto t = valid_until(joined.certificate); times_ && (!t || *t <= times_->expires)) {
		failed("the issuer answered a certificate no newer than this node's (until " + (t ? utc(*t) : std::string("?")) + "); nothing saved", false);
		return;
	}
	state_ = State::saving;
	asio::post(writer_, [this, home = home_, alive = alive_, joined = std::move(joined), state = options_.state, node = options_.node,
						 cluster = options_.cluster]() mutable {
		std::shared_ptr<asio::ssl::context> tls;
		std::string error;
		try {
			tls = save_joined(state, joined, cluster, node).tls;
		} catch (const std::exception& e) {
			error = e.what();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(500));  // MUTANT: widens the save-to-reload window
		asio::post(home, [this, alive, tls = std::move(tls), error = std::move(error)] {
			if (!*alive || state_ != State::saving)
				return;
			if (!tls) {
				failed(error, false);
				return;
			}
			try {
				if (reload_)
					reload_(tls);
			} catch (const std::exception& e) {
				// The node runs on its old certificate; the next round saves and reloads a newer one.
				failed(std::string("the renewed certificate does not reload: ") + e.what(), false, true);
				return;
			}
			++renewed_;
			arm(tls);
			log(false, "cluster: node " + std::to_string(options_.node) + " renewed its certificate until " +
						   (times_ ? utc(times_->expires) : std::string("?")));
		});
	});
}

// A round that ended unissued: backoff, 1 s doubling to min(5 min, L/24), or the cap at once; a
// warning past the warn point, at the cap, or when `warn`.
void Renewal::failed(const std::string& why, bool at_cap, bool warn) {
	state_ = State::backoff;
	const auto life = times_ ? times_->expires - times_->begins : std::chrono::system_clock::duration{};
	const auto cap = std::max<std::chrono::milliseconds>(std::chrono::milliseconds(1000),
		std::min<std::chrono::milliseconds>(std::chrono::minutes(5), std::chrono::duration_cast<std::chrono::milliseconds>(life / 24)));
	pause_ = at_cap ? cap : std::min(pause_, cap);
	const auto now = options_.now();
	const bool late = times_ && now >= times_->warn;
	log(late || at_cap || warn, "cluster: node " + std::to_string(options_.node) + "'s certificate renewal failed (" + why + "); " +
							(times_ ? (now >= times_->expires ? "it expired at " : "it expires at ") + utc(times_->expires) : std::string()) +
							", next try in " + std::to_string(pause_.count()) + " ms");
	wait(now + pause_);
	pause_ = std::min(pause_ * 2, cap);
}

} // namespace cluster
