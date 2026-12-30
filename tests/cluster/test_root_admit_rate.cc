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

// The root leader's admission cost (docs/perf/root-admit-rate.md): every renewal and join prepares
// one admission command (`prepare_admit`), one at a time, so 1 / t bounds the leader's rate. Each N
// builds a root placement index of N node records on disk (PosixIO, as the root's), written as the
// root writes them, then times prepare_admit for a random member's pin, uncommitted (after the
// applies) and committed (refresh and commit); the refresh alone (collect and repair's nodes_of);
// and a whole renewal: prepare_admit, then the refresh when RootRecords::admit runs one. Percentiles,
// one line each.
//   xapiand_cluster_bench_root_admit_rate DIR [N ...]   (default N: 1000 10000 100000)
//   xapiand_cluster_bench_root_admit_rate DIR smoke     (N 100 and 1000, few calls; asserts the answers)

#include "cluster/membership_admission.h"  // for AdmissionRecord, encode
#include "cluster/membership_root.h"       // for prepare_admit, RootRecords

#include <algorithm>   // for std::sort, std::min, std::max
#include <chrono>      // for std::chrono::steady_clock
#include <cstdio>      // for std::printf, std::snprintf
#include <cstdlib>     // for std::exit, std::strtoull
#include <cstring>     // for std::strcmp
#include <filesystem>  // for std::filesystem
#include <optional>    // for std::optional
#include <random>      // for std::mt19937_64
#include <string>      // for std::string
#include <vector>      // for std::vector

#include <completion/posix.h>  // for kronuz::journal::PosixIO

namespace {

namespace sp = strata::placement;
namespace sg = strata::group;
namespace cs = kronuz::consensus;
namespace ct = kronuz::consensus::transport;
namespace jn = kronuz::journal;
namespace cm = cluster::membership;
using clock_type = std::chrono::steady_clock;

void require(bool ok, const char* what) {
	if (!ok) {
		std::fprintf(stderr, "FAIL: %s\n", what);
		std::exit(1);
	}
}

struct Stats {
	double min, p50, p90, p99, max;
};
Stats stats(std::vector<double> v) {
	std::sort(v.begin(), v.end());
	const auto at = [&](double q) { return v[std::min(v.size() - 1, std::size_t(q * double(v.size())))]; };
	return {v.front(), at(0.5), at(0.9), at(0.99), v.back()};
}
void print(const char* what, std::size_t n, std::size_t calls, const Stats& s) {
	std::printf("%-28s N %7zu  calls %5zu  min %9.2f  p50 %9.2f  p90 %9.2f  p99 %9.2f  max %9.2f us  (1/p50 %.0f /s)\n", what, n, calls,
				s.min, s.p50, s.p90, s.p99, s.max, 1e6 / s.p50);
}

// A root placement index of `n` node records shaped as the root writes them (prepare, admit_boot):
// a name, the peer and HTTP addresses, a 32-byte pin, M7's admission attributes, a load record,
// the pin's and name's aliases.
struct Root {
	std::filesystem::path dir;
	jn::PosixIO io;
	sp::index_type ix;
	std::uint64_t at = 0;
	std::vector<ct::Fingerprint> pins;

	static sp::index_type make(jn::PosixIO& io) {
		sp::index_type::options o;
		o.keyed = true;
		return sp::index_type::create(io, o, {'r', 'a', 't', 'e'});
	}
	explicit Root(std::filesystem::path d) : dir(prepared(d)), io(dir, jn::PosixIOOptions{jn::FlushMode::plain}), ix(make(io)) {}
	static std::filesystem::path prepared(const std::filesystem::path& d) {
		std::filesystem::remove_all(d);
		std::filesystem::create_directories(d);
		return d;
	}

	void apply(const sp::command& c) {
		++at;
		// The operations view the root's decoded command and the encoded bytes until the apply returns.
		sp::root root;
		const auto bytes = sp::encode(c);
		sp::index_type::transaction t;
		require(root.transaction({}, sg::entry{at, 1, cs::EntryKind::Command, bytes}, t) && ix.apply(t, strata::files::position{at, 1}).result == strata::verdict::accepted, "a command applies");
	}

