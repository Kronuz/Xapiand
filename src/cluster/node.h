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

// A node's cluster side as the server runs it (docs/mechanisms/cluster-membership.md, "The
// node"): its loops, the transport on the cluster port, the shard RPC, membership with its
// `--seed`s and multicast seeds, and the root group's records on a node that holds them.

#pragma once

#include <atomic>      // for std::atomic
#include <chrono>      // for std::chrono::milliseconds
#include <cstdint>     // for std::uint16_t, std::uint32_t
#include <filesystem>  // for std::filesystem::path
#include <functional>  // for std::function
#include <future>      // for std::packaged_task
#include <memory>      // for std::unique_ptr, std::shared_ptr
#include <optional>    // for std::optional
#include <set>         // for std::set
#include <string>      // for std::string
#include <thread>      // for std::thread
#include <vector>      // for std::vector

#include <asio/executor_work_guard.hpp>
#include <asio/io_context.hpp>
#include <asio/ip/tcp.hpp>
#include <asio/post.hpp>
#include <asio/steady_timer.hpp>
#include <consensus/transport/seeds.h>  // for Seeds, SeedOptions

#include "cluster/cert_renewal.h"     // for Renewal
#include "cluster/departure.h"        // for Departures
#include "cluster/groups.h"           // for Groups
#include "cluster/membership_node.h"  // for Membership
#include "cluster/membership_root.h"  // for RootRecords
#include "cluster/joins.h"              // for Joins
#include "cluster/replica_calls.h"      // for ReplicaCalls
#include "cluster/rpc.h"              // for rpc::Client, rpc::Service
#include "cluster/search_parts.h"     // for SearchParts, Asked
#include "cluster/shard_map.h"        // for ShardMap
#include "cluster/write_route.h"      // for LeaderHints, LocalWrites, RpcWritePeers, Routed

namespace cluster {

using kronuz::consensus::Identity;
using kronuz::consensus::NodeId;
using kronuz::consensus::transport::PeerAddress;
using kronuz::consensus::transport::SeedOptions;
using kronuz::consensus::transport::JoinOptions;

// The join pool every member serves on its cluster port (M4, F25): consensus's JoinService keeps
// at most `pool` joiners at once and `per_source` from one address, refusing past either rather
// than evicting; it delays an address opening more than `rate` a second, and frees a slot whose
// request has not arrived `slot` after its accept.
inline JoinOptions join_limits() {
	JoinOptions o;
	o.slot = std::chrono::seconds(10);
	o.answer = std::chrono::seconds(10);
	o.pool = 64;
	o.per_source = 8;
	o.rate = 10;
	return o;
}

// The service name a node announces its cluster port by, and seeds.
inline constexpr const char* seed_service = "xapiand";

struct NodeOptions {
	NodeId node = 0;     // the id its certificate names
	Identity cluster{};  // the cluster's id: the transport's hello and the announcements'
	std::shared_ptr<asio::ssl::context> tls;  // its certificate and key, trusting the cluster CA
	std::string bind = "127.0.0.1";  // the cluster port's address, as others dial it
	std::uint16_t port = 0;          // the cluster port; 0 picks one
	bool closed = false;             // no cluster port until listen(): a founder's cluster of one before its first token
	std::string name, http;
	std::vector<PeerAddress> seeds;      // --seed
	std::optional<SeedOptions> multicast;  // announcements and multicast seeds; none without
	std::filesystem::path root;          // where this node holds a root replica while the root names it
	bool found_root = false;             // with no replica in `root`, it founds the root as its lone voter
	membership::Timing timing;
	std::chrono::milliseconds dial{2000};
	// Reachability's probe: each node the router marks unreachable is asked `ping` this often, its deadline the same.
	std::chrono::milliseconds probe{1000};
	std::uint64_t boot = 0;  // this process start's random id
	std::optional<ClusterRecord> founding;  // a founder's record, written once the root leads (M4)
	JoinOptions joins = join_limits();
	// M7: the state directory whose `admission` file this boot presents and saves offers to;
	// empty, the boot is not admitted (tests of other mechanisms).
	std::filesystem::path state;
	// ca-replace.md D10: the CA pin of the token the run command carries, if any; a renewal pins it too.
	std::optional<kronuz::consensus::transport::Fingerprint> token_pin;
	std::chrono::milliseconds refresh{std::chrono::hours(1)};
	// D5's calls reach this node's replicas through it, read at each call; none answers `unavailable`.
	std::function<ReplicaCalls*()> replicas;
	// D8's writes this node serves (forward_write, and its own routed to itself), read at each call; none answers
	// `unavailable`.
	std::function<LocalWrites*()> writes;
	// D10's parts this node serves (stats, search_partial), read at each call; none answers `unavailable`.
	std::function<SearchParts*()> searches;
};

// M8's in-process renewal of `node`'s key (a root leader's own, the cold path's): the root's admission
// predicate over this replica's copy, then the Issuer. On the root's home loop; `done` runs there.
void renew_from_copy(membership::RootRecords& root, NodeId node, const Identity& cluster, const std::string& name,
					 RenewalRequest request, std::function<void(Renewal::Issued)> done);

class Node {
  public:
	// Reads the state directory's files, then binds the cluster port unless closed; a damaged file
	// throws before the bind (R96). Nothing runs until start(). It runs on `groups`' loops and binds
	// its transport to them; `groups` outlives it and keeps every group it hosts open when this Node
	// stops (D1).
	Node(Groups& groups, NodeOptions options);
	~Node();
	Node(const Node&) = delete;
	Node& operator=(const Node&) = delete;

