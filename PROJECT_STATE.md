# AtlasDB — project checkpoint

**Date:** 2026-12-18
**Current phase:** Phase 7 release packaging and private demo; owner Phase 7 Windows and hosted CI gates pending.
**Version:** 0.1.0 development identifier — not a public release.

## Completed and verified

- Phase 0 C++17/CMake foundation; Phase 1 binary-safe in-memory index, CRUD, PING/STATS, bounded ASCII CLI, limits, owned GET values and one mutex.
- Phase 2 WAL v1, CRC-32, bounds and ordered replay, stable directory lock, sync/buffered options, fail-closed I/O and incomplete-tail repair. Optional `--data-dir PATH`. Linux 42/42 Debug/Release/ASan+UBSan (leak detection disabled). Owner reported Windows MinGW-w64 GCC 14.2.0 / CMake 3.31.5 successful build and all 40 applicable tests passed including actual process kill and locking. See test report; not independently rerun in Linux.
- Phase 3 binary TCP protocol v1, native IPv4 loopback listener, nonblocking socket I/O, bounded thread-per-client slots (8 default), strict frame cap and absolute deadlines, ordered requests, busy response, joined shutdown. Optional persistent backend; no socket I/O under engine mutex. Python stdlib client with raw byte API and single-command CLI.
- Linux GCC 14.2.0 / CMake 3.31.10: 57/57 Debug, Release and ASan/UBSan with leak detection disabled. 42 regressions + 4 codec + 11 TCP process cases. Real TCP binary round-trip, split/coalesced frames, malformed frames, max values, four concurrent clients, admission cap, idle/trickle timeout, slow reader, killed-server persistent recovery, CLI bounds and graceful SIGTERM with active/partial peers. Details in docs/TEST_REPORT.md.
- Owner reported successful GitHub push of main (c7c6127) and annotated phase-4 and phase-5 tags to akshat3021/AtlasDB; no workspace push performed. Source handoff excludes .git/builds/data/temporary tools. Owner now has permanent F-drive GCC/CMake PATH and old MinGW moved after verification.

- Owner reported Phase 3 Windows Debug 54/54 applicable tests (52.41 seconds), plus manual PING/SET/GET/STATS and restarting the TCP server then GET name = Akshat. Existing Windows GCC/CMake toolchain works.
- Phase 4 adds immutable SSTable v1, validated sparse in-memory index every 32 rows, explicit tombstones, bounded generation manifest, offline snapshot/delta publishing and full compaction. No live-engine recovery or WAL format change. Nine additional test cases. See docs/SSTABLE_FORMAT.md and docs/TEST_REPORT.md.

- Phase 4 Linux 66/66 Debug/Release/ASan+UBSan (leaks off). Owner reported Windows 63/63 in 77.95 seconds, and manual generations 1/2/3, table counts 1/2/1, WAL remained 180 bytes. All Phase 4 gates passed.
- Phase 5 implements EXPIRE and TTL, absolute persisted deadlines with timed mutation replay, bounded server/lazy cleanup and SSTable v2. All existing Phase 4 command response schemas remain stable. Linux 77/77 Debug, Release and ASan+UBSan (leaks off), plus actual Phase 4 to Phase 5 manual data compatibility. See docs/TEST_REPORT.md and storage/protocol docs.

- Phase 5 owner Windows 74/74 across initial 73/74 and separate differential re-test (14.49s after timeout adjustment), manual TTL/reopen passed, main commit c7c6127 and phase-5 tag published. Recorded evidence in test report.
- Phase 6 adds direct C++ and Python TCP benchmark harness, checked raw samples, throughput/latency, server peak working set, WAL/disk and process recovery. Linux 80/80 Debug, Release, ASan/UBSan (leaks off); 52 actual Release cases with 291,200 measured successful operations, all 16 persistent process reopens verified; see BENCHMARKS.md. Eight-client stress verified. No core format changes. Owner Windows Phase 6 verified across runs: 76/77 initially (bench.math timeout), isolated retest passed in 2.97s with timeout 120s. Raw Windows benchmark 13/13 cases, 72,800 operations, no errors, all four persistent recovery cases verified; owner Phase 6 push not confirmed. Hosted CI pending.

## Architecture decisions

One mutex protects map, counters, WAL append and sync. Stable directory lock, trusted local private directory. Native socket adapters (Linux poll, Windows select/Winsock) use RAII, no external networking library. Frame max 1,052,672 payload bytes, 8 workers default, 30s idle and 5s absolute frame/response deadlines. Listener loopback only, no remote-binding flag. STATS is a consistent engine-wide snapshot; no fabricated network metrics. Signal shutdown cancels socket waits and joins threads; dispatch/disk sync may take longer. No automatic mutation retries. Wire and storage format details in docs.

## Known limitations

No online LSM or WAL retirement, cache, authentication, TLS, remote bind or multi-key transactions. A full WAL can prevent even deletes. Read-only expiry observation followed by wall-clock rollback across restart can revive an unmodified key; see storage docs. No certified power-loss durability or exactly-once guarantee. Directory metadata not separately synced; CRC cannot authenticate or identify every lost/corrupt suffix. A complete unacknowledged write may replay. No active-file manipulation. No claim of hard process RSS bound or time bound for OS sync. Phase 7 Windows build/runtime, Windows shutdown under active partial clients, hosted CI, TSAN, full leak checks, OOM fault injection pending. Python 3 required to run all process tests. Owner laptop: two cores, ~4 GB RAM; build --parallel 2.

## Phase 7 scope

Native install/CPack ZIP, disposable end-to-end demo using only installed
runtime files, protocol health probe, optional Linux container with no
published ports and non-root user, CI jobs for Release artifacts and
container smoke. Linux Debug, Release and ASan/UBSan (leaks off) 82/82
each; installed runtime and extracted CPack ZIP demo passed. Docker CLI
and daemon unavailable here; image build/run and hosted jobs not verified. No remote endpoint, licensing decision, registry
publication or GitHub release. See docs/DEPLOYMENT.md.

## Next gate

Owner: preserve .git and closed data, extract Phase 7 over F:/AtlasDB.
Build/test native Release with Python required; run installed demo and
CPack, review Git status/benchmarks for publication, then push and inspect
CI. Docker is optional; no installation required on 4 GB laptop. Confirm
licensing/repository visibility before public version tag or publication.
Phase 6 tag/push was requested but not confirmed. Phase 8 is portfolio
documentation and independent interview exercises after release gate.

## Owner learning exercise

Explain native install versus a runtime ZIP versus a container, why the
container uses a named volume and isolated network, why PING alone is
not a durability check, and why process-kill recovery cannot demonstrate
physical power-loss safety. Explain the WAL latency trade-off using the
actual Windows benchmark. Demonstrate persistent SET/GET and expiry,
and independently modify a small diagnostic/test.
