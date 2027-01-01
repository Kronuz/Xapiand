/*
 * Copyright © 2026 Germán Méndez Bravo (Kronuz)
 * Copyright (c) 2015-2019 Dubalu LLC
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

#include "search_views.h"

#include "config.h"                         // for XAPIAND_LUA

#include <algorithm>                        // for std::min
#include <cassert>                          // for assert
#include <cstdint>                          // for std::uint8_t, std::uint32_t
#include <charconv>                         // for std::from_chars (indent param)
#include <errno.h>                          // for errno
#include <exception>                        // for std::exception
#include <functional>                       // for std::function
#include <atomic>                           // for std::atomic
#include <optional>                         // for std::optional
#include <signal.h>                         // for SIGTERM
#include <sysexits.h>                       // for EX_SOFTWARE
#include <syslog.h>                         // for LOG_WARNING, LOG_ERR, LOG...
#include <utility>                          // for std::move

#ifdef XAPIAND_LUA
#include <lua.h>                              // for LUA_VERSION_MAJOR, LUA_VERSION_MINOR
#endif
#include "cppcodec/base64_rfc4648.hpp"      // for cppcodec::base64_rfc4648
#include "cluster/deadline.h"              // for cluster::request_budget, cluster::share
#include "cluster/fan_out.h"               // for cluster::HitDocument
#include "cluster/server.h"                 // for cluster::ServerMember
#include "cluster/tombstone.h"              // for cluster::tombstone_holders
#include "database/handler.h"               // for DatabaseHandler, DocIndexer
#include "database/wide_search.h"           // for wide_search::resolve
#include "engine/host_asio.h"               // for engine::AsioHost
#include "engine/census.h"                  // for ENGINE_CENSUS_REQUEST
#include "engine/error.h"                   // for engine::Error
#include "engine/host.h"                    // for engine::sleep_for
#include "database/utils.h"                 // for query_field_t
#include "more_like_this.h"                 // for mlt::Similar
#include "database/pool.h"                  // for DatabasePool
#include "database/shard_group.h"           // for NotLeader
#include "database/schema.h"                // for Schema
#include "database/index_delete.h"           // for index_delete::run, index_delete::met, index_delete::gone, IndexGates
#include "endpoint.h"                       // for Endpoints, Endpoint
#include "epoch.hh"                         // for epoch::now
#include "error.hh"                         // for error:name, error::description
#include "exception_engine.h"               // for Exception, SerializationError
#include "field_parser.h"                   // for FieldParser, FieldParserError
#include "hashes.hh"                        // for hhl
#include "http_utils.h"                     // for catch_http_errors
#include "index_path.h"                     // for index_path::reserved
#include "http_accept.h"                    // for http::AcceptCache (content negotiation)
#include "http_asio.h"                      // for http::HttpAsioService (the reactors' admission gates)
#include "http_handler.h"                   // for http::ResponseWriter (Leg 2 stage 3c)
#include "http_router.h"                    // for http::MethodRouter (Leg 2 stage 3c-6)
#include "search_service.h"             // for SearchService (Leg 2 stage 3c)
#include "io.hh"                            // for close, write, unlink
#include "log.h"                            // for L_CALL, L_ERR, LOG_DEBUG
#include "logger.h"                         // for Logging
#include "manager.h"                        // for XapiandManager
#include "server/http_relay.h"              // for relayed, relayed_group, relayed_deadline
#include "metrics.h"                        // for Metrics::metrics
#include "mime_types.h"                    // for mime_type
#include "msgpack.h"                        // for MsgPack, msgpack::object
#include "engine/query.h"                   // for engine::Query
#include "aggregations/aggregations.h"      // for AggregationMatchSpy
#include "node.h"                           // for Node::local_node
#include "index_pattern.h"                   // for index_pattern::expand
#include "opts.h"                           // for opts::*
#include "package.h"                        // for Package::*
#include "phf.hh"                           // for phf::*
#include "rapidjson/document.h"             // for Document
#include "reserved/aggregations.h"          // for RESERVED_AGGS_*
#include "reserved/fields.h"                // for RESERVED_*
#include "reserved/query_dsl.h"             // for RESERVED_QUERYDSL_*
#include "reserved/schema.h"                // for RESERVED_SCHEMA
#include "response.h"                       // for RESPONSE_*
#include "serialize.h"                      // for Serialize::boolean
#include "xapiand_strings.hh"                       // for strings::from_delta
#include "system.hh"                        // for check_compiler, check_OS, check_architecture


// #undef L_DEBUG
// #define L_DEBUG L_GREY
// #undef L_CALL
// #define L_CALL L_STACKED_DIM_GREY
// #undef L_CONN
// #define L_CONN L_GREEN
// #undef L_HTTP
// #define L_HTTP L_RED
// #undef L_HTTP_WIRE
// #define L_HTTP_WIRE L_ORANGE
// #undef L_HTTP_PROTO
// #define L_HTTP_PROTO L_TEAL


#define QUERY_FIELD_PRIMARY    (1 << 0)
#define QUERY_FIELD_WRITABLE   (1 << 1)
#define QUERY_FIELD_COMMIT     (1 << 2)
#define QUERY_FIELD_SEARCH     (1 << 3)
#define QUERY_FIELD_ID         (1 << 4)
#define QUERY_FIELD_TIME       (1 << 5)
#define QUERY_FIELD_PERIOD     (1 << 6)
#define QUERY_FIELD_VOLATILE   (1 << 7)
#define QUERY_FIELD_OFFSET     (1 << 8)

#define DEFAULT_INDENTATION 2


static const std::string eol("\r\n");


// Content negotiation helpers, lifted off HttpClient `this` so the forthcoming
// SearchService can negotiate without an HttpClient (Leg 2 stage 2a). They use
// only `request` (content negotiation caches live in the framework now), so they are file-scope free
// functions; forward-declared here because the views below call them before their
// definitions (and they call one another out of order).
static const ct_type_t& resolve_ct_type(Request& request, const std::vector<const ct_type_t*>& ct_types);
static const ct_type_t& resolve_ct_type(Request& request, const ct_type_t& ct_type = no_type);
static const ct_type_t* is_acceptable_type(const ct_type_t& ct_type_pattern, const ct_type_t* ct_type);
static const ct_type_t* is_acceptable_type(const ct_type_t& ct_type_pattern, const std::vector<const ct_type_t*>& ct_types);
template <typename T>
static const ct_type_t& get_acceptable_type(Request& request, const T& ct);

// More request-only helpers lifted off HttpClient `this` (Leg 2 stage 2b/2c): URL +
// query parsing. They read/write only their `request` argument, so they are file-scope
// free functions too; forward-declared here because they are used above their
// definitions (e.g. prepare(), write_http_response).
static void url_resolve(Request& request);
static query_field_t query_field_maker(Request& request, int flags);
static std::optional<mlt::Similar> similar_maker(Request& request);
static int write_levels(Request& request, const query_field_t& query_field);

// The DB-bound prep helpers lifted off HttpClient `this` (Leg 2 stage 3a). They
// touch only their `request` argument plus the manager/DB singletons -- never any
// HttpClient/connection state -- so they are file-scope free functions, the seam
// the forthcoming SearchService shares. Forward-declared here because the views
// above call them before their definitions.
static MsgPack node_obj();
static task::task<MsgPack> retrieve_database(Request& request, const query_field_t& query_field, std::string_view selector);
static task::task<std::vector<std::string>> expand_paths(Request& request, bool patterns);
static task::task<size_t> resolve_index_endpoints(Request& request, const query_field_t& query_field, const MsgPack* settings = nullptr, bool creates = false, std::vector<cluster::ShardReplicas>* recorded = nullptr);

// The request's one deadline (docs/mechanisms/request-deadline.md): request_budget from when its body is complete,
// its arrival for a buffered body and its last chunk for a streamed one, whose transfer is the client's time. A
// relayed request runs by its relay's, never a fresh one: its relayer waits no longer. Every wait on its path takes a
// share of what remains.
static std::chrono::steady_clock::time_point
deadline_of(const Request& request)
{
	if (request.http_req != nullptr) {
		if (const auto relay = relayed_deadline(*request.http_req)) {
			return *relay;
		}
	}
	return std::max(request.begins, request.received) + cluster::request_budget;
}

// The bound of the waits the request makes: its deadline.
cluster::WaitBound
bound_of(const Request& request)
{
	return cluster::WaitBound{deadline_of(request)};
}

// The bound of one part of a stream (a RESTORE's or a bulk's): request_budget from now, made once where the part
// starts, at the relayer for a relayed part; the stream as a whole outlasts one budget.
cluster::WaitBound
part_of(const Request& /*request*/)
{
	return cluster::WaitBound{std::chrono::steady_clock::now() + cluster::request_budget};
}

// The response/transport helpers lifted off HttpClient `this` (Leg 2 stage 3b). The
// response is formatted from `request` state (content negotiation, serialization) and
// emitted through the library's ResponseWriter, which frames the bytes and applies the
// negotiated Content-Encoding. Forward-declared here since prepare()/views call them above.
static void write_status_response(Request& request, enum http_status status, const std::string& message = "", std::optional<engine::rev> current_version = std::nullopt);
static void write_document_not_found(Request& request);
static void write_http_response(Request& request, enum http_status status, const MsgPack& obj = MsgPack(), const std::string& location = "", const ct_type_t& ct_type = no_type);

// The ~23 endpoint views lifted off HttpClient `this` (Leg 2 stage 3c-3). Their
// bodies use only their `request` argument + the file-scope helpers above +
// the manager/DB singletons -- no HttpClient/connection state -- so they are
// free functions, dispatched through a plain function pointer (Request::view is
// now `void(*)(Request&)`). This is what SearchService::handle() will call.
// Forward-declared here because prepare() takes their address before their defs.
static task::task<void> metrics_view(Request& request);
static task::task<void> info_view(Request& request);
static task::task<void> retrieve_metadata_view(Request& request);
static task::task<void> write_metadata_view(Request& request);
static task::task<void> update_metadata_view(Request& request);
static task::task<void> delete_metadata_view(Request& request);
static task::task<void> document_exists_view(Request& request);
static task::task<void> retrieve_document_view(Request& request);
static task::task<void> write_document_view(Request& request);
static task::task<void> update_document_view(Request& request);
static task::task<void> delete_document_view(Request& request);
static task::task<void> dump_document_view(Request& request);
static task::task<void> database_exists_view(Request& request);
static task::task<void> retrieve_database_view(Request& request);
static task::task<void> write_database_view(Request& request);
static task::task<void> delete_database_view(Request& request);
static task::task<void> dump_database_view(Request& request);
static task::task<void> restore_database_view(Request& request);
static task::task<void> check_database_view(Request& request);
static task::task<void> commit_database_view(Request& request);
static task::task<void> search_view(Request& request);
static task::task<void> count_view(Request& request);
static task::task<void> flush_view(Request& request);
static task::task<void> quit_view(Request& request);
static task::task<std::optional<std::size_t>> document_shard(Request& request, const std::vector<cluster::ShardReplicas>& recorded);
static task::task<bool> routed_elsewhere(Request& request, const std::vector<cluster::ShardReplicas>& recorded, std::optional<std::size_t> shard, bool to_leader = false);
static std::optional<std::size_t> relayed_shard(const Request& request, const std::vector<cluster::ShardReplicas>& recorded);
static task::task<std::optional<std::vector<MsgPack>>> fan_view(Request& request, const std::vector<cluster::ShardReplicas>& recorded, bool read);
// The shard an index view (its schema and settings) routes by: its first, which every record has.
static std::optional<std::size_t> index_shard(const std::vector<cluster::ShardReplicas>& recorded) {
	return recorded.empty() ? std::nullopt : std::optional<std::size_t>{0};
}


// A read's flags (D248): the follower read barrier (DB_LINEARIZABLE) unless the client asked read=prefix.
static int
read_flags(const query_field_t& query_field)
{
	return DB_OPEN | (query_field.primary ? DB_LINEARIZABLE : 0);
}


// A read view's first read at this holder, which takes its barrier (D248): the barrier's refusal (NotLeader: no leader
// heard, or this replica not caught up by half the request's bound) comes back in `refused`; any other error raises.
template <typename T>
struct FirstRead {
	std::optional<T> value;
	std::exception_ptr refused;
};

template <typename T>
static task::task<FirstRead<T>>
first_read(task::task<T> read)
{
	FirstRead<T> out;
	try {
		out.value.emplace(co_await std::move(read));
	} catch (const NotLeader&) {
		out.refused = std::current_exception();
	}
	co_return out;
}

static task::task<void> read_at_leader(Request& request, const std::vector<cluster::ShardReplicas>& recorded, std::optional<std::size_t> shard, std::exception_ptr refused);


// Available commands

#define METHODS_OPTIONS() \
	OPTION(DELETE,   "delete") \
	OPTION(GET,      "get") \
	OPTION(HEAD,     "head") \
	OPTION(POST,     "post") \
	OPTION(PUT,      "put") \
	OPTION(CONNECT,  "connect") \
	OPTION(OPTIONS,  "options") \
	OPTION(TRACE,    "trace") \
	OPTION(PATCH,    "patch") \
	OPTION(PURGE,    "purge") \
	OPTION(LINK,     "link") \
	OPTION(UNLINK,   "unlink") \
	OPTION(CHECK,    "check") \
	OPTION(CLOSE,    "close") \
	OPTION(COMMIT,   "commit") \
	OPTION(COPY,     "copy") \
	OPTION(COUNT,    "count") \
	OPTION(DUMP,     "dump") \
	OPTION(FLUSH,    "flush") \
	OPTION(INFO,     "info") \
	OPTION(LOCK,     "lock") \
	OPTION(MOVE,     "move") \
	OPTION(OPEN,     "open") \
	OPTION(QUIT,     "quit") \
	OPTION(RESTORE,  "restore") \
	OPTION(SEARCH,   "search") \
	OPTION(UNLOCK,   "unlock") \
	OPTION(UPDATE,   "update") \
	OPTION(UPSERT,   "upsert")


constexpr static auto http_methods = phf::make_phf({
	#define OPTION(name, str) hhl(str),
	METHODS_OPTIONS()
	#undef OPTION
});


bool is_range(std::string_view str) {
	try {
		FieldParser fieldparser(str);
		fieldparser.parse();
		return fieldparser.is_range();
	} catch (const FieldParserError&) {
		return false;
	}
}


// The id range a path ends in (`2..4`, `a..z`), or empty. The path parser reads the last `.` as a selector's, so
// it hands the range over split in two (`2.` and `4`): the range is the two joined again.
std::string_view range_id(PathParser& path_parser) {
	const auto id = path_parser.get_id();
	if (id.empty()) {
		return {};
	}
	std::string_view joined = id;
	const auto slc = path_parser.get_slc();
	if (!slc.empty() && id.back() == '.' && slc.data() == id.data() + id.size() + 1) {
		joined = std::string_view(id.data(), id.size() + 1 + slc.size());
	}
	return is_range(joined) ? joined : std::string_view();
}


bool can_preview(const ct_type_t& ct_type) {
	#define CONTENT_TYPE_OPTIONS() \
		OPTION("application/eps") \
		OPTION("application/pdf") \
		OPTION("application/postscript") \
		OPTION("application/x-bzpdf") \
		OPTION("application/x-eps") \
		OPTION("application/x-gzpdf") \
		OPTION("application/x-pdf") \
		OPTION("application/x-photoshop") \
		OPTION("application/photoshop") \
		OPTION("application/psd")

	constexpr static auto _ = phf::make_phf({
		#define OPTION(ct) hhl(ct),
		CONTENT_TYPE_OPTIONS()
		#undef OPTION
	});
	switch (_.fhhl(ct_type.to_string())) {
		#define OPTION(ct) case _.fhhl(ct):
		CONTENT_TYPE_OPTIONS()
		#undef OPTION
			return true;
		default:
			return ct_type.first == "image";
	}
}


/*
 *  _   _ _   _
 * | | | | |_| |_ _ __
 * | |_| | __| __| '_ \
 * |  _  | |_| |_| |_) |
 * |_| |_|\__|\__| .__/
 *               |_|
 */








// The verbs the route table answers, for OPTIONS' Allow header.
static constexpr const char* ALLOWED_METHODS = "GET, POST, PUT, PATCH, UPDATE, UPSERT, DELETE, HEAD, OPTIONS, SEARCH, COUNT, INFO, COMMIT, DUMP, RESTORE, CHECK, FLUSH, QUIT";


static constexpr std::size_t REQUEST_SUMMARIES_CAP = 64;   // (method, status) pairs a reactor keeps; a few are used
static std::atomic<std::size_t> request_summary_finds{0};

std::size_t
request_caches::summaries_found() noexcept
{
	return request_summary_finds.load(std::memory_order_relaxed);
}

// The latency summary of a (method, status) pair: found in its family (Family::Add, under the family's lock) once per
// reactor, then kept. A family's children live as long as it does, and Metrics' family lives for the process.
static prometheus::Summary&
requests_summary(std::string_view method, int status)
{
	struct Child {
		int status;
		std::string method;
		prometheus::Summary* summary;
	};
	thread_local std::vector<Child> children;
	for (const auto& child : children) {
		if (child.status == status && child.method == method) {
			return *child.summary;
		}
	}
	if (children.size() >= REQUEST_SUMMARIES_CAP) {
		children.clear();
	}
	request_summary_finds.fetch_add(1, std::memory_order_relaxed);
	auto& summary = Metrics::metrics().xapiand_http_requests_summary.Add({
		{"method", std::string(method)},
		{"status", std::to_string(status)},
	}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5);
	children.push_back({status, std::string(method), &summary});
	return summary;
}


// Emit a response through the generic HTTP library's ResponseWriter (Leg 2 stage
// 3c). Mirrors the header set http_response() produces on the legacy path, minus
// Content-Length + Connection, which the library's Writer frames itself (and the
// status line/reason). Sets the same request.response bookkeeping so the error
// handling (handled_errors' "already wrote something" check) behaves identically.
static void
emit_via_writer(Request& request, enum http_status status, const std::string& body, const std::string& location, const std::string& ct_type, const std::string& ct_encoding, bool options)
{
	auto& writer = *request.response_writer;

	assert(request.response_status == static_cast<http_status>(0));
	request.response_status = status;
	request.ends = std::chrono::steady_clock::now();

	// The per-request HTTP latency summary, keyed by method and status, observed at the one emission point.
	requests_summary(request.http_req != nullptr ? std::string_view(request.http_req->method) : std::string_view(), static_cast<int>(status))
		.Observe(std::chrono::duration_cast<std::chrono::nanoseconds>(request.ends - request.begins).count() / 1e9);

	writer.status(static_cast<int>(status));

	writer.set_header("Server", Package::STRING);

	if (request.human) {
		writer.set_header("Response-Time", strings::from_delta(std::chrono::duration_cast<std::chrono::nanoseconds>(request.ends - request.begins).count()));
		if (request.ready >= request.processing) {
			writer.set_header("Operation-Time", strings::from_delta(std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count()));
		}
	} else {
		writer.set_header("Response-Time", strings::format("{}", std::chrono::duration_cast<std::chrono::nanoseconds>(request.ends - request.begins).count() / 1e9));
		if (request.ready >= request.processing) {
			writer.set_header("Operation-Time", strings::format("{}", std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count() / 1e9));
		}
	}

	if (options) {
		writer.set_header("Allow", ALLOWED_METHODS);
	}
	if (request.retry_after != 0) {
		writer.set_header("Retry-After", std::to_string(request.retry_after));
	}
	if (!location.empty()) {
		writer.set_header("Location", location);
	}
	if (!ct_type.empty()) {
		writer.set_header("Content-Type", ct_type);
	}
	if (!ct_encoding.empty()) {
		writer.set_header("Content-Encoding", ct_encoding);
	}

	if (request.method == HTTP_HEAD) {
		// A HEAD response has no body (RFC 9110 9.3.2): it names the length the GET would send.
		writer.set_header("Content-Length", std::to_string(body.size()));
		writer.end();
		return;
	}

	writer.write(body);
	writer.end();
	request.response_size += body.size();
}