	// From a thread that is none of its loops: binds the transport to the groups, opens the root's
	// records, serves the cluster port, starts membership and the multicast seeds. Once.
	void start();
	// From a thread that is none of its loops, once started, on a closed node (its first token): binds the cluster
	// port its record names, runs `opened` (the `open` marker), then serves the port and announces it. A bind or an
	// `opened` that throws leaves the node closed, its port unbound.
	void listen(const std::function<void()>& opened);
	// From a thread that is none of its loops: quiesce(), then unbind(). Idempotent.
	void stop();
	// Membership and the seeds stop first, so no step runs after, then the root closes while the transport carries
	// it; the node no longer runs. The transport still carries the groups it hosts until unbind(). A closed node's
	// root, its own with no transport, stays open for the drain until unbind(). Idempotent. False when the root's
	// close was left at `deadline` (RootRecords::close): the node must outlive the process, unbound. False too when
	// the multicast seeds' drain did not end by `deadline`: nothing more stops, and a later quiesce() waits on. The
	// stops are posted to the home loop, unwaited; every later wait there runs behind them. Never throws
	// (docs/mechanisms/node-teardown.md).
	bool quiesce(std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max());
	// A closed node's root closes, then the transport drains and unbinds from the groups, which run on, and the
	// node's parts go, each wait by `deadline`. Idempotent. False, and nothing done, when quiesce() left the root's
	// close; false when the closed node's root's close is left at `deadline`, which leaves it the same way. False
	// when a transport task still runs at `deadline`: nothing goes, and a later unbind() waits on. Never throws;
	// ~Node's waits on with no deadline, so it never destroys the transport under a task.
	bool unbind(std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::time_point::max());

	// Set before start(); they run on the home loop (the transport's loop 0).
	std::function<void(const membership::Transition&)> on_transition, on_standing;
	std::function<void(const membership::Refusal&)> on_refused;
	std::function<void(const std::string&)> on_multicast_unavailable;
	std::function<void(std::uint64_t, std::size_t)> on_directory;  // a directory applied: its version, its members
	std::function<void(const std::vector<NodeId>&)> on_installs;  // at the root leader: where its checkpoint installs
	std::function<void()> on_members;  // the directory or the root leader membership() knows changed
	std::function<void(membership::AdmissionOutcome, std::uint64_t)> on_admission;  // M7: admitted, or stale or duplicate
	// M7: a boot check's refusal, of `peer`'s hello carrying `boot` (`here`), or of this boot's hello by `peer`.
	std::function<void(NodeId peer, std::uint64_t boot, std::uint32_t reason, bool here)> on_boot_refused;
	std::function<void()> on_retired;  // M6: this node left; its marker is saved, the server must stop
	std::function<void(bool warning, const std::string&)> on_renewal;  // M8: a certificate renewal's log line

