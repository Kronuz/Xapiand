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

// The one binding of strata groups to the transport (docs/mechanisms/cluster-membership.md, "Root
// replicas"): per transport loop a strata::group::loop on that loop's scheduler, one journal host
// for every group, its IO off the loops, and the group frames, transfers and fetches of each group
// the node hosts. The root group rides it now; shard groups with B4.

#pragma once

#include <atomic>      // for std::atomic
#include <cstdint>     // for std::uint32_t
#include <filesystem>  // for std::filesystem::path
#include <functional>  // for std::function
#include <map>         // for std::map
#include <memory>      // for std::unique_ptr, std::shared_ptr
#include <mutex>       // for std::mutex
#include <optional>    // for std::optional
#include <set>         // for std::set
#include <string>      // for std::string
#include <string_view> // for std::string_view
#include <thread>      // for std::thread
#include <utility>     // for std::pair
#include <vector>      // for std::vector

#include <consensus/transport/host_transport.h>  // for HostTransport, HostTransportOptions, GroupOpen

#include "task.hh"       // for task::scheduler_ref, task::blocking_scheduler
#include "task_asio.hh"  // for task::asio_scheduler

namespace strata::group {
class loop;
}
namespace kronuz::journal {
class Host;
}

namespace cluster {

class Groups {
  public:
	using GroupId = kronuz::consensus::transport::GroupId;
	using NodeId = kronuz::consensus::NodeId;
	using Serve = std::function<std::optional<std::string>(std::string_view)>;

	// `journal` holds every hosted group's journal (one host); empty, the node hosts no group.
	// `loops` are the transport's, in its order; their schedulers outlive this. The host opens
	// when the node first hosts a group (loop_of, chore), so a node hosting none, such as a boot
	// still being admitted, opens nothing.
	Groups(std::filesystem::path journal, std::vector<task::asio_scheduler*> loops);
	~Groups();
	Groups(const Groups&) = delete;
	Groups& operator=(const Groups&) = delete;

	// Before the transport is made: its open_of, member_of and fetch reader.
	void options(kronuz::consensus::transport::HostTransportOptions& t);
	// Once the transport is made, before it serves: each loop's sends, deliveries and fetches.
	void bind(kronuz::consensus::transport::HostTransport& t);
	// From a thread that is none of the loops, once they run: each loop's journal turns and Driver
	// run from here, or from the host's open if it opens later.
	void start();
	// From a thread that is none of the loops, while they still run and once every hosted group
	// closed: ends each loop's Driver and turns; the host never opens after. Idempotent.
	void stop();

	// Whether the node may host groups (it has a journal directory).
	bool hosting() const noexcept { return !journal_.empty(); }
	// Whether the journal host opened.
	bool opened() const;
	// From a thread that is none of the loops; opens the host first if it has not.
	// The strata loop a group runs on: the transport's and the journal host's loop for its id.
	strata::group::loop& loop_of(GroupId group);
	// The groups' chore: apply, capture, checkpoints and recovery.
	task::scheduler_ref chore();
	// From a thread that is none of the loops, once this boot is a member: opens the host ahead of
	// its first group, so a learner's open never waits on the turn logs. A no-op once open or stopped.
	void prepare();

	// On the group's loop, once it opened: the transport stores it as `incarnation` with `open`,
	// and `serve` answers its fetches (install's serve).
	void store(GroupId group, NodeId incarnation, kronuz::consensus::transport::GroupOpen open, Serve serve);
	// On the group's loop, before it closes: its frames are refused and its fetches answer none.
	void forget(GroupId group);
	// On the group's loop, right after it closed: its journal rows and artifacts go, so another
	// incarnation of the id opens here afresh (journal's delete_group).
	void erase(GroupId group);

	// Before the loops run: `group`'s frames and transfers are taken only from the nodes pass()
	// lets through (the root group under M7: a peer's boot accepted cold or admitted).
	void gate(GroupId group);
	// From any thread: lets `node`'s frames of a gated `group` through, or drops them again.
	void pass(GroupId group, NodeId node, bool open);

	// Install transfer frames, for a test's trace: sent, taken by a hosted group, arrived for a
	// group not hosted here, or dropped at a gate.
	struct Transfers {
		std::uint64_t sent = 0, taken = 0, unhosted = 0, gated = 0;
	};
	Transfers transfers() const noexcept { return {sent_.load(), taken_.load(), unhosted_.load(), gated_.load()}; }

  private:
	struct Hosted {
		NodeId incarnation = 0;
		kronuz::consensus::transport::GroupOpen open;
	};
	struct Loop;
	std::uint32_t index_of(GroupId group) const;
	// Opens the journal host, the chore and each loop's strata loop, once (open_mutex_ held).
	void open();
	// Each loop's sends, transfers and fetches over the transport (on the loop, or before it runs).
	void wire(Loop& l);
	// Spawns each loop's journal turns and Driver, on the loop.
	void run(Loop& l);
	// The node of `group`'s member `incarnation`: by its membership, else by the frames it sent.
	NodeId node_of(Loop& l, GroupId group, NodeId incarnation) const;

	std::filesystem::path journal_;
	std::vector<std::unique_ptr<Loop>> loops_;
	std::unique_ptr<kronuz::journal::Host> host_;
	kronuz::consensus::transport::HostTransport* transport_ = nullptr;
	struct Chore;
	std::unique_ptr<Chore> chore_;
	std::mutex serves_mutex_;  // the fetch reader runs on any loop
	std::map<GroupId, Serve> serves_;
	mutable std::mutex open_mutex_;  // open() from the start or writer thread, stop() from the stop thread
	bool started_ = false;  // the loops run
	bool running_ = false;  // each loop's turns and Driver were spawned
	bool stopped_ = false;
	std::atomic<std::uint64_t> sent_{0}, taken_{0}, unhosted_{0}, gated_{0};
};

} // namespace cluster
