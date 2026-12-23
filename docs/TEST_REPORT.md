# Verification report — Phase 8 (2026-12-18)

## Platform coverage

With Python and the benchmark target enabled, CMake registers 79 common
cases and three Linux-only cases (82 total on Linux):

| Linux-only test | Platform-specific behavior |
|---|---|
| `net.shutdown` | SIGTERM shutdown with idle and partially sent TCP requests. |
| `process.write_failure` | `RLIMIT_FSIZE` and `SIGXFSZ` induce a real short WAL write and verify recovery. |
| `process.path_safety` | Rejects symbolic links and FIFO files using Linux filesystem semantics. |

Windows does not register these cases; equivalent Windows-specific behavior
is not established by these tests.

The recorded Phase 7 Windows MinGW GCC 14.2 Release run passed 79/79 in
85.42s. Installed demo and CPack generation passed (149,441-byte ZIP).
Hosted CI run logs and a final Phase 8 Windows test log are not included
in this evidence archive.

Local Phase 8 changes: documentation and native packaging metadata
(MIT notice and runtime-specific README); install smoke verifies both.
No change to engine, protocol, WAL, SSTables or application code. Reconfigured
existing Linux GCC 14.2.0 / CMake 3.31.10 builds and rebuilt with two jobs.
Full CTest with Python required and --no-tests=error:

| Configuration | Cases | Time (real) |
|---|---:|---:|
| Debug | 82/82 | 10.33s |
| Release | 82/82 | 9.98s |
| ASan/UBSan (leaks disabled) | 82/82 | 11.75s |

Actual commands (from repo root): cmake -S . -B build-phase7-debug
(and release/sanitize variants retaining configuration and Python flag);
cmake --build <build> --parallel 2; ctest --test-dir <build>
--output-on-failure --no-tests=error. Sanitizer environment:
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1.

CPack Linux runtime rebuilt and extracted, MIT notice byte-for-byte matched, runtime README relative links verified, installed demo passed again.

Documentation verification: local links in README, architecture and usage
reference resolve in source; documented CLI sequence executed successfully.
Reviewed Phase 7 ZIP vs Phase 8 source to ensure core code unchanged.
All raw benchmark JSON files checked: 65 cases / 364,000 measured operations,
all successful counts match raw sample counts, throughput recomputed,
nearest-rank percentiles match, each of 20 persistent cases marked verified.
Linux benchmark medians recalculated. Scope: prior Phase 6 short local workloads,
not a new benchmark or production guarantee.

Source review covered engine mutation staging, WAL ownership and replay,
TCP framing/partial I/O/limits, checkpoint manifest publication, packaging
and docs. No full leak detection, TSAN, fuzz/soak, power-loss or independent
security certification. Docker CLI/daemon unavailable locally; Phase 8 hosted
CI and Windows results for the final revision are not included in this report.

---

# Verification report — Phase 7 (2026-12-18)

Phase 6 Windows evidence: Windows Release 76/77 in 214.00 s; bench.math
timed out at 15.08 s, then passed independently in 2.97 s after the
timeout was increased to 120 s. All 77 distinct tests passed across runs,
not a single clean full run. Raw report windows-pentium-release.json:
13/13 benchmark cases, 72,800 operations, zero errors, four full process
recovery checks. Raw P50/P95/P99 independently recomputed.

Phase 7 Linux GCC 14.2.0 / CMake 3.31.10, Python 3, fresh builds:
Debug, Release, ASan/UBSan (ASAN_OPTIONS=detect_leaks=0;
UBSAN_OPTIONS=halt_on_error=1). 82 tests per configuration when Python
and benchmark target enabled, vs 79 registered on Windows. Two added cases:

- ops.health: real TCP probe PING/STATS, checks no mutation commands,
  closed port returns failure.
- release.install: CMake installs into temporary path with spaces;
  installed executable/version and scripts/docs verified, installed demo
  exercises CRUD, binary protocol health, TTL, process kill/reopen,
  offline checkpoint and cleanup.

Commands: cmake -S . -B build-phase7-{debug,release,sanitize} with matching
CMAKE_BUILD_TYPE and ATLASDB_REQUIRE_PYTHON=ON; sanitizer build sets
ATLASDB_SANITIZERS=ON. cmake --build <build> --parallel 2 and
ctest --test-dir <build> --output-on-failure --no-tests=error.
Final full test runs after demo update:

