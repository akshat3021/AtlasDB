# AtlasDB

**A persistent key-value database built from scratch in C++17.**

AtlasDB explores how a database works below the API: binary-safe data,
write-ahead logging, crash recovery, concurrent TCP clients, expiration
and immutable storage checkpoints. The live engine is an in-memory hash
index reconstructed from a persistent log; it is deliberately single-node
and local-only.

[Quick start](#quick-start) · [Architecture](#architecture) ·
[Performance](#measured-performance) · [Engineering notes](#engineering-notes)

### Storage-engine highlights

- **Write-ahead logging:** checksummed records, configurable durability and ordered replay.
- **Crash recovery:** incomplete-tail repair, corruption detection and recovery after process termination.
- **SSTable checkpoints:** immutable sorted tables, sparse indexing, tombstones and offline compaction.

## What it does

- **Storage:** optional checksummed WAL with ordered replay, exclusive
  directory ownership, incomplete-tail repair and fail-closed corruption handling.
- **Concurrency:** bounded TCP workers, byte-safe framed requests, explicit
  limits and deadlines; a single engine mutex protects shared state.
- **Expiry:** persistent absolute TTL timestamps, lazy removal and bounded sweeps.
- **Checkpoints:** sorted immutable SSTables, sparse anchors, tombstones,
  manifest publication and offline compaction.
- **Operations:** command-line shell, Python client and health probe, benchmark
  harness, automated demo, CMake install and ZIP packaging. Optional isolated
  Docker configuration and GitHub Actions workflow.

## Architecture

```mermaid
flowchart TD
    CLI["Local command-line shell"] --> Engine
    Client["Python / binary TCP client"] --> Socket["Loopback TCP server<br/>bounded workers + frame validation"]
    Socket --> Engine["Engine<br/>shared mutex"]
    Engine --> Map["In-memory hash index<br/>keys and values"]
    Engine --> TTL["Ordered deadline index"]
    Engine --> WAL["Write-ahead log<br/>CRC + native sync policy"]
    WAL --> Disk[("Private data directory<br/>atlas.wal + atlas.lock")]
    Disk -. "startup replay" .-> Engine
    Engine -. "offline snapshot / delta" .-> SST["Immutable SSTables<br/>sparse index + tombstones"]
    SST --> Manifest["Generation manifest"]
```

The WAL is the recovery authority. SSTables are derived offline checkpoint
views; normal GET does not read them and compaction does not retire the WAL.
See [architecture](ARCHITECTURE.md) for design decisions and failure boundaries,
and [storage format](docs/STORAGE_FORMAT.md) for the exact replay contract.

## Quick start

Requires a C++17 toolchain, CMake 3.20+ and Python 3 for the full tests/demo.
No database server, external C++ library or Docker installation is required.
Verified with GCC 14.2 on Linux and MinGW-w64 on Windows.

**Windows / PowerShell (MinGW on PATH)**

```powershell
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release -DATLASDB_REQUIRE_PYTHON=ON
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
python tools/demo.py --exe .\build\atlasdb.exe --work-dir .
```

**Linux**

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DATLASDB_REQUIRE_PYTHON=ON
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
python3 tools/demo.py --exe build/atlasdb --work-dir .
```

The demo creates a fresh temporary database, uses a dynamically assigned
loopback port, tests commands, kills and reopens the process, checks persistent
state and an offline checkpoint, and removes its temporary data. It prints:

```text
PASS: loopback CRUD, TTL and health
PASS: process-kill recovery
PASS: offline checkpoint lookup
DEMO PASSED (temporary data removed)
```

### Interactive session

Windows: run `.\build\atlasdb.exe`. Linux: run `./build/atlasdb`.

```text
atlasdb> SET project AtlasDB
OK
atlasdb> GET project
VALUE "AtlasDB"
atlasdb> EXISTS project
1
atlasdb> TTL project
-1
atlasdb> EXPIRE project 0
OK
atlasdb> GET project
NOT_FOUND
atlasdb> QUIT
```

Without a data directory the shell is volatile. The text shell accepts
printable ASCII; binary keys/values are available via C++ and TCP.

### Persistent TCP server

In a fresh, private directory, use two terminals. Windows:

```powershell
.\build\atlasdb.exe --serve --port 6380 --data-dir .\data-readme-demo
```

Linux: `./build/atlasdb --serve --port 6380 --data-dir ./data-readme-demo`.

From the second terminal:

```sh
python tools/atlas_client.py PING
python tools/atlas_client.py SET project AtlasDB
python tools/atlas_client.py GET project
python tools/healthcheck.py
```

Stop the server with Ctrl+C, then restart against the same directory to
retrieve the value again. Do not open the same directory from another
database process. **Do not expose this server to the public internet.**

| Command | Purpose |
|---|---|
| SET / GET | Write or read a key |
| DELETE / EXISTS | Delete or test key presence |
| EXPIRE / TTL | Set expiry or inspect remaining lifetime |
| PING / STATS | Health response and engine counters |

More examples (binary API, expiration, offline checkpoints, compaction and
sanitizers): [usage reference](docs/USAGE.md).

## Measured performance

Historical Windows baseline (18 December 2026): Windows 10 build 19045,
Intel dual-core laptop, approximately 4 GiB RAM, MinGW GCC 14.2.0 Release,
Python 3.12.10. One run per case, initially 256 keys with 128-byte values;
storage medium unspecified. Direct timings include validation and benchmark
bookkeeping; TCP timings include client and protocol overhead.

| Workload | Clients | Operations | Throughput (ops/s) | P95 (ms) |
|---|---:|---:|---:|---:|
| Direct memory read | 1 | 20,000 | 850,325.7 | 0.0010 |
| Direct memory write | 1 | 20,000 | 765,263.2 | 0.0013 |
| Direct memory mixed | 1 | 20,000 | 1,429,183.9 | 0.0006 |
| Tcp memory mixed | 1 | 2,000 | 6,772.3 | 0.1536 |
| Tcp memory mixed | 8 | 2,000 | 11,985.2 | 0.3084 |
| Tcp buffered write | 1 | 200 | 6,894.0 | 0.1819 |
| Tcp sync write | 1 | 200 | 19.5 | 111.1477 |

Buffered writes acknowledge without a per-write durable sync; synchronous
writes wait for native file synchronization. The measured difference reflects
these distinct durability policies, not equivalent guarantees. Process-kill
recovery passed in all four persistent cases; physical power-loss safety is
not certified. These short workloads are not a production capacity estimate.
Linux results are documented separately because hardware and repetition
methodology differ. The raw Windows report records a development working
tree, not the final release commit.

[Methodology, raw reports and reproducibility](docs/BENCHMARKS.md).

Run your own Release benchmark with a new output filename:

```powershell
python tools/benchmark.py --exe .\build\atlasdb.exe --output .\benchmark-results\local.json
```

For Linux use `python3` and `build/atlasdb`. The harness records validated
operation counts, latency percentiles, working set, log bytes and process
restart-to-listening latency, with isolated temporary data.

## Install and package

After building:

```sh
cmake --install build --prefix ./install-atlasdb
cpack --config build/CPackConfig.cmake -C Release -B dist
```

The runtime ZIP contains the executable, client tools and documentation;
it requires compatible system/compiler runtime libraries. See
[deployment](docs/DEPLOYMENT.md) for the installed demo, native runtime
requirements, backup procedure and optional private Docker configuration.
The repository workflow tests Windows/Linux, builds package artifacts and runs an isolated container smoke test. See [GitHub Actions](https://github.com/akshat3021/AtlasDB/actions) for commit-specific results.

## Testing and reliability

Recorded native suites passed 82/82 on Linux and 79/79 on Windows.
Linux registers three additional platform-specific cases: `net.shutdown`,
`process.write_failure` and `process.path_safety`. Linux ASan/UBSan runs
used leak detection disabled. See [test evidence](docs/TEST_REPORT.md) for
configurations, historical results and remaining verification limits.

## Engineering notes

| Path | Responsibility |
|---|---|
| `app/` | Entry point and CLI options |
| `include/atlasdb/` | Engine, protocol and storage interfaces |
| `src/` | Engine, WAL/codec, server, protocol, SSTable implementation |
| `tests/` | Unit, reference-model, fault, TCP and process tests |
| `tools/` | Python client, benchmark, health probe and demo |
| `docs/` | Formats, measurement evidence and operations |

- [Architecture and write/recovery flows](ARCHITECTURE.md)
- [Protocol and text grammar](docs/PROTOCOL.md)
- [WAL and replay](docs/STORAGE_FORMAT.md) · [SSTable checkpoints](docs/SSTABLE_FORMAT.md)
- [Test evidence](docs/TEST_REPORT.md) · [Reliability review](docs/RELIABILITY_REVIEW.md)
- [Release audit and checklist](docs/RELEASE_REVIEW.md) · [Changelog](CHANGELOG.md)

### Scope and limitations

AtlasDB targets a working local portfolio database, not a production database
service. It has no authentication, TLS, remote binding, SQL, replication,
multi-key transactions or online LSM. Default live payload is 32 MiB; this
is not a process-memory cap. WAL is capped at 256 MiB and is not retired
by checkpointing. Process-kill recovery is not certified power-loss safety.
No automatic mutation retries. See [reliability review](docs/RELIABILITY_REVIEW.md)
for residual risks.

**Release:** [v0.1.0](https://github.com/akshat3021/AtlasDB/releases/tag/v0.1.0).

**License:** [MIT License](LICENSE).
