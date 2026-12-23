# AtlasDB release review

**Version:** [0.1.0](https://github.com/akshat3021/AtlasDB/releases/tag/v0.1.0) · **Original review:** 2026-12-18

This is a targeted engineering review, not a security certification.

## Evidence and audit

| Area | Evidence reviewed | Remaining constraint |
|---|---|---|
| Correctness and concurrency | Engine staging/rollback under mutex, owned GET results, expiry index, CTest engine/TTL/randomized cases. | No TSAN, OOM campaign or formal correctness proof. |
| WAL and crash handling | Native exclusive handle/flock, bounded frames, append/sync, ordered replay, truncation and process/fault tests. | Complete unacknowledged record may replay; no physical power-loss proof. |
| TCP | Native loopback listener; partial I/O loops; frame bounds, arity, timeout and worker admission; process tests. | No TLS/auth; never forward to public network. |
| SSTable | Immutable table validation, sparse indexing, delta/tombstones, manifest replacement and offline compaction. | Checkpoints are stale between publications; no log retirement or online disk-backed reads. |
| Operations | Installed demo and CPack ZIP verified on Linux; Windows run passed 79/79 tests, installed demo, generated 149,441-byte ZIP. | Windows ZIP needs compatible compiler runtime; fresh-host portability unverified. |
| Benchmarks | Raw JSON samples, nearest-rank percentiles and recorded configurations. | Short local runs; no comparative database or production SLA claims. |
| CI and container | Workflow and Dockerfile reviewed. | Hosted run logs are not included in this evidence archive. |
| License and visibility | MIT license notice included. | Redistribution must retain the required notices. |

Review was a targeted source inspection, regression execution and
documentation audit, not a full line-by-line independent code audit.
No database engine, wire or storage semantics are changed in Phase 8.
See [test report](TEST_REPORT.md) for actual evidence and [security
review](RELIABILITY_REVIEW.md) for more residual risks.

## Release maintenance

For future releases, verify native regression suites, installed demos,
package extraction and commit-specific CI results. Windows packages require
compatible compiler runtime libraries; fresh-host portability remains
unverified. Keep generated data, credentials and build directories out of
source control. Preserve existing version tags and publish new versions only
for deliberate releases. Public TCP deployment is outside the supported scope.
