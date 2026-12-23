# AtlasDB interview guide

Use this as a learning checklist, not a memorized script. The project was
developed with AI assistance; describe your own implementation, verification
and design understanding accurately. Do not claim to have independently
implemented code you cannot explain. Read the listed files and demonstrate
the exercises yourself before using the resume bullets.

## 60-second explanation

AtlasDB is a local C++17 key-value database with a hash-map index for live
reads and an optional append-only write-ahead log for persistence. It uses
one engine mutex to keep state, counters, expiry and WAL updates consistent.
A native TCP server accepts a bounded number of concurrent clients using
length-prefixed binary requests. Mutations are checked before logging;
the log is checksummed and replayed during startup. The project also includes expiry, offline
sorted checkpoints and compaction, plus a Python benchmark and health/demo
tools. Its main trade-offs are serialized storage operations, WAL growth
and different costs for buffered vs synchronous writes. It is a learning
database, not a production distributed system.

## Questions and design walkthrough

| Question | Answer you should be able to defend | Source |
|---|---|---|
| Why use an unordered_map? | Fast average hash lookup; worst case linear, entire live data resides in RAM. Owned strings avoid dangling references. | `src/engine.cpp`, `include/atlasdb/engine.hpp` |
| Why return a copy from GET? | Another thread may overwrite/erase after the lock is released; owning the result avoids a use-after-free. | `Engine::get` |
| What does the mutex protect? | Map, expiry index, counters and WAL publication; no socket I/O under it. Simpler consistency at the cost of serial reads and disk-sync contention. | `src/engine.cpp`, `src/server.cpp` |
| What is WAL? | Append validated mutation before making final state visible; replay the ordered record history after restart. It is the recovery authority. | `src/wal.cpp` |
| Why stage SET before logging? | Allocate first so a successful append doesn't require a later throwing allocation to publish; undo a staged insertion on failure, swap a replacement on success. | `set_locked` |
| What if the user gets no response? | A complete record could have reached disk before acknowledgement. Reopen may replay it. No exactly-once API or automatic retry. | `docs/STORAGE_FORMAT.md` |
| Sync versus buffered? | Sync calls OS file sync per mutation; buffered omits it. Both may recover after process death, neither is physical power-loss certification. | `Wal::File::sync` |
| Why CRC and sequence? | Detect accidental corruption and invalid record ordering; CRC is not cryptographic authentication and cannot detect all loss. | `src/wal_codec.cpp` |
| How distinguish torn tail? | A clearly incomplete final record can be truncated; a complete invalid record fails startup instead of skipping. | `src/wal.cpp` |
| Why lock a directory? | One persistent process owns the directory and log; the stable lock file is kept even when process exits. Removing the active lock file can break the invariant. | `DirectoryLock` |
| Why frame TCP messages? | TCP delivers an ordered byte stream, not message boundaries. Four-byte big-endian length, opcode/arity and field lengths define each frame. | `src/protocol.cpp` |
| What about split/coalesced messages? | Read exactly the frame header and payload through partial recv loops, then process one ordered request; tests cover fragmentation. | `src/server.cpp` |
| How handle slow clients? | Bounded worker slots, idle/request/response timeouts and cap before payload allocation; saturated clients may get SERVER_BUSY. Disk waits are separate. | `src/server.cpp` |
| How does TTL survive restart? | Persist absolute deadline and time observation; sweep at recorded mutation times during replay, then current wall time. SET clears expiry. | `Engine::replay`, `Engine::expire_locked` |
| Why multimap for TTL? | One deadline node per expiring key, ordered due-key removal and efficient refresh using stored iterator. Budgeted sweeps avoid unlimited work in accept loop. | `Engine::sweep` |
| Can a time reversal change results? | Clamp clock within process and persisted evidence; a read-only observation followed by cross-restart rollback can revive unmodified expired keys. | `docs/STORAGE_FORMAT.md` |
| What is an SSTable? | Immutable sorted key records with validated sparse anchors; lookup narrows the scan. AtlasDB checkpoints are offline derived views, not live LSM. | `src/sstable.cpp` |
| What is a tombstone? | A deletion marker masks older values in delta lookup; expiration of newest value also masks history. | `docs/SSTABLE_FORMAT.md` |
| Does compaction shrink the WAL? | No. It merges derived checkpoint tables; the live map and startup recovery still depend on the full WAL. | `Engine::checkpoint` |
| How does manifest publication help? | Readers identify the current generation from a validated manifest; publish the new table and manifest before reclaiming older files. | `sst::publish` |
| How do you bound resources? | Limits for key/value bytes, total logical payload, count, WAL, frame size and connection slots; metadata/copies and OS sync are not hard bounded by those values. | `include/atlasdb/engine.hpp`, server options |
| How did you verify? | Real process kill/replay, randomized differential model, CRC/format fixtures, faults, TCP fragmentation/concurrency, release tests with explicit failures. Windows 79/79 and Linux 82/82 (three Linux-only cases). | `docs/TEST_REPORT.md` |
| What does P95 mean? | 95% of measured samples are no greater than nearest-rank percentile; doesn't mean a guarantee of request completion within that value. | `tools/benchmark.py` |
| Why does sync throughput differ? | Per-write OS sync and serialized engine lock are plausible contributors; don't attribute the entire effect to a particular disk without profiling. | `docs/BENCHMARKS.md` |
| Why not public deployment? | No authentication/TLS/tenant isolation, local clients can mutate. Loopback and private isolated container are the intended scope. | `docs/DEPLOYMENT.md` |
| What would you improve next? | Measure a longer workload, test physical fault models, add safe WAL rotation/checkpoint recovery, improve synchronization only after defining invariants. | `ROADMAP.md` |

## Worked examples

**Recovery:** SET k old, SET k new, then kill. A complete validated new
record can replay to new; a clearly truncated final record is repaired
and old remains. Complete CRC corruption rejects startup (the database
refuses to start), not silent rollback. If the append outcome was
uncertain, the client must inspect after reopen.

**Expiry:** SET session token, EXPIRE session 3, then SET session other
before expiration. TTL returns -1 (the new SET clears expiry). With no
overwrite, once expiry is observed under normal forward time GET and TTL
return NOT_FOUND. EXPIRE 0 removes immediately.

**Concurrency:** The server can have eight active client workers by default.
They can concurrently read socket bytes, but the engine mutex serializes
database operations. Thus throughput can improve initially with overlapping
network I/O yet suffer when lock, scheduler or storage dominates.

**Benchmark:** In the recorded Windows benchmark, buffered write 6,894 ops/s,
sync write 19.5 ops/s (roughly 354x in this specific 200-write workload).
This reflects different acknowledgment/durability modes. Do not use this
as a general performance ratio or as equivalent durability.

## 4 independent exercises

1. Explain the flow from Python client through `decode_request` to `Engine::set`
   without reading the answer. Draw the header and one SET frame.
2. Add a new Release-effective unit case: SET empty value, overwrite it,
   check GET returns the replacement; explain why empty value is not missing.
   Run the engine test before and after. Keep changes on a separate branch.
3. Follow the WAL checksum and replay path. Using only disposable test data,
   run the existing truncation/corruption tests, observe their different
   outcomes and explain why they should differ.
4. Run the demo, then compare two new small benchmark output files (distinct
   names). Recalculate throughput from operation count and elapsed seconds.
   Find the worst-tail case, describe a plausible hypothesis and a test.

Do not change the project just to memorize answers. Reproduce a failing
case, make a small independent change, and explain the observed output.
