// Founds a cluster in argv[1] and prints the CA's and node 1's certificate fields, with the
// cluster id as <cluster> and times relative to the founding's start, so two builds diff.
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <string>

#include <openssl/bio.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

#include "cluster/identity.h"

namespace {

std::string masked(std::string text, const std::string& cluster) {
	for (std::size_t at; (at = text.find(cluster)) != std::string::npos;)
		text.replace(at, cluster.size(), "<cluster>");
	return text;
}

long seconds_from(std::time_t t, const ASN1_TIME* at) {
	int days = 0, seconds = 0;
	ASN1_TIME_diff(&days, &seconds, ASN1_TIME_set(nullptr, t), at);
	return days * 86400L + seconds;
}

void print(const char* what, const std::filesystem::path& file, std::time_t start, const std::string& cluster) {
	BIO* in = BIO_new_file(file.c_str(), "r");
	X509* c = in ? PEM_read_bio_X509(in, nullptr, nullptr, nullptr) : nullptr;
	BIO_free(in);
	if (!c) {
		std::printf("%s: unreadable\n", what);
		return;
	}
	char name[512];
	std::printf("%s version: %ld\n", what, X509_get_version(c) + 1);
	X509_NAME_oneline(X509_get_subject_name(c), name, sizeof name);
	std::printf("%s subject: %s\n", what, masked(name, cluster).c_str());
	X509_NAME_oneline(X509_get_issuer_name(c), name, sizeof name);
	std::printf("%s issuer: %s\n", what, masked(name, cluster).c_str());
	const ASN1_INTEGER* serial = X509_get0_serialNumber(c);
	std::printf("%s serial: %s 16 bytes, %s\n", what, ASN1_STRING_length(serial) <= 16 ? "at most" : "over",
				ASN1_STRING_type(serial) == V_ASN1_NEG_INTEGER ? "negative" : "positive");
	std::printf("%s signature: %s\n", what, OBJ_nid2ln(X509_get_signature_nid(c)));
	EVP_PKEY* key = X509_get0_pubkey(c);
	char group[64] = "";
	std::size_t length = 0;
	EVP_PKEY_get_utf8_string_param(key, "group", group, sizeof group, &length);
	std::printf("%s key: %s %s, %d bits\n", what, EVP_PKEY_get0_type_name(key), group, EVP_PKEY_get_bits(key));
	// Validity: rounded to the minute, the founding takes well under one.
	const long before = seconds_from(start, X509_get0_notBefore(c)), after = seconds_from(start, X509_get0_notAfter(c));
	std::printf("%s notBefore: start %+ld min\n", what, (before - (before < 0 ? 30 : -30)) / 60);
	std::printf("%s notAfter: start %+ld min\n", what, (after + 30) / 60);
	for (int i = 0; i < X509_get_ext_count(c); ++i) {
		const X509_EXTENSION* ext = X509_get_ext(c, i);
		const int nid = OBJ_obj2nid(X509_EXTENSION_get_object(const_cast<X509_EXTENSION*>(ext)));
		BIO* out = BIO_new(BIO_s_mem());
		if (nid == NID_subject_key_identifier || nid == NID_authority_key_identifier)
			BIO_puts(out, "<key id>");
		else
			X509V3_EXT_print(out, const_cast<X509_EXTENSION*>(ext), 0, 0);
		char* bytes = nullptr;
		const long n = BIO_get_mem_data(out, &bytes);
		std::printf("%s extension %d: %s%s: %s\n", what, i, OBJ_nid2ln(nid), X509_EXTENSION_get_critical(const_cast<X509_EXTENSION*>(ext)) ? " (critical)" : "",
					masked(std::string(bytes, n), cluster).c_str());
		BIO_free(out);
	}
	X509_free(c);
}

}  // namespace

int main(int argc, char** argv) {
	if (argc != 2) {
		std::fprintf(stderr, "usage: founding_probe DIR\n");
		return 2;
	}
	const std::filesystem::path dir = argv[1];
	std::filesystem::remove_all(dir);
	const auto start = std::time(nullptr);
	const auto founded = cluster::found_cluster(dir, "probe");
	const auto cluster = cluster::hex(founded.identity.cluster);
	std::printf("node: %llu\n", static_cast<unsigned long long>(founded.identity.node));
	std::printf("cluster: %zu hex digits\n", cluster.size());
	std::printf("record ca equals ca.pem: %s\n", founded.record.ca == [&] {
		std::FILE* f = std::fopen((dir / "ca.pem").c_str(), "rb");
		std::string s;
		for (int ch; f && (ch = std::fgetc(f)) != EOF;)
			s += char(ch);
		if (f)
			std::fclose(f);
		return s;
	}() ? "yes" : "no");
	for (const auto& entry : {"ca.key", "node.key", "ca.pem", "node.pem"}) {
		const auto perms = std::filesystem::status(dir / entry).permissions();
		std::printf("%s mode: %03o\n", entry, static_cast<unsigned>(perms) & 0777);
	}
	print("ca", dir / "ca.pem", start, cluster);
	print("node", dir / "node.pem", start, cluster);
	return 0;
}
