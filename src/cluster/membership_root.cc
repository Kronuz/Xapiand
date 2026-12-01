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

#include <algorithm>  // for std::max, std::replace, std::sort
#include <future>     // for std::promise
#include <random>     // for std::random_device
#include <type_traits>  // for std::is_void_v
#include <utility>    // for std::move

#include <asio/post.hpp>

#include "completion/posix.h"         // for kronuz::journal::PosixIO
#include "completion/seam.h"          // for kronuz::journal::InlineCompletion
#include "journal/host.h"             // for kronuz::journal::Host
#include "strata/group/group.hh"      // for strata::group::group, strata::group::loop
#include "strata/group/submit.hh"     // for strata::group::writer
#include "strata/placement/repair.hh" // for strata::placement::drain
#include "strata/placement/root.hh"   // for strata::placement::root, view
#include "task.hh"                    // for task::blocking_scheduler

namespace cluster::membership {

namespace cs = kronuz::consensus;
namespace jn = kronuz::journal;
namespace sg = strata::group;
namespace sp = strata::placement;

namespace {

constexpr cs::GroupId root_group = 1;

// A task scheduler driven by a thread of its own until end().
struct Driven {
	task::blocking_scheduler scheduler;
	std::atomic<bool> quit{false};
	std::thread thread;
	void begin() {
		thread = std::thread([this] { scheduler.drive([this] { return quit.load(); }, [] { return true; }); });
	}
	void wake() { scheduler.post_call([](void*) {}, nullptr); }
	void end() {
		quit.store(true);
		wake();
		if (thread.joinable()) {
			thread.join();
		}
	}
	task::scheduler_ref ref() { return task::scheduler_ref::of(scheduler); }
};

// Runs `work` on `on` and blocks the calling thread until it ends, rethrowing its error.
template <class T> T blocking(task::scheduler_ref on, task::task<T> work) {
	std::promise<T> p;
	auto f = p.get_future();
	if constexpr (std::is_void_v<T>) {
		task::spawn(on, std::move(work), [&p](std::exception_ptr e) { e ? p.set_exception(e) : p.set_value(); });
	} else {
		task::spawn(on, std::move(work), [&p](std::exception_ptr e, std::optional<T> v) {
			e ? p.set_exception(e) : p.set_value(std::move(*v));
		});
	}
	return f.get();
}

std::string bytes(const Fingerprint& f) { return std::string(reinterpret_cast<const char*>(f.data()), f.size()); }

RootSnapshot collect(const sp::view& v) {
	RootSnapshot s;
	if (const auto d = v.directory()) {
		s.version = d->version;
	}
	v.scan(sp::nodes_begin(), sp::nodes_end(), [&](std::string_view key, std::uint64_t, std::string_view value) {
		const auto n = sp::decode_node(value);
		if (n.state == sp::node_state::retired) {
			return;
		}
		s.members.push_back({*sp::node_of(key), n.addresses.empty() ? std::string() : n.addresses[0], n.pin});
		if (n.state == sp::node_state::leaving) {
			const auto l = v.load(s.members.back().node);
			s.leaving[s.members.back().node] = l ? l->record.groups : 0;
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
// skipped.
sg::prepared prepare(const sp::view& v, NodeId node, const Root::Record& r) {
	sp::node_record n;
	n.name = r.name;
	n.addresses = {r.peer};  // strata refuses an empty address: a node without HTTP lists its peer alone
	if (!r.http.empty()) {
		n.addresses.push_back(r.http);
	}
	n.pin = bytes(r.pin);
	const auto refuse = [](strata::verdict::outcome why) {
		strata::verdict verdict;
		verdict.result = why;
		return sg::prepared{{}, false, verdict};
	};
	if (const auto cur = v.node(node)) {
		if (cur->record.state == sp::node_state::retired) {
			return refuse(strata::verdict::version_conflict);
		}
		n.state = cur->record.state;
		n.attributes = cur->record.attributes;
		n.directory_version = cur->record.directory_version;
		if (n == cur->record) {
			return refuse(strata::verdict::skipped);
		}
		return sp::update_node(v, node, std::move(n));
	}
	const auto d = v.directory();
	sp::directory_record dr = d ? d->record : sp::directory_record{};
	dr.next_node = std::max<sp::node_id>(dr.next_node, node + 1);
	n.directory_version = (d ? d->version : 0) + 1;
	sp::command c;
	c.writes.push_back({sp::write::put, sp::directory_key(), d ? d->version : 0, sp::encode(dr)});
	c.writes.push_back({sp::write::put, sp::node_key(node), 0, sp::encode(n)});
	c.writes.push_back({sp::write::put, sp::load_key(node), 0, sp::encode(sp::load_record{})});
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
	bool retired = false;
	v.scan(sp::nodes_begin(), sp::nodes_end(), [&](std::string_view key, std::uint64_t, std::string_view value) {
		const auto n = sp::decode_node(value);
		if (n.pin != pin) {
			return;
		}
		if (n.state == sp::node_state::retired) {
			retired = true;  // M6: a retired identity never comes back, as itself or as a new node
		} else if (!decided.node) {
			decided.node = *sp::node_of(key);
		}
	});
	if (decided.node) {
		return refuse(strata::verdict::skipped);
	}
	if (retired) {
		decided.refusal = "retired";
		return refuse(strata::verdict::version_conflict);
	}
	const auto d = v.directory();
	sp::directory_record dr = d ? d->record : sp::directory_record{};
	auto record = decode_cluster_record(dr.attributes);
	const auto checked = check_token(record, join.secret, now);
	if (checked.verdict != TokenVerdict::ok) {
		decided.refusal = name(checked.verdict);
		return refuse(strata::verdict::version_conflict);
	}
	spend_token(record, checked.id, now);
	const sp::node_id id = std::max<sp::node_id>(dr.next_node, 2);  // node 1 is the founder's
	dr.next_node = id + 1;
	dr.attributes = encode(record);
	sp::node_record n;
	n.name = join.name;
	n.pin = pin;
	n.directory_version = (d ? d->version : 0) + 1;
	sp::command c;
	c.writes.push_back({sp::write::put, sp::directory_key(), d ? d->version : 0, sp::encode(dr)});
	c.writes.push_back({sp::write::put, sp::node_key(id), 0, sp::encode(n)});
	c.writes.push_back({sp::write::put, sp::load_key(id), 0, sp::encode(sp::load_record{})});
	decided.node = id;
	return {sp::encode(c), true, std::nullopt};
}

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

std::uint64_t groups_of(const sp::view& v, NodeId node) {
	const auto l = v.load(node);
	return l ? l->record.groups : 0;
}

Departure leaving_state(const sp::view& v, NodeId node) {
	const auto g = groups_of(v, node);
	return {g ? DepartureState::leaving : DepartureState::drained, g, {}};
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

sg::prepared prepare_retired(const sp::view& v, NodeId node, sp::node_record n, Departure& decided) {
	n.state = sp::node_state::retired;
	decided = {DepartureState::retired, 0, {}};
	return sp::update_node(v, node, std::move(n));
}

// M6's check and mark, one command over the view with the pending commands, so two leaves see
// each other: the rest must hold the root and every index's rf, counting only active nodes outside
// `down`.
sg::prepared prepare_leave(const sp::view& v, NodeId node, NodeId root, const std::set<NodeId>& down, Departure& decided) {
	auto n = record_of(v, node, decided);
	if (!n) {
		return skip();
	}
	if (n->state == sp::node_state::leaving) {
		decided = leaving_state(v, node);
		return skip();
	}
	if (node == root) {
		decided = refused("root: node " + std::to_string(node) + " holds the root group's only replica");
		return skip();
	}
	std::size_t usable = 0;
	for (const auto& c : v.active()) {
		usable += c.node != node && !down.count(c.node);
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
	if (const auto g = groups_of(v, node)) {
		decided = {DepartureState::leaving, g, {}};
		return skip();
	}
	return prepare_retired(v, node, std::move(*n), decided);
}

sg::prepared prepare_remove(const sp::view& v, NodeId node, NodeId root, bool up, bool force, Departure& decided) {
	auto n = record_of(v, node, decided);
	if (!n) {
		return skip();
	}
	if (node == root) {
		decided = refused("root: node " + std::to_string(node) + " holds the root group's only replica");
		return skip();
	}
	if (up && !force) {
		decided = refused("up: node " + std::to_string(node) + " is not down; `node leave` on it drains it, `--force` retires it as it is");
		return skip();
	}
	return prepare_retired(v, node, std::move(*n), decided);
}

}  // namespace

struct RootRecords::Group {
	using group_type = sg::group<sp::root>;
	using index_type = group_type::index_type;

	Driven loop_thread, chore;
	jn::InlineCompletion io;
	std::unique_ptr<jn::Host> host;
	std::unique_ptr<sg::loop> loop;
	strata::byte_budget storage{std::uint64_t(1) << 30};
	std::unique_ptr<jn::IO> directory;
	std::optional<index_type> index;
	sp::root app;
	std::unique_ptr<group_type> group;
	std::unique_ptr<sg::writer<group_type>> writer;
	task::cancel_source stop;
	std::atomic<bool> turns_done{false}, driver_done{false}, closed{false};
	std::atomic<int> inflight{0};
	NodeId self;

	Group(const std::filesystem::path& root, NodeId self_, cs::Identity cluster) : self(self_) {
		std::filesystem::create_directories(root / "journal");
		std::filesystem::create_directories(root / "records");
		host = std::make_unique<jn::Host>(std::make_shared<jn::PosixIO>((root / "journal").string(), jn::PosixIOOptions{jn::FlushMode::full}),
										  jn::Identity{'X', 'R'}, jn::HostOptions{1, jn::TurnLogOptions{}});
		loop = std::make_unique<sg::loop>(loop_thread.ref(), jn::completion_ref::of(io), *host, 0, std::random_device{}());
		task::spawn(loop_thread.ref(), host->driver(0).run(jn::completion_ref::of(io), stop.token()), [this](std::exception_ptr) { turns_done.store(true); });
		task::spawn(loop_thread.ref(), loop->run(stop.token()), [this](std::exception_ptr) { driver_done.store(true); });
		loop_thread.begin();
		chore.begin();
		group_type::config c;
		c.id = root_group;
		c.options.configuration.local = self;
		c.options.configuration.voters = {self};
		c.options.configuration.cluster = cluster;
		c.options.configuration.configuration[0] = 'R';
		c.options.admission = jn::AdmissionLimits{{1ull << 30, 1u << 20}, {1u << 20, 16}, {96ull << 20, 64}, 64, 3};
		c.options.limits.command_bytes = 64 * 1024;
		c.options.limits.rpc_bytes = 128 * 1024;
		c.options.limits.log_bytes = 16u << 20;
		c.options.limits.log_entries = 4096;
		c.options.timing = cs::Timing{20, 40, 100, 200, 60000};
		c.identity = jn::Identity{'X', 'R', 'O', 'O', 'T'};
		directory = std::make_unique<jn::PosixIO>((root / "records").string(), jn::PosixIOOptions{jn::FlushMode::full});
		index_type::options o;
		o.keyed = true;
		o.storage = &storage;
		index.emplace(group_type::open_index(*directory, o, c.identity));
		group = std::make_unique<group_type>(*loop, std::move(c), *directory, *index, app, chore.ref());
		writer = std::make_unique<sg::writer<group_type>>(*group);
	}

	~Group() {
		stop.request(task::cancel_reason::shutdown);
		loop_thread.wake();
		while (!(turns_done.load() && driver_done.load())) {
			std::this_thread::sleep_for(std::chrono::microseconds(200));
		}
		chore.end();
		loop_thread.end();
		writer.reset();
		group.reset();
		index.reset();
		directory.reset();
		loop.reset();
		host.reset();
	}

	// The leader the root's Driver knows, and at the leader its records once applied.
	task::task<RootSnapshot> read() {
		co_await task::schedule_on{loop->scheduler()};
		RootSnapshot s;
		const auto state = loop->driver().state(root_group);
		if (!state) {
			co_return s;
		}
		s.leader = state->role == cs::Role::Leader ? self : state->leader;
		if (s.leader != self) {
			co_return s;
		}
		try {
			auto records = co_await group->read_applied([](index_type& ix) { return collect(sp::view(ix)); });
			records.leader = s.leader;
			records.epoch = group->applied();
			s = std::move(records);
		} catch (const std::exception&) {
			s.leader = 0;  // not ready to answer from its records yet
		}
		co_return s;
	}

	enum class Outcome { applied, skipped, refused, failed };

	// Proposes the command `prepare` makes from the records at this leader; a full log is cut by a
	// checkpoint and the command prepared once more.
	template <class Prepare> task::task<Outcome> submit(Prepare prepare) {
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
				const bool applied = sub.reply && sub.reply->applied && sub.reply->applied->result == strata::verdict::accepted;
				co_return applied ? Outcome::applied : Outcome::failed;
			} catch (const cs::rejected& e) {
				if (e.reason != cs::RejectReason::LogFull || attempt != 0) {
					co_return Outcome::failed;
				}
			}
			co_await group->checkpoint();  // the log is full: a checkpoint cuts it
		}
	}

	// Records `node` at this leader: the directory's version once applied, or nullopt.
	task::task<std::optional<std::uint64_t>> record(NodeId node, Root::Record r) {
		const auto o = co_await submit([&](const sp::view& v) { return prepare(v, node, r); });
		if (o != Outcome::applied && o != Outcome::skipped) {
			co_return std::nullopt;
		}
		co_return (co_await read()).version;
	}

	// Reads the applied records at this leader; nullopt when it does not lead or cannot answer yet.
	template <class F> task::task<std::optional<std::invoke_result_t<F&, const sp::view&>>> applied(F fn) {
		co_await task::schedule_on{loop->scheduler()};
		const auto state = loop->driver().state(root_group);
		if (!state || state->role != cs::Role::Leader) {
			co_return std::nullopt;
		}
		try {
			co_return co_await group->read_applied([&](index_type& ix) { return fn(sp::view(ix)); });
		} catch (const std::exception&) {
			co_return std::nullopt;
		}
	}

	task::task<std::optional<sp::namespace_record>> index_at(std::string path) {
		if (!sp::valid_path(path)) {
			co_return std::nullopt;
		}
		auto r = co_await applied([&](const sp::view& v) { return v.namespace_at(path); });
		if (!r || !*r) {
			co_return std::nullopt;
		}
		co_return (**r).record;
	}

	// An index placed when first created; an existing one answers its record.
	task::task<std::optional<sp::namespace_record>> create_index(std::string path, std::size_t shards, std::uint32_t rf) {
		if (!sp::valid_path(path)) {
			co_return std::nullopt;
		}
		const auto o = co_await submit([&](const sp::view& v) { return sp::create_namespace(v, path, shards, rf); });
		if (o == Outcome::failed) {
			co_return std::nullopt;
		}
		co_return co_await index_at(std::move(path));  // refused: it exists, or no active node (nullopt)
	}

	task::task<std::vector<std::string>> paths(std::string prefix) {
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
		auto found = co_await applied([&](const sp::view& v) {
			std::vector<std::string> out;
			v.scan(from, to, [&](std::string_view key, std::uint64_t, std::string_view) {
				if (auto p = sp::path_of(key)) {
					out.push_back(std::move(*p));
				}
			});
			return out;
		});
		if (!found) {
			co_return std::vector<std::string>{};
		}
		std::sort(found->begin(), found->end());
		co_return std::move(*found);
	}

	task::task<bool> replace_index(std::string path, sp::namespace_record next) {
		co_return co_await submit([&](const sp::view& v) { return sp::replace_namespace(v, path, next); }) == Outcome::applied;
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

	task::task<std::optional<ClusterRecord>> cluster_record() {
		co_return co_await applied([](const sp::view& v) {
			const auto d = v.directory();
			return decode_cluster_record(d ? d->record.attributes : std::string());
		});
	}

	// Writes `r` when the root holds no CA yet; true once it holds one.
	task::task<bool> found(ClusterRecord r) {
		const auto o = co_await submit([&](const sp::view& v) {
			return prepare_cluster(v, [&](ClusterRecord& cur) {
				if (!cur.ca.empty()) {
					return false;
				}
				cur.name = r.name;
				cur.ca = r.ca;
				cur.ca_key = r.ca_key;
				return true;
			});
		});
		co_return o == Outcome::applied || o == Outcome::skipped;
	}

	task::task<std::optional<MintedToken>> mint(std::int64_t now, std::optional<std::chrono::milliseconds> ttl, std::uint32_t uses) {
		std::optional<MintedToken> minted;
		const auto o = co_await submit([&](const sp::view& v) {
			return prepare_cluster(v, [&](ClusterRecord& cur) {
				if (cur.ca.empty()) {
					return false;  // nothing to join before founding wrote the CA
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
			return sp::update_node(v, node, std::move(n));
		});
		if (o == Outcome::failed || (decided && decided->first.outcome != membership::Admission::stale && o != Outcome::applied)) {
			co_return std::nullopt;
		}
		co_return decided;
	}

	task::task<RootRecords::Admission> admit(RootRecords::Join join, std::int64_t now) {
		RootRecords::Admission decided;
		const auto o = co_await submit([&](const sp::view& v) { return prepare_admit(v, join, now, decided); });
		if (o == Outcome::failed) {
			co_return RootRecords::Admission{0, "unavailable"};
		}
		co_return decided;
	}
};

RootRecords::RootRecords(std::filesystem::path directory, NodeId self, cs::Identity cluster, asio::any_io_executor home,
						 std::chrono::milliseconds refresh)
	: group_(std::make_unique<Group>(directory, self, cluster)), self_(self), home_(std::move(home)), every_(refresh),
	  timer_(home_) {}

RootRecords::~RootRecords() {
	try {
		close();
	} catch (const std::exception&) {
	}
}

void RootRecords::open() {
	blocking(group_->loop->scheduler(), group_->group->open());
	// The lone voter elects itself within its election timeout; its records answer from then.
	for (int i = 0; i != 200; ++i) {
		auto s = blocking(group_->loop->scheduler(), group_->read());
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
	timer_.expires_after(every_);
	timer_.async_wait([this, alive = alive_](asio::error_code e) {
		if (!e && *alive) {
			refresh();
			arm();
		}
	});
}

void RootRecords::take(RootSnapshot s) {
	// Records only from this leader's reads, never older than the copy.
	if (s.leader == self_ && s.version >= snapshot_.version) {
		snapshot_ = std::move(s);
	} else {
		snapshot_.leader = s.leader;
	}
}

void RootRecords::refresh() {
	if (refreshing_ || group_->closed.load()) {
		return;
	}
	refreshing_ = true;
	++group_->inflight;
	auto* g = group_.get();
	task::spawn(g->loop->scheduler(), g->read(), [this, g, alive = alive_](std::exception_ptr, std::optional<RootSnapshot> s) {
		asio::post(home_, [this, alive, s = std::move(s)]() mutable {
			if (!*alive) {
				return;
			}
			refreshing_ = false;
			if (s) {
				take(std::move(*s));
			}
		});
		--g->inflight;
	});
}

void RootRecords::record(NodeId node, Record r, std::function<void(std::optional<std::uint64_t>)> done) {
	if (group_->closed.load()) {
		asio::post(home_, [done = std::move(done)] { done(std::nullopt); });
		return;
	}
	++group_->inflight;
	auto* g = group_.get();
	task::spawn(g->loop->scheduler(), g->record(node, std::move(r)),
				[this, g, alive = alive_, done = std::move(done)](std::exception_ptr e, std::optional<std::optional<std::uint64_t>> v) {
					std::optional<std::uint64_t> version = e || !v ? std::nullopt : *v;
					asio::post(home_, [this, alive, version, done = std::move(done)] {
						if (!*alive) {
							return;
						}
						if (version) {
							refresh();
						}
						done(version);
					});
					--g->inflight;
				});
}

template <class T, class Work, class Done> void RootRecords::run(T fallback, Work work, Done done) {
	if (group_->closed.load()) {
		asio::post(home_, [done = std::move(done), fallback = std::move(fallback)]() mutable { done(std::move(fallback)); });
		return;
	}
	++group_->inflight;
	auto* g = group_.get();
	task::spawn(g->loop->scheduler(), work(*g),
				[this, g, alive = alive_, fallback = std::move(fallback), done = std::move(done)](std::exception_ptr e, std::optional<T> v) mutable {
					T result = e || !v ? std::move(fallback) : std::move(*v);
					asio::post(home_, [alive, result = std::move(result), done = std::move(done)]() mutable {
						if (*alive) {
							done(std::move(result));
						}
					});
					--g->inflight;
				});
}

// A write's answer refreshes the copy first, so the root epoch keepalives answer moves at once.
void RootRecords::create_index(std::string path, std::size_t shards, std::uint32_t rf,
							   std::function<void(std::optional<sp::namespace_record>)> done) {
	run(std::optional<sp::namespace_record>{}, [path = std::move(path), shards, rf](Group& g) mutable { return g.create_index(std::move(path), shards, rf); },
		[this, done = std::move(done)](std::optional<sp::namespace_record> r) {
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

void RootRecords::index_at(std::string path, std::function<void(std::optional<sp::namespace_record>)> done) {
	run(std::optional<sp::namespace_record>{}, [path = std::move(path)](Group& g) mutable { return g.index_at(std::move(path)); }, std::move(done));
}

void RootRecords::paths(std::string prefix, std::function<void(std::vector<std::string>)> done) {
	run(std::vector<std::string>{}, [prefix = std::move(prefix)](Group& g) mutable { return g.paths(std::move(prefix)); }, std::move(done));
}

void RootRecords::set_leaving(NodeId node, std::function<void(bool)> done) {
	run(false, [node](Group& g) { return g.set_leaving(node); }, [this, done = std::move(done)](bool ok) {
		refresh();
		done(ok);
	});
}

void RootRecords::close() {
	if (!group_ || group_->closed.exchange(true)) {
		return;
	}
	*alive_ = false;
	try {
		blocking(group_->loop->scheduler(), group_->group->close());
	} catch (const std::exception&) {
	}
	while (group_->inflight.load()) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	group_->index->close();
	group_.reset();
}

void RootRecords::cluster_record(std::function<void(std::optional<ClusterRecord>)> done) {
	run(std::optional<ClusterRecord>{}, [](Group& g) { return g.cluster_record(); }, std::move(done));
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

void RootRecords::admit(Join join, std::function<void(Admission)> done) {
	run(Admission{0, "unavailable"}, [now = unix_ms(), join = std::move(join)](Group& g) mutable { return g.admit(std::move(join), now); },
		[this, done = std::move(done)](Admission a) {
			if (a.node) {
				refresh();
			}
			done(std::move(a));
		});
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
	run(refused("unavailable: the root is closed"), [this, node, down = std::move(down)](Group& g) {
		return g.depart([node, root = self_, down](const sp::view& v, Departure& d) { return prepare_leave(v, node, root, down, d); });
	}, [this, done = std::move(done)](Departure d) {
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
	run(refused("unavailable: the root is closed"), [this, node, up, force](Group& g) {
		return g.depart([node, root = self_, up, force](const sp::view& v, Departure& d) { return prepare_remove(v, node, root, up, force, d); });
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