	std::uint16_t port() const { return port_.load(); }
	PeerAddress address() const { return {options_.bind, port_.load()}; }
	bool closed() const noexcept { return closed_.load(); }

	// Runs `f` on the home loop and waits for it: membership(), seeds() and root() are its.
	template <class F> auto at_home(F f) -> decltype(f()) {
		std::packaged_task<decltype(f())()> call(std::move(f));
		auto result = call.get_future();
		asio::post(groups_.io(0), [&call] { call(); });
		return result.get();
	}
	membership::Membership& membership() { return *membership_; }
	kronuz::consensus::transport::Seeds* seeds() { return seeds_.get(); }
	membership::RootRecords* root() { return root_.get(); }
	Groups* groups() { return &groups_; }
	// From any thread once started: the shard map, read at the root leader or asked of it.
	ShardMap& shard_map() { return *shard_map_; }
	// On the home loop once started: the joins this node issues or relays.
	Joins& joins() { return *joins_; }
	// Whether the router may pick `node` by itself (routed-write.md, "Reachability"); from any thread.
	bool reachable(NodeId node) const { return hints_.reachable(node); }
	// On the home loop, at the root leader: a join token (M4), or nullopt elsewhere or before
	// founding. `ttl` none never expires; `uses` 0 is unlimited. Each root read here and below ends by
	// `until`, the control request's.
	void mint_token(std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses, std::chrono::steady_clock::time_point until,
					std::function<void(std::optional<IssuedToken>)> done);
	// On the home loop, at the root leader: true once token `id` is revoked, false elsewhere.
	void revoke_token(std::uint64_t id, std::function<void(bool)> done);
	// On the home loop, at the root leader: the cluster's tokens; nullopt elsewhere.
	void list_tokens(std::chrono::steady_clock::time_point until, std::function<void(std::optional<std::vector<JoinTokenRecord>>)> done);
	// On the home loop, at the root leader (ca-replace.md D11): `cluster ca`'s text, nullopt elsewhere;
	// a replacement begun with `file`'s CA or a generated one, as a status and a text.
	void ca_status(std::chrono::steady_clock::time_point until, std::function<void(std::optional<std::string>)> done);
	void ca_replace(std::optional<CaFile> file, std::chrono::steady_clock::time_point until, std::function<void(int, std::string)> done);
	// On the home loop, at the root leader: the committed cluster record, nullopt elsewhere.
	void ca_record(std::chrono::steady_clock::time_point until, std::function<void(std::optional<ClusterRecord>)> done);
	// From a thread that is none of its loops: `cluster ca --local`, the loaded state's text.
	std::string ca_local();
	// A test build's hold at `point` (ca_held), in this node's state directory.
	bool ca_held(std::string_view point) const;
	// On the home loop (M6): this node's leave, the root's check answered, then driven to its
	// retirement; and another node's removal. Both at the root leader, wherever it runs.
	void leave(std::function<void(rpc::DepartureAnswer)> done) { departures_->leave(std::move(done)); }
	void remove(NodeId node, bool force, std::function<void(rpc::DepartureAnswer)> done) {
		departures_->ask({rpc::DepartureRequest::Op::remove, node, force}, std::move(done));
	}
	NodeId id() const noexcept { return options_.node; }
	// Once started, from any thread (D8): routes `request` to the leader of `shard` (the record's, as the request
	// resolved it), the caller resuming wherever the answer arrives. nullopt when it is served here: this node leads it
	// as last heard (or is its lone voter), holds a replica of it for a `read`, or nothing is served yet. Answered by
	// the request's `deadline`.
	task::task<std::optional<Routed>> route(ShardReplicas shard, bool read, rpc::Relayed request, std::string body,
		rpc::Clock::time_point deadline);
	// The same for a write whose body streams (route_stream): read as it is sent, on the caller's scheduler.
	task::task<std::optional<Routed>> route_stream(ShardReplicas shard, rpc::Relayed request, BodyReader& body,
		rpc::Clock::time_point deadline);
	// Once started, from any thread: `index`'s shards as the root records them (the shard map's cache, else the root
	// leader, asked until `deadline`), the caller resuming on its own scheduler: present, absent, or unknown when the
	// root did not answer.
	task::task<IndexShards> shards(std::string index, rpc::Clock::time_point deadline);
	// Once started, from any thread: a buffered ask of `node` (D10's parts), the caller resuming where it arrives.
	task::task<Asked> ask(NodeId node, rpc::Method method, std::string envelope, rpc::Clock::time_point deadline);
	// Once started: the joins this node's cluster port serves (their pool, refusals and delays).
	const kronuz::consensus::transport::JoinService& join_service() const { return *transport_->joins(); }

