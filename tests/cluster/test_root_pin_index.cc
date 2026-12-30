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


// The root's pin and name index (docs/mechanisms/root-pin-index.md) against its node records: each
// writing command's aliases by value (A1), then a seeded random sequence checking the index against
// one rebuilt from the records after every commit, a reopen from disk and a replay of every command
// (A2); and a live root whose renewals scan no node record, while a join scans them once to
// refresh and once to repair. Every failure prints a FAIL line, with the seed and step in `model`.
//   xapiand_cluster_test_root_pin_index DIR commands|model|renewals [SEED [COMMANDS]]

#include "cluster/groups.h"           // for Groups
#include "cluster/membership_root.h"  // for prepare_record, prepare_admit, prepare_leave, prepare_retire, prepare_remove
#include "cluster/tokens.h"           // for ClusterRecord, mint_token, encode

#include <algorithm>   // for std::transform
#include <cctype>      // for std::tolower
#include <chrono>      // for std::chrono::system_clock
#include <cstdio>      // for std::printf, std::fprintf
#include <cstdlib>     // for std::exit, std::strtoull
#include <cstring>     // for std::strcmp
#include <filesystem>  // for std::filesystem
#include <future>      // for std::promise
#include <map>         // for std::map
#include <optional>    // for std::optional
#include <random>      // for std::mt19937_64, std::random_device
#include <string>      // for std::string
#include <thread>      // for std::thread, std::this_thread
#include <vector>      // for std::vector

#include <asio/executor_work_guard.hpp>  // for asio::executor_work_guard
#include <asio/io_context.hpp>           // for asio::io_context
#include <asio/post.hpp>                 // for asio::post
#include <completion/posix.h>            // for kronuz::journal::PosixIO
#include <consensus/transport/founding.h>  // for found_ca, fresh_identity

namespace {

namespace sp = strata::placement;
namespace sg = strata::group;
namespace cs = kronuz::consensus;
namespace ct = kronuz::consensus::transport;
namespace jn = kronuz::journal;
namespace cm = cluster::membership;

std::string context;  // what a FAIL line names: the seed and step

void check(bool ok, const std::string& what) {
	if (!ok) {
		std::fprintf(stderr, "FAIL: %s%s\n", what.c_str(), context.c_str());
		std::exit(1);
	}
}

std::int64_t now_ms() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

ct::Fingerprint key(unsigned k) {
	ct::Fingerprint f{};
	for (std::size_t i = 0; i < f.size(); ++i) {
		f[i] = static_cast<unsigned char>(i < 4 ? k >> (8 * i) : k * 131 + i);  // distinct for every k
	}
	return f;
}
std::string pin_of(unsigned k) {
	const auto f = key(k);
	return std::string(reinterpret_cast<const char*>(f.data()), f.size());
}

// A root placement index on disk (PosixIO, as the root's) and every command it applied, in order.
struct Root {
	std::filesystem::path dir;
	std::optional<jn::PosixIO> io;
	std::optional<sp::index_type> ix;
	std::uint64_t at = 0;
	std::vector<std::string> log;

	explicit Root(std::filesystem::path d) : dir(std::move(d)) {
		std::filesystem::remove_all(dir);
		std::filesystem::create_directories(dir);
		io.emplace(dir, jn::PosixIOOptions{jn::FlushMode::plain});
		sp::index_type::options o;
		o.keyed = true;
		ix.emplace(sp::index_type::create(*io, o, {'p', 'i', 'n', 's'}));
	}

	// Applies `p` unless refused: true when it applied.
	bool run(const sg::prepared& p) {
		if (p.refused) {
			return false;
		}
		apply(p.command);
		return true;
	}
	void apply(const std::string& bytes) {
		++at;
		// The operations view the root's decoded command and `bytes` until the apply returns.
		sp::root root;
		sp::index_type::transaction t;
		check(root.transaction({}, sg::entry{at, 1, cs::EntryKind::Command, bytes}, t) && ix->apply(t, strata::files::position{at, 1}).result == strata::verdict::accepted, "a prepared command applies");
		log.push_back(bytes);
	}
	void commit() {
		ix->refresh();
		ix->commit();
	}
	// Closes and opens the index from its last commit: what a restart or an installed checkpoint reads.
	void reopen() {
		commit();
		ix->close();
		ix.reset();
		ix.emplace(sp::index_type::open(*io));
	}
	sp::view view() const { return sp::view(*ix); }
};

std::string lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
	return s;
}

