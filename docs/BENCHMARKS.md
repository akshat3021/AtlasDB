# Phase 6 benchmark methodology and measured results

## Reproduce

Requires Python 3 (standard library only) and the existing C++17/CMake toolchain.
Build a Release configuration with sanitizers OFF. The direct benchmark is
built as the sibling atlasdb_engine_bench executable.

Windows PowerShell (run in F:/AtlasDB):

```powershell
cmake -S . -B build-phase6-release -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase6-release --parallel 2
ctest --test-dir build-phase6-release --output-on-failure
python tools/benchmark.py --exe .\build-phase6-release\atlasdb.exe --output .\benchmark-results\windows.json
```

Linux:

```sh
cmake -S . -B build-phase6-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-phase6-release --parallel 2
python tools/benchmark.py --exe build-phase6-release/atlasdb --output benchmark-results/linux.json --repetitions 3
```

Use a new output name every time. Optional flags: --keys 4096,
--operations 2000, --direct-operations 20000, --persistent-operations 200,
--value-bytes 128, --seed 20261218, --repetitions 3, --storage-medium HDD
(or SSD only if independently known). Default 1 repeat and 256 keys fit small
laptops; start with defaults, then repeat if stable. Generated benchmark-results
is Git-ignored; review reports before publishing them. Temp data lives next to
the report and is removed on normal completion. No existing directory is opened.
A forcibly killed benchmark runner may leave temporary atlas-bench-* folders;
remove only after all child processes exit.

## Measurement contract

- Direct C++ single-thread in-memory baseline uses steady_clock, 20,000 measured
  ops per workload by default, initially 256 keys with 128-byte values. Each
  operation is measured individually; elapsed wall interval includes the
  loop, clocks, validation and reference-map bookkeeping. This is a microbenchmark,
  not TCP or persistent throughput. Clock quantization can yield zero-ns samples.
- TCP uses Python perf_counter_ns, actual IPv4 loopback, one ordered outstanding
  request per client, no pipeline. Separate fresh server per case with nine
  slots (one control connection + up to eight measured clients), 120s idle/30s
  frame deadlines. Connect/preload/warmup/verification outside measured interval.
  Client-local key partitions prevent racy expected-value checks. Deterministic
  uniform key choice; mixed chooses writes with 20% probability, actual counts
  are recorded. Memory cases: GET, overwrite SET and mixed at 1 client, mixed
  at 2/4/8. Persistent buffered/sync: write and mixed at one client, same
  operation count and seed per mode. No insert/delete/TTL in timed benchmark.
- All keys preloaded; at most 100 warmup reads per client (direct max 100).
  Default TCP memory 2,000 measured operations; persistent 200, equal for sync
  and buffered. Seed increments with repeat. Different RNGs in direct/TCP, so
  comparison measures distinct paths, not literally identical operation traces.
- Throughput = verified successful ops / common elapsed seconds. TCP latency is
  client-side request/response round trip (includes client protocol work);
  reference comparison occurs after the per-op timer but within elapsed.
  Nearest-rank percentiles P50/P95/P99 (ms), per operation type and overall;
  absent types are null, not zero. Raw samples stored by read/write, not a
  chronological trace. No failure is included as a successful operation; on
  error report status=failed, case and error details, prior complete verified
  cases only. Do not publish partial results as a passing benchmark.
- Every read is compared against expected bytes; end-of-case full key scan and
  STATS counters checked. Persistent runs kill the server process and launch
  a new server with the same directory; read all expected keys again. Recovery
  measure = spawn to LISTENING line (includes process launch and WAL replay,
  local scheduling and stdout), not isolated replay time or cold disk.
- Server OS peak resident memory: Linux /proc PID VmHWM or Windows peak working
  set via GetProcessMemoryInfo. Measured after workload/full key verification,
  excludes Python client; unavailable reported null. Not an exact heap/RSS
  ceiling. Disk = logical file sizes, not allocated blocks, WAL checked against
  STATS. File size before and after recovery is not a measure of compaction.
