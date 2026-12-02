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

// The node's one journal host (docs/design/shard-group-host.md, D1): its loops, a strata loop on
// each, the journal host every consensus group runs on, its IO off the loops, and the binding of the
// groups' frames, transfers and fetches to whichever transport the cluster's Node runs. The manager
// owns it, so a Node replaced at the first token leaves every hosted group open.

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
#include <stdexcept>   // for std::runtime_error
#include <string>      // for std::string
#include <string_view> // for std::string_view
#include <thread>      // for std::thread
#include <utility>     // for std::pair
#include <vector>      // for std::vector

#include <asio/io_context.hpp>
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

// A data directory in a layout no release wrote (the root at group 1): the start ends with exit 65
// before any group opens. The message names the remedy.
struct LayoutRefused : std::runtime_error {
	using std::runtime_error::runtime_error;
};

class Groups {
  public:
	using GroupId = kronuz::consensus::transport::GroupId;
	using NodeId = kronuz::consensus::NodeId;
	using Serve = std::function<std::optional<std::string>(std::string_view)>;

	// The root group's id, past every id placement's counter gives a shard group (D2).
	static constexpr GroupId root_group = ~GroupId(0);
	// The root's id in the layout before D2: a host holding it with the root's records is refused.
	static constexpr GroupId legacy_root_group = 1;

	// Starts `loops` loops (at least one). `journal` holds every hosted group's journal, opened by
	// open() or the first hosted group; empty, the node hosts no group.
	explicit Groups(std::filesystem::path journal, std::uint32_t loops = 1);
	~Groups();
	Groups(const Groups&) = delete;
	Groups& operator=(const Groups&) = delete;

	// The loops a transport runs on, in its order.
	std::uint32_t loops() const noexcept { return std::uint32_t(loops_.size()); }
	asio::io_context& io(std::uint32_t loop);
	task::asio_scheduler& scheduler(std::uint32_t loop);

	// Before the transport is made: its open_of, member_of and fetch reader.
	void options(kronuz::consensus::transport::HostTransportOptions& t);
	// From a thread that is none of the loops, once the transport is made and before it serves:
	// each loop's sends, deliveries and fetches go through it, and every hosted group is stored in it.
	void bind(kronuz::consensus::transport::HostTransport& t);
	// From a thread that is none of the loops, once the bound transport stopped and drained: sends
	// are dropped and its gates go, until the next bind. Every hosted group stays open.
	void unbind();
	// From a thread that is none of the loops, once every hosted group closed and no transport is
	// bound: ends each loop's Driver and turns, closes the host and ends the loops. Idempotent.
	void stop();

	// Whether the node may host groups (it has a journal directory).
	bool hosting() const noexcept { return !journal_.empty(); }
	// From a thread that is none of the loops, once this boot is a member: opens the journal host,
	// recovering its turn logs, ahead of its first group, so a learner's open never waits on them.
	// A no-op once open, stopped or hosting nothing. Throws when the host cannot be opened.
	void open();
	// Whether the journal host is open.
	bool opened() const;
	// From a thread that is none of the loops: whether the host holds `group` (stored, closed,
	// bounded or lost).
	bool holds(GroupId group);
	// From a thread that is none of the loops; each opens the host first if it is not.
	// The strata loop a group runs on: the transport's and the journal host's loop for its id.
	strata::group::loop& loop_of(GroupId group);
	// The groups' chore: apply, capture, checkpoints and recovery.
	task::scheduler_ref chore();

	// On the group's loop, once it opened: the transport stores it as `incarnation` with `open`,
	// and `serve` answers its fetches (install's serve).
	void store(GroupId group, NodeId incarnation, kronuz::consensus::transport::GroupOpen open, Serve serve);
	// On the group's loop, before it closes: its frames are refused and its fetches answer none.
	void forget(GroupId group);
	// On the group's loop, right after it closed: its journal rows and artifacts go, so another
	// incarnation of the id opens here afresh (journal's delete_group).
	void erase(GroupId group);

	// From a thread that is none of the loops, after bind: `group`'s frames and transfers are taken
	// only from the nodes pass() lets through (the root group under M7: a peer's boot accepted cold
	// or admitted), until unbind.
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
	// Opens the journal host, the chore and each loop's strata loop, and runs each loop's turns and
	// Driver, once (open_mutex_ held).
	void open_locked();
	// Each loop's sends, transfers and fetches over its transport (on the loop).
	void wire(Loop& l);
	// The node of `group`'s member `incarnation`: by its membership, else by the frames it sent.
	NodeId node_of(Loop& l, GroupId group, NodeId incarnation) const;

	std::filesystem::path journal_;
	std::vector<std::unique_ptr<Loop>> loops_;
	std::unique_ptr<kronuz::journal::Host> host_;
	struct Chore;
	std::unique_ptr<Chore> chore_;
	std::mutex serves_mutex_;  // the fetch reader runs on any loop
	std::map<GroupId, Serve> serves_;
	mutable std::mutex open_mutex_;  // host_ and stopped_, read from any thread that is no loop
	bool stopped_ = false;
	std::atomic<std::uint64_t> sent_{0}, taken_{0}, unhosted_{0}, gated_{0};
};

} // namespace cluster
