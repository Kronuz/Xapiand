# Blob volume reads

A stored blob lives in its group's file set, in a volume file `app.vol-N` in the index's `strata/` directory
(`src/database/shard_group.cc`, `volume_name`, `place_blobs`). The document's locator names the volume, the offset
and the size. A GET of the blob finds the locator in a strata view, then reads the record by opening the volume by
name on the query chore (`Shard::storage_get_stored`, `ShardEndpoint::storage_read_blocking`, `read_stored`).
Nothing holds a volume open between reads.

## Who moves a volume's name

Apply writes volumes positionally and never unlinks one. Recovery at the group's open truncates named volumes and
deletes only names the bundle omits, before the shard serves. One step moves a volume's name while reads run: an
install's activation (strata `include/strata/group/install.hh`, `activate`). A replica behind its leader's
checkpoint stages the leader's files as `ia.vol-N`, then renames each over `app.vol-N`. The staged file extends the
replica's own byte for byte (strata `docs/mechanisms/install-activation.md`), so a locator from the old view reads
the same bytes in the new inode.

A replica relaunched after kill -9 is often behind its leader's checkpoint, so it takes an install within seconds of
its start while readers keep reading blobs from it. The cluster gate's kill9 tier reads there (F10, seeds 1 and 14).

## The open meets the rename

completion's `PosixIO::open_file` runs `openat` on the name, then `fstat`s the descriptor. When the activation's
`renameat` lands between the two, the descriptor holds the old inode, which has just lost its only name:
`st_nlink` is 0. completion reopens such a name, after a pause that doubles from 1 µs, at most 16 times (65.5 ms in
all); the reopen faces every ownership check again and reads the new inode (completion
`docs/mechanisms/open-existing.md`). A name that still moved under the last open throws `std::system_error(ESTALE)`;
an absent name, or one an unlink removed, throws `std::system_error(ENOENT)`. Every other inode the checks refuse
(another owner, a second link, a group- or other-writable mode, not a regular file) throws `std::runtime_error` as a
breach.

`read_stored` maps only `ESTALE`, a name that kept moving past the reopens, to `engine::Error(errc::not_available)`.
The request answers it with 503 and `Retry-After: 1` (`catch_http_errors`, `SearchService::on_error`): the
activation ends, and a retry opens the new inode. `ENOENT` is a volume the set does not hold while a document names
it, lost data (damage, or a file removed under the shard): it reaches `catch_http_errors` as a `std::exception`,
which answers 500 and logs it (`L_EXC`, "ERROR: Dispatching HTTP request"). A breach also answers 500. Xapiand runs
no reopen of its own.

The group marker (`read_file`, beside `write_file`'s rename of `group.tmp` over `group`) gets the same reopen from
completion. Its `ENOENT` means no marker; its `ESTALE`, a marker rewritten under 17 opens in a row, propagates to the
caller as an error. The marker is rewritten once per found, drop or repair, never in a stream that could outlast 17
opens.

## Evidence

`tests/test_blob_replaced.cc`:

- `test_read_while_activation_replaces_the_volume`: at least 20000 reads of a record beside at least 200 renames of a
  staged copy over `app.vol-1`; no read is refused or answers wrong bytes. At completion `c4d6fab`, before the
  reopen, 1287 of 20000 reads were refused with `st_nlink` 0.
- `test_name_that_kept_moving_answers_503`: completion's `replace_opened` seam renames a new copy over the name after
  every `openat`; after 17 opens completion's `ESTALE` becomes `errc::not_available` and the request answers 503.
  Moved under the first 16 opens only, it reads the bytes.
- `test_missing_and_refused_volumes`: a volume the set does not hold throws `ENOENT`, answers 500 and logs one
  `L_EXC` line; a volume with a second link is a breach and answers 500.
- `test_marker_read_while_write_file_replaces_it`: marker reads beside `write_file`'s rewrites answer the marker's
  bytes, never none and never a refusal.
