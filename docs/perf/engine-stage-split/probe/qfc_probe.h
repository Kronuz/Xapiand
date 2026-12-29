// query-fixed-cost probe: CLOCK_MONOTONIC stamps at a request's stage boundaries, written to the file named by
// XAPIAND_QFC_STAMPS (a mapped array; no syscall per stamp). Off (one load and a branch) when the variable is unset.
// Not for landing: the stage split's instrument (docs/design/query-fixed-cost.md).
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

namespace qfc {

enum Point : std::uint16_t {
	// http_lib's connection loop
	H_WAIT = 1,   // the idle read is armed (nothing of the next request yet)
	H_READ,       // that read returned bytes
	H_HDRS,       // the headers are parsed (create_extension ran inside)
	H_BODY,       // the body is complete
	H_CALL,       // handler->handle is called (request taken, writer and watch set up)
	H_RET,        // handle returned and its scope closed
	H_SENT,       // the buffered reply's send_now returned
	H_LOOP,       // the next iteration's top: the request, writer and watch destroyed
	// the app (SearchService and the views)
	X_EXT = 20,   // create_extension entered
	X_CTOR,       // Request() done (the in-flight watchdog armed)
	X_HDL,        // SearchService::handle entered
	X_HDRS,       // the headers replayed (process_header)
	X_DISP,       // dispatch_request done (url_resolve, the route table)
	X_VIEW,       // the view entered
	X_QF,         // query_field_maker (and similar_maker) done
	X_EXP,        // expand_paths done
	X_GATE,       // pass_gates done (the records view's reads)
	X_RES,        // resolve_index_endpoints done
	X_DSHARD,     // document_shard done
	X_ROUTE,      // routed_elsewhere done
	X_OPEN,       // DatabaseHandler made and reset
	X_BODY,       // the request body decoded (JSON -> MsgPack)
	X_MSET,       // get_mset returned
	X_OBJ,        // the response object built, write_http_response called
	X_SER,        // the body serialized (MsgPack -> JSON)
	X_METRIC,     // the per-request latency summary observed
	X_EMIT,       // the headers set and the writer ended
	X_HEND,       // SearchService::handle about to return
	X_ERR,        // on_error entered (the exception reached the seam)
	X_ERRD,       // on_error done (the error response emitted)
	X_DTOR0,      // ~Request entered
	X_DTOR1,      // ~Request done (the watchdog cleaned)
	L_IN,         // the access log called the inner handle
	L_OUT,        // the inner handle returned to the access log
	X_HITS,       // search_view: the hits' documents read and built
	// the engine seam (DatabaseHandler)
	M_SCHEMA = 60,  // get_mset: get_schema done
	M_DSL,          // get_mset: the query built (QueryDSL, mlt::resolve)
	M_PREP,         // get_mset: engine::prepare done
	M_PIN,          // search_batch: the shards pinned
	M_ENG,          // search_batch: engine_for_read done
	M_SRCH,         // search_batch: engine::search returned
	D_SCHEMA = 70,  // get_prefixed_term_id: get_schema done
	D_TERM,         // get_prefixed_term_id: the term built
	D_PIN,          // find_docid_term: the shard pinned
	D_FIND,         // find_docid_term: find_key returned
	D_THROW,        // find_docid_term: about to throw doc_not_found
	// engine-stage-split: inside M_ENG>M_SRCH
	E_SEARCH = 80,  // engine::search entered (src/engine/search.cc), before the census
	E_RUN,          // strata's run entered (src/engine/strata/search.cc)
	E_VIEW0,        // Shard::view: before strata's readers->acquire
	E_VIEW1,        // Shard::view: acquire returned
	E_VIEWS,        // hold: every shard's view taken
	E_SNAP,         // hold: prospect's multi_snapshot built
	E_HOLD,         // hold returned (scopes: term tables and plans)
	E_TASK0,        // run: before prospect's search_task
	E_TASK1,        // run: search_task returned
	E_OUT,          // run: the result built
	E_BLD0,         // build callback entered (Xapiand's build of one segment's scorer)
	E_BLD1,         // build callback returned
	// prospect (patched headers)
	P_SHARD0 = 96,  // shards.hh search_task: one shard's segments start
	P_SHARD1,       // that shard's search_task returned
	P_SEG0,         // searcher.hh: a segment's build starts
	P_SEG1,         // the segment's scorer built (live wrap, seed)
	P_ONE0,         // one-segment path: top_k_task starts
	P_ONE1,         // one-segment path: top_k_task returned
	P_CNT0,         // a segment's exact_count starts
	P_CNT1,         // exact_count returned
	P_ITER0,        // a segment's count_task / collect starts
	P_ITER1,        // its count_task / collect returned
	P_FIN,          // the collector's finish
	P_TERM0,        // term_table::column: the per-segment term lookups start
	P_TERM1,        // they returned
	P_EXH0,         // shards.hh: exhaustive_search starts
	P_EXH1,         // exhaustive_search returned
	// X (alpha.11's src/engine/xapian/search.cc)
	XE_RUN = 120,   // run entered
	XE_ENQ,         // the Enquire set up (before prepare_mset)
	XE_PREP,        // prepare_mset returned
	XE_MSET,        // get_mset returned
	XE_OUT,         // the result built
};

struct Rec {
	std::uint64_t ns;
	std::uint32_t id;
	std::uint16_t point;
	std::uint16_t thread;
};

struct Area {
	std::atomic<std::uint64_t> n;
	std::uint64_t cap;
	Rec recs[1];
};

// The points XAPIAND_QFC_POINTS names (comma-separated numbers or lo-hi ranges), every point when unset.
inline bool* points() noexcept {
	static bool on[256];
	static const bool init = [] {
		const char* spec = std::getenv("XAPIAND_QFC_POINTS");
		for (auto& b : on) { b = spec == nullptr || *spec == '\0'; }
		for (const char* c = spec; c != nullptr && *c != '\0';) {
			char* end = nullptr;
			long lo = std::strtol(c, &end, 10), hi = lo;
			if (end == c) { break; }
			if (*end == '-') { c = end + 1; hi = std::strtol(c, &end, 10); }
			for (long i = lo; i <= hi && i < 256; ++i) { if (i >= 0) { on[i] = true; } }
			c = *end == ',' ? end + 1 : end;
		}
		return true;
	}();
	(void)init;
	return on;
}

// Nanoseconds on CLOCK_MONOTONIC's timeline (latstamp's), at mach_absolute_time's resolution.
inline std::uint64_t now_ns() noexcept {
	static const std::uint64_t offset = [] {
		timespec ts;
		::clock_gettime(CLOCK_MONOTONIC, &ts);
		const std::uint64_t mono = static_cast<std::uint64_t>(ts.tv_sec) * 1000000000u + static_cast<std::uint64_t>(ts.tv_nsec);
		return mono - ::clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
	}();
	return ::clock_gettime_nsec_np(CLOCK_UPTIME_RAW) + offset;
}

inline Area* area() noexcept {
	static Area* const a = []() -> Area* {
		const char* path = std::getenv("XAPIAND_QFC_STAMPS");
		if (path == nullptr || *path == '\0') { return nullptr; }
		constexpr std::size_t cap = std::size_t{1} << 22;
		const std::size_t bytes = offsetof(Area, recs) + cap * sizeof(Rec);
		const int fd = ::open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);
		if (fd < 0) { return nullptr; }
		if (::ftruncate(fd, static_cast<off_t>(bytes)) != 0) { ::close(fd); return nullptr; }
		void* p = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		::close(fd);
		if (p == MAP_FAILED) { return nullptr; }
		auto* out = static_cast<Area*>(p);
		out->cap = cap;
		return out;
	}();
	return a;
}

inline std::uint32_t& current() noexcept { thread_local std::uint32_t id = 0; return id; }

inline std::uint16_t thread_no() noexcept {
	static std::atomic<std::uint16_t> next{0};
	thread_local const std::uint16_t no = static_cast<std::uint16_t>(next.fetch_add(1, std::memory_order_relaxed) + 1);
	return no;
}

inline void stamp(std::uint16_t point) noexcept {
	Area* a = area();
	if (a == nullptr || !points()[point & 255]) { return; }
	const std::uint64_t ns = now_ns();
	const auto i = a->n.fetch_add(1, std::memory_order_relaxed);
	if (i >= a->cap) { return; }
	a->recs[i] = Rec{ns, current(), point, thread_no()};
}

// A request starts on this thread: its stamps carry the next id.
inline void begin() noexcept {
	static std::atomic<std::uint32_t> next{0};
	if (area() != nullptr) { current() = next.fetch_add(1, std::memory_order_relaxed) + 1; }
}

}  // namespace qfc
