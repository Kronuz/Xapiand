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

## The race

completion's `PosixIO::open_file` (`posix.h`) runs `openat` on the name, then `validate_file` (`posix_support.h`)
`fstat`s the descriptor. It requires a regular file, the process's owner, no group or other write bit and exactly
one link. When the activation's `renameat` lands between the two calls, the descriptor holds the old inode, which
has just lost its only name: `st_nlink` is 0. completion throws a plain `std::runtime_error`, "journal file requires
exclusive ownership and a singly linked regular inode". The GET had no handler for it and answered 500.

The window is two system calls wide. A replica relaunched after kill -9 is often behind its leader's checkpoint, so
it takes an install within seconds of its start, while the gate's readers keep reading blobs from it at `prefix`.
That is why the gate met it 0.5 to 4 s after a relaunch (F10, kill9 seeds 1 and 14).

`tests/test_blob_replaced.cc` runs the activation's rename in a loop beside `read_stored` and counts refusals.
