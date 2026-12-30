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
	std::size_t asked = 0, ca = 0;  // endpoints asked, and those that answered `ca`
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
		++out.asked;
		try {
			out.joined = co_await join_exchange(executor, loop, at, request.cluster, request.pins, {}, request.key, name, node, bound);
			co_return out;
		} catch (const JoinRefused& e) {
			if (e.fault == ct::JoinFault::refused && e.reason == "retired") {
				out.retired = true;
				out.why = named(at) + ": " + e.what();
				co_return out;
			}
			out.unknown = e.fault == ct::JoinFault::token;  // the root holds no node with this key
			out.ca += e.fault == ct::JoinFault::ca;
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
	const auto times = renewal_times(pem_certificate(pem).get(), 0.0);
	return times ? std::optional(times->begins) : std::nullopt;
}

std::optional<std::chrono::system_clock::time_point> valid_until(const std::string& pem) {
	const auto times = renewal_times(pem_certificate(pem).get(), 0.0);
	return times ? std::optional(times->expires) : std::nullopt;
}

// The SPKI pin of the CA of `cas` whose key signed `leaf`, nullopt for none.
std::optional<ct::Fingerprint> issuer_pin(const X509* leaf, const std::vector<std::string>& cas) {
	const auto i = issuer_index(leaf, cas);
	if (!i)
		return std::nullopt;
	const auto ca = pem_certificate(cas[*i]);
	return ca ? std::optional(ct::key_pin(ca.get())) : std::nullopt;
}

std::shared_ptr<X509> held(X509* certificate) {
	if (!certificate || X509_up_ref(certificate) != 1)
		return nullptr;
	return std::shared_ptr<X509>(certificate, X509_free);
}

X509* leaf_of(const std::shared_ptr<asio::ssl::context>& tls) {
	return tls ? SSL_CTX_get0_certificate(tls->native_handle()) : nullptr;
}

std::string pins_text(const std::vector<std::string>& cas) {
	std::string out;
	for (const auto& pem : cas) {
		const auto c = pem_certificate(pem);
		out += (out.empty() ? "" : ", ") + (c ? bundle_detail::pin_hex(ct::key_pin(c.get())) : std::string("?"));
	}
	return out;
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
				 std::shared_ptr<asio::ssl::context> tls, std::function<std::vector<PeerAddress>()> targets, Reload reload)
	: home_(home), writer_(std::move(writer)), tasks_(tasks), options_(std::move(options)), targets_(std::move(targets)),
	  reload_(std::move(reload)), tls_(std::move(tls)), timer_(home), random_(std::random_device{}()), file_(options_.bundle),
	  loaded_bundle_(options_.bundle), trust_timer_(home), hold_timer_(home) {}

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
	const auto tls = std::exchange(tls_, nullptr);
	leaf_ = held(leaf_of(tls));
	arm(tls);
	if (times_ && times_->begins > options_.now())
		log(true, "cluster: node " + std::to_string(options_.node) + "'s certificate is valid from " + utc(times_->begins) +
					  ", ahead of this node's clock: clock skew");
	if (state_ != State::armed || options_.bundle.empty())
		return;
	// D8 "At start": no directory applied, so the saved bundle, the leaf and the token's pin decide.
	const auto pins = bundle_pins(options_.bundle, "ca.pem");
	const bool token_outside = options_.token_pin && std::find(pins.begin(), pins.end(), *options_.token_pin) == pins.end();
	const auto issuer = issuer_index(leaf_.get(), options_.bundle);
	if (const auto due = start_due(options_.bundle.size(), issuer, token_outside, draw(options_.bundle), options_.floor)) {
		log(false, "cluster: node " + std::to_string(options_.node) + " renews within " + std::to_string(due->count()) + " ms of its start: " +
					   (!issuer ? "its certificate is under no CA of its ca.pem" : token_outside ? "its token pins a CA outside its ca.pem"
																							 : "its certificate is not under its ca.pem's first CA"));
		wait(std::min(times_->renew, options_.now() + *due));
	}
}

