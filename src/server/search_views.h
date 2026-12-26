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

#pragma once

#include "config.h"                         // for the build's configuration

#include <chrono>                           // for std::chrono, std::chrono::steady_clock, std::chrono::time_point
#include <condition_variable>               // for std::condition_variable
#include <cstdint>                          // for std::uint8_t, std::uint32_t
#include <deque>                            // for std::deque
#include <memory>                           // for shared_ptr
#include <optional>                         // for std::optional
#include <mutex>                            // for std::mutex, std::lock_guard
#include <set>                              // for std::set
#include <stdio.h>                          // for size_t
#include <string>                           // for std::string
#include <sys/types.h>                      // for ssize_t
#include <utility>                          // for std::pair
#include <vector>                           // for std::vector

#include "compressor_deflate.h"             // for DeflateCompressData
#include "database/data.h"                  // for ct_type_t, accept_set_t
#include "database/index_delete.h"          // for IndexGates::hold
#include "database/utils.h"                 // for make_msgpack_unpacker
#include "engine/chores.h"                   // for engine::Chores
#include "endpoint.h"                       // for Endpoints
#include "hashes.hh"                        // for hhl
#include "http_parser.h"                    // for http_parser, http_parser_settings
#include "http_message.h"                   // for http::Request, http::RequestExtension (Leg 2 stage 3d)
#include "msgpack.h"                        // for MsgPack
#include "phf.hh"                           // for phf::make_phf
#include "task.hh"                          // for task::task
#include "url_parser.h"                     // for PathParser, QueryParser


class UUIDGenerator;
class Logging;
struct query_field_t;


#define HTTP_STATUS_RESPONSE            (1 << 0)
#define HTTP_HEADER_RESPONSE            (1 << 1)
#define HTTP_BODY_RESPONSE              (1 << 2)
#define HTTP_CONTENT_TYPE_RESPONSE      (1 << 3)
#define HTTP_CONTENT_ENCODING_RESPONSE  (1 << 4)
#define HTTP_CONTENT_LENGTH_RESPONSE    (1 << 5)
#define HTTP_OPTIONS_RESPONSE           (1 << 6)


class Request;
// The endpoint views are now file-scope free functions (Leg 2 stage 3c-3), so a
// request's selected view is a plain function pointer, not a member pointer.
using view_function = task::task<void>(*)(Request&);

// The generic HTTP library's output seam (Kronuz/http). Forward-declared so a
// Request can carry a pointer to the ResponseWriter it is served through by the
// http::HttpConnection that runs it (Leg 2 stage 3c).
namespace http { class ResponseWriter; }


ENUM_CLASS(RequestMode, int,
	FULL,
	STREAM,
	STREAM_NDJSON,
	STREAM_MSGPACK
)


// Xapiand's per-request working state -- now the typed EXTENSION of the library's
// http::Request (http::RequestExtension), not a parallel request object: the
// http::HttpConnection builds one via SearchService::create_extension() and it
// lives on the http::Request for the request's life. It carries only search-side
// state (the decoded body, resolved endpoints, tokenized URL, content negotiation,
// timings); the HTTP facts (method string, path, query, headers, body, version,
// keep-alive) belong to the http::Request it points at via `http_req`. (Leg 2 3d.)
class Request : public http::RequestExtension {
	MsgPack _decoded_body;

	MsgPack decode(std::string_view body);

public:
	using Mode = RequestMode;

	// The library request this state extends (set in SearchService::handle); the
	// source of truth for every HTTP fact, so nothing here duplicates it.
	const http::Request* http_req = nullptr;

	Mode mode;

	// The response being built (formerly a separate Response object; flattened here so
	// there is no parallel response class -- it is emitted through the library's
	// ResponseWriter). `response_blob` is the serialized body, `response_ct_type` its
	// content-type, and `response_status` the status once emitted (0 = not yet).
	// Content-Encoding is applied by the library, not here.
	ct_type_t response_ct_type;
	std::string response_blob;
	std::atomic<http_status> response_status;
	size_t response_size;
	unsigned retry_after = 0;   // seconds for the `Retry-After` header of an answer that turns the request away; 0: none

	// The ResponseWriter this request is served through (set by SearchService::handle
	// from the http::HttpConnection). The response path emits through it. (Leg 2 stage 3c.)
	http::ResponseWriter* response_writer = nullptr;
	view_function view;

	std::string _header_name;

	// The Accept set the request negotiates by, shared by the requests that sent the same value; null until set.
	std::shared_ptr<const accept_set_t> accept_set;
	const accept_set_t& accepts() const noexcept;   // the set, or an empty one while null

	enum http_method method;
	std::string path;

	// HTTP facts derived from the library request (formerly read off an embedded
	// http_parser). keep_alive already folds in the version + Connection header
	// (http_should_keep_alive); has_content_length / content_length drive the body
	// mode + buffer reserve.
	bool keep_alive = true;
	int http_major = 1;
	int http_minor = 1;
	bool has_content_length = false;
	size_t content_length = 0;