using Aliases = std::map<std::string, sp::node_id>;

// The index the node records call for, rebuilt by scanning them: every pin, and every unretired node's
// name without case, each naming one node.
Aliases rebuilt(const sp::view& v) {
	Aliases out;
	v.scan(sp::nodes_begin(), sp::nodes_end(), [&](std::string_view k, std::uint64_t, std::string_view value) {
		const auto id = *sp::node_of(k);
		const auto n = sp::decode_node(value);
		check(out.emplace("p" + n.pin, id).second, "two nodes hold one pin");
		if (n.state != sp::node_state::retired) {
			check(out.emplace("n" + lower(n.name), id).second, "two unretired nodes hold one name");
		}
	});
	return out;
}

// The index the root holds: its aliases.
Aliases held(const sp::view& v) {
	Aliases out;
	v.scan(sp::aliases_begin(), sp::aliases_end(), [&](std::string_view k, std::uint64_t, std::string_view value) {
		out.emplace(std::string(*sp::alias_of(k)), sp::decode_alias(value).node);
	});
	return out;
}

std::string show(const Aliases& a) {
	std::string out;
	for (const auto& [k, id] : a) {
		out += (out.empty() ? "" : ", ") + std::string(1, k[0]) + ":" + (k[0] == 'p' ? std::to_string(std::uint8_t(k[1])) : k.substr(1)) + "=" + std::to_string(id);
	}
	return "{" + out + "}";
}

void identical(const Root& r, const std::string& after) {
	const auto v = r.view();
	const auto want = rebuilt(v), got = held(v);
	check(want == got, "the index after " + after + " is " + show(got) + ", its records' " + show(want));
}

// The cluster record with an unlimited token, as founding and `mint` leave it; its secret.
std::string found(Root& r) {
	cluster::ClusterRecord record;
	record.name = "pins";
	const auto minted = cluster::mint_token(record, now_ms(), std::nullopt, 0);
	sp::directory_record d;
	d.next_node = 2;
	d.attributes = cluster::encode(record);
	sp::command c;
	c.writes.push_back({sp::write::put, sp::directory_key(), 0, sp::encode(d)});
	r.apply(sp::encode(c));
	return minted.secret;
}

cm::Root::Record record(const std::string& name, unsigned k) { return {name, "10.0.0.1:8880", "10.0.0.1:8890", key(k)}; }

cm::RootRecords::Admission admit(Root& r, const std::string& secret, const std::string& name, unsigned k, bool* applied = nullptr) {
	cm::RootRecords::Admission decided;
	const bool ran = r.run(cm::prepare_admit(r.view(), {secret, name, key(k)}, now_ms(), decided));
	if (applied) {
		*applied = ran;
	}
	return decided;
}

Aliases want(std::initializer_list<std::pair<std::string, sp::node_id>> rows) {
	Aliases out;
	for (const auto& [k, id] : rows) {
		out.emplace(k, id);
	}
	return out;
}
std::string p(unsigned k) { return "p" + pin_of(k); }

void expect(const Root& r, const Aliases& rows, const std::string& after) {
	identical(r, after);
	check(held(r.view()) == rows, "the index after " + after + " is " + show(held(r.view())) + ", not " + show(rows));
}

