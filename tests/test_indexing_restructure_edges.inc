R"NDJSON(
{"_id": 1, "name": "Alice Smith", "age": 30, "tags": ["a", "b"], "nested": {"x": 1, "y": "two words"}}
{"_id": 2, "name": "Bob", "age": null, "tags": [], "nested": {"x": 2}}
{"_id": 3, "name": "Carol", "age": 41, "tags": ["c"], "nested": {"x": 3, "y": "three"}}
{"_id": 4, "price": {"_float": 3.5}, "when": {"_date": "2020-01-01T00:00:00"}, "count": {"_positive": 7}}
{"_id": 5, "body": {"_type": "text", "_value": "The quick brown fox jumps over the lazy dog"}}
{"_id": 6, "body": "Another text, with punctuation; and numbers 42 and 7.5!"}
{"_id": 7, "kw": {"_type": "keyword", "_value": ["x", "y", "x"]}}
{"_id": 8, "u": "550e8400-e29b-41d4-a716-446655440000", "dt": "2020-01-02T03:04:05Z"}
{"_id": 9, "deep": {"a": {"b": {"c": [1, 2, {"d": "e"}]}}}}
{"_id": 10, "flag": true, "neg": -5, "big": 18446744073709551615, "f": 1.25, "empty": {}}
{"_id": 11, "ns": {"_namespace": true, "a": {"b": 1}, "c": "d"}}
{"_id": 12, "pp": {"_partial_paths": true, "_namespace": true, "a": {"b": "c"}}}
{"_id": 13, "#comment": "ignored", "name": "Dan", "_version": 3}
{"_id": 14, "t": {"_time": "12:34:56"}, "td": {"_timedelta": "+01:02:03"}}
{"_id": 15, "loc": {"_point": {"_latitude": 10.5, "_longitude": 20.25}}}
{"_id": 16, "s": {"_type": "string", "_value": "a longer string with several words in it"}}
{"_id": 17, "mixed": [1, "two", 3.0]}
{"_id": 18, "arr_obj": [{"k": 1}, {"k": 2, "j": "x"}]}
{"_id": 19, "nested": {"x": 4, "y": "four", "z": [true, false]}, "name": "Eve", "age": 22, "tags": ["e", "f", "g"]}
{"_id": 20, "body": "Final body text for the plan walk to repeat", "name": "Frank", "age": 33}
{"_id": 21, "nostore": {"_store": false, "_value": "hidden but indexed"}}
{"_id": 22, "noindex": {"_index": "none", "_value": "stored only"}}
{"_id": 23, "lang": {"_type": "text", "_language": "en", "_value": "running runners ran"}}
{"_id": "k24", "name": "string id on an integer schema"}
{"_id": 25, "_op_type": "index", "name": "Grace", "age": 50}
{"_id": 26, "uid": {"_type": "uuid", "_value": "c1e2b3a4-0000-4000-8000-000000000001"}}
{"_id": 27, "name": "Heidi", "age": 61, "tags": ["h"], "nested": {"x": 5, "y": "five"}}
{"_id": 28, "kw2": {"_type": "array/keyword", "_value": ["p", "q"]}}
{"_id": 29, "body": ["array", "of text", "values"]}
{"_id": 30, "obj_with_value": {"_value": {"inner": 1}}}
{"_id": 31, "pu": {"_type": "uuid", "_value": "550e8400-e29b-41d4-a716-446655440031"}, "pd": {"_type": "date", "_value": "2020-01-01"}, "pt": {"_type": "datetime", "_value": "2020-01-01T00:00:00Z"}, "pk": {"_type": "keyword", "_value": "k"}}
{"_id": 32, "pu": "550E8400-E29B-41D4-A716-446655440032", "pd": "2020-01-02 03:04:05", "pt": 1577836800, "pk": "a"}
{"_id": 33, "pu": "{550e8400-e29b-41d4-a716-446655440033}", "pd": 1577836800, "pt": "2020-01-01T03:04:05.678+05:30"}
{"_id": 34, "pu": "urn:uuid:550e8400-e29b-41d4-a716-446655440034", "pd": "2020-01-01||+1d", "pt": 1577836800.5}
{"_id": 35, "pk": "a", "pk": "b"}
{"_id": 36, "pd": "2020/01/03", "pk": "c", "pu": "550e8400-e29b-41d4-a716-446655440036", "pk": "d"}
)NDJSON"