// The single response emit point (Leg 2 stage 3c): the request is served through an
// http::HttpConnection, so the response is framed by the library's ResponseWriter.
// The `mode` flags carry which response parts apply (Content-Type / Content-Encoding /
// Allow-for-OPTIONS); the Writer owns Content-Length + Connection + the status line.
static void
emit_response(Request& request, enum http_status status, int mode, const std::string& body = "", const std::string& location = "", const std::string& ct_type = "application/json; charset=UTF-8", const std::string& ct_encoding = "", size_t content_length = 0)
{
	(void)content_length;  // the Writer derives Content-Length from the body it frames
	emit_via_writer(request, status, body, location, (mode & HTTP_CONTENT_TYPE_RESPONSE) != 0 ? ct_type : std::string(), (mode & HTTP_CONTENT_ENCODING_RESPONSE) != 0 ? ct_encoding : std::string(), (mode & HTTP_OPTIONS_RESPONSE) != 0);
}


















// HTTP parser callbacks.

















// The per-header processing lifted out of on_header_value (Leg 2 stage 3c): fills
// request state (accept / accept-encoding via the LRU caches, content-type, the
// Expect flag, and the method-override verbs) from one header name/value. A free
// function so SearchService::handle() can replay it over http::Request.headers
// exactly as the parser callback does. An invalid method override sets
// request.parser.http_errno (the same object on_header_value already writes).
static void
process_header(Request& request, std::string_view header_name, std::string_view header_value)
{
		constexpr static auto _ = phf::make_phf({
			hhl("expect"),
			hhl("100-continue"),
			hhl("content-type"),
			hhl("accept"),
			hhl("http-method-override"),
			hhl("x-http-method-override"),
		});

		switch (_.fhhl(header_name)) {
			case _.fhhl("expect"):
			case _.fhhl("100-continue"):
				// Respond with HTTP/1.1 100 Continue
				request.expect_100 = true;
				break;

			case _.fhhl("content-type"):
				request.ct_type = ct_type_t(header_value);
				break;

			case _.fhhl("accept"): {
				// Parse + cache the Accept header with the framework negotiator
				// (http::AcceptCache does the generic RFC 7231 parsing + LRU caching we
				// used to hand-roll). Build Xapiand's ct_type_t accept_set from the parsed
				// items, reading the custom ";indent" rendering hint off each item's
				// parameters. Only the ct_type_t + indent mapping is Xapiand's now.
				static http::AcceptCache accept_cache;
				auto parsed = accept_cache.get(strings::lower(header_value));
				accept_set_t set;
				for (const auto& item : parsed->items()) {
					// Content-type ranges are always "type/subtype"; skip a token-only
					// item (e.g. a bare "*", which is malformed for Accept) so the set
					// matches what the old type/subtype parser produced. get_accepted's
					// wildcard handling expects "*/*", not a lone "*".
					if (item.subtype.empty()) { continue; }
					int indent = -1;
					auto iv = item.param("indent");
					if (!iv.empty()) {
						int n = 0;
						auto res = std::from_chars(iv.data(), iv.data() + iv.size(), n);
						if (res.ec == std::errc()) { indent = n < 0 ? 0 : (n > 16 ? 16 : n); }
					}
					set.emplace(item.order, item.q, ct_type_t(item.type, item.subtype), indent);
				}
				request.accept_set = std::move(set);
				break;
			}

			case _.fhhl("x-http-method-override"):
			case _.fhhl("http-method-override"): {
				switch (http_methods.fhhl(header_value)) {
					#define OPTION(name, str) \
					case http_methods.fhhl(str): \
						if ( \
							request.method != HTTP_POST && \
							request.method != HTTP_GET && \
							request.method != HTTP_##name \
						) { \
							THROW(ClientError, "{} header must use the POST method", repr(header_name)); \
						} \
						request.method = HTTP_##name; \
						break;
					METHODS_OPTIONS()
					#undef OPTION
					default:
						L_HTTP_PROTO("Invalid HTTP method override: {}", repr(header_value));
						break;
				}
				break;
			}
		}
}









// The longest a request runs before it yields its reactor (an estimate; docs/design/phase7c.md D2).
static constexpr std::chrono::microseconds REQUEST_SLICE{200};

// The slices a request spends light, ahead of the heavy lane, before it turns heavy (least attained service,
// docs/design/loop-scheduling.md D1), and the slices each body chunk of a streamed RESTORE gets light again (D82).
static constexpr unsigned REQUEST_LIGHT_SLICES = 8;
static constexpr unsigned REQUEST_STREAM_SLICES = DocIndexer::STREAM_SLICES;

// The URL "kinds" Xapiand's grammar classifies into: a small, fixed set of route
// keys the declarative table is registered under. They are internal routing tokens
// (never user-facing paths), so they are zero-copy constants and cost no allocation
// per request.
static constexpr std::string_view K_DB      = "/db";        // a database / collection (no id, no command)
static constexpr std::string_view K_DOC     = "/doc";       // a document (a trailing id)
static constexpr std::string_view K_META    = "/meta";      // a metadata command (":command", no id)
static constexpr std::string_view K_SEARCH  = "/search";    // GET of a range id -> a search shortcut
static constexpr std::string_view K_METRICS = "/metrics";   // GET ":metrics" at the root


// Map an HTTP method enum to the lowercase token the route table is keyed by (the
// same names the METHODS_OPTIONS command table uses). Returns empty for a method not
// in that table -- the lookup then misses and the caller answers 405.
static std::string_view
method_token(enum http_method method)
{
	switch (method) {
		#define OPTION(name, str) \
		case HTTP_##name: return str;
		METHODS_OPTIONS()
		#undef OPTION
		default:
			return {};
	}
}


// The method as a request spells it ("PUT"): what a script reads in `_method`.
static std::string_view
method_name(enum http_method method)
{
	switch (method) {
		#define OPTION(name, str) \
		case HTTP_##name: return #name;
		METHODS_OPTIONS()
		#undef OPTION
		default:
			return {};
	}
}


// Classify a request's URL shape into a route key. This is the whole of Xapiand's
// URL grammar the router needs: PathParser has already tokenized the ":command" and
// ".selector" sub-syntax (which the views read directly), leaving three structural
// cases -- a document (trailing id), a command (":command" with no id), or a database
// (neither) -- plus GET's two sub-forms (a range id is a search; ":metrics" at the
// root is the metrics endpoint).
static std::string_view
route_key(enum http_method method, std::string_view id, std::string_view cmd, bool has_pth, bool range)
{
	if (!id.empty()) {
		if (method == HTTP_GET && range) { return K_SEARCH; }
		return K_DOC;
	}
	if (!cmd.empty()) {
		if (method == HTTP_GET && !has_pth && cmd == ":metrics") { return K_METRICS; }
		return K_META;
	}
	return K_DB;
}


// The declarative route table: (method, URL-kind) -> view, backed by the generic
// radix router in Kronuz/http (http::MethodRouter). Built once, on first use. This is
// what prepare()'s hand-rolled method + URL switch collapses into.
//
// A verb that ignores the metadata axis (search/count/info/head/commit/dump/restore/
// check/flush/quit all key only on whether an id is present) registers its no-id
// view under K_META as well as K_DB, so a stray ":command" folds to the same view the
// old switch produced -- exact behavioral parity. A (method, kind) pair left
// unregistered is answered 405, the same status the old switch's fall-through gave.
static const http::MethodRouter<view_function>&
search_routes()
{
	static const http::MethodRouter<view_function> router = [] {
		http::MethodRouter<view_function> r;
		auto add = [&r](std::string_view method, std::initializer_list<std::string_view> kinds, view_function view) {
			for (auto kind : kinds) { r.add(method, kind, view); }
		};

		// Query verbs (a command folds to the no-id view).
		add("search", {K_DB, K_META}, &search_view);
		add("count",  {K_DB, K_META}, &count_view);
		add("info",   {K_DB, K_DOC, K_META}, &info_view);
		add("head",   {K_DB, K_META}, &database_exists_view);
		add("head",   {K_DOC}, &document_exists_view);

		// Reads (GET carries the metadata / metrics / range sub-forms).
		add("get", {K_DB}, &retrieve_database_view);
		add("get", {K_DOC}, &retrieve_document_view);
		add("get", {K_SEARCH}, &search_view);
		add("get", {K_META}, &retrieve_metadata_view);
		add("get", {K_METRICS}, &metrics_view);

		// Writes.
		add("post", {K_DB}, &write_document_view);
		add("put",  {K_DB}, &write_database_view);
		add("put",  {K_DOC}, &write_document_view);
		add("put",  {K_META}, &write_metadata_view);
		for (std::string_view m : {std::string_view("patch"), std::string_view("update"), std::string_view("upsert")}) {
			add(m, {K_DB}, &write_database_view);
			add(m, {K_DOC}, &update_document_view);
			add(m, {K_META}, &update_metadata_view);
		}
		add("delete", {K_DB}, &delete_database_view);
		add("delete", {K_DOC}, &delete_document_view);
		add("delete", {K_META}, &delete_metadata_view);

		// Maintenance / admin verbs (a command folds to the no-id view).
		add("commit",  {K_DB, K_META}, &commit_database_view);
		add("dump",    {K_DB, K_META}, &dump_database_view);
		add("dump",    {K_DOC}, &dump_document_view);
		add("restore", {K_DB, K_META}, &restore_database_view);
		add("restore", {K_DOC}, &write_document_view);
		add("check",   {K_DB, K_META}, &check_database_view);
		add("flush",   {K_DB, K_META}, &flush_view);
		add("quit",    {K_DB, K_META}, &quit_view);
		return r;
	}();
	return router;
}


// The request dispatch for the http::HttpConnection path (Leg 2 stage 3c): the setup
// prepare() does (keep-alive/close, content negotiation, encoding), then a
// declarative route-table lookup that selects the view (replacing prepare()'s method +
// URL switch, stage 3c-6). A few trivial verbs (OPTIONS, OPEN/CLOSE) are answered
// inline; Expect: 100-continue is left to the transport. Returns non-zero when there
// is no view to run (a terminal response was already emitted).
static int
dispatch_request(Request& request)
{


	request.received = std::chrono::steady_clock::now();

	// keep_alive already folds in the HTTP version + the Connection header
	// (http_should_keep_alive), so it is the single source for whether to close.
	request.closing = !request.keep_alive;

	if (request.accept_set.empty()) {
		if (!request.ct_type.empty()) {
			request.accept_set.emplace(0, 1.0, request.ct_type, 0);
		}
		request.accept_set.emplace(1, 1.0, any_type, 0);
	}

	url_resolve(request);

	auto id = request.path_parser.get_id();
	auto has_pth = request.path_parser.has_pth();
	auto cmd = request.path_parser.get_cmd();

	if (!cmd.empty()) {
		auto mapping = cmd;
		mapping.remove_prefix(1);
		switch (http_methods.fhhl(mapping)) {
			#define OPTION(name, str) \
			case http_methods.fhhl(str): \
				if ( \
					request.method != HTTP_POST && \
					request.method != HTTP_GET && \
					request.method != HTTP_##name \
				) { \
					THROW(ClientError, "HTTP Mappings must use GET or POST method"); \
				} \
				request.method = HTTP_##name; \
				cmd = ""; \
				break;
			METHODS_OPTIONS()
			#undef OPTION
		}
	}

	// Trivial verbs answered inline (no database work): OPTIONS
	// advertises the allowed methods, OPEN/CLOSE are unimplemented, and a method not in
	// the command table is rejected the way prepare()'s switch default did.
	switch (request.method) {
		case HTTP_OPTIONS:
			emit_response(request, HTTP_STATUS_OK, HTTP_STATUS_RESPONSE | HTTP_HEADER_RESPONSE | HTTP_OPTIONS_RESPONSE | HTTP_BODY_RESPONSE);
			return 1;
		case HTTP_OPEN:
		case HTTP_CLOSE:
			write_status_response(request, HTTP_STATUS_NOT_IMPLEMENTED);
			return 1;
		default:
			break;
	}
	if (method_token(request.method).empty()) {
		L_HTTP_PROTO("Invalid HTTP method: {}", enum_name(request.method));
		write_status_response(request, HTTP_STATUS_METHOD_NOT_ALLOWED);
		return 1;
	}

	// A body-carrying RESTORE of a whole database streams its objects (NDJSON / MsgPack)
	// rather than buffering; pick the stream mode before the body is fed. A single
	// document RESTORE (with an id) buffers like any other write.
	if (request.method == HTTP_RESTORE && id.empty() && request.has_content_length) {
		if (request.ct_type == ndjson_type || request.ct_type == x_ndjson_type) {
			request.mode = Request::Mode::STREAM_NDJSON;
		} else if (request.ct_type == msgpack_type || request.ct_type == x_msgpack_type) {
			request.mode = Request::Mode::STREAM_MSGPACK;
		}
	}

	// The declarative route-table lookup (method + URL-kind -> view). A miss is a 405 --
	// the same status prepare()'s switch produced for every unmatched method/URL shape.
	{
		http::Params params;
		auto key = route_key(request.method, id, cmd, has_pth, !range_id(request.path_parser).empty());
		if (const view_function* view = search_routes().find(method_token(request.method), key, params)) {
			request.view = *view;
		} else {
			write_status_response(request, HTTP_STATUS_METHOD_NOT_ALLOWED);
			return 1;
		}
	}


	// (Expect: 100-continue is a transport concern handled by http::HttpConnection.)

	// Reserve the body buffer up front from Content-Length -- but NOT when streaming
	// (request.http_req->body_stream set): that body is pulled in bounded chunks, so
	// reserving its full (possibly multi-gigabyte) length would defeat the point.
	bool streaming = request.http_req != nullptr && request.http_req->body_stream != nullptr;
	if (request.has_content_length && request.content_length && !streaming) {
		if (request.mode == Request::Mode::STREAM_MSGPACK) {
			request.body_unpacker().reserve_buffer(request.content_length);
		} else {
			request.raw.reserve(request.content_length);
		}
	}

	return 0;
}








static MsgPack
node_obj()
{
	L_CALL("node_obj()");

	auto local_node = Node::get_local_node();

	MsgPack obj({
		{ "name", local_node->name() },
		{ "server", {
			{ "name", Package::NAME },
			{ "url", Package::URL },
			{ "issues", Package::BUGREPORT },
			{ "version", Package::VERSION },
			{ "revision", Package::REVISION },
			{ "hash", Package::HASH },
			{ "compiler", check_compiler() },
			{ "os", check_OS() },
			{ "arch", check_architecture() },
		} },
		{ "versions", {
			{ "Xapiand", Package::REVISION.empty() ? Package::VERSION : strings::format("{}_{}", Package::VERSION, Package::REVISION) },
#ifdef XAPIAND_LUA
			{ "Lua", LUA_VERSION_MAJOR "." LUA_VERSION_MINOR },
#endif
		} },
		{ "options", {
			{ "verbosity", opts.verbosity },
			{ "processors", opts.processors },
			{ "limits", {
				// { "max_clients", opts.max_clients },
			} },
			{ "cache", {
				{ "database_pool_size", opts.database_pool_size },
				{ "schema_pool_size", opts.schema_pool_size },
				{ "scripts_cache_size", opts.scripts_cache_size },
			} },
			{ "thread_pools", {
				{ "num_shards", opts.num_shards },
				{ "num_replicas", opts.num_replicas },
				{ "num_http_servers", opts.num_http_servers },
			} },
		} },
	});

	// The node directory as the cluster side last applied it, and the root leader this node knows.
	const auto manager = XapiandManager::manager();
	if (const auto members = manager ? manager->cluster_nodes.load() : nullptr) {
		auto nodes = MsgPack::ARRAY();
		for (const auto& m : *members) {
			MsgPack node({ { "id", m.node }, { "name", m.name }, { "leader", m.leader } });
			if (!m.peer.empty()) {
				node["cluster"] = m.peer;
			}
			if (!m.root.empty()) {
				node["root"] = m.root;
			}
			nodes.push_back(std::move(node));
		}
		obj["nodes"] = std::move(nodes);
	}

	return obj;
}


// A root command the node answers itself: a verb word (`:info`) or `:metrics`; any other (`:stats`,
// `:schema`, an unknown word) is index metadata, and the root has no index.
static bool
is_node_command(std::string_view cmd)
{
	if (cmd.empty() || cmd == ":metrics") {
		return true;
	}
	cmd.remove_prefix(1);
	switch (http_methods.fhhl(cmd)) {
		#define OPTION(name, str) \
		case http_methods.fhhl(str): \
			return true;
		METHODS_OPTIONS()
		#undef OPTION
	}
	return false;
}


bool
is_node_route(PathParser& path_parser)
{
	return !path_parser.has_pth() && path_parser.get_id().empty() && is_node_command(path_parser.get_cmd());
}


MsgPack
node_info(std::string_view selector)
{
	auto manager = XapiandManager::manager();
	if (selector == "state" && manager) {
		return enum_name(manager->state.load());
	}
	auto obj = MsgPack::MAP();
	obj.update(node_obj());
	if (manager) {
		obj["state"] = enum_name(manager->state.load());
	}
	if (!selector.empty()) {
		obj = obj.select(selector);
	}
	return obj;
}


static task::task<void>
metrics_view(Request& request)
{
	L_CALL("metrics_view()");

	request.processing = std::chrono::steady_clock::now();

	auto server_info =  XapiandManager::server_metrics();
	emit_response(request, HTTP_STATUS_OK, HTTP_STATUS_RESPONSE | HTTP_HEADER_RESPONSE | HTTP_CONTENT_TYPE_RESPONSE | HTTP_CONTENT_LENGTH_RESPONSE | HTTP_BODY_RESPONSE, server_info, "", "text/plain", "", server_info.size());
	co_return;
}


static task::task<void>
document_exists_view(Request& request)
{
	L_CALL("document_exists_view()");

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE);
	std::vector<cluster::ShardReplicas> recorded;
	co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded);
	const auto shard = co_await document_shard(request, recorded);
	if (co_await routed_elsewhere(request, recorded, shard)) {
		co_return;
	}

	request.processing = std::chrono::steady_clock::now();

	DatabaseHandler db_handler(request.endpoints, bound_of(request), read_flags(query_field));   // a read creates no index
	db_handler.routed_shard = shard;

	auto first = co_await first_read(db_handler.get_docid(request.path_parser.get_id()));
	if (first.refused) {
		co_await read_at_leader(request, recorded, shard, first.refused);
		co_return;
	}
	const auto did = *first.value;
	if (did == 0) {
		write_document_not_found(request);
		co_return;
	}
	co_await db_handler.get_document(did).validate();

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_OK);
}


static task::task<void>
delete_document_view(Request& request)
{
	L_CALL("delete_document_view()");

	auto query_field = query_field_maker(request, QUERY_FIELD_WRITABLE | QUERY_FIELD_COMMIT);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, true, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const auto shard = co_await document_shard(request, recorded);
	if (co_await routed_elsewhere(request, recorded, shard)) {
		co_return;
	}

	std::string document_id(request.path_parser.get_id());

	request.processing = std::chrono::steady_clock::now();

	const auto levels = write_levels(request, query_field);
	DatabaseHandler db_handler(request.endpoints, bound_of(request), DB_CREATE_OR_OPEN | DB_WRITABLE | levels);
	db_handler.routed_shard = shard;

	co_await db_handler.delete_document(document_id, query_field.version, false);
	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, has_db_ack_none(levels) ? HTTP_STATUS_ACCEPTED : HTTP_STATUS_NO_CONTENT);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Deletion took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "delete"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