// A1: each writing command's aliases, by value.
void commands(const std::filesystem::path& base) {
	Root r(base / "commands");
	const auto secret = found(r);
	check(r.run(cm::prepare_record(r.view(), 1, record("Alpha", 1))), "the founder is recorded");
	expect(r, want({{p(1), 1}, {"nalpha", 1}}), "the founder's record");

	auto a = admit(r, secret, "beta", 2);
	check(a.node == 2 && a.refusal.empty(), "a joiner is admitted as node 2");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(2), 2}, {"nbeta", 2}}), "an admission");

	bool applied = true;
	a = admit(r, "", "", 2, &applied);
	check(a.node == 2 && a.refusal.empty() && !applied, "a renewal (a known pin) answers its node and writes nothing");

	check(r.run(cm::prepare_record(r.view(), 2, record("beta", 3))), "a renewal with a new key is recorded");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {"nbeta", 2}}), "a new key");
	a = admit(r, "", "", 2, &applied);
	check(a.refusal == "token" && !applied, "the old pin no longer names node 2: a join without a token is refused");

	check(r.run(cm::prepare_record(r.view(), 2, record("Gamma", 3))), "a rename is recorded");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {"ngamma", 2}}), "a rename");
	check(r.run(cm::prepare_record(r.view(), 2, record("GAMMA", 3))), "a rename of its case alone is recorded");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {"ngamma", 2}}), "a rename of case alone");

	const auto refused = [](const sg::prepared& x, strata::verdict::outcome why) { return x.refused && x.refused->result == why; };
	check(refused(cm::prepare_record(r.view(), 2, record("gamma", 1)), strata::verdict::version_conflict), "node 1's pin as node 2's is refused");
	check(refused(cm::prepare_record(r.view(), 7, record("delta", 1)), strata::verdict::version_conflict), "node 1's pin for a new node is refused");
	check(refused(cm::prepare_record(r.view(), 2, record("ALPHA", 3)), strata::verdict::version_conflict), "node 1's name as node 2's is refused");
	a = admit(r, secret, "alpha", 9, &applied);
	check(a.refusal == "name" && !applied, "a joiner under an unretired node's name is refused");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {"ngamma", 2}}), "the refusals");

	a = admit(r, secret, "delta", 4);
	check(a.node == 3, "a third node is admitted");
	cm::RootRecords::Departure d;
	check(r.run(cm::prepare_leave(r.view(), 2, {}, d)), "node 2 leaves");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {"ngamma", 2}, {p(4), 3}, {"ndelta", 3}}), "a leave");
	check(r.run(cm::prepare_retire(r.view(), 2, d)) && d.state == cm::RootRecords::Departure::State::retired, "node 2 retires");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {p(4), 3}, {"ndelta", 3}}), "a retirement: its pin stays, its name is free");
	check(r.run(cm::prepare_remove(r.view(), 3, false, false, d)) && d.state == cm::RootRecords::Departure::State::retired, "node 3 is removed");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {p(4), 3}}), "a removal");

	a = admit(r, secret, "gamma", 3, &applied);
	check(a.refusal == "retired" && !applied, "a retired node's pin never joins again");
	a = admit(r, secret, "Gamma", 5);
	check(a.node == 4 && a.refusal.empty(), "a joiner under a retired node's name is admitted");
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {p(4), 3}, {p(5), 4}, {"ngamma", 4}}), "a re-join under an old name");
	check(refused(cm::prepare_record(r.view(), 2, record("other", 3)), strata::verdict::version_conflict), "a retired node is never recorded again");

	r.reopen();
	expect(r, want({{p(1), 1}, {"nalpha", 1}, {p(3), 2}, {p(4), 3}, {p(5), 4}, {"ngamma", 4}}), "a reopen");
	std::printf("commands: OK\n");
}

// The admission the records call for, by the scan the index replaces: the pin's node or "retired", else
// whether the name is an unretired node's.
struct Expected {
	sp::node_id node = 0;
	bool retired = false, taken = false;
};
Expected scanned(const sp::view& v, unsigned k, const std::string& name) {
	Expected e;
	const auto pin = pin_of(k);
	v.scan(sp::nodes_begin(), sp::nodes_end(), [&](std::string_view key, std::uint64_t, std::string_view value) {
		const auto n = sp::decode_node(value);
		if (n.pin == pin) {
			if (n.state == sp::node_state::retired) {
				e.retired = true;
			} else {
				e.node = *sp::node_of(key);
			}
		} else if (n.state != sp::node_state::retired && lower(n.name) == lower(name)) {
			e.taken = true;
		}
	});
	return e;
}

