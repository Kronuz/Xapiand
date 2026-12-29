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

// Membership over the transport (docs/mechanisms/cluster-membership.md): seeds dialed over TLS and
// authenticated against the node pins, the keepalive to the root leader, the leader's liveness
// table and sweep, and the node directory applied to the transport (M5).

#pragma once

#include <chrono>      // for std::chrono::milliseconds
#include <cstdint>     // for std::uint64_t
#include <functional>  // for std::function
#include <map>         // for std::map
#include <memory>      // for std::shared_ptr
#include <optional>    // for std::optional
#include <set>         // for std::set
#include <stdexcept>   // for std::runtime_error
#include <string>      // for std::string
#include <vector>      // for std::vector

#include <asio/steady_timer.hpp>
#include <consensus/transport/host_transport.h>  // for HostTransport, NodePins, PeerAddress

#include "cluster/membership_admission.h"  // for AdmissionRecord, AdmitAnswer
#include "cluster/membership_liveness.h"  // for LivenessTable, Transition
#include "cluster/rpc_methods.h"          // for rpc::Client, rpc::Service
#include "task.hh"                         // for task::task, task::scheduler_ref

namespace cluster::membership {

using kronuz::consensus::NodeId;
using kronuz::consensus::transport::Fingerprint;
using kronuz::consensus::transport::NodePins;
using kronuz::consensus::transport::PeerAddress;

// The root group's side of membership, on a node holding a root replica: the leader, and at the
// leader the node directory's records (M1's Node record: id, cluster port, pin). Called on the
// membership's loop.
class Root {
  public:
	virtual ~Root() = default;
	virtual NodeId leader() const = 0;  // 0 while there is none
	virtual std::uint64_t version() const = 0;
	// The root group's applied index as last read at the leader: it moves on every root change,
	// so a placement cache keyed by it drops what it holds (shard-groups.md).
	virtual std::uint64_t epoch() const = 0;
	// At the leader: the namespace paths the root's commands changed in (known, epoch], or a whole drop
	// (rpc::RootChange): what a node's placement cache at `known` forgets. A root that keeps no ring answers `floor`.
	virtual rpc::RootChange changes(std::uint64_t known, std::uint64_t epoch) const {
		(void)known;
		(void)epoch;
		return {};
	}
	virtual std::vector<rpc::DirectoryAnswer::Member> members() const = 0;
	// The retired nodes, by id: every member refuses their certificates (M5).
	virtual std::vector<NodeId> retired() const { return {}; }
	// The root group's members as its records hold them (A10); none for a root that keeps no list.
	virtual std::vector<rpc::RootMember> root_members() const { return {}; }
	// The cluster record's CAs as the directory carries them (docs/design/ca-replace.md D3).
	virtual rpc::DirectoryCa ca() const { return {}; }
	// What a node's record holds: its keepalive's name, HTTP and cluster ports, and the pin its first
	// join recorded.
	struct Record {
		std::string name, http, peer;
		Fingerprint pin{};
	};
	// At the leader: records `node`, first heard or at a new cluster port; `done` runs on the
	// membership's loop with the new version, or nullopt when the record did not commit.
	virtual void record(NodeId node, Record r, std::function<void(std::optional<std::uint64_t>)> done) = 0;
	// M7, at the leader: `node`'s admission fields as last read or committed here, and one admission
	// step (`admit`) committed, nullopt when it did not commit. A root without them admits every
	// boot at once and records none.
	virtual AdmissionRecord admission(NodeId) const { return {}; }
	virtual void admit(NodeId, std::uint64_t, std::uint64_t number, std::function<void(std::optional<AdmitAnswer>)> done) {
		done(AdmitAnswer{Admission::admitted, number});
	}
	// M7 while no root leader answers: this replica's answer to `node` presenting `number`, by
	// cold_check on its own applied copy, read once asked; `wait` until it holds one.
	virtual ColdAnswer cold(NodeId, std::uint64_t) { return ColdAnswer::wait; }
	// The other nodes the replica's configuration names: where this node's `cold` goes.
	virtual std::vector<NodeId> peers() const { return {}; }
	// Lets `node`'s root frames through, or drops them again.
	virtual void pass(NodeId, bool) {}
};

// Why a seed dial found no node of this cluster: a PinFault's name (unverified, unpinned, cluster,
// repinned, removed, own, another), or unresolved, unreachable, timeout, tls.
struct Refusal {
	PeerAddress seed;
	std::string reason, text;
};

struct Options {
	std::string name, http, peer;      // this node's, as its keepalive reports them; peer: host:port
	std::vector<PeerAddress> seeds;    // --seed; multicast adds more through dial()
	Timing timing;                     // the keepalive interval and the liveness thresholds
	std::chrono::milliseconds sweep{250};
	std::chrono::milliseconds dial{2000};  // a seed's connect and TLS handshake
	std::uint64_t boot = 0;                // this process start's random id
	// M7: this boot admits itself through the root leader before it serves, presenting
	// `admission`, the number its directory saved; it refreshes every `refresh`, and a
	// `duplicate` answer before admission is retried for `duplicate_retry` from the first.
	bool admit = false;
	std::uint64_t admission = 0;
	std::chrono::milliseconds refresh{std::chrono::hours(1)};
	std::chrono::milliseconds duplicate_retry{2500};
};

// What a boot's admission ended in: admitted (it may open groups), or refused, `stale` or
// `duplicate` (it must exit).
using AdmissionOutcome = rpc::KeepaliveAnswer::Admission;

// The transport's 16-byte boot for this process's u64 boot (little-endian, zero-padded), and back.
kronuz::consensus::Identity boot_identity(std::uint64_t boot) noexcept;
std::uint64_t boot_of(const kronuz::consensus::Identity& id) noexcept;

class Membership {
  public:
	// `home` runs every membership step: its loop is the transport's loop 0. `pins` is a copy of
	// the transport's, `tls` its context. `root` is null on a node holding no root replica.
	Membership(kronuz::consensus::transport::HostTransport& transport, rpc::Client& client, rpc::Service& service,
			   task::scheduler_ref home, rpc::Executors loops, NodePins pins, std::shared_ptr<asio::ssl::context> tls,
			   Root* root, Options options);
	Membership(const Membership&) = delete;
	Membership& operator=(const Membership&) = delete;