// The shard of a document request's document (docs/mechanisms/shard-groups.md, "Write routing") in an index the
// root records here: its id's, which the record's schema serializes (R-P2b); a `&docid`'s, its docid's; for a new
// document (no id) the one its relay names, else one this node is the lone voter of, else the next in turn. None with
// no record (a cluster of one, a node-local index) or for a shard path: served here, as on a single node.
static task::task<std::optional<std::size_t>>
document_shard(Request& request, const std::vector<cluster::ShardReplicas>& recorded)
{
	const auto n = recorded.size();
	if (n == 0 || request.endpoints.size() != n) {
		co_return std::nullopt;
	}
	if (n == 1) {
		co_return 0;
	}
	const auto id = request.path_parser.get_id();
	if (!id.empty()) {
		if (const auto did = to_docid(id); did != 0) {
			co_return static_cast<std::size_t>((did - 1) % n);
		}
		DatabaseHandler handler(request.endpoints, bound_of(request), DB_OPEN);
		co_return id_shard(co_await handler.get_prefixed_term_id(MsgPack(id)), n);
	}
	if (const auto k = relayed_shard(request, recorded)) {
		co_return *k;
	}
	if (auto* server = XapiandManager::manager(true)->cluster_server.get()) {
		const auto self = server->node();
		for (std::size_t k = 0; k < n; ++k) {
			if (recorded[k].replicas.size() == 1 && recorded[k].replicas.front() == self) {
				co_return k;   // served in place, no forward
			}
		}
	}
	static std::atomic<std::size_t> next{0};
	co_return next.fetch_add(1, std::memory_order_relaxed) % n;
}


// A client's streamed body as the router reads it: the view's own chunks, in order, on the connection's loop.
class StreamReader final : public cluster::BodyReader {
public:
	explicit StreamReader(Request& request) : request_(request) {
		const auto declared = request.http_req->header("Content-Length");
		std::from_chars(declared.data(), declared.data() + declared.size(), length_);
	}
	std::uint64_t length() const override { return length_; }
	task::task<bool> read(std::string& chunk) override { co_return co_await request_.read_chunk(chunk); }

private:
	Request& request_;
	std::uint64_t length_ = 0;
};


// A test's switches (tests/test_relay_deadline_http.py), each "PREFIX=MS[,PREFIX=MS...]" matched against the id of
// the document a write names: XAPIAND_ROUTED_WRITE_LEFT routes a write at its receiving node only once MS remain of
// its deadline; XAPIAND_RELAYED_WRITE_DELAY makes a relayed write's serving node wait MS under its request's
// deadline before writing, busy past it, as a refused schema offer retries until it.
static std::vector<std::pair<std::string, std::chrono::milliseconds>>
test_switch(const char* name)
{
	std::vector<std::pair<std::string, std::chrono::milliseconds>> out;
	const char* text = std::getenv(name);
	for (std::string_view rest = text != nullptr ? text : ""; !rest.empty();) {
		const auto comma = rest.find(',');
		const auto entry = rest.substr(0, comma);
		rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
		if (const auto eq = entry.find('='); eq != std::string_view::npos) {
			out.emplace_back(std::string(entry.substr(0, eq)), std::chrono::milliseconds(std::strtoull(std::string(entry.substr(eq + 1)).c_str(), nullptr, 10)));
		}
	}
	return out;
}

static std::optional<std::chrono::milliseconds>
switched(const std::vector<std::pair<std::string, std::chrono::milliseconds>>& entries, std::string_view id)
{
	for (const auto& [prefix, ms] : entries) {
		if (!id.empty() && id.starts_with(prefix)) {
			return ms;
		}
	}
	return std::nullopt;
}

static task::task<void>
routed_write_left(Request& request)
{
	static const auto entries = test_switch("XAPIAND_ROUTED_WRITE_LEFT");
	if (const auto left = entries.empty() ? std::nullopt : switched(entries, request.path_parser.get_id())) {
		const auto wait = deadline_of(request) - *left - std::chrono::steady_clock::now();
		if (wait > std::chrono::steady_clock::duration::zero()) {
			co_await engine::sleep_for(wait);   // on the host's timers
		}
	}
}

static task::task<void>
relayed_write_delay(Request& request)
{
	static const auto entries = test_switch("XAPIAND_RELAYED_WRITE_DELAY");
	if (entries.empty() || request.http_req == nullptr || !relayed(*request.http_req)) {
		co_return;
	}
	if (const auto delay = switched(entries, request.path_parser.get_id())) {
		const auto now = std::chrono::steady_clock::now();
		const auto deadline = bound_of(request).deadline();
		const auto until = std::min(now + *delay, deadline);
		if (until > now) {
			co_await engine::sleep_for(until - now);
		}
		if (now + *delay > deadline) {
			throw engine::Error(engine::errc::busy, "A test's delay of this relayed write outlasted its deadline");
		}
	}
}


// D8 (docs/mechanisms/shard-groups.md, "Write routing"): a request for `shard` of the record at a node that does not
// lead its group goes to the leader, one forward with a fresh hint and at most two with a stale one; true once
// answered. A read stays at a holder unless `to_leader` (read_at_leader). A relayed request is served here, never
// relayed again, and so is one with no shard (document_shard).
static task::task<bool>
routed_elsewhere(Request& request, const std::vector<cluster::ShardReplicas>& recorded, std::optional<std::size_t> shard, bool to_leader)
{
	auto* hreq = request.http_req;
	if (!shard || hreq == nullptr || relayed(*hreq)) {
		co_return false;
	}
	auto* server = XapiandManager::manager(true)->cluster_server.get();
	const auto index = std::string(unsharded_path(request.endpoints[0].path).first);
	if (server == nullptr || node_local(index)) {
		co_return false;
	}
	cluster::rpc::Relayed relay;
	relay.verb = hreq->method;
	relay.path = hreq->path;
	relay.query = hreq->query;
	relay.content_type = std::string(hreq->content_type());
	relay.accept = std::string(hreq->header("Accept"));
	co_await routed_write_left(request);
	const auto home = task::current();
	const auto deadline = deadline_of(request);
	std::optional<cluster::Routed> routed;
	if (hreq->body_stream != nullptr) {
		StreamReader body(request);
		routed = co_await server->route_stream(recorded[*shard], std::move(relay), body, deadline);
	} else {
		const bool read = !to_leader && (request.method == HTTP_GET || request.method == HTTP_HEAD);
		routed = co_await server->route(recorded[*shard], read, std::move(relay), hreq->body, deadline);
	}
	co_await task::schedule_on{home};
	if (!routed) {
		co_return false;
	}
	const auto status = static_cast<enum http_status>(routed->status);
	if (routed->served.failure) {
		request.retry_after = routed->retry_after ? static_cast<unsigned>(routed->retry_after->count()) : 0;
		write_status_response(request, status, routed->served.failure->message());
		co_return true;
	}
	auto& out = *request.response_writer;
	const auto& answer = routed->served.answer;
	out.status(routed->status);
	if (!answer.content_type.empty()) {
		out.content_type(answer.content_type);
	}
	for (const auto& [name, value] : answer.headers) {
		if (!http::iequal(name, "Content-Length") && !http::iequal(name, "Transfer-Encoding") && !http::iequal(name, "Connection")) {
			out.set_header(name, value);
		}
	}
	if (!routed->served.body.empty()) {
		out.write(routed->served.body);
	}
	out.end();
	request.response_status = status;
	co_return true;
}


// A read whose barrier refused it at this holder (first_read) goes to the shard's leader once (D248). A relayed read,
// or one with no shard, raises the refusal: its router follows the leader it names (HttpRelay's not_leader).
static task::task<void>
read_at_leader(Request& request, const std::vector<cluster::ShardReplicas>& recorded, std::optional<std::size_t> shard, std::exception_ptr refused)
{
	if (!co_await routed_elsewhere(request, recorded, shard, true)) {
		std::rethrow_exception(refused);
	}
}


// A request for one shard of the record, answered at the receiving node: the router's answer from the shard's leader
// (or a holder, for a read), or, when the router serves it here, the relay run in process. The relay names the shard's
// group, so the serving node works on that shard alone.
struct ShardServed {
	int status = 503;
	cluster::Served served;
	std::optional<std::chrono::seconds> retry_after;
};

static task::task<ShardServed>
relay_shard(const cluster::ShardReplicas& shard, bool read, cluster::rpc::Relayed relay, std::string body,
	std::chrono::steady_clock::time_point deadline)
{
	auto manager = XapiandManager::manager(true);
	const auto home = task::current();
	ShardServed out;
	if (auto routed = co_await manager->cluster_server->route(shard, read, relay, body, deadline)) {
		out.status = routed->status;
		out.served = std::move(routed->served);
		out.retry_after = routed->retry_after;
	} else {
		relay.group = shard.group;
		relay.incarnation = shard.incarnation;
		out.served = co_await manager->http_relay->serve(relay, body, deadline);
		out.status = out.served.failure ? 503 : out.served.answer.status;
		const auto& refusal = out.served.failure;
		if (read && refusal && refusal->fault == cluster::rpc::Fault::status && refusal->status == cluster::rpc::Status::not_leader) {
			// This holder's barrier refused the part (D248): the shard's leader serves it, once.
			if (auto led = co_await manager->cluster_server->route(shard, false, std::move(relay), std::move(body), deadline)) {
				out.status = led->status;
				out.served = std::move(led->served);
				out.retry_after = led->retry_after;
			}
		}
	}
	co_await task::schedule_on{home};
	co_return out;
}


// The shard of the record a relayed request names by its group, served here alone; none for a request a client sent
// or one relayed by path (group 0). A group the record here does not name (none, or another incarnation's) is a stale
// relay, refused: its sender reads the record again, and nothing is created or answered from other shards.
static std::optional<std::size_t>
relayed_shard(const Request& request, const std::vector<cluster::ShardReplicas>& recorded)
{
	const auto group = request.http_req != nullptr ? relayed_group(*request.http_req) : 0;
	if (group == 0) {
		return std::nullopt;
	}
	for (std::size_t k = 0; k < recorded.size(); ++k) {
		if (recorded[k].group == group) {
			return k;
		}
	}
	throw engine::Error(engine::errc::busy, "The group this request was relayed to is no shard of the index here");
}


// A test's switch (XAPIAND_PART_VIEW_DELAY="K=MS"): a node serving shard K's part of an index's info view waits MS
// milliseconds first, so a fan meets one slow shard (tests/cluster/test_request_deadline.py).
static task::task<void>
part_view_delay(std::size_t shard)
{
	static const auto delay = [] {
		const char* text = std::getenv("XAPIAND_PART_VIEW_DELAY");
		std::pair<std::size_t, std::chrono::milliseconds> out{0, 0};
		if (text != nullptr) {
			char* end = nullptr;
			out.first = std::strtoull(text, &end, 10);
			if (end != nullptr && *end == '=') {
				out.second = std::chrono::milliseconds(std::strtoull(end + 1, nullptr, 10));
			}
		}
		return out;
	}();
	if (delay.second.count() != 0 && delay.first == shard) {
		co_await engine::sleep_for(delay.second);   // on the host's timers
	}
}


// An index view of an index the root records, asked of every shard (docs/mechanisms/distributed-search.md, "Index
// views"): each shard's answer in shard order. The first shard that does not answer 2xx answers the request, with its
// status and message, and nullopt says so.
static task::task<std::optional<std::vector<MsgPack>>>
fan_view(Request& request, const std::vector<cluster::ShardReplicas>& recorded, bool read)
{
	auto* hreq = request.http_req;
	std::vector<MsgPack> answers;
	answers.reserve(recorded.size());
	const auto deadline = deadline_of(request);
	for (std::size_t k = 0; k < recorded.size(); ++k) {
		const auto& shard = recorded[k];
		cluster::rpc::Relayed relay;
		relay.verb = hreq->method;
		relay.path = hreq->path;
		relay.query = hreq->query;
		relay.accept = std::string(MSGPACK_CONTENT_TYPE);
		// Each shard's relay takes what remains: any shard's failure answers the request, so time kept for the shards
		// after it serves no answer (A3 N-h).
		auto part = co_await relay_shard(shard, read, std::move(relay), {}, deadline);
		MsgPack answer;
		if (!part.served.failure && !part.served.body.empty()) {
			try {
				answer = MsgPack::unserialize(part.served.body);
			} catch (...) {}
		}
		if (part.served.failure || part.status >= 300) {
			std::string message = part.served.failure ? part.served.failure->message() : "A shard's holder answered no part";
			if (answer.is_map()) {
				if (const auto it = answer.find(RESPONSE_MESSAGE); it != answer.end() && it.value().is_string()) {
					message = it.value().str();
				}
			}
			request.retry_after = part.retry_after ? static_cast<unsigned>(part.retry_after->count()) : 0;
			write_status_response(request, static_cast<enum http_status>(part.status < 300 ? 502 : part.status), message);
			co_return std::nullopt;
		}
		answers.push_back(std::move(answer));
	}
	co_return answers;
}


// Whether a body of this content type is stored as a blob (not indexed as a JSON, YAML or MsgPack document).
static bool
is_stored_type(const ct_type_t& ct_type)
{
	return !ct_type.empty() && ct_type != json_type && ct_type != x_json_type && ct_type != yaml_type && ct_type != x_yaml_type && ct_type != msgpack_type && ct_type != x_msgpack_type;
}


// The body of a request, one chunk at a time, for an upload.
class RequestChunks final : public DatabaseHandler::BodyChunks {
public:
	explicit RequestChunks(Request& request) : request(request) { }
	task::task<bool> next(std::string& chunk) override {
		return request.read_chunk(chunk);
	}

private:
	Request& request;
};


// Indexes a document whose blob is the request's body, streamed as chunk entries of its shard's group a chunk at a
// time (D12): no turn is held while the body arrives.
static task::task<DocumentInfo>
index_streamed_blob(Request& request, DatabaseHandler& db_handler, const MsgPack& document_id, engine::rev version, const ct_type_t& ct_type)
{
	RequestChunks body(request);
	auto blob = co_await db_handler.upload_stored(document_id, request.content_length, body);
	db_handler.part(bound_of(request));   // the body is complete: the work after it takes the deadline from its end
	co_return co_await db_handler.index_uploaded(document_id, version, ct_type, blob, false);
}