| Configuration | Tests | Time |
|---|---:|---:|
| Debug | 82/82 | 10.48 s |
| Release | 82/82 | 9.69 s |
| ASan/UBSan, leaks off | 82/82 | 11.35 s |

Native cmake --install and cpack -C Release ZIP build verified; extracted
runtime executed --version and demo.

Docker CLI/daemon unavailable in workspace, so Dockerfile and container
smoke job not executed; sh -n passed, workflow YAML parsed locally.
At the time of the Linux run, hosted CI and native Windows results were not yet available. MSVC, physical power loss, full leak testing and TSAN were not verified.

---

# Verification report — Phase 6

Date: 2026-12-18. Linux x86_64 GCC 14.2.0, CMake 3.31.10, Unix Makefiles,
Python 3. Two build jobs. No new runtime dependencies.

| Configuration | Configure/build | CTest | Wall time |
|---|---|---:|---:|
| Debug | Passed | 80/80 | 10.02 s |
| Release | Passed | 80/80 | 10.12 s |
| ASan + UBSan (leak detection disabled) | Passed | 80/80 | 11.08 s |

77 Phase 5 cases plus 3 new cases; repeated across configurations, not 240
distinct tests. No final compiler warnings or sanitizer diagnostics observed.
Native Windows Phase 6 expected 77 tests with Python; 3 Linux-only exclusions.
Hosted CI has not been inspected. Full leak scan, TSAN, physical power-loss
and Windows console shutdown under active partial clients remain unverified.

```sh
cmake -S . -B build-phase6-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-phase6-debug --parallel 2
ctest --test-dir build-phase6-debug --output-on-failure
cmake -S . -B build-phase6-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase6-release --parallel 2
ctest --test-dir build-phase6-release --output-on-failure
cmake -S . -B build-phase6-sanitize -DCMAKE_BUILD_TYPE=Debug -DATLASDB_SANITIZERS=ON
cmake --build build-phase6-sanitize --parallel 2
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-phase6-sanitize --output-on-failure
```

New cases:
- bench.math: nearest-rank percentile and elapsed/success arithmetic, empty bucket null.
- bench.smoke: actual direct benchmark and TCP memory/buffered/sync, exact measured
  count, raw sample count, JSON/CSV, process recovery checks, temporary storage cleanup
  and report-overwrite refusal; no performance thresholds.
- net.stress: eight simultaneous persistent buffered clients with binary keys/values,
  256 SET/EXPIRE/overwrite cycles, 128 immediate expiries, 896 writes and 640 reads
  verified by STATS, killed process, all 256 final key states verified on reopen.
  This verifies process-only recovery, not buffered power-loss durability.

Benchmarks: actual Release runs (not ASan), 256 keys with three repeats and
4,096 keys with one repeat, 52 complete cases and 291,200 verified timed
operations, 16 persistent process restarts, zero reported errors. Raw samples
and actual commands in BENCHMARKS.md and docs/benchmarks. Linux workspace
results are not a claim about Windows performance. See RELIABILITY_REVIEW.md
for scope and remaining gaps. No database format or semantics changes.

## Recorded Phase 5 Windows evidence

GCC 14.2.0 MinGW Makefiles Debug build completed. Initial CTest 73/74, one
sst.differential 60.25 s timeout, all eleven new TTL cases passed.
Direct differential executable returned exit code 0; the retest increased only
its CTest timeout to 240s and reran it successfully (14.49 s). Thus 74/74
applicable distinct tests passed across runs, not a single all-green run.
Manual TTL demonstration: permanent -1, temporary 5, reopen after 6s gave
NOT_FOUND for expired key and VALUE "Akshat" for permanent key; one live key,
153 WAL bytes and healthy=1. Historical log records commit c7c6127 main push and
annotated phase-5 tag to GitHub. Workspace retains differential timeout change
and increases wal.truncation timeout to 180s for slow sync disks (prior run
37.37s against 45s). Test correctness assertions unchanged.

---

# Verification report — Phase 5

Date: 2026-12-18. Linux x86_64 GCC 14.2.0, CMake 3.31.10, Unix Makefiles,
Python 3. Two build jobs. No new runtime dependencies.

| Configuration | Configure/build | CTest | Wall time |
|---|---|---:|---:|
| Debug | Passed | 77/77 | 9.23 s |
| Release | Passed | 77/77 | 8.94 s |
| ASan + UBSan (leak detection disabled) | Passed | 77/77 | 10.65 s |

