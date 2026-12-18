"""Probe a real server, verify no writes, and exercise failure exit codes."""
from pathlib import Path
import subprocess
import sys
import socket
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from healthcheck import check
from process_network import Server, require

def main():
    script = Path(__file__).resolve().parents[1] / "tools" / "healthcheck.py"
    with Server(sys.argv[1]) as server:
        before = check(server.port)
        proc = subprocess.run([sys.executable, str(script), "--port", str(server.port)],
                              capture_output=True, text=True, timeout=15)
        require(proc.returncode == 0 and proc.stdout.strip() == "HEALTHY", "probe failed")
        after = check(server.port)
        require(before[b"write_ops"] == after[b"write_ops"] == b"0", "probe wrote data")
    # Bound but not listening: nobody can claim this port while the probe runs.
    with socket.socket() as closed_port:
        closed_port.bind(("127.0.0.1", 0))
        port = closed_port.getsockname()[1]
        proc = subprocess.run([sys.executable, str(script), "--port", str(port), "--timeout", "1"],
                              capture_output=True, text=True, timeout=15)
        require(proc.returncode == 1 and "UNHEALTHY" in proc.stderr, "closed port passed")
if __name__ == "__main__":
    main()
