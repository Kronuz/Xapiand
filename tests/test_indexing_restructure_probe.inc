// The correctness review's differential (probe2, jobs 261221-113349-54c820, 261221-114640-801eb5,
// 261221-120247-f9a00f), as corpora of the identity harness: their documents, one string per corpus.
// Left out: R1's four documents (typed 180 and 189, fc-warm 2 and 3), feed-cache-root-keys' fails-without; N1's
// (a scalar for an object field) asserts in both arms and was never in probe2's last version.

constexpr std::string_view probe_typed_ndjson = R"NDJSON(
{"_id": 1, "i": 1}
{"_id": 2, "i": 7}
{"_id": 3, "i": -7}
{"_id": 4, "i": 0}
{"_id": 5, "i": 12.0}
{"_id": 6, "i": 12.5}
{"_id": 7, "i": "42"}
{"_id": 8, "i": "-3"}
{"_id": 9, "i": "4.0"}
{"_id": 10, "i": "abc"}
{"_id": 11, "i": true}
{"_id": 12, "i": null}
{"_id": 13, "i": 9223372036854775807}
{"_id": 14, "i": 9223372036854775808}
{"_id": 15, "i": -9223372036854775808}
{"_id": 16, "i": 1e20}
{"_id": 17, "i": 9007199254740992.0}
{"_id": 18, "i": 9007199254740993.0}
{"_id": 19, "i": ""}
{"_id": 20, "p": 5}
{"_id": 21, "p": -5}
{"_id": 22, "p": 5.0}
{"_id": 23, "p": "5"}
{"_id": 24, "p": null}
{"_id": 25, "p": 18446744073709551615}
{"_id": 26, "p": 0}
{"_id": 27, "p": -0.0}
{"_id": 30, "f": 1.5}
{"_id": 31, "f": 2}
{"_id": 32, "f": -3}
{"_id": 33, "f": "2.5"}
{"_id": 34, "f": null}
{"_id": 35, "f": 1e308}
{"_id": 36, "f": "1e3"}
{"_id": 37, "f": 0}
{"_id": 38, "f": "nan"}
{"_id": 39, "f": 18446744073709551615}
{"_id": 40, "b": true}
{"_id": 41, "b": false}
{"_id": 42, "b": "true"}
{"_id": 43, "b": "false"}
{"_id": 44, "b": 1}
{"_id": 45, "b": 0}
{"_id": 46, "b": "yes"}
{"_id": 47, "b": null}
{"_id": 50, "k": "x"}
{"_id": 51, "k": ""}
{"_id": 52, "k": "MiXeD Case"}
{"_id": 53, "k": 42}
{"_id": 54, "k": true}
{"_id": 55, "k": null}
{"_id": 56, "k": 1.5}
{"_id": 60, "t": "hello world"}
{"_id": 61, "t": ""}
{"_id": 62, "t": 42}
{"_id": 63, "t": null}
{"_id": 64, "s": "a b c"}
{"_id": 65, "s": "UPPER lower"}
{"_id": 66, "tl": "running runners ran"}
{"_id": 70, "d": "2020-01-01"}
{"_id": 71, "d": "2020-01-01T00:00:00"}
{"_id": 72, "d": "2020-01-01T00:00:00Z"}
{"_id": 73, "d": "2020-01-01T03:04:05.678+05:30"}
{"_id": 74, "d": "2020-01-01 03:04:05"}
{"_id": 75, "d": "2020/01/01"}
{"_id": 76, "d": "20200101"}
{"_id": 77, "d": 1577836800}
{"_id": 78, "d": 1577836800.5}
{"_id": 79, "d": -1}
{"_id": 80, "d": 0}
{"_id": 81, "d": "2020-01-01||+1d"}
{"_id": 82, "d": "2020-01-01||/M"}
{"_id": 83, "d": "bad"}
{"_id": 84, "d": ""}
{"_id": 85, "d": "2020-02-30"}
{"_id": 86, "d": null}
{"_id": 87, "d": true}
{"_id": 88, "d": "1577836800"}
{"_id": 89, "d": "2020-01-01T00:00:00.123456789Z"}
{"_id": 90, "dt": "2020-01-02T03:04:05Z"}
{"_id": 91, "dt": 1577836800}
{"_id": 92, "dt": "2020-01-01||+1h"}
{"_id": 93, "dt": "bad"}
{"_id": 94, "dt": null}
{"_id": 100, "tm": "12:34:56"}
{"_id": 101, "tm": "12:34:56.5"}
{"_id": 102, "tm": 3600}
{"_id": 103, "tm": "25:00:00"}
{"_id": 104, "tm": "bad"}
{"_id": 105, "tm": null}
{"_id": 110, "td": "+01:02:03"}
{"_id": 111, "td": "-00:00:01"}
{"_id": 112, "td": 3600.5}
{"_id": 113, "td": "bad"}
{"_id": 120, "u": "550e8400-e29b-41d4-a716-446655440000"}
{"_id": 121, "u": "550E8400-E29B-41D4-A716-446655440000"}
{"_id": 122, "u": "{550e8400-e29b-41d4-a716-446655440000}"}
{"_id": 123, "u": "urn:uuid:550e8400-e29b-41d4-a716-446655440000"}
{"_id": 124, "u": "not-a-uuid"}
{"_id": 125, "u": ""}
{"_id": 126, "u": 42}
{"_id": 127, "u": null}
{"_id": 130, "ks": "hidden"}
{"_id": 131, "ni": 5}
{"_id": 132, "ni": 5.5}
{"_id": 133, "ni": "x"}
{"_id": 134, "kt": "x"}
{"k": "a", "_id": 140, "i": 1, "#c": "comment", "t": "x y", "d": "2020-01-01", "u": "550e8400-e29b-41d4-a716-446655440000"}
{"i": 2, "k": "b"}
{"_id": 142, "k": "a", "k": "b"}
{"_id": 143, "ks": "a", "ks": "b"}
{"_id": 144, "i": 3, "f": 4, "p": 5, "b": false, "tm": "01:00:00", "td": "+00:00:01", "dt": "2020-01-01", "s": "s", "tl": "t", "ni": 1, "kt": "q", "ks": "z", "u": null, "d": null}
{"_id": 145, "zz": 1}
{"_id": 146, "zz": 2}
{"_id": 147, "zz": 2.5}
{"_id": 148, "_foo": 1}
{"_id": 149, "_version": 5, "k": "v"}
{"_id": 150, "i": [1, 2]}
{"_id": 151, "k": {"_value": "x"}}
{"_id": 152, "d": {"_date": "2020-01-01"}}
{"_id": "153", "i": 1}
{"_id": 154.0, "i": 1}
{"_id": 155.5, "i": 1}
{"_id": -1, "i": 1}
{"_id": null, "i": 3}
{"_id": true, "i": 3}
{}
{"_id": 160}
{"#only": "comment", "_id": 161}
{"_id": 162, "": "empty key"}
{"_id": 163, "k.x": "dotted"}
{"_id": 164, "i": 1, "k": 2}
{"_id": 165, "d": "bad", "u": "bad"}
{"_id": 166, "u": "bad", "d": "bad"}
{"_id": 170, "k": "a", "o": {"k": 5, "i": "x"}}
{"_id": 171, "o": {"k": 6}, "k": "b"}
{"_id": 172, "k": ["a", "b"]}
{"_id": 173, "k": [], "i": 1}
{"_id": 174, "i": [3], "k": "c"}
{"_id": 175, "k": "x", "newf2": 2}
{"_id": 176, "newf": 1, "k": "x"}
{"_id": 177, "o.k": 3, "k": "y"}
{"_id": 178, "o.k": 1, "o": {"k": 2}}
{"_id": 179, "k": "x", "k.sub": 1}
{"_id": 181, "_recurse": false, "k": "x"}
{"_id": 182, "i": "abc", "k": "x"}
{"_id": 183, "k": "x", "i": "abc"}
{"_id": 184, "g": "POINT(10 20)"}
{"_id": 185, "g": {"_point": {"_latitude": 1, "_longitude": 2}}}
{"_id": 186, "g": "CIRCLE(10 20, 1000)", "k": "geo"}
{"_id": 187, "ar": "x"}
{"_id": 188, "ar": ["x", "y"]}
{"_id": 190, "_version": {"_value": 3}, "k": "v"}
{"_id": {"_value": 191, "_type": "integer"}, "k": "w"}
{"_id": 192, "#x": 1, "k": "c", "u": "550E8400-E29B-41D4-A716-446655440192"}
{"_id": 193, "k": "x", "_language": "es", "t": "hola mundo"}
{"_id": 194, "t": "hola mundo", "tl": "running runs"}
{"_id": 195, "ks": null, "ni": null, "kt": null, "u": null, "d": null, "g": null}
{"_id": 196, "d": "2020-01-01T00:00:00Z", "dt": 1577836800.25, "u": "{550e8400-e29b-41d4-a716-446655440196}"}
{"_id": 197, "o": null, "k": "after null object"}
{"_id": 199, "k": "dup", "o": {"k": 1}, "o": {"k": 2}}
)NDJSON";