	std::string headers;
	std::string text;  // The text representation of the body (for logging purposes mostly) goes here

	bool begining;
	bool ending;

	std::atomic_bool atom_ending;  // ending requests have received all body
	std::atomic_bool atom_ended;

	std::condition_variable pending;
	std::mutex pending_mtx;
	bool has_pending;

	std::string raw;
	size_t raw_peek;
	size_t raw_offset;

	// The objects parsed from a bulk body and not yet taken (touched by one chore at a time and by the
	// request's task between them, so it needs no lock), and where the chunks of a stream are parsed.
	std::deque<MsgPack> objects;
	engine::Chores* parse_chores = nullptr;
	bool body_ended = false;
	// A streamed MessagePack body's unpacker, depth-limited, made at its first use (body_unpacker()): a request
	// without such a body allocates (and frees) no 64 KiB buffer.
	std::optional<msgpack::unpacker> unpacker;

	// A streamed MessagePack body that is one non-empty top-level array streams as its elements: its header's
	// bytes, then the elements it still declares (docs/perf/bulk-load-rss.md).
	enum class BodyArray : std::uint8_t { unknown, header, elements, none };
	BodyArray body_array = BodyArray::unknown;
	std::uint8_t array_header[5] = {};
	std::uint8_t array_header_size = 0;
	std::uint32_t array_left = 0;

	ct_type_t ct_type;

	// Resolved index endpoints for this request. Was an HttpClient member, but it
	// is per-request state (and a connection-level member is wrong under request
	// pipelining), so it lives on the Request now. (Leg 2 stage 1.)
	Endpoints endpoints;

	// The gates of the indexes this request may create or write, held until it ends (docs/mechanisms/index-delete.md).
	std::vector<IndexGates::hold> gate_holds;

	size_t size;

	bool echo;
	bool human;
	bool comments;
	int indented;
	bool expect_100;
	bool closing;

	PathParser path_parser;
	QueryParser query_parser;

	std::shared_ptr<Logging> log;

	std::chrono::steady_clock::time_point begins;
	std::chrono::steady_clock::time_point received;
	std::chrono::steady_clock::time_point processing;
	std::chrono::steady_clock::time_point ready;
	std::chrono::steady_clock::time_point ends;


	// The request's time slice, on http's cancel token (set by SearchService::handle): the view's task awaits the
	// budget's checkpoints, which a disconnect or a shutdown ends.
	std::optional<task::budget> budget;

	Request();
	~Request() noexcept;

	Request(const Request&) = delete;
	Request(Request&&) = delete;
	Request& operator=(const Request&) = delete;
	Request& operator=(Request&&) = delete;

	bool append(const char* at, size_t length);

	// Parses a chunk of a bulk body (or, with `last`, flushes the trailing object) in a chore of parse_chores.
	task::task<void> parse_ahead(std::string chunk, bool last);

	// Parses a bulk body that arrived whole.
	task::task<void> feed_whole_body();

	// Reads the next chunk of a streamed body into `chunk`; false at the end of the body. Raises task::cancelled when
	// the request's token is requested, and a ClientError when the body failed.
	task::task<bool> read_chunk(std::string& chunk);

	// The objects of the next chunk of a bulk body, parsed; false once the body has ended and none is left.
	task::task<bool> next_batch(std::vector<MsgPack>& batch);

	// The streamed MessagePack body's unpacker, made at the first call.
	msgpack::unpacker& body_unpacker();

	// Decodes a body past 64 KiB in a chore, so decoded_body() finds it done; a smaller one decodes where it is read.
	task::task<void> decode_large_body();

	MsgPack& decoded_body();

	// The request body, read straight from the library request (no copy). For a FULL
	// request that IS the body; a streamed request accumulates into `raw` as scratch,
	// so fall back to it when there is no http_req (defensive; it is always set in the
	// handler path).
	std::string_view body_view() const {
		return http_req != nullptr ? std::string_view(http_req->body) : std::string_view(raw);
	}
};


// The node's own routes name no index: GET /, HEAD /, GET /:info and the selectors of GET / (/.name).
bool is_node_route(PathParser& path_parser);

// Whether a search needs an aggregation spy: its body asks for aggregations (`_aggregations`, `_aggs`) or it
// collapses (its total then counts groups, not matches). A spy makes the search visit and score every match.
bool needs_aggregation_spy(const MsgPack& body, const query_field_t& query_field);

// What GET / answers: the node, its options and its state, reduced by the selector.
MsgPack node_info(std::string_view selector);

// What the request path built where it found nothing kept, and the reads that took the gates' fast path, for tests (tests/test_query_fixed_cost.cc).
namespace request_caches {
std::size_t accept_sets_built() noexcept;   // Accept sets parsed and built from a header value
std::size_t summaries_found() noexcept;     // latency summary children looked up in their family
std::size_t quiet_passes() noexcept;        // reads that passed their gates at once, no delete pending
std::size_t missing_by_value() noexcept;    // GET and HEAD lookups that found no document, answered without a throw
}  // namespace request_caches
