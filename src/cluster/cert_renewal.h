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

// A node's certificate renewal (docs/mechanisms/cert-renewal.md; the design is
// docs/design/cluster-membership.md, "M8's lifecycle"): at two thirds of its life the node asks the
// root leader's issuer for a new certificate by the join exchange with its saved key and no secret,
// saves it as a join's, and reloads the transport with it. The key, so every pin, never changes.
// During a CA replacement (docs/design/ca-replace.md D8) it also owns ca.pem: it writes and loads
// each applied directory's bundle, and its invariant makes a round due once the step signs with a
// CA the loaded leaf is not under.

#pragma once

#include <atomic>      // for std::atomic
#include <chrono>      // for std::chrono::milliseconds
#include <cstdint>     // for std::uint64_t
#include <filesystem>  // for std::filesystem::path
#include <functional>  // for std::function
#include <memory>      // for std::shared_ptr
#include <optional>    // for std::optional
#include <random>      // for std::mt19937_64
#include <string>      // for std::string
#include <vector>      // for std::vector

#include <asio/any_io_executor.hpp>
#include <asio/ssl/context.hpp>
#include <asio/steady_timer.hpp>

#include "cluster/ca_replace.h"   // for CaReport
#include "cluster/identity.h"     // for NodeId, Identity, PeerAddress, RenewalTimes
#include "cluster/rpc_methods.h"  // for rpc::DirectoryCa
#include "task.hh"             // for task::scheduler_ref

namespace cluster {

class Renewal {
  public:
	// The design's lifecycle table: armed until R, due while a round asks, saving the issued files,
	// backoff after a round that ended unissued, stopped once stopped or refused `retired`.
	enum class State : std::uint8_t { armed, due, saving, backoff, stopped };
	struct Options {
		std::filesystem::path state;  // node.key, ca.pem, node.pem
		NodeId node = 0;
		Identity cluster{};
		std::string name;                            // the exchange's detail, as a join's
		std::chrono::milliseconds exchange{10000};   // each exchange's bound
		std::chrono::milliseconds recheck{std::chrono::hours(1)};  // the longest wait: a wall-clock step moves R within it
		std::function<std::chrono::system_clock::time_point()> now = [] { return std::chrono::system_clock::now(); };  // the wall clock
		// ca-replace.md D8: ca.pem as the node started with it (read_bundle), newest first, and the
		// run command's token's CA pin (D10), if any.
		std::vector<std::string> bundle;
		std::optional<kronuz::consensus::transport::Fingerprint> token_pin;
		// W = max(floor, members x per_member) (renewal_window); floor is W0 at start. per_member is
		// 2 / r100k, the leader's renewal cost (docs/perf/ca-replace-renewal-rate.md, "What it sets").
		std::chrono::milliseconds floor{10000};
		std::chrono::microseconds per_member{1100};
		std::chrono::milliseconds drain_by{30000};  // D9: a rotating reload's bound
	};
	// How the renewed or trusted context reaches every holder: `rotate` after a save whose leaf's
	// issuer changed (D9), with `drain_by`; `applied` on the home loop once every loop uses it.
	using Reload = std::function<void(std::shared_ptr<asio::ssl::context>, bool rotate, std::chrono::milliseconds drain_by,
									  std::function<void()> applied)>;
	// The cold path's answer (D3): the issued identity, or why not; `retired` stops the renewal.
	struct Issued {
		std::optional<kronuz::consensus::transport::Joined> joined;
		std::string why;
		bool retired = false;
	};

	// Runs on `home` (the transport's loop 0) and saves on `writer`. `tls` is the context the node
	// started with. On the home loop: `targets` lists the cluster addresses a round asks, in order;
	// `reload` takes the context of the renewed files.
	Renewal(asio::any_io_executor home, task::scheduler_ref tasks, asio::any_io_executor writer, Options options,
			std::shared_ptr<asio::ssl::context> tls, std::function<std::vector<PeerAddress>()> targets, Reload reload);
	~Renewal();
	Renewal(const Renewal&) = delete;
	Renewal& operator=(const Renewal&) = delete;

	// On the home loop: armed at the certificate's R, a round at once when it passed. Once.
	void start();
	// On the home loop: no further step; a round in flight ends unheard. Idempotent.
	void stop();

