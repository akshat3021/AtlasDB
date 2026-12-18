# AtlasDB

A lightweight persistent key-value database engine being built from scratch in C++17, focused on storage internals, recovery, networking and measured performance.

**Status: Phase 7 — release packaging and private demo.** Phase 6 passed 80 Linux cases per configuration and all 77 applicable Windows cases across initial and isolated rerun. Actual Windows and Linux benchmarks are recorded. Phase 7 adds native install/ZIP, a disposable demo, read-only health probe, optional isolated container and CI packaging. Windows Phase 7 and hosted CI are pending. The version printed is a development identifier, not a published release.

## Build and run

Requirements: CMake 3.20+, a C++17 compiler (GCC 10+, Clang 12+, or Visual Studio 2022 with Desktop development with C++), and Git for development. No external runtime dependencies, Docker, database services or package manager libraries are required. These are supported-toolchain targets, not a claim that each version has been tested.

Linux (GCC/Make, two parallel jobs):

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
./build/atlasdb
```

Windows (PowerShell with GCC 14.2.0 MinGW-w64 and CMake on PATH, matching owner setup):

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
.\build\atlasdb.exe
```

For Visual Studio 2022, use its generator and --config Debug; that compiler has not been verified here. The installed compiler must actually support C++17; legacy MinGW/GCC 6 is not the targeted toolchain.

Linux sanitizers (separate build):

```sh
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DATLASDB_SANITIZERS=ON
cmake --build build-asan --parallel 2
ctest --test-dir build-asan --output-on-failure
```

## Try the database

```text
atlasdb> SET name Akshat
OK
atlasdb> GET name
VALUE "Akshat"
atlasdb> EXISTS name
1
atlasdb> STATS
keys=1 payload_bytes=10 read_ops=2 write_ops=1
atlasdb> DELETE name
OK
atlasdb> GET name
NOT_FOUND
atlasdb> QUIT
```

Use double quotes for spaces and empty values (e.g. `SET "full name" ""`).
Commands are case-insensitive; keys and values are case-sensitive. Use `--batch` for
one command per line without prompts. See [the CLI grammar](docs/PROTOCOL.md).

The engine supports arbitrary byte strings through its C++ API. The terminal parser
accepts printable ASCII only. Limits: 1 KiB key, 1 MiB value, 100,000 keys and 32 MiB
of live key/value bytes by default. These are not total process-memory guarantees.

## Persistent mode

Without `--data-dir`, the CLI remains volatile. To use persistence, start it with
an explicit private data directory (parent must exist). Sync is the default.

Linux:

```sh
printf 'SET name Akshat\nQUIT\n' | ./build/atlasdb --batch --data-dir ./data
printf 'GET name\nSTATS\n' | ./build/atlasdb --batch --data-dir ./data
```

Windows (PowerShell / MinGW):

```powershell
.\build\atlasdb.exe --data-dir .\data
# SET name Akshat, then QUIT
.\build\atlasdb.exe --data-dir .\data
# GET name
```

The directory contains `atlas.wal` and a permanent `atlas.lock` file.
Use only one running owner; never delete/modify active storage files.
Optional `--durability buffered` trades per-write OS sync for faster acknowledgment
without a power-loss guarantee. The default WAL cap is 256 MiB; checkpoint compaction does not shrink it.
`STATS` shows confirmed WAL bytes, repaired tail bytes, sync policy and health.
A repaired incomplete tail emits a warning; complete corruption rejects startup.
If an IO_ERROR occurs, close and reopen; a complete unacknowledged write can reappear.
See [storage format and durability](docs/STORAGE_FORMAT.md) for exact semantics.

For process-level crash, lock and failure tests, install Python 3 (standard library
only). CMake detects it and reports when these tests are unavailable.

## TCP server and client (Phase 3)

Use two terminals. Start the loopback-only server in the first:

```powershell
.\build\atlasdb.exe --serve --port 6380 --data-dir .\data
```

Linux equivalent: `./build/atlasdb --serve --port 6380 --data-dir ./data`.
Without --data-dir the server uses volatile memory. Stop the server using Ctrl+C.
Do not run the local CLI on the same persistent directory while the server is active.

Second terminal (Python 3, no third-party libraries):

```powershell
python tools/atlas_client.py PING
python tools/atlas_client.py SET name Akshat
python tools/atlas_client.py GET name
python tools/atlas_client.py STATS
```

Another client can connect concurrently. Binary-safe Python API:

```python
from tools.atlas_client import Client

with Client(port=6380) as client:
    print(client.command("SET", b"k\x00", b"\xff"))
    print(client.command("GET", b"k\x00"))
```

The listener binds only to IPv4 loopback and does not support authentication/TLS.
Do not forward its port to the public internet. Default 8 clients, 30-second idle
deadline, 5-second absolute frame/read and response/write deadlines. See the exact
[wire protocol](docs/PROTOCOL.md) for flags, response fields and failure behavior.
Python 3 is required for all process tests and the included client.

## Offline SSTable checkpoints (Phase 4)

Stop the server first (Ctrl+C); use a separate private demo directory:

