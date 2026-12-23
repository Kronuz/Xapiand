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

#include "endpoint.h"

#include <algorithm>                              // for std::lower_bound

#include "config.h"                               // for XAPIAND_*

#include "fs.hh"                                  // for normalize_path
#include "index_path.h"                           // for index_path::valid
#include "node.h"                                 // for Node::
#include "opts.h"                                 // for opts
#include "serialize.h"                            // for UUIDRepr, Serialize
#include "xapiand_exception.h"                   // for ClientError
#include "xapiand_strings.hh"                             // for strings::format
#include "exception_engine.h"                     // for SerializationError


static inline std::string
normalize(const void *p, size_t size)
{
	const std::string_view segment(static_cast<const char*>(p), size);
	if (Serialize::possiblyUUID(segment)) {
		try {
			return Unserialize::uuid(Serialize::uuid(segment), static_cast<UUIDRepr>(opts.uuid_repr));
		} catch (const SerializationError&) { }
	}
	return {};
}


static inline std::string
normalize_and_partition(const void *p, size_t size)
{
	auto repr = static_cast<UUIDRepr>(opts.uuid_repr);
	std::string serialized_uuid;
	std::string normalized;
	const std::string_view unserialized(static_cast<const char*>(p), size);
	if (Serialize::possiblyUUID(unserialized)) {
		try {
			serialized_uuid = Serialize::uuid(unserialized);
			normalized = Unserialize::uuid(serialized_uuid, repr);
		} catch (const SerializationError& exc) {
			return normalized;
		}
	} else {
		return normalized;
	}

	std::string result;
	switch (repr) {
#ifdef XAPIAND_UUID_GUID
		case UUIDRepr::guid:
			// {00000000-0000-1000-8000-010000000000}
			result.reserve(2 + 8 + normalized.size());
			result.append(&normalized[1 + 14], &normalized[1 + 18]);
			result.push_back('/');
			result.append(&normalized[1 + 9], &normalized[1 + 13]);
			result.push_back('/');
			result.append(normalized);
			break;
#endif
#ifdef XAPIAND_UUID_URN
		case UUIDRepr::urn:
			// urn:uuid:00000000-0000-1000-8000-010000000000
			result.reserve(2 + 8 + normalized.size());
			result.append(&normalized[9 + 14], &normalized[9 + 18]);
			result.push_back('/');
			result.append(&normalized[9 + 9], &normalized[9 + 13]);
			result.push_back('/');
			result.append(normalized);
			break;
#endif
#ifdef XAPIAND_UUID_ENCODED
		case UUIDRepr::encoded:
			if (
				// Is UUID condensed
				serialized_uuid.front() != 1 && (
					// and compacted
					((serialized_uuid.back() & 1) != 0) ||
					// or has node multicast bit "on" for (uuid with Data)
					(serialized_uuid.size() > 5 && ((*(serialized_uuid.rbegin() + 5) & 2) != 0))
				)
			) {
				auto cit = normalized.cbegin();
				auto cit_e = normalized.cend();
				result.reserve(4 + normalized.size());
				if (cit == cit_e) { return result; }
				result.push_back(*cit++);
				if (cit == cit_e) { return result; }
				result.push_back('/');
				result.push_back(*cit++);
				if (cit == cit_e) { return result; }
				result.push_back(*cit++);
				if (cit == cit_e) { return result; }
				result.push_back('/');
				result.push_back(*cit++);
				if (cit == cit_e) { return result; }
				result.push_back(*cit++);
				if (cit == cit_e) { return result; }
				result.push_back('/');
				result.push_back(*cit++);
				if (cit == cit_e) { return result; }
				result.push_back(*cit++);
				if (cit == cit_e) { return result; }
				result.push_back('/');
				result.append(cit, cit_e);
				break;
			}
			[[fallthrough]];
#endif
		default:
		case UUIDRepr::vanilla:
			// 00000000-0000-1000-8000-010000000000
			result.reserve(2 + 8 + normalized.size());
			result.append(&normalized[14], &normalized[18]);
			result.push_back('/');
			result.append(&normalized[9], &normalized[13]);
			result.push_back('/');
			result.append(normalized);
			break;
	}
	return result;
}


