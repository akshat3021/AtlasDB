# AtlasDB WAL storage format — implemented v1

The single append-only log is the source of truth. The in-memory map is derived by replay. All integers are explicitly little-endian, unsigned; no native structs are serialized.

## File structure

File header (16 bytes):

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 8 | ASCII `ATLASWAL` |
| 8 | 4 | Version = 1 |
| 12 | 4 | Reserved = 0 |

Each record has a 4-byte body length, a body, then a 4-byte CRC-32 (IEEE reflected polynomial 0xEDB88320, initial/final XOR 0xFFFFFFFF) covering the encoded length and the entire body.

| Frame offset | Size | Meaning |
|---:|---:|---|
| 0 | 4 | Body length = 25 + key length + value length |
| 4 | 1 | Opcode: 1 SET, 2 DELETE |
| 5 | 8 | Sequence, starts at 1 and increments by one |
| 13 | 8 | Absolute expiry reserved; **must be 0 until expiry is implemented** |
| 21 | 4 | Key length 1–1024 |
| 25 | 4 | Value length 0–1,048,576; DELETE requires 0 |
| 29 | key length | Arbitrary key bytes |
| 29 + key length | value length | Arbitrary value bytes |
| 4 + body length | 4 | CRC-32 |

Minimum body = 26 bytes, maximum = 1,049,625 bytes. Complete frame size = body + 8. A SET with an empty value is distinct from DELETE. Current readers reject nonzero expiry; TTL is a future phase and must define compatibility/migration before writing nonzero expiry.

## Golden vectors

Generated independently with Python `struct.pack('<BQQII', ...)` and `zlib.crc32`; checked in C++ tests.

```text
header: 41544c415357414c0100000000000000
SET k (NUL,x), seq 1:
1c000000010100000000000000000000000000000001000000020000006b007840e0b9b5
DELETE k, seq 2:
1a000000020200000000000000000000000000000001000000000000006b071b6878
CRC32("123456789") = cbf43926
```

## Recovery and ownership

- Open/create a dedicated directory (existing parent required). Acquire a lifetime, nonblocking lock on `atlas.lock` **before opening or creating** `atlas.wal`; hold both until engine destruction. Linux flock and Windows exclusive handles; Phase 2 Windows adapter passed the 40 applicable tests on the owner laptop (reported log). The stable lock file is not deleted on exit. Locking is cooperative on Linux. Never unlink, replace, alter or copy an active WAL/lock/directory; hostile concurrent filesystem modification is outside the supported threat model. Use a private local directory, not shared/network filesystems. No path is derived from database keys.
- New WAL: write and sync header before serving. Existing zero-length or partial-header file is rejected, even if initialization was interrupted. Never silently recreate it. On Linux, final symlinks, special files and multiply-linked storage files are rejected; private trusted parent paths remain required.
- Check exact header, refuse over-quota file; scan one bounded frame at a time. Validate available structural fields, full CRC and sequence, and replay into a not-yet-published engine. Reject DELETE for absent keys, replay exceeding configured engine limits, unsupported expiry/opcode/version, malformed or checksum-invalid frames. Recovery does not increment session operation counters.
- Only a structurally plausible incomplete final frame is repaired. Check available length, opcode, sequence, expiry, key/value length and CRC-prefix bytes where available. After replay of the preceding intact prefix succeeds, truncate the incomplete suffix, sync it, and report the discarded byte count in stderr/STATS. Never scan for later magic or skip a corrupt complete record.
- A plausible corrupted length may masquerade as a torn tail, and CRC is for accidental corruption, not authentication. A removed whole valid suffix cannot be detected by this format. Backups and future manifests are separate concerns. For a rejected corrupt WAL, preserve a copy and inspect it offline; do not delete the file to force startup.

## Commit order / durability

`sync` (default): validate bounds and prepare memory allocations under the engine mutex, append the complete frame through a native write loop, call POSIX fsync / Windows FlushFileBuffers, publish the in-memory change and report OK. For new keys, a provisional map node is staged under the mutex; rollback on append failure. Reads never observe it early. Overwrites allocate first and swap after append; deletes erase after append. Quota rejection is nonfatal and changes neither log nor logical state.

`buffered`: same append and publication order but no per-record sync. A complete OS write is required before OK. The OS page cache may retain data after a process crash; no guaranteed persistence across OS failure/power loss. The new header and recovery repair are always synced. Process kill after sync ACK is verified on Linux, not a simulated physical power failure. Directory metadata is not separately synced, so initial file/directory creation is not claimed power-loss durable.

On any uncertain write or sync failure, the engine is poisoned: GET/SET/DELETE/EXISTS and PING return IO_ERROR until close/recovery. STATS reports the last confirmed prefix and healthy=0, not necessarily physical bytes or recovered state. An unacknowledged complete frame may be recovered after restart; no exactly-once delivery or transactions. Acknowledged records may be lost on faulty/corrupt hardware; CRC does not provide redundancy.

Default WAL cap 256 MiB, configurable via C++ StorageOptions from 16 bytes through 1 GiB. Offline SSTable checkpoint compaction (see SSTABLE_FORMAT.md) does not shrink the WAL; even DELETE appends and can be rejected at capacity. Disk use is independent of live payload limit. File offsets and replay buffers are bounded; live-map replay must satisfy configured limits.

Windows Phase 2 build and 40/40 applicable tests were reported successful by the owner using MinGW-w64 GCC 14.2.0/CMake 3.31.5; not independently rerun in the Linux workspace. Native filesystem sync behavior and power-loss guarantees have not been certified.
