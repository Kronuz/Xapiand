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

// The start store's cost per index, one thread (docs/design/shard-group-host/start-store.md):
//
//   start_store_bench tree DIR N   makes N index directories, each with `strata/` and a 51 B marker
//   start_store_bench walk DIR N   the start as built: register_indexes' walk (pool.cc indexes_under)
//                                  over that tree, then one marker read per index (D8); three runs
//   start_store_bench list DIR N   the replica list: a found's durable append (single and batched,
//                                  plain and full), the checkpoint of N entries, the start's recover
//                                  (checkpoint and a tail), and the wake lookup by group
//
// Prints one `key value` line per measure.

#include "journal/journal.h"
#include "completion/posix.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <sys/resource.h>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
namespace jl = kronuz::journal;
using clk = std::chrono::steady_clock;

namespace {

double since(clk::time_point t) { return std::chrono::duration<double>(clk::now() - t).count(); }

long max_rss_kib() {
	rusage u{};
	::getrusage(RUSAGE_SELF, &u);
#ifdef __APPLE__
	return u.ru_maxrss / 1024;
#else
	return u.ru_maxrss;
#endif
}

void out(const char* key, double value) { std::printf("%s %.6g\n", key, value); }

std::string index_path(std::uint64_t i) {
	char buf[64];
	std::snprintf(buf, sizeof buf, "tenant%06llu/index%04llu", (unsigned long long)(i / 1000), (unsigned long long)(i % 1000));
	return buf;
}

std::uint64_t group_of(std::uint64_t i) { return 0x9e3779b97f4a7c15ull * (i + 1); }  // placement's ids, spread

// --- before: the walk -------------------------------------------------------------------

// pool.cc:610-629 at Xapiand:7a963cd2b, index_path::valid aside (every name here is valid).
void indexes_under(const fs::path& dir, const std::string& rel, bool top, std::vector<std::string>& out) {
	for (const auto& entry : fs::directory_iterator(dir)) {
		const auto name = entry.path().filename().string();
		if (name.empty() || name[0] == '.' || (name == "strata" && !top) || !entry.is_directory()) {
			continue;
		}
		const auto path = rel + name;
		bool index = fs::is_directory(entry.path() / "strata");
		for (const auto& inner : fs::directory_iterator(entry.path())) {
			index = index || (inner.path().filename().string().starts_with(".__") && inner.is_directory());
		}
		if (index) {
			out.push_back(path);
		}
		indexes_under(entry.path(), path + "/", false, out);
	}
}

int tree(const fs::path& root, std::uint64_t n) {
	const char marker[51] = "XGRP";
	auto t = clk::now();
	for (std::uint64_t i = 0; i < n; ++i) {
		const auto dir = root / index_path(i);
		fs::create_directories(dir / "strata");
		const int fd = ::open((dir / "group").c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644);
		if (fd < 0 || ::write(fd, marker, sizeof marker) != sizeof marker) { std::perror("marker"); return 1; }
		::close(fd);
	}
	out("tree_setup_s", since(t));
	return 0;
}

int walk(const fs::path& root, std::uint64_t n) {
	for (int run = 0; run < 3; ++run) {
		auto t = clk::now();
		std::vector<std::string> found;
		indexes_under(root, "", true, found);
		const double listed = since(t);
		if (found.size() != n) { std::fprintf(stderr, "walk listed %zu of %llu\n", found.size(), (unsigned long long)n); return 1; }
		t = clk::now();
		char buf[64];
		std::uint64_t bytes = 0;
		for (const auto& p : found) {
			const int fd = ::open((root / p / "group").c_str(), O_RDONLY);
			if (fd < 0) { std::perror("marker read"); return 1; }
			bytes += std::uint64_t(::read(fd, buf, sizeof buf));
			::close(fd);
		}
		const double read = since(t);
		if (bytes != 51 * n) { std::fprintf(stderr, "short marker reads\n"); return 1; }
		std::printf("walk_run %d\n", run);
		out("walk_list_us_per_index", listed / double(n) * 1e6);
		out("walk_markers_us_per_index", read / double(n) * 1e6);
		out("walk_start_s", listed + read);
	}
	out("walk_rss_kib", double(max_rss_kib()));
	return 0;
}

// --- after: the replica list ------------------------------------------------------------

enum : std::uint8_t { pending = 1, live = 2, dropping = 3 };

struct Entry {
	std::uint64_t group, member;
	std::uint8_t state;
	std::string path;
};

void put_u64(std::string& s, std::uint64_t v) { for (int b = 0; b < 8; ++b) { s.push_back(char(v >> (8 * b))); } }
std::uint64_t get_u64(const char* p) { std::uint64_t v = 0; for (int b = 7; b >= 0; --b) { v = (v << 8) | std::uint8_t(p[b]); } return v; }

// A put: 'P', group, member, state, path length (2 B), path. An erase: 'E', group.
void encode_put(std::string& s, const Entry& e) {
	s.push_back('P'); put_u64(s, e.group); put_u64(s, e.member); s.push_back(char(e.state));
	s.push_back(char(e.path.size())); s.push_back(char(e.path.size() >> 8)); s += e.path;
}

// The checkpoint: count, then 24 B per entry sorted by group (group, member, path offset 4 B, path length 2 B,
// state, pad), then the paths.
constexpr std::size_t slot = 24;

std::string encode_base(std::vector<Entry>& entries) {
	std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) { return a.group < b.group; });
	std::string s;
	put_u64(s, entries.size());
	std::uint32_t off = 0;
	for (const auto& e : entries) {
		put_u64(s, e.group); put_u64(s, e.member);
		for (int b = 0; b < 4; ++b) { s.push_back(char(off >> (8 * b))); }
		s.push_back(char(e.path.size())); s.push_back(char(e.path.size() >> 8)); s.push_back(char(e.state)); s.push_back(0);
		off += std::uint32_t(e.path.size());
	}
	for (const auto& e : entries) { s += e.path; }
	return s;
}