```powershell
"SET name Akshat", "SET old value" | .\build\atlasdb.exe --batch --data-dir .\checkpoint-demo
.\build\atlasdb.exe --checkpoint --data-dir .\checkpoint-demo
"DELETE old", "SET name AtlasDB" | .\build\atlasdb.exe --batch --data-dir .\checkpoint-demo
.\build\atlasdb.exe --checkpoint --data-dir .\checkpoint-demo
.\build\atlasdb.exe --checkpoint-get old --data-dir .\checkpoint-demo
.\build\atlasdb.exe --checkpoint-get name --data-dir .\checkpoint-demo
.\build\atlasdb.exe --compact --data-dir .\checkpoint-demo
```

The lookup returns NOT_FOUND for old and VALUE_HEX 41746c61734442 for name.
Two generations merge into one after compaction. The checkpoint lookup is
explicitly a historical view, stale until refreshed. Live GET is unchanged.
See [SSTable and manifest format](docs/SSTABLE_FORMAT.md) for ordering, bounds,
failure semantics and limitations.

## Expiration (Phase 5)

```powershell
"SET session token", "TTL session", "EXPIRE session 3", "TTL session" | .\build\atlasdb.exe --batch --data-dir .\data-phase5-demo
Start-Sleep -Seconds 4
"GET session", "TTL session", "STATS" | .\build\atlasdb.exe --batch --data-dir .\data-phase5-demo
```

TTL is -1 for a live permanent key, otherwise positive whole seconds rounded up;
after the deadline GET and TTL return NOT_FOUND. EXPIRE 0 deletes immediately.
SET clears a previous deadline. EXPIRE accepts 0 through 31,536,000 seconds.
The countdown persists across normal forward-time restarts. TCP clients may
also send `python tools/atlas_client.py EXPIRE session 3` and
`python tools/atlas_client.py TTL session` (with server on default port).

The server's accept loop sweeps at most 64 due keys per iteration (100 ms idle
poll); the local CLI uses lazy cleanup and mutation sweeps. A sorted deadline
index holds at most one node per expiring key. STATS and checkpoint drain all
due entries deliberately, so they can cost O(key count log key count).
Logical payload/key, WAL, frame and connection caps still apply. Expiration
reclaims memory/classified live payload even if the WAL is full; the WAL
itself is not shortened. TTL metadata adds overhead, not included in payload
limits. Optional Bloom filter/cache are deferred because normal GET already
uses the in-memory map.

**Back up closed data before upgrading.** Phase 5 reads Phase 4 WALs/tables.
After timed records have been written, do not reopen the same data using an
older binary. A Git source tag does not downgrade data. See the
[WAL timed extension and clock caveats](docs/STORAGE_FORMAT.md) and
[expiry-aware checkpoints](docs/SSTABLE_FORMAT.md).

## Run benchmarks (Phase 6)

Build a Release configuration (not Debug or sanitizers):

```powershell
cmake -S . -B build-phase6-release -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase6-release --parallel 2
ctest --test-dir build-phase6-release --output-on-failure
python tools/benchmark.py --exe .\build-phase6-release\atlasdb.exe --output .\benchmark-results\windows.json
```

The harness measures direct C++ and loopback TCP, several client counts,
memory/buffered/sync modes, P50/P95/P99, peak server working set, WAL bytes and
process restart-to-listening latency. It verifies expected values and uses
new temporary data directories beside the report (F: when run here). JSON
includes raw latency samples, CSV includes summaries. Choose a new output
filename for each run; no existing report is overwritten. Optional
`--repetitions 3` records three repeats. The default small dataset suits a
two-core/4 GB laptop; see [methodology and actual Linux/Windows results](docs/BENCHMARKS.md).
Do not interpret process-only recovery as power-loss durability.

## Install, demo and packaging (Phase 7)

After a Release build with Python available:

```powershell
cmake --install build-phase7-release --prefix ./install-phase7
python .\install-phase7\share\atlasdb\tools\demo.py --exe .\install-phase7\bin\atlasdb.exe --work-dir .
cpack --config build-phase7-release/CPackConfig.cmake -C Release -B dist
```

Use the matching build directory name; for a full copy/paste walkthrough,
see [installation, health checks, backups and isolated Docker](docs/DEPLOYMENT.md).
The demo creates its own temporary data; it never opens your existing database.
The optional container is for private local access via docker exec, not a
public TCP service. No Docker installation is needed for the native demo.
Release ZIPs require compatible runtime libraries and are not portable
across arbitrary systems. Review licensing before making a public release.

## Engineering plan

- [Architecture and threat model](ARCHITECTURE.md)
- [Roadmap and acceptance criteria](ROADMAP.md)
- [Current verified state](PROJECT_STATE.md)
- [WAL v1 storage format](docs/STORAGE_FORMAT.md)
- [Binary TCP protocol v1](docs/PROTOCOL.md)
- [Test evidence](docs/TEST_REPORT.md)
- [Benchmark methodology and results](docs/BENCHMARKS.md)
- [Reliability and security review](docs/RELIABILITY_REVIEW.md)
- [Development rules](AGENTS.md)
- [Changelog](CHANGELOG.md)

Planned first release: single-node key-value access, expiry, a checksummed persistent log, recovery, bounded concurrent TCP clients, and real statistics. Online LSM storage, cache and Bloom filters are later milestones, gated on correctness. No SQL, replication, transactions or public writable database service is intended for v0.1.
