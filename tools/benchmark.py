"""Reproducible, checked AtlasDB direct-engine and loopback TCP benchmarks.

Standard library only. Every case owns fresh temporary storage; never accepts a
user database path. Raw samples and metadata are written to a new JSON report.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import queue
import random
import re
import subprocess
import sys
import tempfile
import threading
import time

from atlas_client import Client

ROOT = Path(__file__).resolve().parents[1]
NS = 1_000_000_000


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def percentile(values, q):
    """Nearest-rank percentile, including first/last samples."""
    if not values:
        return None
    ordered = sorted(values)
    return ordered[max(0, math.ceil(q * len(ordered)) - 1)]


def metrics(read_ns, write_ns, elapsed_ns):
    require(elapsed_ns > 0, "non-positive elapsed time")
    require(all(isinstance(x, int) and x >= 0 for x in read_ns + write_ns), "invalid latency sample")
    result = {"successful_ops": len(read_ns) + len(write_ns), "errors": 0,
              "elapsed_s": elapsed_ns / NS,
              "ops_per_s": (len(read_ns) + len(write_ns)) * NS / elapsed_ns}
    for label, samples in (("all", read_ns + write_ns), ("read", read_ns), ("write", write_ns)):
        result[label + "_count"] = len(samples)
        for q in (50, 95, 99):
            n = percentile(samples, q / 100)
            result[f"{label}_p{q}_ms"] = None if n is None else n / 1_000_000
    return result


def command_output(args):
    try:
        p = subprocess.run(args, cwd=ROOT, capture_output=True, text=True, timeout=10)
        return p.stdout.strip() if p.returncode == 0 else None
    except (OSError, subprocess.TimeoutExpired):
        return None


def build_metadata(exe, allow_nonrelease):
    candidates = (exe.parent, exe.parent.parent)
    base = next((p for p in candidates if (p / "CMakeCache.txt").is_file()), None)
    require(base is not None, "CMakeCache.txt not found next to executable")
    cache = {}
    for line in (base / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace").splitlines():
        m = re.match(r"^([^/#][^:]*):[^=]+=(.*)$", line)
        if m:
            cache[m[1]] = m[2]
    config = cache.get("CMAKE_BUILD_TYPE") or exe.parent.name
    sanitizer = cache.get("ATLASDB_SANITIZERS", "OFF")
    require(allow_nonrelease or (config.lower() == "release" and sanitizer == "OFF"),
            "use a Release, non-sanitized build for performance measurements")
    compiler = {}
    for file in (base / "CMakeFiles").glob("*/CMakeCXXCompiler.cmake"):
        text = file.read_text(encoding="utf-8", errors="replace")
        for key in ("CMAKE_CXX_COMPILER_ID", "CMAKE_CXX_COMPILER_VERSION"):
            m = re.search(r'set\(' + key + r' "([^"]+)"\)', text)
            if m:
                compiler[key] = m[1]
    return {"build_type": config, "sanitizers": sanitizer,
            "compiler": compiler, "compiler_path": cache.get("CMAKE_CXX_COMPILER"),
            "generator": cache.get("CMAKE_GENERATOR"),
            "executable_sha256": hashlib.sha256(exe.read_bytes()).hexdigest()}


def machine_metadata():
    cpu = platform.processor() or os.getenv("PROCESSOR_IDENTIFIER")
    ram = None
    if sys.platform.startswith("linux"):
        try:
            for line in Path("/proc/cpuinfo").read_text().splitlines():
                if line.startswith("model name"):
                    cpu = line.split(":", 1)[1].strip()
                    break
            ram = int(next(x for x in Path("/proc/meminfo").read_text().splitlines()
                           if x.startswith("MemTotal:")).split()[1]) * 1024
        except (OSError, StopIteration, ValueError):
            pass
    elif os.name == "nt":
        try:
            import ctypes
            class MemoryStatus(ctypes.Structure):
                _fields_ = [("length", ctypes.c_uint32), ("load", ctypes.c_uint32)] + [
                    (name, ctypes.c_uint64) for name in ("total_phys", "avail_phys", "total_page",
                    "avail_page", "total_virtual", "avail_virtual", "avail_extended")]
            m = MemoryStatus()
            m.length = ctypes.sizeof(m)
            if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)):
                ram = m.total_phys
        except (OSError, AttributeError):
            pass
    return {"os": platform.platform(), "cpu": cpu, "logical_cpus": os.cpu_count(),
            "reported_physical_memory_bytes": ram, "python": platform.python_version()}


def peak_rss(pid):
    """OS-reported peak *server* resident/working set, not Python client or heap."""
    if sys.platform.startswith("linux"):
        try:
            for line in Path(f"/proc/{pid}/status").read_text().splitlines():
                if line.startswith("VmHWM:"):
                    return int(line.split()[1]) * 1024, "Linux VmHWM"
        except (OSError, ValueError):
            pass
    if os.name == "nt":
        try:
            import ctypes
            from ctypes import wintypes
            class Counters(ctypes.Structure):
                _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD)] + [
                    (name, ctypes.c_size_t) for name in ("PeakWorkingSetSize", "WorkingSetSize",
                    "QuotaPeakPagedPoolUsage", "QuotaPagedPoolUsage", "QuotaPeakNonPagedPoolUsage",
                    "QuotaNonPagedPoolUsage", "PagefileUsage", "PeakPagefileUsage")]
            k = ctypes.WinDLL("kernel32", use_last_error=True)
            p = ctypes.WinDLL("psapi", use_last_error=True)
            k.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
            k.OpenProcess.restype = wintypes.HANDLE
            k.CloseHandle.argtypes = [wintypes.HANDLE]
            k.CloseHandle.restype = wintypes.BOOL
            p.GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.POINTER(Counters), wintypes.DWORD]
            p.GetProcessMemoryInfo.restype = wintypes.BOOL
            handle = k.OpenProcess(0x0400 | 0x0010, False, pid)
            if handle:
                try:
                    c = Counters()
                    c.cb = ctypes.sizeof(c)
                    if p.GetProcessMemoryInfo(handle, ctypes.byref(c), c.cb):
                        return int(c.PeakWorkingSetSize), "Windows PeakWorkingSetSize"
                finally:
                    k.CloseHandle(handle)
        except (OSError, AttributeError):
            pass
    return None, "unavailable"


class Server:
    def __init__(self, exe, mode, directory):
        args = [str(exe), "--serve", "--port", "0", "--max-clients", "9",
                "--idle-ms", "120000", "--request-ms", "30000"]
        if mode != "memory":
            args += ["--data-dir", str(directory), "--durability", mode]
        self.stderr = tempfile.TemporaryFile(mode="w+b")
        try:
            start = time.perf_counter_ns()
            self.p = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=self.stderr, text=True)
        except BaseException:
            self.stderr.close()
            raise
        q = queue.Queue()
        def get_line():
            try:
                line = self.p.stdout.readline()
                q.put((line, time.perf_counter_ns()))
            except Exception:
                q.put(("", time.perf_counter_ns()))
        reader = threading.Thread(target=get_line, daemon=True)
        reader.start()
        try:
            line, end = q.get(timeout=120)
            require(line.startswith("LISTENING 127.0.0.1:"), "server startup failed")
            self.port = int(line.rsplit(":", 1)[1])
            self.startup_ms = (end - start) / 1e6
        except BaseException:
            self.close()
            raise

    def close(self):
        try:
            if self.p.poll() is None:
                self.p.kill()
            self.p.wait(timeout=15)
        finally:
            self.p.stdout.close()
            self.stderr.close()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()


def checked(client, op, args, expected_fields):
    status, fields = client.command(op, *args)
    require(status == "OK" and fields == expected_fields, f"{op} returned unexpected status or value ({status})")


def stats(client):
    status, fields = client.command("STATS")
    require(status == "OK", "STATS failed")
    result = dict(x.decode("ascii").split("=", 1) for x in fields)
    require(result["healthy"] == "1", "unhealthy server")
    return result


def value_for(i, size):
    # Simple deterministic bytes, not all identical writes. No generation in measured RTT.
    return bytes([97 + i % 26]) * size


def direct_case(exe, args, workload, repeat):
    seed = (args.seed + repeat) % (2 ** 32)
    run = subprocess.run([str(exe), str(args.keys), str(args.direct_operations), str(args.value_bytes),
                          str(seed), workload], capture_output=True, text=True, timeout=180)
    require(run.returncode == 0, "direct engine benchmark failed: " + run.stderr[:300])
    raw = json.loads(run.stdout)
    require(len(raw["read_ns"]) + len(raw["write_ns"]) == args.direct_operations, "wrong direct sample count")
    return {"path": "direct", "mode": "memory", "workload": workload, "clients": 1,
            "repeat": repeat, "seed": seed, "keys": raw["keys"], "payload_bytes": raw["payload_bytes"],
            "warmup_reads": raw["warmup_reads"], **metrics(raw["read_ns"], raw["write_ns"], raw["elapsed_ns"]),
            "read_ns": raw["read_ns"], "write_ns": raw["write_ns"]}


def tcp_case(exe, args, mode, workload, clients, repeat, directory):
    operations = args.persistent_operations if mode != "memory" else args.operations
    seed = (args.seed + repeat) % (2 ** 32)
    keys = [f"key{i}".encode("ascii") for i in range(args.keys)]
    expected = {k: b"A" * args.value_bytes for k in keys}
    plans = []
    for i in range(clients):
        partition = keys[i::clients]
        count = operations // clients + (i < operations % clients)
        rng = random.Random(seed + i)
        plan = []
        for n in range(count):
            k = rng.choice(partition)
            write = workload == "write" or (workload == "mixed" and rng.randrange(5) == 0)
            plan.append((write, k, value_for(n + i, args.value_bytes) if write else None))
        plans.append(plan)
    with Server(exe, mode, directory) as server, Client(server.port, timeout=40) as control:
        preload_deadline = time.monotonic() + 180
        for k in keys:
            require(time.monotonic() < preload_deadline, "preload deadline")
            checked(control, "SET", (k, expected[k]), [])
        before = stats(control)
        # Keep the control connection open: no race recycling a just-closed worker.
        connections = []
        try:
            for _ in range(clients):
                connections.append(Client(server.port, timeout=40))
            for i, c in enumerate(connections):
                for k in keys[i::clients][:100]:
                    checked(c, "GET", (k,), [expected[k]])
            warmup = sum(min(100, len(keys[i::clients])) for i in range(clients))
            barrier = threading.Barrier(clients + 1, timeout=30)
            def worker(i):
                reads, writes = [], []
                local = {k: expected[k] for k in keys[i::clients]}
                barrier.wait()
                deadline = time.monotonic() + 180
                for write, k, value in plans[i]:
                    require(time.monotonic() < deadline, "measurement deadline")
                    start = time.perf_counter_ns()
                    status, fields = connections[i].command("SET", k, value) if write else connections[i].command("GET", k)
                    elapsed = time.perf_counter_ns() - start
                    require(status == "OK" and fields == ([] if write else [local[k]]), "measured operation failed")
                    if write:
                        writes.append(elapsed)
                        local[k] = value
                    else:
                        reads.append(elapsed)
                return reads, writes, local, time.perf_counter_ns()
            with ThreadPoolExecutor(max_workers=clients) as pool:
                futures = [pool.submit(worker, i) for i in range(clients)]
                start = time.perf_counter_ns()
                barrier.wait()
                completed = [f.result(timeout=225) for f in futures]
            elapsed = max(x[3] for x in completed) - start
            read_ns = [n for x in completed for n in x[0]]
            write_ns = [n for x in completed for n in x[1]]
            require(len(read_ns) + len(write_ns) == operations, "wrong measured count")
            for _, _, local, _ in completed:
                expected.update(local)
            after = stats(control)
            require(int(after["keys"]) == len(keys), "unexpected key count")
            require(int(after["write_ops"]) - int(before["write_ops"]) == len(write_ns), "write counter mismatch")
            require(int(after["read_ops"]) - int(before["read_ops"]) == len(read_ns) + warmup, "read counter mismatch")
            verify_deadline = time.monotonic() + 180
            for k in keys:
                require(time.monotonic() < verify_deadline, "verification deadline")
                checked(control, "GET", (k,), [expected[k]])
            rss, rss_method = peak_rss(server.p.pid)
        finally:
            for c in connections:
                c.close()
    # kill is deliberate process-only restart, not a power-loss simulation.
    wal_bytes = None
    recovery = None
    recovered_rss = None
    disk_bytes = None
    if mode != "memory":
        wal_bytes = (directory / "atlas.wal").stat().st_size
        require(wal_bytes == int(after["wal_bytes"]), "WAL byte count mismatch")
        disk_bytes = sum(p.stat().st_size for p in directory.iterdir() if p.is_file())
        with Server(exe, mode, directory) as recovered, Client(recovered.port, timeout=40) as c:
            recovery = recovered.startup_ms
            verify_deadline = time.monotonic() + 180
            for k in keys:
                require(time.monotonic() < verify_deadline, "recovery verification deadline")
                checked(c, "GET", (k,), [expected[k]])
            recovered_rss, _ = peak_rss(recovered.p.pid)
    return {"path": "tcp", "mode": mode, "workload": workload, "clients": clients,
            "server_slots": 9, "repeat": repeat, "seed": seed, "keys": len(keys),
            "payload_bytes": int(after["payload_bytes"]), "warmup_reads": warmup,
            "peak_server_rss_bytes": rss, "rss_method": rss_method,
            "wal_bytes": wal_bytes, "disk_logical_bytes": disk_bytes,
            "restart_to_listening_ms": recovery, "recovered_peak_rss_bytes": recovered_rss,
            "full_recovery_verified": mode != "memory", **metrics(read_ns, write_ns, elapsed),
            "read_ns": read_ns, "write_ns": write_ns}


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--exe", required=True, type=Path)
    p.add_argument("--engine-exe", type=Path, help="defaults to sibling atlasdb_engine_bench")
    p.add_argument("--output", required=True, type=Path, help="new JSON file; never overwrites")
    p.add_argument("--keys", type=int, default=256)
    p.add_argument("--operations", type=int, default=2000)
    p.add_argument("--direct-operations", type=int, default=20000)
    p.add_argument("--persistent-operations", "--sync-operations", dest="persistent_operations", type=int, default=200,
                   help="same measured operation count for sync and buffered cases")
    p.add_argument("--value-bytes", type=int, default=128)
    p.add_argument("--seed", type=int, default=20261218)
    p.add_argument("--repetitions", type=int, default=1)
    p.add_argument("--storage-medium", default="unspecified", help="owner-supplied e.g. SSD, HDD, container overlay")
    p.add_argument("--allow-nonrelease", action="store_true", help="smoke testing only")
    p.add_argument("--smoke", action="store_true", help="small direct/TCP/sync/buffered matrix for correctness tests")
    return p


def main(argv=None):
    args = parser().parse_args(argv)
    if not (8 <= args.keys <= 10000 and 8 <= args.operations <= 200000 and
            1 <= args.direct_operations <= 200000 and 1 <= args.persistent_operations <= 20000 and 1 <= args.value_bytes <= 4096 and
            0 <= args.seed < 2**32 and 1 <= args.repetitions <= 5 and
            args.keys * (args.value_bytes + 16) <= 32 * 1024 * 1024 and
            (args.keys + max(args.operations, args.persistent_operations)) * (args.value_bytes + 64) <= 256 * 1024 * 1024):
        raise SystemExit("invalid benchmark limits")
    exe = args.exe.resolve()
    engine = (args.engine_exe or exe.with_name("atlasdb_engine_bench" + exe.suffix)).resolve()
    require(exe.is_file() and engine.is_file(), "build both executables first")
    metadata = build_metadata(exe, args.allow_nonrelease)
    # A separately selected direct executable must have the same declared build mode.
    direct_meta = build_metadata(engine, args.allow_nonrelease)
    require(direct_meta["build_type"] == metadata["build_type"], "build types differ")
    output = args.output.resolve()
    csv_file = output.with_suffix(".csv")
    require(output.suffix.lower() == ".json" and not output.exists() and not csv_file.exists(),
            "choose a new .json report path (and corresponding .csv)")
    output.parent.mkdir(parents=True, exist_ok=True)
    report = {"schema": 1, "status": "running", "machine": machine_metadata(),
              "build": metadata, "direct_build": direct_meta,
              "git_revision": command_output(["git", "rev-parse", "HEAD"]),
              "git_status": command_output(["git", "status", "--porcelain"]),
              "storage_medium": args.storage_medium,
              "settings": {k: v for k, v in vars(args).items() if k not in ("exe", "engine_exe", "output")},
              "cases": [], "error": None}
    direct_workloads = ("mixed",) if args.smoke else ("read", "write", "mixed")
    tcp_matrix = [("memory", "mixed", 2), ("buffered", "write", 1), ("sync", "write", 1)] if args.smoke else [
        ("memory", "read", 1), ("memory", "write", 1), ("memory", "mixed", 1),
        ("memory", "mixed", 2), ("memory", "mixed", 4), ("memory", "mixed", 8),
        ("buffered", "write", 1), ("buffered", "mixed", 1),
        ("sync", "write", 1), ("sync", "mixed", 1)]
    def record(case):
        report["cases"].append(case)
        print(f'{case["path"]:6} {case["mode"]:8} {case["workload"]:5} c={case["clients"]} '
              f'{case["successful_ops"]} ops; {case["ops_per_s"]:.1f} ops/s; '
              f'p95={case["all_p95_ms"]:.3f} ms', flush=True)
    active = None
    try:
        # Temporary storage is placed beside report (e.g. F:), not system C:.
        for repeat in range(args.repetitions):
            for workload in direct_workloads:
                active = {"path": "direct", "workload": workload, "repeat": repeat}
                record(direct_case(engine, args, workload, repeat))
            for mode, workload, clients in tcp_matrix:
                active = {"path": "tcp", "mode": mode, "workload": workload, "clients": clients, "repeat": repeat}
                with tempfile.TemporaryDirectory(prefix="atlas-bench-", dir=output.parent) as tmp:
                    record(tcp_case(exe, args, mode, workload, clients, repeat, Path(tmp)))
        report["status"] = "passed"
    except Exception as exc:
        report["status"] = "failed"
        report["error"] = {"type": type(exc).__name__, "message": str(exc), "case": active}
        print("benchmark failed:", exc, file=sys.stderr)
    finally:
        with output.open("x", encoding="utf-8") as f:
            json.dump(report, f, indent=2, allow_nan=False)
            f.write("\n")
        rows = [{k: v for k, v in c.items() if k not in ("read_ns", "write_ns")} for c in report["cases"]]
        cols = list(dict.fromkeys(k for row in rows for k in row))
        with csv_file.open("x", encoding="utf-8", newline="") as f:
            writer = csv.DictWriter(f, fieldnames=cols)
            writer.writeheader()
            writer.writerows(rows)
        print(f"Report: {output}", flush=True)
    return 0 if report["status"] == "passed" else 1


if __name__ == "__main__":
    raise SystemExit(main())