jl::PreparedArtifact prepare(jl::Journal& journal, std::string_view bytes) {
	auto builder = journal.prepare_artifact();
	for (std::size_t at = 0; at < bytes.size(); at += jl::detail::artifact_chunk_size) { builder.append_chunk(bytes.substr(at, jl::detail::artifact_chunk_size)); }
	return builder.finish();
}

void read_exact(jl::ArtifactReader& r, std::uint64_t at, char* to, std::size_t n) {
	while (n) {
		const auto got = r.read_at(at, std::span<char>(to, std::min<std::size_t>(n, jl::detail::artifact_chunk_size)));
		if (got == 0) { throw std::runtime_error("short artifact read"); }
		at += got; to += got; n -= got;
	}
}

struct Started {
	std::vector<Entry> entries;            // the start's list: what it keeps (stores) and scans
	std::optional<jl::ArtifactReader> base;  // the wake lookup's base
	std::uint64_t base_count = 0;
	std::map<std::uint64_t, Entry> tail;   // batches past the checkpoint, the wake lookup's delta
};

Started recover(jl::Journal& journal) {
	Started st;
	journal.recover(
		[&](auto, std::string_view batch) {
			for (std::size_t at = 0; at < batch.size();) {
				if (batch[at] == 'P') {
					Entry e{get_u64(&batch[at + 1]), get_u64(&batch[at + 9]), std::uint8_t(batch[at + 17]), {}};
					const std::size_t len = std::uint8_t(batch[at + 18]) | (std::size_t(std::uint8_t(batch[at + 19])) << 8);
					e.path.assign(batch.substr(at + 20, len));
					at += 20 + len;
					st.tail[e.group] = std::move(e);
				} else {
					st.tail.erase(get_u64(&batch[at + 1]));
					at += 9;
				}
			}
		},
		[&](const jl::Frontier&, jl::ArtifactReader& checkpoint, std::span<jl::ArtifactReader>) {
			const auto length = checkpoint.descriptor().length;
			std::string bytes(length, '\0');
			read_exact(checkpoint, 0, bytes.data(), length);
			const auto count = get_u64(bytes.data());
			st.base_count = count;
			st.entries.reserve(count);
			const char* paths = bytes.data() + 8 + count * slot;
			for (std::uint64_t k = 0; k < count; ++k) {
				const char* s = bytes.data() + 8 + k * slot;
				const std::uint32_t off = std::uint32_t(std::uint8_t(s[16])) | std::uint32_t(std::uint8_t(s[17])) << 8 | std::uint32_t(std::uint8_t(s[18])) << 16 | std::uint32_t(std::uint8_t(s[19])) << 24;
				const std::size_t len = std::uint8_t(s[20]) | (std::size_t(std::uint8_t(s[21])) << 8);
				st.entries.push_back({get_u64(s), get_u64(s + 8), std::uint8_t(s[22]), std::string(paths + off, len)});
			}
			st.base.emplace(std::move(checkpoint));
		});
	return st;
}

