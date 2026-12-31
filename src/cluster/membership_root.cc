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

#include "cluster/membership_root.h"

#include <algorithm>  // for std::any_of, std::max, std::replace, std::sort, std::transform
#include <cctype>     // for std::tolower
#include <fstream>    // for std::ifstream
#include <map>        // for std::map
#include <future>     // for std::promise
#include <random>     // for std::random_device
#include <type_traits>  // for std::is_void_v
#include <utility>    // for std::move, std::exchange

#include <asio/post.hpp>
#include <consensus/transport/admission_join.h>  // for join_detail::publish

#include "completion/posix.h"         // for kronuz::journal::PosixIO
#include "cluster/groups.h"           // for Groups
#include "cluster/tombstone.h"        // for cluster::tombstoned, cluster::tombstone_holders
#include "hashes.hh"                  // for xxh64
#include "strata/group/group.hh"      // for strata::group::group, strata::group::loop
#include "strata/group/submit.hh"     // for strata::group::writer
#include "strata/placement/repair.hh" // for strata::placement::drain
#include "strata/placement/root.hh"   // for strata::placement::root, view
#include "task.hh"                    // for task::blocking_scheduler

std::size_t std::hash<cluster::membership::ViewKey>::operator()(const cluster::membership::ViewKey& key) const noexcept {
	static const std::uint64_t seed = [] {
		try {
			std::random_device entropy;
			return (std::uint64_t(entropy()) << 32) ^ entropy();
		} catch (...) {
			return std::uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
		}
	}();
	return static_cast<std::size_t>(xxh64::hash(std::string_view(key.path), seed));
}

