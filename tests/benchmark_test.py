"""Check benchmark math and an executable smoke run without performance thresholds."""
import csv
import json
import pathlib
import subprocess
import sys
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
from benchmark import metrics, percentile


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def unit():
    require(percentile([], .95) is None, "empty bucket")
    require(percentile([30, 10, 20], .5) == 20, "nearest rank p50")
    require(percentile([30, 10, 20], .95) == 30, "nearest rank p95")
    m = metrics([1_000_000, 2_000_000], [3_000_000], 1_000_000_000)
    require(m["ops_per_s"] == 3 and m["all_count"] == 3 and m["all_p50_ms"] == 2
            and m["read_p50_ms"] == 1 and m["write_p99_ms"] == 3, "math")
    require(metrics([], [1], 10)["read_p50_ms"] is None, "empty distribution")


def smoke(exe):
    with tempfile.TemporaryDirectory(prefix="atlas-bench-test-") as tmp:
        path = pathlib.Path(tmp) / "report.json"
        command = [sys.executable, str(root / "tools" / "benchmark.py"), "--exe", exe,
                   "--output", str(path), "--keys", "8", "--operations", "16",
                   "--direct-operations", "16", "--persistent-operations", "8", "--value-bytes", "16",
                   "--allow-nonrelease", "--smoke"]
        result = subprocess.run(command, capture_output=True, text=True, timeout=150)
        require(result.returncode == 0, "smoke failed: " + result.stdout + result.stderr)
        r = json.loads(path.read_text(encoding="utf-8"))
        require(r["status"] == "passed" and len(r["cases"]) == 4, "case count")
        for c in r["cases"]:
            n = 8 if c["mode"] != "memory" else 16
            require(c["successful_ops"] == n and c["errors"] == 0, "operation count")
            require(len(c["read_ns"]) + len(c["write_ns"]) == n, "raw samples")
            require(c["all_p95_ms"] >= c["all_p50_ms"], "percentile order")
            if c["mode"] != "memory":
                require(c["wal_bytes"] > 16 and c["full_recovery_verified"] and
                        c["restart_to_listening_ms"] > 0, "persistent evidence")
        with path.with_suffix(".csv").open(newline="", encoding="utf-8") as f:
            require(len(list(csv.DictReader(f))) == 4, "CSV rows")
        require(sorted(p.name for p in pathlib.Path(tmp).iterdir()) == ["report.csv", "report.json"],
                "scratch data cleaned")
        # Report safety: second invocation must never overwrite the previous report.
        before = path.read_bytes()
        result = subprocess.run(command, capture_output=True, text=True, timeout=15)
        require(result.returncode != 0 and path.read_bytes() == before, "overwrite refusal")


if __name__ == "__main__":
    if sys.argv[1] == "unit":
        unit()
    else:
        smoke(sys.argv[2])