// group -> path: the tail first, then a binary search of the base's slots, read through the artifact.
std::optional<std::string> wake_lookup(Started& st, std::uint64_t group) {
	if (auto it = st.tail.find(group); it != st.tail.end()) { return it->second.path; }
	std::uint64_t lo = 0, hi = st.base_count;
	char s[slot];
	while (lo < hi) {
		const auto mid = lo + (hi - lo) / 2;
		read_exact(*st.base, 8 + mid * slot, s, slot);
		const auto g = get_u64(s);
		if (g == group) {
			const std::uint32_t off = std::uint32_t(std::uint8_t(s[16])) | std::uint32_t(std::uint8_t(s[17])) << 8 | std::uint32_t(std::uint8_t(s[18])) << 16 | std::uint32_t(std::uint8_t(s[19])) << 24;
			const std::size_t len = std::uint8_t(s[20]) | (std::size_t(std::uint8_t(s[21])) << 8);
			std::string path(len, '\0');
			read_exact(*st.base, 8 + st.base_count * slot + off, path.data(), len);
			return path;
		}
		(g < group ? lo : hi) = g < group ? mid + 1 : mid;
	}
	return std::nullopt;
}

void percentiles(const char* key, std::vector<double>& v) {
	std::sort(v.begin(), v.end());
	const std::string k(key);
	out((k + "_p50_ms").c_str(), v[v.size() / 2] * 1e3);
	out((k + "_p99_ms").c_str(), v[v.size() * 99 / 100] * 1e3);
}

// The marker's own durable write, as write_file (shard_group.cc:659-678): temp, sync, rename, directory sync.
void marker_write(const fs::path& dir, jl::FlushMode mode) {
	jl::PosixIO io(dir, jl::PosixIOOptions{mode, true, true});
	{
		auto file = io.create_exclusive("group.tmp");
		const char marker[51] = "XGRP";
		file->write_at(0, std::string_view(marker, sizeof marker));
		file->sync();
	}
	io.replace("group.tmp", "group");
	io.sync_directory();
}

