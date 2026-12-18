# AtlasDB architecture — single-node storage and recovery

## Decisions

| Area | Selected approach | Rationale / limitation |
|---|---|---|
| Language | C++17, no extensions | Stable language support; RAII, string_view, filesystem and threading. No C++20-only dependencies. |
| Build | CMake >= 3.20, CTest | Native Windows/Linux generators; developer builds use at most two jobs by default in examples. |
| Tests | Dependency-free test executables + CTest | No downloads or heavyweight framework; explicit nonzero failures even with NDEBUG. Adopt a framework later only if warranted. |
| Primary index | unordered_map<string, Value> with owned bytes and optional deadline-index iterator | Expected O(1) CRUD, worst-case O(n); O(total stored bytes + map overhead) RAM. |
| Persistence | Single append-only checksummed WAL + in-memory map | Easy to reason about and replay; startup time and disk use grow with log. Offline derived checkpoint compaction only; no WAL retirement. |
| Server | Nonblocking TCP + bounded thread-per-client slots; OS-specific socket adapters | No Asio dependency initially. Saturation, idle connections and partial I/O need explicit handling. |
| Synchronization | Single database mutex for mutations, expiry and reads | Serializes requests at the storage boundary, especially disk sync; choose simplicity over parallelism first. |
| Deployment | Local standalone executable | Native executable; optional isolated Docker and Python client. No public server. |

## Components and direction

```text
Local CLI (P1)              TCP clients (P3)
       |                         |
       |                   bounded socket workers
       |                         |
       +--------> Command dispatcher <--- limits / validation
                       |
                     Engine <--- statistics
                       |
        one mutex + in-memory map (keys, values, expiry)
                       |
            WAL encoder / replay / sync (P2)
                       |
                private data directory
```

Phase 1 implemented: Engine in engine.hpp/engine.cpp; parser, dispatcher and session in cli.hpp/cli.cpp; executable entry in app/main.cpp. All engine methods lock the same mutex including stats and read counters. The engine takes const string references for input, which callers must not concurrently modify; GET returns an owning copy. The map never exposes internal references. File append/sync is performed under this lock in persistent mode; socket I/O never occurs under it.

SET validates key and value sizes, key count and total payload before allocation. Overwrite subtracts the old value size but retains the key cost; only a successful insertion or swap updates accounting. Payload arithmetic uses remaining capacity before addition. A replacement string is allocated before swap so allocation failure leaves the old value intact. The engine reports allocation/length errors as INTERNAL_ERROR for SET/GET; allocation failure injection is not yet tested. Counters saturate instead of wrapping. Allocation overhead, rehashing, temporary copies and parser buffers mean payload is not an RSS bound.

The CLI, dispatcher, in-memory engine, WAL, TCP server, TTL and derived offline SSTables now exist. Online LSM remains out of scope.

Phase 2 implemented: wal_codec.cpp provides explicit little-endian versioned frame encoding, CRC and bounded prefix validation. wal.cpp owns a stable directory lock and native WAL handle, replays before serving, and performs native write/sync/truncate operations. Engine optionally owns Wal; in-memory mode is unchanged. SET stages a node or replacement under the mutex before append, then commits or rolls back without allocation; DELETE appends before erase. Sync mode is default; buffered mode omits per-record sync. All read/write operations fail closed on uncertain I/O until recovery; STATS exposes last confirmed state and unhealthy flag. A mutation whose response is lost may have applied. No exactly-once delivery, multi-key transactions or certified power-loss guarantee. See docs/STORAGE_FORMAT.md for format, repair and path assumptions.

Phase 3 implemented: protocol.cpp validates complete big-endian length-prefixed frames and dispatches to Engine. server.cpp owns native sockets via RAII; listener binds 127.0.0.1 only, nonblocking poll on Linux/select on Windows, bounded thread-per-client slots (default 8), one frame processed at a time and best-effort busy response at capacity. Absolute receive deadline after the first byte, idle deadline before it and separate write deadline. SIGINT/SIGTERM request cancellation; stop accepting, cancel network waits, join all workers (in-flight disk sync may take longer). No socket I/O occurs under the engine mutex. Python stdlib client provides raw byte API and a one-command CLI. Linux verification complete; Phase 3 Windows build, 54 tests and manual restart verified by owner. No TLS/authentication; do not expose to untrusted networks.

Phase 4: derived offline SSTable checkpoints. Under the existing engine mutex and
directory lock, copy a sorted authoritative snapshot, materialize existing tables
oldest-to-newest (including deletion tombstones), and publish a sorted delta or
full replacement. Reader validates every frame and builds sparse in-memory
anchors every 32 rows. Manifest publication precedes reclamation. Up to four
tables then automatic full rebuild; explicit compaction available. No live
read/recovery change, no WAL deletion/rotation. See docs/SSTABLE_FORMAT.md.

Phase 5: absolute UTC Unix-ms deadlines, persisted EXPIRE records and timed
SET/DELETE after TTL is used. Replay advances by recorded mutation observations
to reclaim capacity at the appropriate historical points; only after replay
does it consult the wall clock. One multimap node per expiring key, with an
iterator in the map value; refresh removes the obsolete node. Targeted lazy
expiry on GET/EXISTS/TTL/delete/set, mutation sweep up to 64 due keys and
server idle poll sweep up to 64. STATS/checkpoint sweep all for exact live state.
No additional worker thread or unbounded stale heap. SET clears expiry.
Clock clamping is process-local plus the persisted timed high-water mark;
cross-restart wall-clock rollback after a read-only observation is explicitly
not covered. SSTable v2 preserves deadlines and newest expiry masks older
values. Aggregate key/payload/WAL limits unchanged; metadata is extra memory.
No Bloom filter/cache in this phase because normal lookup is in memory.