// Puts `normalized` in place of the segment of `sz` bytes that ends `buf`. The directories of a partitioned form
// (`6000/0000/` of `6000/0000/<uuid>`) that already precede the segment are not added again, so a normalized path
// normalizes to itself.
static inline void
replace_segment(std::string& buf, size_t sz, const std::string& normalized)
{
	buf.resize(buf.size() - sz);
	const auto cut = normalized.rfind('/');
	if (cut != std::string::npos) {
		const std::string_view dirs(normalized.data(), cut + 1);
		const auto at = buf.size() - std::min(buf.size(), dirs.size());
		if (std::string_view(buf).substr(at) == dirs && (at == 0 || buf[at - 1] == '/' || buf[at - 1] == '.')) {
			buf.append(normalized, cut + 1);
			return;
		}
	}
	buf.append(normalized);
}


using normalizer_t = std::string (*)(const void *, size_t);
template<normalizer_t normalize>
static inline std::string
normalizer(const void *p, size_t size)
{
	std::string buf;
	buf.reserve(size);
	auto q = static_cast<const char *>(p);
	auto p_end = q + size;
	auto oq = q;
	while (q != p_end) {
		char c = *q++;
		switch (c) {
			case '.':
			case '/': {
				auto sz = q - oq - 1;
				if (sz) {
					auto normalized = normalize(oq, sz);
					if (!normalized.empty()) {
						replace_segment(buf, sz, normalized);
					}
				}
				buf.push_back(c);
				oq = q;
				break;
			}
			default:
				buf.push_back(c);
		}
	}
	auto sz = q - oq;
	if (sz) {
		auto normalized = normalize(oq, sz);
		if (!normalized.empty()) {
			replace_segment(buf, sz, normalized);
		}
	}
	return buf;
}

std::string Endpoint::cwd("/");


// An absolute directory, slashed, with no empty, "." or ".." name (nor any other that starts with a dot).
static inline bool
plain_directory(std::string_view dir) noexcept
{
	return strings::startswith(dir, '/') && strings::endswith(dir, '/') && dir.find("//") == std::string_view::npos && dir.find("/.") == std::string_view::npos;
}


// A relative normal form that names its own start (".") or climbs above it ("..").
static inline bool
climbs(std::string_view normalized) noexcept
{
	return normalized == "." || normalized == ".." || strings::startswith(normalized, "../");
}


Endpoint::Endpoint(std::string_view uri, const std::shared_ptr<const Node>& node)
{
	const auto original_uri = uri;
	if (node) {
		node_name = node->lower_name();
	}

	auto protocol = slice_before(uri, "://");
	if (protocol.empty()) {
		protocol = "file";
	}
	auto _query = slice_after(uri, "?");
	std::string_view _path;

	if (protocol == "file") {
		if (node_name.empty()) {
			node_name = Node::get_local_node()->lower_name();
		}
		_path = uri;
	} else {
		_path = slice_after(uri, "/");
		// A node is named by its name: an authority with a port names no node.
		if (uri.find(':') != std::string_view::npos) {
			THROW(ClientError, "Index URI {} is malformed: a node is named without a port", repr(original_uri));
		}
		if (node_name.empty()) {
			if (uri.empty()) {
				node_name = Node::get_local_node()->lower_name();
			} else {
				auto uri_node = Node::get_node(uri);
				if (uri_node) {
					node_name = uri_node->lower_name();
				}
			}
		}
		query = _query;
	}

	// Checked before the path is normalized: the system calls read it as a C string, so a NUL would
	// hide the rest of it from the boundary check below.
	if (!index_path::valid(_path)) {
		THROW(ClientError, "Index path {} holds a byte a name cannot hold", repr(original_uri));
	}

	const bool relative = !strings::startswith(_path, '/');
	if (relative && plain_directory(Endpoint::cwd)) {
		// cwd + _path normalizes to cwd followed by _path's own normal form, unless that climbs out of _path.
		path = normalize_path(_path);
		if (climbs(path)) {
			path.clear();
		}
	}
	if (path.empty()) {
		path = relative ? normalize_path(Endpoint::cwd + std::string(_path)) : normalize_path(_path);
		// An index path, relative or absolute, must name something strictly inside the data directory.
		if (path.size() <= Endpoint::cwd.size() || !strings::startswith(path, Endpoint::cwd)) {
			THROW(ClientError, "Index path {} is empty or outside the data directory", repr(original_uri));
		}
		path.erase(0, Endpoint::cwd.size());
	}
	_path = path;
	// The node's id file; an index there could not be created beside it.
	if (_path == ".xapiand/node" || strings::startswith(_path, ".xapiand/node/")) {
		THROW(ClientError, "Index path {} names the node's id file, a reserved name", repr(original_uri));
	}

	if (opts.uuid_partition) {
		path = normalizer<normalize_and_partition>(_path.data(), _path.size());
	} else {
		path = normalizer<normalize>(_path.data(), _path.size());
	}
}


