"""Run a disposable AtlasDB demo against a native or installed executable."""
import argparse
from contextlib import contextmanager
from pathlib import Path
import queue
import subprocess
import tempfile
import threading

from atlas_client import Client
from healthcheck import check


def require(actual, expected):
    if actual != expected:
        raise RuntimeError(f"Expected {expected!r}, received {actual!r}")


@contextmanager
def server(exe, data):
    proc = subprocess.Popen(
        [str(exe), "--serve", "--port", "0", "--data-dir", str(data)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    lines = queue.Queue()
    reader = threading.Thread(target=lambda: lines.put(proc.stdout.readline()), daemon=True)
    reader.start()
    try:
        line = lines.get(timeout=30)
        if not line.startswith("LISTENING 127.0.0.1:"):
            raise RuntimeError("Server did not report loopback readiness")
        port = int(line.rsplit(":", 1)[1])
        yield port
    finally:
        if proc.poll() is None:
            proc.kill()  # Deliberate process-kill recovery demonstration.
        proc.wait(timeout=15)
        reader.join(timeout=5)
        proc.stdout.close()
        proc.stderr.close()


def demo(exe, work_dir):
    with tempfile.TemporaryDirectory(prefix="atlas-demo-", dir=work_dir) as directory:
        data = Path(directory) / "db"
        with server(exe, data) as port:
            require(check(port)[b"persistent"], b"1")
            with Client(port) as c:
                require(c.command("PING"), ("OK", [b"PONG"]))
                require(c.command("SET", b"project", b"AtlasDB"), ("OK", []))
                require(c.command("GET", b"project"), ("OK", [b"AtlasDB"]))
                require(c.command("EXISTS", b"project"), ("OK", [b"1"]))
                require(c.command("TTL", b"project"), ("OK", [b"-1"]))
                require(c.command("SET", b"deleted", b"value"), ("OK", []))
                require(c.command("DELETE", b"deleted"), ("OK", []))
                require(c.command("EXISTS", b"deleted"), ("OK", [b"0"]))
                require(c.command("SET", b"session", b"temporary"), ("OK", []))
                require(c.command("EXPIRE", b"session", b"0"), ("OK", []))
                require(c.command("GET", b"session"), ("NOT_FOUND", []))
        print("PASS: loopback CRUD, TTL and health")
        with server(exe, data) as port:
            with Client(port) as c:
                require(c.command("GET", b"project"), ("OK", [b"AtlasDB"]))
                require(c.command("GET", b"session"), ("NOT_FOUND", []))
                require(c.command("GET", b"deleted"), ("NOT_FOUND", []))
            require(check(port)[b"durability"], b"sync")
        print("PASS: process-kill recovery")
        result = subprocess.run([str(exe), "--checkpoint", "--data-dir", str(data)],
                                capture_output=True, text=True, timeout=30, check=True)
        if not result.stdout.startswith("CHECKPOINT generation="):
            raise RuntimeError("Checkpoint did not complete")
        result = subprocess.run([str(exe), "--checkpoint-get", "project", "--data-dir", str(data)],
                                capture_output=True, text=True, timeout=30, check=True)
        require(result.stdout.splitlines()[-1], "VALUE_HEX 41746c61734442")
        print("PASS: offline checkpoint lookup")
    print("DEMO PASSED (temporary data removed)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--work-dir", type=Path, default=Path.cwd(),
                        help="Existing directory for disposable demo data; defaults to cwd")
    args = parser.parse_args()
    demo(args.exe.resolve(strict=True), args.work_dir.resolve(strict=True))


if __name__ == "__main__":
    main()
