// retired-segments-linger: what one strata index directory's newest manifest log names, against
// the files on disk, decoded by strata's own reader (files::read_log). Prints the head (its
// generation, pins, segments), with -v each generation the log replays, then every file the
// head does not name (a segment or scratch file seg-N.sx/.spill/.fwd/.rec, or an older log) and
// every segment id the log allocated after its snapshot and above a live one that no generation
// named: a merge that never committed, whose sources the head still names. Exit 0 when none, 1 when
// some, 3 when the log does not read. Usage: manifest_dump [-v] DIR
#include "strata/core/manifest_log.hh"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>

namespace fs = std::filesystem;

static std::string slurp(const fs::path& p) {
	std::ifstream in(p, std::ios::binary);
	return {std::istreambuf_iterator<char>(in), {}};
}

static bool digits(const std::string& s) {
	return !s.empty() && s.find_first_not_of("0123456789") == std::string::npos;
}

int main(int argc, char** argv) {
	const bool verbose = argc == 3 && std::string(argv[1]) == "-v";
	if (argc != 2 && !verbose) {
		std::fprintf(stderr, "usage: %s [-v] DIR\n", argv[0]);
		return 2;
	}
	const fs::path dir = argv[argc - 1];
	std::set<std::string> files, named;
	std::set<std::uint64_t> lost;  // ids allocated after the snapshot that no generation named
	std::optional<std::uint64_t> head;
	for (const auto& e : fs::directory_iterator(dir)) {
		const std::string n = e.path().filename().string();
		files.insert(n);
		if (n.rfind("manifest-", 0) == 0 && digits(n.substr(9))) {
			const std::uint64_t g = std::stoull(n.substr(9));
			if (!head || g > *head) { head = g; }
		}
	}
	if (!head) {
		std::printf("%s: no manifest log\n", dir.c_str());
		return 3;
	}
	const std::string log = "manifest-" + std::to_string(*head);
	named.insert(log);
	const std::string bytes = slurp(dir / log);
	try {
		const auto lr = strata::files::read_log(bytes, *head);
		const auto& s = lr.state;
		std::printf("%s: %s %zu bytes, generation %llu (%llu edits), next_segment %llu, %llu docs\n", dir.c_str(), log.c_str(), bytes.size(),
			(unsigned long long)s.generation, (unsigned long long)lr.edits, (unsigned long long)s.next_segment, (unsigned long long)s.doc_count);
		std::printf("  head names:");
		for (const auto& [id, seg] : s.segments) {
			std::printf(" seg-%llu", (unsigned long long)id);
			named.insert("seg-" + std::to_string(id) + ".sx");
		}
		std::printf("%s\n", s.segments.empty() ? " no segment" : "");
		if (!s.pins.empty()) {
			std::printf("  pins:");
			for (auto p : s.pins) { std::printf(" %llu", (unsigned long long)p); }
			std::printf("\n");
		}
		std::set<std::uint64_t> ever;
		std::uint64_t first = 0;  // the newest id the snapshot names: what came before it is not in this log
		for (std::uint64_t to = *head; to <= s.generation; ++to) {
			const auto at = strata::files::read_log(bytes, *head, {}, to);
			if (to == *head && !at.state.segments.empty()) { first = at.state.segments.rbegin()->first; }
			if (verbose) { std::printf("  generation %llu:", (unsigned long long)to); }
			for (const auto& [id, seg] : at.state.segments) {
				ever.insert(id);
				if (verbose) { std::printf(" %llu", (unsigned long long)id); }
			}
			if (verbose) { std::printf("\n"); }
		}
		// A merge's id is taken after its sources': one the head still has a lower id beside is a merge
		// that never committed. One below every live id was a build or merge between two commits.
		const std::uint64_t lowest = s.segments.empty() ? 0 : s.segments.begin()->first;
		for (std::uint64_t id = std::max(first, lowest) + 1; id < s.next_segment; ++id) {
			if (!ever.count(id)) { lost.insert(id); }
		}
	} catch (const std::exception& e) {
		std::printf("%s: %s does not read: %s\n", dir.c_str(), log.c_str(), e.what());
		return 3;
	}
	bool any = false;
	for (const auto& n : files) {
		const bool strata_file = n.rfind("seg-", 0) == 0 || n.rfind("manifest-", 0) == 0;
		if (!strata_file || named.count(n)) { continue; }
		std::uintmax_t size = 0;
		std::error_code ec;
		size = fs::file_size(dir / n, ec);
		std::printf("  leftover: %s (%ju bytes)\n", n.c_str(), size);
		any = true;
	}
	for (const auto id : lost) {
		std::printf("  never committed: seg-%llu (an id above live ones no generation named: a merge that never committed)\n", (unsigned long long)id);
		any = true;
	}
	return any ? 1 : 0;
}