	void fill(std::size_t n, std::mt19937_64& random) {
		sp::command c;
		for (std::size_t i = 1; i <= n; ++i) {
			ct::Fingerprint pin;
			for (auto& b : pin) {
				b = static_cast<unsigned char>(random());
			}
			pins.push_back(pin);
			sp::node_record r;
			char name[32], peer[48], http[48];
			std::snprintf(name, sizeof name, "node-%06zu", i);
			std::snprintf(peer, sizeof peer, "10.%zu.%zu.%zu:8890", (i >> 16) & 255, (i >> 8) & 255, i & 255);
			std::snprintf(http, sizeof http, "10.%zu.%zu.%zu:8880", (i >> 16) & 255, (i >> 8) & 255, i & 255);
			r.name = name;
			r.addresses = {peer, http};
			r.pin = std::string(reinterpret_cast<const char*>(pin.data()), pin.size());
			r.directory_version = i;
			r.attributes = cm::encode(cm::AdmissionRecord{1, 0, 0, random()});
			c.writes.push_back({sp::write::put, sp::node_key(sp::node_id(i)), 0, sp::encode(r)});
			c.writes.push_back({sp::write::put, sp::load_key(sp::node_id(i)), 0, sp::encode(sp::load_record{})});
			// Its pin's and name's aliases (docs/mechanisms/root-pin-index.md).
			c.writes.push_back({sp::write::put, sp::alias_key("p" + r.pin), 0, sp::encode(sp::alias_record{sp::node_id(i)})});
			c.writes.push_back({sp::write::put, sp::alias_key("n" + r.name), 0, sp::encode(sp::alias_record{sp::node_id(i)})});
			if (c.writes.size() >= 4096) {
				apply(c);
				c.writes.clear();
			}
		}
		sp::directory_record d;
		d.next_node = sp::node_id(n + 1);
		c.writes.push_back({sp::write::put, sp::directory_key(), 0, sp::encode(d)});
		apply(c);
	}
};

// The refresh RootRecords::admit runs on the apply chore after an admission: the copy's read
// (collect) and the leader's repair pass over every node record (nodes_of). Its member count.
std::size_t refresh(const sp::view& v, std::uint64_t now) {
	const auto s = cm::collect(v);
	const auto nodes = sp::nodes_of(v, sp::liveness{}, now);
	return s.members.size() + nodes.size();
}

enum class Timed { admit, refresh, renewal };

// prepare_admit for a random member's pin (`admit`), the refresh alone (`refresh`), or both as a
// renewal at the leader runs them (`renewal`), `calls` times after `warm` untimed; each admission
// must answer that member and prepare nothing (a renewal's admission).
std::vector<double> time_admit(const Root& r, std::size_t calls, std::size_t warm, std::mt19937_64& random, Timed what = Timed::admit) {
	std::vector<double> out;
	const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	for (std::size_t k = 0; k != warm + calls; ++k) {
		const auto i = std::size_t(random() % r.pins.size());
		cm::RootRecords::Join join{"", "", r.pins[i]};
		cm::RootRecords::Admission decided;
		const auto t = clock_type::now();
		const sp::view v(r.ix);
		std::optional<sg::prepared> p;
		if (what != Timed::refresh) {
			p = cm::prepare_admit(v, join, now, decided);
		}
		// RootRecords::admit refreshes only after an admission that applied a write.
		if (what == Timed::refresh || (what == Timed::renewal && !p->refused)) {
			require(refresh(v, std::uint64_t(now)) == 2 * r.pins.size(), "a refresh reads every member");
		}
		const double us = std::chrono::duration<double, std::micro>(clock_type::now() - t).count();
		require(!p || (p->refused && decided.node == cs::NodeId(i + 1) && decided.refusal.empty()), "a member's pin answers itself");
		if (k >= warm) {
			out.push_back(us);
		}
	}
	return out;
}

void admit(const std::filesystem::path& base, std::size_t n, std::size_t calls) {
	std::mt19937_64 random(n);
	const auto t = clock_type::now();
	Root r(base / ("n" + std::to_string(n)));
	r.fill(n, random);
	std::printf("build N %zu: %.2f s\n", n, std::chrono::duration<double>(clock_type::now() - t).count());
	print("prepare_admit uncommitted", n, calls, stats(time_admit(r, calls, 3, random)));
	r.ix.refresh();
	r.ix.commit();
	print("prepare_admit committed", n, calls, stats(time_admit(r, calls, 3, random)));
	print("refresh committed", n, calls, stats(time_admit(r, calls, 3, random, Timed::refresh)));
	print("renewal committed", n, calls, stats(time_admit(r, calls, 3, random, Timed::renewal)));
	r.ix.close();
	std::filesystem::remove_all(r.dir);
}

// Calls per N: 2000 up to N = 10k, then fewer (the scan before the index took 400 ns a record), at least 30.
std::size_t calls_for(std::size_t n) {
	return std::max<std::size_t>(30, std::min<std::size_t>(2000, 20'000'000 / n));
}

}  // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		std::fprintf(stderr, "usage: %s DIR [N ...|smoke]\n", argv[0]);
		return 2;
	}
	const std::filesystem::path base = argv[1];
	if (argc > 2 && std::strcmp(argv[2], "smoke") == 0) {
		admit(base, 100, 10);
		admit(base, 1000, 10);
		std::printf("OK\n");
		return 0;
	}
	std::vector<std::size_t> ns;
	for (int i = 2; i < argc; ++i) {
		ns.push_back(std::strtoull(argv[i], nullptr, 10));
	}
	if (ns.empty()) {
		ns = {1000, 10000, 100000};
	}
	for (const auto n : ns) {
		admit(base, n, calls_for(n));
	}
	return 0;
}
