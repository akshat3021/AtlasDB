# AtlasDB — project checkpoint

**Date:** 2026-12-18
**Current phase:** Phase 5 TTL implementation; native Windows Phase 5 gate pending.
**Version:** 0.1.0 development identifier — not a public release.

## Completed and verified

- Phase 0 C++17/CMake foundation; Phase 1 binary-safe in-memory index, CRUD, PING/STATS, bounded ASCII CLI, limits, owned GET values and one mutex.
- Phase 2 WAL v1, CRC-32, bounds and ordered replay, stable directory lock, sync/buffered options, fail-closed I/O and incomplete-tail repair. Optional `--data-dir PATH`. Linux 42/42 Debug/Release/ASan+UBSan (leak detection disabled). Owner reported Windows MinGW-w64 GCC 14.2.0 / CMake 3.31.5 successful build and all 40 applicable tests passed including actual process kill and locking. See test report; not independently rerun in Linux.
- Phase 3 binary TCP protocol v1, native IPv4 loopback listener, nonblocking socket I/O, bounded thread-per-client slots (8 default), strict frame cap and absolute deadlines, ordered requests, busy response, joined shutdown. Optional persistent backend; no socket I/O under engine mutex. Python stdlib client with raw byte API and single-command CLI.
- Linux GCC 14.2.0 / CMake 3.31.10: 57/57 Debug, Release and ASan/UBSan with leak detection disabled. 42 regressions + 4 codec + 11 TCP process cases. Real TCP binary round-trip, split/coalesced frames, malformed frames, max values, four concurrent clients, admission cap, idle/trickle timeout, slow reader, killed-server persistent recovery, CLI bounds and graceful SIGTERM with active/partial peers. Details in docs/TEST_REPORT.md.
- Owner reported successful GitHub push of main and annotated phase-4 tag to akshat3021/AtlasDB; no workspace push performed. Source handoff excludes .git/builds/data/temporary tools. Owner now has permanent F-drive GCC/CMake PATH and old MinGW moved after verification.

- Owner reported Phase 3 Windows Debug 54/54 applicable tests (52.41 seconds), plus manual PING/SET/GET/STATS and restarting the TCP server then GET name = Akshat. Existing Windows GCC/CMake toolchain works.
- Phase 4 adds immutable SSTable v1, validated sparse in-memory index every 32 rows, explicit tombstones, bounded generation manifest, offline snapshot/delta publishing and full compaction. No live-engine recovery or WAL format change. Nine additional test cases. See docs/SSTABLE_FORMAT.md and docs/TEST_REPORT.md.

- Phase 4 Linux 66/66 Debug/Release/ASan+UBSan (leaks off). Owner reported Windows 63/63 in 77.95 seconds, and manual generations 1/2/3, table counts 1/2/1, WAL remained 180 bytes. All Phase 4 gates passed.
- Phase 5 implements EXPIRE and TTL, absolute persisted deadlines with timed mutation replay, bounded server/lazy cleanup and SSTable v2. All existing Phase 4 command response schemas remain stable. Linux 77/77 Debug, Release and ASan+UBSan (leaks off), plus actual Phase 4 to Phase 5 manual data compatibility. See docs/TEST_REPORT.md and storage/protocol docs.

## Architecture decisions

One mutex protects map, counters, WAL append and sync. Stable directory lock, trusted local private directory. Native socket adapters (Linux poll, Windows select/Winsock) use RAII, no external networking library. Frame max 1,052,672 payload bytes, 8 workers default, 30s idle and 5s absolute frame/response deadlines. Listener loopback only, no remote-binding flag. STATS is a consistent engine-wide snapshot; no fabricated network metrics. Signal shutdown cancels socket waits and joins threads; dispatch/disk sync may take longer. No automatic mutation retries. Wire and storage format details in docs.

## Known limitations

No online LSM or WAL retirement, cache, benchmarks, authentication, TLS, remote bind or multi-key transactions. A full WAL can prevent even deletes. Read-only expiry observation followed by wall-clock rollback across restart can revive an unmodified key; see storage docs. No certified power-loss durability or exactly-once guarantee. Directory metadata not separately synced; CRC cannot authenticate or identify every lost/corrupt suffix. A complete unacknowledged write may replay. No active-file manipulation. No claim of hard process RSS bound or time bound for OS sync. Phase 5 Windows build/runtime, Windows shutdown under active partial clients, hosted CI, TSAN, full leak checks, OOM fault injection pending. Python 3 required to run all process tests. Owner laptop: two cores, ~4 GB RAM; build --parallel 2.

## Next gate

Owner: stop all database processes, back up closed data, extract Phase 5 source
over F:/AtlasDB (preserve .git and data), configure fresh build-phase5 with MinGW
Makefiles, run all 74 applicable tests with Python 3, and manually demonstrate
TTL before/after restart using a separate directory. Do not use older binaries
on timed WALs. Commit and push only after owner tests; tag phase-5 then.
Continue to Phase 6 verification and benchmarks when the local Phase 5 gate
passes. Keep online LSM, WAL retirement and Bloom filter/cache deferred.
No certified power-loss, leak or TSAN claims. See storage docs for clock
rollback caveat and precise durability semantics.

## Owner learning exercise

Explain why TTL uses an absolute deadline, not a persisted countdown. Trace a
SET, EXPIRE and later SET at a full key-count limit during replay. Explain why
SET clears expiry and a new expiry replaces the old index node. Compare
targeted lazy expiration to bounded server sweeps; explain why STATS drains
all due entries. Demonstrate TTL persistence, checkpoint masking and the
clock-rollback limitation. Describe why expiration can reclaim RAM but cannot
shrink this append-only WAL.