	// On the home loop, each applied directory's CAs and member count (D8): a bundle other than
	// ca.pem's is written and loaded on the writer, then the invariant runs; the same one runs it now.
	void trust(rpc::DirectoryCa ca, std::size_t members);
	// On the home loop, this node's standing (docs/mechanisms/ca-replace.md "The cut cell"): `down`
	// once no root leader answered it for S, up again once one does. While down, a node holding two
	// CAs whose leaf is not under the first renews once, within u x W.
	void unheard(bool down);

	State state() const noexcept { return state_; }
	std::uint64_t renewed() const noexcept { return renewed_; }
	// On the home loop: the keepalive's `trusts` and `signed` (D4), of what every loop loaded.
	CaReport report() const noexcept { return report_; }
	// On the home loop (D11 `--local`): the bundle every loop loaded, newest first, and its leaf.
	const std::vector<std::string>& loaded_bundle() const noexcept { return loaded_bundle_; }
	const X509* leaf() const noexcept { return leaf_.get(); }
	// On the home loop: when the current wait ends (R, a due round, or a backoff's retry).
	std::chrono::system_clock::time_point until() const noexcept { return until_; }
	// On the home loop: a line for the log, a warning past the certificate's warn point or for a refusal.
	std::function<void(bool warning, const std::string&)> on_log;
	// On the home loop, set before start(): `local` signs in process, through the root's admission
	// predicate over this node's copy and an Issuer; `done` runs on the home loop. A round signs this
	// way at once while `leads` holds (the root leader: its own leaf may have expired, so it never dials),
	// or once every target failed while `cold_ready` holds (a root voter hearing no leader, "A cold cluster").
	std::function<bool()> leads, cold_ready;
	std::function<void(RenewalRequest, std::function<void(Issued)> done)> local;

  private:
	void arm(const std::shared_ptr<asio::ssl::context>& tls);
	void evaluate(std::chrono::system_clock::time_point event);
	void invariant(std::chrono::system_clock::time_point event);
	void cut();
	void rearm();
	double draw(const std::vector<std::string>& bundle);
	void write_trust();
	std::chrono::milliseconds window() const;
	void loaded(std::vector<std::string> bundle, std::uint64_t generation, X509* leaf);
	void wait(std::chrono::system_clock::time_point until);
	void round();
	void failed(const std::string& why, bool at_cap, bool warn = false);
	void from_copy(RenewalRequest request, std::string why);
	void issued(kronuz::consensus::transport::Joined joined);
	void save(kronuz::consensus::transport::Joined joined);
	void log(bool warning, const std::string& line) const;

	asio::any_io_executor home_, writer_;
	task::scheduler_ref tasks_;
	Options options_;
	std::function<std::vector<PeerAddress>()> targets_;
	Reload reload_;
	std::shared_ptr<asio::ssl::context> tls_;  // the context armed from, until start()
	asio::steady_timer timer_;
	std::uint64_t waits_ = 0;  // the current wait's: an expiry already queued when a later wait began is stale
	std::mt19937_64 random_;
	std::optional<RenewalTimes> times_;  // the current certificate's
	std::chrono::milliseconds pause_{1000};
	State state_ = State::armed;
	bool started_ = false;
	std::uint64_t renewed_ = 0;
	std::chrono::system_clock::time_point until_{};
	// D8: the last applied directory's CAs and members; ca.pem as last written, in writer order; the
	// bundle, its generation and the leaf every loop loaded; the draw per signer pin; the time the
	// invariant last became true.
	std::optional<rpc::DirectoryCa> applied_;
	std::size_t members_ = 0;
	std::vector<std::string> file_;
	std::vector<std::string> loaded_bundle_;
	std::uint64_t loaded_generation_ = 0;
	std::shared_ptr<X509> leaf_;  // the current leaf: the last saved, else the start's
	CaReport report_;
	std::optional<std::pair<kronuz::consensus::transport::Fingerprint, double>> draw_;
	std::optional<std::chrono::system_clock::time_point> true_since_;
	bool writing_ = false;  // a trust write posted and not answered
	// The cut cell: the standing is down; the cell fired this episode; the current round or backoff is its.
	bool down_ = false, cut_fired_ = false, cut_ = false;
	asio::steady_timer trust_timer_;
	asio::steady_timer hold_timer_;  // a test build's `save` hold
	std::chrono::milliseconds trust_pause_{1000};
	std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);  // false once stopped or destroyed
};

} // namespace cluster
