---
title: "Delete Index API"
---

The _Delete Index API_ deletes an existing index: its documents, its schema, its
settings and every shard. It takes a single index: a list answers `400`.

```rest
PUT /twitter/deleted/1

{
  "user": "kimchy",
  "message": "a tweet in an index about to be deleted"
}
```

<!-- e2e:begin
---
description: Delete Index: a document in the index to delete
---

```js
pm.test("The document is written", function() {
  pm.expect(pm.response.code).to.be.oneOf([200, 201, 204]);
});
```
e2e:end -->

```rest
DELETE /twitter/deleted/
```

<!-- e2e:begin
---
description: Delete Index: DELETE answers 204
---

```js
pm.test("DELETE of an index answers 204 No Content", function() {
  pm.response.to.have.status(204);
});
```
e2e:end -->

The answer is `204 No Content` with no body. Deleting an index that is not there
answers `404 Not Found`:

```rest
DELETE /twitter/deleted/
```

<!-- e2e:begin
---
description: Delete Index: a missing index answers 404
---

```js
pm.test("DELETE of a missing index answers 404 Not Found", function() {
  pm.response.to.have.status(404);
});
```
e2e:end -->

A delete is durable once it answers: the index is gone after a restart, and a
node that stops in the middle of one keeps the whole index or none of it (a
`DELETE` that got no answer can be sent again).

## Creating It Again

A later `PUT` at the same path creates a new, empty index: nothing of the deleted
one, documents, schema or settings, comes back.

```rest
PUT /twitter/deleted/
```

<!-- e2e:begin
---
description: Delete Index: the index is created again
---

```js
pm.test("The index is created again", function() {
  pm.expect(pm.response.code).to.be.oneOf([200, 201, 204]);
});
```
e2e:end -->

```rest
GET /twitter/deleted/
```

<!-- e2e:begin
---
description: Delete Index: the new index has none of the old schema
---

```js
pm.test("The deleted index's fields are not in the new schema", function() {
  pm.response.to.have.status(200);
  pm.expect(JSON.stringify(pm.response.json())).to.not.include("message");
});
```
e2e:end -->

```rest
GET /twitter/deleted/1
```

<!-- e2e:begin
---
description: Delete Index: the new index has none of the old documents
---

```js
pm.test("The deleted index's document is not there", function() {
  pm.response.to.have.status(404);
});
```
e2e:end -->

## Nested Indexes

An index path can hold other indexes below it (`/twitter/deleted/` holds
`/twitter/deleted/user/`). Deleting an index deletes only its own shards: the
indexes below it stay, with their documents.

```rest
PUT /twitter/deleted/user/1

{
  "user": "kimchy"
}
```

<!-- e2e:begin
---
description: Delete Index: a document in a nested index
---

```js
pm.test("The document is written", function() {
  pm.expect(pm.response.code).to.be.oneOf([200, 201, 204]);
});
```
e2e:end -->

```rest
DELETE /twitter/deleted/
```

<!-- e2e:begin
---
description: Delete Index: deleting the parent index
---

```js
pm.test("DELETE of the parent index answers 204 No Content", function() {
  pm.response.to.have.status(204);
});
```
e2e:end -->

```rest
GET /twitter/deleted/user/1
```

<!-- e2e:begin
---
description: Delete Index: the nested index keeps its documents
---

```js
pm.test("The nested index's document is still there", function() {
  pm.response.to.have.status(200);
  pm.expect(pm.response.json().user).to.equal("kimchy");
});
```
e2e:end -->

The indexes of `.xapiand` are the node's own and cannot be deleted (`400`).

:::hint{.warning}
`DELETE /twitter/tweet/` is not the same as `DELETE /twitter/tweet`, the former
deletes the index `/twitter/tweet/` while the later deletes document `twitter/tweet`
inside index `/`. `DELETE /` answers `405`.
[Trailing slashes are important](/Xapiand/reference-guide/api#trailing-slashes-are-important).
:::