66 regression cases plus 11 added cases. Same cases repeated across configs,
not 231 separate tests. No final build warnings or sanitizer diagnostics
observed. Full leak checks, TSAN, Windows Phase 5, hosted CI results, and
physical power-loss testing are not verified here.

```sh
cmake -S . -B build-phase5 -DCMAKE_BUILD_TYPE=Debug
cmake --build build-phase5 --parallel 2
ctest --test-dir build-phase5 --output-on-failure
cmake -S . -B build-phase5-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase5-release --parallel 2
ctest --test-dir build-phase5-release --output-on-failure
cmake -S . -B build-phase5-sanitize -DCMAKE_BUILD_TYPE=Debug -DATLASDB_SANITIZERS=ON
cmake --build build-phase5-sanitize --parallel 2
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-phase5-sanitize --output-on-failure
```

New coverage:
- ttl.boundary: missing/permanent/zero TTL, last millisecond and exact deadline,
  clock clamp within process, max duration and timestamp overflow.
- ttl.overwrite: 1000 renewals with one index node, SET and DELETE clear the
  deadline, no stale timer on recreation.
- ttl.bounded: 150 deadlines, limited sweep, targeted lazy removal, memory/key
  capacity reclamation and accurate live counts.
- ttl.replay: legacy records, capacity-limited timed replay, overwrites and
  downtime expiration; documents the persisted high-water limitation after
  clock rollback across restart.
- ttl.codec: independent EXPIRE golden vector; every nonempty truncation of a
  final EXPIRE frame, exact repair, CRC corruption, invalid timestamp/deadline,
  nonmonotonic history and legacy-after-timed rejection.
- ttl.faults: injected short append and sync failure, fail-closed behavior,
  recovery of uncertain complete record, quota rollback and memory expiry
  with a full WAL.
- ttl.checkpoint: mixed v1/v2, deadline-only update, compaction/reopen and
  newest expired row masks older live rows.
- ttl.randomized: 600 deterministic operations, reopens every 50 iterations,
  15 reference keys checked for both value and TTL on each step.
- ttl.concurrent: four threads x 500 SET/EXPIRE/TTL/cleanup cycles.
- ttl.cli: exact command transcript and malformed/overflow durations with
  direct wire dispatch.
- net.ttl: actual TCP binary key, TTL/invalid duration, abrupt killed server
  with acknowledged sync mutations, downtime expiry, permanent key recovery,
  immediate expiry using 0 seconds.

Manual backward-compatibility evidence: actual existing Linux Phase 4
executable created a legacy WAL (104 bytes) and v1 SSTable. Phase 5 opened it,
read the old key, added EXPIRE, published a mixed checkpoint (148 WAL bytes),
reopened after deadline to NOT_FOUND for the timed key and intact permanent
key, checkpoint-get missed the expired key, then compacted. Attempted open
using Phase 4 rejected at WAL offset 104 (unknown opcode), exit 1; SHA-256 of
the WAL was unchanged. This verifies forward compatibility for the concrete
fixture, not a general reverse migration.

Windows expected cases: 74 with Python (three Linux-only exclusions).
Process crash tests do not simulate physical power loss. Server expiry cleanup
uses existing accept loop, not an additional thread. Bloom filter and cache
not implemented; offline compaction does not reclaim WAL quota.

## Recorded Phase 4 Windows evidence

Recorded successful MinGW-w64 GCC 14.2.0 Debug build and **63/63 passed,
0 failures, 77.95 seconds**. Manual generation 1/table count 1/WAL 100 bytes;
generation 2/table count 2/WAL 180 bytes; generation 3/table count 1/WAL 180
bytes. Closed directory listing: atlas-3.sst 64 bytes, atlas.lock 0,
atlas.manifest 44, atlas.wal 180. Historical log records main branch pushed and
annotated phase-4 tag published to GitHub. These are historical results,
not a second Windows execution in this workspace.

---

# Verification report — Phase 4

Date: 2026-12-18. Linux x86_64 GCC 14.2.0, CMake 3.31.10, Unix Makefiles,
Python 3. Two build jobs. No added runtime dependencies.

| Configuration | Configure/build | CTest | Wall time |
|---|---|---:|---:|
| Debug | Passed | 66/66 | 5.88 s |
| Release | Passed | 66/66 | 5.86 s |
| ASan + UBSan (leak detection disabled) | Passed | 66/66 | 6.61 s |