	// Before the transport serves: the keepalive and directory handlers.
	void serve();
	// From any thread: starts the keepalive, dialing seeds until a node of this cluster answers.
	void start();
	// On the home loop, before the transport stops: no step runs after it. Destroy it once the
	// transport's loops stopped.
	void stop();
	// On the home loop: `tls` (the renewed certificate, M8) replaces the context seed dials present, from the next dial.
	void reload(std::shared_ptr<asio::ssl::context> tls) { tls_ = std::move(tls); }
	const std::shared_ptr<asio::ssl::context>& tls() const noexcept { return tls_; }
	// On the home loop: dials one more seed (a multicast announcement); `done` gets the node, or 0.
	void dial(PeerAddress seed, std::function<void(NodeId)> done = {});

	// Set before start(); they run on the home loop.
	std::function<void(const Transition&)> on_transition;  // the leader's sweep: up, suspect, down
	std::function<void(const Refusal&)> on_refused;        // a seed that is no node of this cluster
	std::function<void(const Transition&)> on_standing;    // this node's own liveness changed
	std::function<void(std::uint64_t, std::size_t)> on_directory;  // a directory applied: its version, its members
	// ca-replace.md D4: the `trusts` and `signed` each keepalive carries; none sends 0 and 0.
	std::function<std::pair<std::uint64_t, std::uint64_t>()> ca_report;
	std::function<void(NodeId)> on_leader;  // the root leader this node knows moved (0: none)
	std::function<void(NodeId, bool)> on_leader_asked;  // the root leader answered this node's keepalive, or any node missed one
	// The root epoch the root leader answers moved from `known`, with what changed in between (path invalidation).
	std::function<void(std::uint64_t known, std::uint64_t epoch, const rpc::RootChange&)> on_root;
	// M7: an offer to save before it is presented, off the loop: `saved` runs from any thread once
	// it is durable (false: not saved, the old number is presented again). No keepalive goes out
	// meanwhile. And the admission's outcome (admitted once, or stale or duplicate, after which no
	// keepalive goes out).
	std::function<void(std::uint64_t, std::function<void(bool)> saved)> on_offer;
	std::function<void(AdmissionOutcome, std::uint64_t)> on_admission;

