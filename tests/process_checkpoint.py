"""Offline CLI checkpoint and abrupt publication-boundary recovery."""
import pathlib
import subprocess
import sys
import tempfile

program, helper, case = sys.argv[1:]
def run(exe, *args, expected=0, data=None):
    result = subprocess.run([exe, *map(str, args)], input=data, text=True,
                            capture_output=True, timeout=15)
    if result.returncode != expected:
        raise RuntimeError(f"exit {result.returncode}, expected {expected}: {result.stdout} {result.stderr}")
    return result.stdout

with tempfile.TemporaryDirectory(prefix="atlas-checkpoint-") as directory:
    path = pathlib.Path(directory)
    if case == "abrupt":
        for point in range(3):
            d = path / str(point)
            d.mkdir()
            run(helper, "prepare", d, "unused")
            run(helper, "abrupt", d, point, expected=71)
            run(helper, "inspect", d, "new" if point == 2 else "old")
    elif case == "cli":
        args = ("--data-dir", path)
        run(program, "--batch", *args, data="SET key value\nSET gone x\n")
        wal = path / "atlas.wal"
        before = wal.read_bytes()
        assert "generation=1 tables=1" in run(program, "--checkpoint", *args)
        assert wal.read_bytes() == before
        run(program, "--batch", *args, data="DELETE gone\nSET key newer\n")
        assert "VALUE_HEX 76616c7565" in run(program, "--checkpoint-get", "key", *args)
        assert "generation=2 tables=2" in run(program, "--checkpoint", *args)
        assert "NOT_FOUND" in run(program, "--checkpoint-get", "gone", *args)
        assert "generation=3 tables=1" in run(program, "--compact", *args)
        assert "VALUE_HEX 6e65776572" in run(program, "--checkpoint-get", "key", *args)
        assert 'VALUE "newer"' in run(program, "--batch", *args, data="GET key\n")
        run(program, "--checkpoint", expected=2)
        run(program, "--checkpoint", "--serve", *args, expected=2)
        run(program, "--checkpoint", "--compact", *args, expected=2)
    else:
        raise RuntimeError("unknown case")
