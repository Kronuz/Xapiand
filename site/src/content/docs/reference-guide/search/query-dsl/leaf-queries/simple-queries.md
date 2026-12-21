---
title: "Simple Queries"
---

The most basic query is a search for a single field value. This will find all
documents in the database which have that value assigned to them (be it text,
numeric, or of any other datatype).

#### Example

For example, a search might be for the value "_banana_" assigned to the
"_favoriteFruit_" field and restricting the size of results to `1` result by
using the keyword `_limit`, which by default is set to `10`:

```rest
SEARCH /bank/

{
  "_query": {
    "favoriteFruit": "banana"
  },
  "_limit": 1
}
```

<!-- e2e:begin

```js
pm.test("Response is success", function() {
  pm.response.to.be.success;
});
```

```js
pm.test("Simple query count", function() {
  var jsonData = pm.response.json();
  pm.expect(jsonData.count).to.equal(1);
});
```

```js
pm.test("Simple query size", function() {
  var jsonData = pm.response.json();
  pm.expect(jsonData.hits.length).to.equal(1);
});
```

```js
pm.test("Simple query value is valid", function() {
  var jsonData = pm.response.json();
  pm.expect(jsonData.hits[0].favoriteFruit).to.equal('banana');
});
```
e2e:end -->

When a query is executed, the result is a list of documents that match the
query, best match first. With the `comments` query param (or `--comments`) each
hit also carries `#weight`, `#rank` and `#percent`, which indicate how good a match
for the query that particular document is.

#### Boosting a term

`_boost` is the within-query frequency of the terms an object makes: a whole number (the
default is `1`) that raises the weight of a keyword, number or date term in the ranking. It
sits beside `_value` or a cast, and a negative or non-integer boost answers `400`.

```rest
SEARCH /bank/

{
  "_query": {
    "_or": [
      {"favoriteFruit": {"_value": "banana", "_boost": 4}},
      {"favoriteFruit": "apple"}
    ]
  }
}
```

The words of a `text` field weigh by their frequency in the document and in the query
string, not by `_boost`.
