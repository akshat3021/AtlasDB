"""Process-level persistent CLI checks. No third-party Python dependencies."""
import os
import pathlib
import subprocess
import sys
import tempfile


def require(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def invoke(program, directory, commands, *args, **kwargs):
    return subprocess.run(
        [program, "--batch", "--data-dir", str(directory), *args],
        input=commands, text=True, capture_output=True, timeout=10, **kwargs
    )


def successful(program, directory, commands, *args):
    result = invoke(program, directory, commands, *args)
    require(result.returncode == 0 and not result.stderr, f"session failed: {result.stderr}")
    return result.stdout


def crash(program, directory):
    # Kill rather than QUIT/EOF/destruction. ACKs must be observed before killing.
    process = subprocess.Popen(
        [program, "--batch", "--data-dir", str(directory)],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        text=True, bufsize=1
    )
    try:
        for command in ["SET key old", "SET key new", "SET gone v", "DELETE gone", 'SET empty ""']:
            process.stdin.write(command + "\n")
            process.stdin.flush()
            require(process.stdout.readline() == "OK\n", "durable ACK not observed")
        process.kill()
        require(process.wait(timeout=5) != 0, "process did not die")
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        for stream in (process.stdin, process.stdout, process.stderr):
            stream.close()
    output = successful(program, directory, "GET key\nGET gone\nGET empty\n")
    require(output == 'VALUE "new"\nNOT_FOUND\nVALUE ""\n', "acknowledged state lost")
    require(successful(program, directory, "SET after restart\n") == "OK\n", "append after crash")
    require(successful(program, directory, "GET after\n") == 'VALUE "restart"\n', "second restart")


def lock(program, directory):
    process = subprocess.Popen(
        [program, "--batch", "--data-dir", str(directory)],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        text=True, bufsize=1
    )
    try:
        process.stdin.write("PING\n")
        process.stdin.flush()
        require(process.stdout.readline() == "PONG\n", "first owner failed")
        conflict = invoke(program, directory, "SET x y\n")
        require(conflict.returncode == 1 and conflict.stdout == "" and "IO_ERROR" in conflict.stderr,
                "second process accessed locked WAL")
        process.stdin.write("SET owner alive\n")
        process.stdin.flush()
        require(process.stdout.readline() == "OK\n", "owner affected by conflict")
        process.kill()
        process.wait(timeout=5)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)
        for stream in (process.stdin, process.stdout, process.stderr):
            stream.close()
    require(successful(program, directory, "GET owner\n") == 'VALUE "alive"\n', "lock not released")


def cli_repair(program, directory):
    require(successful(program, directory, "SET a b\n", "--durability", "buffered") == "OK\n", "buffered set")
    wal = directory / "atlas.wal"
    before = wal.read_bytes()
    # Append first two bytes of a plausible next frame length (26).
    with wal.open("ab") as stream:
        stream.write(b"\x1a\x00")
    result = invoke(program, directory, "GET a\nSTATS\n")
    require(result.returncode == 0 and "incomplete tail: 2 bytes" in result.stderr, "repair not reported")
    require(result.stdout.startswith('VALUE "b"\n') and "repaired_bytes=2" in result.stdout, "repair stats")
    require(wal.read_bytes() == before, "repair did not restore valid prefix")
    corrupt = before[:-1] + bytes([before[-1] ^ 1])
    wal.write_bytes(corrupt)
    result = invoke(program, directory, "PING\n")
    require(result.returncode == 1 and result.stdout == "" and "checksum mismatch" in result.stderr,
            "corrupt WAL served requests")
    require(wal.read_bytes() == corrupt, "corrupt WAL modified")


def write_failure(program, directory):
    import resource
    import signal
    require(successful(program, directory, "SET seed old\n") == "OK\n", "seed")
    wal = directory / "atlas.wal"
    before = wal.read_bytes()
    def restrict():
        signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
        resource.setrlimit(resource.RLIMIT_FSIZE, (len(before)+4, len(before)+4))
    result = invoke(program, directory, "SET bad value\nGET seed\nSET later x\nSTATS\n",
                    preexec_fn=restrict)
    require(result.returncode == 0 and result.stdout.startswith("IO_ERROR\nIO_ERROR\nIO_ERROR\n") and
            "healthy=0" in result.stdout, "real OS write failure did not fail closed")
    require(wal.stat().st_size == len(before)+4, "expected short write")
    result = invoke(program, directory, "GET seed\nGET bad\nGET later\n")
    require(result.returncode == 0 and result.stdout == 'VALUE "old"\nNOT_FOUND\nNOT_FOUND\n' and
            "incomplete tail: 4 bytes" in result.stderr, "failed append recovery")
    require(wal.read_bytes() == before, "repair boundary")


def path_safety(program, directory):
    # On Linux, refuse symbolic links and special files rather than following/opening them.
    target = directory / "target"
    target.write_bytes(b"sentinel")
    wal = directory / "atlas.wal"
    wal.symlink_to(target)
    result = invoke(program, directory, "PING\n")
    require(result.returncode != 0 and target.read_bytes() == b"sentinel", "symlink followed")
    wal.unlink()
    os.mkfifo(wal)
    result = invoke(program, directory, "PING\n")
    require(result.returncode != 0, "FIFO accepted")
    wal.unlink()
    lockfile = directory / "atlas.lock"
    lockfile.unlink()
    lockfile.symlink_to(target)
    result = invoke(program, directory, "PING\n")
    require(result.returncode != 0 and target.read_bytes() == b"sentinel", "lock symlink followed")


if __name__ == "__main__":
    program, case = sys.argv[1:]
    with tempfile.TemporaryDirectory(prefix="atlasdb-process-") as tmp:
        {"crash": crash, "lock": lock, "repair": cli_repair,
         "write_failure": write_failure, "path_safety": path_safety}[case](program, pathlib.Path(tmp))