// A2: seeded random commands over few keys and names, so they collide; the index is checked against its
// records after every command, every 500 a commit, and at the end after a reopen and a replay.
void model(const std::filesystem::path& base, std::uint64_t seed, std::size_t count) {
	std::printf("model: seed %llu, %zu commands\n", static_cast<unsigned long long>(seed), count);
	std::mt19937_64 random(seed);
	Root r(base / "model");
	const auto secret = found(r);
	// 256 names in random case and 4096 keys: enough collisions to refuse, enough fresh ones to keep writing.
	const auto name = [&] {
		std::string n = "node-" + std::to_string(random() % 256);
		for (auto& c : n) {
			c = random() % 2 ? char(std::toupper(static_cast<unsigned char>(c))) : c;
		}
		return n;
	};
	// Mostly a known node, sometimes the next id or one past it (a node recorded at its own number).
	const auto node = [&] {
		const auto d = r.view().directory();
		const auto next = d ? d->record.next_node : 2;
		return cs::NodeId(1 + random() % (next + 1));
	};
	std::size_t applied = 0;
	std::map<std::string, std::pair<std::size_t, std::size_t>> kinds;  // applied, tried
	for (std::size_t step = 0; step != count; ++step) {
		context = " (seed " + std::to_string(seed) + ", step " + std::to_string(step) + ")";
		const auto v = r.view();
		const auto k = unsigned(random() % 4096);
		std::string what;
		bool ran = false;
		cm::RootRecords::Departure d;
		switch (random() % 9) {
		case 0:
		case 1:
		case 2: {
			const auto n = name();
			cm::RootRecords::Admission a;
			const auto e = scanned(v, k, n);
			ran = r.run(cm::prepare_admit(v, {secret, n, key(k)}, now_ms(), a));
			if (e.node) {
				check(a.node == e.node && a.refusal.empty() && !ran, "a known pin answers its node and writes nothing");
			} else {
				const std::string why = e.retired ? "retired" : e.taken ? "name" : "";
				check(a.refusal == why && ran == why.empty(), "an admission refuses as the scan would: '" + a.refusal + "', not '" + why + "'");
			}
			what = ran ? "an admission" : e.node ? "an admission of a known pin" : "an admission refused '" + a.refusal + "'";
			break;
		}
		case 3:
		case 4:
		case 5: {
			// A known node's new key (its name kept), its rename (its key kept), or both at random.
			const auto id = node();
			const auto cur = v.node(id);
			auto rec = record(name(), k);
			const auto how = random() % 4;
			if (cur && how < 2) {
				rec.name = cur->record.name;
			} else if (cur && how == 2) {
				std::copy(cur->record.pin.begin(), cur->record.pin.end(), rec.pin.begin());
			}
			ran = r.run(cm::prepare_record(v, id, rec));
			what = "a record (new node, new key or rename)";
			break;
		}
		case 6:
			ran = r.run(cm::prepare_leave(v, node(), {}, d));
			what = "a leave";
			break;
		case 7:
			ran = r.run(cm::prepare_retire(v, node(), d));
			what = "a retirement";
			break;
		default:
			ran = r.run(cm::prepare_remove(v, node(), false, false, d));
			what = "a removal";
			break;
		}
		applied += ran;
		kinds[what].first += ran;
		++kinds[what].second;
		identical(r, what);
		if (step % 500 == 499) {
			r.commit();
			identical(r, "a commit");
		}
	}
	context = " (seed " + std::to_string(seed) + ", at the end)";
	const auto aliases = held(r.view());
	r.reopen();
	identical(r, "a reopen");
	check(held(r.view()) == aliases, "a reopen holds the aliases it committed");
	Root replay(base / "replay");
	for (const auto& bytes : r.log) {
		replay.apply(bytes);
	}
	identical(replay, "a replay");
	check(held(replay.view()) == aliases, "a replay of every command holds the same aliases");
	for (const auto& [what, n] : kinds) {
		std::printf("  %s: %zu of %zu applied\n", what.c_str(), n.first, n.second);
	}
	check(applied * 5 >= count, "a fifth of the commands applied, not " + std::to_string(applied));
	std::printf("model: OK, %zu of %zu commands applied, %zu aliases\n", applied, count, aliases.size());
}

// The root's records on node 1, its lone voter, their home loop on a thread of its own. Every node
// but 1 is down, so repair plans no change, and the periodic refresh never runs.
struct LiveRoot {
	asio::io_context io;
	std::optional<asio::executor_work_guard<asio::io_context::executor_type>> work{io.get_executor()};
	std::thread thread{[this] { io.run(); }};
	std::unique_ptr<cluster::Groups> groups;
	std::unique_ptr<cm::RootRecords> records;

