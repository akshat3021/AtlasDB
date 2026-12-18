"""Read-only AtlasDB readiness probe (loopback, standard library only)."""
import argparse
import sys

from atlas_client import Client


def check(port, timeout=3):
    with Client(port=port, timeout=timeout) as client:
        if client.command("PING") != ("OK", [b"PONG"]):
            raise RuntimeError("PING failed")
        status, fields = client.command("STATS")
        if status != "OK":
            raise RuntimeError("STATS failed")
        # Current STATS wire fields are individually returned key=value strings.
        stats = {}
        for field in fields:
            key, sep, value = field.partition(b"=")
            if not sep or key in stats:
                raise RuntimeError("malformed STATS")
            stats[key] = value
        if stats.get(b"healthy") != b"1":
            raise RuntimeError("engine not healthy")
        return stats


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=6380)
    parser.add_argument("--timeout", type=float, default=3)
    args = parser.parse_args()
    if not 1 <= args.port <= 65535 or not 0 < args.timeout <= 30:
        parser.error("port or timeout outside allowed range")
    try:
        check(args.port, args.timeout)
    except (OSError, EOFError, ValueError, RuntimeError) as exc:
        print(f"UNHEALTHY: {exc}", file=sys.stderr)
        return 1
    print("HEALTHY")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
