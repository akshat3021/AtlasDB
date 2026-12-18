# AtlasDB engineering instructions

Read PROJECT_STATE.md, ROADMAP.md and relevant design docs before editing. Implement only the next approved phase/task. Keep compatibility with C++17, CMake 3.20+, Windows and Linux; no external database/storage engine or heavyweight normal-development dependencies. Use RAII, owned results, bounds checks and explicit errors; avoid raw owning pointers and unnecessary abstractions.

Build out of source, use two jobs on the owner's laptop, run CTest in Debug and Release, and sanitizers where supported. Tests must remain effective in Release; never substitute assertions compiled away under NDEBUG for test failures. Use deterministic temporary data directories, bounded test waits, and explicit failure injection for storage. Avoid logging values.

Never invent tests, performance or portability claims. Record actual commands/results, known gaps and next task in PROJECT_STATE.md and docs/TEST_REPORT.md. Update format/protocol docs when implementations change. Never discard unrelated user edits, commit/push to a remote, publish or deploy without authorization. Do not include machine-generated build/data files in deliverables.

For each phase report scope, acceptance criteria, evidence, limitations, next gate and concise interview learning exercises.