double Renewal::draw(const std::vector<std::string>& bundle) {
	const auto first = bundle.empty() ? ct::join_detail::Certificate() : pem_certificate(bundle.front());
	const auto pin = first ? ct::key_pin(first.get()) : ct::Fingerprint{};
	if (!draw_ || draw_->first != pin)
		draw_.emplace(pin, std::uniform_real_distribution<double>(0.0, 1.0)(random_));
	return draw_->second;
}

std::chrono::milliseconds Renewal::window() const {
	return renewal_window(members_, options_.floor, options_.per_member);
}

void Renewal::trust(rpc::DirectoryCa ca, std::size_t members) {
	if (state_ == State::stopped || !ca.generation || ca.cas.empty())
		return;
	if (!applied_ || applied_->generation != ca.generation || applied_->step != ca.step)
		true_since_.reset();
	applied_ = std::move(ca);
	members_ = members;
	if (applied_->cas != file_ || applied_->cas != loaded_bundle_) {
		write_trust();  // the invariant runs once every loop loaded it
		return;
	}
	if (loaded_generation_ != applied_->generation)
		loaded(loaded_bundle_, applied_->generation, leaf_.get());
	evaluate(options_.now());
}

// D8's invariant, then the cut cell, which sees what the invariant left.
void Renewal::evaluate(std::chrono::system_clock::time_point event) {
	invariant(event);
	cut();
}

// D8's invariant over the applied directory and the current leaf; a due round or a save keeps its own course.
void Renewal::invariant(std::chrono::system_clock::time_point event) {
	if (!applied_ || !times_ || (state_ != State::armed && state_ != State::backoff))
		return;
	const bool under = issuer_index(leaf_.get(), applied_->cas) == std::optional<std::size_t>(0);
	const auto due = invariant_due(applied_->step, under, draw(applied_->cas), window());
	if (!due) {
		true_since_.reset();
		if (state_ == State::armed && until_ != times_->renew)
			wait(times_->renew);
		return;
	}
	if (!true_since_)
		true_since_ = event;
	const auto at = std::min(*true_since_ + *due, times_->renew);
	if (state_ == State::armed || at < until_)
		wait(at);
}

// The cut cell's condition, checked at Unheard and at each load or invariant run while down: armed
// at R, two CAs loaded and the leaf not under the first. Once per down episode.
void Renewal::cut() {
	if (!down_ || cut_fired_ || state_ != State::armed || !times_ || until_ != times_->renew || loaded_bundle_.size() != 2 ||
		issuer_index(leaf_.get(), loaded_bundle_) == std::optional<std::size_t>(0))
		return;
	cut_fired_ = true;
	cut_ = true;
	const auto due = std::chrono::milliseconds(std::int64_t(double(window().count()) * draw(loaded_bundle_)));
	log(false, "cluster: node " + std::to_string(options_.node) + " renews within " + std::to_string(due.count()) +
				   " ms: it hears no root leader and its certificate is not under its ca.pem's first CA");
	wait(std::min(times_->renew, options_.now() + due));
}

// A cut round or backoff dropped (Heard): armed at R, then whatever the invariant says.
void Renewal::rearm() {
	cut_ = false;
	state_ = State::armed;
	pause_ = std::chrono::milliseconds(1000);
	true_since_.reset();
	wait(times_->renew);
	evaluate(options_.now());
}

void Renewal::unheard(bool down) {
	if (state_ == State::stopped || down == down_)
		return;
	down_ = down;
	if (down) {
		cut();
		return;
	}
	cut_fired_ = false;
	if (cut_ && times_ && (state_ == State::armed || state_ == State::backoff))
		rearm();
}