- Metadata records OS, reported CPU/RAM/logical cores, compiler, generator,
  executable hashes, git revision/status if available, parameters and declared
  medium. Sandbox has no Git commit; binary hashes provide run identity.
  These are short warm benchmarks in a shared workspace; no isolation,
  CPU affinity, cache flushing, physical-media verification or confidence
  interval. The large dataset run has one repeat and should not be interpreted
  as a statistically robust size comparison. No cross-machine ranking.

## Actual Linux workspace evidence

2026-12-18, x86_64 Linux, AMD EPYC 9V74, 9 logical CPUs reported, ~9.73 GiB
reported physical memory, GNU 14.2.0 Release, Python 3.12.16, CMake 3.31.10,
Unix Makefiles. Workspace filesystem ext-family; underlying medium unknown.
These are **not** owner laptop figures. No concurrent build/test run was
intentionally scheduled during timed workloads.

Commands actually executed (from repository root):

```sh
python tools/benchmark.py --exe build-phase6-release/atlasdb --output docs/benchmarks/linux-workspace.json --repetitions 3 --storage-medium "workspace filesystem (ext-family statfs; physical medium unknown)"
python tools/benchmark.py --exe build-phase6-release/atlasdb --output docs/benchmarks/linux-workspace-4096.json --keys 4096 --operations 2000 --direct-operations 20000 --persistent-operations 200 --repetitions 1 --storage-medium "workspace filesystem (ext-family statfs; physical medium unknown)"
```

52 completed cases (39 small + 13 large), 291,200 measured successful operations,
zero reported errors, all final key scans verified, all 16 persistent case
restarts verified. Warmup, preload, verification reads and restart reads are not
included in throughput. Raw JSON and summary CSV: [256-key JSON](benchmarks/linux-workspace.json),
[256-key CSV](benchmarks/linux-workspace.csv), [4096-key JSON](benchmarks/linux-workspace-4096.json),
[4096-key CSV](benchmarks/linux-workspace-4096.csv).

### 256 keys, three repetitions

Table reports **median of three per-run metrics** (not pooled sample
percentiles), min–max throughput, latency in ms. Direct microbenchmarks are
not equivalent to end-to-end TCP.

| Path / mode | Workload | Clients | Median ops/s | Min–max ops/s | P50 ms | P95 ms | P99 ms |
|---|---|---:|---:|---:|---:|---:|---:|
| direct / memory | read | 1 | 7,725,847 | 6,054,665–7,790,252 | 0.000081 | 0.000100 | 0.000120 |
| direct / memory | write | 1 | 6,072,597 | 5,791,999–6,480,783 | 0.000091 | 0.000120 | 0.000131 |
| direct / memory | mixed | 1 | 6,845,789 | 6,538,240–7,127,294 | 0.000081 | 0.000110 | 0.000130 |
| tcp / memory | read | 1 | 30,057 | 26,885–38,047 | 0.030405 | 0.045677 | 0.101820 |
| tcp / memory | write | 1 | 30,162 | 29,854–32,116 | 0.026660 | 0.049964 | 0.111415 |
| tcp / memory | mixed | 1 | 29,578 | 27,970–35,957 | 0.026359 | 0.067299 | 0.141393 |
| tcp / memory | mixed | 2 | 46,666 | 41,204–55,384 | 0.033830 | 0.067930 | 0.145935 |
| tcp / memory | mixed | 4 | 22,241 | 22,034–22,894 | 0.153306 | 0.352100 | 0.473168 |
| tcp / memory | mixed | 8 | 13,412 | 13,299–14,158 | 0.524665 | 1.067506 | 1.563549 |
| tcp / buffered | write | 1 | 36,134 | 35,070–38,036 | 0.022924 | 0.045227 | 0.121270 |
| tcp / buffered | mixed | 1 | 26,853 | 24,513–39,766 | 0.023174 | 0.084645 | 0.197101 |
| tcp / sync | write | 1 | 857 | 855–952 | 1.033586 | 1.700917 | 2.925991 |
| tcp / sync | mixed | 1 | 2,812 | 2,257–3,795 | 0.035352 | 1.460678 | 3.786452 |

### Persistent recovery and size (medians, 256 keys)