namespace cluster::membership {

namespace cs = kronuz::consensus;
namespace ct = kronuz::consensus::transport;
namespace jn = kronuz::journal;
namespace sg = strata::group;
namespace sp = strata::placement;
namespace cjd = kronuz::consensus::transport::join_detail;

namespace {

// The root group's command bound, its consensus command_bytes: strata's namespace commands prepare nothing above it,
// and a path is created only when its leave row fits in it.
constexpr sp::command_bound ROOT_COMMAND{64 * 1024};

// Runs `work` on `on`: the future answers its end, rethrowing its error. The promise is shared, so a
// waiter that stops waiting leaves it to the work's end.
template <class T> auto spawned(task::scheduler_ref on, task::task<T> work) {
	auto p = std::make_shared<std::promise<T>>();
	auto f = p->get_future();
	if constexpr (std::is_void_v<T>) {
		task::spawn(on, std::move(work), [p](std::exception_ptr e) { e ? p->set_exception(e) : p->set_value(); });
	} else {
		task::spawn(on, std::move(work), [p](std::exception_ptr e, std::optional<T> v) {
			e ? p->set_exception(e) : p->set_value(std::move(*v));
		});
	}
	return f;
}

// Runs `work` on `on` and blocks the calling thread until it ends, rethrowing its error.
template <class T> T blocking(task::scheduler_ref on, task::task<T> work) { return spawned(on, std::move(work)).get(); }

std::string bytes(const Fingerprint& f) { return std::string(reinterpret_cast<const char*>(f.data()), f.size()); }

// The root's members the records hold (A10): none before the leader's first record of them.
std::vector<rpc::RootMember> root_of(const sp::view& v) {
	const auto d = v.directory();
	try {
		return decode_cluster_record(d ? d->record.attributes : std::string()).root;
	} catch (const std::runtime_error&) {
		return {};
	}
}

bool in_root(const std::vector<rpc::RootMember>& root, NodeId node) {
	return std::any_of(root.begin(), root.end(), [&](const rpc::RootMember& m) { return m.node == node; });
}

// What a node still holds: its load's groups, and the root's replica while the records name it.
std::uint64_t held(const sp::view& v, const std::vector<rpc::RootMember>& root, NodeId node) {
	const auto l = v.load(node);
	return (l ? l->record.groups : 0) + (in_root(root, node) ? 1 : 0);
}

// The root's pin and name index (docs/mechanisms/root-pin-index.md): strata aliases naming a node by its key's pin
// and by its name without ASCII case. Every node's pin has one, a retired node's too (M6: its identity never comes
// back); only an unretired node's name has one, since a retired node's name is free.
std::string pin_alias(std::string_view pin) { return "p" + std::string(pin); }
std::string name_alias(std::string_view name) {
	std::string out = "n" + std::string(name);
	std::transform(out.begin() + 1, out.end(), out.begin() + 1, [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return out;
}

std::vector<std::string> aliases_of(const sp::node_record& n) {
	std::vector<std::string> out;
	if (!n.pin.empty()) {
		out.push_back(pin_alias(n.pin));
	}
	if (n.state != sp::node_state::retired && !n.name.empty()) {
		out.push_back(name_alias(n.name));
	}
	return out;
}

// The alias writes moving node `id`'s record from `before` (none: a new node) to `after`, into `c`; a refusal when
// `after` takes an alias another node holds (a pin, or an unretired node's name) or one past strata's key limit.
std::optional<strata::verdict::outcome> index_into(const sp::view& v, NodeId id, const sp::node_record* before, const sp::node_record& after,
												   sp::command& c) {
	const auto old = before ? aliases_of(*before) : std::vector<std::string>{};
	const auto now = aliases_of(after);
	const auto in = [](const std::vector<std::string>& set, const std::string& a) { return std::find(set.begin(), set.end(), a) != set.end(); };
	for (const auto& a : now) {
		if (a.size() > sp::max_alias) {
			return strata::verdict::invalid;
		}
		const auto cur = v.alias(a);
		if (cur && cur->record.node != id) {
			return strata::verdict::version_conflict;
		}
		if (!cur) {
			c.writes.push_back({sp::write::put, sp::alias_key(a), 0, sp::encode(sp::alias_record{id})});
		}
	}
	for (const auto& a : old) {
		if (in(now, a)) {
			continue;
		}
		if (const auto cur = v.alias(a); cur && cur->record.node == id) {
			c.writes.push_back({sp::write::erase, sp::alias_key(a), cur->version, {}});
		}
	}
	return std::nullopt;
}

// Node `id`'s record written as `n` over `cur` (none: a new node, with its load record) into `c`, with the directory
// `dr` its change rewrites and the aliases it holds; a refusal as index_into's.
std::optional<strata::verdict::outcome> node_into(const sp::view& v, NodeId id, const std::optional<sp::versioned<sp::node_record>>& cur,
												  sp::node_record n, const sp::directory_record& dr, sp::command& c) {
	const auto d = v.directory();
	n.directory_version = (d ? d->version : 0) + 1;
	if (auto why = index_into(v, id, cur ? &cur->record : nullptr, n, c)) {
		return why;
	}
	c.writes.push_back({sp::write::put, sp::directory_key(), d ? d->version : 0, sp::encode(dr)});
	c.writes.push_back({sp::write::put, sp::node_key(id), cur ? cur->version : 0, sp::encode(n)});
	if (!cur) {
		c.writes.push_back({sp::write::put, sp::load_key(id), 0, sp::encode(sp::load_record{})});
	}
	return std::nullopt;
}

sg::prepared refusal(strata::verdict::outcome why) {
	strata::verdict verdict;
	verdict.result = why;
	return sg::prepared{{}, false, verdict};
}

} // namespace

RootSnapshot collect(const sp::view& v) {
	RootSnapshot s;
	if (const auto d = v.directory()) {
		s.version = d->version;
		try {
			const auto r = decode_cluster_record(d->record.attributes);
			s.ca = {r.bundle(), r.ca_generation, r.step()};
		} catch (const std::runtime_error&) {
			// Served without CAs: the record's own readers (a join, a mint) refuse it by name.
		}
	}
	s.root = root_of(v);
	v.scan(sp::nodes_begin(), sp::nodes_end(), [&](std::string_view key, std::uint64_t, std::string_view value) {
		const auto n = sp::decode_node(value);
		if (n.state == sp::node_state::retired) {
			s.retired.push_back(*sp::node_of(key));
			return;
		}
		s.members.push_back({*sp::node_of(key), n.addresses.empty() ? std::string() : n.addresses[0], n.pin, 0, n.name});
		if (n.state == sp::node_state::leaving) {
			s.leaving[s.members.back().node] = held(v, s.root, s.members.back().node);
		}
		if (!n.attributes.empty()) {
			const auto a = decode_admission(n.attributes);
			s.admissions[s.members.back().node] = a;
			s.members.back().boot = a.boot;
		}
	});
	return s;
}

// The command recording `node` (M1's Node record): a new id at its own number, the directory's
// counter moved past it; a known one updated in place. A retired node is refused, an unchanged one
// skipped, and a pin or name another node holds refused (the index holds one node per alias).
sg::prepared prepare_record(const sp::view& v, NodeId node, const Root::Record& r) {
	sp::node_record n;
	n.name = r.name;
	n.addresses = {r.peer};  // strata refuses an empty address: a node without HTTP lists its peer alone
	if (!r.http.empty()) {
		n.addresses.push_back(r.http);
	}
	n.pin = bytes(r.pin);
	const auto cur = v.node(node);
	if (cur) {
		if (cur->record.state == sp::node_state::retired) {
			return refusal(strata::verdict::version_conflict);
		}
		n.state = cur->record.state;
		n.attributes = cur->record.attributes;
		n.directory_version = cur->record.directory_version;
		if (n == cur->record) {
			return refusal(strata::verdict::skipped);
		}
	}
	const auto d = v.directory();
	sp::directory_record dr = d ? d->record : sp::directory_record{};
	if (!cur) {
		dr.next_node = std::max<sp::node_id>(dr.next_node, node + 1);
	}
	sp::command c;
	if (const auto why = node_into(v, node, cur, std::move(n), dr, c)) {
		return refusal(*why);  // its new pin or name is another node's
	}
	return {sp::encode(c), true, std::nullopt};
}

// The command admitting a joiner (M4): a node holding the key's pin answers itself and spends no
// use; otherwise the token is checked and spent and the key takes the directory's next id.
// `decided` hears the node, or the refusal's name.
sg::prepared prepare_admit(const sp::view& v, const RootRecords::Join& join, std::int64_t now, RootRecords::Admission& decided) {
	decided = {};
	const auto refuse = [](strata::verdict::outcome why) {
		strata::verdict verdict;
		verdict.result = why;
		return sg::prepared{{}, false, verdict};
	};
	const auto pin = bytes(join.key);
	if (const auto a = v.alias(pin_alias(pin))) {
		const auto n = v.node(a->record.node);
		if (!n || n->record.pin != pin) {
			throw sp::corrupt_record("cluster: a pin alias not its node's");
		}
		if (n->record.state == sp::node_state::retired) {
			decided.refusal = "retired";  // M6: a retired identity never comes back, as itself or as a new node
			return refuse(strata::verdict::version_conflict);
		}
		decided.node = a->record.node;
		return refuse(strata::verdict::skipped);
	}
	// A node's name is its own in the cluster, without case; a retired node's is free.
	const bool taken = !join.name.empty() && v.alias(name_alias(join.name)).has_value();
	const auto d = v.directory();
	sp::directory_record dr = d ? d->record : sp::directory_record{};
	auto record = decode_cluster_record(dr.attributes);
	const auto checked = check_token(record, join.secret, now);
	if (checked.verdict != TokenVerdict::ok) {
		decided.refusal = name(checked.verdict);
		return refuse(strata::verdict::version_conflict);
	}
	if (taken) {
		decided.refusal = std::string(join_name_taken);
		return refuse(strata::verdict::version_conflict);
	}
	spend_token(record, checked.id, now);
	const sp::node_id id = std::max<sp::node_id>(dr.next_node, 2);  // node 1 is the founder's
	dr.next_node = id + 1;
	dr.attributes = encode(record);
	sp::node_record n;
	n.name = join.name;
	n.pin = pin;
	sp::command c;
	if (node_into(v, id, std::nullopt, std::move(n), dr, c)) {
		decided.refusal = "name: longer than " + std::to_string(sp::max_alias - 1) + " bytes";  // its pin and name are free
		return refuse(strata::verdict::invalid);
	}
	decided.node = id;
	return {sp::encode(c), true, std::nullopt};
}

namespace {

// The command replacing the cluster record with `change`'s result; `change` false refuses.
template <class Change> sg::prepared prepare_cluster(const sp::view& v, Change change) {
	const auto d = v.directory();
	sp::directory_record dr = d ? d->record : sp::directory_record{};
	auto record = decode_cluster_record(dr.attributes);
	if (!change(record)) {
		strata::verdict verdict;
		verdict.result = strata::verdict::skipped;
		return sg::prepared{{}, false, verdict};
	}
	dr.attributes = encode(record);
	sp::command c;
	c.writes.push_back({sp::write::put, sp::directory_key(), d ? d->version : 0, sp::encode(dr)});
	return {sp::encode(c), true, std::nullopt};
}

using Departure = rpc::DepartureAnswer;
using DepartureState = Departure::State;

sg::prepared skip() {
	strata::verdict verdict;
	verdict.result = strata::verdict::skipped;
	return sg::prepared{{}, false, verdict};
}

Departure refused(std::string why) {
	return {DepartureState::refused, 0, std::move(why)};
}

Departure leaving_state(const sp::view& v, NodeId node) {
	const auto g = held(v, root_of(v), node);
	return {g ? DepartureState::leaving : DepartureState::drained, g, {}};
}

// The active nodes outside `node` and `down`: what would remain to hold the root and the indexes.
std::size_t usable_without(const sp::view& v, NodeId node, const std::set<NodeId>& down) {
	std::size_t usable = 0;
	for (const auto& c : v.active()) {
		usable += c.node != node && !down.count(c.node);
	}
	return usable;
}

// `node`'s record as `state`, or why not: absent or retired already.
std::optional<sp::node_record> record_of(const sp::view& v, NodeId node, Departure& decided) {
	const auto cur = v.node(node);
	if (!cur) {
		decided = refused("unknown: no node " + std::to_string(node));
		return std::nullopt;
	}
	if (cur->record.state == sp::node_state::retired) {
		decided = {DepartureState::retired, 0, {}};
		return std::nullopt;
	}
	return cur->record;
}

// Each node's change of groups and leaderships, as strata's delete_namespace counts them.
using LoadDelta = std::map<NodeId, std::pair<std::int64_t, std::int64_t>>;

// The record at `key`, read at `version`, erased in `c`; its members' loads counted into `delta`.
void erase_into(std::string key, std::uint64_t version, const sp::namespace_record& record, LoadDelta& delta, sp::command& c) {
	c.writes.push_back({sp::write::erase, std::move(key), version, {}});
	for (const auto& shard : record.shards) {
		for (std::size_t i = 0; i < shard.members.size(); ++i) {
			auto& d = delta[shard.members[i].node];
			--d.first;
			d.second -= i == 0;
		}
	}
}

// The loads `delta` changes, written once each in `c`.
void loads_into(const sp::view& v, const LoadDelta& delta, sp::command& c) {
	for (const auto& [id, d] : delta) {
		if (d.first == 0 && d.second == 0) {
			continue;
		}
		const auto l = v.load(id);
		if (!l) {
			throw sp::corrupt_record("cluster: a member without a load record");
		}
		auto r = l->record;
		r.groups = std::uint64_t(std::int64_t(r.groups) + d.first);
		r.leaders = std::uint64_t(std::int64_t(r.leaders) + d.second);
		c.writes.push_back({sp::write::put, sp::load_key(id), l->version, sp::encode(r)});
	}
}

// The erase of `path`'s tombstone at the stamp its last holder read (the delete's erase): refused at any other stamp.
sg::prepared prepare_erase_at(const sp::view& v, const std::string& path, sp::namespace_stamp read) {
	const auto cur = v.namespace_at(path);
	if (!cur || cur->record.shards.empty() || cur->stamp() != read || !cluster::tombstoned(cur->record.attributes)) {
		strata::verdict verdict;
		verdict.result = strata::verdict::version_conflict;
		verdict.current_version = cur ? cur->version : 0;
		return sg::prepared{{}, false, verdict};
	}
	sp::command c;
	LoadDelta delta;
	erase_into(sp::namespace_key(path), cur->version, cur->record, delta, c);
	loads_into(v, delta, c);
	return {sp::encode(c), false, std::nullopt};  // the caller's condition, as replace_attributes
}

// `node` retired in one command with its acks: every tombstone naming it names it no more, and each it empties is
// erased, so a removed holder never keeps a path deleted (R5).
sg::prepared prepare_retired(const sp::view& v, NodeId node, sp::node_record n, Departure& decided) {
	n.state = sp::node_state::retired;
	decided = {DepartureState::retired, 0, {}};
	const auto cur = v.node(node);
	if (!cur) {
		return sp::update_node(v, node, std::move(n));  // refused there
	}
	const auto d = v.directory();
	sp::command c;
	if (const auto why = node_into(v, node, cur, std::move(n), d ? d->record : sp::directory_record{}, c)) {
		return refusal(*why);  // never: retiring only drops its name's alias
	}
	LoadDelta delta;
	v.scan(sp::namespaces_begin(), sp::namespaces_end(), [&](std::string_view key, std::uint64_t version, std::string_view value) {
		sp::namespace_record record;
		try {
			record = sp::decode_namespace(value);
		} catch (const sp::corrupt_record&) {
			return;
		}
		auto holders = cluster::tombstone_holders(record.attributes);
		const auto it = holders ? std::find(holders->begin(), holders->end(), node) : std::vector<std::uint64_t>::iterator{};
		if (!holders || it == holders->end()) {
			return;
		}
		holders->erase(it);
		if (holders->empty()) {
			erase_into(std::string(key), version, record, delta, c);
		} else {
			record.attributes = cluster::tombstone(std::move(*holders));
			c.writes.push_back({sp::write::put, std::string(key), version, sp::encode(record)});
		}
	});
	loads_into(v, delta, c);
	return {sp::encode(c), true, std::nullopt};
}

} // namespace

// M6's check and mark, one command over the view with the pending commands, so two leaves see
// each other: the rest must hold the root and every index's rf, counting only active nodes outside
// `down`.
sg::prepared prepare_leave(const sp::view& v, NodeId node, const std::set<NodeId>& down, Departure& decided) {
	auto n = record_of(v, node, decided);
	if (!n) {
		return skip();
	}
	if (n->state == sp::node_state::leaving) {
		decided = leaving_state(v, node);
		return skip();
	}
	const auto usable = usable_without(v, node, down);
	if (!usable) {
		decided = refused("root: node " + std::to_string(node) + " is a cluster of one and holds the root group's only replica");
		return skip();
	}
	std::string short_of;
	v.scan(sp::namespaces_begin(), sp::namespaces_end(), [&](std::string_view key, std::uint64_t, std::string_view value) {
		const auto ns = sp::decode_namespace(value);
		if (ns.rf > usable) {
			short_of += (short_of.empty() ? "" : ", ") + sp::path_of(key).value_or("?") + " (" + std::to_string(ns.rf) + " copies)";
		}
	});
	if (!short_of.empty()) {
		decided = refused("number_of_replicas: " + short_of + " need more nodes than the " + std::to_string(usable) + " that would remain");
		return skip();
	}
	decided = leaving_state(v, node);
	return (sp::drain)(v, node);
}

sg::prepared prepare_retire(const sp::view& v, NodeId node, Departure& decided) {
	auto n = record_of(v, node, decided);
	if (!n) {
		return skip();
	}
	if (n->state != sp::node_state::leaving) {
		decided = refused("active: node " + std::to_string(node) + " is not leaving");
		return skip();
	}
	if (const auto g = held(v, root_of(v), node)) {
		decided = {DepartureState::leaving, g, {}};  // its groups and any root replica move first
		return skip();
	}
	return prepare_retired(v, node, std::move(*n), decided);
}

sg::prepared prepare_remove(const sp::view& v, NodeId node, bool up, bool force, Departure& decided) {
	auto n = record_of(v, node, decided);
	if (!n) {
		return skip();
	}
	if (!usable_without(v, node, {})) {
		decided = refused("root: node " + std::to_string(node) + " is a cluster of one and holds the root group's only replica");
		return skip();
	}
	if (up && !force) {
		decided = refused("up: node " + std::to_string(node) + " is not down; `node leave` on it drains it, `--force` retires it as it is");
		return skip();
	}
	return prepare_retired(v, node, std::move(*n), decided);
}

void RootChanges::applied(std::uint64_t index, bool command, std::string_view bytes) {
	std::optional<sp::command> c;
	if (command) {
		try {
			c = sp::decode_command(bytes);
		} catch (const sp::corrupt_record&) {
			// strata refuses it at apply: it changed nothing
		}
	}
	std::vector<std::string> paths;
	if (c) {
		for (const auto& w : c->writes) {
			if (auto path = sp::path_of(w.key)) {
				if (view) {
					view->erase(ViewKey{*path});
				}
				paths.push_back(std::move(*path));
			}
		}
	}
	std::lock_guard<std::mutex> hold(mtx_);
	if (last_ == 0 || index != last_ + 1) {
		ring_.clear();
		floor_ = index - 1;
	}
	last_ = index;
	for (auto& path : paths) {
		ring_.emplace_back(index, std::move(path));
	}
	while (ring_.size() > CHANGES) {
		floor_ = ring_.front().first;
		ring_.pop_front();
	}
}

rpc::RootChange RootChanges::since(std::uint64_t known, std::uint64_t epoch) const {
	std::lock_guard<std::mutex> hold(mtx_);
	if (last_ == 0 || known < floor_) {
		return {rpc::RootChange::Whole::floor, {}};
	}
	rpc::RootChange change{rpc::RootChange::Whole::no, {}};
	auto it = std::upper_bound(ring_.begin(), ring_.end(), known, [](std::uint64_t k, const auto& e) { return k < e.first; });
	for (; it != ring_.end() && it->first <= epoch; ++it) {
		if (std::find(change.paths.begin(), change.paths.end(), it->second) != change.paths.end()) {
			continue;
		}
		if (change.paths.size() == PATHS) {
			return {rpc::RootChange::Whole::paths, {}};
		}
		change.paths.push_back(it->second);
	}
	return change;
}

// The root's application, its change ring fed and its records view emptied by path as every entry applies (strata's
// `advance`, at every replica), the whole view by an install's decode.
struct RootApp : sp::root {
	RootChanges* changes = nullptr;
	void advance(state& s, const sg::entry& e) const {
		sp::root::advance(s, e);
		changes->applied(e.index, e.kind == cs::EntryKind::Command, e.command);
	}
	state decode(std::string_view bytes) const {
		auto s = sp::root::decode(bytes);
		if (changes->view) {
			changes->view->clear();
		}
		return s;
	}
};
static_assert(sg::application<RootApp>);

struct RootRecords::Group {
	using group_type = sg::group<RootApp>;
	using index_type = group_type::index_type;

	std::shared_ptr<RecordsView> view;  // outlives the group, whose chore erases from it
	Groups& groups;
	cs::GroupId id;
	sg::loop* loop;
	strata::byte_budget storage{std::uint64_t(1) << 30};
	std::unique_ptr<jn::IO> directory;
	std::optional<index_type> index;
	RootChanges changes;
	RootApp app{{}, &changes};
	std::unique_ptr<group_type> group;
	std::unique_ptr<sg::writer<group_type>> writer;
	std::atomic<bool> closed{false};
	std::atomic<int> inflight{0};
	NodeId self, incarnation;
	cs::Identity cluster;
	task::scheduler_ref chore;
	std::string last_repair;  // on the loop: the last repair step and its outcome, for replica()
	std::atomic<std::uint64_t> scans{0};  // the node-record scans run: each read's collect, each repair's nodes_of

	// The records' index in `root`/records; the journal is the node's Groups'. Incarnation 1 is
	// the founder's, the lone voter of a fixed configuration; any other opens as a joiner.
	Group(Groups& groups_, cs::GroupId id_, const std::filesystem::path& root, NodeId self_, NodeId incarnation_, cs::Identity cluster_,
		  std::shared_ptr<RecordsView> view_)
		: view(std::move(view_)), groups(groups_), id(id_), loop(&groups_.loop_of(id)), self(self_), incarnation(incarnation_), cluster(cluster_),
		  chore(groups_.chore()) {
		changes.view = view.get();
		std::filesystem::create_directories(root / "records");
		group_type::config c;
		c.id = id;
		c.options.configuration.local = incarnation;
		if (incarnation == 1) {
			c.options.configuration.voters = {1};
		}
		c.options.configuration.cluster = cluster;
		c.options.configuration.configuration[0] = 'R';
		c.options.admission = jn::AdmissionLimits{{1ull << 30, 1u << 20}, {1u << 20, 16}, {96ull << 20, 64}, 64, 3};
		c.options.limits.command_bytes = ROOT_COMMAND.bytes;
		c.options.limits.rpc_bytes = 128 * 1024;
		c.options.limits.log_bytes = 16u << 20;
		c.options.limits.log_entries = 4096;
		c.options.timing = cs::Timing{50, 150, 250, 500};  // one group per cluster: heartbeat 50 ms, election 250-500 ms, the default install flight
		// A learner behind the log's base (a close or the log bound cut it) installs the leader's
		// checkpoint (strata's group-install): its image is strata's bundle, 1 MiB at most.
		c.options.snapshots = cs::SnapshotLimits{1, 1u << 20, 2};
		c.identity = jn::Identity{'X', 'R', 'O', 'O', 'T'};
		directory = std::make_unique<jn::PosixIO>((root / "records").string(), jn::PosixIOOptions{jn::FlushMode::full});
		index_type::options o;
		o.keyed = true;
		o.storage = &storage;
		index.emplace(group_type::open_index(*directory, o, c.identity));
		group = std::make_unique<group_type>(*loop, std::move(c), *directory, *index, app, chore);
		writer = std::make_unique<sg::writer<group_type>>(*group);
	}

	~Group() {
		writer.reset();
		group.reset();
		index.reset();
		directory.reset();
	}

	// What every root member agrees on: the transport's group-open exchange checks it.
	ct::GroupOpen open_frame() const {
		ct::GroupOpen o;
		o.cluster = cluster;
		o.group.fill('R');
		o.epoch.fill('E');
		return o;
	}

	// Opens the group, then the transport carries its frames and serves its installs.
	task::task<void> open() {
		co_await group->open();
		co_await task::schedule_on{loop->scheduler()};
		auto* g = group.get();
		groups.store(id, incarnation, open_frame(), [g](std::string_view name) { return g->serve(name); });
	}

	// It closes at a checkpoint, then the transport stops carrying it; `erase` then deletes its
	// journal rows, so another incarnation can open here later. A closing group never waits on a
	// peer: a checkpoint refused behind a learner's install flight (Busy) closes the row uncovered,
	// and the reopen replays the log.
	task::task<void> close(bool erase = false) {
		co_await task::schedule_on{loop->scheduler()};
		std::exception_ptr failed;
		try {
			co_await group->close();
		} catch (...) {
			failed = std::current_exception();
		}
		co_await task::schedule_on{loop->scheduler()};
		groups.forget(id);
		if (erase) {
			groups.erase(id);
		}
		if (failed) {
			std::rethrow_exception(failed);
		}
	}

	// Whether this replica is the lone voter: it elects itself, with nobody to hear from.
	task::task<bool> alone() {
		co_await task::schedule_on{loop->scheduler()};
		const auto state = loop->driver().state(id);
		co_return state && cs::voter_count(state->membership) == 1 && cs::find_member(state->membership, incarnation) &&
			cs::voting(cs::find_member(state->membership, incarnation)->role);
	}

	// The loop's stop, which ends this group's reads no request waits on.
	task::cancel_token stopping() const { return groups.stopping(id); }

	// A held read (RootRecords::held_read, a test's), then `read_applied` by `token`.
	template <class F> task::task<std::invoke_result_t<F&, index_type&>> read_by(F fn, task::cancel_token token) {
		if (const auto held = held_read.get()) {
			co_await (*held)(token);
		}
		co_return co_await group->read_applied(std::move(fn), std::move(token));
	}

	// The leader the root's Driver knows, by node, and at the leader its records once applied, read by `token`.
	task::task<RootSnapshot> read(task::cancel_token token, bool local = false) {
		co_await task::schedule_on{loop->scheduler()};
		RootSnapshot s;
		const auto state = loop->driver().state(id);
		if (!state) {
			co_return s;
		}
		if (state->role == cs::Role::Leader) {
			s.leader = self;
		} else if (const auto* m = state->leader ? cs::find_member(state->membership, state->leader) : nullptr) {
			s.leader = m->node;  // the leader's incarnation, as the node its membership names
		}
		for (const auto& m : state->membership.members) {
			if (m.node && m.node != self) {
				s.peers.push_back(m.node);
			}
		}
		if (s.leader == self) {
			for (const auto peer : group->installs_needed()) {
				if (const auto* m = cs::find_member(state->membership, peer)) {
					s.installing.push_back(m->node);
				}
			}
		}
		if (local && s.leader != self && group->applied() >= state->committed) {
			// Asked for, and everything this replica knows committed applied: its own copy, read on
			// the chore between two entries, answers cold checks (M7).
			auto peers = std::move(s.peers);
			try {
				co_await task::schedule_on{chore};
				++scans;
				s = collect(sp::view(*index));
				s.local = true;
			} catch (const std::exception&) {
				s = {};
			}
			co_await task::schedule_on{loop->scheduler()};
			s.leader = state->role == cs::Role::Leader ? self : 0;
			s.peers = std::move(peers);
			co_return s;
		}
		if (s.leader != self) {
			co_return s;
		}
		try {
			auto records = co_await read_by([this](index_type& ix) {
				++scans;
				return collect(sp::view(ix));
			}, std::move(token));
			records.leader = s.leader;
			records.epoch = group->applied();
			records.peers = std::move(s.peers);
			records.installing = std::move(s.installing);
			s = std::move(records);
		} catch (const std::exception&) {
			s.leader = 0;  // not ready to answer from its records yet
		}
		co_return s;
	}

	// unplaced: refused before it was proposed (this replica does not lead, or is not ready), so nothing of it can
	// commit; failed: anything else that did not apply, its outcome unknown once it was proposed.
	enum class Outcome { applied, skipped, refused, failed, unplaced };

	// Proposes the command `prepare` makes from the records at this leader; a full log is cut by a
	// checkpoint and the command prepared once more. Unplaced is answered failed unless `apart`.
	template <class Prepare> task::task<Outcome> submit(Prepare prepare, bool apart = false) {
		const auto unplaced = apart ? Outcome::unplaced : Outcome::failed;
		co_await task::schedule_on{loop->scheduler()};
		for (int attempt = 0;; ++attempt) {
			try {
				const auto sub = co_await writer->submit(
					[&](index_type& ix, const std::vector<std::string>& pending) { return prepare(sp::view(ix, pending)); },
					[](unsigned placements) -> task::task<sg::submitted> {
						co_return sg::submitted{sg::next_step::unavailable, std::nullopt, std::nullopt, placements, false};
					});
				if (sub.refused) {
					co_return sub.refused->result == strata::verdict::skipped ? Outcome::skipped : Outcome::refused;
				}
				const bool accepted = sub.reply && sub.reply->applied && sub.reply->applied->result == strata::verdict::accepted;
				const auto p = placed(sub.placements, sub.reply.has_value(), accepted);
				co_return p == Placed::applied ? Outcome::applied : p == Placed::unplaced ? unplaced : Outcome::failed;
			} catch (const cs::rejected& e) {
				if (e.reason != cs::RejectReason::LogFull || attempt != 0) {
					co_return unplaced;  // Core's refusal of a read or a propose: nothing placed
				}
			}
			co_await group->checkpoint();  // the log is full: a checkpoint cuts it
		}
	}

	// Records `node` at this leader: the directory's version once applied, or nullopt.
	task::task<std::optional<std::uint64_t>> record(NodeId node, Root::Record r) {
		const auto o = co_await submit([&](const sp::view& v) { return prepare_record(v, node, r); });
		if (o != Outcome::applied && o != Outcome::skipped) {
			co_return std::nullopt;
		}
		co_return (co_await read(stopping())).version;   // a node's record: no request waits on it
	}

	// Reads the applied records at this leader by `token`; nullopt when it does not lead, cannot answer yet, or the
	// token ended the read.
	template <class F> task::task<std::optional<std::invoke_result_t<F&, const sp::view&>>> applied(F fn, task::cancel_token token) {
		co_await task::schedule_on{loop->scheduler()};
		const auto state = loop->driver().state(id);
		if (!state || state->role != cs::Role::Leader) {
			co_return std::nullopt;
		}
		try {
			co_return co_await read_by([&](index_type& ix) { return fn(sp::view(ix)); }, std::move(token));
		} catch (const std::exception&) {
			co_return std::nullopt;
		}
	}

	// As applied, ended at `until` (its asker's deadline) or by the loop's stop.
	template <class F> task::task<std::optional<std::invoke_result_t<F&, const sp::view&>>> applied_until(F fn, Clock::time_point until) {
		task::deadline<task::asio_scheduler> expiry(groups.scheduler_of(id), until, stopping());
		co_return co_await applied(std::move(fn), expiry.token());
	}

	// Reads this replica's own applied records on the chore, between two entries, whatever its role: past every write
	// it applied and every refusal it prepared, so a write's answer reads them once the lead moved; nullopt when it
	// cannot read.
	template <class F> task::task<std::optional<std::invoke_result_t<F&, const sp::view&>>> own(F fn) {
		std::optional<std::invoke_result_t<F&, const sp::view&>> out;
		try {
			co_await task::schedule_on{chore};
			out.emplace(fn(sp::view(*index)));
		} catch (const std::exception&) {
		}
		co_await task::schedule_on{loop->scheduler()};
		co_return out;
	}

	// The record and the applied index it is read at, in one read, at this leader by `until` or, `here`, in this
	// replica's own records: a path no record can have is unknown.
	task::task<RootRead> index_at(std::string path, Clock::time_point until, bool here = false) {
		if (!sp::valid_path(path)) {
			co_return RootRead{};
		}
		const auto at = [&](const sp::view& v) { return std::pair(v.namespace_at(path), group->applied()); };
		auto r = here ? co_await own(at) : co_await applied_until(at, until);
		if (!r) {
			co_return RootRead{};
		}
		if (!r->first) {
			co_return RootRead{RootRead::Outcome::absent, r->second, std::nullopt};
		}
		co_return RootRead{RootRead::Outcome::present, r->second, std::move(r->first->record), r->first->version};
	}

	// An index placed when first created; an existing one answers its record.
	task::task<CreateAnswer> create_index(std::string path, std::size_t shards, std::uint32_t rf) {
		if (!sp::valid_path(path)) {
			co_return CreateAnswer{};
		}
		bool exists = false;  // the last prepare refused it as existing, this leader's writes in flight included
		const auto o = co_await submit([&](const sp::view& v) {
			auto p = sp::create_namespace(v, path, shards, rf, ROOT_COMMAND);
			exists = p.refused && p.refused->result == strata::verdict::version_conflict;
			return p;
		}, true);
		if (o == Outcome::failed || o == Outcome::unplaced) {
			co_return CreateAnswer{std::nullopt, o == Outcome::unplaced};
		}
		// Decided here: this replica's own records hold it. Refused (it exists, or no active node: no record) placed
		// nothing, so one it cannot read, or whose record is a create in flight not applied yet, is asked again.
		const auto read = co_await index_at(std::move(path), Clock::time_point{}, true);
		if (read.outcome == RootRead::Outcome::unknown || (!read.record && exists && o != Outcome::applied)) {
			co_return CreateAnswer{std::nullopt, o != Outcome::applied};
		}
		auto r = read.record;
		if (r && cluster::tombstoned(r->attributes)) {
			co_return CreateAnswer{};  // its delete still drops its replicas: no create until it is gone
		}
		co_return CreateAnswer{std::move(r)};
	}

	// The index paths under `prefix`, sorted, the first `limit`; nullopt when unread (an unread root lists nothing).
	task::task<std::optional<std::vector<std::string>>> paths(std::string prefix, std::size_t limit, Clock::time_point until) {
		// Keys store each `/` as byte 0, so a path prefix is a key prefix.
		std::string from = sp::namespaces_begin() + prefix, to;
		std::replace(from.begin() + 1, from.end(), '/', '\0');
		if (prefix.empty()) {
			to = sp::namespaces_end();
		} else {
			to = from;
			while (static_cast<unsigned char>(to.back()) == 0xff) {
				to.pop_back();
			}
			to.back() = static_cast<char>(static_cast<unsigned char>(to.back()) + 1);
		}
		auto found = co_await applied_until([&](const sp::view& v) {
			std::vector<std::string> out;
			v.scan(from, to, [&](std::string_view key, std::uint64_t, std::string_view value) {
				if (auto p = sp::path_of(key); p && !deleted(value)) {
					out.push_back(std::move(*p));
				}
			});
			return out;
		}, until);
		if (found) {
			std::sort(found->begin(), found->end());
			if (limit != 0 && found->size() > limit) {
				found->resize(limit);
			}
		}
		co_return found;
	}

	// Whether a namespace record's bytes hold a tombstone (a delete dropping its replicas); corrupt bytes are kept.
	static bool deleted(std::string_view value) {
		try {
			return cluster::tombstoned(sp::decode_namespace(value).attributes);
		} catch (const sp::corrupt_record&) {
			return false;
		}
	}

	// The paths whose tombstone names `node` among its holders, sorted.
	task::task<std::optional<std::vector<std::string>>> tombstones(NodeId node, Clock::time_point until) {
		co_return co_await applied_until([&](const sp::view& v) {
			std::vector<std::string> out;
			v.scan(sp::namespaces_begin(), sp::namespaces_end(), [&](std::string_view key, std::uint64_t, std::string_view value) {
				std::optional<std::vector<std::uint64_t>> holders;
				try {
					holders = cluster::tombstone_holders(sp::decode_namespace(value).attributes);
				} catch (const sp::corrupt_record&) {
				}
				if (holders && std::find(holders->begin(), holders->end(), node) != holders->end()) {
					if (auto p = sp::path_of(key)) {
						out.push_back(std::move(*p));
					}
				}
			});
			std::sort(out.begin(), out.end());
			return out;
		}, until);
	}

	task::task<bool> replace_index(std::string path, sp::namespace_record next) {
		co_return co_await submit([&](const sp::view& v) { return sp::replace_namespace(v, path, next); }) == Outcome::applied;
	}

	task::task<AttributesAnswer> replace_attributes(std::string path, sp::namespace_stamp read, std::string attributes,
													Clock::time_point until) {
		if (!sp::valid_path(path)) {
			co_return AttributesAnswer{};
		}
		// Refused at prepare, or at apply (the caller's condition, `proposal(c, false)`): either is a conflict once the
		// record is read at another stamp.
		// A tombstone with no holders is never stored: its replace is the record's erase, at the same stamp.
		const bool erase = attributes == cluster::tombstone({});
		const auto o = co_await submit([&](const sp::view& v) {
			return erase ? prepare_erase_at(v, path, read) : sp::replace_attributes(v, path, read, attributes);
		}, true);
		if (o == Outcome::unplaced) {
			co_return AttributesAnswer{AttributesAnswer::Outcome::unplaced, {}};
		}
		// Applied or refused here: this replica's own records hold the outcome. A failed one is read at the leader.
		const bool decided = o != Outcome::failed;
		auto current = co_await index_at(std::move(path), until, decided);
		const bool known = current.outcome != RootRead::Outcome::unknown;
		if (known && o == Outcome::applied) {
			co_return AttributesAnswer{AttributesAnswer::Outcome::applied, std::move(current)};
		}
		const bool moved = known && (!current.record || current.version != read.version || current.record->shards.empty() ||
									 current.record->shards.front().group != read.group);
		if (moved) {
			co_return AttributesAnswer{AttributesAnswer::Outcome::conflict, std::move(current)};
		}
		// Not read, or still at the caller's stamp: a refusal placed nothing (it rests on a write of this leader not
		// applied yet), so it is asked again; a failed one is unknown.
		co_return decided && o != Outcome::applied ? AttributesAnswer{AttributesAnswer::Outcome::unplaced, {}} : AttributesAnswer{};
	}

	// strata's drain only prepares the command that marks the node leaving: nothing waits in it.
	task::task<bool> set_leaving(NodeId node) {
		co_return co_await submit([&](const sp::view& v) { return (sp::drain)(v, node); }) == Outcome::applied;
	}

	// One M6 command: what `prepare` decided, or unavailable when nothing committed.
	template <class Prepare> task::task<Departure> depart(Prepare prepare) {
		Departure decided = refused("unavailable: the root did not decide");
		const auto o = co_await submit([&](const sp::view& v) { return prepare(v, decided); });
		if (o == Outcome::failed) {
			co_return refused("unavailable: the root did not commit it");
		}
		co_return decided;
	}

	// The cluster record at this leader, read by `until` (its caller's) or the loop's stop.
	task::task<std::optional<ClusterRecord>> cluster_record(Clock::time_point until) {
		co_return co_await applied_until([](const sp::view& v) {
			const auto d = v.directory();
			return decode_cluster_record(d ? d->record.attributes : std::string());
		}, until);
	}

	// Writes `r` when the root holds no CA yet; true once the record holds `r`'s CA, written now or
	// held already.
	task::task<bool> found(ClusterRecord r) {
		bool held = false;
		const auto o = co_await submit([&](const sp::view& v) {
			return prepare_cluster(v, [&](ClusterRecord& cur) {
				if (!cur.cas.empty()) {
					held = !r.cas.empty() && std::any_of(cur.cas.begin(), cur.cas.end(), [&](const CaEntry& c) {
						return c.certificate == r.cas[0].certificate;
					});
					return false;
				}
				cur.name = r.name;
				cur.cas = r.cas;
				cur.ca_generation = r.ca_generation;
				cur.ca_since = r.ca_since;
				return true;
			});
		});
		co_return o == Outcome::applied || (o == Outcome::skipped && held);
	}

	task::task<std::optional<MintedToken>> mint(std::int64_t now, std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses) {
		std::optional<MintedToken> minted;
		const auto o = co_await submit([&](const sp::view& v) {
			return prepare_cluster(v, [&](ClusterRecord& cur) {
				if (cur.cas.empty() || cur.step() != CaStep::settled) {
					return false;  // nothing to join before founding wrote the CA; none mid-replacement (ca-replace.md D12)
				}
				minted = mint_token(cur, now, ttl, uses);
				return true;
			});
		});
		co_return o == Outcome::applied ? minted : std::nullopt;
	}

	task::task<bool> revoke(std::uint64_t id, std::int64_t now) {
		const auto o = co_await submit([&](const sp::view& v) {
			return prepare_cluster(v, [&](ClusterRecord& cur) { return revoke_token(cur, id, now); });
		});
		co_return o == Outcome::applied;
	}

	// ca-replace.md D1: settled -> trusting with `next` first, both keys, every token revoked.
	task::task<CaCommand> ca_begin(CaEntry next, std::int64_t now) {
		CaCommand out{std::nullopt, "unavailable: the root did not commit it"};
		std::optional<ClusterRecord> after;
		std::string refusal;
		const auto o = co_await submit([&](const sp::view& v) {
			return prepare_cluster(v, [&](ClusterRecord& cur) {
				if (cur.cas.empty()) {
					refusal = "not founded: the root holds no CA";
					return false;
				}
				if (cur.step() != CaStep::settled) {
					refusal = "in progress: generation " + std::to_string(cur.ca_generation) + " " + cluster::name(cur.step());
					return false;
				}
				for (auto& t : cur.tokens)
					if (!t.revoked)
						revoke_token(cur, t.id, now);
				cur.cas.insert(cur.cas.begin(), std::move(next));
				++cur.ca_generation;
				cur.ca_since = now;
				after = cur;
				return true;
			});
		});
		if (o == Outcome::applied)
			out = {after, {}};
		else if (o == Outcome::skipped)
			out.refusal = refusal;
		co_return out;
	}

	// D1: the step after `from` at `generation` (resigning drops the older key, settled the older
	// CA); nullopt when the record is at another generation or step, or nothing committed.
	task::task<std::optional<ClusterRecord>> ca_advance(std::uint64_t generation, CaStep from, std::int64_t now) {
		std::optional<ClusterRecord> after;
		const auto o = co_await submit([&](const sp::view& v) {
			return prepare_cluster(v, [&](ClusterRecord& cur) {
				if (cur.ca_generation != generation || cur.step() != from || from == CaStep::settled)
					return false;
				if (from == CaStep::trusting)
					cur.cas[1].key.clear();
				else
					cur.cas.resize(1);
				cur.ca_since = now;
				after = cur;
				return true;
			});
		});
		co_return o == Outcome::applied ? after : std::nullopt;
	}

	// One of M7's steps for `node`'s `boot` presenting `number`: the answer and the fields it
	// committed; nullopt when it did not commit (a stale answer commits nothing).
	task::task<std::optional<std::pair<AdmitAnswer, AdmissionRecord>>> admit_boot(NodeId node, std::uint64_t boot, std::uint64_t number) {
		std::optional<std::pair<AdmitAnswer, AdmissionRecord>> decided;
		const auto o = co_await submit([&](const sp::view& v) -> sg::prepared {
			const auto cur = v.node(node);
			strata::verdict verdict;
			verdict.result = strata::verdict::skipped;
			if (!cur || cur->record.state == sp::node_state::retired) {
				return {{}, false, verdict};
			}
			auto r = decode_admission(cur->record.attributes);
			std::uint64_t next = r.offered + 1;
			const auto answer = membership::admit(r, next, boot, number);
			decided.emplace(answer, r);
			if (answer.outcome == membership::Admission::stale) {
				return {{}, false, verdict};
			}
			auto n = cur->record;
			n.attributes = encode(r);
			const auto d = v.directory();
			sp::command c;
			if (const auto why = node_into(v, node, cur, std::move(n), d ? d->record : sp::directory_record{}, c)) {
				return refusal(*why);  // never: its pin and name do not change
			}
			return {sp::encode(c), true, std::nullopt};
		});
		if (o == Outcome::failed || (decided && decided->first.outcome != membership::Admission::stale && o != Outcome::applied)) {
			co_return std::nullopt;
		}
		co_return decided;
	}

	// The admission, and whether it applied a write: a renewal (a known pin) writes nothing.
	task::task<std::pair<RootRecords::Admission, bool>> admit(RootRecords::Join join, std::int64_t now) {
		RootRecords::Admission decided;
		const auto o = co_await submit([&](const sp::view& v) { return prepare_admit(v, join, now, decided); });
		if (o == Outcome::failed) {
			co_return std::pair{RootRecords::Admission{0, "unavailable"}, false};
		}
		co_return std::pair{std::move(decided), o == Outcome::applied};
	}

	task::task<std::optional<RootRecords::CopyIssue>> issue_from_copy(RootRecords::Join join, std::int64_t now) {
		co_await task::schedule_on{loop->scheduler()};
		const auto state = loop->driver().state(id);
		const auto* m = state ? cs::find_member(state->membership, incarnation) : nullptr;
		if (!m || !cs::voting(m->role) || (state->role != cs::Role::Leader && state->leader) || group->applied() < state->committed) {
			co_return std::nullopt;
		}
		std::optional<RootRecords::CopyIssue> out;
		try {
			co_await task::schedule_on{chore};  // the copy, read between two entries as the local read does
			const sp::view v(*index);
			RootRecords::CopyIssue c;
			prepare_admit(v, join, now, c.admission);
			const auto d = v.directory();
			c.record = decode_cluster_record(d ? d->record.attributes : std::string());
			out = std::move(c);
		} catch (const std::exception&) {
			out.reset();
		}
		co_await task::schedule_on{loop->scheduler()};
		co_return out;
	}

	task::task<std::optional<RootRecords::Replica>> replica() {
		co_await task::schedule_on{loop->scheduler()};
		const auto state = loop->driver().state(id);
		if (!state) {
			co_return std::nullopt;
		}
		const auto* m = cs::find_member(state->membership, incarnation);
		RootRecords::Replica r{incarnation, group->applied(), m && cs::voting(m->role), state->role == cs::Role::Leader};
		r.committed = state->committed;
		r.last = state->last;
		r.installs = group->installs();
		r.dropped = loop->driver().dropped(id);
		for (const auto& x : state->membership.members) {
			r.members += (r.members.empty() ? "" : " ") + std::to_string(x.incarnation) + ":" + std::to_string(x.node) + ":" +
				(x.role == cs::MemberRole::Voter ? "v" : x.role == cs::MemberRole::Witness ? "w" : "l");
		}
		r.repair = last_repair;
		r.scans = scans.load();
		co_return r;
	}

	// One repair pass at this leader (A10, D5): the members the records hold follow the
	// configuration first; then one step of strata's plan for the root, which no record names.
	task::task<void> repair(sp::liveness l, std::uint64_t now) {
		co_await task::schedule_on{loop->scheduler()};
		const auto state = loop->driver().state(id);
		if (!state || state->role != cs::Role::Leader) {
			co_return;
		}
		std::vector<rpc::RootMember> members;
		for (const auto& m : state->membership.members) {
			members.push_back({m.incarnation, m.node, std::uint8_t(m.role)});
		}
		const sp::report report{state->membership, incarnation, false};
		auto planned = co_await applied([&](const sp::view& v) {   // the repair loop's: no request waits on it
			++scans;
			const auto nodes = sp::nodes_of(v, l, now);
			std::size_t usable = 0;
			for (const auto& [id, n] : nodes) {
				usable += !n.lost;
			}
			return std::pair{root_of(v), sp::plan(nullptr, std::uint32_t(root_voters(usable)), report, nodes)};
		}, stopping());
		if (!planned) {
			co_return;
		}
		if (planned->first != members) {
			last_repair = "record";
			co_await submit([&](const sp::view& v) {
				return prepare_cluster(v, [&](ClusterRecord& cur) {
					cur.root = members;
					return true;
				});
			});
			co_return;
		}
		const auto step = std::move(planned->second);
		co_await task::schedule_on{loop->scheduler()};
		last_repair = step.kind == sp::step::wait ? std::string("wait: ") + step.why : step.kind == sp::step::change ? "change" : step.kind == sp::step::transfer ? "transfer" : "none";
		try {
			if (step.kind == sp::step::change) {
				co_await loop->driver().change_membership(id, step.next);
			} else if (step.kind == sp::step::transfer) {
				co_await loop->driver().transfer_leadership(id, step.target);
			}
		} catch (const cs::rejected& e) {
			last_repair += " rejected " + std::to_string(static_cast<int>(e.reason));  // the next pass plans again
		} catch (const std::exception& e) {
			last_repair += std::string(" failed: ") + e.what();
		}
	}
};

Placed placed(unsigned placements, bool replied, bool accepted) noexcept {
	return replied && accepted ? Placed::applied : placements == 0 && !replied ? Placed::unplaced : Placed::unknown;
}

std::size_t root_voters(std::size_t usable) noexcept {
	return usable < 3 ? 1 : usable < 5 ? 3 : 5;
}

RootRecords::RootRecords(Groups& groups, std::filesystem::path directory, NodeId self, cs::Identity cluster, asio::any_io_executor home,
						 asio::any_io_executor work, std::chrono::milliseconds refresh, cs::GroupId group)
	: groups_(groups), group_id_(group), directory_(std::move(directory)), cluster_(cluster), self_(self), home_(std::move(home)), work_(std::move(work)),
	  every_(refresh), timer_(std::make_unique<asio::steady_timer>(home_)) {}

RootRecords::~RootRecords() {
	try {
		close();
	} catch (const std::exception&) {
	}
}

namespace {

// The incarnation `directory` holds a replica as, or 0 for none.
std::uint64_t saved_incarnation(const std::filesystem::path& directory) {
	std::ifstream in(directory / "incarnation");
	std::uint64_t n = 0;
	if (!(in >> n)) {
		return 0;
	}
	return n;
}

// The replica's directory and its incarnation, durably, before its group is made.
void save_incarnation(const std::filesystem::path& directory, std::uint64_t incarnation) {
	std::filesystem::create_directories(directory);
	jn::PosixIO io(directory, jn::PosixIOOptions{jn::FlushMode::full});
	const auto text = std::to_string(incarnation) + "\n";
	const cjd::IdentityFile file{"incarnation", text, false};
	cjd::publish(io, {&file, 1});  // staged, synced, renamed, the directory synced
}

}  // namespace

void RootRecords::open(bool found) {
	opened_ = true;  // the loops run: close() goes through the home loop from here
	auto incarnation = saved_incarnation(directory_);
	if (!incarnation && found) {
		save_incarnation(directory_, incarnation = 1);
	}
	if (!incarnation) {
		return;  // no replica here: the directory names this node when the root adds it
	}
	group_ = std::make_unique<Group>(groups_, group_id_, directory_, self_, incarnation, cluster_, view_);
	try {
		blocking(group_->loop->scheduler(), group_->open());
	} catch (const sg::group_fenced&) {
		// Records with state and no row for the group: with the root at group 1, the layout before D2.
		group_.reset();
		if (group_id_ == Groups::root_group && groups_.holds(Groups::legacy_root_group)) {
			throw LayoutRefused("cluster: " + directory_.string() + " holds the root group's records at group 1, a layout no release wrote. "
								"Export the data with the build that wrote it (DUMP, or --dump) and restore it into a new, empty "
								"data directory (RESTORE, or --restore)");
		}
		throw;
	} catch (...) {
		group_.reset();  // a failed open tore down (or never began): close() has nothing to close
		throw;
	}
	if (!blocking(group_->loop->scheduler(), group_->alone())) {
		return;  // a replica among others: elected with them once the port serves
	}
	// The lone voter elects itself within its election timeout; its records answer from then.
	for (int i = 0; i != 200; ++i) {
		auto s = blocking(group_->loop->scheduler(), group_->read(group_->stopping()));
		if (s.leader) {
			snapshot_ = std::move(s);  // before start(): the home loop runs no membership step yet
			return;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	}
}

void RootRecords::start() {
	asio::post(home_, [this, alive = alive_] {
		if (*alive) {
			arm();
		}
	});
}

void RootRecords::arm() {
	timer_->expires_after(every_);
	timer_->async_wait([this, alive = alive_](asio::error_code e) {
		if (!e && *alive) {
			refresh();
			arm();
		}
	});
}

void RootRecords::take(RootSnapshot s, bool damaged) {
	const bool led = snapshot_.leader == self_;
	peers_ = s.peers;
	if (s.installing != installing_) {
		installing_ = s.installing;
		if (on_installs) {
			on_installs(installing_);
		}
	}
	copy_.reset();
	if (s.local) {
		copy_ = s.admissions;
	}
	// Records only from this leader's reads, never older than the copy.
	if (s.leader == self_ && s.version >= snapshot_.version) {
		snapshot_ = std::move(s);
	} else {
		snapshot_.leader = s.leader;
	}
	// The view's one role clear: this node gained or lost the lead, or its replica turned damaged (it applies nothing).
	if (led != (snapshot_.leader == self_) || (damaged && !damaged_)) {
		view_->clear();
	}
	damaged_ = damaged;
}

ColdAnswer RootRecords::cold(NodeId node, std::uint64_t number) {
	cold_asked_ = Clock::now();  // the next refreshes read the local copy
	if (!group_ || !copy_) {
		return ColdAnswer::wait;
	}
	const auto it = copy_->find(node);
	return it == copy_->end() ? ColdAnswer::wait : cold_check(it->second, number);
}

void RootRecords::gate() {
	groups_.gate(group_id_);
}

void RootRecords::pass(NodeId node, bool open) {
	groups_.pass(group_id_, node, open);
}

void RootRecords::refresh() {
	if (refreshing_ || !group_ || group_->closed.load()) {
		return;
	}
	refreshing_ = true;
	++group_->inflight;
	auto* g = group_.get();
	const bool local = Clock::now() - cold_asked_ < std::chrono::seconds(2);
	task::spawn(g->loop->scheduler(), g->read(g->stopping(), local), [this, g, alive = alive_](std::exception_ptr, std::optional<RootSnapshot> s) {
		const bool damaged = g->group->damaged();
		asio::post(home_, [this, alive, s = std::move(s), damaged]() mutable {
			if (!*alive) {
				return;
			}
			refreshing_ = false;
			if (s) {
				take(std::move(*s), damaged);
				repair();
			}
		});
		--g->inflight;
	});
}

// At the leader, one pass at a time.
void RootRecords::repair() {
	if (repairing_ || !liveness || !group_ || group_->closed.load() || snapshot_.leader != self_) {
		return;
	}
	repairing_ = true;
	++group_->inflight;
	auto* g = group_.get();
	const auto now = std::uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
	task::spawn(g->loop->scheduler(), g->repair(liveness(), now), [this, g, alive = alive_](std::exception_ptr) {
		asio::post(home_, [this, alive] {
			if (*alive) {
				repairing_ = false;
			}
		});
		--g->inflight;
	});
}

std::optional<RootRecords::Replica> RootRecords::replica() {
	std::promise<std::optional<Replica>> p;
	auto f = p.get_future();
	asio::post(home_, [this, &p] {
		if (!group_ || group_->closed.load()) {
			p.set_value(std::nullopt);
			return;
		}
		auto* g = group_.get();
		++g->inflight;
		task::spawn(g->loop->scheduler(), g->replica(), [g, &p](std::exception_ptr e, std::optional<std::optional<Replica>> r) {
			p.set_value(e || !r ? std::nullopt : *r);
			--g->inflight;
		});
	});
	return f.get();
}

rpc::RootChange RootRecords::changes(std::uint64_t known, std::uint64_t epoch) const {
	if (!group_ || group_->closed.load()) {
		return {};
	}
	return group_->changes.since(known, epoch);
}

void RootRecords::named(std::vector<rpc::RootMember> root) {
	named_ = std::move(root);
	changed();
}

// On the home loop: the replica follows the last list named() heard, one join or drop at a time.
void RootRecords::changed() {
	if (changing_.load() || closed_.load() || named_.empty()) {
		return;  // an empty list is a root that recorded none yet: nothing to follow
	}
	const auto mine = std::find_if(named_.begin(), named_.end(), [&](const rpc::RootMember& m) { return m.node == self_; });
	if (mine != named_.end() && !group_) {
		join(mine->incarnation);
	} else if (group_ && (mine == named_.end() || mine->incarnation != group_->incarnation)) {
		drop();
	}
}

// Off the loops: the replica's directory and incarnation saved, its group opened as a joiner;
// the leader's frames catch it up, or its bundle installs it.
void RootRecords::join(std::uint64_t incarnation) {
	changing_ = true;
	asio::post(work_, [this, alive = alive_, incarnation] {
		std::unique_ptr<Group> g;
		try {
			save_incarnation(directory_, incarnation);
			g = std::make_unique<Group>(groups_, group_id_, directory_, self_, incarnation, cluster_, view_);
			blocking(g->loop->scheduler(), g->open());
		} catch (const std::exception&) {
			g.reset();  // tried again at the next list
		}
		// close() waits for this before the home loop stops answering.
		asio::post(home_, [this, alive, g = std::move(g)]() mutable {
			if (!*alive) {
				return;
			}
			group_ = std::move(g);
			changing_ = false;
			refresh();
			changed();
		});
	});
}

// The replica leaves this node: it closes, the transport stops carrying it and its journal rows
// go, then its directory, the incarnation first, so a crash before the end reopens it and drops
// it again.
void RootRecords::drop() {
	changing_ = true;
	std::shared_ptr<Group> g(std::move(group_));
	g->closed = true;
	snapshot_ = RootSnapshot{};
	view_->clear();
	asio::post(work_, [this, alive = alive_, g] {
		while (g->inflight.load()) {
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		try {
			blocking(g->loop->scheduler(), g->close(true));
			g->index->close();
		} catch (const std::exception&) {
		}
		std::error_code ignored;
		std::filesystem::remove(directory_ / "incarnation", ignored);
		std::filesystem::remove_all(directory_, ignored);
		asio::post(home_, [this, alive] {
			if (*alive) {
				changing_ = false;
				changed();
			}
		});
	});
}

void RootRecords::record(NodeId node, Record r, std::function<void(std::optional<std::uint64_t>)> done) {
	run(std::optional<std::uint64_t>{}, [node, r = std::move(r)](Group& g) mutable { return g.record(node, std::move(r)); },
		[this, done = std::move(done)](std::optional<std::uint64_t> version) {
			if (version) {
				refresh();
			}
			done(version);
		});
}

// On the home loop. Answered once there: by the work's completion, or with `fallback` when it fails, the group is
// closed, or close() comes first (pending_).
template <class T, class Work, class Done> void RootRecords::run(T fallback, Work work, Done done) {
	if (!group_ || group_->closed.load()) {
		asio::post(home_, [done = std::move(done), fallback = std::move(fallback)]() mutable { done(std::move(fallback)); });
		return;
	}
	auto answer = std::make_shared<Done>(std::move(done));
	const auto call = ++calls_;
	pending_.emplace(call, [answer, fallback]() mutable { (*answer)(std::move(fallback)); });
	++group_->inflight;
	auto* g = group_.get();
	task::spawn(g->loop->scheduler(), work(*g),
				[this, g, alive = alive_, call, answer, fallback = std::move(fallback)](std::exception_ptr e, std::optional<T> v) mutable {
					T result = e || !v ? std::move(fallback) : std::move(*v);
					asio::post(home_, [this, alive, call, answer, result = std::move(result)]() mutable {
						if (*alive && pending_.erase(call)) {
							(*answer)(std::move(result));
						}
					});
					--g->inflight;
				});
}

// A write's answer refreshes the copy first, so the root epoch keepalives answer moves at once.
void RootRecords::create_index(std::string path, std::size_t shards, std::uint32_t rf, std::function<void(CreateAnswer)> done) {
	run(CreateAnswer{}, [path = std::move(path), shards, rf](Group& g) mutable { return g.create_index(std::move(path), shards, rf); },
		[this, done = std::move(done)](CreateAnswer r) {
			refresh();
			done(std::move(r));
		});
}

void RootRecords::replace_index(std::string path, sp::namespace_record next, std::function<void(bool)> done) {
	run(false, [path = std::move(path), next = std::move(next)](Group& g) mutable { return g.replace_index(std::move(path), std::move(next)); },
		[this, done = std::move(done)](bool ok) {
			refresh();
			done(ok);
		});
}

void RootRecords::replace_attributes(std::string path, sp::namespace_stamp read, std::string attributes, Clock::time_point until,
									 std::function<void(AttributesAnswer)> done) {
	run(AttributesAnswer{},
		[path = std::move(path), read, attributes = std::move(attributes), until](Group& g) mutable {
			return g.replace_attributes(std::move(path), read, std::move(attributes), until);
		},
		[this, done = std::move(done)](AttributesAnswer a) {
			refresh();
			done(std::move(a));
		});
}

void RootRecords::index_at(std::string path, Clock::time_point until, std::function<void(RootRead)> done) {
	run(RootRead{}, [path = std::move(path), until](Group& g) mutable { return g.index_at(std::move(path), until); }, std::move(done));
}

void RootRecords::tombstones(NodeId node, Clock::time_point until, std::function<void(std::optional<std::vector<std::string>>)> done) {
	run(std::optional<std::vector<std::string>>{}, [node, until](Group& g) { return g.tombstones(node, until); }, std::move(done));
}

void RootRecords::paths(std::string prefix, std::size_t limit, Clock::time_point until,
						std::function<void(std::optional<std::vector<std::string>>)> done) {
	run(std::optional<std::vector<std::string>>{}, [prefix = std::move(prefix), limit, until](Group& g) mutable { return g.paths(std::move(prefix), limit, until); },
		std::move(done));
}

void RootRecords::set_leaving(NodeId node, std::function<void(bool)> done) {
	run(false, [node](Group& g) { return g.set_leaving(node); }, [this, done = std::move(done)](bool ok) {
		refresh();
		done(ok);
	});
}

bool RootRecords::close(std::chrono::steady_clock::time_point deadline) {
	if (closed_.exchange(true)) {
		return !left_.load();
	}
	if (!opened_) {
		group_.reset();  // never opened: nothing of it ran on a loop
		view_->clear();
		return true;
	}
	const auto past = [deadline] { return std::chrono::steady_clock::now() >= deadline; };
	const auto in_time = [deadline](auto& f) {
		if (deadline == std::chrono::steady_clock::time_point::max()) {
			f.wait();  // no deadline: no time arithmetic near the clock's end
			return true;
		}
		return f.wait_until(deadline) == std::future_status::ready;
	};
	const auto leave = [this] {
		left_ = true;
		return false;
	};
	while (changing_.load()) {
		if (past()) {
			return leave();  // the join or drop under way keeps its group on the work thread
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));  // a join or drop under way ends first
	}
	// The refresh timer and the replica are the home loop's: they leave it, and no step runs after. The
	// promises are shared: a wait that ends at the deadline leaves them to a step that answers later. The
	// home step hands the group over unowned, so one it hands to a waiter that left stays on its loop.
	auto quiet = std::make_shared<std::promise<Group*>>();
	auto at_home = quiet->get_future();
	asio::post(home_, [this, quiet] {
		*alive_ = false;
		timer_.reset();
		if (group_) {
			group_->closed = true;
		}
		view_->clear();
		auto* g = group_.release();
		for (auto& call : std::exchange(pending_, {})) {
			call.second();  // its fallback: a join's hook among them, which the transport's drain waits on
		}
		quiet->set_value(g);
	});
	if (!in_time(at_home)) {
		return leave();  // the home loop's step takes the group when it runs, and leaves it on its loop
	}
	std::unique_ptr<Group> g(at_home.get());
	if (!g) {
		return true;
	}
	auto done = spawned(g->loop->scheduler(), g->close());
	if (!in_time(done)) {
		static_cast<void>(g.release());  // its close goes on on the loop, which outlives the process; the journal holds what it committed
		return leave();
	}
	try {
		done.get();
	} catch (const std::exception&) {
	}
	while (g->inflight.load()) {
		if (past()) {
			static_cast<void>(g.release());  // a step under way still uses it
			return leave();
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	g->index->close();
	return true;
}

void RootRecords::cluster_record(Clock::time_point until, std::function<void(std::optional<ClusterRecord>)> done) {
	run(std::optional<ClusterRecord>{}, [until](Group& g) { return g.cluster_record(until); }, std::move(done));
}

void RootRecords::found(ClusterRecord r, std::function<void(bool)> done) {
	run(false, [r = std::move(r)](Group& g) mutable { return g.found(std::move(r)); }, [this, done = std::move(done)](bool ok) {
		refresh();
		done(ok);
	});
}

void RootRecords::mint(std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses, std::function<void(std::optional<MintedToken>)> done) {
	run(std::optional<MintedToken>{}, [now = unix_ms(), ttl, uses](Group& g) { return g.mint(now, ttl, uses); }, std::move(done));
}

void RootRecords::revoke(std::uint64_t id, std::function<void(bool)> done) {
	run(false, [now = unix_ms(), id](Group& g) { return g.revoke(id, now); }, std::move(done));
}

void RootRecords::ca_begin(CaEntry next, std::function<void(CaCommand)> done) {
	run(CaCommand{std::nullopt, "unavailable"}, [now = unix_ms(), next = std::move(next)](Group& g) mutable { return g.ca_begin(std::move(next), now); },
		[this, done = std::move(done)](CaCommand c) {
			refresh();
			done(std::move(c));
		});
}

void RootRecords::ca_advance(std::uint64_t generation, CaStep from, std::function<void(std::optional<ClusterRecord>)> done) {
	run(std::optional<ClusterRecord>{}, [now = unix_ms(), generation, from](Group& g) { return g.ca_advance(generation, from, now); },
		[this, done = std::move(done)](std::optional<ClusterRecord> r) {
			refresh();
			done(std::move(r));
		});
}

// Only an admission that applied a write refreshes: a renewal changes no record, so it scans none.
void RootRecords::admit(Join join, std::function<void(Admission)> done) {
	using Admitted = std::pair<Admission, bool>;
	run(Admitted{Admission{0, "unavailable"}, false}, [now = unix_ms(), join = std::move(join)](Group& g) mutable { return g.admit(std::move(join), now); },
		[this, done = std::move(done)](Admitted a) {
			if (a.second) {
				refresh();
			}
			done(std::move(a.first));
		});
}

void RootRecords::issue_from_copy(Join join, std::function<void(std::optional<CopyIssue>)> done) {
	run(std::optional<CopyIssue>{}, [now = unix_ms(), join = std::move(join)](Group& g) mutable { return g.issue_from_copy(std::move(join), now); },
		std::move(done));
}

AdmissionRecord RootRecords::admission(NodeId node) const {
	const auto it = snapshot_.admissions.find(node);
	return it == snapshot_.admissions.end() ? AdmissionRecord{} : it->second;
}

void RootRecords::admit(NodeId node, std::uint64_t boot, std::uint64_t number, std::function<void(std::optional<AdmitAnswer>)> done) {
	using Decided = std::optional<std::pair<AdmitAnswer, AdmissionRecord>>;
	run(Decided{}, [node, boot, number](Group& g) { return g.admit_boot(node, boot, number); },
		[this, node, done = std::move(done)](Decided d) {
			if (!d) {
				done(std::nullopt);
				return;
			}
			if (d->first.outcome != membership::Admission::stale) {
				snapshot_.admissions[node] = d->second;  // before the next read: keepalives check it at once
				refresh();
			}
			done(d->first);
		});
}

void RootRecords::leave(NodeId node, std::set<NodeId> down, std::function<void(Departure)> done) {
	run(refused("unavailable: the root is closed"), [node, down = std::move(down)](Group& g) {
		return g.depart([node, down](const sp::view& v, Departure& d) { return prepare_leave(v, node, down, d); });
	}, [this, node, done = std::move(done)](Departure d) {
		if (d.state == DepartureState::leaving || d.state == DepartureState::drained) {
			snapshot_.leaving[node] = d.groups;  // before the next read: departure() answers it at once
		}
		refresh();
		done(std::move(d));
	});
}

void RootRecords::retire(NodeId node, std::function<void(Departure)> done) {
	run(refused("unavailable: the root is closed"), [node](Group& g) {
		return g.depart([node](const sp::view& v, Departure& d) { return prepare_retire(v, node, d); });
	}, [this, done = std::move(done)](Departure d) {
		refresh();
		done(std::move(d));
	});
}

void RootRecords::remove(NodeId node, bool up, bool force, std::function<void(Departure)> done) {
	run(refused("unavailable: the root is closed"), [node, up, force](Group& g) {
		return g.depart([node, up, force](const sp::view& v, Departure& d) { return prepare_remove(v, node, up, force, d); });
	}, [this, done = std::move(done)](Departure d) {
		refresh();
		done(std::move(d));
	});
}

RootRecords::Departure RootRecords::departure(NodeId node) const {
	if (const auto it = snapshot_.leaving.find(node); it != snapshot_.leaving.end()) {
		return {it->second ? DepartureState::leaving : DepartureState::drained, it->second, {}};
	}
	for (const auto& m : snapshot_.members) {
		if (m.node == node) {
			return {DepartureState::active, 0, {}};
		}
	}
	return {DepartureState::retired, 0, {}};
}

std::int64_t unix_ms() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace cluster::membership