// D5's trust write on the writer: ca.key erased, the applied bundle saved as ca.pem, the identity
// loaded back; retried, 1 s doubling to 5 min, while the held bundle differs from the file.
void Renewal::write_trust() {
	if (writing_ || !applied_ || state_ == State::stopped)
		return;
	writing_ = true;
	trust_timer_.cancel();
	asio::post(writer_, [this, home = home_, alive = alive_, bundle = applied_->cas, generation = applied_->generation, state = options_.state]() mutable {
		std::shared_ptr<asio::ssl::context> tls;
		std::string error;
		try {
			tls = save_trust(state, bundle).tls;
		} catch (const std::exception& e) {
			error = e.what();
		}
		asio::post(home, [this, alive, tls = std::move(tls), error = std::move(error), bundle = std::move(bundle), generation]() mutable {
			if (!*alive)
				return;
			writing_ = false;
			if (tls) {
				file_ = bundle;
				try {
					if (reload_)
						reload_(tls, false, options_.drain_by, [this, alive, bundle, generation, leaf = held(leaf_of(tls))] {
							if (!*alive)
								return;
							loaded(bundle, generation, leaf.get());
							evaluate(options_.now());
						});
				} catch (const std::exception& e) {
					error = std::string("it does not reload: ") + e.what();
				}
			}
			if (!error.empty()) {
				log(true, "cluster: node " + std::to_string(options_.node) + " trusts CA generation " + std::to_string(report_.trusts) +
							  ", not " + std::to_string(generation) + ": " + error + "; next try in " + std::to_string(trust_pause_.count()) + " ms");
				trust_timer_.expires_after(trust_pause_);
				trust_pause_ = std::min<std::chrono::milliseconds>(trust_pause_ * 2, std::chrono::minutes(5));
				trust_timer_.async_wait([this, alive](const asio::error_code& e) {
					if (!e && *alive)
						write_trust();
				});
				return;
			}
			trust_pause_ = std::chrono::milliseconds(1000);
			if (applied_ && applied_->cas != file_)
				write_trust();
		});
	});
}

// What every loop loaded: the report a keepalive carries (D4).
void Renewal::loaded(std::vector<std::string> bundle, std::uint64_t generation, X509* leaf) {
	loaded_bundle_ = std::move(bundle);
	loaded_generation_ = applied_ && applied_->cas == loaded_bundle_ ? applied_->generation : generation;
	report_ = ca_report(loaded_generation_, issuer_index(leaf, loaded_bundle_));
}

void Renewal::stop() {
	*alive_ = false;
	state_ = State::stopped;
	timer_.cancel();
	trust_timer_.cancel();
	hold_timer_.cancel();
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
	until_ = until;
	const auto armed = ++waits_;
	const auto now = options_.now();
	if (until <= now) {
		round();
		return;
	}
	const auto delay = std::min<std::chrono::system_clock::duration>(until - now, options_.recheck);
	timer_.expires_after(std::chrono::duration_cast<std::chrono::steady_clock::duration>(delay));
	timer_.async_wait([this, alive = alive_, until, armed](const asio::error_code& e) {
		if (!e && *alive && armed == waits_)
			wait(until);  // the wall clock re-read: a step moves R within `recheck`
	});
}