57 existing regressions plus 9 new test cases; same 66 cases repeated, not
198 distinct tests. No sanitizer diagnostics or compiler warnings observed.
Full leak scan, TSAN, Windows Phase 4, hosted CI and physical power-loss
testing pending.

```sh
cmake -S . -B build-phase4 -DCMAKE_BUILD_TYPE=Debug
cmake --build build-phase4 --parallel 2
ctest --test-dir build-phase4 --output-on-failure
cmake -S . -B build-phase4-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase4-release --parallel 2
ctest --test-dir build-phase4-release --output-on-failure
cmake -S . -B build-phase4-sanitize -DCMAKE_BUILD_TYPE=Debug -DATLASDB_SANITIZERS=ON
cmake --build build-phase4-sanitize --parallel 2
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-phase4-sanitize --output-on-failure
```

New coverage:
- sst.golden: independent header/record vectors, binary value, tombstone, empty table.
- sst.index: 256 unsigned-byte keys, 8 anchors, lookup hits/misses, ordered visit, two concurrent lookups.
- sst.invalid: every truncation and single-bit corruption of representative table, trailing bytes, duplicate and unordered keys.
- sst.differential: 12 checkpoints, 480 deterministic mutations against an independent map, 384 checkpoint lookups, WAL confirmed boundary unchanged, generation cap.
- sst.tombstones: base/delta, stale snapshot, empty vs deleted, explicit compaction, old table reclamation, resurrection and reopen.
- sst.faults: injected exception at three publication boundaries, old/new visibility and orphan cleanup on retry.
- sst.corrupt: invalid manifest rejected by checkpoint operations, normal WAL recovery unaffected.
- checkpoint.cli: separate process CLI, unchanged WAL bytes, stale and refreshed snapshot, deletion, compact, normal GET, invalid mode flags.
- checkpoint.abrupt: actual separate child exits via std::_Exit(71) at three publication boundaries; fresh processes read the old or new manifest as appropriate. No destructor unwinding; not a physical power failure or arbitrary instruction-boundary kill.

Phase 4 limits documented in SSTABLE_FORMAT.md: offline only, no live SSTable
lookup or recovery acceleration, no WAL space reclamation, no exact RSS or disk
bound. Windows with Python should register 63 tests; not executed here.

## Recorded Phase 3 Windows evidence

December 18: screenshot shows 54/54 tests passed, total 52.41 seconds, in
MinGW-w64 Debug on F:/AtlasDB. Manual PING/PONG, SET name Akshat, GET name,
STATS (persistent=1, durability=sync, healthy=1), and restart followed by
GET name returning b'Akshat'. Recorded native execution; not independently run
in this Linux workspace. This satisfies the local Phase 3 build and smoke gate;
shutdown with active clients under Windows remains outside the manual smoke.

---

# Verification report — Phase 3

Date: 2026-12-18. Linux x86_64, GCC 14.2.0, CMake 3.31.10, Unix Makefiles, Python 3 stdlib. Two build jobs.

| Configuration | Configure/build | CTest |
|---|---|---:|
| Debug | Passed | 57/57 |
| Release | Passed | 57/57 |
| ASan + UBSan (leak detection disabled) | Passed | 57/57 |

57 distinct tests, repeated across configurations. No compiler warnings or sanitizer diagnostics observed. Leak detection disabled due to earlier environment restriction. No TSAN or full leak check. Phase 3 native Windows adapter/console shutdown and hosted CI unverified. On Windows with Python, 54 cases are expected (Linux-only OS write failure, path safety, and SIGTERM test excluded).

```sh
cmake -S . -B build-phase3-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-phase3-debug --parallel 2
ctest --test-dir build-phase3-debug --output-on-failure
cmake -S . -B build-phase3-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase3-release --parallel 2
ctest --test-dir build-phase3-release --output-on-failure
cmake -S . -B build-phase3-sanitize -DCMAKE_BUILD_TYPE=Debug -DATLASDB_SANITIZERS=ON
cmake --build build-phase3-sanitize --parallel 2
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-phase3-sanitize --output-on-failure
```