  private:
	void open_host();
	void bind(std::uint16_t port);  // the acceptor bound and listening; throws naming the port
	struct Loop {
		asio::io_context io;
		asio::executor_work_guard<asio::io_context::executor_type> work = asio::make_work_guard(io);
		std::thread thread;
	};
	rpc::Executors executors() const;
	void multicast();
	// The transport's check of a peer's hello (M7), on any loop: the membership answers at home.
	static task::task<std::uint32_t> check_boot(Node* node, kronuz::consensus::transport::NodeHello peer);
	void save_peers();
	void save_removed();
	// On the home loop: one probe tick (routed-write.md, Reachability), then the next one armed.
	void probe();
	void renew();
	std::vector<PeerAddress> renewal_targets() const;

	Groups& groups_;
	NodeOptions options_;
	Loop writer_;  // the state directory's writes (M7's offers), off the loops
	bool opening_ = false;  // on the home loop: the journal host's open was posted to the writer
	asio::ip::tcp::acceptor acceptor_;
	std::atomic<bool> closed_;  // no cluster port served: options_.closed until listen()
	std::atomic<std::uint16_t> port_{0};
	std::vector<std::string> peers_;  // home loop: the peers last saved
	std::vector<std::string> saved_peers_;  // the state's `peers` as read at construction
	std::uint64_t admission_ = 0;            // the state's `admission` as read at construction
	std::set<NodeId> removed_;        // home loop: the retired nodes saved, or to save (M5)
	bool removed_saved_ = true;       // home loop: removed_ is the file's (as loaded, or its last save went through)
	std::unique_ptr<membership::RootRecords> root_;
	std::unique_ptr<kronuz::consensus::transport::HostTransport> transport_;
	std::unique_ptr<rpc::Client> client_;
	std::unique_ptr<rpc::Service> service_;
	std::unique_ptr<membership::Membership> membership_;
	std::unique_ptr<ShardMap> shard_map_;
	LeaderHints hints_;                            // D8: each group's leader as last heard, thread-safe
	std::unique_ptr<asio::steady_timer> probe_timer_;  // home loop: the probe's tick
	std::set<NodeId> probing_;                     // home loop: the nodes with a ping in flight
	std::shared_ptr<bool> probe_alive_;            // false once stopped: a late answer is dropped
	std::unique_ptr<RpcWritePeers> write_peers_;  // forward_write over client_
	std::unique_ptr<Joins> joins_;
	std::unique_ptr<Departures> departures_;
	std::unique_ptr<kronuz::consensus::transport::Seeds> seeds_;
	std::vector<CaMember> ca_members() const;  // home loop, at the root leader: D1's members
	std::unique_ptr<CaDriver> ca_driver_;  // D1, with a root replica: drives a replacement while this node leads
	std::optional<kronuz::consensus::transport::NodePins> pins_;  // the transport's, for `--local`'s refusals
	std::unique_ptr<Renewal> renewal_;  // M8, with a state directory: started once the node serves its port
	std::vector<PeerAddress> contacts_;  // the seeds and saved peers start() dials, a renewal's last targets
	bool started_ = false, running_ = false, quiesced_ = false;  // quiesced_: quiesce() ran, unbind() not yet
	bool stopping_ = false, draining_ = false;  // quiesce() posted its stops; unbind() stopped the transport, its drain not done
	bool root_left_ = false;  // the root's close was left at a deadline: the node stays as it is
};

} // namespace cluster
