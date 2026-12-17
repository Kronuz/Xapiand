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
{"_id": 37, "name": "Ivan", "age": 44, "tags": ["i", null, "j"], "nested": {"x": 7, "y": null}}
{"_id": 38, "arr_obj": [{"k": 3}, {"j": "y", "k": 4}, {}, null]}
{"_id": 39, "tags": [["k", "l"], "m"], "nested": {}}
{"_id": 40, "nested": {"#only": "a comment"}, "name": "Joe"}
{"_id": 41, "body": ["more", "text values", "in an array"], "nested": {"z": [false], "x": 8}}
{"_id": 42, "deep": {"a": {"b": {"c": [3, 4]}}}}
{"_id": 43, "hidden": {"_store": false, "a": 1, "b": {"c": "x"}}}
{"_id": 44, "hidden": {"a": 2, "b": {"c": "y"}}}
{"_id": 45, "part": {"keep": 1, "drop": {"_store": false, "_value": "z"}}}
{"_id": 46, "part": {"drop": "w"}}
{"_id": 47, "part": {"keep": 2, "drop": "v"}, "arr_obj": [{"k": 5}]}
{"_id": 48, "price": {"_float": 4.5}, "when": {"_date": "2021-02-03T04:05:06"}, "count": {"_positive": 8}}
{"_id": 49, "body": {"_value": "a body given as a value"}, "kw": {"_value": ["z"]}}
{"_id": 50, "lang": {"_value": "jumping jumps"}, "t": {"_time": "01:02:03"}, "td": {"_timedelta": "-00:00:01"}}
{"_id": 51, "s": {"_type": "string", "_value": "another string"}, "uid": {"_value": "c1e2b3a4-0000-4000-8000-000000000051"}}
{"_id": 52, "obj_with_value": {"_value": {"inner": 2}}, "noindex": {"_value": "stored only again"}, "nostore": {"_value": "hidden again"}}
{"_id": 53, "_version": 7, "name": "Judy"}
{"_id": {"_value": 54}, "name": "Ken"}
{"_id": 55, "ns": {"a": {"b": 2}, "c": "e", "f": 1.5}}
{"_id": 56, "pp": {"a": {"b": "d"}, "x": {"y": {"z": "w"}}}}
{"_id": 57, "loc": {"_point": {"_latitude": 11.5, "_longitude": 21.25}}}
{"_id": 58, "g": "POINT(10 20)"}
{"_id": 59, "g": "CIRCLE(10 20, 1000)"}
{"_id": 60, "uf": {"550e8400-e29b-41d4-a716-446655440060": {"v": 1}}}
{"_id": 61, "uf": {"550e8400-e29b-41d4-a716-446655440061": {"v": 2}}}
{"_id": 62, "fr": {"_endpoint": "other/1"}}
{"_id": 63, "fr": {"_endpoint": "other/2"}}
{"_id": 64, "lua": {"_script": "_doc.b = 2", "v": 1}}
{"_id": 65, "lua": {"v": 2}}
{"_id": 67, "name": "after a nested script", "age": 70}
{"_id": 68, "_store": false, "name": "Ross", "age": 71}
)NDJSON"