- 42 Phase 2 regression cases.
- 4 wire tests: independent byte literals for golden vectors; malformed fields and exact boundaries; engine dispatch/status/STATS mapping.
- 11 process TCP tests: CRUD with binary key/value and empty values; fragmented header/body and coalesced requests; malformed/oversized frames and disconnect; key/value maximum and rejected overwrite; four concurrent clients (160 successful SETs, 160 GETs, 80 DELETEs, 80 final keys); capacity rejection and slot reuse; idle/trickle deadline; non-reading peer with 32 large queued replies and worker reclamation; persistent recovery after server kill; invalid CLI flags; Linux graceful SIGTERM with idle and partial clients. Real loopback sockets; no simulated transport. The slow-reader test targets send backpressure, not a precise timeliness benchmark.
- Actual manual loopback run: PING returned PONG and raw binary key/value with NUL and 0xFF round-tripped.

## Recorded Phase 2 Windows evidence (2026-12-18)

Recorded actual PowerShell output for F:/AtlasDB on Windows: GCC 14.2.0 x86_64-UCRT-POSIX (WinLibs), CMake/CTest 3.31.5, GNU Make 4.4.1, MinGW Makefiles Debug, successful configure and build; **40/40 passed, 0 failures, CTest total 23.27s**. Includes WAL replay, truncation, checksum, quota, lock, injected fault, buffered/concurrent, process.crash, process.lock and process.repair. Two Linux-specific tests not registered. This is historical execution evidence, not a separate run by this workspace. Native Windows networking, Phase 3, still needs local verification.

---

# Verification report — Phase 2

Date: 2026-12-18. Linux x86_64, GCC 14.2.0, CMake 3.31.10 (temporary workspace install), Unix Makefiles, Python 3. No external engine or test libraries. Two build jobs.

| Configuration | Configure/build | CTest |
|---|---|---:|
| Debug | Passed | 42/42 |
| Release | Passed | 42/42 |
| ASan + UBSan (leak detection disabled) | Passed | 42/42 |

No compiler warnings or sanitizer diagnostics observed in final runs. 42 distinct tests repeated across configurations, not 126 different tests. LeakSanitizer disabled due to Phase 0 sandbox restriction. Windows adapter, hosted CI, TSAN, physical power-loss and deterministic memory-allocation failure testing not verified.

```sh
cmake -S . -B build-phase2-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-phase2-debug --parallel 2
ctest --test-dir build-phase2-debug --output-on-failure
cmake -S . -B build-phase2-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase2-release --parallel 2
ctest --test-dir build-phase2-release --output-on-failure
cmake -S . -B build-phase2-sanitize -DCMAKE_BUILD_TYPE=Debug -DATLASDB_SANITIZERS=ON
cmake --build build-phase2-sanitize --parallel 2
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-phase2-sanitize --output-on-failure
```

## Cases

- 25 Phase 1 regression cases (engine, parser, CLI and version).
- 12 C++ WAL cases: golden vectors, invalid codec frames/max lengths, reopen replay including binary/empty values, every cut before completion of representative SET (37 positions) and DELETE (34 positions) tails including zero, complete corruption/invalid header/sequence/opcode/expiry and invalid partial prefixes, quota, replay-limit mismatch, lock, injected write/sync faults, failed overwrite/delete, buffered mode, concurrent 4-worker append/replay.
- 5 Python process cases: actual kill after five observed sync-mode ACKs and two restarts; concurrent process refusal and lock release after kill; buffered reopen and repair warning/complete CRC refusal; actual Linux short write using RLIMIT_FSIZE (+4 bytes) with fail-closed reads/writes and successful recovery; Linux symlink/FIFO/lock-symlink refusal.

The write/sync fault hook is deterministic test-only injection; the OS file-size limit test exercises a real partial native write followed by EFBIG. The crash test kills a process after stdout ACK, not the OS or power supply. The complete uncertain append in the simulated sync-failure test is recovered; the engine does not claim the failed operation was absent from storage. Corrupt complete files are compared byte-for-byte after failed startup. Storage coverage is correctness only, not performance.

---

# Verification report — Phase 1

Date: 2026-12-18. Linux x86_64, GCC 14.2.0, CMake 3.31.10 (temporary install), Unix Makefiles. No third-party runtime dependencies. All builds used two parallel jobs.

## Observed results

| Configuration | Configure/build | CTest |
|---|---|---|
| Debug | Passed | 25/25 |
| Release | Passed | 25/25 |
| ASan + UBSan (leak detection disabled) | Passed | 25/25 |