| Mode | Workload | WAL bytes | Logical directory bytes | Peak server resident MiB | Restart to listening ms |
|---|---|---:|---:|---:|---:|
| buffered | write | 75,972 | 75,972 | 1.98 | 3.119 |
| buffered | mixed | 49,152 | 49,152 | 1.98 | 3.170 |
| sync | write | 75,972 | 75,972 | 1.98 | 3.053 |
| sync | mixed | 49,152 | 49,152 | 1.96 | 3.370 |

### 4,096 keys, one repeat (selected rows)

| Path / mode | Workload | Clients | Ops/s | P95 ms | WAL bytes | Restart ms |
|---|---|---:|---:|---:|---:|---:|
| direct / memory | read | 1 | 3,405,872 | 0.000381 | — | — |
| direct / memory | write | 1 | 4,237,422 | 0.000361 | — | — |
| direct / memory | mixed | 1 | 3,822,794 | 0.000390 | — | — |
| tcp / memory | read | 1 | 28,830 | 0.078305 | — | — |
| tcp / memory | write | 1 | 25,977 | 0.052017 | — | — |
| tcp / memory | mixed | 1 | 28,751 | 0.052177 | — | — |
| tcp / memory | mixed | 2 | 43,108 | 0.076303 | — | — |
| tcp / memory | mixed | 4 | 22,564 | 0.370156 | — | — |
| tcp / memory | mixed | 8 | 13,313 | 1.153593 | — | — |
| tcp / buffered | write | 1 | 28,953 | 0.089933 | 720,580 | 10.563 |
| tcp / buffered | mixed | 1 | 34,261 | 0.059348 | 692,568 | 9.131 |
| tcp / sync | write | 1 | 690 | 2.561282 | 720,580 | 9.450 |
| tcp / sync | mixed | 1 | 6,654 | 0.789737 | 692,568 | 10.875 |

## Interpretation

In this experiment the 256-key single-client buffered write median was 42.2x the sync write median; the modes do not have equivalent durability. Two clients improved mixed memory throughput; four/eight reduced it and increased tail latency. That is an observed local result, not proof that the engine mutex alone caused the reduction (Python, scheduling and loopback also matter). Large-data recovery took longer than small in the measured cases, but one repeat and warm cache do not establish a scaling law. No throughput minimum, production reliability, physical power-loss or comparison against Redis/RocksDB is asserted. Owner Windows results remain pending; cite the exact workload, platform and durability in any resume claim.


## Owner Windows baseline (2026-12-18)

Owner-provided raw [JSON report](benchmarks/windows-pentium-release.json).
Windows 10 build 19045, GCC/MinGW-w64 14.2.0 Release, Python 3.12.10,
two logical CPUs, 4,194,508,800 bytes physical memory reported; storage
medium unspecified. One repeat, 256 keys, 128-byte values; same settings
as small Linux workload. 13/13 cases, 72,800 successful measured operations,
zero reported errors; all raw nearest-rank P50/P95/P99 values independently
recomputed and matched. All four persistent cases verified full key recovery
after process kill. Source revision recorded is Phase 5 with dirty Phase 6
working tree, not a Phase 6 commit ID. Report contains local build paths.

| Case | ops/s | P95 ms | P99 ms |
|---|---:|---:|---:|
| Direct read | 850,326 | 0.0010 | 0.0013 |
| Direct write | 765,263 | 0.0013 | 0.0017 |
| Direct mixed | 1,429,184 | 0.0006 | 0.0008 |
| TCP memory mixed 1c | 6,772 | 0.1536 | 0.2325 |
| TCP memory mixed 2c | 9,800 | 0.3366 | 0.4219 |
| TCP memory mixed 4c | 10,484 | 1.2127 | 3.0517 |
| TCP memory mixed 8c | 11,985 | 0.3084 | 3.3147 |
| TCP buffered write | 6,894 | 0.1819 | 0.2451 |
| TCP sync write | 19.5 | 111.1477 | 132.3166 |

Peak server working set across cases 4,694,016 bytes (4.48 MiB).
Matched write workloads logged 75,972 WAL bytes; mixed logged 48,153.
Restart-to-listening (ms) buffered write/mixed 373.30/239.62, sync
write/mixed 55.26/46.84. This includes process startup and scheduling.
Short workloads, no physical power-loss test, different hardware and
single Windows run vs three-repeat Linux median; do not infer hardware
speed ratios or causality from this comparison.