void Renewal::round() {
	state_ = State::due;
	auto targets = targets_ ? targets_() : std::vector<PeerAddress>{};
	asio::post(writer_, [this, home = home_, alive = alive_, targets = std::move(targets), state = options_.state, cluster = options_.cluster,
						 token_pin = options_.token_pin]() mutable {
		// A read and a resolve may block: off the loop, touching nothing of `this` until home.
		Prepared p;
		try {
			p.request = renewal_request(state, cluster);
			// D10: a token's CA outside the bundle is pinned too, so a member under it answers.
			if (token_pin && std::find(p.request->pins.begin(), p.request->pins.end(), *token_pin) == p.request->pins.end())
				p.request->pins.push_back(*token_pin);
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
							} else {
								// D8: every member under a CA this node does not pin, or past its leaf's validity (a cold
								// start after every leaf expired): a root voter hearing no leader renews from its copy.
								const bool all_ca = x->asked && x->ca == x->asked;
								auto why = std::move(x->why);
								if (all_ca)
									why += "; every member answered ca: this node pins " + pins_text(file_) +
										   (options_.token_pin ? ", its token " + bundle_detail::pin_hex(*options_.token_pin) : std::string());
								if (x->unknown || !local || !cold_ready || !cold_ready())
									failed(why, x->unknown || all_ca, all_ca);
								else
									from_copy(std::move(request), std::move(why));  // every target failed at a root voter hearing no leader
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
	cut_ = false;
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
	save(std::move(joined));
}

// The issued certificate's save on the writer, then its reload; a test build holds it at `save`.
void Renewal::save(ct::Joined joined) {
	if (ca_held(options_.state, "save")) {
		ca_at(options_.state, "save");
		hold_timer_.expires_after(std::chrono::milliseconds(100));
		hold_timer_.async_wait([this, alive = alive_, joined = std::move(joined)](const asio::error_code& e) mutable {
			if (!e && *alive && state_ == State::saving)
				save(std::move(joined));
		});
		return;
	}
	ca_at(options_.state, {});
	std::optional<std::vector<std::string>> applied;
	if (applied_)
		applied = applied_->cas;
	asio::post(writer_, [this, home = home_, alive = alive_, joined = std::move(joined), state = options_.state, node = options_.node,
						 cluster = options_.cluster, applied = std::move(applied), token_pin = options_.token_pin]() mutable {
		std::shared_ptr<asio::ssl::context> tls;
		std::vector<std::string> bundle;
		std::string error;
		try {
			// D7's source: the applied directory's bundle, else ca.pem (the token's CA first, D10), else the offer.
			bundle = save_source(applied, applied ? std::nullopt : std::optional(read_bundle(state)), token_pin, joined.ca);
			tls = save_joined(state, joined, cluster, node, bundle).tls;
		} catch (const std::exception& e) {
			error = e.what();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(500));  // MUTANT: widens the save-to-reload window
		asio::post(home, [this, alive, tls = std::move(tls), bundle = std::move(bundle), error = std::move(error)] {
			if (!*alive || state_ != State::saving)
				return;
			if (!tls) {
				failed(error, false);
				return;
			}
			file_ = bundle;
			auto leaf = held(leaf_of(tls));
			auto known = loaded_bundle_;
			known.insert(known.end(), bundle.begin(), bundle.end());
			const bool rotate = issuer_pin(leaf_.get(), known) != issuer_pin(leaf.get(), bundle);  // D9: links made on the old leaf move
			const std::uint64_t generation = applied_ && applied_->cas == bundle ? applied_->generation : 0;
			try {
				if (reload_)
					reload_(tls, rotate, options_.drain_by, [this, alive, bundle, generation, loaded_leaf = leaf] {
						if (!*alive)
							return;
						loaded(bundle, generation, loaded_leaf.get());
						evaluate(options_.now());
					});
			} catch (const std::exception& e) {
				// The node runs on its old certificate; the next round saves and reloads a newer one.
				failed(std::string("the renewed certificate does not reload: ") + e.what(), false, true);
				return;
			}
			++renewed_;
			leaf_ = std::move(leaf);
			true_since_.reset();  // the save is the invariant's event
			arm(tls);
			log(false, "cluster: node " + std::to_string(options_.node) + " renewed its certificate until " +
						   (times_ ? utc(times_->expires) : std::string("?")) + (rotate ? ", under another CA: its links rotate" : ""));
			if (applied_ && applied_->cas != file_)
				write_trust();  // a directory applied while it saved
			evaluate(options_.now());
		});
	});
}

// A round that ended unissued: backoff, 1 s doubling to min(5 min, L/24), or the cap at once; a
// warning past the warn point, at the cap, or when `warn`.
void Renewal::failed(const std::string& why, bool at_cap, bool warn) {
	if (cut_ && !down_ && times_) {
		// A cut round that was in flight at Heard: re-armed by the invariant, not retried.
		log(false, "cluster: node " + std::to_string(options_.node) + "'s certificate renewal failed (" + why + "); it hears a root leader again");
		rearm();
		return;
	}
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