No compiler warnings or ASan/UBSan diagnostics observed. Leak detection disabled because of the Phase 0 execution-environment failure; this does not establish absence of leaks. UBSan halts on undefined behavior. Full leak checks, ThreadSanitizer, Windows/MSVC and hosted GitHub Actions remain unverified.

```sh
cmake -S . -B build-phase1-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-phase1-debug --parallel 2
ctest --test-dir build-phase1-debug --output-on-failure
cmake -S . -B build-phase1-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase1-release --parallel 2
ctest --test-dir build-phase1-release --output-on-failure
cmake -S . -B build-phase1-sanitize -DCMAKE_BUILD_TYPE=Debug -DATLASDB_SANITIZERS=ON
cmake --build build-phase1-sanitize --parallel 2
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-phase1-sanitize --output-on-failure
```

25 distinct CTest cases, repeated across configurations, not 75 separate tests.

| Suite | Count | Cases |
|---|---:|---|
| Build information | 1 | CMake version matches core library |
| Engine | 11 | CRUD; binary/empty values; ownership; invalid keys; size limits; aggregate payload/key-count caps; overwrite accounting/counters; zero limits; default max key/value; deterministic 3,000-step reference-model comparison; four-thread concurrent read/write/delete |
| Parser and session | 6 | Grammar; malformed text/NUL/control/non-ASCII input; full transcript; oversized line drain and value boundary; binary output escaping; CRLF, EOF, input error |
| Process CLI | 7 | help, version, interactive no-args, unknown, extra args, batch transcript, process restart is deliberately empty |

Concurrency test: four workers × 500 iterations; 8,000 read attempts and 6,001 write attempts including initial seed, exact final one-key state and whole-value reads. This is a correctness test, not a throughput benchmark, and not proof of absence of races. The randomized test validates status, values, key count and payload bytes against an independent reference map at each step. Configurable small-cap tests verify aggregate boundaries without large allocations.

Limitations: no deterministic allocation failure injection, no persistence/crash-recovery/network/expiry tests yet, no disk or process-RSS claims. Binary safety applies to C++ engine API; CLI input is ASCII only. No production claims.

---

# Verification report — Phase 0

Date: 2026-12-18. Workspace: Linux x86_64, GCC 14.2.0, Git 2.56.1, CMake 3.31.10 (installed in a temporary directory because CMake was absent), Make generator. No external project dependencies installed. Windows and GitHub-hosted CI not executed. This is foundation verification, not database verification.

## Commands and observed result

Run from repository root with CMake and CTest on PATH.

```sh
cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug --parallel 2
ctest --test-dir build-debug --output-on-failure

cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --parallel 2
ctest --test-dir build-release --output-on-failure

cmake -S . -B build-sanitize -DCMAKE_BUILD_TYPE=Debug -DATLASDB_SANITIZERS=ON
cmake --build build-sanitize --parallel 2
ctest --test-dir build-sanitize --output-on-failure
# Local retry only, due to LeakSanitizer environment error:
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-sanitize --output-on-failure
```

| Configuration | Configure/build | Tests | Notes |
|---|---|---|---|
| Debug | pass | 6/6 | No compiler warnings observed. |
| Release | pass | 6/6 | No compiler warnings observed. |
| ASan + UBSan, default | pass | 0/6 | LeakSanitizer reported a fatal error and that it does not work under ptrace; test run exit 8. |
| ASan + UBSan, leak detection off | existing sanitizer build | 6/6 | Retry with detect_leaks=0, UBSan halt_on_error=1, no sanitizer diagnostics observed. Leak testing remains unverified. |

Six distinct tests, repeated across configurations (not eighteen different features). The release executable returned `AtlasDB 0.1.0` for --version.

| Test | What is verified |
|---|---|
| unit.build_info | Core library version equals the CMake version, independent of NDEBUG. |
| cli.help | Exact expected stdout, empty stderr, exit 0. |
| cli.version | Exact version output, empty stderr, exit 0. |
| cli.no_args | Default help behaviour, exit 0. |
| cli.unknown | Unknown option rejected, exact error, exit 2. |
| cli.extra_args | Unexpected extra argument rejected, exact error, exit 2. |

CI workflow is present for Ubuntu 24.04 and Windows Server 2022 Debug/Release and Linux sanitizers; jobs have not run here. No native Windows compiler was tested. No storage, crash, network, concurrency, expiry, performance or security tests are applicable yet. Full leak detection must be checked in CI or on an unrestricted host. CMake 3.20 lower-bound compatibility is planned, not empirically verified.
