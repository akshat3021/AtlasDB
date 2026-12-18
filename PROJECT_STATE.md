# AtlasDB — project checkpoint

**Date:** 2026-12-18
**Current phase:** Phase 6 verification and benchmarks; native Windows Phase 6 gate and owner benchmark pending.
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
- Phase 6 adds direct C++ and Python TCP benchmark harness, checked raw samples, throughput/latency, server peak working set, WAL/disk and process recovery. Linux 80/80 Debug, Release, ASan/UBSan (leaks off); 52 actual Release cases with 291,200 measured successful operations, all 16 persistent process reopens verified; see BENCHMARKS.md. Eight-client stress verified. No core format changes. Native Windows Phase 6 and hosted CI pending.

## Architecture decisions

One mutex protects map, counters, WAL append and sync. Stable directory lock, trusted local private directory. Native socket adapters (Linux poll, Windows select/Winsock) use RAII, no external networking library. Frame max 1,052,672 payload bytes, 8 workers default, 30s idle and 5s absolute frame/response deadlines. Listener loopback only, no remote-binding flag. STATS is a consistent engine-wide snapshot; no fabricated network metrics. Signal shutdown cancels socket waits and joins threads; dispatch/disk sync may take longer. No automatic mutation retries. Wire and storage format details in docs.

## Known limitations

No online LSM or WAL retirement, cache, authentication, TLS, remote bind or multi-key transactions. A full WAL can prevent even deletes. Read-only expiry observation followed by wall-clock rollback across restart can revive an unmodified key; see storage docs. No certified power-loss durability or exactly-once guarantee. Directory metadata not separately synced; CRC cannot authenticate or identify every lost/corrupt suffix. A complete unacknowledged write may replay. No active-file manipulation. No claim of hard process RSS bound or time bound for OS sync. Phase 6 Windows build/runtime, Windows shutdown under active partial clients, hosted CI, TSAN, full leak checks, OOM fault injection pending. Python 3 required to run all process tests. Owner laptop: two cores, ~4 GB RAM; build --parallel 2.

## Next gate

Owner: preserve .git and data, extract Phase 6 source over F:/AtlasDB.
Configure/build fresh Release with MinGW Makefiles, run all 77 applicable
tests with Python, run the benchmark tool with a new report under
benchmark-results on F: (default small workload first), share actual output
and JSON/CSV. Repeat if practical. Hosted CI status remains unverified;
check GitHub Actions after pushing. Commit and push only after verification;
tag phase-6. No performance figures attributed to the laptop until a real
owner report exists. Proceed to Phase 7 release/demo after local evidence
and remaining release gates reviewed (including licensing and repository
visibility). No public deployment or release tag without authorization.

## Owner learning exercise

Explain why direct C++ latency is not TCP latency. Compute throughput from
the total successful operations and elapsed wall seconds. Interpret p95 and
p99 separately for reads/writes; do not compare sync and buffered as equally
durable. Explain why two clients can improve throughput, while more clients
may increase tail latency (engine mutex, client, scheduling). Reproduce a
benchmark and inspect raw sample counts, storage size and restart timing.
Describe why process-kill recovery is not physical power-loss verification.
