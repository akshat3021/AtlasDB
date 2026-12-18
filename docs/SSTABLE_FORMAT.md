# Offline derived SSTable checkpoints (v1 and v2)

Normal GET/SET/DELETE/EXISTS/EXPIRE/TTL/PING/STATS and TCP operations still use the in-memory
map backed by WAL v1. **The WAL is authoritative and is never rotated, truncated
or retired by checkpointing** (ordinary incomplete-tail recovery is unchanged).
This is a deliberately staged LSM-inspired design, not an online disk-resident LSM
or a faster recovery path.

## Table format

File header (20 bytes, all integers little-endian):
- Bytes 0–7 ASCII ATLASSST
- 8–11 version 1 (legacy) or 2 (expiry-aware)
- 12–15 row count (0 to 200,000)
- 16–19 CRC-32 over bytes 0–15 (same polynomial as WAL v1)

Rows use the existing WAL v1 frame encoding and CRC, with local ordinal starting
at 1 instead of WAL sequence. Version 1 accepts only SET/DELETE with reserved
field zero. Version 2 additionally accepts opcode 3 (SET_AT) whose timestamp
field is the **absolute expiry deadline** of this row, not a WAL mutation time.
DELETE_AT and EXPIRE are invalid table opcodes in either version. Tombstones
have zero deadline and no value. Writers select v2 only if any row has a
deadline; mixed v1/v2 generations are supported. A Phase 4 reader rejects v2. Keys are strictly increasing in unsigned byte lexicographic order;
no duplicates or trailing bytes. SET with zero-length value is live, DELETE is
a tombstone. A file is capped at 80 MiB; a reader scans every row on open,
checking header, count, bounds, order, ordinal and checksums, creating in-memory
anchors (key, byte offset, ordinal) for rows 0,32,64,... . Point lookup binary
searches anchors then reads at most 32 frames. The index is reconstructed, not
stored on disk. A Table owns an open stream and serializes its position with a
mutex; visit callbacks must not reenter the same Table.

Golden header for two rows: 41544c41535353540100000002000000605598d2
(Python struct.pack + zlib.crc32). Empty tables are legal.

## Manifest and publication

atlas.manifest:
- 0–7 ASCII ATLASMAN; 8–11 version 1
- 12–19 generation, 20–27 confirmed WAL byte boundary at checkpoint time
- 28–31 table count (1–4)
- offset 32: count strictly increasing nonzero u64 table IDs (oldest to newest)
- final four bytes CRC-32 over preceding bytes
- exact length = 36 + 8 * count; newest ID equals generation.

Each referenced table is atlas-<decimal-id>.sst. atlas-table.tmp and
atlas-manifest.tmp are reserved working files. Do not use those names for
unrelated data. The only supported owner is the Engine under its exclusive
directory lock and mutex. No separate online readers, background compaction,
or arbitrary external edits are supported.

Checkpoint replays the full WAL before opening this operation, copies the live
map in sorted order, and materializes the preceding checkpoint by applying
tables oldest to newest, with tombstones removing keys. First checkpoint writes
a complete base; later checkpoints write a sorted delta of changed values, new
keys, TTL-only changes and tombstones for deleted/expired keys. No changes may produce an empty delta.
At four tables, the next checkpoint automatically rebuilds a single full
base from the current authoritative snapshot. Explicit --compact does the same
immediately, updating to the latest WAL state. Because the replacement covers
the entire previous checkpoint history, obsolete tombstones can be omitted.
The old generation remains readable until publication.

Ordering:
1. Validate the existing manifest and all referenced files before changing them.
2. Write a fresh temporary table, close and sync, then read back every row.
3. Rename it to the next generation filename; sync directory on Linux.
4. Write and sync temporary manifest containing the replacement table list.
5. Atomically replace manifest (POSIX rename / Windows MoveFileExW with
   REPLACE_EXISTING and WRITE_THROUGH); sync directory on Linux.
6. Only then reclaim unreferenced reserved table names. No active readers can
   coexist under the directory lock. A later successful publication can clean
   abandoned files from interrupted attempts. WAL and stable lock are untouched.

Injected exceptions and abrupt child-process exits at the table-ready,
pre-manifest-replacement and post-manifest-replacement boundaries verify that
the old or new manifest is readable as appropriate. This is not a physical
power-loss test. Windows directory metadata is not independently flushed.
An error after manifest replacement may mean the new checkpoint was committed.
No checksum authenticates contents or detects all logically valid substitutions
(e.g., manual swapping of valid table files). Private local storage is required.

## CLI

Stop all processes on the directory before running:
- atlasdb --checkpoint --data-dir PATH
- atlasdb --compact --data-dir PATH
- atlasdb --checkpoint-get KEY --data-dir PATH

Checkpoint lookup returns the **last checkpoint**, not current live data:
metadata line reports generation, table count and captured WAL bytes, then
VALUE_HEX followed by lowercase hex bytes or NOT_FOUND. Empty hex is a live
empty value. Binary keys are supported by C++ API; command line keys are subject
to shell/argv constraints. Lookup validates every referenced table before
returning, applying newer rows over older rows including tombstones. A newer
expired row also masks all older rows, never falling back to an older value.
Use Engine's clamped current observation time; low-level lookup requires an
explicit timestamp. Compaction takes a fresh live snapshot and retains
deadlines for still-live values; expired values are excluded. This does not
make a stale checkpoint reflect later TTL changes until refreshed.

Normal startup ignores sidecars, even if missing or corrupt. Checkpoint commands
reject invalid sidecars rather than silently replacing them. To recover a
corrupt derived checkpoint, stop all AtlasDB processes, preserve a backup,
then move the reserved checkpoint files (manifest, SSTables and temps) out of
the directory and rebuild from the intact WAL. Never move or delete atlas.wal
or atlas.lock for this procedure.

Limits: default live map 100,000 keys/32 MiB payload; checkpoint requires those
limits even if the C++ engine is configured higher. Delta can hold 200,000 rows
and 80 MiB; materialization bounds intermediate keys to 200,000 and payload to
64 MiB. Up to 4 referenced tables, temporary/replacement files and potential
orphan files consume extra disk. No exact total disk/RSS bound; failed cleanup
or disk-full can block checkpointing. No new external dependencies. The WAL
cap remains 256 MiB by default and compaction does not free WAL space.
