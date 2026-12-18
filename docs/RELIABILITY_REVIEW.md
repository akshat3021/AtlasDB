# Phase 6 reliability and security review (2026-12-18)

Scope: local source review of the implemented engine, WAL, SSTable and TCP
paths, plus existing and new automated checks. Not an independent security
audit, penetration test, certification or proof of absence of defects.

| Area | Implementation and evidence | Residual risk / action |
|---|---|---|
| Network exposure | Native IPv4 loopback only, no remote-bind flag; TCP test connects to the reported 127.0.0.1 port. | Any local process can connect and mutate data. No authentication/TLS. Never expose via forwarding, tunnel, proxy or shared untrusted machine. |
| Binary input | Validate frame length and arity, argument sizes and exact payload boundaries; regression tests for malformed, maximum and fragmented frames. | No untrusted remote service claim; not fuzzed at scale. CRC is not authentication. |
| Connection admission | Configurable 1–64 slots, default 8; cap, busy response, slow reader, idle and absolute deadlines tested. | OS backlog is separate; local peers can occupy all slots. No per-user fairness/rate limit. Network deadlines do not bound lock wait or disk sync. |
| Concurrency | One mutex covers read/write, WAL, TTL and counters; socket write outside mutex. Tests cover concurrent CRUD, TTL and eight-client mixed persistent stress. | No lock-free/linearizability proof, no TSAN run, one mutex limits scaling. |
| Allocation and quotas | 1 KiB keys, 1 MiB values, 100k keys, 32 MiB aggregate key/value payload, 256 MiB default WAL cap; frame cap 1,052,672 bytes. | Metadata, temporary copies, threads and allocator overhead excluded from payload; no hard RSS cap. Full WAL can prevent writes/deletes; expiry can still reclaim memory. |
| WAL durability | Record CRC, sequence, replay validation, staged mutation publication, fail-closed uncertain append/sync. Tests include torn tail, complete corruption, limit/locking, fault injection and killed sync process recovery. | Process death is not physical power loss. Directory metadata not separately synced; buffered ACK not durable; no exactly-once semantics. No hostile file modification protection or lost-whole-suffix detection. |
| Filesystem ownership | Exclusive lifetime lock, no key-derived file names, private data directory, Linux path safety checks. | Use trusted local filesystem and parent paths; no concurrent external manipulation or shared-network filesystem guarantee. Windows reparse/shutdown edge cases not fully audited. |
| Expiration | Absolute deadlines, timed mutation replay, bounded expiry index/sweeps, compaction preserves TTL; boundary, quota, faults and restart checked. | Read-only time observation followed by clock rollback across restart may revive unmodified key. Clock and durability caveats documented. |
| Offline checkpoints | Checksummed immutable tables, sparse anchors, manifest publication before reclamation; interrupted publication and differential tests. | Still derived and potentially stale, not authoritative recovery, no online compaction or WAL shrinking. Extra disk space/orphans possible. |
| Benchmark validity | Measured successful operations only; exact read values, final state and persistent process reopen checked, raw sample reports. | Local short warm workloads, no production SLA, no cold-cache or physical media certification. Results depend on environment. |

## Verification gates

- Debug, Release and Linux ASan/UBSan (leak detection disabled in this
  environment), with actual test counts in TEST_REPORT.md.
- Native Windows MinGW Phase 7 Release 79/79 in 85.42 seconds; installed demo and ZIP generation passed, per owner log. Phase 6 raw Windows benchmark is recorded.
- GitHub Actions workflow requests Ubuntu/Windows Debug/Release, Linux sanitizers, release artifacts and isolated container tests. Hosted runs have not been inspected or certified here.
- No full leak scan, TSAN, long-running soak, fuzz campaign, physical power-loss
  simulation or Windows active-client console shutdown test was performed.
- Before a public release: keep loopback-only default, verify hosted build evidence, review docs/license, repeat measurements
  under stated workload and hardware, and publish only accurately labeled data.

No new security exposure or database protocol/format change is introduced by
Phase 6. Benchmark tool starts only localhost servers with private new data
directories; it never accepts an existing database path or auto-retries writes.