	// On the home loop, M7: a transport hello's boot against the admitted one (BootCheck's code),
	// and a peer's refusal of this boot's hello with `reason`.
	std::uint32_t check_boot(NodeId peer, Hello hello);
	void boot_refused(NodeId peer, std::uint32_t reason);

	// On the home loop.
	NodeId leader() const noexcept { return leader_; }
	std::uint64_t keepalives() const noexcept { return keepalives_; }  // sent, since start
	std::uint64_t version() const noexcept { return version_; }
	const std::map<NodeId, rpc::DirectoryAnswer::Member>& directory() const noexcept { return directory_; }
	// The root group's members the applied directory names (A10).
	const std::vector<rpc::RootMember>& root_members() const noexcept { return root_members_; }
	const std::set<NodeId>& retired() const noexcept { return retired_; }
	// The applied directory's CAs (docs/design/ca-replace.md D3), served on with it.
	const rpc::DirectoryCa& ca() const noexcept { return ca_; }
	const LivenessTable* liveness() const noexcept { return liveness_ ? &*liveness_ : nullptr; }
	// While this node leads the root (ca-replace.md D4): each node's last `trusts` and `signed`
	// since this leader's election.
	const std::map<NodeId, std::pair<std::uint64_t, std::uint64_t>>& ca_heard() const noexcept { return ca_heard_; }
	// This node's own liveness: `up` while it leads the root or the root leader answered its
	// keepalive within `suspect_after` intervals, then `suspect`, and `down` past `down_after`.
	Liveness standing() const noexcept { return standing_; }
	// The root epoch (Root::epoch) the root leader last answered, or this node's own while it leads.
	std::uint64_t root_epoch() const noexcept { return root_epoch_; }

  private:
	bool leading() const;
	void tick();
	void keepalive(NodeId to);
	void answered(NodeId from, const rpc::KeepaliveAnswer& answer, std::uint64_t known);
	void missed(NodeId to);
	void set_leader(NodeId leader);  // and on_leader when it moved
	void hurry();
	std::optional<NodeId> next_member(NodeId after) const;  // in the directory, past `after`, not this node
	void fetch(NodeId from, std::uint64_t known);
	void apply(std::uint64_t version, const std::vector<rpc::DirectoryAnswer::Member>& members, std::vector<rpc::RootMember> root,
			   const std::vector<NodeId>& retired, rpc::DirectoryCa ca);
	void sweep();
	void lead();
	// This leader's election, as its `duplicate` answers name it (never 0); liveness_ is set.
	std::uint64_t election() const noexcept;
	void heard(NodeId node, const rpc::Keepalive& k);
	void post(std::function<void()> f);
	void nobody();
	void dial_next();
	void route(const rpc::DirectoryAnswer::Member& m);
	void judge();
	void record(NodeId node, Root::Record r);
	void root_moved(std::uint64_t epoch, rpc::RootChange change);
	// `from`: the node whose answer it is; a `duplicate`'s `number` names that leader's election.
	void admission_step(AdmissionOutcome a, std::uint64_t number, NodeId from);
	void admit_here(NodeId node, const rpc::Keepalive& k, rpc::KeepaliveAnswer answer, std::function<void(rpc::KeepaliveAnswer)> reply);
	bool presenting() const;
	void cold();
	std::uint64_t admitted_boot(NodeId peer) const;  // the applied directory's, 0 for none
	void pass(NodeId peer, RootGate::Moved moved);    // M7's root gate moved for `peer`


