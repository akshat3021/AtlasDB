# Changelog

## Unreleased — Phase 4 (2026-12-18)

- Added immutable checksummed sorted tables, validated sparse index, tombstones, bounded generation manifests and offline checkpoint/lookup/compaction.
- Preserve normal WAL recovery and live TCP/CLI behavior; no WAL retirement.
- Added nine storage/process tests, including randomized reference-map comparison and abrupt exit at manifest publication boundaries.
- Owner confirmed Phase 3 Windows Debug 54/54 and manual persistent TCP restart. Phase 4 Windows testing pending.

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
