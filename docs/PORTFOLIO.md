# Portfolio and demonstration notes

## Resume entry (choose 2–3 bullets)

**AtlasDB | C++17, TCP sockets, CMake, Python | GitHub: akshat3021/AtlasDB**

- Developed a single-node persistent key-value database with checksummed
  write-ahead logging, deterministic replay, fault-aware recovery and
  thread-safe storage operations.
- Implemented binary-framed loopback TCP, persistent TTL, bounded
  connection/resource handling and offline sorted-table checkpoints
  with sparse indexing and tombstones.
- Verified 79/79 Windows Release tests and 82/82 Linux tests per
  configuration; measured 11,985 TCP mixed operations/s with eight
  clients on a dual-core Windows laptop in a 256-key Release benchmark.

Use verbs that accurately reflect your contribution. The project was
developed with AI assistance; be ready to disclose that and explain
your own design, debugging, testing and modifications. The above numbers
are workload-specific; they are not a production SLA. No claim of
online LSM, ACID, certified power-loss safety or portable Windows installer.

## Recruiter summary

AtlasDB is a local database engine built to explore storage and network
internals in C++17. It implements a hash-map index, checksummed persistence,
crash recovery, a bounded TCP protocol, persistent TTL and derived
offline SSTable checkpoints. The project ships native CMake builds,
automated tests, an installed demo and a reproducible benchmark harness.
See the README for commands and the measured workload.

## 3-minute recorded demonstration (no user data)

Record your terminal and a small architecture diagram from README.
Use a fresh source build and a clean private demo, never the actual
database directory. Hide personal paths, tokens and unrelated tabs.

| Time | Show | Say |
|---|---|---|
| 0:00–0:25 | README diagram | “Live data is in a hash map; the WAL reconstructs it after restart. Offline SSTables are separate checkpoint views.” |
| 0:25–0:50 | CMake Release and completed CTest results | “I tested core operations, data corruption, concurrent TCP clients, expiry and process recovery.” |
| 0:50–1:40 | Two terminals, start loopback server, PING, SET, GET, TTL, EXPIRE 0 | “The wire protocol is framed and binary-safe. TTL follows persisted deadlines.” |
| 1:40–2:10 | Run disposable automatic demo | “It kills the process, restarts against the same temporary log, checks values and an offline checkpoint.” |
| 2:10–2:40 | Benchmark table | “On my Windows laptop with this 256-key workload I measured about 12k mixed TCP ops/s with eight clients. Sync is slower because of the stronger flush policy; this is one local run.” |
| 2:40–3:00 | Limitations and source | “No public endpoint or online LSM. Next steps are log retirement and stronger durability/concurrency testing.” |

Record actual output; never fabricate screenshots or results. Prefer
a short demonstration over a dashboard that does not expose real metrics.

## Interview preparation

Read INTERVIEW_GUIDE.md and complete the exercises without relying on
generated answers. Only use the resume bullets you can defend independently.

## Final publication checklist

Confirm the public repository link opens for a recruiter (if public access
is the intended choice); verify GitHub Actions and release artifacts against
the chosen commit; review license, visibility and report metadata. Follow
RELEASE_REVIEW.md before creating a version tag or publishing a release.