int list(const fs::path& root, std::uint64_t n) {
	jl::Identity identity{};
	identity[0] = 'R';
	// A found's durable append, one put per batch, and the marker write beside it, per flush mode.
	for (auto mode : {jl::FlushMode::plain, jl::FlushMode::full}) {
		const char* name = mode == jl::FlushMode::plain ? "plain" : "full";
		const auto dir = root / (std::string("appends-") + name);
		fs::create_directories(dir);
		jl::PosixIO io(dir, jl::PosixIOOptions{mode, true, true});
		jl::Journal journal(io);
		journal.create(identity);
		const int rounds = mode == jl::FlushMode::plain ? 2000 : 160;
		std::vector<double> single, marker;
		for (int k = 0; k < rounds; ++k) {
			std::string b;
			encode_put(b, {group_of(std::uint64_t(k)), 1, pending, index_path(std::uint64_t(k))});
			auto t = clk::now();
			journal.append_batch(b);
			single.push_back(since(t));
			const auto mdir = root / (std::string("markers-") + name) / std::to_string(k);
			fs::create_directories(mdir);
			t = clk::now();
			marker_write(mdir, mode);
			marker.push_back(since(t));
		}
		percentiles((std::string("append_one_") + name).c_str(), single);
		percentiles((std::string("marker_write_") + name).c_str(), marker);
		// Concurrent founds coalesce: 64 puts in one durable batch.
		std::vector<double> batched;
		for (int k = 0; k < rounds / 8; ++k) {
			std::string b;
			for (int j = 0; j < 64; ++j) { encode_put(b, {group_of(std::uint64_t(k * 64 + j)), 1, live, index_path(std::uint64_t(k * 64 + j))}); }
			auto t = clk::now();
			journal.append_batch(b);
			batched.push_back(since(t) / 64);
		}
		percentiles((std::string("append_per_put_in_64_") + name).c_str(), batched);
	}
	// The list of N replicas: the checkpoint (compaction) and the start's recover.
	const auto dir = root / "replicas";
	fs::create_directories(dir);
	{
		jl::PosixIO io(dir, jl::PosixIOOptions{jl::FlushMode::plain, true, true});
		jl::Journal journal(io);
		journal.create(identity);
		auto frontier = journal.append_batch(std::string("E") + std::string(8, '\0'));  // an erase of no group: the checkpoint covers it
		std::vector<Entry> entries;
		entries.reserve(n);
		for (std::uint64_t i = 0; i < n; ++i) { entries.push_back({group_of(i), i % 7 + 1, live, index_path(i)}); }
		auto t = clk::now();
		const auto base = encode_base(entries);
		const double encode = since(t);
		t = clk::now();
		auto artifact = prepare(journal, base);
		frontier = journal.publish_checkpoint(artifact, std::span<const jl::PreparedArtifact>{}, frontier.sequence);
		out("checkpoint_bytes_per_index", double(base.size()) / double(n));
		out("checkpoint_encode_s", encode);
		out("checkpoint_publish_s", since(t));
		// The tail L6 allows before the next checkpoint: max(4096, N / 64) changes, 64 per batch.
		const std::uint64_t tail = std::max<std::uint64_t>(4096, n / 64);
		for (std::uint64_t k = 0; k < tail; k += 64) {
			std::string b;
			for (std::uint64_t j = k; j < std::min(tail, k + 64); ++j) { encode_put(b, {group_of(n + j), 1, live, index_path(n + j)}); }
			journal.append_batch(b);
		}
		out("tail_changes", double(tail));
	}
	const long rss_before = max_rss_kib();
	for (int run = 0; run < 2; ++run) {
		jl::PosixIO io(dir, jl::PosixIOOptions{jl::FlushMode::plain, true, true});
		jl::Journal journal(io);
		auto t = clk::now();
		auto st = recover(journal);
		const double rec = since(t);
		const auto total = st.entries.size() + st.tail.size();
		if (st.entries.size() != n) { std::fprintf(stderr, "recovered %zu of %llu\n", st.entries.size(), (unsigned long long)n); return 1; }
		std::printf("list_run %d\n", run);
		out("list_start_s", rec);
		out("list_start_us_per_index", rec / double(total) * 1e6);
		// The wake: random groups of the base and the tail.
		std::mt19937_64 rng(42);
		std::vector<double> wakes;
		for (int k = 0; k < 20000; ++k) {
			const auto i = rng() % (n + st.tail.size());
			t = clk::now();
			auto path = wake_lookup(st, group_of(i));
			wakes.push_back(since(t));
			if (!path || *path != index_path(i)) { std::fprintf(stderr, "wake lookup of %llu failed\n", (unsigned long long)i); return 1; }
		}
		percentiles("wake_lookup", wakes);
		std::size_t tail_bytes = 0;
		for (const auto& [g, e] : st.tail) { tail_bytes += 64 + sizeof(Entry) + (e.path.size() > 15 ? e.path.size() + 1 : 0); }
		out("tail_memory_bytes_per_index", double(tail_bytes) / double(total));
	}
	out("list_rss_growth_kib", double(max_rss_kib() - rss_before));
	return 0;
}

}  // namespace

int main(int argc, char** argv) {
	if (argc != 4) {
		std::fprintf(stderr, "usage: start_store_bench tree|walk|list DIR N\n");
		return 2;
	}
	const std::string mode = argv[1];
	const fs::path root = argv[2];
	const std::uint64_t n = std::stoull(argv[3]);
	// `tree` makes DIR and `walk` reads it, both leaving it (the tree outlives a job); `list` makes and removes it.
	if (mode != "walk") {
		if (fs::exists(root)) {
			std::fprintf(stderr, "%s exists\n", root.c_str());
			return 2;
		}
		fs::create_directories(root);
		::chmod(root.c_str(), 0700);
	}
	int rc = 2;
	try {
		out("n", double(n));
		rc = mode == "tree" ? tree(root, n) : mode == "walk" ? walk(root, n) : mode == "list" ? list(root, n) : 2;
	} catch (const std::exception& e) {
		std::fprintf(stderr, "error: %s\n", e.what());
		rc = 1;
	}
	if (mode == "list") {
		auto t = clk::now();
		fs::remove_all(root);
		out("cleanup_s", since(t));
	}
	return rc;
}
