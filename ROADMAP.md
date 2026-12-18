# Roadmap and phase gates

Do not advance until the preceding relevant gate is verified and recorded. December 2026 is an accelerated target, not a guaranteed release date.

## Minimum credible public release (v0.1)

All eight requested commands: GET, SET, DELETE, EXISTS, PING, STATS, EXPIRE, TTL. Binary-safe framed TCP, thread-safe engine, a checksummed versioned WAL with deterministic replay, bounded resources, expiry across restart, honest durability modes, real metrics, verified local demo, documented benchmark, and reproducible Linux and Windows builds. No unauthenticated public writable endpoint. Append-only WAL remains acceptable for this first release if the disk cap and lack of compaction are clearly documented.

## Phase gates

| Phase | Scope | Acceptance criteria |
|---|---|---|
| 0 | Requirements, source layout, CMake and CI scaffold | Clean configure/build, exact CLI smoke behaviour, CTest pass, Debug/Release and sanitizer checks where available; platform limits recorded. No functional database claims. |
| 1 | Memory engine, parser, CLI | CRUD, overwrite, absent/empty values, binary byte strings in engine, documented text-only CLI constraints, malformed input, size/payload/key-count limits, deterministic error codes, concurrent read/write tests; no persistence claims. |
| 2 | WAL, codec, recovery | Golden format vectors, reopen and replay ordered history; test every byte truncation of representative final records, corruption/version rejection, simulated write/sync errors and real killed-process recovery; verify exclusive access, sync policy, quota and failure states. Windows platform tests required before claiming support. |
| 3 | TCP server, framing and clients | Tests for split/coalesced frames, binary round trip, oversized/invalid lengths, partial I/O, concurrent clients, caps/timeouts, clean shutdown, loopback default. |
| 4 | Optional LSM-inspired storage | Independent optional stages: immutable sorted tables -> lookup/index/tombstones -> manifest and compaction. Differential tests against reference map; interrupted compaction recovery, snapshot/reader safety. Deferred from v0.1 if evidence is insufficient. |
| 5 | TTL, resource controls, optional filter/cache | TTL boundaries and restart/overwrite/deletion cases with injected clock, bounded expiry work; memory, disk and connection limits. Bloom filter/cache only after SSTables, with no false negatives and eviction/hit/miss tests. |
| 6 | Verification and benchmarks | Run unit, integration, concurrency and crash suites; Linux sanitizers, Windows/Linux CI, security and failure review. Reproducible throughput/latency, disk/memory/recovery measurements; compare sync policy costs. Report all limitations. |
| 7 | Release/demo | Tagged release only after v0.1 gates; tested build/install and reproducible private/local demo, full protocol and format documentation; review licensing and repo visibility with owner. |
| 8 | Resume/interview | Resume bullets reflect measured and verified features; project owner explains WAL, locks, TCP framing, failure windows and tradeoffs and completes small modifications independently. |

Phase 4 is an optional enhancement before Phase 5, not a requirement to block core TTL work if the owner approves deferral. Advanced components can be shipped in later releases; do not add a dashboard before real metrics exist.
