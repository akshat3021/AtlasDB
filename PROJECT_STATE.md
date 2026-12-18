# AtlasDB — project checkpoint

**Date:** 2026-12-18
**Current phase:** Phase 4 offline checkpoint implementation; native Windows Phase 4 gate pending.
**Version:** 0.1.0 development identifier — not a public release.

## Completed and verified

- Phase 0 C++17/CMake foundation; Phase 1 binary-safe in-memory index, CRUD, PING/STATS, bounded ASCII CLI, limits, owned GET values and one mutex.
- Phase 2 WAL v1, CRC-32, bounds and ordered replay, stable directory lock, sync/buffered options, fail-closed I/O and incomplete-tail repair. Optional `--data-dir PATH`. Linux 42/42 Debug/Release/ASan+UBSan (leak detection disabled). Owner reported Windows MinGW-w64 GCC 14.2.0 / CMake 3.31.5 successful build and all 40 applicable tests passed including actual process kill and locking. See test report; not independently rerun in Linux.
- Phase 3 binary TCP protocol v1, native IPv4 loopback listener, nonblocking socket I/O, bounded thread-per-client slots (8 default), strict frame cap and absolute deadlines, ordered requests, busy response, joined shutdown. Optional persistent backend; no socket I/O under engine mutex. Python stdlib client with raw byte API and single-command CLI.
- Linux GCC 14.2.0 / CMake 3.31.10: 57/57 Debug, Release and ASan/UBSan with leak detection disabled. 42 regressions + 4 codec + 11 TCP process cases. Real TCP binary round-trip, split/coalesced frames, malformed frames, max values, four concurrent clients, admission cap, idle/trickle timeout, slow reader, killed-server persistent recovery, CLI bounds and graceful SIGTERM with active/partial peers. Details in docs/TEST_REPORT.md.
- Git initialized locally, no commit/remote/push/publication. Source handoff excludes .git/builds/data/temporary tools. Owner now has permanent F-drive GCC/CMake PATH and old MinGW moved after verification.

- Owner reported Phase 3 Windows Debug 54/54 applicable tests (52.41 seconds), plus manual PING/SET/GET/STATS and restarting the TCP server then GET name = Akshat. Existing Windows GCC/CMake toolchain works.
- Phase 4 adds immutable SSTable v1, validated sparse in-memory index every 32 rows, explicit tombstones, bounded generation manifest, offline snapshot/delta publishing and full compaction. No live-engine recovery or WAL format change. Nine additional test cases. See docs/SSTABLE_FORMAT.md and docs/TEST_REPORT.md.

## Architecture decisions

One mutex protects map, counters, WAL append and sync. Stable directory lock, trusted local private directory. Native socket adapters (Linux poll, Windows select/Winsock) use RAII, no external networking library. Frame max 1,052,672 payload bytes, 8 workers default, 30s idle and 5s absolute frame/response deadlines. Listener loopback only, no remote-binding flag. STATS is a consistent engine-wide snapshot; no fabricated network metrics. Signal shutdown cancels socket waits and joins threads; dispatch/disk sync may take longer. No automatic mutation retries. Wire and storage format details in docs.

## Known limitations

No TTL, online LSM or WAL retirement, cache, benchmarks, authentication, TLS, remote bind or multi-key transactions. A full WAL can prevent even deletes. No certified power-loss durability or exactly-once guarantee. Directory metadata not separately synced; CRC cannot authenticate or identify every lost/corrupt suffix. A complete unacknowledged write may replay. No active-file manipulation. No claim of hard process RSS bound or time bound for OS sync. Phase 4 Windows build/runtime, Windows shutdown under active partial clients, hosted CI, TSAN, full leak checks, OOM fault injection pending. Python 3 required to run all process tests. Owner laptop: two cores, ~4 GB RAM; build --parallel 2.

## Next gate

Owner: stop the Phase 3 server, back up private data and extract Phase 4 source
over the source directory (do not replace atlas.wal or atlas.lock), build in a
fresh build-phase4 directory using MinGW Makefiles, run all 63 applicable CTests
with Python 3, and demonstrate the offline checkpoint/delta/compaction flow in
README.md. Linux-only exclusions unchanged. Phase 4 is a derived offline stage:
no WAL retirement, no online LSM or faster startup claim. Continue to Phase 5
TTL once owner verification passes; online LSM recovery/rotation can be a
separate later milestone. TTL must define checkpoint expiry representation
before extending checkpoint support; do not silently drop expiry metadata.

## Owner learning exercise

Explain how immutable sorted tables differ from the mutable WAL and hash map.
Trace lookup through base, overwrite delta and tombstone; distinguish an empty
value from a missing key. Explain sparse-index memory/I/O trade-offs and why
manifest publication precedes removing old tables. Reproduce the offline demo
and inspect the table counts before/after compact. Explain why this design
cannot yet shrink the WAL or accelerate normal recovery.
