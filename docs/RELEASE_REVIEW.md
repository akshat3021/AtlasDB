# AtlasDB release review

**Candidate:** 0.1.0 · **Review date:** 2026-12-18

The owner reported a successful Phase 7 push after sending the native Windows
test/demo/package log and confirmed all Phase 7 GitHub Actions jobs passed, including Docker. The run ID, commit and logs were not independently inspected in this workspace. This review is a portfolio-readiness review, not a security
certification or permission to publish.

## Evidence and audit

| Area | Evidence reviewed | Remaining constraint |
|---|---|---|
| Correctness and concurrency | Engine staging/rollback under mutex, owned GET results, expiry index, CTest engine/TTL/randomized cases. | No TSAN, OOM campaign or formal correctness proof. |
| WAL and crash handling | Native exclusive handle/flock, bounded frames, append/sync, ordered replay, truncation and process/fault tests. | Complete unacknowledged record may replay; no physical power-loss proof. |
| TCP | Native loopback listener; partial I/O loops; frame bounds, arity, timeout and worker admission; process tests. | No TLS/auth; never forward to public network. |
| SSTable | Immutable table validation, sparse indexing, delta/tombstones, manifest replacement and offline compaction. | Checkpoints are stale between publications; no log retirement or online disk-backed reads. |
| Operations | Installed demo and CPack ZIP verified on Linux; Windows owner ran 79/79 tests, installed demo, generated 149,441-byte ZIP. | Windows ZIP needs compatible compiler runtime; fresh-host portability unverified. |
| Benchmarks | Raw JSON samples, nearest-rank percentiles and recorded configurations. | Short local runs; no comparative database or production SLA claims. |
| CI and container | Workflow and Dockerfile reviewed; owner reported all Phase 7 jobs passed including Docker. | Phase 8 CI must run on the new commit; no independent remote inspection. |
| License and visibility | Owner delegated license choice; MIT selected and notice included. | Owner confirms distribution rights and visibility before public release. |

Review was a targeted source inspection, regression execution and
documentation audit, not a full line-by-line independent code audit.
No database engine, wire or storage semantics are changed in Phase 8.
See [test report](TEST_REPORT.md) for actual evidence and [security
review](RELIABILITY_REVIEW.md) for more residual risks.

## Release gate for the owner

- [x] Native Linux and Windows regression suites verified (Phase 7).
- [x] Installed Windows and Linux demo verified; native package built.
- [ ] Check latest Phase 8 GitHub Actions workflow against the actual commit:
  Linux Debug/Release, Windows Debug/Release, Linux sanitizer, container.
  Inspect failures rather than ignoring or disabling a failing check.
- [ ] Extract and run the Windows package on a compatible environment.
  Document matching runtime DLL requirements, not standalone portability.
- [ ] Re-run the Phase 8 regression suite and installed demo.
- [ ] Review staged paths and raw report metadata (local paths, source revision,
  machine details). Exclude user database contents, executables, secrets,
  caches and build folders. Only publish reports deliberately.
- [ ] Confirm rights to distribute all code and verify repository visibility.
  MIT is selected at owner request; inspect the copyright notice before publication.
- [ ] Owner completes independent exercises in INTERVIEW_GUIDE.md and
  verifies resume wording reflects actual understanding and contribution.
- [ ] Publish an annotated version tag and release only after the preceding
  checks and explicit owner approval.

## Release preparation commands (do not run before approval)

From the verified branch, inspect `git status`, `git log -1` and
`git remote -v`. Confirm tag name not already used with
`git tag --list v0.1.0`. Once all gates have passed, the owner can create
an annotated `v0.1.0` tag and separately publish the GitHub release
with the verified native runtime packages. Do not force-push or overwrite
tags. Use the existing CMake version, 0.1.0, rather than calling the
development version 1.0.

Release notes: local binary-safe KV, optional WAL, process recovery,
bounded TCP concurrency, persistent TTL, derived SSTable checkpoints,
benchmarks and CMake installation. State the limitations from above
in the release description. Docker registry publication and public TCP
deployment are not part of this release.