static task::task<void>
write_document_view(Request& request)
{
	L_CALL("write_document_view()");

	// A blob too big to buffer arrives as a stream and goes to its shard's group as it comes (D12): the
	// document has no decoded body.
	const bool streamed = request.http_req != nullptr && request.http_req->body_stream != nullptr;
	// A streamed body's bound is the stored blob's, at the node the client sent it to, before it routes a byte.
	if (streamed && request.content_length > STORED_UPLOAD_LIMIT) {
		THROW(PayloadTooLarge, "A stored blob has a size limit of {}", strings::from_bytes(STORED_UPLOAD_LIMIT));
	}
	MsgPack streamed_body;
	auto& decoded_body = streamed ? streamed_body : request.decoded_body();

	auto query_field = query_field_maker(request, QUERY_FIELD_WRITABLE | QUERY_FIELD_COMMIT);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, &decoded_body, true, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const auto shard = co_await document_shard(request, recorded);
	if (co_await routed_elsewhere(request, recorded, shard)) {
		co_return;
	}
	co_await relayed_write_delay(request);

	auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;

	auto document_id = request.path_parser.get_id();

	request.processing = std::chrono::steady_clock::now();

	const auto levels = write_levels(request, query_field);
	const bool placed = has_db_ack_none(levels);   // answered before it applies: no version or docid
	DatabaseHandler db_handler(request.endpoints, bound_of(request), DB_CREATE_OR_OPEN | DB_WRITABLE | levels);
	db_handler.routed_shard = shard;
	task::budget script_budget(REQUEST_SLICE, {}, REQUEST_LIGHT_SLICES);   // a script yields its reactor between slices; an admitted write is not cancelled
	db_handler.budget = &script_budget;
	db_handler.method = method_name(request.method);
	bool stored = is_stored_type(request.ct_type);
	auto ct_type = request.ct_type.empty() ? mime_type(selector) : request.ct_type;
	auto indexed = streamed
		? co_await index_streamed_blob(request, db_handler, document_id, query_field.version, ct_type)
		: co_await db_handler.index(document_id, query_field.version, stored, decoded_body, false, ct_type);

	request.ready = std::chrono::steady_clock::now();

	std::string location;

	auto info = indexed.first;
	auto& response_obj = indexed.second;

	Document document(info.did, &db_handler);

	if (request.echo) {
		auto it = response_obj.find(ID_FIELD_NAME);
		if (document_id.empty()) {
			if (it == response_obj.end()) {
				auto document_id_obj = co_await db_handler.unserialize_term_id(info.term);
				location = strings::format("/{}/{}", unsharded_path(request.endpoints[0].path).first, document_id_obj.as_str());
				response_obj[ID_FIELD_NAME] = std::move(document_id_obj);
			} else {
				location = strings::format("/{}/{}", unsharded_path(request.endpoints[0].path).first, it.value().as_str());
			}
		} else {
			if (it == response_obj.end()) {
				response_obj[ID_FIELD_NAME] = co_await db_handler.unserialize_term_id(info.term);
			}
		}

		if (!placed) {
			response_obj[VERSION_FIELD_NAME] = info.version;

			if (request.comments) {
				response_obj[RESPONSE_xDOCID] = info.did;

				size_t n_shards = request.endpoints.size();
				size_t shard_num = (info.did - 1) % n_shards;
				response_obj[RESPONSE_xSHARD] = shard_num + 1;
				// response_obj[RESPONSE_xENDPOINT] = request.endpoints[shard_num].to_string();
			}
		}

		if (!selector.empty()) {
			response_obj = response_obj.select(selector);
		}

		write_http_response(request, placed ? HTTP_STATUS_ACCEPTED : HTTP_STATUS_OK, response_obj, location);
	} else {
		if (document_id.empty()) {
			auto it = response_obj.find(ID_FIELD_NAME);
			if (it == response_obj.end()) {
				auto document_id_obj = co_await db_handler.unserialize_term_id(info.term);
				location = strings::format("/{}/{}", unsharded_path(request.endpoints[0].path).first, document_id_obj.as_str());
			} else {
				location = strings::format("/{}/{}", unsharded_path(request.endpoints[0].path).first, it.value().as_str());
			}
		}

		write_http_response(request, placed ? HTTP_STATUS_ACCEPTED : document_id.empty() ? HTTP_STATUS_CREATED : HTTP_STATUS_NO_CONTENT, MsgPack(), location);
	}

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Indexing took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "index"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
update_document_view(Request& request)
{
	L_CALL("update_document_view()");

	auto& decoded_body = request.decoded_body();

	auto query_field = query_field_maker(request, QUERY_FIELD_WRITABLE | QUERY_FIELD_COMMIT);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, &decoded_body, true, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const auto shard = co_await document_shard(request, recorded);
	if (co_await routed_elsewhere(request, recorded, shard)) {
		co_return;
	}

	auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;

	auto document_id = request.path_parser.get_id();
	assert(!document_id.empty());

	request.processing = std::chrono::steady_clock::now();

	std::string operation;
	DocumentInfo indexed;
	const auto levels = write_levels(request, query_field);
	const bool placed = has_db_ack_none(levels);   // answered before it applies: no version or docid
	DatabaseHandler db_handler(request.endpoints, bound_of(request), DB_CREATE_OR_OPEN | DB_WRITABLE | levels);
	db_handler.routed_shard = shard;
	task::budget script_budget(REQUEST_SLICE, {}, REQUEST_LIGHT_SLICES);   // a script yields its reactor between slices; an admitted write is not cancelled
	db_handler.budget = &script_budget;
	db_handler.method = method_name(request.method);
	if (request.method == HTTP_PATCH) {
		operation = "patch";
		indexed = co_await db_handler.patch(document_id, query_field.version, false, decoded_body, false);
	} else if (request.method == HTTP_UPSERT) {
		operation = "update";
		bool stored = !request.ct_type.empty() && request.ct_type != json_type && request.ct_type != x_json_type && request.ct_type != yaml_type && request.ct_type != x_yaml_type && request.ct_type != msgpack_type && request.ct_type != x_msgpack_type;
		indexed = co_await db_handler.update(document_id, query_field.version, stored, true, decoded_body, false, request.ct_type.empty() ? mime_type(selector) : request.ct_type);
	} else {
		operation = "update";
		bool stored = !request.ct_type.empty() && request.ct_type != json_type && request.ct_type != x_json_type && request.ct_type != yaml_type && request.ct_type != x_yaml_type && request.ct_type != msgpack_type && request.ct_type != x_msgpack_type;
		indexed = co_await db_handler.update(document_id, query_field.version, stored, false, decoded_body, false, request.ct_type.empty() ? mime_type(selector) : request.ct_type);
	}

	request.ready = std::chrono::steady_clock::now();

	if (request.echo) {
		auto info = indexed.first;
		auto& response_obj = indexed.second;

		Document document(info.did, &db_handler);

		if (response_obj.find(ID_FIELD_NAME) == response_obj.end()) {
			response_obj[ID_FIELD_NAME] = co_await db_handler.unserialize_term_id(info.term);
		}

		if (!placed) {
			response_obj[VERSION_FIELD_NAME] = info.version;

			if (request.comments) {
				response_obj[RESPONSE_xDOCID] = info.did;

				size_t n_shards = request.endpoints.size();
				size_t shard_num = (info.did - 1) % n_shards;
				response_obj[RESPONSE_xSHARD] = shard_num + 1;
				// response_obj[RESPONSE_xENDPOINT] = request.endpoints[shard_num].to_string();
			}
		}

		if (!selector.empty()) {
			response_obj = response_obj.select(selector);
		}

		write_http_response(request, placed ? HTTP_STATUS_ACCEPTED : HTTP_STATUS_OK, response_obj);
	} else {
		write_http_response(request, placed ? HTTP_STATUS_ACCEPTED : HTTP_STATUS_NO_CONTENT);
	}

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Updating took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", operation},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
retrieve_metadata_view(Request& request)
{
	L_CALL("retrieve_metadata_view()");

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	if (co_await routed_elsewhere(request, recorded, index_shard(recorded))) {
		co_return;   // a recorded index keeps its metadata in its first shard
	}

	auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;

	request.processing = std::chrono::steady_clock::now();

	DatabaseHandler db_handler(request.endpoints, bound_of(request), read_flags(query_field));
	db_handler.routed_shard = index_shard(recorded);

	auto key = request.path_parser.get_cmd();
	assert(!key.empty());
	key.remove_prefix(1);

	auto read = [&]() -> task::task<MsgPack> {
		if (key.empty()) {
			auto all = MsgPack::MAP();
			const auto keys = co_await db_handler.get_metadata_keys();
			for (const auto& _key : keys) {
				auto metadata = co_await db_handler.get_metadata(_key);
				if (!metadata.empty()) {
					all[_key] = MsgPack::unserialize(metadata);
				}
			}
			co_return all;
		}
		auto metadata = co_await db_handler.get_metadata(key);
		if (metadata.empty()) {
			throw engine::Error(engine::errc::doc_not_found, "Metadata not found");
		}
		co_return MsgPack::unserialize(metadata);
	};
	auto first = co_await first_read(read());
	if (first.refused) {
		co_await read_at_leader(request, recorded, index_shard(recorded), first.refused);
		co_return;
	}
	auto response_obj = std::move(*first.value);

	request.ready = std::chrono::steady_clock::now();

	if (!selector.empty()) {
		response_obj = response_obj.select(selector);
	}

	write_http_response(request, HTTP_STATUS_OK, response_obj);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Get metadata took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "get_metadata"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
write_metadata_view(Request& request)
{
	L_CALL("write_metadata_view()");

	auto& decoded_body = request.decoded_body();

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	if (co_await routed_elsewhere(request, recorded, index_shard(recorded))) {
		co_return;   // the first shard's leader writes it
	}

	auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;

	request.processing = std::chrono::steady_clock::now();

	// A write: the shard opens writable, as Shard::set_metadata requires.
	DatabaseHandler db_handler(request.endpoints, bound_of(request), DB_OPEN | DB_WRITABLE);   // at the leader: no barrier
	db_handler.routed_shard = index_shard(recorded);

	auto key = request.path_parser.get_cmd();
	assert(!key.empty());
	key.remove_prefix(1);

	if (key.empty() || key == "schema" || key == "metrics" || key == ID_HIGH_METADATA) {
		THROW(ClientError, "Metadata {} is read-only", repr(request.path_parser.get_cmd()));
	}

	co_await db_handler.set_metadata(key, decoded_body.serialize());

	request.ready = std::chrono::steady_clock::now();

	if (request.echo) {
		write_http_response(request, HTTP_STATUS_OK, selector.empty() ? decoded_body : decoded_body.select(selector));
	} else {
		write_http_response(request, HTTP_STATUS_NO_CONTENT);
	}

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Set metadata took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "set_metadata"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
update_metadata_view(Request& request)
{
	L_CALL("update_metadata_view()");

	write_status_response(request, HTTP_STATUS_NOT_IMPLEMENTED);
	co_return;
}


static task::task<void>
delete_metadata_view(Request& request)
{
	L_CALL("delete_metadata_view()");

	write_status_response(request, HTTP_STATUS_NOT_IMPLEMENTED);
	co_return;
}


static task::task<void>
info_view(Request& request)
{
	L_CALL("info_view()");

	MsgPack response_obj;

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE);
	if (is_node_route(request.path_parser)) {
		auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;
		write_http_response(request, HTTP_STATUS_OK, node_info(selector));
		co_return;
	}
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const auto part = relayed_shard(request, recorded);
	auto shard = part;
	if (request.path_parser.off_id != nullptr) {
		shard = co_await document_shard(request, recorded);
		if (co_await routed_elsewhere(request, recorded, shard)) {
			co_return;   // the document's shard answers
		}
	}

	auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;
	if (part) {
		selector = {};   // a part answers whole: the receiving node selects from the merged info
		co_await part_view_delay(*part);
	}

	request.processing = std::chrono::steady_clock::now();

	DatabaseHandler db_handler(request.endpoints, bound_of(request), read_flags(query_field));
	db_handler.routed_shard = shard;

	if (!recorded.empty() && !part && request.path_parser.off_id == nullptr) {
		// Every shard's info from a holder, merged as one node merges its own shards'.
		auto infos = co_await fan_view(request, recorded, true);
		if (!infos) {
			co_return;
		}
		response_obj = infos->size() == 1 ? std::move(infos->front()) : DatabaseHandler::merge_database_info(request.endpoints, *infos);
	} else {
		auto read = [&]() -> task::task<MsgPack> {
			if (request.path_parser.off_id == nullptr) {
				co_return co_await db_handler.get_database_info();
			}
			// Info about a specific document was requested
			request.query_parser.rewind();
			const bool raw = request.query_parser.next("raw") != -1;
			co_return co_await db_handler.get_document_info(request.path_parser.get_id(), raw, request.human);
		};
		auto first = co_await first_read(read());
		if (first.refused) {
			co_await read_at_leader(request, recorded, shard, first.refused);
			co_return;
		}
		response_obj = std::move(*first.value);
	}

	request.ready = std::chrono::steady_clock::now();

	if (!selector.empty()) {
		response_obj = response_obj.select(selector);
	}

	write_http_response(request, HTTP_STATUS_OK, response_obj);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Info took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "info"}
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
database_exists_view(Request& request)
{
	L_CALL("database_exists_view()");

	// HEAD / asks whether the node answers; it names no index.
	if (is_node_route(request.path_parser)) {
		write_http_response(request, HTTP_STATUS_OK);
		co_return;
	}

	auto query_field = query_field_maker(request, QUERY_FIELD_PRIMARY);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}

	request.processing = std::chrono::steady_clock::now();

	if (recorded.empty()) {
		DatabaseHandler db_handler(request.endpoints, bound_of(request), DB_OPEN);
		co_await db_handler.reopen();  // Ensure it can be opened.
	}   // else the root's record is the index: it exists

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_OK);
}


static task::task<MsgPack>
retrieve_database(Request& request, const query_field_t& query_field, std::string_view selector)
{
	L_CALL("retrieve_database()");

	auto obj = MsgPack::MAP();

	// Get active schema
	MsgPack schema;
	{
		DatabaseHandler db_handler(bound_of(request));
		db_handler.reset(request.endpoints, read_flags(query_field) | (query_field.writable ? DB_WRITABLE : 0));

		// Retrieve full schema
		schema = (co_await db_handler.get_schema())->get_full(true);
	}

	// Get index settings (from the reserved indexes database)
	MsgPack settings;
	auto id = std::string(request.endpoints.size() == 1 ? request.endpoints[0].path : unsharded_path(request.endpoints[0].path).first);
	request.endpoints = co_await XapiandManager::resolve_index_endpoints(
		Endpoint{".xapiand/indexes"},
		bound_of(request),
		query_field.writable);

	DatabaseHandler db_handler(bound_of(request));
	db_handler.reset(request.endpoints, read_flags(query_field) | (query_field.writable ? DB_WRITABLE : 0));

	// Retrive document ID
	auto did = co_await db_handler.get_docid(id);
	if (did == 0) {
		throw engine::Error(engine::errc::doc_not_found, "Document not found");
	}

	// Retrive document data
	auto document = db_handler.get_document(did);
	settings = co_await document.get_obj();

	// Remove schema, ID and version from document:
	auto it_e = settings.end();
	auto it = settings.find(SCHEMA_FIELD_NAME);
	if (it != it_e) {
		settings.erase(it);
	}
	it = settings.find(ID_FIELD_NAME);
	if (it != it_e) {
		settings.erase(it);
	}
	it = settings.find(VERSION_FIELD_NAME);
	if (it != it_e) {
		settings.erase(it);
	}

	if (!settings.empty()) {
		obj[RESERVED_SETTINGS].update(settings);
	}

	if (!schema.empty()) {
		obj[RESERVED_SCHEMA].update(schema);
	}

	if (!selector.empty()) {
		obj = obj.select(selector);
	}

	co_return obj;
}


static task::task<void>
retrieve_database_view(Request& request)
{
	L_CALL("retrieve_database_view()");

	assert(request.path_parser.get_id().empty());

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE);
	if (is_node_route(request.path_parser)) {
		auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;
		write_http_response(request, HTTP_STATUS_OK, node_info(selector));
		co_return;
	}

	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	if (co_await routed_elsewhere(request, recorded, index_shard(recorded))) {
		co_return;   // a node holding none of its shards reads it at a holder
	}

	auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;

	request.processing = std::chrono::steady_clock::now();

	auto first = co_await first_read(retrieve_database(request, query_field, selector));
	if (first.refused) {
		co_await read_at_leader(request, recorded, index_shard(recorded), first.refused);
		co_return;
	}
	auto obj = std::move(*first.value);

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_OK, obj);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Retrieving database took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "retrieve_database"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);

	L_SEARCH("FINISH RETRIEVE DATABASE");
}


