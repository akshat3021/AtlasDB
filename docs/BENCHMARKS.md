# Benchmark plan (Phase 6)

No benchmarks exist yet. Phase 0 tests build behaviour only.

Create a repeatable client/engine benchmark with deterministic seed, workload, data sizes and timeout. Record hardware, OS, compiler, Git revision, build type, durability policy, worker count, key/value size, number of records, warmup, repetitions and storage medium. Suggested datasets begin at 1,000 and 10,000 keys with 128-byte values; grow within actual configured caps and hardware budget.

Measure throughput as completed successful operations / elapsed seconds; report errors independently. Record read, write and 80/20 mixed results, p50/p95/p99 operation latency with units, process peak RSS with platform-specific method, disk bytes, restart recovery time, client scaling (1, 2, 4, 8 connections) and buffered vs sync overhead. Document clock and percentile methodology. Warm and cold measurements must be labeled. Do not benchmark sanitizer builds as performance baselines. Publish raw data plus commands; no invented numbers.