	kronuz::consensus::transport::HostTransport& transport_;
	rpc::Client& client_;
	rpc::Service& service_;
	task::scheduler_ref home_;
	rpc::Executors loops_;
	NodePins pins_;
	std::shared_ptr<asio::ssl::context> tls_;
	Root* root_;
	Options options_;
	NodeId self_;
	asio::steady_timer ticker_, sweeper_;
	asio::steady_timer recheck_;  // M7: a keepalive exactly when the `duplicate` retry ends
	bool running_ = false, seeding_ = false, fetching_ = false, inflight_ = false;
	std::size_t next_seed_ = 0;
	NodeId leader_ = 0, contact_ = 0;  // the leader this node keepalives to; a node a seed found
	NodeId root_seen_ = 0;  // the root replica's leader last adopted: a new one is adopted once
	bool leader_heard_ = false;  // leader_ answered this node as the leader since it was adopted
	unsigned hurry_ = 0;    // keepalives left this tick to send at once, whichever transition asks
	NodeId asked_ = 0;      // the member `nobody`'s tick asked last
	bool seed_turn_ = false;  // `nobody`'s next tick dials a seed, not a member
	std::uint64_t keepalives_ = 0;
	std::uint64_t version_ = 0, root_epoch_ = 0;
	std::map<NodeId, rpc::DirectoryAnswer::Member> directory_;  // applied, this node's included
	std::vector<rpc::RootMember> root_members_;                // applied with it
	std::set<NodeId> retired_;                                 // the applied directories' retired lists, served on (M5, S7)
	rpc::DirectoryCa ca_;                                      // applied with it
	std::set<NodeId> reached_;  // nodes a seed's dial found, asked when no directory member is left
	std::optional<LivenessTable> liveness_;    // while this node leads the root
	std::map<NodeId, std::pair<std::uint64_t, std::uint64_t>> ca_heard_;  // with it: each node's last trusts and signed
	std::map<NodeId, std::string> recording_;  // records in flight at the leader: node -> cluster port
	Clock::time_point answered_at_;            // the root leader's last answer, or this node's start
	Liveness standing_ = Liveness::up;
	// M7, this boot's: admitted, refused (stale or duplicate), refreshing, the number it presents,
	// when it was admitted or refreshed, and its first `duplicate` before admission.
	bool admitted_ = false, refused_ = false, refreshing_ = false, admitting_self_ = false, saving_ = false;
	std::uint64_t number_ = 0;
	std::uint64_t hello_version_ = 0;  // the directory version this boot's hellos carry, once admitted
	Clock::time_point admitted_at_;
	DuplicateClock duplicate_;
	std::set<NodeId> admitting_;  // at the leader: nodes whose admission step is in flight
	RootGate gate_;  // M7's root gate
	std::set<NodeId> asking_, accepted_by_;  // the peers this boot's `cold` is in flight to or was accepted by
	std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

// The node a TLS dial to `seed` authenticates against `pins`, within `limit`; throws Refused.
struct Refused : std::runtime_error {
	std::string reason;
	Refused(std::string r, const std::string& what) : std::runtime_error(what), reason(std::move(r)) {}
};
task::task<NodeId> dial_seed(task::scheduler_ref loop, asio::any_io_executor executor,
							 std::shared_ptr<asio::ssl::context> tls, NodePins pins, PeerAddress seed,
							 std::chrono::milliseconds limit);

// "host:port" as a PeerAddress (an IPv6 host in brackets), nullopt when malformed.
std::optional<PeerAddress> parse_peer(const std::string& peer);

} // namespace cluster::membership
