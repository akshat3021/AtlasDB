# Changelog

## Unreleased — Phase 8 (2026-12-18)

- Reworked README for portfolio review; architecture/recovery diagrams, usage, release audit and interview/demo/resume guides.
- Recorded owner Phase 7 Windows 79/79, installed demo, ZIP generation and owner-reported successful hosted CI/Docker workflow.
- Recomputed percentile and operation totals across 65 raw benchmark cases (364,000 operations).
- Selected MIT at owner request and added notice to runtime packages; separate runtime README fixes source-only build instructions in packaged copy.
- No engine or wire/storage changes. Release pending final owner/CI verification and publication approval.

## Unreleased — Phase 7 (2026-12-18)

- Added CMake runtime install and CPack ZIP targets, installed demo and read-only health probe.
- Added health and install/demo tests, explicit Python requirement option and optional isolated non-root Docker image.
- Extended CI to test install, build Release ZIP artifacts and smoke-test isolated container persistence; no automatic publish.
- Recorded Phase 6 owner Windows verification and raw benchmark, retained bench.math timeout 120s.
- No engine/storage/wire change; public release and licensing review pending.

## Unreleased — Phase 6 (2026-12-18)

- Added dependency-free direct engine and TCP benchmark harness, deterministic workloads, latency percentiles and raw JSON/CSV reports, checked restart and server RSS measurements.
- Added benchmark arithmetic/smoke tests and eight-client persistent TTL stress/recovery.
- Retained owner-confirmed sst.differential timeout 240s; allowed 180s for wal.truncation on slow disks (no assertion changes).
- Recorded owner Phase 5 test results and GitHub tag, measured Linux baselines, and reviewed reliability/security limits. Native Windows Phase 6 and hosted CI evidence pending.
- No engine behavior, wire format, WAL format or checkpoint format changes.

## Unreleased — Phase 5 (2026-12-18)

- Added EXPIRE and TTL over the C++ API, text CLI and binary TCP (IDs 7/8).
- Absolute persisted deadlines, timed replay for resource reclamation and backwards-readable legacy WAL frames; older binaries cannot open timed history.
- Bounded server/lazy sweeps and one deadline-index entry per expiring key.
- SSTable v2 checkpoint deadline propagation, TTL-only delta and expiration masking.
- Added eleven expiry and process TCP cases; Phase 5 Windows validation subsequently passed across runs (74/74).
- Owner reported Phase 4 Windows 63/63, successful compaction and git push/tag phase-4.
- Optional filter/cache, WAL retirement, benchmarks and physical power-loss validation deferred.

## Unreleased — Phase 4 (2026-12-18)

- Added immutable checksummed sorted tables, validated sparse index, tombstones, bounded generation manifests and offline checkpoint/lookup/compaction.
- Preserve normal WAL recovery and live TCP/CLI behavior; no WAL retirement.
- Added nine storage/process tests, including randomized reference-map comparison and abrupt exit at manifest publication boundaries.
- Owner confirmed Phase 3 Windows Debug 54/54 and manual persistent TCP restart. Phase 4 Windows testing subsequently passed (63/63).

## Unreleased — Phase 3 (2026-12-18)

- Added loopback TCP server, binary protocol v1, bounded worker slots, absolute input/output deadlines, shutdown and stdlib Python client.
- Reused the volatile/persistent engine without holding its mutex across socket I/O.
- Added 15 codec/network cases, including real concurrent clients, fragmented/coalesced frames, malformed and oversized requests, non-reading peer, reconnect and killed-server recovery.
- Recorded owner-reported Windows Phase 2 verification (40/40). Phase 3 Windows testing remains pending.
- No expiry, compaction, authentication, TLS or performance claims yet.

## Unreleased — Phase 2 (2026-12-18)

- Added WAL v1 codec, CRC-32, native persistent file/lock adapters, sync/buffered modes, bounded replay and incomplete tail repair.
- Added optional --data-dir and --durability flags, IO_ERROR fail-closed behavior, storage statistics and immediate CLI responses.
- Verified 42 cases on Linux, including real killed-process recovery, lock contention, actual OS short-write failure, corruption, quota and deterministic injected failures. Windows remains unverified.
- No networking, expiry, compaction or benchmark claims yet.

## Unreleased — Phase 1 (2026-12-18)

- Implemented a binary-safe C++ in-memory engine with CRUD, owned GET values, explicit statuses, mutex-protected counters and configurable limits.
- Added a bounded local CLI, quoted text grammar, interactive and batch sessions, PING and STATS.
- Added model-based, boundary, concurrency, parser and process tests.
- No persistence, networking or TTL yet.

## Unreleased — Phase 0 (2026-12-18)

- Created C++17/CMake project, a minimal build-info library and CLI foundation.
- Added dependency-free CTest checks, warnings, optional Linux sanitizers and proposed Windows/Linux GitHub Actions CI.
- Established initial architecture, release gates, draft WAL/wire formats, benchmark plan and engineering handoff rules.
- No database functionality implemented yet.