## Limits (engine, WAL and TCP defaults implemented)

- Key: 1–1,024 bytes; value: 0–1,048,576 bytes.
- Aggregate live payload: 32 MiB initially; 100,000 keys maximum. These are payload/count bounds, not an exact process RSS guarantee. Check arithmetic for overflow; allocation failure must be handled.
- WAL: 256 MiB initial configurable ceiling; when full, reject new mutations predictably; no silent deletion. Revisit after compaction.
- TCP frame: 1,052,672 bytes; eight workers/connections by default (1–64 configurable), OS backlog requested at that size; 5-second request and response deadlines, 30-second idle timeout (configurable). One in-flight request per connection.
- Never allocate solely from an untrusted length; validate before reading/allocating. Limit parser buffers, logging and error response sizes.

## Phase 6 verification and measurements

The benchmark is a separate C++ executable plus Python stdlib controller
using actual native loopback TCP and fresh private persistent directories.
It does not change the server or storage engine. Measurements are segregated
by direct/TCP, workload and durability, include correctness checks and
recorded environment; no performance assertion in tests. See BENCHMARKS.md
and RELIABILITY_REVIEW.md under docs.

## Risks and treatment

| Risk | Control and evidence required |
|---|---|
| Torn log append / partial record | Validate record lengths and CRC before replay; only clearly incomplete tail may be truncated; tests for every truncation boundary. |
| Bad checksum or invalid complete record | Fail closed with offset and reason; never skip and continue, never silently rewrite corrupt history. |
| Uncertain sync or I/O error | Enter failed state, reject further reads and writes; distinguish process crash from power failure; test injected failures. |
| Duplicate writers / path traversal | Private explicitly selected data directory; one process lock held for lifetime, native POSIX/Windows locking/handles; no path derived from keys. |
| Allocation / disk exhaustion | Bounded admission, overflow-safe checks, fail safely; note RAM overhead; test quotas and failed writes. |
| Race / lock ordering | One mutex first, no socket I/O under engine lock; concurrency and shutdown tests; TSAN later if toolchain supports it. |
| Slow or malformed TCP peers | Bounded resources, strict framing, timeouts and close on invalid length. |
| Data loss during compaction | Offline immutable file and atomic manifest publication tested at process-exit boundaries; WAL remains authoritative. No online compaction or power-loss proof. |
| Unauthenticated access | Loopback binding; isolated demos or authenticated gateway only. No user values in logs. |
| Hash collisions / poisoned workloads | Bounds first; no hostile-tenant claim; measure before adding collision-resistant hashing. |

See the measured benchmark report and verification report for workload-specific evidence. This design does not claim production readiness, multi-key ACID transactions or power-loss durability.


## Mutation and recovery flow

```mermaid
sequenceDiagram
    participant C as Client
    participant S as TCP worker
    participant E as Engine
    participant W as WAL
    C->>S: SET (framed binary)
    S->>E: Dispatch validated arguments
    Note over E: Lock; expiry sweep; validate limits; stage change
    E->>W: Encode and append checksummed record
    alt sync mode
        W->>W: Native file sync
    else buffered mode
        Note over W: No per-record sync
    end
    alt append and required sync succeed
        W-->>E: OK
        Note over E: Publish committed state; unlock
        E-->>S: OK
        S-->>C: Response frame
    else failed or full
        W-->>E: Error
        Note over E: Undo staged mutation; fail closed on uncertain I/O
        E-->>S: Error
        S-->>C: Error response
    end
```

For an existing SET the replacement bytes are staged before the append;
for a new SET the temporary map entry is invisible to peers while the mutex
is held. An uncertain append/sync error may have left a complete record on
disk. A later reopen can replay it even if the client never got OK.

```mermaid
flowchart TD
    Start["Open explicit data directory"] --> Lock["Acquire exclusive lifetime lock"]
    Lock --> Header["Validate log header and byte quota"]
    Header --> Records["Read bounded records in sequence"]
    Records --> Decision{"Record status"}
    Decision -->|Valid| Apply["Replay mutation at recorded time"]
    Apply --> Records
    Decision -->|Incomplete final record| Repair["Truncate incomplete tail"]
    Decision -->|Complete invalid record| Reject["Reject startup"]
    Decision -->|Clean end| Expiry["Sweep expired keys at current time"]
    Repair --> Expiry
    Expiry --> Serve["Start serving"]
```

Offline checkpoint publication writes and validates a temporary table,
publishes the new manifest, then reclaims superseded checkpoint files.
The live map remains WAL-derived. Tests exercise process-exit cut points;
they are not physical power-loss certification.

## Operational layer

Phase 7 adds CMake runtime installation/CPack ZIP, the installed
`tools/demo.py` and `tools/healthcheck.py`, and a separate optional
container. The server remains bound to loopback. The container runs as
UID/GID 10001, with a private named volume and no published ports; the
documented invocation also uses network isolation, read-only root and
dropped capabilities. Docker runtime/hosted CI evidence is a separate gate.
