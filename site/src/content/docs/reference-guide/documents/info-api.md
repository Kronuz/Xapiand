---
title: "Document Information API"
---

You can retrieve information about a given document ID using the `INFO` method:

```rest
INFO /twitter/tweet/1
```

<!-- e2e:begin
```js
pm.test("returns info for document 1", function () {
  pm.expect(pm.response.json().docid).to.eql(1);
});
```
e2e:end -->

```rest
INFO /twitter/tweet/1?human=true
```

<!-- e2e:begin
---
description: Document info: the version and shard
---

```js
pm.test("The document info has a version and a shard", function () {
  pm.response.to.be.success;
  var info = pm.response.json();
  pm.expect(info.version).to.be.a("number");
  pm.expect(info.shard).to.be.a("number");
  pm.expect(info.data).to.be.an("array");
});
```
e2e:end -->

:::hint{.warning}
`INFO /twitter/tweet/1` is not the same as `INFO /twitter/tweet/1/`, the
former will retrieve information about document `1` inside index `/twitter/tweet/`
and the later will retrieve information about the whole index `/twitter/tweet/1/`.
[Trailing slashes are important](/Xapiand/reference-guide/api#trailing-slashes-are-important).
:::

The response includes a set of valuable information about the required
document:

* `docid`      - Internal document ID.
* `version`    - The document's version.
* `shard`, `endpoint` - The shard that holds the document, when the index has
  more than one shard.
* `data`       - Content types stored in the document data (`inplace` or `stored`,
  with the volume, offset and size of a stored one; sizes are humanized with
  `human=true`).
* `values`     - Object containing all values stored by the document.
* `terms`      - Every term the document indexes, by field, as Elasticsearch's `_termvectors`
  gives them: `term_freq` (its frequency in the document), `doc_freq` (the documents of the
  index that hold it), `ttf` (its frequency in the index) and `positions` (for text). The terms
  are computed again from the stored document through the schema; nothing more is stored for
  them. A document of more than 65,536 terms answers `400`.
* `raw_data`   - The serialized document data, with the `raw` query param.

```rest
INFO /bank/1
```

<!-- e2e:begin
---
description: Document info: the terms with their frequencies, positions and statistics
---

```js
pm.test("Every term has its frequencies, and text terms their positions", function () {
  pm.response.to.be.success;
  var terms = pm.response.json().terms;
  pm.expect(terms).to.be.an("object");
  var count = 0, positioned = 0;
  Object.keys(terms).forEach(function (field) {
    Object.keys(terms[field]).forEach(function (term) {
      var entry = terms[field][term];
      count += 1;
      pm.expect(entry.doc_freq).to.be.at.least(1);
      pm.expect(entry.doc_freq).to.be.at.most(1000);
      pm.expect(entry.ttf).to.be.at.least(entry.term_freq);
      if (entry.positions) {
        positioned += 1;
        pm.expect(entry.positions.length).to.be.at.least(1);
        for (var i = 1; i < entry.positions.length; i++) {
          pm.expect(entry.positions[i]).to.be.above(entry.positions[i - 1]);
        }
      }
    });
  });
  pm.expect(count).to.be.above(50);
  pm.expect(positioned).to.be.above(20);
});
```
e2e:end -->

Sources: `src/more_like_this.cc` (the terms), `src/database/handler.cc:1915-1985`, `src/server/search_views.cc:1243-1250`.
