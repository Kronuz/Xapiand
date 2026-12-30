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
	M_STOP,         // get_mset: the other indexes' stop words checked (N11's split)
	M_QDSL,         // get_mset: QueryDSL made, the body's sorter built
	M_MKQ,          // get_mset: the query object taken (the body's) or made (make_dsl_query)
	M_MLT,          // get_mset: mlt::resolve done (get_query follows, then M_DSL)
	D_SCHEMA = 70,  // get_prefixed_term_id: get_schema done
	D_TERM,         // get_prefixed_term_id: the term built
	D_PIN,          // find_docid_term: the shard pinned
	D_FIND,         // find_docid_term: find_key returned
	D_THROW,        // find_docid_term: about to throw doc_not_found
	M_CALL = 80,    // get_mset: offset, limit, sorter, collapse set; the inner get_mset called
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
	if (a == nullptr) { return; }
	timespec ts;
	::clock_gettime(CLOCK_MONOTONIC, &ts);
	const auto i = a->n.fetch_add(1, std::memory_order_relaxed);
	if (i >= a->cap) { return; }
	a->recs[i] = Rec{static_cast<std::uint64_t>(ts.tv_sec) * 1000000000u + static_cast<std::uint64_t>(ts.tv_nsec),
		current(), point, thread_no()};
}

// A request starts on this thread: its stamps carry the next id.
inline void begin() noexcept {
	static std::atomic<std::uint32_t> next{0};
	if (area() != nullptr) { current() = next.fetch_add(1, std::memory_order_relaxed) + 1; }
}

}  // namespace qfc