constexpr std::string_view probe_rooted_ndjson = R"NDJSON(
{"_id": 1, "k": "a", "i": 1}
{"_id": 2, "k": "b", "i": 2, "n": "new"}
{"_id": 3, "i": 3, "k": "c"}
)NDJSON";

constexpr std::string_view probe_fc_cold_ndjson = R"NDJSON(
{"_id": 2, "_store": false, "k": "x", "i": 2}
{"_id": 3, "i": 4, "k": "z"}
)NDJSON";

constexpr std::string_view probe_fc_warm_ndjson = R"NDJSON(
{"_id": 1, "i": 0, "k": "w"}
)NDJSON";

constexpr std::string_view probe_uuid_id_ndjson = R"NDJSON(
{"_id": "550e8400-e29b-41d4-a716-446655440000", "k": "a"}
{"_id": "550E8400-E29B-41D4-A716-446655440001", "k": "b"}
{"_id": "{550e8400-e29b-41d4-a716-446655440002}", "k": "c"}
{"_id": "urn:uuid:550e8400-e29b-41d4-a716-446655440003", "k": "d"}
{"_id": "not-a-uuid", "k": "e"}
)NDJSON";

constexpr std::string_view probe_kwid_ndjson = R"NDJSON(
{"_id": "a", "k": "x"}
{"_id": "b", "k": "y"}
{"_id": 5, "k": "z"}
{"_id": 5.5, "k": "z"}
{"_id": "UPPER", "k": "w"}
)NDJSON";

// The accept set's far sides (test_indexing_restructure.cc, probe_corpora).
constexpr std::string_view probe_accept_ndjson = R"NDJSON(
{"_id": 1, "k": "a", "i": 1}
{"_id": 2, "k": "b", "i": 2}
{"_id": 3, "k": "c", "i": 3}
)NDJSON";

constexpr std::string_view probe_one_key_ndjson = R"NDJSON(
{"_id": 1, "k": "a"}
{"_id": 2, "k": "b"}
{"_id": 3, "i": 3}
)NDJSON";

constexpr std::string_view probe_field_ndjson = R"NDJSON(
{"_id": 1, "k": "a"}
{"_id": 2, "k": "b", "f": "x"}
{"_id": 3, "f": "y", "k": "c"}
{"_id": 4, "f": 5}
)NDJSON";

constexpr std::string_view probe_uuid_field_ndjson = R"NDJSON(
{"_id": 1, "k": "a", "550e8400-e29b-41d4-a716-446655440000": 5}
{"_id": 2, "k": "b", "550e8400-e29b-41d4-a716-446655440000": 6}
{"_id": 3, "k": "c", "550e8400-e29b-41d4-a716-446655440001": 7}
)NDJSON";
