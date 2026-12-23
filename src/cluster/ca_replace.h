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

// The cluster's CA bundle (docs/design/ca-replace.md D2, D3, D5): one or two CA certificates as
// PEM, newest first, never one CA twice. The record, the directory answer and ca.pem hold it; each
// decoder refuses the same shapes here.

#pragma once

#include <algorithm>    // for std::find
#include <cctype>       // for std::isspace
#include <memory>       // for std::unique_ptr
#include <stdexcept>    // for std::runtime_error
#include <string>       // for std::string
#include <string_view>  // for std::string_view
#include <vector>       // for std::vector

#include <openssl/pem.h>

#include <consensus/transport/admission_join.h>  // for join_detail::Certificate
#include <consensus/transport/founding.h>        // for certificate_pem
#include <consensus/transport/tls.h>             // for key_pin, Fingerprint

namespace cluster {

// A bundle's bound: the CA in use and, mid-replacement, the one it replaces.
inline constexpr std::size_t max_bundle = 2;

namespace bundle_detail {

inline std::string pin_hex(const kronuz::consensus::transport::Fingerprint& pin) {
	static constexpr char digits[] = "0123456789abcdef";
	std::string out;
	for (const auto b : pin) {
		out += digits[b >> 4];
		out += digits[b & 15];
	}
	return out;
}

// The certificates of PEM `text`, in order; throws naming `what` when anything else is in it (a
// key, another block, text between blocks).
inline std::vector<kronuz::consensus::transport::join_detail::Certificate> certificates(std::string_view text, std::string_view what) {
	namespace jd = kronuz::consensus::transport::join_detail;
	const auto refused = [&] { return std::runtime_error(std::string(what) + ": not a sequence of PEM certificates"); };
	std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(text.data(), int(text.size())), BIO_free);
	if (!bio)
		throw std::runtime_error(std::string(what) + ": no memory to read it");
	std::vector<jd::Certificate> out;
	for (;;) {
		char* rest = nullptr;
		const long size = BIO_get_mem_data(bio.get(), &rest);
		std::string_view left(rest, std::size_t(size));
		while (!left.empty() && std::isspace(static_cast<unsigned char>(left.front())))
			left.remove_prefix(1);
		if (left.empty())
			return out;
		if (!left.starts_with("-----BEGIN "))
			throw refused();
		char* name = nullptr;
		char* header = nullptr;
		unsigned char* data = nullptr;
		long n = 0;
		if (PEM_read_bio(bio.get(), &name, &header, &data, &n) != 1)
			throw refused();
		const bool certificate = std::string_view(name) == PEM_STRING_X509 && !*header;
		auto c = certificate ? jd::certificate_of(std::string_view(reinterpret_cast<const char*>(data), std::size_t(n))) : nullptr;
		OPENSSL_free(name);
		OPENSSL_free(header);
		OPENSSL_free(data);
		if (!c)
			throw refused();
		out.push_back(std::move(c));
	}
}

} // namespace bundle_detail

// The first certificate of PEM `pem`, null when none reads.
inline kronuz::consensus::transport::join_detail::Certificate pem_certificate(std::string_view pem) {
	std::unique_ptr<BIO, decltype(&BIO_free)> in(BIO_new_mem_buf(pem.data(), int(pem.size())), BIO_free);
	return kronuz::consensus::transport::join_detail::Certificate(in ? PEM_read_bio_X509(in.get(), nullptr, nullptr, nullptr) : nullptr);
}

// The SPKI pins of `cas` (one PEM certificate each), refusing, named by `what`, an entry that is
// not exactly one certificate, more than max_bundle, or one CA twice. Empty for none.
inline std::vector<kronuz::consensus::transport::Fingerprint> bundle_pins(const std::vector<std::string>& cas, std::string_view what) {
	if (cas.size() > max_bundle)
		throw std::runtime_error(std::string(what) + ": " + std::to_string(cas.size()) + " CAs, past " + std::to_string(max_bundle));
	std::vector<kronuz::consensus::transport::Fingerprint> pins;
	for (const auto& pem : cas) {
		auto certificates = bundle_detail::certificates(pem, what);
		if (certificates.size() != 1)
			throw std::runtime_error(std::string(what) + ": an entry holds " + std::to_string(certificates.size()) + " certificates, not one");
		const auto pin = kronuz::consensus::transport::key_pin(certificates.front().get());
		if (std::find(pins.begin(), pins.end(), pin) != pins.end())
			throw std::runtime_error(std::string(what) + ": the CA " + bundle_detail::pin_hex(pin) + " twice");
		pins.push_back(pin);
	}
	return pins;
}

// PEM `text` (ca.pem, Joined::ca) as a bundle: one PEM entry per certificate, in order, checked as
// bundle_pins checks; throws naming `what`, for none too.
inline std::vector<std::string> split_bundle(std::string_view text, std::string_view what) {
	std::vector<std::string> cas;
	for (const auto& c : bundle_detail::certificates(text, what))
		cas.push_back(kronuz::consensus::transport::certificate_pem(c.get()));
	if (cas.empty())
		throw std::runtime_error(std::string(what) + ": no certificate");
	bundle_pins(cas, what);
	return cas;
}

// The bundle as ca.pem holds it: the entries one after another.
inline std::string bundle_text(const std::vector<std::string>& cas) {
	std::string text;
	for (const auto& pem : cas)
		text += pem;
	return text;
}

} // namespace cluster