static task::task<void>
write_database_view(Request& request)
{
	L_CALL("write_database_view()");

	assert(request.path_parser.get_id().empty());

	auto& decoded_body = request.decoded_body();

	auto query_field = query_field_maker(request, QUERY_FIELD_WRITABLE);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, &decoded_body, true, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	if (co_await routed_elsewhere(request, recorded, index_shard(recorded))) {
		co_return;   // its first shard's leader serves it, as a document write's
	}

	auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;

	request.processing = std::chrono::steady_clock::now();

	DatabaseHandler db_handler(request.endpoints, bound_of(request), DB_CREATE_OR_OPEN | DB_WRITABLE);
	task::budget script_budget(REQUEST_SLICE, {}, REQUEST_LIGHT_SLICES);   // a script yields its reactor between slices; an admitted write is not cancelled
	db_handler.budget = &script_budget;
	db_handler.method = method_name(request.method);
	db_handler.routed_shard = index_shard(recorded);   // a recorded index's other shards may be placed elsewhere

	if (decoded_body.is_map()) {
		auto schema_it = decoded_body.find(RESERVED_SCHEMA);
		if (schema_it != decoded_body.end()) {
			auto& schema = schema_it.value();
			if (request.method == HTTP_UPDATE) {
				co_await db_handler.update_schema(schema);
			} else {
				co_await db_handler.write_schema(schema);
			}
		}
	}

	co_await db_handler.reopen();  // Ensure touch.

	request.ready = std::chrono::steady_clock::now();

	if (request.echo) {
		auto obj = co_await retrieve_database(request, query_field, selector);

		write_http_response(request, HTTP_STATUS_OK, obj);
	} else {
		write_http_response(request, HTTP_STATUS_NO_CONTENT);
	}

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Updating database took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "update_database"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
delete_database_view(Request& request)
{
	L_CALL("delete_database_view()");

	// Deleting a database needs a path to name it; without one there is nothing to
	// address (prepare() answered this 405 before ever selecting the view).
	if (!request.path_parser.has_pth()) {
		write_status_response(request, HTTP_STATUS_METHOD_NOT_ALLOWED);
		co_return;
	}

	auto query_field = query_field_maker(request, 0);
	if (co_await resolve_index_endpoints(request, query_field) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const std::string path(unsharded_path(request.endpoints[0].path).first);
	if (index_path::internal(path)) {
		THROW(ClientError, "Index {} is reserved and cannot be deleted", repr(path));
	}

	request.processing = std::chrono::steady_clock::now();

	// The whole delete, ordered against the index's writes by its gate (docs/mechanisms/index-delete.md).
	auto& pool = *XapiandManager::manager(true)->database_pool;
	const auto cancel = request.http_req != nullptr ? request.http_req->cancel_token() : task::cancel_token{};
	const bool coordinator = request.http_req == nullptr || !relayed(*request.http_req);   // a relayed one drops this node's replicas only
	const bool found = co_await index_delete::run(pool, path, bound_of(request), cancel, coordinator);
	if (!found) {
		throw engine::Error(engine::errc::not_found, "No such database: " + path);
	}

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_NO_CONTENT);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Deleting database took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "delete_database"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


// Administrative verbs. FLUSH closes and commits every open writable and awaits the closes; QUIT only
// signals. Their admin_commands + root-URL preconditions are checked here at the view.
static task::task<void>
flush_view(Request& request)
{
	L_CALL("flush_view()");

	if (!opts.admin_commands || request.path_parser.has_pth()) {
		write_status_response(request, HTTP_STATUS_METHOD_NOT_ALLOWED);
		co_return;
	}

	// Flush both databases and clients by default (unless one is specified).
	request.query_parser.rewind();
	int flush_databases = request.query_parser.next("databases");
	request.query_parser.rewind();
	int flush_clients = request.query_parser.next("clients");
	if (flush_databases != -1 || flush_clients == -1) {
		co_await XapiandManager::manager(true)->database_pool->flush(request.http_req != nullptr ? request.http_req->cancel_token() : task::cancel_token{});
	}
	if (flush_clients != -1 || flush_databases == -1) {
		XapiandManager::manager(true)->shutdown(0, 0);
	}

	write_http_response(request, HTTP_STATUS_OK);
}


static task::task<void>
quit_view(Request& request)
{
	L_CALL("quit_view()");

	if (!opts.admin_commands || request.path_parser.has_pth()) {
		write_status_response(request, HTTP_STATUS_METHOD_NOT_ALLOWED);
		co_return;
	}

	XapiandManager::try_shutdown(true);
	write_http_response(request, HTTP_STATUS_OK);
	request.closing = true;
}


static task::task<void>
commit_database_view(Request& request)
{
	L_CALL("commit_database_view()");

	auto query_field = query_field_maker(request, QUERY_FIELD_PRIMARY);
	std::vector<cluster::ShardReplicas> recorded;
	co_await resolve_index_endpoints(request, query_field, nullptr, true, &recorded);   // a commit creates the index
	const auto part = relayed_shard(request, recorded);

	request.processing = std::chrono::steady_clock::now();

	if (!recorded.empty() && !part) {
		if (!co_await fan_view(request, recorded, false)) {
			co_return;   // each shard commits at its leader
		}
	} else {
		DatabaseHandler db_handler(request.endpoints, bound_of(request), DB_CREATE_OR_OPEN | DB_WRITABLE);
		db_handler.routed_shard = part;
		co_await db_handler.commit();  // Ensure touch.
	}

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_OK);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Commit took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "commit"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
dump_document_view(Request& request)
{
	L_CALL("dump_document_view()");

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const auto shard = co_await document_shard(request, recorded);
	if (co_await routed_elsewhere(request, recorded, shard)) {
		co_return;   // the document's shard answers
	}

	auto document_id = request.path_parser.get_id();
	assert(!document_id.empty());

	request.processing = std::chrono::steady_clock::now();

	DatabaseHandler db_handler(request.endpoints, bound_of(request), read_flags(query_field));
	db_handler.routed_shard = shard;

	auto first = co_await first_read(db_handler.dump_document(document_id));
	if (first.refused) {
		co_await read_at_leader(request, recorded, shard, first.refused);
		co_return;
	}
	auto obj = std::move(*first.value);

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_OK, obj);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Dump took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "dump"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
dump_database_view(Request& request)
{
	L_CALL("dump_database_view()");

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const auto part = relayed_shard(request, recorded);

	request.processing = std::chrono::steady_clock::now();

	DatabaseHandler db_handler(request.endpoints, bound_of(request), read_flags(query_field));
	db_handler.routed_shard = part;

	auto& ct_type = resolve_ct_type(request);
	if (ct_type.empty()) {
		// No content type could be resolved, return NOT ACCEPTABLE.
		write_status_response(request, HTTP_STATUS_NOT_ACCEPTABLE, "Response type not accepted by the Accept header");
		co_return;
	}

	MsgPack docs;
	if (!recorded.empty() && !part) {
		// Every shard's documents from a holder, in shard order, as one node dumps its own shards.
		auto dumps = co_await fan_view(request, recorded, true);
		if (!dumps) {
			co_return;
		}
		docs = MsgPack::ARRAY();
		for (const auto& dump : *dumps) {
			for (std::size_t d = 0; d < dump.size(); ++d) {
				docs.push_back(dump.at(d));
			}
		}
	} else {
		docs = co_await db_handler.dump_documents();
	}

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_OK, docs);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Dump took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "dump"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


// A RESTORE of an index the root records, received here (docs/mechanisms/shard-groups.md, "Write routing"): each
// object goes to its shard's leader, one relayed RESTORE (a MessagePack array) per shard and batch, which commits
// there; the answers' counts are summed and their items put back in input order. Offset and limit apply here.
struct RoutedRestore {
	std::size_t skipped = 0, taken = 0;   // the stream's objects skipped by the offset, and taken after it
	std::size_t prepared = 0, processed = 0, indexed = 0, total = 0;
	unsigned unwritten = 0;               // the highest 5xx an item carries
	MsgPack items = MsgPack::ARRAY();
};


// The query a part of a routed RESTORE is relayed with: the request's, but its offset and limit, applied already.
static std::string
unpaged_query(std::string_view query)
{
	std::string out;
	while (!query.empty()) {
		const auto amp = query.find('&');
		const auto param = query.substr(0, amp);
		query = amp == std::string_view::npos ? std::string_view() : query.substr(amp + 1);
		const auto name = param.substr(0, param.find('='));
		if (name != "offset" && name != "limit" && !param.empty()) {
			if (!out.empty()) {
				out.push_back('&');
			}
			out.append(param);
		}
	}
	return out;
}


static task::task<void>
restore_routed(Request& request, const query_field_t& query_field, const std::vector<cluster::ShardReplicas>& recorded, std::vector<MsgPack>& batch, RoutedRestore& out)
{
	const auto n = recorded.size();
	std::vector<std::vector<std::size_t>> at(n);   // each part's items' positions in `out.items`
	std::vector<MsgPack> parts(n, MsgPack::ARRAY());
	// The stream outlasts one budget: the batch's id reads are one part, bounded once here, and each relay below another.
	DatabaseHandler handler(request.endpoints, part_of(request), DB_OPEN);
	for (auto& obj : batch) {
		if (out.skipped < query_field.offset) {
			++out.skipped;
			continue;
		}
		if (out.taken == query_field.limit) {
			break;
		}
		std::size_t shard = 0;
		if (n > 1) {
			const auto id = document_id_of(obj);
			// A new document's id is issued in the shard it goes to: they go round, as a local restore's do.
			shard = has_document_id(id) ? id_shard(co_await handler.get_prefixed_term_id(id), n) : out.taken % n;
		}
		++out.taken;
		at[shard].push_back(out.items.size());
		out.items.push_back(MsgPack::MAP());
		parts[shard].push_back(std::move(obj));
	}

	auto* hreq = request.http_req;
	for (std::size_t k = 0; k < n; ++k) {
		if (at[k].empty()) {
			continue;
		}
		cluster::rpc::Relayed relay;
		relay.verb = hreq->method;
		relay.path = hreq->path;
		relay.query = unpaged_query(hreq->query);
		relay.content_type = std::string(MSGPACK_CONTENT_TYPE);
		relay.accept = std::string(MSGPACK_CONTENT_TYPE);
		// The part's bound, made once here; the serving node bounds it by the same budget from its arrival
		// (restore_database_view: a relayed part is one request).
		auto part = co_await relay_shard(recorded[k], false, std::move(relay), parts[k].serialize(), part_of(request).deadline());
		int status = part.status;
		auto& served = part.served;
		MsgPack answer;
		if (!served.failure && !served.body.empty()) {
			try {
				answer = MsgPack::unserialize(served.body);
			} catch (...) {}
		}
		const MsgPack* items = nullptr;
		if (answer.is_map()) {
			if (const auto it = answer.find(RESPONSE_ITEMS); it != answer.end() && it.value().is_array()) {
				items = &it.value();
			}
		}
		const auto count = [&](std::string_view key) -> std::size_t {
			const auto it = answer.find(key);
			return it != answer.end() && it.value().is_number() ? it.value().as_u64() : 0;
		};
		if (status < 300 && items != nullptr && items->size() == at[k].size()) {
			out.prepared += count(RESPONSE_PREPARED);
			out.processed += count(RESPONSE_PROCESSED);
			out.indexed += count(RESPONSE_INDEXED);
			out.total += count(RESPONSE_TOTAL);
			for (std::size_t m = 0; m < at[k].size(); ++m) {
				const auto& item = items->at(m);
				if (item.is_map()) {
					if (const auto it = item.find(RESPONSE_STATUS); it != item.end() && it.value().is_number() && it.value().as_u64() >= 500) {
						out.unwritten = std::max(out.unwritten, static_cast<unsigned>(it.value().as_u64()));
					}
				}
				out.items[at[k][m]] = item;
			}
			continue;
		}
		// The part was not written as a whole, or its answer says nothing per object: each of its objects fails so.
		if (status < 400) {
			status = 502;
		}
		std::string message = served.failure ? served.failure->message() : "The shard's leader answered no restore";
		if (answer.is_map()) {
			if (const auto it = answer.find(RESPONSE_MESSAGE); it != answer.end() && it.value().is_string()) {
				message = it.value().str();
			}
		}
		out.total += at[k].size();
		if (status >= 500) {
			out.unwritten = std::max(out.unwritten, static_cast<unsigned>(status));
		}
		for (const auto pos : at[k]) {
			out.items[pos] = MsgPack({
				{ RESPONSE_STATUS, status },
				{ RESPONSE_TYPE, http_status_str(static_cast<enum http_status>(status)) },
				{ RESPONSE_MESSAGE, message },
			});
		}
	}
}


static task::task<void>
restore_database_view(Request& request)
{
	L_CALL("restore_database_view()");

	// The restore's own group of chores: the parse of each chunk and the prepare of each batch run there, beside
	// the apply of the previous objects, and split the pool's service with the index's own group.
	IndexChores chores(XapiandManager::manager(true)->database_pool->work_pool());
	request.parse_chores = &chores;

	std::optional<DocIndexer> indexer;
	std::optional<RoutedRestore> routed;   // received here for an index the root records: split per shard
	std::vector<cluster::ShardReplicas> recorded;
	query_field_t query_field;
	int levels = 0;
	std::exception_ptr error;
	try {
		auto open_indexer = [&](MsgPack& obj) -> task::task<void> {
			query_field = query_field_maker(request, QUERY_FIELD_WRITABLE | QUERY_FIELD_COMMIT | QUERY_FIELD_OFFSET);
			if (co_await resolve_index_endpoints(request, query_field, &obj, true, &recorded) > 1) {
				THROW(ClientError, "Method can only be used with single indexes");
			}

			request.processing = std::chrono::steady_clock::now();

			// The ack level goes to every write. An acknowledged write is durable in the group's log, so only `?commit`
			// and the refresh levels close the restore with the group's checkpoint, which refreshes before the
			// answer; without them the autocommit checkpoints it, as after a PUT.
			levels = write_levels(request, query_field);
			const bool closing = query_field.commit || has_db_refresh(levels) || has_db_refresh_wait_for(levels);
			const auto shard = co_await document_shard(request, recorded);
			auto* hreq = request.http_req;
			if (shard && hreq != nullptr && !relayed(*hreq) && XapiandManager::manager(true)->cluster_server && !node_local(unsharded_path(request.endpoints[0].path).first)) {
				routed.emplace();
				co_return;
			}
			// A relayed part is one request, bounded by the deadline its relay carries; a stream received here outlasts
			// one budget, so each batch is a part with its own bound (take() below).
			const auto bound = hreq != nullptr && relayed(*hreq) ? bound_of(request) : part_of(request);
			indexer.emplace(request.endpoints, bound, DB_CREATE_OR_OPEN | DB_WRITABLE | DB_RESTORE | (closing ? DB_DISABLE_AUTOCOMMIT : 0) | (levels & DB_ACK_NONE), request.echo, request.comments, query_field, chores, &*request.budget);
			indexer->route(shard);
		};
		auto take = [&](std::vector<MsgPack>& batch) -> task::task<void> {
			if (routed) {
				co_await restore_routed(request, query_field, recorded, batch, *routed);
			} else if (indexer) {
				if (request.http_req == nullptr || !relayed(*request.http_req)) {
					indexer->part(part_of(request));   // a received stream: each batch is a part
				}
				co_await indexer->index(batch);
			}
		};
		// The index opens (and a create places it) at the first batch that holds a document: an empty array holds
		// none, and a restore that writes nothing creates nothing. Its settings are the body's first object's.
		std::optional<MsgPack> first;
		auto open_for = [&](std::vector<MsgPack>& batch) -> task::task<void> {
			if (indexer || routed || batch.empty()) {
				co_return;
			}
			if (std::none_of(batch.begin(), batch.end(), [](const MsgPack& obj) { return !obj.is_array() || !obj.empty(); })) {
				if (!first) {
					first = batch.front();
				}
				co_return;
			}
			co_await open_indexer(first ? *first : batch.front());
		};

		if (request.mode == Request::Mode::STREAM_MSGPACK || request.mode == Request::Mode::STREAM_NDJSON) {
			co_await request.feed_whole_body();
			std::vector<MsgPack> batch;
			bool more = co_await request.next_batch(batch);
			while (more) {
				co_await open_for(batch);
				// The next chunk is read and parsed while this batch is prepared and applied. Both start light: the
				// rearm is here, before the children start, since the join goes on in its last child's lane.
				std::vector<MsgPack> next;
				bool next_more = false;
				request.budget->rearm_light(REQUEST_STREAM_SLICES);
				co_await task::when_all(take(batch), [&]() -> task::task<void> {
					next_more = co_await request.next_batch(next);
				}());
				batch = std::move(next);
				more = next_more;
			}
		} else {
			auto& docs = request.decoded_body();
			if (!docs.is_array()) {
				THROW(ClientError, "Invalid request body");
			}
			std::vector<MsgPack> batch;
			for (auto& obj : docs) {
				batch.push_back(std::move(obj));
			}
			if (!batch.empty()) {
				co_await open_for(batch);
				co_await take(batch);
			}
		}

		if (request.ending) {
			request.ready = std::chrono::steady_clock::now();
			auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();

			if (indexer) {
				co_await indexer->commit();
			}

			MsgPack response_obj = routed ? MsgPack({
				{ RESPONSE_PREPARED, routed->prepared },
				{ RESPONSE_PROCESSED, routed->processed },
				{ RESPONSE_INDEXED, routed->indexed },
				{ RESPONSE_TOTAL, routed->total },
				{ RESPONSE_ITEMS, std::move(routed->items) },
			}) : MsgPack({
				// { RESPONSE_ENDPOINT, request.endpoints.to_string() },
				{ RESPONSE_PREPARED, indexer ? indexer->prepared() : 0 },
				{ RESPONSE_PROCESSED, indexer ? indexer->processed() : 0 },
				{ RESPONSE_INDEXED, indexer ? indexer->indexed() : 0 },
				{ RESPONSE_TOTAL, indexer ? indexer->total() : 0 },
				{ RESPONSE_ITEMS, indexer ? indexer->results() : MsgPack::ARRAY() },
			});

			if (request.human) {
				response_obj[RESPONSE_TOOK] = strings::from_delta(took);
			} else {
				response_obj[RESPONSE_TOOK] = took / 1e9;
			}

			// An object the server left unwritten makes the whole answer its error; the items say which.
			const auto unwritten = routed ? routed->unwritten : indexer ? indexer->unwritten_status() : 0;
			const auto status = unwritten != 0 ? static_cast<enum http_status>(unwritten) : has_db_ack_none(levels) ? HTTP_STATUS_ACCEPTED : HTTP_STATUS_OK;
			write_http_response(request, status, response_obj);

			L_TIME("Restore took {}", strings::from_delta(took));

			Metrics::metrics()
				.xapiand_operations_summary
				.Add({
					{"operation", "restore"},
				}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
				.Observe(took / 1e9);
		}
	} catch (...) {
		error = std::current_exception();
	}

	// What was indexed before a failure stays: the pending writes are written and closed as on success, every exit.
	if (error && indexer) {
		try {
			co_await indexer->commit();
		} catch (...) {
			L_EXC("Unhandled exception committing the restore");
		}
	}
	request.parse_chores = nullptr;
	if (error) {
		std::rethrow_exception(error);
	}
}


static task::task<void>
check_database_view(Request& request)
{
	L_CALL("check_database_view()");

	auto query_field = query_field_maker(request, QUERY_FIELD_PRIMARY);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const auto part = relayed_shard(request, recorded);

	request.processing = std::chrono::steady_clock::now();

	MsgPack status;
	if (!recorded.empty() && !part) {
		// Each shard checked at a holder; the errors are keyed by shard path, so they join.
		auto checks = co_await fan_view(request, recorded, true);
		if (!checks) {
			co_return;
		}
		auto errors = MsgPack::MAP();
		for (const auto& check : *checks) {
			if (const auto it = check.find("errors"); it != check.end() && it.value().is_map()) {
				errors.update(it.value());
			}
		}
		status = MsgPack{{"errors", errors}};
	} else {
		DatabaseHandler db_handler(request.endpoints, bound_of(request), DB_OPEN);   // a check creates no index
		db_handler.routed_shard = part;
		status = co_await db_handler.check();
	}

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_OK, status);

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Database check took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "db_check"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);
}


static task::task<void>
retrieve_document_view(Request& request)
{
	L_CALL("retrieve_document_view()");

	auto id = request.path_parser.get_id();

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE | QUERY_FIELD_ID);
	std::vector<cluster::ShardReplicas> recorded;
	if (co_await resolve_index_endpoints(request, query_field, nullptr, false, &recorded) > 1) {
		THROW(ClientError, "Method can only be used with single indexes");
	}
	const auto shard = co_await document_shard(request, recorded);
	if (co_await routed_elsewhere(request, recorded, shard)) {
		co_return;
	}

	auto selector = query_field.selector.empty() ? request.path_parser.get_slc() : query_field.selector;

	request.processing = std::chrono::steady_clock::now();

	DatabaseHandler db_handler(request.endpoints, bound_of(request), read_flags(query_field));
	db_handler.routed_shard = shard;

	auto first = co_await first_read(db_handler.get_docid(id));
	if (first.refused) {
		co_await read_at_leader(request, recorded, shard, first.refused);
		co_return;
	}
	const auto did = *first.value;
	if (did == 0) {
		write_document_not_found(request);
		co_return;
	}

	// Retrive document data
	auto document = db_handler.get_document(did);
	auto document_data = co_await document.get_data();
	const Data data(document_data.empty() ? std::string(DATABASE_DATA_MAP) : std::move(document_data));
	auto selector_mime_type = mime_type(selector);
	auto accepted = data.get_accepted(request.accept_set, selector_mime_type);
	if (accepted.first == nullptr) {
		// No content type could be resolved, return NOT ACCEPTABLE.
		write_status_response(request, HTTP_STATUS_NOT_ACCEPTABLE, "Response type not accepted by the Accept header");
		co_return;
	}

	auto& locator = *accepted.first;
	if (locator.ct_type.empty()) {
		if (selector_mime_type == json_type || selector_mime_type == x_json_type ||
			selector_mime_type == yaml_type || selector_mime_type == x_yaml_type ||
			selector_mime_type == msgpack_type || selector_mime_type == x_msgpack_type) {
			selector = "";
		}

		// Locator doesn't have a content type, serialize and return as document
		auto obj = MsgPack::unserialize(locator.data());

		// Detailed info about the document:
		if (obj.find(ID_FIELD_NAME) == obj.end()) {
			obj[ID_FIELD_NAME] = co_await document.get_value(ID_FIELD_NAME);
		}

		if (obj.find(VERSION_FIELD_NAME) == obj.end()) {
			auto version = co_await document.get_value(DB_SLOT_VERSION);
			if (!version.empty()) {
				obj[VERSION_FIELD_NAME] = Unserialize::version(version);
			}
		}

		if (request.comments) {
			obj[RESPONSE_xDOCID] = did;

			size_t n_shards = request.endpoints.size();
			size_t shard_num = (did - 1) % n_shards;
			obj[RESPONSE_xSHARD] = shard_num + 1;
			// obj[RESPONSE_xENDPOINT] = request.endpoints[shard_num].to_string();
		}

		if (!selector.empty()) {
			obj = obj.select(selector);
		}

		request.ready = std::chrono::steady_clock::now();

		write_http_response(request, HTTP_STATUS_OK, obj, "", resolve_ct_type(request, selector_mime_type));
	} else {
		// Locator has content type, return as a blob (an image for instance)
		auto ct_type = locator.ct_type;
		request.response_blob = locator.data();
		if (locator.type == Locator::Type::stored || locator.type == Locator::Type::lz4_compressed_stored || locator.type == Locator::Type::zstd_compressed_stored) {
			if (request.response_blob.empty()) {
				auto stored = co_await db_handler.storage_get_stored(locator, did);
				request.response_blob = unserialize_string_at(STORED_BLOB, stored);
			}
		}

		request.ready = std::chrono::steady_clock::now();

		request.response_ct_type = ct_type;
		emit_response(request, HTTP_STATUS_OK, HTTP_STATUS_RESPONSE | HTTP_HEADER_RESPONSE | HTTP_CONTENT_TYPE_RESPONSE | HTTP_BODY_RESPONSE, request.response_blob, "", ct_type.to_string());
	}

	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Retrieving took {}", strings::from_delta(took));

	Metrics::metrics()
		.xapiand_operations_summary
		.Add({
			{"operation", "retrieve"},
		}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
		.Observe(took / 1e9);

	L_SEARCH("FINISH RETRIEVE");
}


// A fanned-out search that could not read every shard says so (cluster-release D10): `_shards` with the total, the
// successful and each failed shard. A whole answer carries none, as one node's.
static void
add_shards(MsgPack& obj, const DatabaseHandler& db_handler)
{
	if (!db_handler.fanned || !db_handler.fanned->partial()) {
		return;
	}
	const auto& fanned = *db_handler.fanned;
	auto failed = MsgPack::ARRAY();
	for (const auto& f : fanned.failed) {
		failed.push_back(MsgPack({
			{ "index", f.index },
			{ "shard", f.shard },
			{ "node", f.node },
			{ "reason", f.reason },
		}));
	}
	obj["_shards"] = MsgPack({
		{ "total", fanned.total },
		{ "successful", fanned.successful },
		{ "failed", std::move(failed) },
	});
}


bool
needs_aggregation_spy(const MsgPack& body, const query_field_t& query_field)
{
	return body.find(RESERVED_AGGS_AGGREGATIONS) != body.end() || body.find(RESERVED_AGGS_AGGS) != body.end() || !query_field.collapse.empty();
}


static task::task<void>
search_view(Request& request)
{
	L_CALL("search_view()");

	std::string selector_string_holder;

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE | QUERY_FIELD_SEARCH);
	const auto similar = similar_maker(request);
	co_await resolve_index_endpoints(request, query_field);

	// A GET of an id range (`/index/2..4`) searches the ids in it; the range's tail is no selector.
	const auto range = request.method == HTTP_GET ? range_id(request.path_parser) : std::string_view();
	if (!range.empty()) {
		query_field.query.emplace_back(strings::format("{}:{}", ID_FIELD_NAME, range));
	}
	auto selector = !query_field.selector.empty() ? query_field.selector : range.empty() ? request.path_parser.get_slc() : std::string_view();

	std::tuple<engine::SearchResult, MsgPack, engine::Query> mset_tuple;
	MsgPack aggregations;

	request.processing = std::chrono::steady_clock::now();

	// Open database
	DatabaseHandler db_handler(bound_of(request));
	db_handler.budget = &*request.budget;   // the search yields its reactor at window boundaries
	db_handler.hit_documents = true;        // a fanned-out search reads its hits where it found them
	try {
		if (request.endpoints.empty()) {
			throw engine::Error(engine::errc::not_found, "No index matches the pattern");   // answered as a search that found nothing
		}
		db_handler.reset(request.endpoints, read_flags(query_field));

		if (request.body_view().empty()) {
			mset_tuple = co_await db_handler.get_mset(query_field, nullptr, nullptr, similar ? &*similar : nullptr);
		} else {
			auto& decoded_body = request.decoded_body();
			if (!decoded_body.is_map()) {
				THROW(ClientError, "Invalid request body");
			}

			// Without a spy the exact total stands for its `_doc_count`.
			std::optional<AggregationMatchSpy> aggs;
			if (needs_aggregation_spy(decoded_body, query_field)) {
				aggs.emplace(decoded_body, co_await db_handler.get_schema());
			}

			if (decoded_body.find(RESERVED_QUERYDSL_SELECTOR) != decoded_body.end()) {
				auto selector_obj = decoded_body.at(RESERVED_QUERYDSL_SELECTOR);
				if (selector_obj.is_string()) {
					selector_string_holder = selector_obj.as_str();
					selector = selector_string_holder;
				} else {
					THROW(ClientError, "The {} must be a string", RESERVED_QUERYDSL_SELECTOR);
				}
			}

			mset_tuple = co_await db_handler.get_mset(query_field, &decoded_body, aggs ? &*aggs : nullptr, similar ? &*similar : nullptr);
			aggregations = aggs ? aggs->get_aggregation().at(RESERVED_AGGS_AGGREGATIONS) : MsgPack({ { RESERVED_AGGS_DOC_COUNT, static_cast<size_t>(std::get<0>(mset_tuple).estimated) } });
		}
	} catch (const engine::Error& error) {
		if (error.kind != engine::errc::not_found) { throw; }
		/* At the moment when the endpoint does not exist and it is chunck it will return 200 response
		 * with zero matches this behavior may change in the future for instance ( return 404 ) */
	}
	auto& mset = std::get<0>(mset_tuple);
	auto& qdsl = std::get<1>(mset_tuple);
	auto& query = std::get<2>(mset_tuple);

	MsgPack obj;
	if (aggregations) {
		obj[RESPONSE_AGGREGATIONS] = aggregations;
	}
	obj[RESPONSE_HITS] = MsgPack::ARRAY();
	if (request.comments && opts.verbosity >= 3) {
		obj["#query"] = qdsl;
		obj["#engine_query"] = query.description();
	}
	obj[RESPONSE_COUNT] = mset.size();
	obj[RESPONSE_TOTAL] = mset.estimated;
	add_shards(obj, db_handler);

	auto& hits = obj[RESPONSE_HITS];

	// A fanned-out search's hits come with their documents (D10): data, then the `_id` and version slots' values.
	const auto* fanned = db_handler.fanned && db_handler.fanned->documents.size() == mset.hits.size() ? &db_handler.fanned->documents : nullptr;
	std::shared_ptr<const Schema> fanned_schema;
	if (fanned != nullptr) {
		fanned_schema = co_await db_handler.get_schema();
	}
	for (std::size_t h = 0; h < mset.hits.size(); ++h) {
		const auto& hit = mset.hits[h];
		co_await request.budget->checkpoint();   // the hits yield the loop between slices, as the search's windows do
		auto did = hit.did;

		// Retrive document data
		auto document = db_handler.get_document(did);
		std::optional<cluster::HitDocument> found;
		if (fanned != nullptr) {
			found = cluster::HitDocument::decode((*fanned)[h]);
		}
		auto document_data = found ? found->data : co_await document.get_data();
		const auto data = Data(document_data.empty() ? std::string(DATABASE_DATA_MAP) : std::move(document_data));

		auto hit_obj = MsgPack::MAP();
		auto main_locator = data.get("");
		if (main_locator != nullptr) {
			auto locator_data = main_locator->data();
			if (!locator_data.empty()) {
				hit_obj = MsgPack::unserialize(locator_data);
			}
		}

		// Detailed info about the document:
		if (hit_obj.find(ID_FIELD_NAME) == hit_obj.end()) {
			if (found && found->values.size() == 2) {
				hit_obj[ID_FIELD_NAME] = Unserialize::MsgPack(fanned_schema->get_slot_field(ID_FIELD_NAME).get_type(), found->values[0]);
			} else {
				hit_obj[ID_FIELD_NAME] = co_await document.get_value(ID_FIELD_NAME);
			}
		}

		if (hit_obj.find(VERSION_FIELD_NAME) == hit_obj.end()) {
			auto version = found && found->values.size() == 2 ? found->values[1] : co_await document.get_value(DB_SLOT_VERSION);
			if (!version.empty()) {
				hit_obj[VERSION_FIELD_NAME] = Unserialize::version(version);
			}
		}

		if (request.comments) {
			hit_obj[RESPONSE_xDOCID] = did;

			size_t n_shards = request.endpoints.size();
			size_t shard_num = (did - 1) % n_shards;
			hit_obj[RESPONSE_xSHARD] = shard_num + 1;
			// hit_obj[RESPONSE_xENDPOINT] = request.endpoints[shard_num].to_string();

			hit_obj[RESPONSE_xRANK] = hit.rank;
			hit_obj[RESPONSE_xWEIGHT] = hit.weight;
			hit_obj[RESPONSE_xPERCENT] = hit.percent;
		}

		if (!selector.empty()) {
			hit_obj = hit_obj.select(selector);
		}

		hits.append(hit_obj);
	}

	request.ready = std::chrono::steady_clock::now();
	auto took = std::chrono::duration_cast<std::chrono::nanoseconds>(request.ready - request.processing).count();
	L_TIME("Searching took {}", strings::from_delta(took));

	if (request.human) {
		obj[RESPONSE_TOOK] = strings::from_delta(took);
	} else {
		obj[RESPONSE_TOOK] = took / 1e9;
	}

	write_http_response(request, HTTP_STATUS_OK, obj);

	if (aggregations) {
		Metrics::metrics()
			.xapiand_operations_summary
			.Add({
				{"operation", "aggregation"},
			}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
			.Observe(took / 1e9);
	} else {
		Metrics::metrics()
			.xapiand_operations_summary
			.Add({
				{"operation", "search"},
			}, Metrics::summary_quantiles(), std::chrono::minutes(10), 5)
			.Observe(took / 1e9);
	}

	L_SEARCH("FINISH SEARCH");
}


static task::task<void>
count_view(Request& request)
{
	L_CALL("count_view()");

	auto query_field = query_field_maker(request, QUERY_FIELD_VOLATILE | QUERY_FIELD_SEARCH);
	query_field.count = true;
	const auto similar = similar_maker(request);
	co_await resolve_index_endpoints(request, query_field);

	std::tuple<engine::SearchResult, MsgPack, engine::Query> mset_tuple;

	request.processing = std::chrono::steady_clock::now();

	// Open database
	DatabaseHandler db_handler(bound_of(request));
	db_handler.budget = &*request.budget;   // the search yields its reactor at window boundaries
	try {
		if (request.endpoints.empty()) {
			throw engine::Error(engine::errc::not_found, "No index matches the pattern");   // answered as a search that found nothing
		}
		db_handler.reset(request.endpoints, read_flags(query_field));

		if (request.body_view().empty()) {
			mset_tuple = co_await db_handler.get_mset(query_field, nullptr, nullptr, similar ? &*similar : nullptr);
		} else {
			auto& decoded_body = request.decoded_body();
			if (!decoded_body.is_map()) {
				THROW(ClientError, "Invalid request body");
			}
			mset_tuple = co_await db_handler.get_mset(query_field, &decoded_body, nullptr, similar ? &*similar : nullptr);
		}
	} catch (const engine::Error& error) {
		if (error.kind != engine::errc::not_found) { throw; }
		/* At the moment when the endpoint does not exist and it is chunck it will return 200 response
		 * with zero matches this behavior may change in the future for instance ( return 404 ) */
	}

	auto& mset = std::get<0>(mset_tuple);
	auto& qdsl = std::get<1>(mset_tuple);
	auto& query = std::get<2>(mset_tuple);

	MsgPack obj;
	if (request.comments && opts.verbosity >= 3) {
		obj["#query"] = qdsl;
		obj["#engine_query"] = query.description();
	}
	obj[RESPONSE_TOTAL] = mset.estimated;
	add_shards(obj, db_handler);

	request.ready = std::chrono::steady_clock::now();

	write_http_response(request, HTTP_STATUS_OK, obj);
}


static void
write_status_response(Request& request, enum http_status status, const std::string& message, std::optional<engine::rev> current_version)
{
	L_CALL("write_status_response()");

	MsgPack response({
		{ RESPONSE_STATUS, static_cast<unsigned>(status) },
		{ RESPONSE_TYPE, http_status_str(status) },
	});
	if (!message.empty()) {
		response[RESPONSE_MESSAGE] = message;
	}
	if (current_version) {
		response[VERSION_FIELD_NAME] = *current_version;  // a version conflict's: what to expect next, 0 for no document
	}
	write_http_response(request, status, response);
}


static std::atomic<std::size_t> missing_documents{0};

std::size_t
request_caches::missing_by_value() noexcept
{
	return missing_documents.load(std::memory_order_relaxed);
}


// What a lookup that found no document answers: the response its doc_not_found error maps to (catch_http_errors).
static void
write_document_not_found(Request& request)
{
	missing_documents.fetch_add(1, std::memory_order_relaxed);
	write_status_response(request, HTTP_STATUS_NOT_FOUND, std::string(http_status_str(HTTP_STATUS_NOT_FOUND)) + ": Document not found");
}


static void
url_resolve(Request& request)
{
	L_CALL("url_resolve(request)");

	struct http_parser_url u;
	std::string b = repr(request.path, true, 0);

	L_HTTP("URL: {}", b);

	if (http_parser_parse_url(request.path.data(), request.path.size(), 0, &u) != 0) {
		L_HTTP_PROTO("Parsing not done");
		THROW(ClientError, "Invalid HTTP");
	}

	L_HTTP_PROTO("HTTP parsing done!");

	if ((u.field_set & (1 << UF_PATH )) != 0) {
		if (request.path_parser.init(std::string_view(request.path.data() + u.field_data[3].off, u.field_data[3].len)) >= PathParser::State::END) {
			THROW(ClientError, "Invalid path");
		}
	}

	if ((u.field_set & (1 <<  UF_QUERY)) != 0) {
		if (request.query_parser.init(std::string_view(b.data() + u.field_data[4].off, u.field_data[4].len)) < 0) {
			THROW(ClientError, "Invalid query");
		}
	}

	bool pretty = !opts.no_pretty && (opts.pretty || opts.verbosity >= 4);
	request.query_parser.rewind();
	if (request.query_parser.next("pretty") != -1) {
		if (request.query_parser.len != 0u) {
			try {
				pretty = Serialize::boolean(request.query_parser.get()) == "t";
				request.indented = pretty ? DEFAULT_INDENTATION : -1;
			} catch (const Exception&) { }
		} else {
			if (request.indented == -1) {
				request.indented = DEFAULT_INDENTATION;
			}
		}
	} else {
		if (pretty && request.indented == -1) {
			request.indented = DEFAULT_INDENTATION;
		}
	}

	bool human = !opts.no_human && (opts.human || opts.verbosity >= 4 || pretty);
	request.query_parser.rewind();
	if (request.query_parser.next("human") != -1) {
		if (request.query_parser.len != 0u) {
			try {
				request.human = Serialize::boolean(request.query_parser.get()) == "t" ? true : false;
			} catch (const Exception&) { }
		} else {
			request.human = true;
		}
	} else {
		request.human = human;
	}

	bool echo = !opts.no_echo && (opts.echo || opts.verbosity >= 4);
	request.query_parser.rewind();
	if (request.query_parser.next("echo") != -1) {
		if (request.query_parser.len != 0u) {
			try {
				request.echo = Serialize::boolean(request.query_parser.get()) == "t" ? true : false;
			} catch (const Exception&) { }
		} else {
			request.echo = true;
		}
	} else {
		request.echo = echo;
	}

	bool comments = !opts.no_comments && (opts.comments || opts.verbosity >= 4);
	request.query_parser.rewind();
	if (request.query_parser.next("comments") != -1) {
		if (request.query_parser.len != 0u) {
			try {
				request.comments = Serialize::boolean(request.query_parser.get()) == "t" ? true : false;
			} catch (const Exception&) { }
		} else {
			request.comments = true;
		}
	} else {
		request.comments = comments;
	}
}


static std::atomic<std::size_t> quiet_gate_passes{0};

std::size_t
request_caches::quiet_passes() noexcept
{
	return quiet_gate_passes.load(std::memory_order_relaxed);
}


// The index's gate for the request (docs/mechanisms/index-delete.md): a request that may create or write an index
// holds its gate until it ends, so it runs wholly before or after a delete of it; any other waits out a delete. The
// gates are taken in path order, so two requests cannot wait on each other's.
static task::task<std::vector<std::string>>
pass_gates(Request& request, const std::vector<std::string>& names, bool writes)
{
	auto& pool = *XapiandManager::manager(true)->database_pool;
	auto& gates = pool.gates();
	std::vector<std::string> paths;
	for (const auto& name : names) {
		std::string path(unsharded_path(Endpoint(name).path).first);
		if (!index_path::internal(path)) {
			paths.push_back(std::move(path));
		}
	}
	std::sort(paths.begin(), paths.end());
	paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
	// A tombstoned index (its delete committed, its holders leaving: docs/design/shard-group-host/routed-write.md, "The
	// cluster delete") answers as deleted; a write waits for the tombstone to go, before it holds any gate here. A holder
	// asked to leave (a relayed DELETE) meets its own tombstone.
	auto* server = XapiandManager::manager(true)->cluster_server.get();
	const bool relay = request.http_req != nullptr && relayed(*request.http_req);   // its sender waited already
	const bool asked_to_leave = relay && request.method == HTTP_DELETE;
	std::vector<std::string> deleted;   // a read's tombstoned paths: absent, as solo answers a deleted index
	// The record reads end together by half of what remains: the resolve and the route or the search take the rest.
	const auto reads_by = cluster::share(deadline_of(request), 2);
	for (const auto& path : paths) {
		if (server == nullptr || asked_to_leave) {
			break;
		}
		if (node_local(path)) {
			continue;
		}
		const auto read = co_await server->record(path, reads_by);
		if (writes && read.outcome == cluster::membership::RootRead::Outcome::unknown) {
			// No answer cannot tell a tombstone from none: a write waits for the root; a read touches nothing.
			throw engine::Error(engine::errc::not_available, strings::format("The root did not answer the record of index {}: the write waits for it", repr(path)));
		}
		const auto holders = read.outcome == cluster::membership::RootRead::Outcome::present ? cluster::tombstone_holders(read.record->attributes) : std::nullopt;
		if (!holders) {
			continue;
		}
		index_delete::met(pool, path, *holders);
		if (!writes) {
			deleted.push_back(path);
			continue;
		}
		if (relay || !co_await index_delete::gone(pool, path, *holders, bound_of(request))) {
			throw engine::Error(engine::errc::not_available, strings::format("Index {} is being deleted: its holders have not dropped their replicas yet", repr(path)));
		}
	}
	// A read passes every gate at once while no delete holds or awaits any: the one load each pass makes first, with
	// nothing suspending after it, so a delete that starts later is met at the open as today.
	if (!writes && gates.quiet()) {
		quiet_gate_passes.fetch_add(1, std::memory_order_relaxed);
		co_return deleted;
	}
	// Each gate's wait ends by the request's deadline (503 with Retry-After) or its token.
	const auto bound = bound_of(request);
	const task::cancel_token token = request.http_req != nullptr ? request.http_req->cancel_token() : task::cancel_token{};
	for (auto& path : paths) {
		if (!writes) {
			co_await gates.pass(path, bound, token);
			continue;
		}
		if (index_path::reserved(path)) {
			THROW(ClientError, "Index path {} has a segment named 'strata' past its first, the engine's own directory of an index: a reserved name", repr(path));
		}
		const bool held = std::any_of(request.gate_holds.begin(), request.gate_holds.end(), [&](const auto& hold) { return hold.path() == path; });
		if (!held) {
			request.gate_holds.push_back(co_await gates.write(std::move(path), bound, token));
		}
	}
	co_return deleted;
}


static task::task<size_t>
resolve_index_endpoints(Request& request, const query_field_t& query_field, const MsgPack* settings, bool creates, std::vector<cluster::ShardReplicas>* recorded)
{
	L_CALL("resolve_index_endpoints(<request>, <query_field>, <settings>)");

	auto paths = co_await expand_paths(request, query_field.patterns);
	const bool writable = query_field.writable || creates;
	const auto deleted = co_await pass_gates(request, paths, writable);
	if (!deleted.empty()) {
		std::erase_if(paths, [&](const std::string& name) {
			return std::find(deleted.begin(), deleted.end(), unsharded_path(Endpoint(name).path).first) != deleted.end();
		});
		if (paths.empty()) {
			if (query_field.patterns) {
				static_cast<std::vector<Endpoint>&>(request.endpoints).clear();   // a search or a count found nothing
				co_return 0;
			}
			throw engine::Error(engine::errc::not_found, "No such database: " + deleted.front());
		}
	}
	// A relay names a group its sender placed: the serving node never places again, it serves that shard or refuses.
	const bool relayed = request.http_req != nullptr && relayed_group(*request.http_req) != 0;
	if (relayed) {
		creates = false;
	}
	// Only a search or a count (the views that take patterns) yields between its names and ends when its client leaves.
	auto* const budget = query_field.patterns ? &*request.budget : nullptr;
	if (creates || recorded != nullptr) {
		// A request that creates its index places it at the root (the create's coordinator); nothing else does, so a
		// read or a not-found answer touches no index. A document's request keeps the record it resolved by to route.
		std::vector<Endpoint> resolved;
		for (const auto& path : paths) {
			auto endpoints = co_await XapiandManager::resolve_index_endpoints(Endpoint(path), bound_of(request), writable, settings, creates,
																		   paths.size() == 1 ? recorded : nullptr, relayed);
			if (endpoints.empty()) {
				throw engine::Error(engine::errc::network, "Endpoint node not available");
			}
			resolved.insert(resolved.end(), endpoints.begin(), endpoints.end());
		}
		if (recorded != nullptr && paths.size() == 1) {
			(void)relayed_shard(request, *recorded);   // a stale relay is refused before anything opens
		}
		std::sort(resolved.begin(), resolved.end());
		resolved.erase(std::unique(resolved.begin(), resolved.end()), resolved.end());
		static_cast<std::vector<Endpoint>&>(request.endpoints) = std::move(resolved);
	} else {
		static_cast<std::vector<Endpoint>&>(request.endpoints) = co_await wide_search::resolve(paths, query_field.writable, settings, budget, bound_of(request));
	}
	L_HTTP("Endpoint: -> {}", request.endpoints.to_string());

	co_return paths.size();
}


// The index names of the request's path. A search or a count may name patterns (`_all`, `test*`, `-test3`): they are
// matched in a chore over the root's records of each pattern's literal prefix (docs/mechanisms/distributed-search.md,
// "Patterns from the root"), so the reactor never waits on the root.
static task::task<std::vector<std::string>>
expand_paths(Request& request, bool patterns)
{
	L_CALL("expand_paths(<request>)");

	std::vector<std::string> paths;
	bool wildcards = false;

	request.path_parser.rewind();

	PathParser::State state;
	while ((state = request.path_parser.next()) < PathParser::State::END) {
		std::string index_path;

		auto pth = request.path_parser.get_pth();
		if (strings::startswith(pth, '/')) {
			pth.remove_prefix(1);
		}
		index_path.append(pth);
		while (index_path.size() > 1 && index_path.back() == '/') {
			index_path.pop_back();   // the last name of `/a,b/` carries the slash that ends the path
		}

		wildcards = wildcards || index_pattern::is_wildcard(index_path);
		paths.push_back(std::move(index_path));
	}

	if (wildcards && patterns) {
		auto& pool = *XapiandManager::manager(true)->database_pool;
		auto* records = pool.records();
		if (records == nullptr) {
			throw engine::Error(engine::errc::invalid, "Index patterns read the root's records of the indexes, which a build without TLS has none of");
		}
		std::vector<std::string> names;
		IndexChores chores(pool.work_pool());
		// The expansion looks at the request between names, so a client that goes away stops it.
		const task::cancel_token token = request.http_req != nullptr ? request.http_req->cancel_token() : task::cancel_token{};
		const auto cap = static_cast<size_t>(opts.max_search_indexes);
		const auto checkpoint = [&token] {
			if (token.requested()) {
				throw task::cancelled{};
			}
		};
		// The prefix reads end together by a third of the request's deadline: the record reads, the resolve and the
		// search take the rest.
		const auto reads_by = cluster::share(deadline_of(request), 3);
		const auto source = [records, reads_by](const std::string& prefix, std::size_t limit) {
			auto found = records->index_paths(prefix, limit, reads_by);
			if (!found) {
				throw engine::Error(engine::errc::not_available, "The root did not answer the index names of a pattern; try again shortly");
			}
			return std::move(*found);
		};
		co_await chores.run(engine::ChoreClass::query, [&] {
			names = index_pattern::expand(paths, {cap, cap}, source, checkpoint);
		});
		co_return names;
	}

	co_return paths;
}


// A write's levels (docs/design/cluster-release.md D4) as flags of its use of the index: `ack` (quorum, the default,
// or none), `refresh` (false, the default, wait_for, or true, which a bare `refresh` means), and `?commit`, which means
// ack=quorum&refresh=true and refuses any other level beside it.
static int
write_levels(Request& request, const query_field_t& query_field)
{
	int flags = 0;
	bool refresh_false = false;
	request.query_parser.rewind();
	if (request.query_parser.next("ack") != -1) {
		const auto ack = request.query_parser.get();
		if (ack == "none") {
			flags |= DB_ACK_NONE;
		} else if (ack != "quorum") {
			THROW(ClientError, "ack is quorum or none, not {}", repr(ack));
		}
	}
	request.query_parser.rewind();
	if (request.query_parser.next("refresh") != -1) {
		const auto refresh = request.query_parser.len != 0u ? request.query_parser.get() : std::string_view("true");
		if (refresh == "true") {
			flags |= DB_REFRESH;
		} else if (refresh == "wait_for") {
			flags |= DB_REFRESH_WAIT_FOR;
		} else if (refresh == "false") {
			refresh_false = true;
		} else {
			THROW(ClientError, "refresh is false, wait_for or true, not {}", repr(refresh));
		}
	}
	if (query_field.commit) {
		if ((flags & (DB_ACK_NONE | DB_REFRESH_WAIT_FOR)) != 0 || refresh_false) {
			THROW(ClientError, "?commit means ack=quorum&refresh=true");
		}
		flags |= DB_REFRESH;
	}
	return flags;
}


// ?nearest and ?fuzzy and their parameters (alpha.10's): none when neither is asked for.
static std::optional<mlt::Similar>
similar_maker(Request& request)
{
	mlt::Similar similar;
	for (const std::string name : {"nearest", "fuzzy"}) {
		request.query_parser.rewind();
		if (request.query_parser.next(name.data(), name.size()) == -1) {
			continue;
		}
		if (request.query_parser.len != 0u && Serialize::boolean(request.query_parser.get()) != "t") {
			continue;
		}
		auto& one = (name == "nearest" ? similar.nearest : similar.fuzzy).emplace();
		const auto number = [&](const char* parameter, unsigned& out) {
			request.query_parser.rewind();
			const auto key = name + "." + parameter;
			if (request.query_parser.next(key.data(), key.size()) != -1) {
				out = strict_stou(nullptr, request.query_parser.get());
			}
		};
		number("n_rset", one.n_rset);
		number("n_eset", one.n_eset);
		number("n_term", one.n_term);
		request.query_parser.rewind();
		const auto field_key = name + ".field";
		while (request.query_parser.next(field_key.data(), field_key.size()) != -1) {
			one.field.emplace_back(request.query_parser.get());
		}
		request.query_parser.rewind();
		const auto type_key = name + ".type";
		while (request.query_parser.next(type_key.data(), type_key.size()) != -1) {
			one.type.emplace_back(request.query_parser.get());
		}
	}
	if (!similar.nearest && !similar.fuzzy) {
		return std::nullopt;
	}
	return similar;
}


static query_field_t
query_field_maker(Request& request, int flags)
{
	L_CALL("query_field_maker(<request>, <flags>)");

	query_field_t query_field;

	if ((flags & QUERY_FIELD_WRITABLE) != 0) {
		query_field.writable = true;
	}

	if ((flags & QUERY_FIELD_PRIMARY) != 0) {
		query_field.primary = true;
	}

	if ((flags & QUERY_FIELD_COMMIT) != 0) {
		request.query_parser.rewind();
		if (request.query_parser.next("commit") != -1) {
			query_field.commit = true;
			if (request.query_parser.len != 0u) {
				try {
					query_field.commit = Serialize::boolean(request.query_parser.get()) == "t";
				} catch (const Exception&) { }
			}
		}

		request.query_parser.rewind();
		if (request.query_parser.next("version") != -1) {
			query_field.version = strict_stou(nullptr, request.query_parser.get());
		}
	}

	if ((flags & QUERY_FIELD_VOLATILE) != 0) {
		// A read takes the follower read barrier by default (D248), as read=linearizable (D4) and master's ?volatile
		// ask: it sees every write committed before it. read=prefix (or ?volatile=false) reads the applied state.
		query_field.primary = true;
		request.query_parser.rewind();
		if (request.query_parser.next("volatile") != -1) {
			query_field.primary = true;
			if (request.query_parser.len != 0u) {
				try {
					query_field.primary = Serialize::boolean(request.query_parser.get()) == "t";
				} catch (const Exception&) { }
			}
		}

		request.query_parser.rewind();
		if (request.query_parser.next("read") != -1) {
			const auto read = request.query_parser.get();
			if (read == "linearizable") {
				query_field.primary = true;
			} else if (read == "prefix") {
				query_field.primary = false;
			} else {
				THROW(ClientError, "read is prefix or linearizable, not {}", repr(read));
			}
		}
	}

	if (((flags & QUERY_FIELD_ID) != 0) || ((flags & QUERY_FIELD_SEARCH) != 0)) {
		request.query_parser.rewind();
		if (request.query_parser.next("check_at_least") != -1) {
			query_field.check_at_least = strict_stou(nullptr, request.query_parser.get());
		}
	}

	if (((flags & QUERY_FIELD_ID) != 0) || ((flags & QUERY_FIELD_SEARCH) != 0) || ((flags & QUERY_FIELD_OFFSET) != 0)) {
		request.query_parser.rewind();
		if (request.query_parser.next("offset") != -1) {
			query_field.offset = strict_stou(nullptr, request.query_parser.get());
		}

		request.query_parser.rewind();
		if (request.query_parser.next("limit") != -1) {
			query_field.limit = strict_stou(nullptr, request.query_parser.get());
		} else if ((flags & QUERY_FIELD_OFFSET) == 0) {
			query_field.limit = 10;  // Default is to limit to 10 items
		}
	}

	if ((flags & QUERY_FIELD_SEARCH) != 0) {
		query_field.patterns = true;

		request.query_parser.rewind();
		if (request.query_parser.next("spelling") != -1) {
			query_field.spelling = true;
			if (request.query_parser.len != 0u) {
				try {
					query_field.spelling = Serialize::boolean(request.query_parser.get()) == "t";
				} catch (const Exception&) { }
			}
		}

		request.query_parser.rewind();
		if (request.query_parser.next("synonyms") != -1) {
			query_field.synonyms = true;
			if (request.query_parser.len != 0u) {
				try {
					query_field.synonyms = Serialize::boolean(request.query_parser.get()) == "t";
				} catch (const Exception&) { }
			}
		}

		request.query_parser.rewind();
		while (request.query_parser.next("query") != -1) {
			L_SEARCH("query={}", request.query_parser.get());
			query_field.query.emplace_back(request.query_parser.get());
		}

		request.query_parser.rewind();
		while (request.query_parser.next("q") != -1) {
			L_SEARCH("query={}", request.query_parser.get());
			query_field.query.emplace_back(request.query_parser.get());
		}

		request.query_parser.rewind();
		while (request.query_parser.next("sort") != -1) {
			query_field.sort.emplace_back(request.query_parser.get());
		}

		request.query_parser.rewind();
		if (request.query_parser.next("metric") != -1) {
			query_field.metric = request.query_parser.get();
		}

		request.query_parser.rewind();
		if (request.query_parser.next("icase") != -1) {
			query_field.icase = Serialize::boolean(request.query_parser.get()) == "t";
		}

		request.query_parser.rewind();
		if (request.query_parser.next("collapse_max") != -1) {
			query_field.collapse_max = strict_stou(nullptr, request.query_parser.get());
		}

		request.query_parser.rewind();
		if (request.query_parser.next("collapse") != -1) {
			query_field.collapse = request.query_parser.get();
		}
	}

	if ((flags & QUERY_FIELD_TIME) != 0) {
		request.query_parser.rewind();
		if (request.query_parser.next("time") != -1) {
			query_field.time = request.query_parser.get();
		} else {
			query_field.time = "1h";
		}
	}

	if ((flags & QUERY_FIELD_PERIOD) != 0) {
		request.query_parser.rewind();
		if (request.query_parser.next("period") != -1) {
			query_field.period = request.query_parser.get();
		} else {
			query_field.period = "1m";
		}
	}

	request.query_parser.rewind();
	if (request.query_parser.next("selector") != -1) {
		query_field.selector = request.query_parser.get();
	}

	return query_field;
}








static const ct_type_t&
resolve_ct_type(Request& request, const std::vector<const ct_type_t*>& ct_types)
{
	L_CALL("resolve_ct_type(<request>, <ct_types>)");

	const auto& acceptable_type = get_acceptable_type(request, ct_types);
	auto accepted_ct_type = is_acceptable_type(acceptable_type, ct_types);
	if (accepted_ct_type == nullptr) {
		accepted_ct_type = &no_type;
	}

	return *accepted_ct_type;
}


static const ct_type_t&
resolve_ct_type(Request& request, const ct_type_t& ct_type)
{
	L_CALL("resolve_ct_type(<request>, {})", repr(ct_type.to_string()));

	std::vector<const ct_type_t*> ct_types;
	if (!ct_type.empty()) {
		if (ct_type == json_type || ct_type == x_json_type) {
			ct_types.push_back(&json_type);
			ct_types.push_back(&x_json_type);
		} else if (ct_type == yaml_type || ct_type == x_yaml_type) {
			ct_types.push_back(&yaml_type);
			ct_types.push_back(&x_yaml_type);
		} else if (ct_type == msgpack_type || ct_type == x_msgpack_type) {
			ct_types.push_back(&msgpack_type);
			ct_types.push_back(&x_msgpack_type);
		} else if (ct_type == ndjson_type || ct_type == x_ndjson_type) {
			ct_types.push_back(&ndjson_type);
			ct_types.push_back(&x_ndjson_type);
		} else {
			ct_types.push_back(&ct_type);
		}
	} else {
		ct_types = msgpack_serializers;
	}

	return resolve_ct_type(request, ct_types);
}


static const ct_type_t*
is_acceptable_type(const ct_type_t& ct_type_pattern, const ct_type_t* ct_type)
{
	L_CALL("is_acceptable_type({}, {})", repr(ct_type_pattern.to_string()), repr(ct_type->to_string()));

	bool type_ok = false, subtype_ok = false;
	if (ct_type_pattern.first == "*") {
		type_ok = true;
	} else {
		type_ok = ct_type_pattern.first == ct_type->first;
	}
	if (ct_type_pattern.second == "*") {
		subtype_ok = true;
	} else {
		subtype_ok = ct_type_pattern.second == ct_type->second;
	}
	if (type_ok && subtype_ok) {
		return ct_type;
	}
	return nullptr;
}


static const ct_type_t*
is_acceptable_type(const ct_type_t& ct_type_pattern, const std::vector<const ct_type_t*>& ct_types)
{
	L_CALL("is_acceptable_type(({}, <ct_types>)", repr(ct_type_pattern.to_string()));

	for (auto ct_type : ct_types) {
		if (is_acceptable_type(ct_type_pattern, ct_type) != nullptr) {
			return ct_type;
		}
	}
	return nullptr;
}


template <typename T>
static const ct_type_t&
get_acceptable_type(Request& request, const T& ct)
{
	L_CALL("get_acceptable_type()");

	if (request.accept_set.empty()) {
		return no_type;
	}
	for (const auto& accept : request.accept_set) {
		if (is_acceptable_type(accept.ct_type, ct)) {
			return accept.ct_type;
		}
	}
	const auto& accept = *request.accept_set.begin();
	auto indent = accept.indent;
	if (indent != -1) {
		request.indented = indent;
	}
	return accept.ct_type;
}


// Content negotiation: render a MsgPack object as the bytes + content-type for a
// negotiated ct_type. Pure (no client state) -- a file-scope free function so the
// forthcoming SearchService can format responses without an HttpClient. (Leg 2
// stage 1: extracting the shared response helpers off HttpClient `this`.)
static std::pair<std::string, std::string>
serialize_response(const MsgPack& obj, const ct_type_t& ct_type, int indent, bool serialize_error)
{

	if (ct_type == no_type) {
		return std::make_pair("", "");
	}
	if (ct_type == json_type) {
		return std::make_pair(obj.to_string(indent), json_type.to_string() + "; charset=utf-8");
	}
	if (ct_type == x_json_type) {
		return std::make_pair(obj.to_string(indent), x_json_type.to_string() + "; charset=utf-8");
	}
	if (ct_type == yaml_type) {
		return std::make_pair(obj.to_string(indent), yaml_type.to_string() + "; charset=utf-8");
	}
	if (ct_type == x_yaml_type) {
		return std::make_pair(obj.to_string(indent), x_yaml_type.to_string() + "; charset=utf-8");
	}
	if (ct_type == msgpack_type) {
		return std::make_pair(obj.serialize(), msgpack_type.to_string() + "; charset=utf-8");
	}
	if (ct_type == x_msgpack_type) {
		return std::make_pair(obj.serialize(), x_msgpack_type.to_string() + "; charset=utf-8");
	}
	if (ct_type == html_type) {
		std::function<std::string(const msgpack::object&)> html_serialize = serialize_error ? msgpack_to_html_error : msgpack_to_html;
		return std::make_pair(obj.external(html_serialize), html_type.to_string() + "; charset=utf-8");
	}
	/*if (ct_type == text_type)) {
		error:
			{{ ERROR_CODE }} - {{ MESSAGE }}

		obj:
			{{ key1 }}: {{ val1 }}
			{{ key2 }}: {{ val2 }}
			...

		array:
			{{ val1 }}, {{ val2 }}, ...
	}*/
	THROW(SerializationError, "Type is not serializable");
}


static void
write_http_response(Request& request, enum http_status status, const MsgPack& obj, const std::string& location, const ct_type_t& ct_type)
{
	L_CALL("write_http_response()");

	if (obj.is_undefined()) {
		emit_response(request, status, HTTP_STATUS_RESPONSE | HTTP_HEADER_RESPONSE | HTTP_BODY_RESPONSE, "", location);
		return;
	}

	auto& resolved_ct_type = ct_type.empty() ? resolve_ct_type(request) : ct_type;

	if (status == HTTP_STATUS_NOT_ACCEPTABLE) {
		if (resolved_ct_type.empty()) {
			emit_response(request, status, HTTP_STATUS_RESPONSE | HTTP_HEADER_RESPONSE | HTTP_BODY_RESPONSE, "", location);
			return;
		}
	}

	try {
		auto result = serialize_response(obj, resolved_ct_type, request.indented, (int)status >= 400);
		emit_response(request, status, HTTP_STATUS_RESPONSE | HTTP_HEADER_RESPONSE | HTTP_BODY_RESPONSE | HTTP_CONTENT_TYPE_RESPONSE, result.first, location, result.second);
	} catch (const SerializationError& exc) {
		if (status == HTTP_STATUS_NOT_ACCEPTABLE) {
			emit_response(request, status, HTTP_STATUS_RESPONSE | HTTP_HEADER_RESPONSE | HTTP_BODY_RESPONSE, "", location);
		} else {
			write_http_response(request, HTTP_STATUS_NOT_ACCEPTABLE, MsgPack({
				{ RESPONSE_STATUS, static_cast<unsigned>(HTTP_STATUS_NOT_ACCEPTABLE) },
				{ RESPONSE_TYPE, http_status_str(HTTP_STATUS_NOT_ACCEPTABLE) },
				{ RESPONSE_MESSAGE, { MsgPack({ exc.what() }) } }
			}), location);
		}
		return;
	}
}






Request::Request() :
	mode(Mode::FULL),
	view(nullptr),
	begining(true),
	ending(false),
	atom_ending(false),
	atom_ended(false),
	raw_peek(0),
	raw_offset(0),
	size(0),
	response_status(static_cast<http_status>(0)),
	response_size(0),
	echo(false),
	human(false),
	comments(true),
	indented(-1),
	expect_100(false),
	closing(false),
	begins(std::chrono::steady_clock::now())
{
	// Count this as an in-flight HTTP request so a graceful shutdown waits for it
	// to finish (ready_to_end_http() == !http_clients). The counter must stay wired,
	// or a single SIGINT/SIGTERM drops active requests.
	if (auto manager = XapiandManager::manager()) {
		++manager->http_clients;
	}

	// In-flight watchdog (recovered v0.4.0 behavior via L_TIMED_VAR): a scheduled
	// WARNING that surfaces a slow or hung request *while it is still running* (before
	// it completes), replaced by a "done" line if it fires. The handle lives on the
	// request (log) so it spans the whole lifetime -- parse, queue, and handling -- and
	// is cleared/completed in ~Request.
	L_TIMED_VAR(log, std::chrono::seconds(10),
		"Request taking too long...",
		"Request took too long!");
}


Request::~Request() noexcept
{
	// Balance the in-flight count taken in the constructor (see there).
	if (auto manager = XapiandManager::manager()) {
		manager->http_clients.fetch_sub(1);
	}

	try {
		if (log) {
			// clean() (not clear()) completes the L_TIMED_VAR watchdog: it cancels the
			// scheduled "taking too long" line silently if the request finished in time,
			// or emits the "done" line ("Request took too long!") if the warning already
			// fired. An external clear() would instead drop the "done" and cancel.
			log->clean();
			log.reset();
		}
	} catch (...) {
		L_EXC("Unhandled exception in destructor");
	}
}


MsgPack
Request::decode(std::string_view body)
{
	L_CALL("Request::decode({})", repr(body));

	std::string ct_type_str = ct_type.to_string();
	if (ct_type_str.empty()) {
		ct_type_str = JSON_CONTENT_TYPE;
	}

	MsgPack decoded;
	rapidjson::Document rdoc;

	constexpr static auto _ = phf::make_phf({
		hhl(JSON_CONTENT_TYPE),
		hhl(X_JSON_CONTENT_TYPE),
		hhl(YAML_CONTENT_TYPE),
		hhl(X_YAML_CONTENT_TYPE),
		hhl(MSGPACK_CONTENT_TYPE),
		hhl(X_MSGPACK_CONTENT_TYPE),
		hhl(NDJSON_CONTENT_TYPE),
		hhl(X_NDJSON_CONTENT_TYPE),
		hhl(FORM_URLENCODED_CONTENT_TYPE),
		hhl(X_FORM_URLENCODED_CONTENT_TYPE),
	});
	switch (_.fhhl(ct_type_str)) {
		case _.fhhl(NDJSON_CONTENT_TYPE):
		case _.fhhl(X_NDJSON_CONTENT_TYPE):
			decoded = MsgPack::ARRAY();
			for (auto json : Split<std::string_view>(body, '\n')) {
				json_load(rdoc, json);
				decoded.append(rdoc);
			}
			ct_type = json_type;
			return decoded;
		case _.fhhl(JSON_CONTENT_TYPE):
		case _.fhhl(X_JSON_CONTENT_TYPE):
			json_load(rdoc, body);
			decoded = MsgPack(rdoc);
			ct_type = json_type;
			return decoded;
		case _.fhhl(YAML_CONTENT_TYPE):
		case _.fhhl(X_YAML_CONTENT_TYPE):
			yaml_load(rdoc, body);
			decoded = MsgPack(rdoc);
			ct_type = yaml_type;
			return decoded;
		case _.fhhl(MSGPACK_CONTENT_TYPE):
		case _.fhhl(X_MSGPACK_CONTENT_TYPE):
			decoded = msgpack_load(body);
			ct_type = msgpack_type;
			return decoded;
		case _.fhhl(FORM_URLENCODED_CONTENT_TYPE):
		case _.fhhl(X_FORM_URLENCODED_CONTENT_TYPE):
			try {
				json_load(rdoc, body);
				decoded = MsgPack(rdoc);
				ct_type = json_type;
			} catch (const std::exception&) {
				decoded = MsgPack(body);
				ct_type = msgpack_type;
			}
			return decoded;
		default:
			decoded = MsgPack(body);
			return decoded;
	}
}


task::task<void>
Request::decode_large_body()
{
	// A body past 64 KiB (an estimate) is decoded in a chore of its own group, so decoding up to the buffered cap
	// costs its reactor no more than the hand-off (docs/design/phase7c.md D12).
	constexpr size_t LARGE_BODY = 64 * 1024;
	if (mode != Mode::FULL || http_req == nullptr || http_req->body.size() <= LARGE_BODY || !_decoded_body.is_undefined()) {
		co_return;
	}
	IndexChores chores(XapiandManager::manager(true)->database_pool->work_pool());
	co_await chores.run(engine::ChoreClass::flush, [this] { decoded_body(); });
}


MsgPack&
Request::decoded_body()
{
	L_CALL("Request::decoded_body()");

	if (_decoded_body.is_undefined()) {
		auto body = body_view();
		if (!body.empty()) {
			_decoded_body = decode(body);
		}
	}
	return _decoded_body;
}


// The unpacker of a top-level array's elements: as the body's own, with the array one of its MAX_JSON_DEPTH levels.
static msgpack::unpacker
make_element_unpacker()
{
	return msgpack::unpacker([](msgpack::type::object_type, std::size_t, void*) { return true; }, nullptr, MSGPACK_UNPACKER_INIT_BUFFER_SIZE,
		msgpack::unpack_limit(0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, MAX_JSON_DEPTH - 1));
}


bool
Request::append(const char* at, size_t length)
{
	L_CALL("Request::append(<at>, <length>)");

	bool signal_pending = false;

	switch (mode) {
		case Mode::FULL:
			raw.append(std::string_view(at, length));
			break;

		case Mode::STREAM:
			assert(has_content_length);

			raw.append(std::string_view(at, length));
			signal_pending = true;
			break;

		case Mode::STREAM_NDJSON:
			assert(has_content_length);

			if (length) {
				raw.append(std::string_view(at, length));

				auto new_raw_offset = raw.find_first_of('\n', raw_peek);
				while (new_raw_offset != std::string::npos) {
					auto json = std::string_view(raw).substr(raw_offset, new_raw_offset - raw_offset);
					raw_offset = raw_peek = new_raw_offset + 1;
					new_raw_offset = raw.find_first_of('\n', raw_peek);
					if (!json.empty()) {
						try {
							rapidjson::Document rdoc;
							json_load(rdoc, json);
							signal_pending = true;
							objects.emplace_back(rdoc);
						} catch (const std::exception&) {
							L_EXC("Cannot load object");
						}
					}
				}

				// Drop the parsed prefix so `raw` holds only the unparsed remainder (a
				// partial line) -- keeps memory O(one line + one chunk) while streaming a
				// multi-gigabyte NDJSON body, instead of retaining the whole body.
				if (raw_offset != 0) {
					raw.erase(0, raw_offset);
					raw_peek -= raw_offset;
					raw_offset = 0;
				}
			}

			if (!length) {
				auto json = std::string_view(raw).substr(raw_offset);
				raw_offset = raw_peek = raw.size();
				if (!json.empty()) {
					try {
						rapidjson::Document rdoc;
						json_load(rdoc, json);
						signal_pending = true;
						objects.emplace_back(rdoc);
					} catch (const std::exception&) {
						L_EXC("Cannot load object");
					}
				}
			}

			break;

		case Mode::STREAM_MSGPACK: {
			assert(has_content_length);

			// A non-empty top-level array streams as its elements: its header is taken here, and each chunk's
			// complete elements arrive as one array, the shape the whole array had for the indexer.
			const bool last = length == 0;
			const char* head = nullptr;   // an empty array's header, which the unpacker reads as before
			if (body_array == BodyArray::unknown && length) {
				const auto b = static_cast<std::uint8_t>(*at);
				body_array = (b & 0xf0) == 0x90 || b == 0xdc || b == 0xdd ? BodyArray::header : BodyArray::none;
			}
			if (body_array == BodyArray::header && length) {
				const auto first = array_header_size != 0 ? array_header[0] : static_cast<std::uint8_t>(*at);
				const std::size_t size = first == 0xdc ? 3 : first == 0xdd ? 5 : 1;
				const auto take = std::min(size - array_header_size, length);
				memcpy(array_header + array_header_size, at, take);
				array_header_size += take;
				at += take;
				length -= take;
				if (array_header_size == size) {
					std::uint32_t count = size == 1 ? first & 0x0f : 0;
					for (std::size_t i = 1; i < size; ++i) {
						count = count << 8 | array_header[i];
					}
					if (count == 0) {
						body_array = BodyArray::none;
						head = reinterpret_cast<const char*>(array_header);
					} else {
						body_array = BodyArray::elements;
						array_left = count;
						unpacker.emplace(make_element_unpacker());
					}
				}
			}
			if (body_array == BodyArray::elements && array_left == 0 && length) {
				THROW(ClientError, "The request body holds more than its top-level array declares");
			}

			const auto feed = [this](const char* bytes, std::size_t size) {
				auto& up = body_unpacker();
				up.reserve_buffer(size);
				memcpy(up.buffer(), bytes, size);
				up.buffer_consumed(size);
			};
			if (head != nullptr) {
				feed(head, array_header_size);
			}
			if (length) {
				feed(at, length);
			}

			if (body_array == BodyArray::elements) {
				if (length) {
					std::vector<msgpack::object_handle> elements;
					try {
						msgpack::object_handle result;
						while (array_left != 0 && unpacker->next(result)) {
							--array_left;
							elements.push_back(std::move(result));
						}
					} catch (const std::exception& exc) {
						THROW(ClientError, "The request body's top-level array holds an invalid element: {}", exc.what());
					}
					if (!elements.empty()) {
						std::vector<msgpack::object> items;
						items.reserve(elements.size());
						for (const auto& element : elements) {
							items.push_back(element.get());
						}
						msgpack::object chunk;
						chunk.type = msgpack::type::ARRAY;
						chunk.via.array.size = static_cast<std::uint32_t>(items.size());
						chunk.via.array.ptr = items.data();
						signal_pending = true;
						objects.emplace_back(std::as_const(chunk));
					}
					if (array_left == 0 && unpacker->nonparsed_size() != 0) {
						THROW(ClientError, "The request body holds more than its top-level array declares");
					}
				}
			} else if (head != nullptr || length) {
				try {
					msgpack::object_handle result;
					while (unpacker->next(result)) {
						signal_pending = true;
						objects.emplace_back(result.get());
					}
				} catch (const std::exception&) {
					L_EXC("Cannot load object");
				}
			}

			if (last && (body_array == BodyArray::header || (body_array == BodyArray::elements && array_left != 0))) {
				THROW(ClientError, "The request body ended inside its top-level array");
			}
			break;
		}
	}

	return signal_pending;
}

task::task<void>
Request::parse_ahead(std::string chunk, bool last)
{
	// The chunk is parsed in a chore of the request's group, so a body of any size costs its reactor no more than
	// the hand-off; the parser's state (raw, unpacker, objects) is touched by one chore at a time, and by this
	// task between them.
	const auto parse = [this, &chunk, last] {
		if (!last) {
			append(chunk.data(), chunk.size());
		} else {
			append(nullptr, 0);   // flush any trailing streamed object
		}
	};
	if (parse_chores != nullptr) {
		co_await parse_chores->run(engine::ChoreClass::flush, parse);
	} else {
		parse();
	}
}


task::task<void>
Request::feed_whole_body()
{
	// A streamed-mode body that arrived whole (it was under the buffered cap): parse it like the chunks of a
	// stream, in one chore, straight from the request's buffer.
	if (http_req == nullptr || http_req->body_stream != nullptr) {
		co_return;
	}
	const auto parse = [this] {
		if (!http_req->body.empty()) {
			append(http_req->body.data(), http_req->body.size());
		}
		append(nullptr, 0);   // flush any trailing streamed object
	};
	if (parse_chores != nullptr) {
		co_await parse_chores->run(engine::ChoreClass::flush, parse);
	} else {
		parse();
	}
}


task::task<bool>
Request::read_chunk(std::string& chunk)
{
	if (http_req == nullptr || !http_req->body_stream) {
		co_return false;
	}
	auto& stream = *http_req->body_stream;
	const asio::error_code ec = co_await stream.read(chunk, http_req->cancel_token());
	if (!ec) {
		co_return true;
	}
	if (ec == asio::error::eof) {
		received = std::chrono::steady_clock::now();   // the body is complete: deadline_of counts from here
		co_return false;
	}
	if (ec == asio::error::operation_aborted) {
		throw task::cancelled{};   // the request's token: the client went away or the service is stopping
	}
	THROW(ClientError, "The request body ended early");
}


msgpack::unpacker&
Request::body_unpacker()
{
	if (!unpacker) {
		unpacker.emplace(make_msgpack_unpacker());
	}
	return *unpacker;
}


task::task<bool>
Request::next_batch(std::vector<MsgPack>& batch)
{
	L_CALL("Request::next_batch(<&batch>)");

	assert(has_content_length);
	assert(mode == Mode::STREAM_MSGPACK || mode == Mode::STREAM_NDJSON);

	batch.clear();
	for (;;) {
		if (!objects.empty()) {
			batch.assign(std::make_move_iterator(objects.begin()), std::make_move_iterator(objects.end()));
			objects.clear();
			co_return true;
		}
		// The objects are drained. On the streaming path, await the next raw body chunk from the
		// flow-controlled BodyStream and parse it (append() fills the deque); on the buffered path (no
		// stream) the body was already fed whole, so an empty deque means done.
		if (http_req == nullptr || !http_req->body_stream || body_ended) {
			co_return false;
		}
		std::string chunk;
		if (co_await read_chunk(chunk)) {
			co_await parse_ahead(std::move(chunk), false);
		} else {
			body_ended = true;
			co_await parse_ahead({}, true);
		}
	}
}




// ---------------------------------------------------------------------------
// SearchService (Leg 2 stage 3c): Xapiand's search engine as one
// http::HttpHandler. Defined here (not in search_service.cc) because it
// drives the file-scope request pipeline above -- process_header, url_resolve,
// dispatch_request, the *_view functions, emit_response -- all internal to this
// translation unit. When http::HttpConnection serves a request it calls handle();
// the legacy HttpClient path is unchanged and retires once the swap is proven.
// ---------------------------------------------------------------------------

// Map an HTTP method name (as http-parser parsed it into http::Request.method,
// e.g. "COUNT") back to the enum the dispatch switches on. Covers Xapiand's custom
// verbs via the same METHODS_OPTIONS table used for the URL-command / override maps.
static enum http_method
method_from_string(std::string_view m)
{
	auto lower = strings::lower(m);
	switch (http_methods.fhhl(lower)) {
		#define OPTION(name, str) \
		case http_methods.fhhl(str): \
			return HTTP_##name;
		METHODS_OPTIONS()
		#undef OPTION
		default:
			return static_cast<enum http_method>(0xff);  // unknown -> dispatch default -> 405
	}
}


// The most handles a reactor lets queue in its heavy lane before it refuses new requests (docs/design/phase7c.md D2).
static constexpr std::size_t DEMOTED_ADMISSION_CAP = 256;


std::unique_ptr<http::RequestExtension>
SearchService::create_extension(const http::Request& /*hreq*/)
{
	// The second admission count (the first is the reactor's in-flight gate): resumptions of heavy
	// requests that wait in the heavy lane. Over its cap the loop is saturated, so the request is
	// refused before its body is read.
	if (auto* host = dynamic_cast<engine::AsioHost*>(engine::Host::current())) {
		const auto demoted = host->scheduler().demoted();
		auto& metrics = Metrics::metrics();
		Metrics::raise_peak(metrics.scheduler_demoted_peak, demoted);
		// The reactor's gate admitted this request just before: its count includes it.
		const auto& manager = XapiandManager::manager();
		for (std::size_t i = 0; manager && manager->http_service && i < manager->http_hosts.size(); ++i) {
			if (manager->http_hosts[i].get() == host) {
				Metrics::raise_peak(metrics.admission_inflight_peak, static_cast<std::size_t>(manager->http_service->reactor(i).gate().inflight.load(std::memory_order_relaxed)));
				break;
			}
		}
		if (demoted >= DEMOTED_ADMISSION_CAP) {
			throw http::RequestRejected(503, "The server is busy", http::RejectionContent::Text, 1);
		}
	}
	// Allocate Xapiand's per-request state as the http::Request's extension. It is
	// populated in handle() (which runs guarded by the connection's error backstop),
	// because that setup -- process_header()'s Accept parsing + method override -- can
	// throw, and create_extension() runs unguarded in the connection's parse path.
	return std::make_unique<Request>();
}


bool
SearchService::wants_body_stream(const http::Request& hreq)
{
	const auto method = method_from_string(hreq.method);

	// A blob past the buffered cap streams to its shard's group as it arrives (D12): the request needs its length
	// up front. Which requests can take a stream is checked once the route is known (handle).
	if (method == HTTP_PUT || method == HTTP_POST) {
		const auto length = hreq.header("Content-Length");
		if (length.empty() || std::strtoull(std::string(length).c_str(), nullptr, 10) <= BUFFERED_BODY_CAP) { return false; }
		return is_stored_type(ct_type_t(hreq.content_type()));
	}

	// Stream a whole-database RESTORE with a bulk body (NDJSON / MsgPack, no doc id): handle()
	// runs while the body arrives and restore_database_view awaits it chunk by chunk --
	// O(buffer) memory for a dump of any size. A single-document RESTORE (id present) and every
	// other request buffer.
	if (method != HTTP_RESTORE) { return false; }
	if (hreq.header("Content-Length").empty()) { return false; }
	ct_type_t ct(hreq.content_type());
	if (ct != ndjson_type && ct != x_ndjson_type && ct != msgpack_type && ct != x_msgpack_type) { return false; }
	PathParser pp;
	if (pp.init(hreq.path) >= PathParser::State::END) { return false; }   // invalid path
	return pp.get_id().empty();                                           // no id -> whole database
}


task::task<void>
SearchService::handle(http::Request& hreq, http::ResponseWriter& response)
{
	Request& request = hreq.ext<Request>();   // the extension create_extension() built
	ENGINE_CENSUS_REQUEST(census_request, hreq.method, hreq.target);
	// A request starts light: on every exit, a throw included, the connection goes on light, so its next read and
	// request leave the heavy lane this one may have entered (docs/design/loop-scheduling.md D2 f).
	struct LightOnExit {
		~LightOnExit() { task::enter_light(); }
	} light_on_exit;
	request.http_req = &hreq;                 // the source of truth for every HTTP fact
	request.response_writer = &response;       // the response path emits through the library writer

	// A client that goes away, or a shutdown, stops the request's reads at their next checkpoint;
	// a write that was admitted completes and its response is attempted. The request's token is
	// http's (Request::cancel_token()); a read that waits for a streamed body ends with it too.
	const task::cancel_token token = hreq.cancel_token();
	request.budget.emplace(REQUEST_SLICE, token, REQUEST_LIGHT_SLICES);

	// HTTP facts from the library request (keep-alive/close, version).
	request.http_major = hreq.http_major;
	request.http_minor = hreq.http_minor;
	request.keep_alive = hreq.keep_alive;

	request.method = method_from_string(hreq.method);
	request.path = hreq.target;          // url_resolve() splits path + query out of this

	// A request carrying a body advertises it with a Content-Length and/or a
	// Content-Type; mirror that so dispatch_request() picks the same body mode the
	// legacy parser would (a RESTORE/bulk with an NDJSON/MsgPack content-type streams,
	// and streams gracefully even when the body is empty). content_length feeds the
	// buffer reserve.
	if (!hreq.header("Content-Length").empty() || !hreq.content_type().empty() || !hreq.body.empty()) {
		request.has_content_length = true;
	}
	{
		auto cl = hreq.header("Content-Length");
		if (!cl.empty()) {
			request.content_length = static_cast<size_t>(std::strtoull(std::string(cl).c_str(), nullptr, 10));
		} else {
			request.content_length = hreq.body.size();
		}
	}

	// Replay the header processing the parser callback does (accept / accept-encoding /
	// content-type / expect / method-override), so content negotiation matches exactly.
	for (const auto& kv : hreq.headers) {
		process_header(request, kv.first, kv.second);
	}

	request.atom_ending = true;
	request.atom_ended = true;
	request.ending = true;
	request.received = std::chrono::steady_clock::now();

	// Dispatch, then feed the body (if not streamed) and run the selected view.
	// Engine and ClientError exceptions propagate to the connection, which calls
	// SearchService::on_error() -- the app's error-to-status mapping.
	if (dispatch_request(request) == 0 && request.view != nullptr) {
		// A FULL request reads its body straight from http_req (via body_view() /
		// decoded_body()) -- no copy. A bulk body (RESTORE) is parsed by its view, in a chore of
		// its own group: next_batch() awaits and parses each chunk of a stream, and
		// feed_whole_body() parses one that arrived whole.

		// A streamed body is read by the one view that wants it; any other answers 413 without reading it.
		if (hreq.body_stream != nullptr && request.view != &restore_database_view && request.view != &write_document_view) {
			write_status_response(request, HTTP_STATUS_PAYLOAD_TOO_LARGE, strings::format("The body is past the {} limit of this request", strings::from_bytes(BUFFERED_BODY_CAP)));
			response.set_close();
			co_return;
		}
		// The view is a child task of the connection on this reactor's scheduler: it suspends for a
		// turn, a chore or a slice, and the loop serves other requests meanwhile.
		auto* host = dynamic_cast<engine::AsioHost*>(engine::Host::current());
		if (host == nullptr || &host->scheduler() != &hreq.scheduler()) {
			THROW(Error, "The request does not run on a reactor bound to its host");
		}
		try {
			co_await engine::counted(*host, request.decode_large_body());
			co_await engine::counted(*host, request.view(request));
		} catch (const task::cancelled&) {
			Metrics::metrics().xapiand_http_requests_cancelled.Increment();
			// The reads stopped at a checkpoint; say so to a client that is still there.
			if (request.response_status == static_cast<http_status>(0)) {
				write_status_response(request, HTTP_STATUS_SERVICE_UNAVAILABLE, "The request was cancelled");
			}
			response.set_close();
		}
	}
	ENGINE_CENSUS_STATUS(census_request, request.response_status);

	if (request.closing) {
		response.set_close();
	}
}


// The application's error-to-status mapping, invoked by the http::HttpConnection when
// handle() throws without having answered (the library owns only the generic 500
// fallback). Rethrow to inspect the type; catch_http_errors maps engine / ClientError /
// Datetime / Cartesian to the right status, then write_status_response emits it -- the
// same mapping handled_errors did on the legacy path.
void
SearchService::on_error(std::exception_ptr error, const http::Request& hreq, http::ResponseWriter& response)
{
	Request& request = hreq.ext<Request>();

	auto http_errors = catch_http_errors([&]{ std::rethrow_exception(error); return 0; });
	std::optional<engine::rev> current_version;
	try {
		std::rethrow_exception(error);
	} catch (const engine::Error& exc) {
		current_version = exc.current_version;
	} catch (...) { }
	if (request.response_status == static_cast<http_status>(0)) {
		if (http_errors.error_code == HTTP_STATUS_SERVICE_UNAVAILABLE && request.retry_after == 0) {
			request.retry_after = 1;   // every 503 is a try-again: no root answer, no quorum, an unplaced shard
		}
		write_status_response(request, http_errors.error_code, http_errors.error, current_version);
	} else {
		// A response was already emitted before the error; the writer is one-shot,
		// so just close the connection (mirrors handled_errors' detach()).
		response.set_close();
	}

	if (request.closing) {
		response.set_close();
	}
}


// The options for the http_log::AccessLog middleware wrapping SearchService (see
// search_service.h). The body prettifier decodes a JSON / YAML / MsgPack body back to
// a MsgPack and renders it with DEFAULT_INDENTATION, reproducing what Request::to_text
// / Response::to_text did before the Response class was removed. The previewable-type
// set and per-status levels use http-log's Xapiand-faithful defaults.
http_log::Options
make_http_log_options()
{
	http_log::Options options;
	options.prettify = [](std::string_view ct, std::string_view body) -> std::optional<std::string> {
		try {
			MsgPack decoded;
			rapidjson::Document rdoc;
			if (ct.find("json") != std::string_view::npos) {
				json_load(rdoc, body);
				decoded = MsgPack(rdoc);
			} else if (ct.find("yaml") != std::string_view::npos) {
				yaml_load(rdoc, body);
				decoded = MsgPack(rdoc);
			} else if (ct.find("msgpack") != std::string_view::npos) {
				decoded = msgpack_load(body);
			} else {
				return std::nullopt;
			}
			return decoded.to_string(DEFAULT_INDENTATION);
		} catch (...) {
			return std::nullopt;
		}
	};
	return options;
}