	explicit LiveRoot(const std::filesystem::path& dir) {
		std::filesystem::remove_all(dir);
		cs::Identity id{};
		id.fill('P');
		groups = std::make_unique<cluster::Groups>(dir / "journal");
		records = std::make_unique<cm::RootRecords>(*groups, dir / "root", 1, id, io.get_executor(), io.get_executor(), std::chrono::hours(1));
		call<bool>([&](auto done) {
			records->liveness = [] {
				sp::liveness l;
				for (sp::node_id n = 2; n != 1000; ++n) {
					l.down_since[n] = 0;
				}
				return l;
			};
			done(true);
		});
		records->open(true);
		records->start();
	}
	~LiveRoot() {
		records->close();
		records.reset();
		groups.reset();
		work.reset();
		io.stop();
		thread.join();
	}
	// Runs `start(done)` on the home loop and waits for `done`'s value.
	template <class T, class F> T call(F start) {
		std::promise<T> p;
		auto f = p.get_future();
		asio::post(io, [&] { start([&p](T v) { p.set_value(std::move(v)); }); });
		return f.get();
	}
	cm::RootRecords::Admission admit(const std::string& secret, const std::string& name, unsigned k) {
		return call<cm::RootRecords::Admission>([&](auto done) { records->admit({secret, name, key(k)}, done); });
	}
	std::uint64_t scans() {
		const auto r = records->replica();
		check(r.has_value(), "the root holds its replica");
		return r->scans;
	}
	// The scans once two counts 300 ms apart agree.
	std::uint64_t settled() {
		for (auto last = scans();;) {
			std::this_thread::sleep_for(std::chrono::milliseconds(300));
			const auto now = scans();
			if (now == last) {
				return now;
			}
			last = now;
		}
	}
};

// Review F1: a renewal (a known pin) writes nothing, so it refreshes nothing: no collect, no nodes_of.
void renewals(const std::filesystem::path& base) {
	LiveRoot root(base / "renewals");
	cluster::ClusterRecord record;
	record.name = "pins";
	// Founding needs a CA and minting decodes it; admission reads neither.
	const auto ca = ct::found_ca(ct::fresh_identity(), "pins", std::chrono::hours(1));
	record.cas = {{ct::certificate_pem(ca.certificate.get()), ct::key_pem(ca.key.get())}};
	record.ca_generation = 1;
	check(root.call<bool>([&](auto done) { root.records->found(record, done); }), "the live root is founded");
	const auto minted = root.call<std::optional<cluster::MintedToken>>([&](auto done) { root.records->mint(std::nullopt, 0, done); });
	check(minted.has_value(), "the live root mints a token");
	constexpr unsigned nodes = 20, rounds = 5;
	for (unsigned k = 2; k != 2 + nodes; ++k) {
		check(root.admit(minted->secret, "node" + std::to_string(k), k).node == k, "node " + std::to_string(k) + " is admitted");
	}
	const auto before = root.settled();
	for (unsigned r = 0; r != rounds; ++r) {
		for (unsigned k = 2; k != 2 + nodes; ++k) {
			const auto a = root.admit("", "", k);
			check(a.node == k && a.refusal.empty(), "node " + std::to_string(k) + "'s renewal answers itself");
		}
	}
	std::this_thread::sleep_for(std::chrono::seconds(1));
	const auto renewed = root.scans();
	check(renewed == before, std::to_string(rounds * nodes) + " renewals ran " + std::to_string(renewed - before) + " node-record scans, not 0");
	check(root.admit(minted->secret, "joiner", 2 + nodes).node == 2 + nodes, "a joiner is admitted");
	for (int i = 0; i != 100 && root.scans() < renewed + 2; ++i) {
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
	const auto joined = root.settled();
	check(joined == renewed + 2, "a join ran " + std::to_string(joined - renewed) + " node-record scans, not 2 (its refresh's collect and repair's nodes_of)");
	std::printf("renewals: OK (%u renewals: 0 scans; a join: 2)\n", rounds * nodes);
}

}  // namespace


int main(int argc, char** argv) {
	if (argc < 3) {
		std::fprintf(stderr, "usage: %s DIR commands|model|renewals [SEED [COMMANDS]]\n", argv[0]);
		return 2;
	}
	const std::filesystem::path base = argv[1];
	if (std::strcmp(argv[2], "commands") == 0) {
		commands(base);
	} else if (std::strcmp(argv[2], "renewals") == 0) {
		renewals(base);
	} else if (std::strcmp(argv[2], "model") == 0) {
		const std::uint64_t seed = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : std::random_device{}();
		model(base, seed, argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 10'000);
	} else {
		return 2;
	}
	std::filesystem::remove_all(base);
	return 0;
}