Endpoint
Endpoint::normal(std::string path, const std::shared_ptr<const Node>& node)
{
	Endpoint endpoint;
	endpoint.path = std::move(path);
	if (node) {
		endpoint.node_name = node->lower_name();
	}
	if (endpoint.node_name.empty()) {
		endpoint.node_name = Node::get_local_node()->lower_name();
	}
	return endpoint;
}


Endpoint::Endpoint(const Endpoint& other, const std::shared_ptr<const Node>& node) :
	path(other.path),
	node_name(node->lower_name()),
	query(other.query)
{
}


Endpoint::Endpoint(Endpoint&& other, const std::shared_ptr<const Node>& node) :
	path(std::move(other.path)),
	node_name(node->lower_name()),
	query(std::move(other.query))
{
}


inline std::string_view
Endpoint::slice_after(std::string_view& subject, std::string_view delimiter) const
{
	size_t delimiter_location = subject.find(delimiter);
	std::string_view output;
	if (delimiter_location != std::string_view::npos) {
		size_t start = delimiter_location + delimiter.size();
		output = subject.substr(start, subject.size() - start);
		if (!output.empty()) {
			subject = subject.substr(0, delimiter_location);
		}
	}
	return output;
}


inline std::string_view
Endpoint::slice_before(std::string_view& subject, std::string_view delimiter) const
{
	size_t delimiter_location = subject.find(delimiter);
	std::string_view output;
	if (delimiter_location != std::string::npos) {
		size_t start = delimiter_location + delimiter.length();
		output = subject.substr(0, delimiter_location);
		subject = subject.substr(start, subject.length() - start);
	}
	return output;
}


std::string
Endpoint::to_string() const
{
	std::string ret;
	if (!path.empty()) {
		ret.reserve(node_name.size() + path.size() + query.size() + 11);
		ret.append("xapiand://");
		ret.append(node_name);
		ret.push_back('/');
		ret.append(path);
		if (!query.empty()) {
			ret.push_back('?');
			ret.append(query);
		}
	}
	return ret;
}


bool
Endpoint::empty()
const noexcept
{
	return (
		path.empty() &&
		node_name.empty() &&
		query.empty()
	);
}


bool
Endpoint::operator<(const Endpoint& other) const
{
	return path != other.path ? path < other.path : node_name < other.node_name;
}


std::shared_ptr<const Node>
Endpoint::node() const
{
	return Node::get_node(node_name);
}


bool
Endpoint::is_active() const
{
	auto n = Node::get_node(node_name);
	return n && n->is_active();
}


bool
Endpoint::is_local() const
{
	auto local_node = Node::get_local_node();
	return !local_node || node_name == local_node->lower_name();
}


size_t
Endpoint::hash() const
{
	static const std::hash<std::string> hash_fn_string;
	return hash_fn_string(path) ^ hash_fn_string(node_name);
}


std::string
Endpoints::to_string() const
{
	std::string ret;
	auto j = cbegin();
	for (int i = 0; j != cend(); ++j, ++i) {
		if (i != 0) {
			ret += ";";
		}
		ret += (*j).to_string();
	}
	return ret;
}


size_t
Endpoints::hash() const
{
	static const std::hash<Endpoint> hash_fn;
	size_t hash = 0;
	for (auto& e : *this) {
		hash ^= hash_fn(e);
	}
	return hash;
}


void
Endpoints::add(const Endpoint& endpoint)
{
	auto it = std::lower_bound(begin(), end(), endpoint); // find proper position in descending order
	if (it == end() || *it != endpoint) {
		insert(it, endpoint);  // insert before iterator it
	}
}


bool
operator==(const Endpoint& le, const Endpoint& re)
{
	return le.path == re.path && le.node_name == re.node_name;
}


bool
operator==(const Endpoints& le, const Endpoints& re)
{
	if (le.size() != re.size()) {
		return false;
	}
	for (size_t i = 0; i < le.size(); ++i) {
		if (le[i] != re[i]) {
			return false;
		}
	}
	return true;
}


bool
operator!=(const Endpoint& le, const Endpoint& re)
{
	return !(le == re);
}


bool
operator!=(const Endpoints& le, const Endpoints& re)
{
	return !(le == re);
}


size_t
std::hash<Endpoint>::operator()(const Endpoint& e) const
{
	return e.hash();
}


size_t
std::hash<Endpoints>::operator()(const Endpoints& e) const
{
	return e.hash();
}
